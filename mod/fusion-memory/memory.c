/* The remembered combinations and their file. See memory.h. */
#include "memory.h"
#include <stdlib.h>
#include <string.h>

#define RETAIL_CARDS 722
#define NAMED 0x1000u /* a card a mod added: NAMED + its place in memory.names */
#define CARD_BITS 0x1FFFu
#define IDS 0x8000
#define HEADER "fusion-memory 1"
#define NAME_LONGEST 200

Memory memory;
static const CardNames *cards;
static uint16_t card_of_id[IDS]; /* 0: not looked up yet */

void Memory_Init(const CardNames *names) { cards = names; }

void Memory_Reloaded(void) { memset(card_of_id, 0, sizeof(card_of_id)); }

void Memory_Clear(int32_t owner)
{
    memset(&memory, 0, sizeof(memory));
    memory.owner = owner;
    Memory_Reloaded();
}

static unsigned named(const char *name, int add)
{
    size_t length = strlen(name) + 1;
    int i;
    for (i = 0; i < memory.name_count; i++)
        if (!strcmp(memory.names + memory.name_at[i], name)) return NAMED + (unsigned)i;
    if (!add || length > NAME_LONGEST || memory.name_count >= NAMES_MAX || memory.name_bytes + length > NAME_BYTES)
        return 0;
    memory.name_at[memory.name_count] = (uint32_t)memory.name_bytes;
    memcpy(memory.names + memory.name_bytes, name, length);
    memory.name_bytes += (int32_t)length;
    return NAMED + (unsigned)memory.name_count++;
}

unsigned Memory_Card(int id, int add)
{
    const char *identity;
    if (id <= 0 || id >= IDS) return 0;
    if (id <= RETAIL_CARDS) return (unsigned)id;
    if (!card_of_id[id]) {
        identity = cards->identity(id);
        if (identity && *identity) card_of_id[id] = (uint16_t)named(identity, add);
    }
    return card_of_id[id];
}

int Memory_CardId(unsigned card)
{
    card &= CARD_BITS;
    if (card < NAMED) return (int)card;
    card -= NAMED;
    return card < (unsigned)memory.name_count ? cards->find(memory.names + memory.name_at[card]) : 0;
}

const Record *Memory_Find(unsigned first, unsigned second, unsigned rule)
{
    int i;
    for (i = 0; i < memory.count; i++) {
        const Record *record = &memory.records[i];
        if (record->first == first && record->second == second && record->rule == rule) return record;
    }
    return NULL;
}

/* Full: a failure makes room, in turn. With only successes left, none is
 * given up for a new record. */
static Record *room(void)
{
    int i;
    if (memory.count < RECORDS_MAX) return &memory.records[memory.count++];
    for (i = 0; i < RECORDS_MAX; i++) {
        Record *record = &memory.records[memory.replace_next];
        memory.replace_next = (memory.replace_next + 1) % RECORDS_MAX;
        if (record->outcome == OUTCOME_NONE) return record;
    }
    return NULL;
}

void Memory_Learn(unsigned first, unsigned second, unsigned rule, unsigned outcome)
{
    Record *record = (Record *)Memory_Find(first, second, rule);
    if (!first || !second) return;
    if (record) {
        if (outcome != OUTCOME_NONE) record->outcome = (uint16_t)outcome;
        return;
    }
    record = room();
    if (!record) return;
    record->first = (uint16_t)first;
    record->second = (uint16_t)second;
    record->rule = (uint16_t)rule;
    record->outcome = (uint16_t)outcome;
}

/* The file: a header line, then a line per record, "FIRST SECOND RULE OUTCOME".
 * A card is its number, or its identity for one a mod added; a rule or an
 * outcome is "-", "?" or "fusion=CARD" or "equip=CARD". */

static void card_text(unsigned card, char *out, size_t size)
{
    card &= CARD_BITS;
    if (card < NAMED) snprintf(out, size, "%u", card);
    else snprintf(out, size, "%s", memory.names + memory.name_at[card - NAMED]);
}

static void outcome_text(unsigned outcome, char *out, size_t size)
{
    char card[NAME_LONGEST];
    if (outcome == OUTCOME_UNKNOWN || outcome == OUTCOME_NONE) {
        snprintf(out, size, "%s", outcome ? "?" : "-");
        return;
    }
    card_text(outcome, card, sizeof(card));
    snprintf(out, size, "%s=%s", outcome & OUTCOME_FUSION ? "fusion" : "equip", card);
}

int Memory_Write(FILE *file)
{
    char line[1000], text[4][NAME_LONGEST + 8];
    int i, length;
    length = snprintf(line, sizeof(line), HEADER "\n");
    if (fwrite(line, 1, (size_t)length, file) != (size_t)length) return 0;
    for (i = 0; i < memory.count; i++) {
        const Record *record = &memory.records[i];
        card_text(record->first, text[0], sizeof(text[0]));
        card_text(record->second, text[1], sizeof(text[1]));
        outcome_text(record->rule, text[2], sizeof(text[2]));
        outcome_text(record->outcome, text[3], sizeof(text[3]));
        length = snprintf(line, sizeof(line), "%s %s %s %s\n", text[0], text[1], text[2], text[3]);
        if (fwrite(line, 1, (size_t)length, file) != (size_t)length) return 0;
    }
    return 1;
}

static int read_card(const char *text, unsigned *card)
{
    char *end;
    long number = strtol(text, &end, 10);
    if (end != text && !*end) {
        *card = (unsigned)number;
        return number >= 1 && number <= RETAIL_CARDS;
    }
    *card = strchr(text, ':') ? named(text, 1) : 0;
    return *card != 0;
}

static int read_outcome(const char *text, unsigned *outcome)
{
    unsigned kind = 0, card;
    if (!strcmp(text, "-") || !strcmp(text, "?")) {
        *outcome = *text == '-' ? OUTCOME_NONE : OUTCOME_UNKNOWN;
        return 1;
    }
    if (!strncmp(text, "fusion=", 7)) { kind = OUTCOME_FUSION; text += 7; }
    else if (!strncmp(text, "equip=", 6)) { kind = OUTCOME_EQUIP; text += 6; }
    if (!kind || !read_card(text, &card)) return 0;
    *outcome = kind | card;
    return 1;
}

/* Splits a line in place at its spaces; the number of words, 5 for too many. */
static int words(char *line, char *out[4])
{
    int count = 0;
    while (*line) {
        while (*line == ' ' || *line == '\r' || *line == '\n') *line++ = 0;
        if (!*line) break;
        if (count == 4) return 5;
        out[count++] = line;
        while (*line && *line != ' ' && *line != '\r' && *line != '\n') line++;
    }
    return count;
}

int Memory_Read(FILE *file, int32_t owner)
{
    char line[1000], *word[4];
    int whole = 1;
    Memory_Clear(owner);
    if (!fgets(line, sizeof(line), file) || strncmp(line, HEADER, sizeof(HEADER) - 1)) return 0;
    while (fgets(line, sizeof(line), file)) {
        unsigned first, second, rule, outcome;
        int started = whole; /* the rest of a line too long to be one of ours is not a line */
        whole = strchr(line, '\n') != NULL;
        if (!started || !whole || words(line, word) != 4) continue;
        if (read_card(word[0], &first) && read_card(word[1], &second) && read_outcome(word[2], &rule) &&
            read_outcome(word[3], &outcome) && outcome != OUTCOME_UNKNOWN)
            Memory_Learn(first, second, rule, outcome);
    }
    return 1;
}
