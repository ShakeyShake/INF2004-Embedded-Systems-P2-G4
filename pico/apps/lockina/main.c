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
 * (LOCKINA_TIME_SCALE 15: one second of study counts as 15 s, so the
 * 30-minute cue comes every 2 min, a level-up every 4 min, and the 5 and
 * 30 minute time-outs take 20 s and 2 min, for testing). The
 * 10 s absence window is always real time.
 *
 * One LOCKINA line per second on USB serial; STATE, SAVE, TRACK, GESTURE
 * and TELEGRAM lines as they happen.
 */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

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
#include "final_art.h"
#include "hardware/gpio.h"
#include "extra_session_images.h"
#include "bonus_preview_images.h"
#include "session_images.h"

#ifndef LOCKINA_TIME_SCALE
#define LOCKINA_TIME_SCALE 1U
#endif

#define STATUS_PERIOD_US  1000000U
#define LABEL_SHOW_US     2500000U
#define B_HOLD_US         1000000U
/* Demo XP reset: hold B this long in WAITING or ENDED. B never ends a
 * session, and a hold already in progress at boot is ignored.
 */
#define B_RESET_HOLD_US   10000000U
#define B_RESET_HINT_US   3000000U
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

/* Idle setup is separate from the study controller. A hold still ends a session. */
enum { SETUP_OFF, SETUP_MENU, SETUP_REPLACE, SETUP_ENROL };
static unsigned setup_mode;
static uint64_t setup_deadline;
static uint8_t previous_identity;
static uint64_t touch_edge_us;
static uint32_t touch_token;
static uint32_t rendered_token[DISPLAY_STRIPS];
static bool touch_waiting,touch_first;
static uint32_t touch_mask,touch_first_us;
static uint32_t touch_trials,touch_max_us;

static void centre_text(gfx_strip_t *strip,int y,const char *text,int scale,uint16_t colour)
{
    size_t n=strlen(text);
    int x=(240-(int)n*6*scale)/2;
    (void)gfx_text(strip,x<0 ? 0 : x,y,text,colour,scale);
}
static void touch_sent(uint16_t strip,uint64_t now_us,void *ctx)
{
    (void)ctx;
    if(touch_waiting && rendered_token[strip]==touch_token && now_us>=touch_edge_us) {
        uint32_t elapsed=(uint32_t)(now_us-touch_edge_us);
        touch_mask|=1U<<strip;
        if(!touch_first) {touch_first=true;touch_first_us=elapsed;}
        if(touch_mask==DISPLAY_ALL_STRIPS) {
            if(elapsed>touch_max_us) touch_max_us=elapsed;
            ++touch_trials;touch_waiting=false;
            printf("UI_LATENCY trial=%" PRIu32 " first_visible_us=%" PRIu32
                   " full_us=%" PRIu32 " max_full_us=%" PRIu32 " pass=%d\n",
                   touch_trials,touch_first_us,elapsed,touch_max_us,elapsed<=200000U ? 1 : 0);
            gpio_put(1U,0U);
        }
    }
}

/* The picture for a state. NULL: the expression face with XP numbers. */
static const uint16_t *state_image(const view_t *v)
{
    switch (v->state) {
    case SESSION_WAITING:   return hello_image;
    case SESSION_ABSENCE_PENDING: return NULL;
    case SESSION_AWAY:      return paused_image;
    case SESSION_SUSPENDED: return paused_image;
    case SESSION_RETURNED:  return resume_image;
    case SESSION_ENDED:     return ended_image;
    default:                return v->banner;
    }
}

/* Times this session went AWAY. 0 at every session start, shown on the Ended
 * screen. Separate from session.episode, which is the alerts' unique ID and
 * must keep counting up (the XIAO's duplicate guard relies on it).
 */
static uint32_t session_aways;

