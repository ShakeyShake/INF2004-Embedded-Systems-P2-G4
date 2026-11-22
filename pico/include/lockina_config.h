#ifndef LOCKINA_CONFIG_H
#define LOCKINA_CONFIG_H

/* Single source of pins and tunables for the LOCKINA integration base.
 * Pins follow the Week 6 design review, Section 2. Anything marked
 * TODO(confirm) is not verified on hardware; boot prints a warning.
 * Angles are in tenths of a degree (ddeg), times in us or ms, all integer.
 */

/* ---- XIAO link: UART0, 115200 8N1 ---------------------------------- */
#define LINK_UART_INDEX          0
#define LINK_TX_PIN              16U   /* -> XIAO D7 (GPIO44) */
#define LINK_RX_PIN              17U   /* <- XIAO D6 (GPIO43) */
#define LINK_BAUD                115200U
#define LINK_RX_RING_BYTES       512U  /* Week 6 Section 4 */
#define LINK_TX_RING_BYTES       256U

/* ---- mmWave radar LD2450: UART1, 256000 8N1 ------------------------- */
#define RADAR_UART_INDEX         1
#define RADAR_TX_PIN             4U    /* -> radar RX; kept as input */
#define RADAR_RX_PIN             5U    /* <- radar TX */
#define RADAR_BAUD               256000U
#define RADAR_RX_RING_BYTES      1024U /* Week 6 Section 4 */
#define RADAR_FAULT_MS           3000U /* no valid frame -> RADAR_FAULT */
/* Radar 5V comes from the V+ (middle) pin of this servo header: about
 * 4.6 V on micro-USB power (VUSB - 0.4 V, Robo Pico datasheet). VBUS now
 * powers the XIAO. The header's signal pin stays unconnected and the
 * firmware never drives it (checked in servo.c).
 */
#define RADAR_POWER_SERVO_HEADER 12U

/* ---- ST7789 240x240: SPI0, mode 3, no CS ---------------------------- */
#define DISPLAY_SCK_PIN          6U
#define DISPLAY_MOSI_PIN         7U
#define DISPLAY_RES_PIN          19U
#define DISPLAY_DC_PIN           28U   /* VBAT-sense jumper must be open */
#define DISPLAY_WIDTH            240U
#define DISPLAY_HEIGHT           240U
#define DISPLAY_STRIP_ROWS       20U
/* SPI clock: 31.25 MHz (clk_peri / 4). S1 on 2026-10-28: 33.9 ms per full
 * frame, 2.8 ms per strip. 62.5 MHz left the screen blank until reboot.
 * Jia Shin's original test used 1 MHz (about 0.95 s per frame).
 */
#define DISPLAY_SPI_HZ           31250000U

/* ---- TTP223 touch: active high, 3V3 only ---------------------------- */
#define TOUCH_PIN                27U
#define TOUCH_ACTIVE_HIGH        1

/* ---- Buttons A / B (onboard): active low, pull-ups ------------------ */
#define BUTTON_A_PIN             20U
#define BUTTON_B_PIN             21U
#define INPUT_DEBOUNCE_US        20000U /* Section 6.2 */

/* ---- GR10-30 gesture: I2C1 ----------------------------------------- */
#define GESTURE_I2C_INDEX        1
#define GESTURE_SDA              2U
#define GESTURE_SCL              3U
#define GESTURE_INT              0U
#define GESTURE_I2C_HZ           100000U
#define GESTURE_I2C_TIMEOUT_US   2000U  /* keeps one poll under 5 ms */
#define GESTURE_POLL_MS          100U
/* A11 settled by S5 on 2026-10-28: INT idles high and pulses low. */
#define GESTURE_INT_ACTIVE_LOW   1
/* The sensor stands upright on its edge facing the user, so its axes are
 * turned and mirrored. Sensor bit reported for each hand movement as the
 * user sees it. All four directions observed in separate S5 recordings
 * on 2026-11-05 with the sensor fixed in its current mounting. Detection
 * accuracy per pass and false triggers still need validation.
 */
