/* Fusion Memory: marks a raised combination with what came of it last time.
 *
 * What happened is read off the duel after the game (and every mod with a say
 * in it) has decided: gDuel_wPlacementCardId, while one card slides onto the
 * other. Nothing here hooks or subscribes to the fusion rules, so any mod may
 * change them, and the game's own Fusion helper, which goes off when a mod
 * hooks them, stays usable.
 *
 * A record also keeps what the fusion tables said when it was made. It counts
 * only while they still say the same, so turning a fusion mod on or off never
 * shows a stale mark, and turning it back brings its marks back. */
#include "types.h"
#include "psyq/libgte.h"
#include "psyq/libgpu.h"
#include "psyq/libgs.h"
#include "game/ai_script.h"
#include "game/card_constants.h"
#include "game/display_object.h"
#include "game/display_object_layout.h"
#include "game/display_object_work_slots.h"
#include "game/duel_card.h"
#include "game/duel_card_layout.h"
#include "game/duel_effect_states.h"
#include "game/duel_grid.h"
#include "game/duel_scene.h"
#include "game/ordering_tables.h"
#include "pc/mods/modapi.h"
#include "memory.h"

extern unsigned char gMain_bActiveModeState;
extern unsigned short gDuel_awPlayerDeck[]; /* the running save */
int Cards_Valid(int id);
int Cards_Type(int id);
const char *Cards_Identity(int id);
int Cards_NameUtf8(int id, char *out, size_t size);
int CardRules_Fusion(int a, int b);
int CardRules_Equip(int a, int b);
int Hooks_IsHooked(const void *function);
unsigned SaveSlots_Token(int slot);

#define NEEDS_API 30 /* draw_text_px */
#define SAVE_DUELIST_CODE 0x334
#define SAVE_SLOTS 10
#define MODE_MASK 31
#define MODE_DUEL 3
#define MODE_NAME_ENTRY 9 /* only NEW GAME comes here */
#define PHASE_HAND 4
#define PHASE_PLACEMENT 7
#define PLACEMENT_STEP_COMBINE 3
#define PLACEMENT_FUSED 0x8000

static const MemoriesModHost *host;
static int seen_step;                      /* the placement's step already learned from */
static unsigned slot_token[SAVE_SLOTS];    /* whose files are in use */

/* ---- rules ---------------------------------------------------------------- */

static int find_card(const char *identity) { return host->card_id(host, identity); }

/* What the tables give now, in the game's own order: a fusion, then either
 * card equipping the other (DuelScene_UpdateCardPlacement). */
static unsigned rule_for(int first, int second, int add)
{
    int result;
    unsigned card, kind = OUTCOME_FUSION;
    if (Hooks_IsHooked((const void *)CardRules_Fusion) || Hooks_IsHooked((const void *)CardRules_Equip))
        return OUTCOME_UNKNOWN;
    result = CardRules_Fusion(first, second);
    if (!result) {
        kind = OUTCOME_EQUIP;
        result = CardRules_Equip(second, first);
        if (!result) result = CardRules_Equip(first, second);
    }
    if (!result) return OUTCOME_NONE;
    card = Memory_Card(result, add);
    return card ? kind | card : OUTCOME_UNKNOWN;
}

/* The card that is left to go on with: the result, or after a failure the
 * second card, unless that is no monster and the first one is. */
static int left_over(int first, int second, unsigned outcome)
{
    if (outcome != OUTCOME_NONE) return Memory_CardId(outcome);
    return Cards_Type(second) >= CARD_TYPE_MAGIC && Cards_Type(first) < CARD_TYPE_MAGIC ? first : second;
}

/* ---- the duel ------------------------------------------------------------- */

static int phase(void) { return gDuel_wSceneStateFlags & DUEL_SCENE_PHASE_MASK; }

/* The player's own turn against the CPU: what the opponent fuses teaches
 * nothing, and a two-player duel belongs to no one save. */
static int players_turn(void)
{
    return (gMain_bActiveModeState & MODE_MASK) == MODE_DUEL && gDuel_bActiveSide == 0 &&
           gDuel_bSide0ControllerSelector[0] < 0 && gDuel_bOpponentID >= 0;
}

