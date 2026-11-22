/* host tests: xp, persist log, reaction player, motion player */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "lockina_config.h"
#include "motion_player.h"
#include "persist_log.h"
#include "reaction_player.h"
#include "xp.h"

#define MIN_US 60000000ULL

/* ------------------------------------------------------------ xp */

static void test_xp(void)
{
    xp_state_t s;
    uint32_t ev;

    xp_init(&s, 0U, 0U, 0U);
    assert(xp_add_confirmed_us(&s, MIN_US) == XP_EVT_NONE);   /* no session yet */
    xp_session_start(&s);
    assert(s.sessions == 1U);

    /* 59 s then 1 s = exactly one xp, nothing lost between chunks */
    assert(xp_add_confirmed_us(&s, 59000000ULL) == XP_EVT_NONE);
    ev = xp_add_confirmed_us(&s, 1000000ULL);
    assert((ev & XP_EVT_GAINED) != 0U && s.xp == 1U);
    assert(s.total_study_s == 60U);

    /* odd-sized chunks still land on the right minute */
    for (int i = 0; i < 580; ++i) {
        (void)xp_add_confirmed_us(&s, 100000ULL);   /* 58 s */
    }
    assert(s.xp == 1U);
    ev = xp_add_confirmed_us(&s, 2000000ULL);
    assert(s.xp == 2U && (ev & XP_EVT_GAINED) != 0U);

    /* cue at 30 session xp, save every 10, level-up at 60 */
    ev = xp_add_confirmed_us(&s, 8U * MIN_US);
    assert(s.xp == 10U && (ev & XP_EVT_SAVE_DUE) != 0U && (ev & XP_EVT_CUE) == 0U);
    ev = xp_add_confirmed_us(&s, 20U * MIN_US);
    assert(s.xp == 30U && (ev & XP_EVT_CUE) != 0U);
    assert(xp_level(s.xp) == 1U);
    ev = xp_add_confirmed_us(&s, 30U * MIN_US);
    assert(s.xp == 60U && (ev & XP_EVT_LEVEL_UP) != 0U && (ev & XP_EVT_CUE) != 0U);
    assert(xp_level(60U) == 2U && xp_into_level(61U) == 1U);

    /* part-minute dropped at session end, never carried over */
    (void)xp_add_confirmed_us(&s, 45000000ULL);
    xp_session_end(&s);
    xp_session_start(&s);
    (void)xp_add_confirmed_us(&s, 30000000ULL);
    assert(s.xp == 60U && s.sessions == 2U);

    /* cap: lands on XP_MAX and stays */
    xp_init(&s, XP_MAX - 1U, 0U, 0U);
    xp_session_start(&s);
    ev = xp_add_confirmed_us(&s, 3U * MIN_US);
    assert(s.xp == XP_MAX && (ev & XP_EVT_CAPPED) != 0U);
    ev = xp_add_confirmed_us(&s, MIN_US);
    assert(s.xp == XP_MAX && (ev & XP_EVT_GAINED) == 0U);

    /* corrupt restore gets clamped */
    xp_init(&s, 0xFFFFFFFFU, 0U, 0U);
    assert(s.xp == XP_MAX);
    puts("xp ok");
}

/* ------------------------------------------------------------ fake nor flash */

#define SECTORS 16U
static uint8_t flash_mem[SECTORS * PLOG_SECTOR_SIZE];
static uint32_t erase_count[SECTORS];
static int torn_bytes = -1;   /* >= 0: next program stops after this many bytes */

static const uint8_t *fake_read(void *ctx, uint32_t page)
{
    (void)ctx;
    return &flash_mem[page * PLOG_PAGE_SIZE];
}

static bool fake_program(void *ctx, uint32_t page, const uint8_t *data)
{
    (void)ctx;
    uint32_t n = (torn_bytes >= 0) ? (uint32_t)torn_bytes : PLOG_PAGE_SIZE;
    torn_bytes = -1;
    for (uint32_t i = 0U; i < n; ++i) {
        flash_mem[(page * PLOG_PAGE_SIZE) + i] &= data[i];   /* nor: 1 -> 0 only */
    }
    return true;
}

