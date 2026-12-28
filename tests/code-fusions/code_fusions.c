/* A test's mod: decides fusions in code, where the tables do not say so.
 * 8 and 1 make 4; everything else is left to the game. */
#include "types.h"
#include "pc/mods/modapi.h"

static void fusion(MemoriesModEvent *event)
{
    if (event->phase == MEMORIES_BEFORE && event->a + event->b == 9 && (event->a == 8 || event->b == 8)) {
        event->result = 4;
        event->handled = 1;
    }
}

int MemoriesModInit(const MemoriesModHost *host, MemoriesMod *mod)
{
    mod->api = 4;
    return host->subscribe(host, MEMORIES_EVENT_FUSION, 0, fusion);
}
