# Fact sheet: Olivia Lam's parts

XP and levels, flash persistence, buzzer/LED/servo reactions, tracking tuning, and the camera expression reaction. Pico W (bare-metal main loop, integer only) and XIAO ESP32-S3 (ESP-IDF, FreeRTOS). Numbers are from the 2026-11-22 logs unless stated.

## What runs, how often, how long

| Part | Where | Runs | Takes |
| --- | --- | --- | --- |
| XP / level (`xp.c`) | Pico, main loop | Every loop with confirmed study time | A few integer operations (one 64-bit divide) |
| Save (`persist.c`) | Pico, main loop | Every 10 XP (10 study minutes), level-up, AWAY, session end | 0.6 ms flash program (interrupts off) |
| Sector top-up / maintenance | Pico, main loop | Boot, session end, and mid-session at 16 free pages, servo still only | About 34 ms per 4 KB sector (interrupts off) |
| Reactions (`reactions.c`) | Pico, main loop | On session events, touch, gesture wave, camera expression | Non-blocking step player, polled every loop |
| Servo moves (`motion_player.c`) | Pico, main loop | Inside reactions and gesture nudges | Non-blocking, 45°/s ramp |
| Tracking settings | Pico, Shi Qi's `tracker.c` | Decision every 400 ms, 700 ms radar blanking after a move | Config only, no extra code |
| Expression (`expression.c`) | XIAO, vision task (core 1, priority 2) | Once per vision cycle, about every 1.4 s | 36 ms with no face, about 950 ms with a face (face detect, full-size decode, crop, int8 net) |

## Memory

| Item | Size |
| --- | --- |
| XP state | 32 B RAM |
| Persist log | 64 KB flash (16 x 4 KB sectors below the last sector), one 256 B page per save, CRC-32 |
| Reaction / motion scripts | `const` tables in flash, player state under 32 B RAM |
| Expression net weights | 24 KB flash (int8) + under 1 KB biases and multipliers |
| Expression buffers (XIAO) | PSRAM: 147 KB net scratch, 614 KB full-size frame, 3 x 9 KB crops, 10 KB web BMP. Nothing in internal RAM, which Wi-Fi needs |
| Face detector model | About 0.2 MB flash with the expression code (firmware grew from 3.03 to 3.27 MB) |
| XIAO firmware total | 3.27 MB of the 4 MB app partition |

## Sends and receives

| Message | Direction | Content | Rate |
| --- | --- | --- | --- |
| `LL_EXPRESSION` (0x22) | XIAO to Pico, not ACKed | face, label, steady label, happy lead, upset lead (5 B) | Once per vision cycle |
| `EV_EXPRESSION` | Pico event inbox | Steady label change only | A few per session |
| Serial log | Pico USB | `SAVE`, `TOPUP`, `EXPRESSION` lines | On event |
| `/expr` web page | XIAO Wi-Fi | Live label, crop, margin and steadiness sliders, accuracy test | Polled every 400 ms by the browser |

## Shared things it touches

Buzzer (GP22) and WS2812 LEDs (GP18) through `feedback`, pan servo through `motion` (reactions own them while playing). Flash region shared with nothing but P7's scratch sector above it. Session state (reads only: reactions and expressions fire only while studying). Event inbox (`EV_EXPRESSION`). On the XIAO: the camera frame buffer (held a little longer, returned every cycle), the JPEG decoder lock (expression skips its decode if a Pico photo holds it, never blocks it).

## On a fault

| Fault | Behaviour |
| --- | --- |
| Power cut mid-save | Torn page fails its CRC, the previous record is restored at boot (host-tested) |
| Free pages run out | Cannot happen in normal use: top-up keeps 16 or more free. If a save still fails, LOCKINA plays the error reaction and keeps running |
| Firmware grows into the log area | Persistence disables itself at boot rather than erase code |
| No face, or face model fails to load | Label stays neutral, nothing is sent as happy/upset |
| XIAO unplugged or link down | Pico never sees `EV_EXPRESSION`, no camera reactions, everything else unaffected |
| Odd single frame | Needs 2 of the last 3 cycles, plus a 15 s cooldown on the Pico |

## Known limits

Upset is the weak expression: about 1 in 3 frown frames on unseen XIAO crops, so it rarely triggers. More robot-camera sessions would fix it (`tools/expression/train_xiao.py`). The camera should sit at eye level: filmed from below, a ceiling light darkens the face.

## If requirements changed

| Change | Size of the change |
| --- | --- |
| Stricter timing | Small: the only long stalls are the 34 ms sector erase (already servo-still only, could move to idle) and the XIAO's 950 ms expression cycle (lower priority than the link, can drop to every 2nd cycle) |
| Less memory | Small: the expression full-size decode (614 KB PSRAM) can go if cropping from the half-size frame is accurate enough. Persist can shrink to 4 sectors |
| RTOS on the Pico | Small: all parts are poll-based players with no blocking, each maps to a task or timer callback. Saves need a flash mutex |
| Dual core | Medium: flash writes stall both cores, so core 1 would need `multicore_lockout` around saves |
| Lower power | Medium: the XIAO's per-second face pipeline is the main cost. Could run expressions only while studying, or every few seconds |
| Security | Small to medium: the `/expr` page has no login and changes margins until reboot. Add a token or disable it in the final build. Face crops never leave the XIAO unless `EXPR_DUMP_CROPS` is on |