static int card_of(const DisplayObject *object)
{
    int index, id;
    if (!object) return 0;
    index = object->kind_index.card_record_index;
    if (index < 0 || index >= DUEL_CARD_RECORD_COUNT) return 0;
    id = gDuel_aCardRecords[index].card_id;
    return Cards_Valid(id) ? id : 0;
}

/* Each step lasts several frames with its answer standing; learn from it once. */
static void learn(void)
{
    int first, second, placed;
    unsigned outcome = OUTCOME_NONE, card;
    if (phase() != PHASE_PLACEMENT) {
        seen_step = 0;
        return;
    }
    if ((gDuel_bSceneSubStep & 15) != PLACEMENT_STEP_COMBINE || !(gDuel_bSceneSubStep & DUEL_SCENE_SUBSTEP_STARTED) ||
        gDuel_bPresentationCursor < 1 || gDuel_bPresentationCursor == seen_step)
        return;
    first = card_of(gDisplayObject_apWorkSlots.slots[0]);
    second = card_of(gDisplayObject_apWorkSlots.slots[1]);
    if (!first || !second) return;
    seen_step = gDuel_bPresentationCursor;
    placed = (u16)gDuel_wPlacementCardId;
    if (placed) {
        card = Memory_Card(placed & CARD_ID_FIELD_MASK, 1);
        if (!card) return;
        outcome = (placed & PLACEMENT_FUSED ? OUTCOME_FUSION : OUTCOME_EQUIP) | card;
    }
    Memory_Learn(Memory_Card(first, 1), Memory_Card(second, 1), rule_for(first, second, 1), outcome);
}

/* ---- the marks ------------------------------------------------------------ */

/* libgpu.h's POLY_F4, four corners in the order top-left, top-right,
 * bottom-left, bottom-right. GsSortPoly copies it. */
typedef struct {
    u32 tag;
    u8 r, g, b, code;
    s16 xy[8];
} FlatQuad;

typedef struct { signed char xy[8]; } Shape;

/* In an 8x8 square: with the outline as tall as the number's own
 * badge, the color as tall as its digit. */
static const Shape check_fill[] = {{{1, 4, 2, 3, 3, 6, 3, 4}}, {{3, 4, 6, 1, 3, 6, 7, 2}}};
static const Shape check_edge[] = {{{0, 4, 2, 2, 3, 7, 3, 3}}, {{3, 3, 6, 0, 3, 7, 8, 2}}};
static const Shape cross_fill[] = {{{1, 2, 2, 1, 6, 7, 7, 6}}, {{6, 1, 7, 2, 1, 6, 2, 7}}};
static const Shape cross_edge[] = {{{0, 2, 2, 0, 6, 8, 8, 6}}, {{6, 0, 8, 2, 0, 6, 2, 8}}};
static u8 shade(int color, int light)
{
    int value = color * light / 128;
    return (u8)(value > 255 ? 255 : value);
}

static void draw_shape(int x, int y, int depth, const Shape *shape, int r, int g, int b)
{
    FlatQuad quad;
    int i, corner;
    for (i = 0; i < 2; i++) {
        quad.tag = 0;
        quad.code = 0x28;
        quad.r = (u8)r;
        quad.g = (u8)g;
        quad.b = (u8)b;
        for (corner = 0; corner < 4; corner++) {
            quad.xy[corner * 2] = (s16)(x + shape[i].xy[corner * 2]);
            quad.xy[corner * 2 + 1] = (s16)(y + shape[i].xy[corner * 2 + 1]);
        }
        GsSortPoly(&quad, gGraphics_apOrderingTables[1], (u16)depth);
    }
}

/* From the card's top left corner, where the number is too. The number's
 * badge is 14x8 at (1, 3); this is its mirror image on a card 47 wide,
 * centered. */
#define MARK_X 35
#define MARK_Y 3
#define CARD_MIDDLE 23
#define LIGHT_FULL 128
#define LIGHT_HINT 72

/* `mark` is 1 for a check, -1 for a cross, 0 for none. What is sorted last at
 * a depth is drawn first, so the outline comes after the color. */
