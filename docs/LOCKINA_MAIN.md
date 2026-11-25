# LOCKINA main firmware: every part together

> Final UI and Telegram additions: see [FINAL_UI_TELEGRAM.md](FINAL_UI_TELEGRAM.md) and [FINAL_HARDWARE_TESTS.md](FINAL_HARDWARE_TESTS.md). Those changes require fresh device testing.

Owner: Shi Qi (session control and integration). Firmware: `lockina_main`
(real time) and `lockina_main_fast` (time x15, for testing). The XIAO
runs Belle's firmware from `xiao/`.

This is the product firmware. The demo apps (`reactions`, `base`, `ui`,
`selftest`) stay as they were, for testing one part at a time.

## What it does

| State | Screen (artwork) | LEDs | What happens |
| --- | --- | --- | --- |
| WAITING | Hello (Jia Shin) | blue | After boot. A touch starts a session |
| STUDYING | Expression face with XP and level (Olivia Lam) | green | 1 XP per minute of confirmed presence. The head turns toward movement. A touch or a wave gets a happy reaction |
| ABSENCE_PENDING | same as STUDYING | yellow | Nobody seen by any working sensor. Time is provisional: counted if they turn out to be there, dropped if not. The head stops moving |
| AWAY | Paused (Jia Shin) | orange | After 10 s of absence: away sound, XP saved, one Telegram alert. Ends the session after 30 min |
| RETURNED | Resume (Jia Shin) | cyan | Someone is back: prompt sound. A touch resumes. Ends the session after 5 min without a touch |
| SUSPENDED | Paused + "SENSOR FAULT" | red | Radar and camera both unavailable. A touch resumes once a sensor works and sees someone. Ends after 30 min |
| ENDED | Ended (Jia Shin) | purple | XP saved, flash maintenance. A touch starts a new session |

Level-up and 30-minute pictures show for 4 s over the STUDYING screen.

| Input | Action |
| --- | --- |
| Touch | Start / resume / start again. While studying: a pat (happy face) |
| Button A, hold 3 s | End the session |
| Button B, press | Head back to centre |
| Button B, hold 1 s | Radar tracking on / off |
| Button B, hold 10 s (WAITING or ENDED only) | Demo reset: XP, level, study time and sessions back to 0. Ignored if B was held at boot |
| Hand moving left or right near the gesture sensor | Head turns a 15 deg step that way, then the radar refines it |
| Wave or hover over the gesture sensor | Happy reaction (Plan B, FR25) |

### Who provides what

| Part | Owner | Code |
| --- | --- | --- |
| Session state machine, presence fusion, this app | Shi Qi | `pico/components/session`, `pico/apps/lockina` |
| Radar parser and gesture driver | Olivia Ee | `pico/components/mmwave`, `pico/components/gesture` |
| Radar tracker and its tuning | Shi Qi, Olivia Lam | `pico/apps/base_demo/tracker.c`, `docs/TRACKING_TUNING.md` |
| XP, flash persistence, reactions, servo moves | Olivia Lam | `pico/components/xp`, `persist`, `reactions`, `motion` |
| Screen artwork | Jia Shin, Olivia Lam | `pico/apps/ui_preview/*.h`, `pico/apps/reactions_demo/expression_images.h` |
| Camera person detection, Pico-XIAO link | Belle | `xiao/src/vision_task.c`, `shared/lockina_link` |
| Telegram alert | Jia Shin | `xiao/src/telegram_test.c` |

### Presence rule (NFR3)

Two sources: the radar and the camera. Each is *healthy* or not, and if
healthy says *present* or not.

- Present if any healthy source sees someone.
- Absent only when every healthy source sees nobody, for 10 s.
- No healthy source: SUSPENDED.

Radar: healthy while frames arrive. Present when it has a target in the
desk zone (15 cm to 1.5 m, roughly in front of the head) and something
there moved at 16 cm/s or more in the last 30 s. A still target alone does
not count: with the radar on the head, still objects stay reported in an
empty room. The radar is ignored while the head moves and for 1 s after.
Camera: healthy while the link is up and a PRESENCE message arrived in the
last 5 s.

So leaving is confirmed 10 s after the camera loses the person if the
radar has seen no movement for 30 s, and up to 40 s after the last
movement otherwise. Every second the log also prints
`RADAR zone=.. moving=.. vmax=..` (readings in the zone, readings that
counted as moving, fastest speed in cm/s) for tuning these numbers.

