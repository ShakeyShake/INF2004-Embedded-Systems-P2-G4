/* LOCKINA reactions demo (Olivia Lam): xp + level, flash persistence,
 * buzzer/led reactions, scripted servo moves and the expression artwork.
 *
 * stand-in for control_task until Shi Qi's state machine lands - the
 * modules are the real ones, the session logic here is demo-only.
 *
 *   touch          next expression (happy / neutral / upset) + its reaction
 *                  in ENDED: start a new session
 *   A press        pause / resume (pause = AWAY save, servo blocked)
 *   A hold 3 s     end session: IDLE_END save + flash maintenance
 *   B press        play the next reaction in the test list
 *   B hold 1 s     radar tracking on / off (on at boot)
 *
 * tracking has priority over reaction moves: a tracking move cancels the
 * reaction move, and reaction moves wiggle around the tracked heading.
 * paused = away, so tracking stops too (NFR16).
 *
 * DEMO_SPEEDUP 60 -> 1 s of real time counts as 1 min of study.
 * one REACT line per second on usb serial, one SAVE line per save.
 */
#include <inttypes.h>
#include <stdio.h>

#include "pico/stdlib.h"

#include "buttons.h"
#include "display.h"
#include "event_queue.h"
#include "feedback.h"
#include "gfx.h"
#include "health.h"
#include "lockina_config.h"
#include "motion.h"
#include "persist.h"
#include "radar.h"
#include "reactions.h"
#include "servo.h"
#include "touch.h"
#include "tracker.h"
#include "xp.h"

#include "expression_images.h"

/* set to 1 for real time. 60 makes a level-up a 1 minute wait instead of an hour */
#define DEMO_SPEEDUP      60U
#define STATUS_PERIOD_US  1000000U
#define LABEL_SHOW_US     2000000U
#define B_HOLD_US         1000000U

#define DIGIT_COLOUR      0x3808U   /* same maroon as the artwork outlines */

typedef enum {
    DEMO_STUDYING = 0,
    DEMO_PAUSED,
    DEMO_ENDED
} demo_state_t;

typedef enum {
    EXPR_HAPPY = 0,
    EXPR_NEUTRAL,
    EXPR_UPSET,
    EXPR_COUNT
} expr_t;

typedef struct {
    const uint16_t *image;
    reaction_id_t reaction;
    const char *name;
    uint16_t xp_x;
    uint16_t level_x;
} expr_view_t;

/* number positions measured off the artwork, 07 has a slightly wider "XP:" gap */
static const expr_view_t views[EXPR_COUNT] = {
    [EXPR_HAPPY] = {expr_happy_image, REACT_HAPPY, "happy", 130U, 157U},
    [EXPR_NEUTRAL] = {expr_neutral_image, REACT_NEUTRAL, "neutral", 134U, 160U},
    [EXPR_UPSET] = {expr_upset_image, REACT_UPSET, "upset", 134U, 160U},
};

#define XP_Y     175U
#define LEVEL_Y  202U

static const char *const state_names[] = {"studying", "paused", "ended"};

typedef struct {
    demo_state_t state;
    expr_t expr;
    uint32_t shown_xp;
    uint32_t shown_level;
    const char *label;          /* test reaction name, top-left */
    uint64_t label_until_us;
} view_t;

static view_t view;
static xp_state_t xp;
static uint32_t settings;
static tracker_t trk;
static bool tracking_on = true;

/* same tuning as the base demo - keep both in lockina_config.h, not here */
static tracker_cfg_t tracker_config(void)
{
    tracker_cfg_t cfg;
    cfg.min_range_mm = MIN_RANGE_MM;
    cfg.max_range_mm = MAX_RANGE_MM;
    cfg.speed_min_cm_s = SPEED_MIN_CM_S;
    cfg.radar_sign = RADAR_TO_PAN_SIGN;
    cfg.radar_offset_ddeg = RADAR_TO_PAN_OFFSET_DDEG;
    cfg.limit_ddeg = SERVO_PAN_LIMIT_DDEG;
    cfg.deadband_ddeg = TRACK_DEADBAND_DDEG;
    cfg.min_samples = TRACK_MIN_SAMPLES;
    cfg.confirm_windows = TRACK_CONFIRM_WINDOWS;
    cfg.period_us = TRACK_PERIOD_MS * 1000U;
    cfg.settle_us = SETTLE_MS * 1000U;
    cfg.return_us = RETURN_CENTRE_MS * 1000U;
    cfg.return_enabled = (RETURN_CENTRE_ENABLED != 0);
    return cfg;
}

/* ------------------------------------------------------------ drawing */

