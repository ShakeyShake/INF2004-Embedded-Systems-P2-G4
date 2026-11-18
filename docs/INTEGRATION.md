# LOCKINA integration base

Branch `integration/base` (from `oliviaeechewfong`). One base where every
part runs together on the Pico W (Cytron Robo Pico) and the XIAO
ESP32-S3 Sense, plus self-test firmware and a demo. Sources of truth: the
Week 6 design review (pins Section 2, tasks Section 3, protocol Section
4.1, statecharts Sections 5-6) and Tribunal decision AAI04 (integer only).

Test results are in [TEST_RESULTS.md](TEST_RESULTS.md).

**The product firmware, with every part together, is `lockina_main`: see
[LOCKINA_MAIN.md](LOCKINA_MAIN.md).** The rest of this page covers the
shared base, wiring, builds and the single-part test apps.

## What the demo does

`lockina_base_demo` (Pico) with the XIAO firmware:

- The LD2450 radar finds the person; the pan servo turns toward them.
  Only large moves (10 deg deadband, median of each 0.5 s window, two
  windows must agree), limited to +/-30 deg, smooth and slow. Radar data
  taken while the head moves is ignored (self-motion blanking).
- Touch sensor: the Pico waits for the head to settle, asks the XIAO for
  a photo, beeps and flashes green when it is saved, then shows a 120x90
  preview at double size for 10 s. The XIAO keeps the full JPEG for its
  web page (`/last.jpg`).
- Button A: tracking on/off. Button B: back to centre. While a photo is
  shown, the first press of either button only closes it.
- LEDs: green = tracking, blue = tracking off, yellow = capturing,
  red = error.
- Tilt is never powered (`SERVO_TILT_ENABLED 0`, see below). Gesture nudges
  are off (`GESTURE_NUDGE_ENABLED 0`): the sensor fires on normal movement.

The Pico prints one `DEMO t=...` line per second on USB serial.

## Repository layout

```text
pico/
  include/lockina_config.h   every pin and tunable (one place)
  components/                core (events, debounce, health), touch, buttons,
                             mmwave, gesture, display, servo, feedback, link
  apps/bringup               everything except servos, status each second
  apps/selftest              S1-S8 and P1-P8 menu (TEST_RESULTS.md)
  apps/base_demo             tracking + touch-to-photo
  tests/                     host unit tests (pure modules, tracker)
shared/lockina_link/         Pico-XIAO frame protocol, built by both boards
xiao/                        ESP-IDF (PlatformIO) firmware for the XIAO
tools/                       host tests, float audit, serial bridge
scripts/build.ps1            Pico build
```

## Wiring (Week 6 Section 2)

Diagram: [LOCKINA_Diagrams_v5.drawio](LOCKINA_Diagrams_v5.drawio) (Fig 1,
open in draw.io).

**Power:** one power bank cable into the Pico micro-USB powers
everything. The servo and radar run from servo V+ (VUSB - 0.4 V, about
4.6 V) and the XIAO from Pico VBUS through its 5V pin. Never plug the
XIAO USB-C in while its VBUS wire is connected (two 5 V supplies would be
joined): unplug that wire first. VBUS is only live while USB is plugged
into the Pico, so this does not work on VIN screw-terminal power.

| Part | Pico pins | Notes |
| --- | --- | --- |
| XIAO power | XIAO 5V -> Robo Pico VBUS | Unplug before using the XIAO USB-C. Never connect XIAO 3V3 |
| XIAO link (UART0, 115200) | GP16 TX -> XIAO D7 (GPIO44), GP17 RX <- XIAO D6 (GPIO43) | Common ground |
| LD2450 radar (UART1, 256000) | GP5 RX <- radar TX; GP4 left as input | Receive only: we never send it commands |
| LD2450 radar power | Radar 5V -> V+ (middle) pin of servo header GP12; radar GND -> Grove 3 GND | About 4.6 V (VUSB - 0.4 V), below the radar's 5 V rating. GP12 signal pin empty; firmware never drives GP12 (`RADAR_POWER_SERVO_HEADER`). Add about 470 uF across radar 5V/GND |
| ST7789 240x240 (SPI0, mode 3) | SCK GP6, MOSI GP7, RES GP19, DC GP28 | VBAT-sense jumper on GP28 must be open |
| TTP223 touch | GP27 | Active high, 3V3 only |
| Buttons A / B | GP20 / GP21 | Onboard |
| GR10-30 gesture (I2C1) | SDA GP2, SCL GP3, INT GP0 | INT active low (confirmed) |
| Buzzer | GP22 | Board mute switch off |
| WS2812 LEDs | GP18 | Onboard |
| Pan servo | GP15 | Centre 1360 us, sign -1 (trimmed on hardware) |
| Tilt servo | GP14 | Not driven: stalls against the bracket |
| Debug marker | GP1 | High on touch edge, low when the strip is sent (P3) |