#define GESTURE_USER_LEFT_TO_RIGHT  GR10_DOWN
#define GESTURE_USER_RIGHT_TO_LEFT  GR10_UP
#define GESTURE_USER_TOP_TO_BOTTOM  GR10_LEFT
#define GESTURE_USER_BOTTOM_TO_TOP  GR10_RIGHT

/* ---- Buzzer and RGB LEDs (onboard) ---------------------------------- */
#define BUZZER_PIN               22U   /* board mute switch must be off */
#define RGB_LED_PIN              18U
#define RGB_LED_COUNT            2U
#define RGB_LED_BRIGHTNESS       32U   /* 0..255 scale on every colour */
/* piezo is loudest at 50% duty, so volume = duty. 100 = full (old behaviour), 0 = silent.
 * not linear - below ~5 it barely makes a sound. board mute switch still wins
 */
#define BUZZER_VOLUME_PCT        20U

/* ---- Servos (SG90 pan-tilt gimbal) ---------------------------------- */
/* S7 on 2026-10-28: GP12 and GP13 have nothing connected; GP14 drives
 * tilt (a positive angle tilted the screen DOWN). GP15 is expected to be
 * pan (Olivia Lam's test used GP14 and GP15).
 * Tilt is disabled: the head is top-heavy and the tilt servo stalled
 * loudly at +/-20 deg, so GP14 is never driven and the head is set by
 * hand. Only pan moves.
 * Retried after moving the camera lower: 1500 us still drives the head
 * forward into the bracket's end stop and stalls. To use tilt, re-seat
 * the bracket on the servo spline at the wanted angle while the servo
 * holds 1500 us, then re-run S7.
 */
#define SERVO_TILT_ENABLED       0
/* Pins that S7 sweeps to identify pan. */
#define SERVO_S7_CANDIDATES      {15U}
/* Set to 1 once S7 has confirmed the pan pin and sign below. */
#define SERVO_PINS_CONFIRMED     1
#define SERVO_PAN_PIN            15U   /* S7 2026-10-28 */
#define SERVO_TILT_PIN           14U
#define SERVO_PAN_CENTRE_US      1360  /* trimmed to face the user, 2026-10-28 */
#define SERVO_PAN_US_PER_DEG     11
/* Sign: +1 if a positive angle turns the screen to the left of a person
 * sitting in front of it (pan), or tilts it up (tilt). S7 measures it.
 */
#define SERVO_PAN_SIGN           -1    /* S7: +20 deg turned to the user's right */
#define SERVO_TILT_CENTRE_US     1500
#define SERVO_TILT_US_PER_DEG    11
#define SERVO_TILT_SIGN          -1    /* positive went down in S7 */
/* Hard pan limit, enforced in the servo driver: the NFR16 value. It was
 * +/-30 deg from 2026-10-28 to 2026-11-13; the user sat 50-60 deg off
 * centre and the head stopped short, so it was widened.
 */
#define SERVO_PAN_LIMIT_DDEG     450   /* +/-45 deg from centre */
/* TODO(confirm): tilt range on the gimbal, kept small until checked. */
#define SERVO_TILT_LIMIT_DDEG    200
#define SERVO_TILT_HOLD_DDEG     0     /* fixed tilt in the demo */
#define SERVO_MAX_DEG_PER_S      45    /* was 90: fast moves reset the radar (RADAR_FAULT after moves, 2026-11-13) */
#define SERVO_STEP_MS            20U
#define SERVO_PULSE_MIN_US       500   /* absolute SG90 limits */
#define SERVO_PULSE_MAX_US       2500

/* ---- XP and level (Olivia Lam) -------------------------------------- */
#define XP_US_PER_POINT          60000000ULL /* 1 xp per confirmed minute, FR6 */
#define XP_PER_LEVEL             60U
#define XP_CUE_EVERY_XP          30U   /* FR19 cue every 30 min of eligible time */
/* 6 digits is all the xp box on screen fits - about 1.9 years of study */
#define XP_MAX                   999999U