static bool fake_erase(void *ctx, uint32_t sector)
{
    (void)ctx;
    memset(&flash_mem[sector * PLOG_SECTOR_SIZE], 0xFF, PLOG_SECTOR_SIZE);
    ++erase_count[sector];
    return true;
}

static const plog_flash_t fake = {fake_read, fake_program, fake_erase, NULL};

static persist_data_t rec(uint32_t xp)
{
    persist_data_t d = {xp, xp * 60U, 1U, PERSIST_SETTING_PHOTOS,
                        (uint8_t)PERSIST_REASON_PERIODIC};
    return d;
}

static void test_persist(void)
{
    plog_t log;
    persist_data_t out;

    /* garbage from an old firmware in the region, never erased */
    memset(flash_mem, 0xA5, sizeof flash_mem);
    assert(!plog_mount(&log, &fake, SECTORS, &out));
    assert(log.stats.bad_pages_seen == SECTORS * PLOG_PAGES_PER_SECTOR);
    assert(plog_free_pages(&log) == 0U);
    persist_data_t d = rec(1U);
    assert(!plog_save(&log, &d) && log.stats.save_no_space == 1U);

    assert(plog_maintain(&log, PERSIST_ERASE_AHEAD, PERSIST_ERASE_AHEAD) == 4U);
    assert(plog_free_pages(&log) == 4U * PLOG_PAGES_PER_SECTOR);

    /* 64 saves fit, the 65th needs maintenance first */
    for (uint32_t i = 1U; i <= 64U; ++i) {
        d = rec(i);
        assert(plog_save(&log, &d));
    }
    d = rec(65U);
    assert(!plog_save(&log, &d));
    assert(plog_mount(&log, &fake, SECTORS, &out) && out.xp == 64U);
    assert(out.settings == PERSIST_SETTING_PHOTOS && out.total_study_s == 64U * 60U);

    /* wrap the ring several times, maintaining every 20 saves like IDLE_END would */
    uint32_t xp = 64U;
    for (uint32_t round = 0U; round < 60U; ++round) {
        uint32_t newest_sector = log.newest_page / PLOG_PAGES_PER_SECTOR;
        uint32_t before = erase_count[newest_sector];
        (void)plog_maintain(&log, PERSIST_ERASE_AHEAD, PERSIST_ERASE_AHEAD);
        assert(erase_count[newest_sector] == before);   /* never the newest's sector */
        for (uint32_t i = 0U; i < 20U; ++i) {
            d = rec(++xp);
            assert(plog_save(&log, &d));
        }
        assert(plog_mount(&log, &fake, SECTORS, &out) && out.xp == xp);
    }
    /* wear spread over the whole ring */
    for (uint32_t s = 0U; s < SECTORS; ++s) {
        assert(erase_count[s] >= 4U);
    }

    /* torn write: power dies mid-program -> previous record survives */
    (void)plog_maintain(&log, PERSIST_ERASE_AHEAD, PERSIST_ERASE_AHEAD);
    torn_bytes = 100;
    d = rec(xp + 1U);
    assert(plog_save(&log, &d));   /* verify fails, second try lands on the next page */
    assert(log.stats.save_verify_fail == 1U);
    assert(plog_mount(&log, &fake, SECTORS, &out) && out.xp == xp + 1U);
    assert(log.stats.bad_pages_seen == 1U);

    torn_bytes = 100;
    uint32_t keep = out.xp;
    d = rec(keep + 1U);
    /* simulate the reset before the retry: tear, then remount */
    {
        uint8_t page[PLOG_PAGE_SIZE];
        plog_encode(&d, log.newest_seq + 1U, page);
        (void)fake_program(NULL, log.next_page, page);
    }
    assert(plog_mount(&log, &fake, SECTORS, &out) && out.xp == keep);

    /* bit rot in the newest record -> falls back one */
    flash_mem[(log.newest_page * PLOG_PAGE_SIZE) + 13U] ^= 0x01U;
    assert(plog_mount(&log, &fake, SECTORS, &out) && out.xp == keep - 1U);

    /* long sitting, no IDLE_END: top-up alone keeps every save landing.
     * before plog_top_up the 65th save failed with save_no_space
     */
    memset(flash_mem, 0xFF, sizeof flash_mem);
    (void)plog_mount(&log, &fake, SECTORS, &out);
    (void)plog_maintain(&log, PERSIST_ERASE_AHEAD, PERSIST_ERASE_AHEAD);
    for (uint32_t i = 1U; i <= 2000U; ++i) {
        uint32_t newest_sector = log.newest_page / PLOG_PAGES_PER_SECTOR;
        uint32_t before = erase_count[newest_sector];
        uint32_t topped = plog_top_up(&log, PERSIST_LOW_FREE_PAGES,
                                      PERSIST_ERASE_AHEAD);
        assert(topped <= 1U);
        assert(!log.have_newest || (erase_count[newest_sector] == before));
        assert(plog_free_pages(&log) > PERSIST_LOW_FREE_PAGES);
        d = rec(i);
        assert(plog_save(&log, &d));
    }
    assert(log.stats.save_no_space == 0U);
    assert(plog_mount(&log, &fake, SECTORS, &out) && out.xp == 2000U);
    /* plenty of room: no erase */
    assert(plog_top_up(&log, 0U, PERSIST_ERASE_AHEAD) == 0U);

    /* crc sanity: standard check value */
    assert(plog_crc32((const uint8_t *)"123456789", 9U) == 0xCBF43926UL);
    puts("persist ok");
}