static const uint8_t digit_rows[10][7] = {
    {14U, 17U, 19U, 21U, 25U, 17U, 14U}, {4U, 12U, 4U, 4U, 4U, 4U, 14U},
    {14U, 17U, 1U, 2U, 4U, 8U, 31U},     {30U, 1U, 1U, 14U, 1U, 1U, 30U},
    {2U, 6U, 10U, 18U, 31U, 2U, 2U},     {31U, 16U, 16U, 30U, 1U, 1U, 30U},
    {14U, 16U, 16U, 30U, 17U, 17U, 14U}, {31U, 1U, 2U, 4U, 8U, 8U, 8U},
    {14U, 17U, 17U, 14U, 17U, 17U, 14U}, {14U, 17U, 17U, 15U, 1U, 1U, 14U}
};

static void draw_number(uint16_t *pixels, uint16_t y0, uint16_t rows,
                        uint32_t x, uint32_t y, uint32_t value)
{
    char text[11];
    int len = snprintf(text, sizeof text, "%" PRIu32, value);
    /* 4+ digits overflow the xp box at scale 3 */
    uint32_t s = (len > 3) ? 2U : 3U;
    if (len > 3) {
        y += 3U;
    }

    for (int i = 0; i < len; ++i, x += 6U * s) {
        const uint8_t *glyph = digit_rows[text[i] - '0'];
        for (uint32_t dy = 0U; dy < (7U * s); ++dy) {
            uint32_t sy = y + dy;
            if ((sy < y0) || (sy >= ((uint32_t)y0 + rows))) {
                continue;
            }
            uint8_t bits = glyph[dy / s];
            for (uint32_t dx = 0U; dx < (5U * s); ++dx) {
                if (((x + dx) < DISPLAY_WIDTH)
                    && ((bits & (1U << (4U - (dx / s)))) != 0U)) {
                    pixels[((sy - y0) * DISPLAY_WIDTH) + x + dx] = DIGIT_COLOUR;
                }
            }
        }
    }
}

static void render(uint16_t *pixels, uint16_t y0, uint16_t rows, void *ctx)
{
    const view_t *v = (const view_t *)ctx;
    const expr_view_t *ev = &views[v->expr];
    const uint16_t *src = &ev->image[(uint32_t)y0 * DISPLAY_WIDTH];

    for (uint32_t i = 0U; i < ((uint32_t)rows * DISPLAY_WIDTH); ++i) {
        pixels[i] = src[i];
    }

    gfx_strip_t strip = {pixels, y0, rows};
    draw_number(pixels, y0, rows, ev->xp_x, XP_Y, v->shown_xp);
    draw_number(pixels, y0, rows, ev->level_x, LEVEL_Y, v->shown_level);

    if (v->state == DEMO_PAUSED) {
        gfx_rect(&strip, 20, 100, 200, 36, GFX_RGB(200U, 90U, 0U));
        (void)gfx_text(&strip, 48, 104, "PAUSED", GFX_WHITE, 2);
        (void)gfx_text(&strip, 48, 122, "press A to resume", GFX_WHITE, 1);
    } else if (v->state == DEMO_ENDED) {
        gfx_rect(&strip, 20, 100, 200, 36, GFX_RGB(110U, 0U, 200U));
        (void)gfx_text(&strip, 30, 104, "SESSION ENDED", GFX_WHITE, 2);
        (void)gfx_text(&strip, 48, 122, "tap to start again", GFX_WHITE, 1);
    } else {
        /* barr-c wants the final else */
    }

    if (v->label != NULL) {
        gfx_rect(&strip, 0, 0, 240, 10, GFX_BLACK);
        (void)gfx_text(&strip, 2, 1, v->label, GFX_YELLOW, 1);
    }
}

static void redraw(void)
{
    display_invalidate(DISPLAY_ALL_STRIPS);
}

/* only the number band changes on an xp tick - full redraws would starve touch feedback */
static void refresh_numbers(void)
{
    uint32_t level = xp_level(xp.xp);
    if ((xp.xp != view.shown_xp) || (level != view.shown_level)) {
        view.shown_xp = xp.xp;
        view.shown_level = level;
        display_invalidate_rows(XP_Y, (LEVEL_Y + 21U) - XP_Y);
    }
}

/* ------------------------------------------------------------ session */

static const char *reason_name(persist_reason_t reason)
{
    static const char *const names[] = {
        "boot", "periodic", "level_up", "away", "idle_end", "manual"
    };
    return ((unsigned int)reason <= (unsigned int)PERSIST_REASON_MANUAL)
        ? names[reason] : "?";
}

static void save(persist_reason_t reason)
{
    persist_data_t data = {xp.xp, xp.total_study_s, xp.sessions, settings,
                           (uint8_t)reason};
    bool ok = persist_save(&data);
    persist_stats_t st = persist_stats();
    printf("SAVE reason=%s ok=%d seq=%" PRIu32 " xp=%" PRIu32 " us=%" PRIu32
           " free_pages=%" PRIu32 "\n", reason_name(reason), ok ? 1 : 0,
           st.newest_seq, xp.xp, st.last_save_us, st.free_pages);
    if (!ok) {
        (void)reactions_play(REACT_ERROR);
    }
}

