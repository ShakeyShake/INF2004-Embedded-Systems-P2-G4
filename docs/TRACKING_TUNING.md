# Tracking sensitivity tuning

Owner: Olivia Lam. This tunes Shi Qi's radar tracker so it follows real seat changes faster and more accurately, without chasing small movements. It is not face tracking: the radar only moves the head on larger shifts, and the camera is not involved.

## What changed in the tracker

`pico/apps/base_demo/tracker.c` gained five settings. Each one is off at 0, which gives the original behaviour, so the base demo and its tests are unchanged in that case.

| Setting (`lockina_config.h`) | Start value | Problem it fixes |
| --- | --- | --- |
| `TRACK_FOLLOW_UP_DDEG` / `_MS` | 4° for 3 s | The first move fires while the person is still moving, lands short, and the leftover (often 5–8°) is under the 10° deadband forever. For 3 s after a move, a 4° offset is enough to correct |
| `TRACK_FAST_OFFSET_DDEG` | 25° | Big shifts waited for 2 windows like small ones. A shift of 25° or more now moves after 1 window |
| `TRACK_MAX_SPREAD_DDEG` | 12° | Fidgeting (leaning, stretching) scattered the window and the median sometimes crossed the deadband. A window whose spread (IQR) is above 12° is skipped |
| `TRACK_GATE_DDEG` / `TRACK_LOCK_MS` | 15°, 1.5 s | The old picker preferred any moving target, such as an arm or someone walking behind. It now sticks to the target within 15° of the user, and only re-acquires after 1.5 s with nobody there |

All apps (base demo, reactions demo, tuner) read these through `tracker_config.h`, so there is one set of numbers.

## Radar on the head (from 2026-11-13)

The radar now sits on the pan head and turns with it, and the new 3D-printed mount fixes everything in place. Recordings made before that (record1-3, live1-2) had the radar on the base, so the settings must be re-tuned:

- `lockina_track_tune` logs the head angle as the last field of every `R` line, plus `on_head`, `arm` and `arm_reports` in the `C` line.
- `track_replay` turns on-head readings back into base coordinates, then simulates what the radar would see at the simulated head angle. It cannot fake the ghost targets a real head move produces, so `SETTLE_MS` and `TRACK_MOTION_ARM_MS` still need a live run to confirm.
- The sweep now also searches `TRACK_MOTION_ARM_MS`, `SETTLE_MS` and `MIN_RANGE_MM` (the open item in `LOCKINA_MAIN.md`).

## Test procedure

Firmware: `lockina_track_tune`. It guides you through 9 steps on screen (about 2.5 minutes), with two beeps at each new step:

still → typing → fidget → small shift (~10 cm) → shift left (~30 cm) → shift right → back to centre → walk away → return

The **hold** steps (still, typing, fidget, small shift) must cause no moves. The **follow** steps (the three shifts and return) must end with the head pointing at you, quickly.

### 1. Record (head stays still)

```bash
python3 tools/track_tune.py capture /dev/cu.usbmodem1101 logs/record1.log
```

Press **A** on the robot, sit 60–80 cm away, and follow the screen. The capture stops by itself at the end. Make 2–3 recordings (`record2.log`, ...) in different lighting or chairs, or with a teammate in the background for one of them.

### 2. Compare and tune on the laptop

```bash
# original tracker behaviour, as Shi Qi left it
python3 tools/track_tune.py score logs/record1.log fast=0 spread=0 gate=0 follow=0
# current settings
python3 tools/track_tune.py score logs/record1.log
# search ~6500 combinations, prints the best and a #define block
python3 tools/track_tune.py sweep logs/record1.log logs/record2.log
```

The replay runs the real `tracker.c` with a simulated servo, so a recording can be re-scored with any settings without sitting through the test again. Cost per step: a false move = 10, each second of lag = 1, each degree off beyond 4° = 2, a shift never followed = 15.

### 3. Verify on the robot (tracking on)

Put the suggested values in `lockina_config.h`, rebuild `lockina_track_tune`, then:

```bash
python3 tools/track_tune.py capture /dev/cu.usbmodem1101 logs/live1.log
```

Press **B** (live run), follow the screen, then:

```bash
python3 tools/track_tune.py live logs/live1.log
```

### Pass criteria