static void draw_mark(int card_x, int card_y, int depth, int mark, int light)
{
    int x = card_x + MARK_X, y = card_y + MARK_Y;
    if (!mark) return;
    if (mark > 0) draw_shape(x, y, depth, check_fill, shade(48, light), shade(224, light), shade(72, light));
    else draw_shape(x, y, depth, cross_fill, shade(240, light), shade(48, light), shade(40, light));
    draw_shape(x, y, depth, mark > 0 ? check_edge : cross_edge, 8, 8, 16);
}

/* What is on the screen to be judged, and the judgment. A card already in the
 * zone goes first and the raised cards onto it, in turn: the zone's mark is
 * the first raised card's, and each later card has its own. */
typedef struct { int field, count, raised[HAND_SIZE], others[HAND_SIZE]; } Question;
static struct {
    Question asked;
    int age;
    int zone, marks[HAND_SIZE], hints[HAND_SIZE]; /* marks by order, hints by hand slot */
    int result; /* the card it all makes, when every step is known and the last one worked */
} plan;

/* What is remembered of putting `second` on `first`, or else of the other way
 * round: the game does not care which was first, only what is left does. */
static int judge(int first, int second, int *left)
{
    unsigned a = Memory_Card(first, 0), b = Memory_Card(second, 0);
    const Record *record;
    if (!a || !b) return 0;
    record = Memory_Find(a, b, rule_for(first, second, 0));
    if (!record) record = Memory_Find(b, a, rule_for(second, first, 0));
    if (!record) return 0;
    *left = left_over(first, second, record->outcome);
    return record->outcome != OUTCOME_NONE ? 1 : -1;
}

/* Past a step the player has not tried, what the next card would go onto is
 * not known either, so the marks end there. */
static void answer(const Question *question)
{
    int i, mark = 0, current, left;
    if (!__builtin_memcmp(question, &plan.asked, sizeof(*question)) && ++plan.age < 30)
        return; /* asked again now and then: a mod may be turned on meanwhile */
    __builtin_memset(&plan, 0, sizeof(plan));
    plan.asked = *question;
    i = question->field ? 0 : 1;
    current = question->field ? question->field : question->raised[0];
    for (; i < question->count; i++) {
        mark = current ? judge(current, question->raised[i], &current) : 0;
        if (!mark) return;
        if (i) plan.marks[i] = mark;
        else plan.zone = mark;
    }
    if (mark > 0) plan.result = current;
    for (i = 0; i < HAND_SIZE; i++)
        if (question->others[i] && current) plan.hints[i] = judge(current, question->others[i], &left);
}

/* The name of a result, for the overlay: in the game's 320x240, centered on x. */
static struct { char text[256]; int x, y; } label;

static void name_result(int x, int y)
{
    if (!plan.result || !host->setting(host, "show_result", 0) || gDuel_bEffectState || gDuel_bQuitDialogState) return;
    if (!Cards_NameUtf8(plan.result, label.text, sizeof(label.text))) label.text[0] = 0;
    label.x = x;
    label.y = y;
}

#define HAND_STEP_CHOOSE 1
#define HAND_STEP_ZONE 4
#define HAND_STEP_LEAVE 6
#define HAND_STEP_CAMERA 0x40

static int visible(const DisplayObject *object)
{
    return (object->flags & DISPLAY_OBJECT_RENDERABLE_MASK) == DISPLAY_OBJECT_RENDERABLE_MASK;
}

