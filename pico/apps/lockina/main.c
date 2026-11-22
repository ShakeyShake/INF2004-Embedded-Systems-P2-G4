/* LOCKINA main firmware: every part running together.
 *
 * Session control (Shi Qi): components/session decides the state from
 * presence evidence and touches; this file feeds it and carries out what
 * it asks for with the team's modules:
 *   radar + tracker        presence, and the head turns toward movement
 *   XIAO link (Belle)      camera person detection, Telegram alert
 *   gesture (Olivia Ee)    coarse left/right turn, wave = happy reaction
 *   display art (Jia Shin) one picture per state, level-up banners
 *   xp, persist, reactions, motion (Olivia Lam)
 *
 *   touch          start / resume / start again; while studying: a pat
 *   A hold 3 s     end the session
 *   B press        head back to centre
 *   B hold 1 s     radar tracking on / off
 *
 * Built twice: lockina_main (real time) and lockina_main_fast
 * (LOCKINA_TIME_SCALE 60: one second of study counts as a minute and the
 * 5 and 30 minute time-outs take 5 and 30 seconds, for testing). The
 * 10 s absence window is always real time.
 *
 * One LOCKINA line per second on USB serial; STATE, SAVE, TRACK, GESTURE
 * and TELEGRAM lines as they happen.
 */
#include <inttypes.h>
#include <stdio.h>

#include "pico/stdlib.h"

#include "buttons.h"
#include "display.h"
#include "event_queue.h"
#include "feedback.h"
#include "gesture.h"
#include "gesture_confirm.h"
#include "gfx.h"
#include "gr10_30.h"
#include "health.h"
#include "link.h"
#include "lockina_config.h"
#include "motion.h"
#include "persist.h"
#include "radar.h"
#include "radar_presence.h"
#include "reactions.h"
#include "servo.h"
#include "session.h"
#include "touch.h"
#include "tracker.h"
#include "tracker_config.h"
#include "xp.h"

#include "expression_images.h"
#include "extra_session_images.h"
#include "bonus_preview_images.h"
#include "session_images.h"

#ifndef LOCKINA_TIME_SCALE
#define LOCKINA_TIME_SCALE 1U
#endif

#define STATUS_PERIOD_US  1000000U
#define LABEL_SHOW_US     2500000U
#define B_HOLD_US         1000000U
#define DIGIT_COLOUR      0x3808U   /* same maroon as the artwork outlines */
#define XP_Y              175U
#define LEVEL_Y           202U

/* ------------------------------------------------------------ screen */

typedef enum {
    EXPR_HAPPY = 0,
    EXPR_NEUTRAL,
    EXPR_UPSET,
    EXPR_COUNT
} expr_t;

typedef struct {
    const uint16_t *image;
    uint16_t xp_x;
    uint16_t level_x;
} expr_view_t;

/* Number positions measured off Olivia Lam's artwork (reactions demo). */
static const expr_view_t expr_views[EXPR_COUNT] = {
    [EXPR_HAPPY] = {expr_happy_image, 130U, 157U},
    [EXPR_NEUTRAL] = {expr_neutral_image, 134U, 160U},
    [EXPR_UPSET] = {expr_upset_image, 134U, 160U},
};

typedef struct {
    session_state_t state;
    expr_t expr;
    const uint16_t *banner;     /* level-up / milestone picture, or NULL */
    uint32_t shown_xp;
    uint32_t shown_level;
    const char *label;          /* short message, top of the screen */
} view_t;

static view_t view;
static uint64_t banner_until_us;
static uint64_t expr_until_us;
static uint64_t label_until_us;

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

/* The picture for a state. NULL: the expression face with XP numbers. */
static const uint16_t *state_image(const view_t *v)
{
    switch (v->state) {
    case SESSION_WAITING:   return hello_image;
    case SESSION_AWAY:      return paused_image;
    case SESSION_SUSPENDED: return paused_image;
    case SESSION_RETURNED:  return resume_image;
    case SESSION_ENDED:     return ended_image;
    default:                return v->banner;
    }
}