| Check | Pass |
| --- | --- |
| False moves (still, typing, fidget, small shift) | 0 |
| Final error after a shift | ≤ 4° |
| Lag after a shift | ≤ 3 s from the step starting (includes the time to move your chair) |
| Moves per shift | ≤ 2 (no visible stepping) |

### Results

Three record runs on 2026-11-11 (record1, record2, record3). All settings were replayed against all three, 9 steps each:

| Settings | Cost | False moves | Median lag | Worst lag | Worst error |
| --- | --- | --- | --- | --- | --- |
| Original (Shi Qi) | 570 | 42 | 2.6 s | 6.7 s | 17.9° |
| **Chosen**: deadband 15°, 3 × 700 ms, gate 10°, follow-up 5° | **162** | **10** | 4.0 s | 7.6 s | **4.5°** |
| Lowest cost: deadband 10°, 4 × 700 ms, no gate / follow-up | 125 | 4 | 8.2 s | 13.2 s | 11.6° |

The lowest-cost settings move least, but take about 8 s to follow and can end 12° off. The chosen settings cut false moves by 76% and land within 4.5°, so they follow "accurately, without chasing small movements".

Seated at 45–75 cm, the radar's reported point spreads over about 40° even when the person is still (it jumps between shoulders, arms and head), so some false moves are hard to avoid at desk range. In record3 the person sat closer than asked (44–63 cm) and partly beyond the ±30° pan limit, which explains most of its remaining cost.

| Run | Settings | Cost | False moves | Worst error | Worst lag | Notes |
| --- | --- | --- | --- | --- | --- | --- |
| live1 | fixed 15° deadband | 85 | 1 | 13.7° | 19.9 s | tracking on. Calm while seated, but slow / short on shifts when further away |

**Distance-based deadband (after live1).** A fixed 15° needs a 13 cm sideways move at 50 cm, but 40 cm at 1.5 m, so the head felt dead when sitting further back. The deadband is now a sideways distance (13 cm), turned into an angle at the person's distance: about 15° at 50 cm, 7° at 1 m, and never below 5°. Re-sweep over all four logs:

| Settings | Cost | False moves | Median lag | Follow steps > 8° off | Worst error |
| --- | --- | --- | --- | --- | --- |
| Original (Shi Qi) | 779 | 54 | 2.6 s | 5 / 16 | 17.9° |
| Fixed 15° | 319 | 17 | 4.0 s | 2 / 16 | 25.6° |
| **Distance 13 cm + gate 10°, follow-up 3°** (now in `lockina_config.h`) | **239** | **11** | 4.7 s | **1 / 16** | **9.0°** |

| Run | Settings | Cost | False moves | Worst error | Worst lag | Notes |
| --- | --- | --- | --- | --- | --- | --- |
| live2 | distance 13 cm | 147 | 7 | 14.0° | 11.1 s | tracking on. Felt much more responsive, but the pan servo was not taped down and wobbled, so this run's numbers are unreliable. Redo after fixing the mount |
| live3 | distance 13 cm | | | | | redo with the servo fixed in place |

On a synthetic recording (`track_tune.py synth`), the original settings cost 36: the shifts landed 7–9° short, and the head took 17 s to return to centre. The start values cost 6.6, with every shift within 1°. Real recordings decide the final numbers.

### Seated retune (2026-11-22, radar on the head, new mount)

Seated at the real desk distance the radar reads the user at 25-60 cm and at 0-8 cm/s. With `MIN_RANGE_MM 500` and `TRACK_MOTION_ARM_MS 4000` the tracker ignored her while typing or leaning, and after the first move the head froze about 30° off.

| Settings | seat1 + seat2 cost |
| --- | --- |
| Before (500 mm floor, 4 s arming, gate 10°, 90 mm deadband) | 303 |
| **Chosen**: 250 mm floor, arming off, gate off, 130 mm deadband, 400 ms / 700 ms settle | **118** |

Live check (`live_seat2.log`, tracking on): every shift followed and ended within 4° of the user, 4-7 s after the step began (includes moving the chair). Still and typing: 0 moves. Fidgeting (leaning, stretching): 5 moves, accepted. `tools/track_replay.c` now scores against its own 200 mm floor, so a swept `min_mm` can no longer hide the user and look perfect.