static void draw_marks(void)
{
    const DuelSelectionRecord *hand = &gDuel_abSelectionSides[0].records[0], *zone = &gDuel_abSelectionSides[0].records[2];
    const DisplayObject *markers[HAND_SIZE] = {0}, *last;
    const DuelCardRecord *under = 0;
    Question question;
    int slot, i, step = gDuel_bSceneSubStep & 15, choosing_zone, hints;
    if (phase() != PHASE_HAND) return;
    __builtin_memset(&question, 0, sizeof(question));
    hints = step == HAND_STEP_CHOOSE && host->setting(host, "show_hints", 0);
    for (slot = 0; slot < HAND_SIZE; slot++) {
        const DuelHandSlot *held = &gDuelHand_aSlots[slot];
        int order = held->selection_order;
        if (held->object && !held->order_marker && hints) question.others[slot] = card_of(held->object);
        if (!held->order_marker || order < 1 || order > HAND_SIZE) continue;
        question.raised[order - 1] = card_of(held->object);
        markers[order - 1] = held->order_marker;
        question.count++;
    }
    for (i = 0; i < question.count; i++) if (!question.raised[i] || !markers[i]) return;

    choosing_zone = step == HAND_STEP_ZONE && (gDuel_bSceneSubStep & DUEL_SCENE_SUBSTEP_STARTED) &&
                    !(gDuel_bSceneSubStep & HAND_STEP_CAMERA);
    last = question.count ? markers[question.count - 1] : 0;
    if (choosing_zone && !question.count) { /* one card played, not raised */
        slot = (signed char)hand->hand_cursor_slot;
        last = slot >= 0 && slot < HAND_SIZE ? gDuelHand_aSlots[slot].object : 0;
        question.raised[0] = card_of(last);
        question.count = question.raised[0] != 0;
    }
    if (!question.count) return;
    if (choosing_zone && zone->row >= 0 && zone->row < 4 && zone->col >= 0 && zone->col < DUEL_FIELD_ROW_SIZE) {
        under = &gDuel_aCardRecords[gDuel_abFieldGridCardRecordIndices.flat[zone->row * DUEL_FIELD_ROW_SIZE + zone->col]];
        if (!(under->status.f.flags & DUEL_CARD_FLAG_OCCUPIED) || !Cards_Valid(under->card_id)) under = 0;
        if (under) question.field = under->card_id;
    }
    /* The zone is chosen and the hand is leaving: as it was. */
    if (step == HAND_STEP_LEAVE) question.field = plan.asked.field;

    answer(&question);
    for (i = 1; i < question.count; i++)
        if (visible(markers[i]))
            draw_mark(markers[i]->xy.s.x, markers[i]->xy.s.y, markers[i]->ot_depth, plan.marks[i], LIGHT_FULL);
    for (slot = 0; slot < HAND_SIZE; slot++) {
        const DisplayObject *object = gDuelHand_aSlots[slot].object;
        if (question.others[slot] && visible(object))
            draw_mark(object->xy.s.x, object->xy.s.y, object->ot_depth - 1, plan.hints[slot], LIGHT_HINT);
    }
    if (under) {
        draw_mark(under->screen_x, under->screen_y, last->ot_depth, plan.zone, LIGHT_FULL);
        name_result(under->screen_x + CARD_MIDDLE, under->screen_y - 7);
    } else if (step == HAND_STEP_CHOOSE) {
        name_result(last->xy.s.x + CARD_MIDDLE, last->xy.s.y - 7);
    } else if (choosing_zone) {
        name_result(last->xy.s.x + CARD_MIDDLE, 130); /* in the empty zone's empty name box */
    }
}

static void overlay(void)
{
    int x, y, w, h, game_width, px, width, left, middle, pad;
    if (!label.text[0]) return;
    host->overlay_picture(host, &x, &y, &w, &h, &game_width);
    if (w <= 0 || h <= 0 || game_width <= 0) return;
    px = h / 36 < 9 ? 9 : h / 36;
    pad = px / 2;
    width = host->text_width_px(host, label.text, px);
    left = x + w / 2 + (label.x - 160) * w / game_width - width / 2;
    middle = y + label.y * h / 240;
    if (left + width + pad > x + w) left = x + w - width - pad;
    if (left < x + pad) left = x + pad;
    host->fill(host, left - pad, middle - px * 3 / 4, width + 2 * pad, px * 3 / 2, 0x0B0F18, 170);
    host->draw_text_px(host, left, middle, label.text, 0xF2F6F8, px, 255);
}

static unsigned overlay_signature(void)
{
    unsigned hash = 2166136261u;
    const char *text = label.text;
    if (!*text) return 0;
    while (*text) hash = (hash ^ (unsigned char)*text++) * 16777619u;
    hash = (hash ^ (unsigned)label.x) * 16777619u;
    return ((hash ^ (unsigned)label.y) * 16777619u) | 1;
}
/* ---- saves ---------------------------------------------------------------- */

static int32_t playthrough(void)
{
    int32_t code;
    __builtin_memcpy(&code, (const char *)gDuel_awPlayerDeck + SAVE_DUELIST_CODE, sizeof(code));
    return code;
}