/* ---- Flash persistence (Olivia Lam) --------------------------------- */
/* 16 x 4 KB log just below the last sector. last sector stays P7's scratch area */
#define PERSIST_SECTORS          16U
#define PERSIST_ERASE_AHEAD      4U    /* sectors pre-erased at BOOT / IDLE_END = 64 saves */
#define PERSIST_SAVE_EVERY_XP    10U   /* periodic save every 10 min of study */
/* top up mid-session at one sector left (16 saves). 34 ms with interrupts
 * off is under one radar frame gap - the 32-byte uart fifo holds a frame
 */
#define PERSIST_LOW_FREE_PAGES   16U

/* ---- Logic-analyser markers ---------------------------------------- */
#define MARKER_A_PIN             1U
#define MARKER_B_PIN             26U

/* ---- Core ---------------------------------------------------------- */
#define EVENT_QUEUE_SLOTS        16U   /* mirrors CTRL_MBF 16 x 24 B */
#define WATCHDOG_TIMEOUT_MS      4000U
#define HEALTH_CHECKIN_US        1000000U
#define LOOP_BUDGET_US           5000U /* main loop never blocks longer */

/* ---- Session controller (apps/lockina, components/session) ---------- */
#define SESSION_ABSENCE_CONFIRM_MS   10000U    /* NFR3 */
#define SESSION_AWAY_END_MS          1800000U  /* FR22: 30 min */
#define SESSION_RETURNED_END_MS      300000U   /* FR16: 5 min */
#define SESSION_SUSPENDED_END_MS     1800000U  /* FR23: 30 min */
/* The radar counts as "sees someone" for this long after its last
 * in-range target, so one empty frame is not an absence.
 */
#define PRESENCE_RADAR_HOLD_MS       3000U
/* Presence range: closer than the tracking minimum on purpose. Hands at
 * the desk (35-45 cm) have no usable angle but do show someone is there.
 */
#define PRESENCE_MIN_RANGE_MM        150
/* The desk zone: someone standing across the room is not "at the desk".
 * Was 2500 until 2026-11-13, when a person 1.1 m off to the side kept
 * the session in STUDYING.
 */
#define PRESENCE_MAX_RANGE_MM        1500
#define PRESENCE_SIDE_MARGIN_MM      200   /* |x| may exceed y by this */
/* Slowest target that counts as moving for presence. The radar reports
 * speed in 8 cm/s steps.
 */
#define PRESENCE_SPEED_MIN_CM_S      16
/* Still rule (radar_presence.h, since 2026-11-18): after a target in
 * the zone moves, a still target within PRESENCE_STILL_RADIUS_MM of
 * where it moved keeps the person present; nothing there for
 * PRESENCE_RADAR_HOLD_MS and they have left. Replaces "movement in the
 * last 30 s", which dropped a seated person 15 times in 30 min
 * (base_nocap.log: speed read 0 or 8 cm/s, longest still stretch
 * 211 s). On leaving, the zone was empty within 2 s and AWAY came 13 s
 * later (away_cover.log).
 * Radius: seated jitter was about +/-60 mm per second; the head-move
 * ghost sits about 1 m out, 500+ mm from a seated person.
 * TODO(confirm): one hour seated with the camera covered (NFR20), and an
 * empty room after head moves.
 */
#define PRESENCE_STILL_RADIUS_MM     300
/* Safety cap: the radar alone says "present" for at most this long
 * after the last movement. 0 = no cap.
 */
#define PRESENCE_STILL_MAX_MS        300000U
/* A still target repeating exactly the same position this long is the
 * LD2450 holding a lost target, not a person (radar_presence.h). Seated:
 * never more than 2 s; after leaving: 10-18 s (2026-11-18 logs).
 */
#define PRESENCE_STALE_MS            2500U
/* After a head move the anchor moves to the target nearest its old
 * distance, within this. A head turn changes the person's angle in the
 * radar's view, not their distance (radar_presence.h).
 */
#define PRESENCE_REACQUIRE_MM        150
/* A dropped anchor's spot is remembered this long: a still target back
 * there counts again without new movement (radar_presence.h).
 */
