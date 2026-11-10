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
/* Hard pan limit, enforced in the servo driver. NFR16 allows +/-45 deg;
 * the user asked for a tighter limit on 2026-10-28.
 */
#define SERVO_PAN_LIMIT_DDEG     300   /* +/-30 deg from centre */
/* TODO(confirm): tilt range on the gimbal, kept small until checked. */
#define SERVO_TILT_LIMIT_DDEG    200
#define SERVO_TILT_HOLD_DDEG     0     /* fixed tilt in the demo */
#define SERVO_MAX_DEG_PER_S      90    /* was 60; raised for live tracking */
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

/* ---- Logic-analyser markers ---------------------------------------- */
#define MARKER_A_PIN             1U
#define MARKER_B_PIN             26U

/* ---- Core ---------------------------------------------------------- */
#define EVENT_QUEUE_SLOTS        16U   /* mirrors CTRL_MBF 16 x 24 B */
#define WATCHDOG_TIMEOUT_MS      4000U
#define HEALTH_CHECKIN_US        1000000U
#define LOOP_BUDGET_US           5000U /* main loop never blocks longer */

/* ---- Base demo: tracking -------------------------------------------- */
#define MIN_RANGE_MM             300   /* ignore the gimbal head itself */
#define MAX_RANGE_MM             2500
#define SPEED_MIN_CM_S           5
/* Tuned for live tracking on 2026-10-28 (first run: 2000 ms / 8 deg /
 * 600 ms felt like slow steps). P1 checks that 250 ms blanking is enough.
 */
#define TRACK_PERIOD_MS          700U
#define TRACK_MIN_SAMPLES        4U
/* A new direction must show in this many decisions in a row (about 1 s)
 * so a brief lean the other way is ignored.
 */
#define TRACK_CONFIRM_WINDOWS    3U
/* A seated person reads about +/-5 deg of noise, so only follow larger
 * movements.
 */
#define TRACK_DEADBAND_DDEG      150   /* 15 deg - seated point wanders ~40 deg */
#define SETTLE_MS                250U  /* self-motion blanking after a move */
/* sensitivity tuning (Olivia Lam) - from the record1 sweep (2026-11-11, cost 185 -> 31).
 * one recording only - re-sweep with more logs before trusting these.
 * tools: lockina_track_tune + tools/track_tune.py. 0 disables each one
 */
#define TRACK_FAST_OFFSET_DDEG   0     /* off - moved on arm swings */
#define TRACK_MAX_SPREAD_DDEG    0     /* off - desk range is always wide */
#define TRACK_GATE_DDEG          100   /* stick within 10 deg of last target */
#define TRACK_LOCK_MS            1500U /* gate drops after 1.5 s with nobody inside it */
#define TRACK_FOLLOW_UP_DDEG     30    /* 3 s after a move: fix > 3 deg */
#define TRACK_FOLLOW_UP_MS       3000U
/* deadband as sideways distance: 15 deg at 50 cm, 7 deg at 1 m, 5 deg floor.
 * fixed 15 deg felt dead when sitting further back (live1, 4-log sweep)
 */
#define TRACK_DEADBAND_MM        130
#define TRACK_DEADBAND_MIN_DDEG  50    /* floor for it when far away */
#define RETURN_CENTRE_MS         10000U
#define RETURN_CENTRE_ENABLED    1
/* Sign confirmed on 2026-10-28: the head follows the user. Offset 0
 * (radar roughly under the pan axis); adjust if it settles off-centre.
 */
#define RADAR_TO_PAN_OFFSET_DDEG 0
#define RADAR_TO_PAN_SIGN        1
/* Off: the sensor reports gestures from normal movement in front of it
 * (about 40 in 20 min on 2026-10-28) and kept moving the head.
 */
#define GESTURE_NUDGE_ENABLED    0
#define GESTURE_NUDGE_DDEG       100
#define GESTURE_PAUSE_MS         5000U

/* ---- Base demo: capture --------------------------------------------- */
#define CAPTURE_SETTLE_WAIT_MS   1500U
#define CAPTURE_TIMEOUT_MS       8000U  /* after the last retry */
/* The photo preview stays on screen this long after its last row
 * arrives (or after CAPTURE_DONE if no rows come). A button hides it.
 */
#define PHOTO_SHOW_MS            10000U

#endif