static void set_state(demo_state_t state)
{
    view.state = state;
    if (state == DEMO_STUDYING) {
        motion_set_allowed(true);
        reactions_set_idle_colour(0U, 60U, 0U);
    } else if (state == DEMO_PAUSED) {
        /* NFR16 - nothing moves while the student is away */
        motion_set_allowed(false);
        reactions_set_idle_colour(120U, 50U, 0U);
    } else {
        motion_set_allowed(true);
        reactions_set_idle_colour(50U, 0U, 90U);
    }
    redraw();
}

static void start_session(void)
{
    xp_session_start(&xp);
    set_state(DEMO_STUDYING);
    (void)reactions_play(REACT_GREET);
}

static void end_session(void)
{
    xp_session_end(&xp);
    set_state(DEMO_ENDED);
    save(PERSIST_REASON_IDLE_END);
    uint32_t erased = persist_idle_maintenance();
    persist_stats_t st = persist_stats();
    printf("IDLE_END maintenance erased=%" PRIu32 " erase_us=%" PRIu32
           " free_pages=%" PRIu32 "\n", erased, st.last_erase_us,
           st.free_pages);
    (void)reactions_play(REACT_SESSION_END);
}

static void handle_xp_events(uint32_t events)
{
    if ((events & XP_EVT_LEVEL_UP) != 0U) {
        (void)reactions_play(REACT_LEVEL_UP);
        save(PERSIST_REASON_LEVEL_UP);
    } else if ((events & XP_EVT_SAVE_DUE) != 0U) {
        save(PERSIST_REASON_PERIODIC);
    } else {
        /* barr-c wants the final else */
    }
    if ((events & XP_EVT_CUE) != 0U) {
        /* level-up outranks the cue - if it's playing the cue is just skipped */
        (void)reactions_play(REACT_CUE);
    }
    if ((events & XP_EVT_GAINED) != 0U) {
        refresh_numbers();
    }
}

static void show_label(const char *text, uint64_t now_us)
{
    view.label = text;
    view.label_until_us = now_us + LABEL_SHOW_US;
    display_invalidate(1U);
}

static void handle_event(const event_t *ev, uint64_t now_us,
                         bool *a_hold_fired, reaction_id_t *next_test,
                         uint64_t *b_down_us)
{
    if (ev->type == EV_TOUCH_PRESS) {
        if (view.state == DEMO_ENDED) {
            start_session();
        } else {
            view.expr = (expr_t)(((uint32_t)view.expr + 1U) % EXPR_COUNT);
            (void)reactions_play(views[view.expr].reaction);
            redraw();
        }
    } else if (ev->type == EV_BUTTON_A_HOLD) {
        *a_hold_fired = true;
        if (view.state != DEMO_ENDED) {
            end_session();
        }
    } else if ((ev->type == EV_BUTTON_RELEASE) && (ev->arg == BUTTON_A)) {
        /* act on release so a 3 s hold doesn't also toggle pause */
        if (!*a_hold_fired) {
            if (view.state == DEMO_STUDYING) {
                set_state(DEMO_PAUSED);
                (void)reactions_play(REACT_AWAY);
                save(PERSIST_REASON_AWAY);
            } else if (view.state == DEMO_PAUSED) {
                set_state(DEMO_STUDYING);
                (void)reactions_play(REACT_RESUME);
            } else {
                /* barr-c wants the final else */
            }
        }
        *a_hold_fired = false;
    } else if ((ev->type == EV_BUTTON_PRESS) && (ev->arg == BUTTON_B)) {
        *b_down_us = now_us;
    } else if ((ev->type == EV_BUTTON_RELEASE) && (ev->arg == BUTTON_B)) {
        /* buttons.c only does a hold event for A - time B here */
        if ((now_us - *b_down_us) >= B_HOLD_US) {
            tracking_on = !tracking_on;
            tracker_reset_window(&trk, now_us);
            show_label(tracking_on ? "tracking ON" : "tracking OFF", now_us);
            printf("TRACK %s\n", tracking_on ? "on" : "off");
        } else {
            (void)reactions_play(*next_test);
            show_label(reaction_name(*next_test), now_us);
            *next_test = (reaction_id_t)(((uint32_t)*next_test + 1U)
                                         % (uint32_t)REACT_COUNT);
        }
    } else {
        /* barr-c wants the final else */
    }
}

/* ------------------------------------------------------------ main */

