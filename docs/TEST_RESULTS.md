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

| ID | Checks | Pass criterion | Result | Date / log |
| --- | --- | --- | --- | --- |
| S1 | ST7789: 5 colour fills at 15.6 and 31.25 MHz SPI (62.5 MHz blanked the screen); time per full frame and per 240x20 strip; colour bars and text at each clock | Measured. Person confirms which clocks look clean; the highest clean clock goes in `DISPLAY_SPI_HZ` | | |
| S2 | TTP223 touch on GP27: press/release events, debounce | Exactly 5 presses and 5 releases for 5 taps | | |
| S3 | Buttons A (GP20) / B (GP21) | Exactly 3 presses and 3 releases each | | |
| S4 | Buzzer (GP22) four tones, WS2812 (GP18) red/green/blue/white | Person confirms tones and colours | | |
| S5 | GR10-30: product ID, guided left-right and top-bottom waves, INT pin (GP0) activity | Measured: sensor present, orientation (`GESTURE_ROTATE_90`), INT polarity (A11) | | |
| S6 | LD2450 radar on UART1: 10 s frame count, bad frames, overflow, live targets | >= 50 frames in 10 s, 0 bad frames, 0 overflow bytes | | |
| S7 | Servo identify: GP12-GP15 swept +/-20 deg at 20 deg/s; person says pan/tilt/none and direction | Measured: pan pin and sign found; values copied to `lockina_config.h` | | |
| S8 | XIAO link: HELLO, heartbeats, CRC errors, 5 ACKed MOTION frames | Link up, >= 8 heartbeats in 10 s, 0 CRC errors, 5/5 ACKs | | |

## Pairwise tests

| ID | Parts | Checks | Pass criterion | Result | Date / log |
| --- | --- | --- | --- | --- | --- |
| P1 | Servo + radar | 20 pan moves of +/-15 deg; radar targets that appear or jump > 300 mm while moving, settling (600 ms) and still; with and without self-motion blanking; resets | Measured. Run on the power bank. Shows whether blanking is needed | | |
| P2 | Display + radar | 10 s of continuous full-screen redraws while the radar streams | 0 overflow bytes, 0 bad frames, >= 50 radar frames | | |
| P3 | Touch + display | Touch edge to feedback strip sent: 30 trials on a still screen, 30 during animation. GP1 high on the edge, low when sent (logic analyser) | Max <= 200 ms in both (NFR1) | | |
| P4 | Radar + link | 60 s with radar streaming and a MOTION frame every 100 ms | 0 radar overflow/bad, 0 link CRC errors, 0 missed heartbeats, every frame ACKed | | |
| P5 | Gesture + touch | Touch latency (15 trials) while the gesture sensor is polled every 10 ms | Max <= 200 ms | | |
| P6 | Touch -> camera | Touch to CAPTURE_DONE, 10 trials, including link retries | 10/10 captures OK; times recorded | | |
| P7 | Flash + radar (X1-lite) | Erase and program the last 4 KB flash sector only, timed, while the radar streams; read-back check | Measured: erase/program time, frames lost, UART overrun | | |
| P8 | Servo power soak | 200 pan moves of +/-20 deg with the radar on (NFR15). A reset during the soak is reported at the next boot | 200 moves, no reset. Run on the power bank | | |

## Not covered by these tests

- Servo supply voltages for NFR15 (VBUS >= 4.5 V, servo V+ >= 4.0 V) need a
  meter or scope during P8.
- P3 software times should be checked once against a logic analyser on GP1.
