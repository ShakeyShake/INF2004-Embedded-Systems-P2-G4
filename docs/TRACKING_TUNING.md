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

| Run | Settings | Cost | False moves | Worst error | Worst lag | Notes |
| --- | --- | --- | --- | --- | --- | --- |
| record1 | original | | | | | |
| record1 | start values | | | | | |
| record1+2 | sweep best | | | | | |
| live1 | sweep best | | | | | |

On a synthetic recording (`track_tune.py synth`), the original settings cost 36: the shifts landed 7–9° short, and the head took 17 s to return to centre. The start values cost 6.6, with every shift within 1°. Real recordings decide the final numbers.