## Build and flash

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1 -Test main        # real time
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1 -Test main-fast   # time x60
```

macOS / Linux: `scripts/build.sh main` or `scripts/build.sh main-fast`.
Output: `build-integration/lockina_main.uf2` (about 1.1 MB; the flash log
starts at 1.98 MB). Flash as in [INTEGRATION.md](INTEGRATION.md).

`main-fast`: one second of study counts as 15 s, so the 30-minute cue comes every
2 min and a level-up every 4 min; the 5 and 30 minute time-outs take 20 s and
2 min. The 10 s absence window stays
real.

Telegram needs `TELEGRAM_BOT_TOKEN` and `TELEGRAM_CHAT_ID` in
`xiao/src/secrets.h` (gitignored), next to the Wi-Fi name and password.
Without them the XIAO reports FAILED and the Pico keeps the alert pending.

## Serial output

One line per second:

```
LOCKINA t=120 state=studying xp=12 level=1 eligible_s=118 radar=yes cam=no people=0 link=up track=on heading=+0 x=-80 y=640 fps=11 episode=0 alert=none sent=0 false_pending=1 saves=3 loop_max_us=900
```

`radar` / `cam`: `yes`, `no`, or `fault` / `off` when not healthy.
`false_pending`: absence windows that ended with the person still there.
Also `STATE`, `SAVE`, `TRACK`, `GESTURE`, `CAMERA`, `TELEGRAM` and `EVENT`
lines as they happen.

Once a minute, running totals since boot. The last `SUMMARY` line of a run
is its result for the radar and gesture checks below:

```
SUMMARY t=1800 radar_faults=0 faults_after_move=0 fault_s=0 fault_ms_max=0 radar_drops=0 motion_gap_max_s=21 gestures=14 gesture_turns=1 head_busy=2 duplicates=0 runs_expired=9 false_pending=0
```

- `radar_faults` / `faults_after_move`: drop-outs, and how many began
  within 2 s of a head move. `fault_s` / `fault_ms_max`: total and longest
  silent time.
- `radar_drops`: times the radar alone went from present to absent while
  studying. Each one is a false AWAY if the camera is also unsure.
  `motion_gap_max_s`: longest time while seated with no movement the
  radar counted, so how long the still rule had to carry someone (it
  gives up at `PRESENCE_STILL_MAX_MS`, 5 min).
- `gestures` (left/right only), `gesture_turns`, and why the rest did not
  turn: `head_busy` (seen while the head moved or settled; this also clears
  the run), `duplicates` (closer than `GESTURE_MIN_GAP_MS`),
  `runs_expired` (no matching second gesture in time).

Each left/right gesture also prints a line, e.g.
`GESTURE DOWN user=LEFT_TO_RIGHT counted run=1/2 gap_ms=5400`. A run that
turns the head ends in `TURNED` (or `blocked` if the head was not allowed
to move).

## Tests

Use `lockina_main_fast` unless a test says otherwise. Record results from
the serial log (`python tools/serial_bridge.py --port COMx --log logs/main.log`).

| ID | Check | Pass |
| --- | --- | --- |
| M1 | Boot | Hello screen, blue LEDs, `BOOT restored=1` with the saved XP, head centred. Nothing counts yet |
| M2 | Start | Touch: greet sound, `STATE studying`, face with XP and level, green LEDs |
| M3 | Counting | Sit in view: XP goes up 1 per second (fast build). `radar=yes` or `cam=yes` every second |
| M4 | Level-up and cue | Level-up picture and sound at 60 XP, 30-minute picture at every 30 session XP, `SAVE reason=level_up` / `periodic` |
| M5 | Short absence | Leave for 5 s and come back: yellow LEDs, then green again, no away sound, `false_pending` goes up by 1, XP not lost |
| M6 | Confirmed absence | Leave for 15 s: `STATE away` about 10 s after leaving, away sound, Paused screen, `SAVE reason=away`, one `TELEGRAM request`. XP stops |
| M7 | Telegram | A message arrives; `TELEGRAM: episode N SENT`; `alert=none sent=1`. Leave again later: a second message with episode N+1, never two for one absence |
| M8 | Return | Come back: `STATE returned`, prompt sound, Resume screen. XP still stopped. Touch: `STATE studying`, XP continues |
| M9 | Touch with nobody there | In RETURNED, cover the camera and step out of radar view, reach in and touch: "I can't see you yet", state unchanged |
| M10 | Time-outs | Stay away 30 s (fast build): `STATE ended`, `SAVE reason=idle_end`. Start again, leave, come back and do not touch for 5 s: `STATE ended` |
| M11 | End by button | Hold A 3 s while studying: `STATE ended`, Ended screen, `IDLE_END maintenance` line. Touch starts a new session |
| M12 | XIAO unplugged (NFR5) | Unplug the XIAO 5V wire: `cam=off link=down`, the session carries on with the radar alone |
| M13 | Both sensors gone (FR23) | Also unplug the radar's 4-wire plug: `radar=fault`, `STATE suspended`, red LEDs. Plug it back: still suspended until a touch with someone in view |
| M14 | Power cut (FR8) | Unplug the Pico mid-session and plug it back in: Hello screen, XP at least the last `SAVE` value |
| M15 | No moves while away (NFR16) | In AWAY and RETURNED: move around, press B, wave. The head never moves |
| M16 | Tracking and gesture | While studying: shift sideways, the head follows after you stop. Move a hand left to right near the gesture sensor: a 15 deg step that way |
| M17 | Loop time | `loop_max_us` stays under 5000 except on the `IDLE_END` line |
| M18 | Real time | `lockina_main`: 10 min of study gives 10 XP and one periodic save |

| ID | Result | Date / log |
| --- | --- | --- |
| M1 | PASS by log: `restored=1`, XP 4155 restored, state waiting. Screen and LEDs not reported | 2026-11-13, main_1.log |
| M2 | PASS by log: touch gave `STATE studying`. Sound and screen not reported | 2026-11-13, main_1.log |
| M3 | PASS by log: XP +1 per second for 77 s seated, no false AWAY. The radar alone would have failed: longest gap between counted movements 27 s (hold was 15 s, now 30 s); the camera covered it | 2026-11-13, main_3.log |
| M4 | PASS by log: `SAVE reason=level_up` at 4200, 4260, 4320; periodic save every 10 XP | 2026-11-13, main_1.log |
| M5 | PASS by log: four pending windows ended with presence, XP kept | 2026-11-13, main_1.log |
| M6 | PASS, confirmed by the person at the desk ("paused"): `STATE away` 10 s after `absence_pending`, `SAVE reason=away`, one `TELEGRAM request`. The radar was in fault for this absence, so the camera alone confirmed it. Earlier builds failed here (radar present in an empty room; fixed by the desk zone and the movement rule) | 2026-11-13, main_3.log |
| M7 | FAIL as expected: `TELEGRAM: episode 1 FAILED`, no bot token in `secrets.h`. The alert stayed pending | 2026-11-13, main_3.log |
| M8 | PASS by log: `STATE returned` when the camera saw a person, touch gave `STATE studying`, eligible time unchanged across the absence | 2026-11-13, main_3.log |
| M11 | PASS by log: A held gave `STATE ended`, `SAVE reason=idle_end`, `IDLE_END maintenance erased=2 erase_us=32944` | 2026-11-13, main_1.log |
| M9, M10, M12-M18 | not run | |

Host tests (`test_session`) cover the state machine without hardware: start,
counting from one source, provisional time kept or dropped, one alert per
episode, the 30 min / 5 min / suspended time-outs, touch refused with
nobody seen, sensor faults and the button end.

## Not confirmed on hardware

| Item | Why open | How to close it |
| --- | --- | --- |
| The whole firmware (M1-M18) | Built and unit-tested only | Run the table above |
| Radar presence rule | Movement in the last 30 s dropped a seated person 15 times in 30 min (2026-11-18, base_nocap.log; still stretches up to 211 s). Now (`radar_presence.c`, host-tested): after movement, a still target within 30 cm of where it moved keeps the person present; the spot empty for 3 s means they left. Leaving with the camera covered under the old rule: AWAY 13 s later, zone empty within 2 s (away_cover.log). Not shown with the new rule: an hour seated (NFR20), leaving, an empty room after head moves | One hour seated with the camera covered: last `SUMMARY` shows `radar_drops=0`. Then leave: `STATE away` within about 15 s. `RADAR` lines show `anchor=1` while seated |
| Camera person detection at desk distance | On 2026-11-13 it flipped between person and nobody every few seconds with someone seated in front | Log `CAMERA` lines for 10 min seated. Belle: detection threshold, or face detection instead of body detection |
| Radar drop-outs after head moves | `EVENT RADAR_FAULT` followed head moves 9 times in 30 min, and the radar was in fault for 29 of 120 s in main_3.log (it shares the 4.6 V servo rail) | About 470 uF across the radar's 5V and GND, then 30 min of `lockina_main` with normal head moves: compare `radar_faults`, `faults_after_move` and `fault_s` in the last `SUMMARY` line with the run before the capacitor |
| Gesture false turns | 69 gesture turns in 30 min on 2026-11-13 | Two gestures the same way within 3 s now turn the head (`GESTURE_CONFIRM_*`, host-tested in `test_gesture_confirm`). Gestures while the head moves or settles no longer count toward a turn. Check: 30 min of normal study without deliberate gestures, last `SUMMARY` `gesture_turns` near 0; then 10 deliberate double swipes each way, 10 turns. Use `gap_ms` in the `GESTURE` lines to set `GESTURE_MIN_GAP_MS` if one swipe is reported twice |
| Tracking with the radar on the head | Works in steps after a person moves; not smooth following | Olivia Lam: `TRACK_MOTION_ARM_MS`, `SETTLE_MS`, `MIN_RANGE_MM`; the replay tool's recordings were made with the radar on the base |
| XIAO firmware from this tree | Not rebuilt here; the board runs the build Belle flashed | Build `xiao/` and re-run M3, M7 |
| Face recognition, enrolment (FR11, FR13) and on-device expression (FR24) | Not implemented: the camera detects a person, not who | Greeting is generic; Plan B gestures stand in for expressions |