int main(void)
{
    stdio_init_all();
    reset_info_t reset = health_boot();
    events_init();

    touch_init();
    buttons_init();
    radar_init();
    feedback_init();
    servo_init();
#if SERVO_PINS_CONFIRMED
    servo_cal_t pan_cal = servo_default_cal(SERVO_PAN);
    servo_attach(SERVO_PAN, SERVO_PAN_PIN, &pan_cal);
#endif
    motion_init();
    reactions_init();
    tracker_cfg_t trk_cfg = tracker_config();
    tracker_init(&trk, &trk_cfg, time_us_64());

    /* boot erase happens here, before the watchdog starts */
    persist_data_t saved;
    bool restored = persist_init(&saved);
    xp_init(&xp, saved.xp, saved.total_study_s, saved.sessions);
    settings = saved.settings;

    view.expr = EXPR_NEUTRAL;
    view.shown_xp = xp.xp;
    view.shown_level = xp_level(xp.xp);
    display_init(DISPLAY_SPI_HZ);
    display_set_renderer(render, &view);

    int app_health = health_register("reactions_demo");
    health_start_watchdog();
    start_session();

    bool a_hold_fired = false;
    uint64_t b_down_us = 0U;
    reaction_id_t next_test = REACT_GREET;
    bool boot_printed = false;
    uint64_t last_us = time_us_64();
    uint64_t next_status_us = last_us + STATUS_PERIOD_US;

    for (;;) {
        uint64_t now_us = time_us_64();
        health_checkin(app_health, now_us);

        touch_poll(now_us);
        buttons_poll(now_us);

        event_t ev;
        while (events_get(&ev)) {
            handle_event(&ev, now_us, &a_hold_fired, &next_test, &b_down_us);
        }

        if (view.state == DEMO_STUDYING) {
            handle_xp_events(xp_add_confirmed_us(&xp,
                (now_us - last_us) * (uint64_t)DEMO_SPEEDUP));
        }
        last_us = now_us;

        if ((view.label != NULL) && (now_us >= view.label_until_us)) {
            view.label = NULL;
            display_invalidate(1U);
        }

        radar_poll(now_us);
        /* any pan motion - tracking or a reaction wiggle - blanks the radar, it sees its own head move */
        bool moving = servo_moving(SERVO_PAN);
        if (moving) {
            tracker_note_motion(&trk, now_us);
        }
        ld2450_report_t report;
        while (radar_next_report(&report, NULL)) {
            tracker_feed(&trk, &report, moving, now_us);
        }
        if (tracking_on && (view.state == DEMO_STUDYING)) {
            int32_t target = 0;
            tracker_action_t action = tracker_decide(&trk, motion_heading(),
                                                     &target, now_us);
            if (action != TRACK_HOLD) {
                (void)motion_track_to(target);
            }
        }

        reactions_poll(now_us);
        motion_poll(now_us);
        servo_poll(now_us);
        feedback_poll(now_us);
        display_poll(now_us);
        health_poll(now_us);

        if (now_us >= next_status_us) {
            next_status_us += STATUS_PERIOD_US;
            persist_stats_t ps = persist_stats();
            health_stats_t hs = health_stats();
            /* usb cdc isn't up for the first second or two - print the boot line late */
            if (!boot_printed) {
                boot_printed = true;
                printf("BOOT reset=%s restored=%d xp=%" PRIu32 " level=%" PRIu32
                       " sessions=%" PRIu32 " region=0x%06" PRIX32
                       " bad_pages=%" PRIu32 " erases=%" PRIu32
                       " erase_us=%" PRIu32 "\n",
                       health_reset_name(reset.reason), restored ? 1 : 0,
                       saved.xp, xp_level(saved.xp), saved.sessions,
                       ps.region_offset, ps.log.bad_pages_seen, ps.log.erases,
                       ps.max_erase_us);
            }
            printf("REACT t=%" PRIu32 " state=%s expr=%s xp=%" PRIu32
                   " level=%" PRIu32 " session_s=%" PRIu32 " saves=%" PRIu32
                   " seq=%" PRIu32 " free_pages=%" PRIu32 " save_us_max=%" PRIu32
                   " motion=%d track=%s heading=%" PRId32 " target_x=%" PRId32
                   " target_y=%" PRId32 " radar_fps=%" PRIu32
                   " loop_max_us=%" PRIu32 "\n",
                   (uint32_t)(now_us / 1000000U), state_names[view.state],
                   views[view.expr].name, xp.xp, xp_level(xp.xp),
                   (uint32_t)(xp.session_us / 1000000U), ps.log.saves,
                   ps.newest_seq, ps.free_pages, ps.max_save_us,
                   motion_busy() ? 1 : 0, tracking_on ? "on" : "off",
                   motion_heading(), trk.last_x_mm, trk.last_y_mm,
                   radar_stats().fps, hs.loop_max_us);
            health_reset_loop_max();
        }
    }
}