static void render(uint16_t *pixels,uint16_t y0,uint16_t rows,void *ctx)
{
    const view_t *v=(const view_t *)ctx;
    const uint16_t *image=state_image(v);
    const final_art_t *art=NULL;
    bool numbers=false;
    if(v->state==SESSION_ABSENCE_PENDING) art=&art_pending;
    else if(v->state==SESSION_SUSPENDED) art=&art_fault;
    else if(image==NULL) {
        numbers=true;
        unsigned stage=ll_pet_stage(v->shown_level);
        if(stage==0U) {
            if(v->expr==EXPR_HAPPY) image=expr_happy_image;
            else if(v->expr==EXPR_UPSET) image=expr_upset_image;
            else art=&art_stage1_neutral;
        } else if(stage==1U) {
            art=v->expr==EXPR_HAPPY ? &art_stage2_happy :
                (v->expr==EXPR_UPSET ? &art_stage2_upset : &art_stage2_neutral);
        } else {
            art=v->expr==EXPR_HAPPY ? &art_stage3_happy :
                (v->expr==EXPR_UPSET ? &art_stage3_upset : &art_stage3_neutral);
        }
    }
    if(art) final_art_draw(art,pixels,y0,rows);
    else memcpy(pixels,&image[(uint32_t)y0*240U],(size_t)rows*240U*sizeof(uint16_t));
    gfx_strip_t strip={pixels,y0,rows};
    if(numbers) {
        /* Reserve a fixed panel for all stages. Repaint labels and values together. */
        gfx_rect(&strip,33,173,174,55,0xFF79U);
        char text[32];
        snprintf(text,sizeof text,"XP: %" PRIu32,v->shown_xp);
        centre_text(&strip,179,text,strlen(text)>13U ? 1 : 2,DIGIT_COLOUR);
        snprintf(text,sizeof text,"Level %" PRIu32,v->shown_level);
        centre_text(&strip,202,text,2,DIGIT_COLOUR);
        if(art) centre_text(&strip,7,"Studying",2,DIGIT_COLOUR);
    }
    if(v->state==SESSION_ENDED) {
        /* Same panel position as the studying numbers. */
        gfx_rect(&strip,33,173,174,55,0xFF79U);
        char text[32];
        snprintf(text,sizeof text,"XP %" PRIu32 "  Lv %" PRIu32,v->shown_xp,v->shown_level);
        centre_text(&strip,179,text,strlen(text)>14U ? 1 : 2,DIGIT_COLOUR);
        snprintf(text,sizeof text,"Away %" PRIu32 " time%s",session_aways,session_aways==1U ? "" : "s");
        centre_text(&strip,202,text,strlen(text)>14U ? 1 : 2,DIGIT_COLOUR);
    }
    if(setup_mode!=SETUP_OFF) {
        gfx_fill(&strip,0xE63FU);
        link_identity_t ident=link_identity();
        centre_text(&strip,14,"Owner setup",2,DIGIT_COLOUR);
        if(setup_mode==SETUP_ENROL) {
            centre_text(&strip,65,"Look at the camera",2,DIGIT_COLOUR);
            char progress[32]; snprintf(progress,sizeof progress,"Samples %u / 5",ident.samples);
            centre_text(&strip,104,progress,2,DIGIT_COLOUR);
            centre_text(&strip,159,"Keep one face in view",1,DIGIT_COLOUR);
            centre_text(&strip,191,"B: cancel",2,DIGIT_COLOUR);
        } else {
            centre_text(&strip,66,setup_mode==SETUP_REPLACE ? "Replace owner?" : "Enrol one owner",2,DIGIT_COLOUR);
            centre_text(&strip,108,setup_mode==SETUP_REPLACE ? "Old owner is replaced" : "Face setup is optional",1,DIGIT_COLOUR);
            centre_text(&strip,150,"Tap to confirm",2,DIGIT_COLOUR);
            centre_text(&strip,191,"B: cancel",2,DIGIT_COLOUR);
        }
    }
    if(v->label) {
        gfx_rect(&strip,0,0,240,10,GFX_BLACK);
        (void)gfx_text(&strip,2,1,v->label,GFX_YELLOW,1);
    }
    /* Visible tap marker makes the measured strip a genuine visual change. */
    gfx_rect(&strip,232,1,6,6,(touch_token&1U) ? GFX_YELLOW : DIGIT_COLOUR);
    rendered_token[y0/DISPLAY_STRIP_ROWS]=touch_token;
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

static void refresh_numbers(void);

/* B-hold demo reset state. b_seen_up starts false if B is held at boot, so a
 * stuck B can never reset XP.
 */
static bool b_down, b_seen_up, b_reset_done, b_hint_shown;

/* Demo only: XP, level, study time and session count back to 0. Settings
 * and the save sequence (alert episode numbers) are kept.
 */
static void reset_progress(uint64_t now_us)
{
    xp_init(&xp, 0U, 0U, 0U);
    save(PERSIST_REASON_MANUAL);
    refresh_numbers();
    show_label("XP reset to 0", now_us);
    redraw();
    puts("XP_RESET by button B hold");
}

/* Called every loop: fires the reset once B has been held long enough. */
static void poll_b_reset(uint64_t now_us, uint64_t b_down_us)
{
    bool idle = (session.state == SESSION_WAITING) || (session.state == SESSION_ENDED);
    if (!b_down || b_reset_done || !idle || (setup_mode != SETUP_OFF)) {
        return;
    }
    uint64_t held = now_us - b_down_us;
    if (held >= B_RESET_HOLD_US) {
        b_reset_done = true;
        reset_progress(now_us);
    } else if (!b_hint_shown && (held >= B_RESET_HINT_US)) {
        b_hint_shown = true;
        show_label("Keep holding B to reset XP", now_us);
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
            redraw();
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
    bool pending;
    uint32_t episode;
    uint64_t next_try_us;
    uint32_t tries;
    uint32_t sent;
    uint8_t failed_requests[NOTIFY_FAILURE_LIMIT];
    unsigned failed_count;
    ll_progress_t snapshot;
    bool summary;                /* FR26 session summary, not an absence alert */
    ll_progress_t backlog[8];
    bool backlog_summary[8];
    unsigned waiting;
} notify;

static void notify_begin(const ll_progress_t *snapshot, bool summary,
                         uint64_t now_us)
{
    notify.snapshot = *snapshot;
    notify.summary = summary;
    notify.episode = snapshot->episode_id;
    notify.pending = true;
    notify.next_try_us = now_us;
    notify.tries = 0U;
    notify.failed_count = 0U;
}

static void notify_poll(uint64_t now_us)
{
    if(!notify.pending && notify.waiting>0U) {
        notify_begin(&notify.backlog[0], notify.backlog_summary[0], now_us);
        --notify.waiting;
        memmove(notify.backlog,notify.backlog+1,notify.waiting*sizeof notify.backlog[0]);
        memmove(notify.backlog_summary,notify.backlog_summary+1,
                notify.waiting*sizeof notify.backlog_summary[0]);
    }
    if (!notify.pending || (now_us < notify.next_try_us) || !link_up()) {
        return;
    }
    notify.next_try_us = now_us + (NOTIFY_RETRY_MS * 1000ULL);
    bool queued = notify.summary
        ? link_request_notify_summary(&notify.snapshot)
        : link_request_notify_progress(&notify.snapshot);
    ++notify.tries;
    printf("TELEGRAM request episode=%" PRIu32 " kind=%s try=%" PRIu32
           " queued=%d\n", notify.episode, notify.summary ? "summary" : "absence",
           notify.tries, queued ? 1 : 0);
}

/* Queues an absence alert or a session summary; the newest waits behind any
 * alert still being delivered.
 */
static void notify_add(const ll_progress_t *snapshot, bool summary,
                       uint64_t now_us)
{
    if(!notify.pending) {
        notify_begin(snapshot, summary, now_us);
    } else if(notify.waiting<8U) {
        notify.backlog_summary[notify.waiting]=summary;
        notify.backlog[notify.waiting++]=*snapshot;
    } else {
        puts("TELEGRAM: offline backlog full, newest alert not stored");
    }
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
        session_aways = 0U;
        view.expr = EXPR_NEUTRAL;
        (void)reactions_play(REACT_GREET);
    }
    if ((actions & SESSION_ACT_AWAY) != 0U) {
        ++session_aways;
        (void)reactions_play(REACT_AWAY);
        save(PERSIST_REASON_AWAY);
    }
    if ((actions & SESSION_ACT_NOTIFY) != 0U) {
        /* Lifetime flash sequence avoids reusing an episode after a Pico reboot. */
        uint32_t seq=persist_stats().newest_seq;
        if(seq>session.episode) session.episode=seq;
        ll_progress_t snapshot={session.episode,(uint32_t)(xp.session_us/1000000U),xp.xp,xp.session_xp};
        notify_add(&snapshot, false, now_us);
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
        /* FR26: snapshot before xp_session_end clears the session totals. */
        ll_progress_t summary={0U,(uint32_t)(xp.session_us/1000000U),xp.xp,xp.session_xp};
        xp_session_end(&xp);
        save(PERSIST_REASON_IDLE_END);
        /* Same counter as absence alerts: one past the last episode, or the
         * flash sequence after the save just made, whichever is higher, so a
         * summary id is never reused, even after a reboot.
         */
        ++session.episode;
        uint32_t seq=persist_stats().newest_seq;
        if(seq>session.episode) session.episode=seq;
        summary.episode_id=session.episode;
        notify_add(&summary, true, now_us);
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
        touch_edge_us=ev->t_us; ++touch_token;touch_waiting=true;touch_first=false;touch_mask=0U;
        display_invalidate_urgent(1U);
        if(setup_mode==SETUP_MENU) setup_mode=SETUP_REPLACE;
        else if(setup_mode==SETUP_MENU || setup_mode==SETUP_REPLACE) {
            if(link_up() && link_face_command(LL_FACE_ENROL)) {
                setup_mode=SETUP_ENROL;setup_deadline=now_us+25000000ULL;
            } else show_label("Camera link unavailable",now_us);
        } else if(setup_mode==SETUP_OFF) input->touch=true;
        redraw();
        break;
    case EV_BUTTON_A_HOLD:
        input->end_hold = true;
        break;
    case EV_BUTTON_PRESS:
        if (ev->arg == BUTTON_B) {
            *b_down_us = now_us;
            b_down = b_seen_up;   /* a hold from boot never counts */
            b_reset_done = false;
            b_hint_shown = false;
        }
        break;
    case EV_BUTTON_RELEASE:
        if (ev->arg != BUTTON_B) {
            break;
        }
        b_down = false;
        b_seen_up = true;
        if (b_reset_done || b_hint_shown) {
            /* The hold was for the XP reset (done or let go early), not a
             * short press: don't also open Owner setup or move the head.
             */
            b_reset_done = false;
            b_hint_shown = false;
            break;
        }
        if(session.state==SESSION_WAITING || session.state==SESSION_ENDED) {
            if(setup_mode!=SETUP_OFF) { (void)link_face_command(LL_FACE_CANCEL);setup_mode=SETUP_OFF; }
            else setup_mode=SETUP_MENU;
            redraw();break;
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
    case EV_EXPRESSION:
        handle_expression(ev, now_us);
        break;
    case EV_NOTIFY_STATUS:
        if (notify.pending && ((uint32_t)ev->v1 == notify.episode)) {
            if (ev->arg == LL_NOTIFY_SENT) {
                notify.pending = false;
                ++notify.sent;
                show_label("Telegram alert sent",now_us);
            } else if(ev->arg==LL_NOTIFY_UNKNOWN) {
                notify.pending=false;
                puts("TELEGRAM: delivery uncertain, auto-resend stopped to avoid a duplicate");
            } else if (ev->arg == LL_NOTIFY_FAILED) {
                const uint8_t request = (uint8_t)ev->v2;
                if (memchr(notify.failed_requests, request, notify.failed_count) != NULL) {
                    break;
                }
                notify.failed_requests[notify.failed_count++] = request;
                if (notify.failed_count >= NOTIFY_FAILURE_LIMIT) {
                    notify.pending = false;
                    printf("TELEGRAM: episode %" PRIu32 " stopped after %u failed replies\n",
                           notify.episode, notify.failed_count);
                }
            } else {
                /* queued: wait for SENT or FAILED */
            }
        }
        break;
    case EV_PRESENCE:
        printf("CAMERA %s people=%" PRId32 "\n",
               (ev->arg != 0U) ? "person" : "nobody", ev->v1);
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
    b_seen_up = !buttons_level(BUTTON_B);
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
    session.episode=persist_stats().newest_seq;
    view.state = session.state;
    view.expr = EXPR_NEUTRAL;
    view.shown_xp = xp.xp;
    view.shown_level = xp_level(xp.xp);
    state_colour(session.state);
    motion_set_allowed(true);

    display_init(DISPLAY_SPI_HZ);
    display_set_renderer(render, &view);
    display_set_sent_hook(touch_sent,NULL);
    gpio_init(1U);gpio_set_dir(1U,GPIO_OUT);touch_set_marker(1);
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

        link_identity_t identity=link_identity();
        if(identity.status!=previous_identity) {
            previous_identity=identity.status;
            if(setup_mode==SETUP_ENROL && identity.status==LL_OWNER_SAVED) {
                setup_mode=SETUP_OFF;show_label("Owner saved",now_us);redraw();
            } else if(setup_mode==SETUP_ENROL && (identity.status==LL_OWNER_RETRY || identity.status==LL_OWNER_UNAVAILABLE)) {
                setup_mode=SETUP_MENU;show_label("Enrol failed, old owner kept",now_us);redraw();
            } else if(identity.status==LL_OWNER_MATCH && session.state==SESSION_WAITING) {
                show_label("Welcome back! Tap to study",now_us);
            }
        }
        if(setup_mode==SETUP_ENROL) {
            display_invalidate_rows(100U,20U);
            if(now_us>=setup_deadline) { (void)link_face_command(LL_FACE_CANCEL);setup_mode=SETUP_MENU;redraw(); }
        }
        poll_b_reset(now_us, b_down_us);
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