static void render(uint16_t *pixels, uint16_t y0, uint16_t rows, void *ctx)
{
    const view_t *v = (const view_t *)ctx;
    const uint16_t *image = state_image(v);
    bool numbers = (image == NULL);
    const expr_view_t *ev = &expr_views[v->expr];

    if (numbers) {
        image = ev->image;
    }
    const uint16_t *src = &image[(uint32_t)y0 * DISPLAY_WIDTH];
    for (uint32_t i = 0U; i < ((uint32_t)rows * DISPLAY_WIDTH); ++i) {
        pixels[i] = src[i];
    }
    gfx_strip_t strip = {pixels, y0, rows};
    if (numbers) {
        draw_number(pixels, y0, rows, ev->xp_x, XP_Y, v->shown_xp);
        draw_number(pixels, y0, rows, ev->level_x, LEVEL_Y, v->shown_level);
    }
    if (v->state == SESSION_SUSPENDED) {
        gfx_rect(&strip, 20, 100, 200, 36, GFX_RED);
        (void)gfx_text(&strip, 30, 104, "SENSOR FAULT", GFX_WHITE, 2);
        (void)gfx_text(&strip, 30, 122, "touch when it is back", GFX_WHITE, 1);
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

static void show_label(const char *text, uint64_t now_us)
{
    view.label = text;
    label_until_us = now_us + LABEL_SHOW_US;
    display_invalidate(1U);
}

static void show_expr(expr_t expr, uint64_t now_us)
{
    expr_until_us = now_us + (UI_EXPRESSION_MS * 1000ULL);
    if (view.expr != expr) {
        view.expr = expr;
        redraw();
    }
}

static void show_banner(const uint16_t *image, uint64_t now_us)
{
    view.banner = image;
    banner_until_us = now_us + (UI_BANNER_MS * 1000ULL);
    redraw();
}

/* ------------------------------------------------------------ session */

static session_t session;
static xp_state_t xp;
static uint32_t settings;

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

/* Only the number band changes on an XP tick. */
static void refresh_numbers(void)
{
    uint32_t level = xp_level(xp.xp);
    if ((xp.xp != view.shown_xp) || (level != view.shown_level)) {
        view.shown_xp = xp.xp;
        view.shown_level = level;
        if (state_image(&view) == NULL) {
            display_invalidate_rows(XP_Y, (LEVEL_Y + 21U) - XP_Y);
        }
    }
}

static void handle_xp_events(uint32_t events, uint64_t now_us)
{
    if ((events & XP_EVT_LEVEL_UP) != 0U) {
        (void)reactions_play(REACT_LEVEL_UP);
        show_banner(level_up_image, now_us);
        save(PERSIST_REASON_LEVEL_UP);
    } else if ((events & XP_EVT_SAVE_DUE) != 0U) {
        save(PERSIST_REASON_PERIODIC);
    } else {
        /* nothing to save */
    }
    if ((events & XP_EVT_CUE) != 0U) {
        /* FR19. A level-up outranks the cue and keeps its banner. */
        if (reactions_play(REACT_CUE)) {
            show_banner(milestone_image, now_us);
        }
    }
    if ((events & XP_EVT_GAINED) != 0U) {
        refresh_numbers();
    }
}

static void state_colour(session_state_t state)
{
    switch (state) {
    case SESSION_STUDYING:        reactions_set_idle_colour(0U, 60U, 0U); break;
    case SESSION_ABSENCE_PENDING: reactions_set_idle_colour(60U, 60U, 0U); break;
    case SESSION_AWAY:            reactions_set_idle_colour(120U, 50U, 0U); break;
    case SESSION_RETURNED:        reactions_set_idle_colour(0U, 60U, 90U); break;
    case SESSION_SUSPENDED:       reactions_set_idle_colour(120U, 0U, 0U); break;
    case SESSION_ENDED:           reactions_set_idle_colour(50U, 0U, 90U); break;
    default:                      reactions_set_idle_colour(0U, 0U, 60U); break;
    }
}

/* ------------------------------------------------------------ telegram */

static struct {
    bool pending;        /* FR5: kept until the XIAO reports SENT */
    uint32_t episode;
    uint64_t next_try_us;
    uint32_t tries;
    uint32_t sent;
    uint32_t failed;
} notify;

static void notify_poll(uint64_t now_us)
{
    if (!notify.pending || (now_us < notify.next_try_us) || !link_up()) {
        return;
    }
    notify.next_try_us = now_us + (NOTIFY_RETRY_MS * 1000ULL);
    bool queued = link_request_notify_absence(notify.episode);
    ++notify.tries;
    printf("TELEGRAM request episode=%" PRIu32 " try=%" PRIu32 " queued=%d\n",
           notify.episode, notify.tries, queued ? 1 : 0);
}

/* ------------------------------------------------------------ presence */

static tracker_t trk;
static bool tracking_on = true;
static uint64_t tracking_paused_until_us;
static radar_presence_t rpres;      /* radar_presence.h */
static bool radar_last_present;     /* answer kept while the radar is blanked */
/* Totals for the SUMMARY line (NFR20 and the radar drop-out checks). */
static struct {
    uint64_t studying_since_us;  /* 0 = not studying */
    uint32_t gap_max_ms;    /* longest gap between counted movements */
    uint32_t drops;         /* radar alone went present -> absent */
    uint32_t faults_after_move;  /* radar went silent within 2 s of a move */
    uint64_t last_move_us;  /* head last seen moving */
} radar_sum;
#define FAULT_AFTER_MOVE_US  2000000ULL

static radar_presence_cfg_t presence_config(void)
{
    radar_presence_cfg_t cfg;
    cfg.min_range_mm = PRESENCE_MIN_RANGE_MM;
    cfg.max_range_mm = PRESENCE_MAX_RANGE_MM;
    cfg.side_margin_mm = PRESENCE_SIDE_MARGIN_MM;
    cfg.speed_min_cm_s = PRESENCE_SPEED_MIN_CM_S;
    cfg.still_radius_mm = PRESENCE_STILL_RADIUS_MM;
    cfg.seen_hold_us = PRESENCE_RADAR_HOLD_MS * 1000ULL;
    cfg.still_max_us = PRESENCE_STILL_MAX_MS * 1000ULL;
    cfg.stale_us = PRESENCE_STALE_MS * 1000ULL;
    cfg.reacquire_mm = PRESENCE_REACQUIRE_MM;
    cfg.remember_us = PRESENCE_REMEMBER_MS * 1000ULL;
    return cfg;
}

static void presence_feed(const ld2450_report_t *report, uint64_t now_us)
{
    uint64_t prev_motion_us = rpres.motion_us;
    radar_presence_feed(&rpres, report, now_us);
    /* Longest stretch of a study session with no counted movement: how
     * long the still rule had to carry the person (cap:
     * PRESENCE_STILL_MAX_MS).
     */
    if ((rpres.motion_us != prev_motion_us)
        && (radar_sum.studying_since_us != 0U)) {
        uint64_t from = (prev_motion_us > radar_sum.studying_since_us)
            ? prev_motion_us : radar_sum.studying_since_us;
        uint32_t gap = (uint32_t)((now_us - from) / 1000U);
        if (gap > radar_sum.gap_max_ms) {
            radar_sum.gap_max_ms = gap;
        }
    }
}

/* ------------------------------------------------------------ actions */

static void apply_actions(uint32_t actions, uint64_t now_us)
{
    if ((actions & SESSION_ACT_START) != 0U) {
        xp_session_start(&xp);
        view.expr = EXPR_NEUTRAL;
        (void)reactions_play(REACT_GREET);
    }
    if ((actions & SESSION_ACT_AWAY) != 0U) {
        (void)reactions_play(REACT_AWAY);
        save(PERSIST_REASON_AWAY);
    }
    if ((actions & SESSION_ACT_NOTIFY) != 0U) {
        notify.pending = true;
        notify.episode = session.episode;
        notify.next_try_us = now_us;
        notify.tries = 0U;
    }
    if ((actions & SESSION_ACT_RETURN_PROMPT) != 0U) {
        (void)reactions_play(REACT_RETURN_PROMPT);
    }
    if ((actions & SESSION_ACT_RESUME) != 0U) {
        (void)reactions_play(REACT_RESUME);
    }
    if ((actions & SESSION_ACT_SUSPEND) != 0U) {
        (void)reactions_play(REACT_ERROR);
    }
    if ((actions & SESSION_ACT_DENIED) != 0U) {
        show_label("I can't see you yet", now_us);
        feedback_play(TONE_ERROR);
    }
    if ((actions & SESSION_ACT_END) != 0U) {
        xp_session_end(&xp);
        save(PERSIST_REASON_IDLE_END);
        uint32_t erased = persist_idle_maintenance();
        persist_stats_t st = persist_stats();
        printf("IDLE_END maintenance erased=%" PRIu32 " erase_us=%" PRIu32
               " free_pages=%" PRIu32 "\n", erased, st.last_erase_us,
               st.free_pages);
        (void)reactions_play(REACT_SESSION_END);
    }
    if ((actions & SESSION_ACT_CHANGED) != 0U) {
        view.state = session.state;
        /* A pending window that ends with presence is the same sitting. */
        if ((session.state != SESSION_STUDYING)
            && (session.state != SESSION_ABSENCE_PENDING)) {
            radar_sum.studying_since_us = 0U;
        } else if (radar_sum.studying_since_us == 0U) {
            radar_sum.studying_since_us = now_us;
        } else {
            /* still studying */
        }
        view.banner = NULL;
        state_colour(session.state);
        motion_set_allowed(session_motion_allowed(&session));
        tracker_reset_window(&trk, now_us);
        refresh_numbers();
        redraw();
        printf("STATE %s episode=%" PRIu32 " eligible_s=%" PRIu32 "\n",
               session_state_name(session.state), session.episode,
               (uint32_t)(session.eligible_us / 1000000U));
    }
}

/* ------------------------------------------------------------ inputs */

static gesture_confirm_t gconfirm;
static uint32_t gesture_turns;

static bool head_may_turn(void)
{
    return tracking_on && session_motion_allowed(&session)
        && !reactions_busy();
}

static void handle_gesture(uint16_t mask, uint64_t now_us)
{
    if (session.state != SESSION_STUDYING) {
        return;
    }
    int32_t step = 0;
    if ((mask & GESTURE_USER_LEFT_TO_RIGHT) != 0U) {
        step = -GESTURE_NUDGE_DDEG;   /* toward the user's right */
    } else if ((mask & GESTURE_USER_RIGHT_TO_LEFT) != 0U) {
        step = GESTURE_NUDGE_DDEG;
    } else if ((mask & (GR10_WAVE | GR10_HOVER)) != 0U) {
        /* FR25 (Plan B): a wave gets a happy reaction. */
        if (reactions_play(REACT_HAPPY)) {
            show_expr(EXPR_HAPPY, now_us);
            printf("GESTURE %s happy\n", gesture_name(mask));
        }
    } else {
        /* other gestures are not used */
    }
    if (step == 0) {
        return;
    }
    /* The sensor fires on ordinary movement, so one gesture is not
     * enough (gesture_confirm.h). It sits on the base beside the head:
     * anything seen while the head moves or settles may be the head
     * itself, so that neither turns nor counts toward the next turn.
     */
    bool head_busy = servo_moving(SERVO_PAN)
        || (now_us < trk.blank_until_us);
    uint32_t gap_ms = (gconfirm.last_us == 0U) ? 0U
        : (uint32_t)((now_us - gconfirm.last_us) / 1000U);
    gesture_confirm_result_t result = gesture_confirm_feed(
        &gconfirm, (step < 0) ? -1 : 1, head_busy, now_us);
    bool turned = false;
    if ((result == GC_FIRE) && GESTURE_NUDGE_ENABLED && head_may_turn()
        && motion_track_to(motion_heading() + step)) {
        turned = true;
        ++gesture_turns;
        tracking_paused_until_us = now_us + (GESTURE_PAUSE_MS * 1000ULL);
        tracker_reset_window(&trk, now_us);
    }
    /* One line per left/right gesture, for tuning GESTURE_CONFIRM_*. */
    printf("GESTURE %s user=%s %s run=%" PRIu32 "/%" PRIu32 " gap_ms=%"
           PRIu32 "%s\n", gesture_name(mask), gesture_user_name(mask),
           gesture_confirm_result_name(result), gconfirm.run,
           gconfirm.cfg.count, gap_ms,
           turned ? " TURNED" : ((result == GC_FIRE) ? " blocked" : ""));
}

/* camera saw a steady happy/upset face (XIAO expression.c). studying only -
 * a smile while walking in shouldn't count, and the cooldown keeps one
 * long grin to one reaction
 */
static void handle_expression(const event_t *ev, uint64_t now_us)
{
    static const char *const names[] = {"happy", "neutral", "upset"};
    static uint64_t cooldown_until_us;
    const char *name = (ev->arg <= LL_EXPR_UPSET) ? names[ev->arg] : "?";
    bool react = (session.state == SESSION_STUDYING) && (ev->arg != LL_EXPR_NEUTRAL)
        && (now_us >= cooldown_until_us);
    if (react && (ev->arg == LL_EXPR_HAPPY)) {
        react = reactions_play(REACT_HAPPY);
        if (react) {
            show_expr(EXPR_HAPPY, now_us);
        }
    } else if (react) {
        react = reactions_play(REACT_UPSET);
        if (react) {
            show_expr(EXPR_UPSET, now_us);
            show_label("Hang in there!", now_us);
        }
    } else {
        /* neutral, not studying, or cooling down */
    }
    if (react) {
        cooldown_until_us = now_us + (EXPR_REACT_COOLDOWN_MS * 1000ULL);
    }
    printf("EXPRESSION %s face=%" PRId32 " lead=%" PRId32 "%s\n", name, ev->v1,
           ev->v2, react ? " REACTED" : "");
}

static void handle_event(const event_t *ev, uint64_t now_us,
                         session_input_t *input, uint64_t *b_down_us)
{
    switch (ev->type) {
    case EV_TOUCH_PRESS:
        input->touch = true;
        break;
    case EV_BUTTON_A_HOLD:
        input->end_hold = true;
        break;
    case EV_BUTTON_PRESS:
        if (ev->arg == BUTTON_B) {
            *b_down_us = now_us;
        }
        break;
    case EV_BUTTON_RELEASE:
        if (ev->arg != BUTTON_B) {
            break;
        }
        /* buttons.c only makes a hold event for A: time B here. */
        if ((now_us - *b_down_us) >= B_HOLD_US) {
            tracking_on = !tracking_on;
            tracker_reset_window(&trk, now_us);
            show_label(tracking_on ? "tracking ON" : "tracking OFF", now_us);
            printf("TRACK %s\n", tracking_on ? "on" : "off");
        } else if (motion_track_to(0)) {
            tracker_reset_window(&trk, now_us);
            show_label("centre", now_us);
            puts("TRACK centre (button B)");
        } else {
            /* moves are blocked in this state (NFR16) */
        }
        break;
    case EV_GESTURE:
        handle_gesture((uint16_t)ev->arg, now_us);
        break;
    case EV_NOTIFY_STATUS:
        if (notify.pending && ((uint32_t)ev->v1 == notify.episode)) {
            if (ev->arg == 1U) {
                notify.pending = false;
                ++notify.sent;
            } else if (ev->arg == 2U) {
                ++notify.failed;   /* stays pending, retried later */
            } else {
                /* queued: wait for SENT or FAILED */
            }
        }
        break;
    case EV_PRESENCE:
        printf("CAMERA %s people=%" PRId32 "\n",
               (ev->arg != 0U) ? "person" : "nobody", ev->v1);
        break;
    case EV_EXPRESSION:
        handle_expression(ev, now_us);
        break;
    case EV_RADAR_FAULT: {
        /* The fault is posted RADAR_FAULT_MS after the last frame; was
         * the head moving around the time the radar went silent?
         */
        uint64_t silent_us = now_us - (RADAR_FAULT_MS * 1000ULL);
        bool after_move = (radar_sum.last_move_us != 0U)
            && ((radar_sum.last_move_us + FAULT_AFTER_MOVE_US) >= silent_us);
        if (after_move) {
            ++radar_sum.faults_after_move;
        }
        printf("EVENT RADAR_FAULT after_move=%d\n", after_move ? 1 : 0);
        break;
    }
    case EV_RADAR_OK: {
        radar_stats_t rs = radar_stats();
        printf("EVENT RADAR_OK faults=%" PRIu32 " fault_ms_max=%" PRIu32
               "\n", rs.faults, rs.fault_ms_max);
        break;
    }
    case EV_LINK_UP:
    case EV_LINK_DOWN:
        printf("EVENT %s\n", event_name(ev->type));
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------ main */

static session_cfg_t session_config(void)
{
    session_cfg_t cfg;
    cfg.confirm_us = SESSION_ABSENCE_CONFIRM_MS * 1000ULL;
    cfg.away_end_us = (SESSION_AWAY_END_MS * 1000ULL) / LOCKINA_TIME_SCALE;
    cfg.returned_end_us = (SESSION_RETURNED_END_MS * 1000ULL)
        / LOCKINA_TIME_SCALE;
    cfg.suspended_end_us = (SESSION_SUSPENDED_END_MS * 1000ULL)
        / LOCKINA_TIME_SCALE;
    return cfg;
}

int main(void)
{
    stdio_init_all();
    reset_info_t reset = health_boot();
    events_init();

    touch_init();
    buttons_init();
    radar_init();
    link_init();
    feedback_init();
    servo_init();
    bool gesture_ok = gesture_init();
#if SERVO_PINS_CONFIRMED
    servo_cal_t pan_cal = servo_default_cal(SERVO_PAN);
    servo_attach(SERVO_PAN, SERVO_PAN_PIN, &pan_cal);
#endif
    motion_init();
    reactions_init();

    tracker_cfg_t trk_cfg = lockina_tracker_cfg();
    tracker_init(&trk, &trk_cfg, time_us_64());
    gesture_confirm_cfg_t gc_cfg = {GESTURE_CONFIRM_COUNT,
                                    GESTURE_CONFIRM_MS * 1000ULL,
                                    GESTURE_MIN_GAP_MS * 1000ULL};
    gesture_confirm_init(&gconfirm, &gc_cfg);
    radar_presence_cfg_t rp_cfg = presence_config();
    radar_presence_init(&rpres, &rp_cfg);

    /* FR9: restore XP. The boot erase happens here, before the watchdog. */
    persist_data_t saved;
    bool restored = persist_init(&saved);
    xp_init(&xp, saved.xp, saved.total_study_s, saved.sessions);
    settings = saved.settings;

    session_cfg_t cfg = session_config();
    session_init(&session, &cfg, time_us_64());
    view.state = session.state;
    view.expr = EXPR_NEUTRAL;
    view.shown_xp = xp.xp;
    view.shown_level = xp_level(xp.xp);
    state_colour(session.state);
    motion_set_allowed(true);

    display_init(DISPLAY_SPI_HZ);
    display_set_renderer(render, &view);
    redraw();

    int app_health = health_register("lockina");
    health_start_watchdog();

    uint64_t b_down_us = 0U;
    bool boot_printed = false;
    bool motion_sent = false;   /* MOTION start sent, stop still owed */
    uint64_t next_status_us = time_us_64() + STATUS_PERIOD_US;

    for (;;) {
        uint64_t now_us = time_us_64();
        health_checkin(app_health, now_us);

        touch_poll(now_us);
        buttons_poll(now_us);
        gesture_poll(now_us);
        radar_poll(now_us);
        link_poll(now_us);

        session_input_t input = {0};
        event_t ev;
        while (events_get(&ev)) {
            handle_event(&ev, now_us, &input, &b_down_us);
        }

        /* Radar: tracking and presence. Both ignore it while the head
         * moves or settles: the radar rides on the head.
         */
        bool moving = servo_moving(SERVO_PAN);
        if (moving) {
            tracker_note_motion(&trk, now_us);
            radar_sum.last_move_us = now_us;
        }
        bool radar_quiet = !moving && (now_us >= trk.blank_until_us);
        /* Time the radar was blanked does not count against its hold
         * timers: a 4 s reaction move used to expire the 3 s "seen"
         * hold and give a false drop on the first frame after it
         * (2026-11-18 check.log, 10:04:16).
         */
        static uint64_t blank_start_us;   /* 0 = not blanked */
        if (!radar_quiet) {
            if (blank_start_us == 0U) {
                blank_start_us = now_us;
            }
        } else if (blank_start_us != 0U) {
            radar_presence_pause(&rpres, now_us - blank_start_us);
            blank_start_us = 0U;
        } else {
            /* not blanked */
        }
        ld2450_report_t report;
        tracker_set_head(&trk, servo_angle(SERVO_PAN));
        while (radar_next_report(&report, NULL)) {
            tracker_feed(&trk, &report, moving, now_us);
            if (radar_quiet) {
                presence_feed(&report, now_us);
            }
#if RADAR_RAW_LOG
            /* Every report, for replaying presence offline:
             * R ms quiet x y v p x y v p x y v p (p = present)
             */
            printf("R %" PRIu32 " %d", (uint32_t)(now_us / 1000U),
                   radar_quiet ? 1 : 0);
            for (unsigned int i = 0U; i < LD2450_TARGET_COUNT; ++i) {
                const ld2450_target_t *t = &report.targets[i];
                printf(" %d %d %d %d", t->x_mm, t->y_mm, t->speed_cm_s,
                       t->present ? 1 : 0);
            }
            putchar('\n');
#endif
        }

        /* The XIAO skips camera frames while the head moves. */
        if (moving && !motion_sent && link_up()) {
            motion_sent = link_send_motion(true);
        } else if (!moving && motion_sent) {
            (void)link_send_motion(false);
            motion_sent = false;
        } else {
            /* no edge */
        }

        /* Presence evidence. While the radar is blanked it keeps its
         * last answer (the hold time covers a normal head move).
         */
        link_presence_t cam = link_presence(now_us);
        input.source[SESSION_SRC_RADAR].healthy = radar_stats().online;
        if (radar_quiet) {
            bool was = radar_last_present;
            radar_last_present = radar_presence_present(&rpres, now_us);
            /* NFR20: with the camera covered, each drop is a false AWAY
             * waiting to happen.
             */
            if (was && !radar_last_present && radar_stats().online
                && (session.state == SESSION_STUDYING)) {
                ++radar_sum.drops;
                printf("RADAR drop since_motion_ms=%" PRIu32 "\n",
                       (uint32_t)((now_us - rpres.motion_us) / 1000U));
            }
        }
        input.source[SESSION_SRC_RADAR].present = radar_last_present;
        input.source[SESSION_SRC_CAMERA].healthy = link_up() && cam.valid;
        input.source[SESSION_SRC_CAMERA].present = cam.present;

        session_state_t before = session.state;
        uint64_t confirmed_us = 0U;
        uint32_t actions = session_step(&session, &input, now_us,
                                        &confirmed_us);
        apply_actions(actions, now_us);
        if (confirmed_us > 0U) {
            handle_xp_events(xp_add_confirmed_us(&xp,
                confirmed_us * (uint64_t)LOCKINA_TIME_SCALE), now_us);
        }
        /* A touch while studying is a pat: happy face. */
        if (input.touch && (before == SESSION_STUDYING)
            && (session.state == SESSION_STUDYING)) {
            if (reactions_play(REACT_HAPPY)) {
                show_expr(EXPR_HAPPY, now_us);
            }
        }

        /* The head follows movement while studying or waiting. */
        if (head_may_turn() && (now_us >= tracking_paused_until_us)
            && ((session.state == SESSION_STUDYING)
                || (session.state == SESSION_WAITING))) {
            int32_t target = 0;
            tracker_action_t action = tracker_decide(&trk, motion_heading(),
                                                     &target, now_us);
            if ((action != TRACK_HOLD) && motion_track_to(target)) {
                printf("TRACK %s to %+" PRId32 " ddeg\n",
                       (action == TRACK_MOVE) ? "move" : "return", target);
            }
        }

        notify_poll(now_us);

        /* Screen time-outs. */
        if ((view.banner != NULL) && (now_us >= banner_until_us)) {
            view.banner = NULL;
            redraw();
        }
        if ((view.expr != EXPR_NEUTRAL) && (now_us >= expr_until_us)) {
            view.expr = EXPR_NEUTRAL;
            redraw();
        }
        if ((view.label != NULL) && (now_us >= label_until_us)) {
            view.label = NULL;
            display_invalidate(1U);
        }

        reactions_poll(now_us);
        motion_poll(now_us);
        servo_poll(now_us);
        feedback_poll(now_us);
        display_poll(now_us);
        /* long sittings never reach IDLE_END, so the erased pages ran out
         * after 64 saves. top up here with the head still - 34 ms stall
         */
        if (!servo_any_moving()) {
            uint32_t topped = persist_top_up();
            if (topped > 0U) {
                persist_stats_t st = persist_stats();
                printf("TOPUP erased=%" PRIu32 " erase_us=%" PRIu32
                       " free_pages=%" PRIu32 "\n", topped,
                       st.last_erase_us, st.free_pages);
            }
        }
        health_poll(now_us);

        if (now_us >= next_status_us) {
            next_status_us += STATUS_PERIOD_US;
            persist_stats_t ps = persist_stats();
            health_stats_t hs = health_stats();
            /* USB serial is not up for the first second or two. */
            if (!boot_printed) {
                boot_printed = true;
                printf("\nLOCKINA main, time x%u. BOOT reset=%s restored=%d"
                       " xp=%" PRIu32 " level=%" PRIu32 " sessions=%" PRIu32
                       " gesture=%s boots=%" PRIu32 " watchdog_resets=%" PRIu32
                       "\n", (unsigned int)LOCKINA_TIME_SCALE,
                       health_reset_name(reset.reason), restored ? 1 : 0,
                       saved.xp, xp_level(saved.xp), saved.sessions,
                       gesture_ok ? "ok" : "missing", reset.boots,
                       reset.watchdog_resets);
                health_print_unconfirmed();
            }
            const session_source_t *r = &input.source[SESSION_SRC_RADAR];
            const session_source_t *c = &input.source[SESSION_SRC_CAMERA];
            printf("LOCKINA t=%" PRIu32 " state=%s xp=%" PRIu32 " level=%"
                   PRIu32 " eligible_s=%" PRIu32 " radar=%s cam=%s people=%u"
                   " link=%s track=%s heading=%+" PRId32 " x=%" PRId32 " y=%"
                   PRId32 " fps=%" PRIu32 " episode=%" PRIu32 " alert=%s"
                   " sent=%" PRIu32 " false_pending=%" PRIu32 " saves=%"
                   PRIu32 " loop_max_us=%" PRIu32 "\n",
                   (uint32_t)(now_us / 1000000U),
                   session_state_name(session.state), xp.xp, xp_level(xp.xp),
                   (uint32_t)(session.eligible_us / 1000000U),
                   !r->healthy ? "fault" : (r->present ? "yes" : "no"),
                   !c->healthy ? "off" : (c->present ? "yes" : "no"),
                   (unsigned int)cam.people, link_up() ? "up" : "down",
                   tracking_on ? "on" : "off", motion_heading(),
                   trk.last_x_mm, trk.last_y_mm, radar_stats().fps,
                   session.episode, notify.pending ? "pending" : "none",
                   notify.sent, session.false_pending, ps.log.saves,
                   hs.loop_max_us);
            printf("RADAR zone=%" PRIu32 " moving=%" PRIu32 " still=%" PRIu32
                   " frozen=%" PRIu32 " vmax=%" PRId32 " zx=%" PRId32 " zy=%" PRId32
                   " anchor=%d ax=%" PRId32 " ay=%" PRId32 " quiet=%d\n",
                   rpres.in_zone, rpres.moving, rpres.held_still, rpres.frozen,
                   rpres.speed_max, rpres.zone_x_mm, rpres.zone_y_mm,
                   rpres.anchored ? 1 : 0, rpres.anchor_x_mm,
                   rpres.anchor_y_mm, radar_quiet ? 1 : 0);
            radar_presence_clear_diag(&rpres);
            /* Once a minute: running totals since boot. The last
             * SUMMARY line of a run is its result.
             */
            static uint32_t status_lines;
            if ((++status_lines % 60U) == 0U) {
                radar_stats_t rs = radar_stats();
                printf("SUMMARY t=%" PRIu32 " radar_faults=%" PRIu32
                       " faults_after_move=%" PRIu32 " fault_s=%" PRIu32
                       " fault_ms_max=%" PRIu32 " radar_drops=%" PRIu32
                       " motion_gap_max_s=%" PRIu32 " gestures=%" PRIu32
                       " gesture_turns=%" PRIu32 " head_busy=%" PRIu32
                       " duplicates=%" PRIu32 " runs_expired=%" PRIu32
                       " false_pending=%" PRIu32 "\n",
                       (uint32_t)(now_us / 1000000U), rs.faults,
                       radar_sum.faults_after_move, rs.fault_ms_total / 1000U,
                       rs.fault_ms_max, radar_sum.drops,
                       radar_sum.gap_max_ms / 1000U, gconfirm.seen,
                       gesture_turns, gconfirm.head_busy,
                       gconfirm.duplicates, gconfirm.expired,
                       session.false_pending);
            }
            health_reset_loop_max();
        }
    }
}