/* A save's own file goes by its token, which is new at every save. The same
 * is kept by playthrough, for a save made while this mod was off. */
static void save_name(char out[32], unsigned token) { snprintf(out, 32, "save-%08x.txt", token); }
static void duelist_name(char out[32], int32_t code) { snprintf(out, 32, "duelist-%08x.txt", (unsigned)code); }

static int write_file(const char *name)
{
    FILE *file = host->open_data(host, name, "wb");
    int written;
    if (!file) return 0;
    written = Memory_Write(file);
    return fclose(file) == 0 && written;
}

static int read_file(const char *name, int32_t code)
{
    FILE *file = host->open_data(host, name, "rb");
    int found;
    if (!file) return 0;
    found = Memory_Read(file, code);
    fclose(file);
    return found;
}

static void know_slots(void)
{
    int slot;
    for (slot = 0; slot < SAVE_SLOTS; slot++) slot_token[slot] = SaveSlots_Token(slot);
}

static int in_a_slot(unsigned token)
{
    int slot;
    for (slot = 0; slot < SAVE_SLOTS; slot++) if (slot_token[slot] == token) return 1;
    return 0;
}

static void slot_saved(MemoriesModEvent *event)
{
    char name[32];
    unsigned replaced = event->a >= 0 && event->a < SAVE_SLOTS ? slot_token[event->a] : 0;
    int kept;
    if (event->phase != MEMORIES_AFTER) return;
    memory.owner = playthrough();
    duelist_name(name, memory.owner);
    kept = write_file(name);
    save_name(name, (unsigned)event->b);
    kept = event->b && write_file(name) && kept;
    if (!kept) host->log(host, "could not write everything remembered for this save");
    know_slots();
    /* The save that was overwritten is gone and so is its memory: emptied, as
     * a mod cannot delete a file. */
    if (kept && replaced && !in_a_slot(replaced)) {
        FILE *file;
        save_name(name, replaced);
        file = host->open_data(host, name, "rb");
        if (file) {
            fclose(file);
            file = host->open_data(host, name, "wb");
            if (file) fclose(file);
        }
    }
}

static void slot_loaded(MemoriesModEvent *event)
{
    char name[32];
    int32_t code = playthrough();
    if (event->phase != MEMORIES_AFTER) return;
    know_slots();
    save_name(name, (unsigned)event->b);
    if (event->b && read_file(name, code)) return;
    duelist_name(name, code);
    if (!read_file(name, code)) Memory_Clear(code);
}

/* ---- the host's calls ----------------------------------------------------- */

static void frame(void)
{
    int32_t code = playthrough();
    label.text[0] = 0;
    /* NEW GAME: a new duelist code, and the name entry in case it drew the
     * same one again. */
    if (code != memory.owner || ((gMain_bActiveModeState & MODE_MASK) == MODE_NAME_ENTRY && memory.count))
        Memory_Clear(code);
    if (!players_turn()) {
        seen_step = 0;
        return;
    }
    learn();
    draw_marks();
}

/* Turned on in the middle of a game: what its last save knew. */
static void applied(int on)
{
    char name[32];
    int32_t code = playthrough();
    if (!on) return;
    know_slots();
    if (code == memory.owner) return;
    duelist_name(name, code);
    if (!read_file(name, code)) Memory_Clear(code);
}

static void reset(void)
{
    Memory_Reloaded();
    seen_step = 0;
    plan.age = 1000; /* ask again */
}

int MemoriesModInit(const MemoriesModHost *from, MemoriesMod *mod)
{
    static const CardNames names = {Cards_Identity, find_card};
    if (from->api < NEEDS_API) return 0;
    host = from;
    mod->api = NEEDS_API;
    mod->frame = frame;
    mod->applied = applied;
    mod->reset = reset;
    mod->overlay = overlay;
    mod->overlay_signature = overlay_signature;
    Memory_Init(&names);
    know_slots();
    return host->register_state(host, &memory, sizeof(memory), MEMORY_VERSION) &&
           host->subscribe(host, MEMORIES_EVENT_SLOT_SAVE, 0, slot_saved) &&
           host->subscribe(host, MEMORIES_EVENT_SLOT_LOAD, 0, slot_loaded);
}
