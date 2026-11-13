# LOCKINA main firmware: every part together

Owner: Shi Qi (session control and integration). Firmware: `lockina_main`
(real time) and `lockina_main_fast` (time x60, for testing). The XIAO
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

`main-fast`: one second of study counts as one minute, and the 5 and
30 minute time-outs take 5 and 30 seconds. The 10 s absence window stays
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
| Radar presence rule | The radar kept reporting still targets in an empty room, so it now needs movement in the desk zone within 30 s (`PRESENCE_RADAR_NEEDS_MOTION 1`). Tuned from one 2-minute run. Not shown: AWAY with the radar healthy and the camera covered; an hour seated without a false AWAY (NFR20) | M6 with the camera covered (expect AWAY within 40 s). One hour seated with `lockina_main`; count `STATE away` lines. Use the `RADAR` log lines to adjust `PRESENCE_MOTION_HOLD_MS` and `PRESENCE_SPEED_MIN_CM_S` |
| Camera person detection at desk distance | On 2026-11-13 it flipped between person and nobody every few seconds with someone seated in front | Log `CAMERA` lines for 10 min seated. Belle: detection threshold, or face detection instead of body detection |
| Radar drop-outs after head moves | `EVENT RADAR_FAULT` followed head moves 9 times in 30 min, and the radar was in fault for 29 of 120 s in main_3.log (it shares the 4.6 V servo rail) | About 470 uF across the radar's 5V and GND, then count `RADAR_FAULT` lines over 30 min |
| Gesture false turns | 69 gesture turns in 30 min on 2026-11-13 | Olivia Ee: tune; or raise the bar in `handle_gesture` (two gestures the same way) |
| Tracking with the radar on the head | Works in steps after a person moves; not smooth following | Olivia Lam: `TRACK_MOTION_ARM_MS`, `SETTLE_MS`, `MIN_RANGE_MM`; the replay tool's recordings were made with the radar on the base |
| XIAO firmware from this tree | Not rebuilt here; the board runs the build Belle flashed | Build `xiao/` and re-run M3, M7 |
| Face recognition, enrolment (FR11, FR13) and on-device expression (FR24) | Not implemented: the camera detects a person, not who | Greeting is generic; Plan B gestures stand in for expressions |
