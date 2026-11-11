# Reactions demo: XP, flash persistence, reactions and servo moves

Owner: Olivia Lam. Firmware: `lockina_reactions_demo` (Pico only, the XIAO is not used).

| Module | Files | What it does |
| --- | --- | --- |
| XP and level | `pico/components/xp` | 1 XP per confirmed minute, a level every 60 XP, a cue every 30 session XP, a save every 10 session XP. Integer only, stops at `XP_MAX` |
| Flash persistence | `pico/components/persist` | 256-byte records (sequence number + CRC-32) in a 64 KB log below the last flash sector. A save takes about 0.6 ms and never erases. Erases happen only at boot and session end |
| Reactions | `pico/components/reactions` | Buzzer + LED scripts per event, with priorities. Each one can trigger a servo move |
| Servo moves | `pico/components/motion` | Sole owner of the pan servo. Radar tracking (Shi Qi's tracker) has priority: a tracking move cancels a reaction move. Reaction moves are ±15° keyframes around the tracked heading. Both are blocked while the student is away (NFR16) |

The session logic in `apps/reactions_demo/main.c` is a stand-in until control_task exists. The modules are the ones control_task will call.

## One-time setup on macOS

```bash
xcode-select --install                      # host compiler for the SDK tools
brew install cmake ninja
brew install --cask gcc-arm-embedded        # the cask, not the arm-none-eabi-gcc formula (no newlib)
git clone -b 1.5.1 https://github.com/raspberrypi/pico-sdk.git ~/pico/pico-sdk
cd ~/pico/pico-sdk && git submodule update --init lib/tinyusb
echo 'export PICO_SDK_PATH=~/pico/pico-sdk' >> ~/.zshrc && source ~/.zshrc
```

## Build, check, flash

```bash
scripts/build.sh reactions            # -> build-integration/lockina_reactions_demo.uf2
tools/run_host_tests.sh               # unit tests on the laptop, no board needed
python3 tools/float_audit.py          # AAI04: no float in team code
```

Flash: hold BOOTSEL on the Pico, plug the micro-USB into the laptop, drag the `.uf2` onto `RPI-RP2`.
Serial: `screen /dev/tty.usbmodem* 115200` (quit with Ctrl-A then K), or the VS Code Serial Monitor.

Windows: `scripts\build.ps1 -Test reactions` and `tools\run_host_tests.ps1` do the same.

## Controls

| Input | Action |
| --- | --- |
| Touch | Next expression: happy (07), neutral (13), upset (14), with its reaction. After a session has ended, a touch starts a new one |
| Button A press | Pause / resume. Pausing plays AWAY, saves, and blocks servo moves |
| Button A hold 3 s | End session: IDLE_END save, flash maintenance, session-end reaction |
| Button B press | Plays the next reaction from the full list. Its name shows top-left |
| Button B hold 1 s | Radar tracking on / off. On at boot |

`DEMO_SPEEDUP 60` in `main.c`: 1 s of real time counts as 1 minute of study, so a level-up takes 1 minute. Set it to 1 for real time.

## Tests

Record each result from the serial log. `REACT` prints once a second, and `SAVE` prints on every save.

| ID | Check | Pass |
| --- | --- | --- |
| R1 | Boot on a fresh board | `BOOT restored=0`, XP 0 / level 1 on screen, greet reaction, servo centred |
| R2 | XP counting | XP on screen goes up by 1 per second. Level-up reaction at 60 XP. Cue at every 30 session XP |
| R3 | Periodic save timing | A `SAVE reason=periodic` every 10 XP, `us` ≤ 1000. `loop_max_us` stays ≤ 5000 |
| R4 | Power cut (X1) | Unplug the power mid-session and plug it back in. `BOOT restored=1`, and XP is at least the last `SAVE` value (≤ 10 XP lost at demo speed, ≤ 10 min in real time) |
| R5 | Pause and resume | A: AWAY sound, orange LED, `SAVE reason=away`, XP stops. Touch while paused changes the face but the servo stays still (NFR16). A again: resume |
| R6 | Session end | Hold A for 3 s: `SAVE reason=idle_end`, an `IDLE_END maintenance` line with `erase_us` about 34000, session-end sound, purple banner |
| R7 | All reactions | Press B 11 times. Each reaction has a different sound and colour, and the servo moves stay within ±15° |
| R8 | Expression faces | Touch cycles happy, neutral, upset. XP and level numbers stay inside the box |
| R10 | Tracking priority | Sit 0.3–2.5 m in front and shift sideways: the head follows after about 1 s. Press B for level-up (big wiggle), then move: the wiggle stops and the head turns to you. The wiggle happens around wherever the head is facing, not at centre |
| R11 | Tracking off / away | Hold B 1 s: "tracking OFF" and the head stays put. Press A (pause): nothing moves, even when you move |
| R9 | Power soak with moves (NFR15) | On the power bank, with the radar plugged in, press B continuously for 2 minutes. No reset: XP on screen keeps climbing the whole time (a reset shows the greet again and XP jumps back to the last save) |

| ID | Result | Date / notes |
| --- | --- | --- |
| R1 | | |
| R2 | | |
| R3 | | |
| R4 | | |
| R5 | | |
| R6 | | |
| R7 | | |
| R8 | | |
| R9 | | |
| R10 | | |
| R11 | | |

Host tests (`test_olivia_modules`) also cover: XP rounding across chunks, the cap, a part-minute dropped at session end, a 64-save limit before maintenance, the log wrapping 60 times with wear on every sector, a torn write during a save, a corrupted newest record (falls back one), and reaction priorities.

## Notes for integration

- The pan servo has one owner, the motion module. Tracking goes through `motion_track_to()`, and `tracker_decide()` compares against `motion_heading()`, not `servo_angle()`. The base demo still drives the servo directly and is left as it was.
- `reactions_play` takes over the buzzer while it plays. Do not mix it with `feedback_play`.
- Flash layout: the log takes `0x1EF000`–`0x1FEFFF`, and the last sector (`0x1FF000`) stays P7's. `persist_init` disables saving if the firmware ever grows past `0x1EF000`.
- Regenerate the face images with `python3 tools/img_to_rgb565.py` after changing the artwork.