#define PRESENCE_REMEMBER_MS         20000U
/* 1: lockina_main prints every radar report as an R line (about 11 a
 * second) so a run can be replayed through the presence rule offline
 * with tools/presence_replay.c. Used for the one-hour test.
 */
#define RADAR_RAW_LOG                0
/* Gesture turns: this many left/right gestures the same way within
 * GESTURE_CONFIRM_MS before the head turns. 1 turned the head 12 times
 * in a minute on 2026-11-13.
 */
#define GESTURE_CONFIRM_COUNT        2U
#define GESTURE_CONFIRM_MS           3000U  /* between one gesture and the next */
/* Same-way gestures closer than this are one hand movement reported
 * twice and count once. 0 = off. Set it from the gap_ms values in the
 * GESTURE lines: duplicates show as a cluster well below a deliberate
 * second swipe.
 * TODO(confirm): not measured yet.
 */
#define GESTURE_MIN_GAP_MS           0U
/* The absence alert is re-sent this often until the XIAO reports SENT. */
#define NOTIFY_RETRY_MS              30000U
#define NOTIFY_FAILURE_LIMIT         3U
/* A level-up or 30-minute picture stays on screen this long. */
#define UI_BANNER_MS                 4000U
/* Face shown after a touch or gesture reaction, then back to neutral. */
#define UI_EXPRESSION_MS             5000U
/* camera expression reactions (Olivia Lam): at most one per this long, so
 * holding a smile doesn't make LOCKINA chirp on repeat. the XIAO already
 * needs a steady face before it reports one (EXPR_STEADY_* in xiao app.h)
 */
#define EXPR_REACT_COOLDOWN_MS       15000U

/* ---- Base demo: tracking -------------------------------------------- */
/* 500 since 2026-11-13: with the radar on the head, hands and arms at
 * the desk read as a target 35-45 cm away with no usable angle.
 */
/* 250 since 2026-11-22 (seat1 + live_seat1 sweep, cost 303 -> 118):
 * seated close she reads 25-60 cm, so 500 dropped her while typing or
 * leaning. hands on the desk caused no extra false moves at 250 in
 * either recording - 300 or 350 lost her on the far-right shift
 */
#define MIN_RANGE_MM             250
/* 1200 since 2026-11-18 (was 2500): a person moving 1.8 m away pulled
 * the head 41 deg off a seated user (test3_hour2.log 15:16:49). The
 * seated user reads 0.5-0.7 m with the radar upright.
 */
#define MAX_RANGE_MM             1200
/* The radar reports speed in steps; +/-8 cm/s shows up on still targets. */
#define SPEED_MIN_CM_S           10
/* Tuned for live tracking on 2026-10-28 (first run: 2000 ms / 8 deg /
 * 600 ms felt like slow steps). P1 checks that 250 ms blanking is enough.
 */
/* 400 since 2026-11-18 (was 700): more responsive after the radar was
 * remounted upright; 2 windows = about 0.8 s after the person stops.
 */
#define TRACK_PERIOD_MS          400U
#define TRACK_MIN_SAMPLES        4U
/* A new direction must show in this many decisions in a row (about 1 s)
 * so a brief lean the other way is ignored.
 */
#define TRACK_CONFIRM_WINDOWS    2U    /* was 3; motion arming filters now */
/* A seated person reads about +/-5 deg of noise, so only follow larger
 * movements.
 */
#define TRACK_DEADBAND_DDEG      150   /* 15 deg - seated point wanders ~40 deg */
/* Radar ignored this long after the head stops. 250 was enough with the
 * radar on the base; on the head its readings take longer to calm down.
 */
/* 700 since 2026-11-18 (was 1000): big moves took 2-3 steps with 1 s
 * of blanking each. If the head now steps on to a limit after a move,
 * put it back to 1000.
 */
#define SETTLE_MS                700U
/* Radar on the head: follow only targets seen moving (tracker.h). On
 * 2026-11-13 every head move left a still target on screen about 1 m
 * away at the same angle from the radar, with nobody in the room.
 * 0 = follow still targets too.
 */