## Build and flash: Pico

Needs Pico SDK 1.5.1 at `C:\Program Files\Raspberry Pi\Pico SDK v1.5.1`.
From the repo root in PowerShell:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1 -Test base
```

`-Test` takes `base`, `selftest`, `bringup` (output in
`build-integration\`) or the older `gesture` / `mmwave` component tests.
Team sources compile with `-Wall -Wextra -Werror -Wdouble-promotion
-Wfloat-conversion`.

To flash: hold BOOTSEL while plugging in (or run
`picotool reboot -f -u`; it lives in the SDK's `picotool` folder), then
copy the `.uf2` to the `RPI-RP2` drive.

Checks before committing:

```powershell
powershell -ExecutionPolicy Bypass -File .\tools\run_host_tests.ps1
powershell -ExecutionPolicy Bypass -File .\tools\float_audit.ps1
```

## Build and flash: XIAO

PlatformIO, ESP-IDF 5.5.5. One-time setup:

1. Copy `xiao/src/secrets.example.h` to `xiao/src/secrets.h` (gitignored)
   and fill in a 2.4 GHz network. The firmware never prints the password.
   Without Wi-Fi the camera and photo preview still work; only the web
   page is missing.
2. ESP-IDF refuses paths with spaces. If the repo path has spaces, map a
   drive letter to the parent folder: `subst L: "<parent folder>"`.
3. Build from PowerShell, not Git Bash/MSYS (ESP-IDF refuses MSYS). If
   PowerShell has `MSYSTEM` set, clear it first.
4. Only if PlatformIO cannot download ESP-IDF: install the archive by
   hand and use `xiao/local-packages.ini.example` (instructions inside).

```powershell
$env:MSYSTEM = $null
Set-Location L:\INF2004-Embedded-Systems-P2-G4\xiao
pio run -t upload --upload-port COM11
```

The XIAO console is USB Serial/JTAG. Web pages once on Wi-Fi: `/` (live
view, with a "Someone is here / Room is empty" banner), `:81/stream`,
`/capture`, `/last.jpg` (last photo the Pico asked for), `/presence` (JSON).

### Person detection (is someone in the room?)

`xiao/src/vision_task.c` runs Espressif's esp-dl `pedestrian_detect`
model (int8, 224x224 input) about once a second on a 320x240 frame
(Espressif quotes about 115 ms inference on the S3; the measured decode +
inference time is `last_ms` in `/presence`). It skips cycles while the head
moves or a Pico photo is being taken. The answer is debounced: **present**
after 2 detections in a row (about 2 s), **absent** after 5 misses in a
row (about 5 s). Tune `PRESENT_AFTER` / `ABSENT_AFTER` in that file.

- Console: `PERSON: PRESENT - someone is in the room ...` /
  `PERSON: ABSENT - room is empty ...` on each change, and a `VISION:`
  stats line every 30 cycles.
- Link: a `PRESENCE` frame (0x25, no ACK) after every cycle:
  `present | people | centre_x % | height %`. On the Pico,
  `link_presence()` gives the latest one (`valid` is false after 5 s
  without one), and `EV_PRESENCE` is posted when it changes. The base demo
  shows `PERSON` / `nobody` / `cam --` on screen line 1 and
  `person=yes|no|unknown` in its `DEMO` line.
- Integer only: the model wrapper `person_model.cpp` is the only C++ file
  and the only one that sees esp-dl's float types; it passes on integer
  boxes and never reads the score (esp-dl applies its 0.7 threshold).
- Build notes: the app is now about 3 MB, so `xiao/partitions.csv` gives
  the factory app 4 MB. `xiao/tools/espdl_models.py` packs the model,
  a step PlatformIO skips on its own. The first build downloads esp-dl
  and takes about 10 minutes.

## Serial consoles

`tools/serial_bridge.py` logs a port with timestamps and sends any line
appended to a command file, so a test can be driven from a second window:

```powershell
python tools\serial_bridge.py --port COM12 --log logs\selftest.log
# other window:
Add-Content logs\selftest.cmd "s6"
```

Only one program can hold a COM port. Close the bridge (or any leftover
`python` monitor) before flashing.

## Running the tests

Flash `lockina_selftest`, open the console and type a test ID (`help`
lists them): `s1`..`s8`, `p1`..`p8`. Each prints one line
`TEST <id> RESULT PASS|FAIL|MEASURED key=value ...`. Other commands:
`status`, `stop`, `trim N`, `pan N`, `tilt N`, `limp`.

- Servo tests (S7, P1, P8) ask for `y` before anything moves and start
  small and slow.
- P1 and P8 must run on the power bank (servo current). With the power bank in the Pico micro-USB the laptop console is not available.
- P7 writes only the last 4 KB flash sector.

## Adding your part

Each module has `x_init()` and a non-blocking `x_poll(now_us)` called from
the main loop. Rules:

- The loop must never block more than 5 ms after boot: no `sleep_ms`, no
  busy waits. Split long work into steps across polls.
- Talk to the app through the event inbox (`events_post_simple`, see
  `pico/components/core/include/event_queue.h`); add an `EV_*` value for
  new events.
- Register with the health monitor (`health_register` once,
  `health_checkin` every poll) or the watchdog resets the board.
- Integer and fixed-point only (AAI04). The float audit fails the build
  check otherwise.
- Pins and numbers go in `lockina_config.h`. Anything not yet checked on
  hardware gets `TODO(confirm)` there and a boot warning.
- New Pico-XIAO messages: add the type to
  `shared/lockina_link/include/lockina_link.h` (both boards build it), mark
  it in `ll_type_needs_ack` if it must be ACKed, and add a host test.

Protocol additions not in the Week 6 list, to review with Belle:
`CAPTURE_REQ 0x70`, `CAPTURE_DONE 0x71`, `THUMB_DATA 0x72` (photo
preview, not ACKed, about 3 s per preview at 115200).

## Not confirmed on hardware

| Item | Why open | How to close it |
| --- | --- | --- |
| P1 servo + radar | Needs the power bank | Switch to the power bank, flash `lockina_selftest`, type `p1`, answer `y`. Record the `TEST P1` line |
| P8 servo power soak (NFR15) | Needs the power bank | Same, type `p8`. If the board resets, the next boot reports it. Measure VBUS and servo V+ (>= 4.0 V; the radar shares V+) with a meter during the run |
| Tilt servo | Stalls loudly at 1500 us against the bracket | Fix the bracket so the head moves freely, then set `SERVO_TILT_ENABLED 1`, run S7 on GP14 with small moves and set the range (`TODO(confirm)` in config) |
| P3 against a logic analyser | Software timing only so far | Probe GP27 (touch) and GP1 (marker) during `p3` |
| Web page `/last.jpg` | XIAO had no Wi-Fi in the lab | Fill `secrets.h`, open `http://<ip>/last.jpg` after a photo |
| Radar on the servo V+ rail | Moved from VBUS on 2026-11-03: about 4.6 V, shared with the servo | Check `radar ~11 fps` on screen, then run `p1`: radar frames lost while the servo moves should stay 0 |
| XIAO powered from Pico VBUS | Wired 2026-11-03 | Check `link UP` on screen and take a photo; P8 shows whether one USB cable carries everything |
| Protocol types 0x70-0x72 | Our additions | Review with Belle and the Week 6 owner |

## Gesture direction verification (2026-11-05)

All four directions, including right-to-left and bottom-to-top, were
verified by Olivia. For the tested mounting, the software interprets
left-to-right as RIGHT, right-to-left as LEFT, top-to-bottom as DOWN, and
bottom-to-top as UP. The sideways sensor's raw readings are DOWN, UP,
LEFT, and RIGHT respectively; configuration maps those sensor axes to the
user's directions. Keep the same sensor orientation for this mapping.

Build the self-test firmware with `scripts/build.ps1 -Test selftest`. At
the USB self-test menu, type `gesture` for the untimed live monitor. The
screen and log show interpreted directions alongside raw masks. A saves
and clears counts; B finishes. USB `clear`, `done`, and `stop` are also
available. Servos are inactive during this monitor. Event counts are not
physical-pass accuracy scores. Production gesture nudges remain disabled.
