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
#include "game/duel_scene.h"
#include "game/ordering_tables.h"
#include "pc/mods/modapi.h"
#include "memory.h"

extern unsigned char gMain_bActiveModeState;
extern unsigned short gDuel_awPlayerDeck[]; /* the running save */
int Cards_Valid(int id);
int Cards_Type(int id);
const char *Cards_Identity(int id);
int CardRules_Fusion(int a, int b);
int CardRules_Equip(int a, int b);
int Hooks_IsHooked(const void *function);
unsigned SaveSlots_Token(int slot);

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

static void draw_shape(const DisplayObject *marker, int x, int y, const Shape *shape, int r, int g, int b)
{
    FlatQuad quad;
    int i, corner;
    for (i = 0; i < 2; i++) {
        quad.tag = 0;
        quad.code = 0x28;
        quad.r = shade(r, marker->rgb.c.r);
        quad.g = shade(g, marker->rgb.c.g);
        quad.b = shade(b, marker->rgb.c.b);
        for (corner = 0; corner < 4; corner++) {
            quad.xy[corner * 2] = (s16)(x + shape[i].xy[corner * 2]);
            quad.xy[corner * 2 + 1] = (s16)(y + shape[i].xy[corner * 2 + 1]);
        }
        GsSortPoly(&quad, gGraphics_apOrderingTables[marker->ot_index], marker->ot_depth);
    }
}

/* The badge is 14x8, at (1, 3) from the marker; this is its mirror image on
 * a card 47 wide, centered. */
#define MARK_X 35
#define MARK_Y 3

/* Beside the number, in its layer and depth. What is sorted last at a depth
 * is drawn first, so the outline comes after the color. */
static void draw_mark(const DisplayObject *marker, int worked)
{
    int x = marker->xy.s.x + MARK_X, y = marker->xy.s.y + MARK_Y;
    if ((marker->flags & DISPLAY_OBJECT_RENDERABLE_MASK) != DISPLAY_OBJECT_RENDERABLE_MASK) return;
    if (worked) draw_shape(marker, x, y, check_fill, 48, 224, 72);
    else draw_shape(marker, x, y, cross_fill, 240, 48, 40);
    draw_shape(marker, x, y, worked ? check_edge : cross_edge, 8, 8, 16);
}

/* The raised cards in order: each after the first is marked with what putting
 * it on the ones before it gave. Past a step the player has not tried, what
 * the next card would go onto is not known either, so the marks end there. */
static void draw_marks(void)
{
    static struct { int cards[HAND_SIZE], count; } drawn;
    static signed char marks[HAND_SIZE];
    static int age;
    const DisplayObject *markers[HAND_SIZE] = {0};
    int cards[HAND_SIZE] = {0}, slot, count = 0, i, current, same;
    if (phase() < PHASE_HAND || phase() > PHASE_PLACEMENT) return;
    for (slot = 0; slot < HAND_SIZE; slot++) {
        const DuelHandSlot *hand = &gDuelHand_aSlots[slot];
        int order = hand->selection_order;
        if (!hand->order_marker || order < 1 || order > HAND_SIZE) continue;
        cards[order - 1] = card_of(hand->object);
        markers[order - 1] = hand->order_marker;
        count++;
    }
    for (i = 0; i < count; i++) if (!cards[i] || !markers[i]) return;
    if (count < 2) {
        drawn.count = 0;
        return;
    }
    same = count == drawn.count && ++age < 30; /* asked again now and then: a mod may be turned on meanwhile */
    for (i = 0; i < count; i++) same = same && cards[i] == drawn.cards[i];
    if (!same) {
        age = 0;
        drawn.count = count;
        for (i = 0; i < HAND_SIZE; i++) {
            drawn.cards[i] = cards[i];
            marks[i] = 0;
        }
        for (i = 1, current = cards[0]; i < count && current; i++) {
            const Record *record = Memory_Find(Memory_Card(current, 0), Memory_Card(cards[i], 0),
                                               rule_for(current, cards[i], 0));
            if (!record) break;
            marks[i] = record->outcome != OUTCOME_NONE ? 1 : -1;
            current = left_over(current, cards[i], record->outcome);
        }
    }
    for (i = 1; i < count; i++) if (marks[i]) draw_mark(markers[i], marks[i] > 0);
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
}

int MemoriesModInit(const MemoriesModHost *from, MemoriesMod *mod)
{
    static const CardNames names = {Cards_Identity, find_card};
    if (from->api < 4) return 0;
    host = from;
    mod->api = 4;
    mod->frame = frame;
    mod->applied = applied;
    mod->reset = reset;
    Memory_Init(&names);
    know_slots();
    return host->register_state(host, &memory, sizeof(memory), MEMORY_VERSION) &&
           host->subscribe(host, MEMORIES_EVENT_SLOT_SAVE, 0, slot_saved) &&
           host->subscribe(host, MEMORIES_EVENT_SLOT_LOAD, 0, slot_loaded);
}