/* 0 since 2026-11-22: seated close, the radar reads her at 0-8 cm/s, so
 * arming never fired and the head froze after the first move (seat1
 * sweep: any arm >= 1000 ms cost 166, off 43, held on live_seat1). still-ghost guard is now
 * nearest-target-wins - she sits nearer than the 1 m ghost
 */
#define TRACK_MOTION_ARM_MS      0U
#define TRACK_MOTION_MIN_REPORTS 2U
/* sensitivity tuning (Olivia Lam) - from the record1 sweep (2026-11-11, cost 185 -> 31).
 * one recording only - re-sweep with more logs before trusting these.
 * tools: lockina_track_tune + tools/track_tune.py. 0 disables each one
 */
#define TRACK_FAST_OFFSET_DDEG   0     /* off - moved on arm swings */
#define TRACK_MAX_SPREAD_DDEG    0     /* off - desk range is always wide */
#define TRACK_GATE_DDEG          0     /* off since 2026-11-22 - no help in either seated sweep */
#define TRACK_LOCK_MS            1500U /* gate drops after 1.5 s with nobody inside it */
/* 0 (off) since 2026-11-18, was 30: with the radar upright a seated
 * person's reading wobbles about +/-4 deg, so a 3 deg follow-up chased
 * it in steps to the pan limit (track_fast.log, 13:20:59-13:21:11).
 */
#define TRACK_FOLLOW_UP_DDEG     0
#define TRACK_FOLLOW_UP_MS       3000U
/* deadband as sideways distance: 15 deg at 50 cm, 7 deg at 1 m, 5 deg floor.
 * fixed 15 deg felt dead when sitting further back (live1, 4-log sweep)
 */
/* 90 since 2026-11-18 (was 130, tuned with the radar on its side, when
 * height changes read as sideways wander): about 7 deg at a 70 cm seat.
 */
#define TRACK_DEADBAND_MM        130   /* 130 since 2026-11-22, seated sweeps - 90 stepped on fidgets */
#define TRACK_DEADBAND_MIN_DDEG  50    /* floor for it when far away */
#define RETURN_CENTRE_MS         10000U
/* Off with motion arming: a student sitting still is not "gone". */
#define RETURN_CENTRE_ENABLED    0
/* Sign confirmed on 2026-10-28: the head follows the user. Offset 0
 * (radar roughly under the pan axis); adjust if it settles off-centre.
 */
#define RADAR_TO_PAN_OFFSET_DDEG 0
/* 1: the radar sits on the pan head above the screen and turns with it
 * (since about 2026-11-11), so its angles are measured from where the
 * head points. 0: radar fixed to the base (the 2026-10-28 mounting).
 * 2026-11-18: the radar was mounted on its side (long edge horizontal),
 * so its "x" measured up/down, not left/right: tracking ran to a limit
 * with either sign, and a person squatting moved x by 60 cm while one
 * walking sideways did not (radar_height.log). Remounted upright as in
 * the LD2450 datasheet (Figure 6, long edge vertical). Checked with
 * lockina_head_scan (remount_check.log): slope -0.88, so sign +1; a walk
 * at 1.4 m read left +38 cm, right -67 cm (positive x = user's left).
 * Earlier presence/tracking numbers were measured with the old mounting.
 */
#define RADAR_ON_HEAD            1
#define RADAR_TO_PAN_SIGN        1
/* On since 2026-11-13 as the coarse turn: a left or right movement close
 * to the desk turns the head a step that way, then the radar refines it.
 * The sensor also fires on normal movement (about 40 in 20 min on
 * 2026-10-28), so watch for false turns.
 */
#define GESTURE_NUDGE_ENABLED    1
#define GESTURE_NUDGE_DDEG       150
#define GESTURE_PAUSE_MS         2000U

/* ---- Base demo: capture --------------------------------------------- */
#define CAPTURE_SETTLE_WAIT_MS   1500U
#define CAPTURE_TIMEOUT_MS       8000U  /* after the last retry */
/* The photo preview stays on screen this long after its last row
 * arrives (or after CAPTURE_DONE if no rows come). A button hides it.
 */
#define PHOTO_SHOW_MS            10000U

#endif
