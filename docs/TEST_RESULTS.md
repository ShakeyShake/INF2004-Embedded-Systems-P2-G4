# LOCKINA integration test results

Firmware: `lockina_selftest` (`scripts/build.ps1 -Test selftest`). Each test
prints one machine-readable line:

```
TEST <id> RESULT PASS|FAIL|MEASURED key=value ...
```

`MEASURED` means the test records numbers without a fixed pass line, or a
person has to confirm what they saw. A result is only filled in from a real
serial log in `logs/`; anything that needs eyes or hands is marked as
confirmed by the person at the desk.

## Single-component tests

The rows below record the dated original runs. The S5 raw vertical-direction
observation from 2026-10-28 is superseded for the current mounting by the
2026-11-05 gesture verification below.

| ID | Checks | Pass criterion | Result | Date / log |
| --- | --- | --- | --- | --- |
| S1 | ST7789: 5 colour fills at 15.6 and 31.25 MHz SPI (62.5 MHz blanked the screen); time per full frame and per 240x20 strip; colour bars and text at each clock | Measured. Person confirms which clocks look clean; the highest clean clock goes in `DISPLAY_SPI_HZ` | MEASURED. 15.6 MHz: 63.5 ms/frame, 5.3 ms/strip. 31.25 MHz: 33.9 ms/frame, 2.8 ms/strip. 62.5 MHz: 19.5 ms/frame but left the screen blank until reboot. Kept 31.25 MHz; bars not individually checked by eye | 2026-10-28, selftest_1.log |
| S2 | TTP223 touch on GP27: press/release events, debounce | Exactly 5 presses and 5 releases for 5 taps | PASS. 5 presses, 5 releases, 10 IRQ edges, edge-to-event 20 ms each | 2026-10-28, selftest_1.log |
| S3 | Buttons A (GP20) / B (GP21) | Exactly 3 presses and 3 releases each | Criterion FAIL (A=4, B=3) because 4 presses were made; person confirmed. Every press had its release, 0 bounces: buttons work | 2026-10-28, selftest_1.log |
| S4 | Buzzer (GP22) four tones, WS2812 (GP18) red/green/blue/white | Person confirms tones and colours | PASS. Person confirmed 4 tones and red/green/blue/white | 2026-10-28, selftest_1.log |
| S5 | GR10-30: product ID, guided left-right and top-bottom waves, INT pin (GP0) activity | Measured: sensor present, orientation (`GESTURE_ROTATE_90`), INT polarity (A11) | MEASURED. Product 0x021F, 0 I2C errors, max poll 0.6 ms. Left-to-right reads DOWN, top-to-bottom reads RIGHT (sensor mounted on its edge). INT idles high, 14 edges for 7 gestures: active low (A11) | 2026-10-28, selftest_1.log |
| S6 | LD2450 radar on UART1: 10 s frame count, bad frames, overflow, live targets | >= 50 frames in 10 s, 0 bad frames, 0 overflow bytes | PASS. 113 frames in 10 s, 0 bad, 0 overflow, ring high water 181 B | 2026-10-28, selftest_1.log |
| S7 | Servo identify: GP12-GP15 swept +/-20 deg at 20 deg/s; person says pan/tilt/none and direction | Measured: pan pin and sign found; values copied to `lockina_config.h` | MEASURED. GP12, GP13: nothing. GP14: tilt (positive = down), stalled loudly under the head's weight, so tilt is disabled. GP15: pan, sign -1. Centre trimmed to 1360 us to face the user. Manual check after re-mounting the camera: pan +/-15 deg smooth and quiet; tilt at 1500 us still stalls against the bracket, so tilt stays unpowered | 2026-10-28, selftest_1/2.log |
| S8 | XIAO link: HELLO, heartbeats, CRC errors, 5 ACKed MOTION frames | Link up, >= 8 heartbeats in 10 s, 0 CRC errors, 5/5 ACKs | PASS. Link up, 10 heartbeats in 10 s, 0 CRC errors, 5/5 ACKs, RTT avg 13.7 ms (max 13.8; about 10 ms of it is the XIAO's UART read wait), 0 retries | 2026-10-28, demo_1.log |

## Pairwise tests

| ID | Parts | Checks | Pass criterion | Result | Date / log |
| --- | --- | --- | --- | --- | --- |
| P1 | Servo + radar | 20 pan moves of +/-15 deg; radar targets that appear or jump > 300 mm while moving, settling (600 ms) and still; with and without self-motion blanking; resets | Measured. Run on the power bank. Shows whether blanking is needed | | |
| P2 | Display + radar | 10 s of continuous full-screen redraws while the radar streams | 0 overflow bytes, 0 bad frames, >= 50 radar frames | PASS. 294 full redraws in 10 s (29.4/s), max frame 34 ms, max display poll 0.44 ms; radar 112 frames, 0 overflow, 0 bad | 2026-10-28, selftest_1.log |
| P3 | Touch + display | Touch edge to feedback strip sent: 30 trials on a still screen, 30 during animation. GP1 high on the edge, low when sent (logic analyser) | Max <= 200 ms in both (NFR1) | PASS. Idle: 30 taps, max 23 ms, avg 23 ms. Animation: 30 taps, max 26 ms, avg 23 ms (5 animation trials read 20-21 ms because a strip rendered before the tap was counted; fixed after this run, true worst case about 26-29 ms). About 20 ms is the debounce. Logic analyser on GP1 not yet used | 2026-10-28, selftest_2.log |
| P4 | Radar + link | 60 s with radar streaming and a MOTION frame every 100 ms | 0 radar overflow/bad, 0 link CRC errors, 0 missed heartbeats, every frame ACKed | PASS. 60 s: radar 675 frames, 0 overflow, 0 bad; link 600 MOTION frames sent and ACKed, 0 CRC errors, 0 retries, 59/59 heartbeats, 0 RX overflow | 2026-10-28, demo_1.log |
| P5 | Gesture + touch | Touch latency (15 trials) while the gesture sensor is polled every 10 ms | Max <= 200 ms | PASS. 15 taps, max 23 ms, avg 23 ms (same as P3 idle). Gesture polled 1066 times in 11 s, max poll 0.58 ms, 0 I2C errors | 2026-10-28, selftest_2.log |
| P6 | Touch -> camera | Touch to CAPTURE_DONE, 10 trials, including link retries | 10/10 captures OK; times recorded | PASS. 10/10 captures, touch to CAPTURE_DONE avg 99 ms, max 117 ms, 0 link retries; XIAO dropped 2 frames captured before each request. First run (avg 62 ms) returned pre-touch frames and was fixed. Image content: on 2026-10-29 the base demo showed the photo preview on the Pico screen and the person confirmed it shows the scene (JPEGs 14057 and 12222 bytes, 10800/10800 preview pixels received). After pacing the preview by the baud rate it arrives in 3.4 s (was 11 s), 0 CRC errors, 0 retries, Pico loop max 0.67 ms | 2026-10-28, demo_1.log, xiao_console_p6c.log; 2026-10-29, photo_pico.log, photo_xiao.log, photo_xiao2.log |
| P7 | Flash + radar (X1-lite) | Erase and program the last 4 KB flash sector only, timed, while the radar streams; read-back check | Measured: erase/program time, frames lost, UART overrun | MEASURED. Erase 34.3 ms, page program 0.6 ms, read-back OK; radar 22 frames before / 23 after, 0 lost, no UART overrun | 2026-10-28, selftest_1.log |
| P8 | Servo power soak | 200 pan moves of +/-20 deg with the radar on (NFR15). A reset during the soak is reported at the next boot | 200 moves, no reset. Run on the power bank | | |

## Not covered by these tests

- Servo supply voltages for NFR15 (VBUS >= 4.5 V, servo V+ >= 4.0 V) need a
  meter or scope during P8.
- P3 software times should be checked once against a logic analyser on GP1.

## Gesture direction verification (2026-11-05)

Olivia verified all four interpreted directions with the sensor fixed in
its tested mounting. Left-to-right means RIGHT to the user. The sensor is
mounted sideways, so its raw direction names differ from the interpreted
directions after the software mapping:

| Physical hand movement | Interpreted direction | Raw sensor reading (before mapping) |
| --- | --- | --- |
| Left-to-right | RIGHT | DOWN |
| Right-to-left | LEFT | UP |
| Top-to-bottom | DOWN | LEFT |
| Bottom-to-top | UP | RIGHT |

The live monitor spells out the interpreted movement: `LEFT_TO_RIGHT`
means RIGHT, `RIGHT_TO_LEFT` means LEFT, `TOP_TO_BOTTOM` means DOWN, and
`BOTTOM_TO_TOP` means UP. The raw reading is retained separately for
diagnostics; raw DOWN on a left-to-right pass does not mean the corrected
software labels that pass as DOWN.

The final live-monitor run on the updated self-test firmware lasted
73.582 s and recorded 11 events: right 2, left 5, down 2, up 2, other 0,
with 0 I2C errors. Olivia confirmed the displayed labels correct. Counts
are sensor events, not physical-pass accuracy scores; accuracy and false
triggers were not quantified. Gesture INT remains active low and production
nudges remain disabled.

Local recording: `logs/olivia_gesture_retest_20261105.log` (gitignored).

## Radar and gesture fixes (2026-11-18)

Firmware: `lockina_main_fast` (time x60; presence, gestures and the radar
run in real time) unless stated. Numbers come from the `SUMMARY` line
(totals since boot) and the `GESTURE` / `RADAR` lines. Logs in `logs/`
(gitignored).

### Before the radar was remounted

| Test | Result | Log |
| --- | --- | --- |
| Deliberate double swipes (2 the same way within 3 s) | 8/8 turned the right way, once the hand is lifted on the way back. Swiping back and forth fails: the return stroke reads as the opposite direction | check.log |
| 30 min normal study, no deliberate gestures | Gesture turns 1 (was 69 in 30 min on 2026-11-13). Radar faults 0 in 53 head moves (was 9). Radar alone dropped the seated person 15 times (old rule: movement in the last 30 s); longest still stretch 211 s | base_nocap.log |
| Leave with the camera covered | Desk zone empty within 2 s, AWAY 13 s after leaving. No target left at the empty seat | away_cover.log |

### Radar mounting

Tracking ran to a pan limit with either `RADAR_TO_PAN_SIGN`. A head scan
(new firmware `lockina_head_scan`: head held at 0, +/-15, +/-30 deg while
the person sits still) gave slope -0.06, -0.08 and -0.15 at 0.5, 0.7 and
1.3 m: the radar's angle did not follow the head. Walking sideways at
1.4 m did not move x; squatting moved it by 60 cm. The LD2450 was mounted
on its side (long edge horizontal), so x measured height. Remounted
upright as in the datasheet (Figure 6):

| Check | Result | Log |
| --- | --- | --- |
| Head scan | slope -0.88, `sign_guess=+1` (matches `RADAR_TO_PAN_SIGN 1`) | remount_check.log |
| Walk at 1.4 m | centre -13 cm, left +38 cm, right -67 cm (positive x = user's left) | remount_check.log |
| Stand / squat at 1.1 m | x -10 to -17 cm, unchanged | remount_check.log |
| Tracking | Follows the person left and right after retuning (deadband 90 mm, period 400 ms, settle 700 ms, follow-up off) | track_fast.log |

### After the remount

| Test | Result | Log |
| --- | --- | --- |
| Seated about 6 min, camera covered | 0 radar drops, `false_pending=0`, longest still stretch 45 s held by the still rule | presence_remount5.log |
| Double swipe, then leave at once, camera covered | First run: AWAY 70 s after the swipe; the LD2450 repeated the last position to the millimetre for 11-18 s after the person left. Fixed (readings frozen for 2.5 s stop counting; never seen while seated). Rerun: AWAY 20 s after the swipe; a frozen head-move ghost 21 cm away was ignored | presence_remount6.log |
| 30 min normal study, camera uncovered, tracking on | Gesture turns 0 (11 gestures from normal movement, all ignored). Radar faults 0 in 33 tracking moves. Radar drops 0, `false_pending=0`, radar "present" for all 1795 s; the camera lost the person for 20 s in total and the radar covered every one | test2_normal.log |

Known behaviour: the tracker follows the nearest moving target, so while
typing or writing the head sometimes turns toward the hand (by up to about
30 deg) and returns within about 10-15 s. `TRACK_CONFIRM_WINDOWS 3`
reduces this. Place LOCKINA so the head faces the seat when centred; with
the seat about 45 deg off, tracking sat at its pan limit.

### One hour seated (NFR20)

Firmware `lockina_main` (real time) with `RADAR_RAW_LOG 1`, so every radar
report is in the log and can be replayed with `tools/presence_replay.c`.

The first three attempts, with the camera covered, each found a way the
radar alone lost a seated person; each was fixed in `radar_presence.c`
and covered by a host test:

| Attempt | What went wrong | Fix |
| --- | --- | --- |
| test3_hour.log | Something moving 2 m away, then an arm 27 cm from the body, took the anchor; false AWAY after 2 min | A still target at the anchor keeps it; movement elsewhere does not move it |
| test3_hour2.log | A target 1.8 m away pulled the head 41 deg; the seated person moved about 40 cm in the radar's view and was dropped. The LD2450 target also slid 80 cm away from the person at speed 0 | After a head move the anchor is found again by distance; tracking ignores targets beyond 1.2 m; the anchor moves at most 15 mm per report; a dropped spot is remembered for 20 s |
| test3_hour3.log | One report without the person, while something moved 1.1 m away, gave that target the anchor; false AWAY after 10 min | A mover takes the anchor only after the anchor has been empty for 1 s |

Final run (camera uncovered, as in normal use):

| Check | Result | Log |
| --- | --- | --- |
| 62 min seated (15:55:18-16:57:33) | No false AWAY, `false_pending=0`. Radar "present" for all 3741 s; the camera saw the person 78 % of the time. Radar faults 0, gesture turns 0 (11 gestures from normal movement) | test3_hour4.log |
| Then camera covered, double swipe, walk out | AWAY 17 s after the swipe | test3_hour4.log |

On coming back the person stood about 1.8 m away, at the edge of the
1.5 m desk zone, and the state switched between AWAY and RETURNED about
ten times until they sat down.

The 470 uF capacitor across the radar supply was not fitted; no
drop-outs were seen without it in about 3 hours of runs.

Found during testing (other areas): the persist log filled on long
`lockina_main_fast` runs (`free_pages=0`, every later `SAVE ok=0`); the
pan servo buzzes when turning to the user's left; buttons GP20/GP21 gave
no events.

## Olivia's checks after the remount (2026-11-22)

| Check | Result | Log |
| --- | --- | --- |
| Buttons A/B, selftest S3 | PASS, 3 presses each, 0 bounces - the earlier "no events" was not reproduced | selftest_s3.log |
| Servo buzz on the left | Gone. A cable at the robot's right side pulled at full turn (also cut the radar out at the left limit). Given slack: no hum at any angle from 45° left to 45° right, head holds position with the servo off | servo_hold3.log |
| 200 servo moves, no multimeter (`lockina_power_soak` reads VSYS on ADC3) | PASS: 0 radar faults in 2423 frames, VSYS 4.59 V idle, lowest 4.42 V (dip 0.13 V), servo V+ about 4.32 V. Laptop USB starts low - a power bank should do better | power_soak.log |
| Persist log full on long runs | Fixed: `persist_top_up` erases one sector mid-session at 16 free pages. Host test: 2000 saves without an IDLE_END, all land. 15 saves in a short fast run, all ok | final_fast.log |
| Camera expressions end to end | Big smile: `EXPRESSION happy ... REACTED` twice, back to neutral between. Frown: not detected (upset is the weak class) | final_fast.log |

## Belle's camera and web checks (2026-11-23)

XIAO built and flashed from `main` (1133e30); the Pico was running
`lockina_main_fast` in a session. Both consoles logged at once over USB.
The room was dark (about 05:00), camera facing the seated person. Logs
and pictures are in `logs/belle-2026-11-23/`.

| Check | Result | Log |
| --- | --- | --- |
| FR10: PRESENCE once per second | PASS. 297 vision cycles in 318 s: median 1.000 s apart, longest 3.0 s, 17 gaps over 1.5 s. Every longer gap falls at the same seconds each minute, on a main-fast level-up or 30-minute cue reaction move (vision skips while the head moves); at normal time those come once an hour and every 30 min. Pico: `cam=off` 0 of 315 s, link up throughout, 0 CRC errors, 0 retries. Planned 10 min; stopped after 5 min 18 s when the hotspot and both USB links dropped | fr10_xiao.log, fr10_pico.log |
| Camera hit rate in a dark room | 33 % of cycles had a person box; camera presence changed 6 times in 5 min. The radar covered every gap and the session stayed in studying | fr10_xiao.log, fr10_pico.log |
| FR27: web pages on the hotspot | PASS. `/` 200 in 221 ms (live view with boxes), `:81/stream` MJPEG about 5 fps (53 frames in 10 s), `/capture` 640x480 JPEG in 286 ms, `/presence` valid JSON. The stream was open during the FR10 run without losing vision cycles | root.html, capture.jpg, stream_frame.jpg, presence.json |
| FR27: `/last.jpg` | NOT TESTED. Returns 404 "No photo yet", which is right: `lockina_main` never sends CAPTURE_REQ. Needs the photo on AWAY (FR18) | |

Note for NFR11: the longest PRESENCE gap (3.0 s, during a reaction move)
sits at the 3 s limit without any Telegram traffic.

