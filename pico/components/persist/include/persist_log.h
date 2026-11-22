#ifndef PERSIST_LOG_H
#define PERSIST_LOG_H

/* append-only record log over raw flash pages - pure logic, flash goes through
 * the ops table so the host tests can run it on a ram fake.
 * newest record = highest seq, wherever it sits. torn pages fail the crc and get skipped.
 * saves never erase. plog_maintain erases ahead at BOOT / IDLE_END, plog_top_up
 * erases one sector mid-session when the free pages run low.
 * one sector stalls the whole rp2040 for ~34 ms (P7).
 */

#include <stdbool.h>
#include <stdint.h>

#define PLOG_PAGE_SIZE          256U
#define PLOG_SECTOR_SIZE        4096U
#define PLOG_PAGES_PER_SECTOR   (PLOG_SECTOR_SIZE / PLOG_PAGE_SIZE)
#define PLOG_MAGIC              0x31584B4CUL   /* "LKX1" */
#define PLOG_VERSION            1U

typedef enum {
    PERSIST_REASON_BOOT = 0,
    PERSIST_REASON_PERIODIC,
    PERSIST_REASON_LEVEL_UP,
    PERSIST_REASON_AWAY,
    PERSIST_REASON_IDLE_END,
    PERSIST_REASON_MANUAL
} persist_reason_t;

#define PERSIST_SETTING_PHOTOS  0x01U   /* FR18, off by default */

typedef struct {
    uint32_t xp;
    uint32_t total_study_s;
    uint32_t sessions;
    uint32_t settings;
    uint8_t  reason;
} persist_data_t;

typedef struct {
    const uint8_t *(*read)(void *ctx, uint32_t page);
    bool (*program)(void *ctx, uint32_t page, const uint8_t *data);
    bool (*erase)(void *ctx, uint32_t sector);
    void *ctx;
} plog_flash_t;

typedef struct {
    uint32_t saves;
    uint32_t save_no_space;     /* ran out of pre-erased pages - maintenance overdue */
    uint32_t save_verify_fail;
    uint32_t erases;
    uint32_t bad_pages_seen;    /* written but invalid at mount - torn writes */
} plog_stats_t;

typedef struct {
    const plog_flash_t *flash;
    uint32_t sectors;
    uint32_t pages;
    bool     have_newest;
    uint32_t newest_page;
    uint32_t newest_seq;
    bool     have_next;
    uint32_t next_page;
    uint32_t free_pages;   /* cached - a full rescan is 64 KB of xip reads */
    plog_stats_t stats;
} plog_t;

/* fixed little-endian layout, never memcpy the struct - padding and endianness bite */
void plog_encode(const persist_data_t *data, uint32_t seq, uint8_t *page);
bool plog_decode(const uint8_t *page, persist_data_t *data, uint32_t *seq);
uint32_t plog_crc32(const uint8_t *data, uint32_t length);

/* scans every page. true + *out filled if any valid record exists */
bool plog_mount(plog_t *log, const plog_flash_t *flash, uint32_t sectors,
                persist_data_t *out);

/* erases up to max_erases of the PERSIST_ERASE_AHEAD sectors after the newest.
 * never touches the sector holding the newest record. returns sectors erased
 */
uint32_t plog_maintain(plog_t *log, uint32_t erase_ahead, uint32_t max_erases);

/* mid-session top-up: one sector erased only once free pages <= low_free_pages.
 * long sessions never hit IDLE_END, so without this the 65th save in a
 * sitting failed with save_no_space. returns sectors erased (0 or 1)
 */
uint32_t plog_top_up(plog_t *log, uint32_t low_free_pages, uint32_t erase_ahead);

bool plog_save(plog_t *log, const persist_data_t *data);

/* erased pages left - saves possible before the next maintenance */
uint32_t plog_free_pages(const plog_t *log);

#endif /* PERSIST_LOG_H */
