#ifndef FUSION_MEMORY_H
#define FUSION_MEMORY_H
/* What the player has learned: which card put on which other card gave what.
 * Knows nothing of the duel or of drawing (fusion_memory.c does that). */
#include <stdint.h>
#include <stdio.h>

/* An outcome: 0 nothing came of it, else a kind and the card that results. */
#define OUTCOME_NONE 0u
#define OUTCOME_FUSION 0x2000u
#define OUTCOME_EQUIP 0x4000u
#define OUTCOME_KIND 0x6000u
/* The rules cannot be asked without side effects (a code mod replaced them). */
#define OUTCOME_UNKNOWN 0xFFFFu

typedef struct {
    uint16_t first, second; /* cards, in the order they were raised */
    uint16_t rule;          /* the outcome the fusion tables gave when it was tried */
    uint16_t outcome;       /* what really happened */
} Record;

/* Pointer-free, so the host can keep it in save states. */
#define MEMORY_VERSION 1
#define RECORDS_MAX 32768
#define NAMES_MAX 4095
#define NAME_BYTES 131072
typedef struct {
    int32_t owner; /* the duelist code of the playthrough this belongs to */
    int32_t count, name_count, name_bytes, replace_next;
    uint32_t name_at[NAMES_MAX];
    Record records[RECORDS_MAX];
    char names[NAME_BYTES];
} Memory;

extern Memory memory;

/* The game's own card numbering for this run: added cards are numbered by
 * load order, so they are remembered by identity ("mod:card:1") instead. */
typedef struct {
    const char *(*identity)(int id); /* "" for a card of the disc */
    int (*find)(const char *identity); /* 0 when it is not here this run */
} CardNames;

void Memory_Init(const CardNames *names);
void Memory_Clear(int32_t owner);
/* The whole of `memory` was replaced (a save state was loaded). */
void Memory_Reloaded(void);

/* A card id as a record holds it; 0 when it has none (`add` makes one). */
unsigned Memory_Card(int id, int add);
/* The card id of a record's card, 0 when that card is not here this run. */
int Memory_CardId(unsigned card);

const Record *Memory_Find(unsigned first, unsigned second, unsigned rule);
/* A success is never forgotten: a later failure under the same rules does not
 * replace it. */
void Memory_Learn(unsigned first, unsigned second, unsigned rule, unsigned outcome);

int Memory_Write(FILE *file);
/* 0, leaving `memory` cleared, when it is not one of these files. */
int Memory_Read(FILE *file, int32_t owner);

#endif