/* ------------------------------------------------------------ players */

static void test_reaction_player(void)
{
    static const reaction_step_t a_steps[] = {
        {1000U, 1U, 2U, 3U, 100U}, {0U, 0U, 0U, 0U, 50U}
    };
    static const reaction_step_t b_steps[] = {{500U, 9U, 9U, 9U, 10U}};
    static const reaction_script_t low = {a_steps, 2U, 1U};
    static const reaction_script_t high = {b_steps, 1U, 3U};
    reaction_player_t p;
    const reaction_step_t *st = NULL;

    reaction_player_init(&p);
    assert(reaction_player_poll(&p, 0U, &st) == RP_IDLE);
    assert(reaction_player_start(&p, &low));
    assert(reaction_player_poll(&p, 1000U, &st) == RP_APPLY && st->freq_hz == 1000U);
    assert(reaction_player_poll(&p, 100999U, &st) == RP_IDLE);
    assert(reaction_player_poll(&p, 101000U, &st) == RP_APPLY && st->freq_hz == 0U);
    assert(reaction_player_poll(&p, 151000U, &st) == RP_DONE);
    assert(!reaction_player_busy(&p));

    assert(reaction_player_start(&p, &high));
    assert(!reaction_player_start(&p, &low));   /* lower priority can't interrupt */
    (void)reaction_player_poll(&p, 0U, &st);
    assert(reaction_player_poll(&p, 10000U, &st) == RP_DONE);
    assert(reaction_player_start(&p, &low));
    puts("reaction player ok");
}

static void test_motion_player(void)
{
    static const motion_key_t keys[] = {{100, 60U, 50U}, {0, 60U, 0U}};
    static const motion_script_t script = {keys, 2U};
    motion_player_t p;
    const motion_key_t *k = NULL;

    motion_player_init(&p);
    motion_player_start(&p, &script);
    assert(motion_player_poll(&p, 0U, false, &k) == MP_MOVE && k->ddeg == 100);
    assert(motion_player_poll(&p, 10U, true, &k) == MP_IDLE);   /* still ramping */
    assert(motion_player_poll(&p, 20000U, false, &k) == MP_IDLE);   /* hold starts */
    assert(motion_player_poll(&p, 69999U, false, &k) == MP_IDLE);
    assert(motion_player_poll(&p, 70000U, false, &k) == MP_MOVE && k->ddeg == 0);
    assert(motion_player_poll(&p, 80000U, true, &k) == MP_IDLE);
    assert(motion_player_poll(&p, 90000U, false, &k) == MP_IDLE);
    assert(motion_player_poll(&p, 90000U, false, &k) == MP_DONE);
    assert(!motion_player_busy(&p));

    motion_player_start(&p, &script);
    motion_player_stop(&p);
    assert(motion_player_poll(&p, 0U, false, &k) == MP_IDLE);
    puts("motion player ok");
}

int main(void)
{
    test_xp();
    test_persist();
    test_reaction_player();
    test_motion_player();
    puts("all olivia module tests passed");
    return 0;
}
