#include <stddef.h>

#include "persist_log.h"

/* layout: magic 0, version 4, len 6, seq 8, xp 12, study_s 16, sessions 20,
 * settings 24, reason 28, zero pad to 252, crc32 252
 */
#define OFF_MAGIC     0U
#define OFF_VERSION   4U
#define OFF_LEN       6U
#define OFF_SEQ       8U
#define OFF_XP        12U
#define OFF_STUDY     16U
#define OFF_SESSIONS  20U
#define OFF_SETTINGS  24U
#define OFF_REASON    28U
#define PAYLOAD_LEN   29U
#define OFF_CRC       (PLOG_PAGE_SIZE - 4U)

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
        | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

uint32_t plog_crc32(const uint8_t *data, uint32_t length)
{
    /* bitwise crc-32 - 256 B at boot only, a table isn't worth 1 KB of flash */
    uint32_t crc = 0xFFFFFFFFUL;
    for (uint32_t i = 0U; i < length; ++i) {
        crc ^= data[i];
        for (uint32_t bit = 0U; bit < 8U; ++bit) {
            uint32_t mask = (uint32_t)(-(int32_t)(crc & 1U));
            crc = (crc >> 1) ^ (0xEDB88320UL & mask);
        }
    }
    return ~crc;
}

void plog_encode(const persist_data_t *data, uint32_t seq, uint8_t *page)
{
    for (uint32_t i = 0U; i < PLOG_PAGE_SIZE; ++i) {
        page[i] = 0U;
    }
    put32(&page[OFF_MAGIC], PLOG_MAGIC);
    page[OFF_VERSION] = (uint8_t)PLOG_VERSION;
    page[OFF_LEN] = (uint8_t)PAYLOAD_LEN;
    put32(&page[OFF_SEQ], seq);
    put32(&page[OFF_XP], data->xp);
    put32(&page[OFF_STUDY], data->total_study_s);
    put32(&page[OFF_SESSIONS], data->sessions);
    put32(&page[OFF_SETTINGS], data->settings);
    page[OFF_REASON] = data->reason;
    put32(&page[OFF_CRC], plog_crc32(page, OFF_CRC));
}

bool plog_decode(const uint8_t *page, persist_data_t *data, uint32_t *seq)
{
    if ((get32(&page[OFF_MAGIC]) != PLOG_MAGIC)
        || (page[OFF_VERSION] != (uint8_t)PLOG_VERSION)
        || (page[OFF_LEN] != (uint8_t)PAYLOAD_LEN)
        || (get32(&page[OFF_CRC]) != plog_crc32(page, OFF_CRC))) {
        return false;
    }
    *seq = get32(&page[OFF_SEQ]);
    data->xp = get32(&page[OFF_XP]);
    data->total_study_s = get32(&page[OFF_STUDY]);
    data->sessions = get32(&page[OFF_SESSIONS]);
    data->settings = get32(&page[OFF_SETTINGS]);
    data->reason = page[OFF_REASON];
    return true;
}

static bool page_erased(const plog_t *log, uint32_t page)
{
    const uint8_t *bytes = log->flash->read(log->flash->ctx, page);
    for (uint32_t i = 0U; i < PLOG_PAGE_SIZE; ++i) {
        if (bytes[i] != 0xFFU) {
            return false;
        }
    }
    return true;
}

static bool sector_erased(const plog_t *log, uint32_t sector)
{
    uint32_t first = sector * PLOG_PAGES_PER_SECTOR;
    for (uint32_t p = first; p < (first + PLOG_PAGES_PER_SECTOR); ++p) {
        if (!page_erased(log, p)) {
            return false;
        }
    }
    return true;
}

static void count_free(plog_t *log)
{
    log->free_pages = 0U;
    for (uint32_t page = 0U; page < log->pages; ++page) {
        if (page_erased(log, page)) {
            ++log->free_pages;
        }
    }
}

