#ifndef PERSIST_H
#define PERSIST_H

/* xp, level and settings across power cuts (FR8, X1). log lives in the
 * PERSIST_SECTORS x 4 KB below the last flash sector.
 * persist_save never erases (~0.6 ms, safe any time).
 * persist_init and persist_idle_maintenance erase - ~34 ms per sector, BOOT / IDLE_END.
 * persist_top_up erases one sector mid-session, only when free pages run low.
 */

#include <stdbool.h>
#include <stdint.h>

#include "persist_log.h"

typedef struct {
    bool     enabled;           /* false if the firmware grew into the log area */
    bool     restored;
    uint32_t region_offset;
    uint32_t free_pages;
    uint32_t last_save_us;      /* interrupts off for this long */
    uint32_t max_save_us;
    uint32_t last_erase_us;
    uint32_t max_erase_us;
    uint32_t newest_seq;
    plog_stats_t log;
} persist_stats_t;

/* mounts the log, fills *out (defaults if nothing valid) and pre-erases ahead */
bool persist_init(persist_data_t *out);

bool persist_save(const persist_data_t *data);

/* returns sectors erased */
uint32_t persist_idle_maintenance(void);

/* cheap when there is space (cached count). erases one sector when free
 * pages <= PERSIST_LOW_FREE_PAGES - interrupts off ~34 ms, so call it with
 * the servo still. returns sectors erased
 */
uint32_t persist_top_up(void);

persist_stats_t persist_stats(void);

#endif /* PERSIST_H */
