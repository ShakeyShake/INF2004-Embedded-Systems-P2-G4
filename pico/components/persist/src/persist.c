#include <stdio.h>

#include "pico/stdlib.h"
#include "hardware/flash.h"
#include "hardware/sync.h"

#include "lockina_config.h"
#include "persist.h"

#define REGION_BYTES  (PERSIST_SECTORS * PLOG_SECTOR_SIZE)
/* last sector belongs to the P7 self-test */
#define REGION_OFFSET (PICO_FLASH_SIZE_BYTES - FLASH_SECTOR_SIZE - REGION_BYTES)

extern char __flash_binary_end;

static plog_t log_state;
static persist_stats_t stats;

static const uint8_t *flash_read(void *ctx, uint32_t page)
{
    (void)ctx;
    return (const uint8_t *)(XIP_BASE + REGION_OFFSET
                             + (page * PLOG_PAGE_SIZE));
}

static bool flash_program(void *ctx, uint32_t page, const uint8_t *data)
{
    (void)ctx;
    uint64_t t0 = time_us_64();
    /* xip is gone while flash is busy - any isr running from flash would fault */
    uint32_t irq = save_and_disable_interrupts();
    flash_range_program(REGION_OFFSET + (page * PLOG_PAGE_SIZE), data,
                        PLOG_PAGE_SIZE);
    restore_interrupts(irq);
    stats.last_save_us = (uint32_t)(time_us_64() - t0);
    if (stats.last_save_us > stats.max_save_us) {
        stats.max_save_us = stats.last_save_us;
    }
    return true;
}

static bool flash_erase(void *ctx, uint32_t sector)
{
    (void)ctx;
    uint64_t t0 = time_us_64();
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(REGION_OFFSET + (sector * PLOG_SECTOR_SIZE),
                      PLOG_SECTOR_SIZE);
    restore_interrupts(irq);
    stats.last_erase_us = (uint32_t)(time_us_64() - t0);
    if (stats.last_erase_us > stats.max_erase_us) {
        stats.max_erase_us = stats.last_erase_us;
    }
    return true;
}

static const plog_flash_t flash_ops = {
    flash_read, flash_program, flash_erase, NULL
};

bool persist_init(persist_data_t *out)
{
    out->xp = 0U;
    out->total_study_s = 0U;
    out->sessions = 0U;
    out->settings = 0U;
    out->reason = (uint8_t)PERSIST_REASON_BOOT;

    stats.region_offset = REGION_OFFSET;
    uint32_t binary_end = (uint32_t)(uintptr_t)&__flash_binary_end - XIP_BASE;
    /* big image headers push the binary up - refuse rather than erase our own code */
    if (binary_end > REGION_OFFSET) {
        printf("PERSIST disabled: firmware ends at 0x%06lx, log starts at 0x%06lx\n",
               (unsigned long)binary_end, (unsigned long)REGION_OFFSET);
        stats.enabled = false;
        return false;
    }
    stats.enabled = true;
    stats.restored = plog_mount(&log_state, &flash_ops, PERSIST_SECTORS, out);
    (void)plog_maintain(&log_state, PERSIST_ERASE_AHEAD, PERSIST_ERASE_AHEAD);
    return stats.restored;
}

bool persist_save(const persist_data_t *data)
{
    if (!stats.enabled) {
        return false;
    }
    return plog_save(&log_state, data);
}

uint32_t persist_idle_maintenance(void)
{
    if (!stats.enabled) {
        return 0U;
    }
    return plog_maintain(&log_state, PERSIST_ERASE_AHEAD, PERSIST_ERASE_AHEAD);
}

uint32_t persist_top_up(void)
{
    if (!stats.enabled) {
        return 0U;
    }
    return plog_top_up(&log_state, PERSIST_LOW_FREE_PAGES, PERSIST_ERASE_AHEAD);
}

persist_stats_t persist_stats(void)
{
    stats.free_pages = plog_free_pages(&log_state);
    stats.newest_seq = log_state.newest_seq;
    stats.log = log_state.stats;
    return stats;
}