static void find_next_from(plog_t *log, uint32_t start)
{
    log->have_next = false;
    for (uint32_t step = 0U; step < log->pages; ++step) {
        uint32_t page = (start + step) % log->pages;
        if (page_erased(log, page)) {
            log->next_page = page;
            log->have_next = true;
            return;
        }
    }
}

static void find_next(plog_t *log)
{
    find_next_from(log, log->have_newest ? (log->newest_page + 1U) : 0U);
}

bool plog_mount(plog_t *log, const plog_flash_t *flash, uint32_t sectors,
                persist_data_t *out)
{
    log->flash = flash;
    log->sectors = sectors;
    log->pages = sectors * PLOG_PAGES_PER_SECTOR;
    log->have_newest = false;
    log->newest_page = 0U;
    log->newest_seq = 0U;
    log->stats = (plog_stats_t){0};

    for (uint32_t page = 0U; page < log->pages; ++page) {
        persist_data_t data;
        uint32_t seq = 0U;
        const uint8_t *bytes = flash->read(flash->ctx, page);
        if (plog_decode(bytes, &data, &seq)) {
            if (!log->have_newest || (seq > log->newest_seq)) {
                log->have_newest = true;
                log->newest_seq = seq;
                log->newest_page = page;
                *out = data;
            }
        } else if (!page_erased(log, page)) {
            ++log->stats.bad_pages_seen;
        }
    }
    find_next(log);
    count_free(log);
    return log->have_newest;
}

uint32_t plog_maintain(plog_t *log, uint32_t erase_ahead, uint32_t max_erases)
{
    uint32_t erased = 0U;
    uint32_t base = log->have_newest
        ? (log->newest_page / PLOG_PAGES_PER_SECTOR) : (log->sectors - 1U);
    uint32_t newest_sector = base;

    if (erase_ahead >= log->sectors) {
        erase_ahead = log->sectors - 1U;
    }
    for (uint32_t k = 1U; (k <= erase_ahead) && (erased < max_erases); ++k) {
        uint32_t sector = (base + k) % log->sectors;
        if (log->have_newest && (sector == newest_sector)) {
            break;
        }
        if (sector_erased(log, sector)) {
            continue;
        }
        if (log->flash->erase(log->flash->ctx, sector)) {
            ++erased;
            ++log->stats.erases;
        }
    }
    find_next(log);
    count_free(log);
    return erased;
}

uint32_t plog_top_up(plog_t *log, uint32_t low_free_pages, uint32_t erase_ahead)
{
    if (log->free_pages > low_free_pages) {
        return 0U;
    }
    return plog_maintain(log, erase_ahead, 1U);
}

bool plog_save(plog_t *log, const persist_data_t *data)
{
    static uint8_t page_buf[PLOG_PAGE_SIZE];

    /* two tries - a page that fails verify is burnt until its sector is erased */
    for (uint32_t attempt = 0U; attempt < 2U; ++attempt) {
        if (!log->have_next) {
            ++log->stats.save_no_space;
            return false;
        }
        uint32_t seq = log->have_newest ? (log->newest_seq + 1U) : 1U;
        uint32_t page = log->next_page;
        plog_encode(data, seq, page_buf);

        persist_data_t check;
        uint32_t check_seq = 0U;
        bool ok = log->flash->program(log->flash->ctx, page, page_buf)
            && plog_decode(log->flash->read(log->flash->ctx, page), &check,
                           &check_seq)
            && (check_seq == seq);
        if (ok) {
            log->have_newest = true;
            log->newest_seq = seq;
            log->newest_page = page;
            ++log->stats.saves;
            if (log->free_pages > 0U) {
                --log->free_pages;
            }
            find_next(log);
            return true;
        }
        ++log->stats.save_verify_fail;
        /* burnt page stays burnt until its sector is erased - move past it */
        if (log->free_pages > 0U) {
            --log->free_pages;
        }
        find_next_from(log, page + 1U);
    }
    return false;
}

uint32_t plog_free_pages(const plog_t *log)
{
    return log->free_pages;
}
