# Final device test checklist

Use a test chat you control. Keep secrets.h private. Build and flash both boards from the same commit.
Record the source commit, exact build environment, firmware variant, hotspot and timestamp for each run.

## Before flashing

1. Check out `JS-final-ui-telegram` and review the [handoff and current test results](FINAL_UI_TELEGRAM.md).
2. Run the host tests and `tools/check_final_assets.py`.
3. Build main and main-fast. Check the linked firmware is below the flash log region.
4. Build the regular XIAO environment using PlatformIO and local `secrets.h`.

## When the device arrives

Keep the team's tested power arrangement. Do not assume simultaneous Pico and XIAO USB power is safe with a 5V jumper fitted. Use the hardware owner's existing flashing procedure.

| Order | Test | Required evidence |
| --- | --- | --- |
| 1 | Baseline boot with latest merged code | Current state, restored XP, working display, buttons and link |
| 2 | Upload XIAO with PlatformIO, including its partition table, and copy Pico main-fast UF2 to BOOTSEL | Both builds boot, link UP, camera/person model available |
| 3 | Start, pending, away, return, resume, end and sensor fault UI | Correct screen at each state, no milestone banner hiding a fault |
| 4 | Stage thresholds | Preview shows levels 1, 2, 3, 4 and 5 correctly. Use host previews or controlled test data, not manual production XP resets |
| 5 | Touch latency | 30 taps across idle and active states. Save UI_LATENCY lines, maximum full_us <= 200000. Check feedback on the physical display |
| 6 | One real absence alert | A fresh desk photo and matching caption arrive. Pico prints SENT and clears pending |
| 7 | Accuracy | Compare session_study_s, session_xp, total_xp and derived level against the Pico snapshot. Pauses do not add study time |
| 8 | Safe retry | Repeat one snapshot while queued and after SENT. No second notification for that episode |
| 9 | Offline Wi-Fi | Leave with hotspot off, then restore it. Session continues. Original study values are delivered |
| 10 | Return before delivery | Return and resume before reconnecting. Delayed caption remains truthful |
| 11 | Photo failure | Disable camera through the team's safe test procedure. Text fallback explicitly says Photo unavailable |
| 12 | Ambiguous delivery | Interrupt Wi-Fi during upload. Record SENT, FAILED or UNCERTAIN honestly. UNCERTAIN must not be counted as accepted or repeatedly resent |
| 13 | Owner enrol | Idle B, tap, replacement warning, tap. Exactly one face. Five samples, saved result, previous normal controls still work |
| 14 | Owner replacement failure | Cancel or keep no face in view until timeout. Reboot and confirm previous owner still recognises |
| 15 | Recognition/fallback | Enrolled owner matches, another person and multiple faces do not get a recognised greeting. Generic touch-to-study still works |
| 16 | 20 alerts | Record one row per confirmed absence: episode, caption values, photo/text, result, delivery latency, duplicates, heap minimum, stack free. Resume or start a new session between episodes |
| 17 | Unplug XIAO | Pico remains responsive and uses radar. Reconnect and verify recovery without resets |
| 18 | Real-time run | Flash main, not main-fast. Verify 10 minutes gives 10 XP and normal duration reporting |
| 19 | Boundary and regressions | Check approximately 1.8 m, saves, end by A, level-up, milestone and tracking. Record any inherited issue separately |
| 20 | Merged build | After review and merge, rebuild and briefly repeat boot, touch, one photo alert and owner persistence |

For latency use three distinct times: physically leaving, Pico STATE away, and message visible on the phone. The phone timestamp alone cannot tell you sensor confirmation delay. Main-fast leaves the absence confirmation window real but accelerates study values and session timeouts.

Do not mark hardware tests passed based on host tests or compilation. The preview image is a software rendering, not a photograph of the ST7789.

## Result row template

| Episode | Variant | Study seconds | Session XP | Total XP | Level | Photo/text | Left at | Away at | Arrived at | Result | Duplicates | Heap minimum | Stack free | Notes |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| | | | | | | | | | | | | | | |

## Merge gate

- All current host tests pass and both firmwares build.
- Hardware failures are fixed or explicitly accepted as limitations.
- The save-log and boundary fixes are confirmed in the intended merge base.
- No secrets, generated credential-bearing firmware or local machine paths are staged.
- No startup episode 42 or temporary episode 43 trigger exists in product code.
- Record device results in docs/LOCKINA_MAIN.md and this checklist.
