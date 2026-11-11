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
