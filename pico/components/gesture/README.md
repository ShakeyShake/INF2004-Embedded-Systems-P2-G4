# LOCKINA GR10-30 component test

Standalone C driver and USB test console for the GR10-30 gesture sensor.
See the [project overview](../../README.md) for other component tests.
The photographed hardware is a **Cytron Maker Pi Pico carrying a Pico W**.
The driver uses the Pico SDK and can later be called from the main board's
sensor/input task. This is a component test, not the complete LOCKINA firmware.

## Wiring selected for this test

**Unplug USB before changing connections.** Plug the four-wire sensor cable
into **Grove Port 2**, and keep the separate **INT1 to GP0** jumper.

| Sensor signal | Maker Pi Pico connection |
| --- | --- |
| VCC / + | Grove 2, 3V3 |
| GND / - | Grove 2, GND |
| SDA / D/T | Grove 2, GP2 |
| SCL / C/R | Grove 2, GP3 |
| INT1 | GP0 header |

Select **I2C** on the sensor if it has an interface switch. Check the signal
labels at both ends of the cable; the signal order matters more than wire color.
The default I2C address is **0x73**. No INT2 wire is needed.

Both places labeled GP0 on the carrier are electrically the same GPIO.
Grove Port 1 also uses GP0, so its SDA wire must not share GP0 with INT1.
An alternative supported build uses Grove 1 (SDA GP0, SCL GP1), but requires
removing the INT1 jumper; see `-Wiring maker` below.

## Build

From the project root (two directories above this guide) in PowerShell:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1
```

The script uses the existing Pico SDK installation at
`C:\Program Files\Raspberry Pi\Pico SDK v1.5.1` and produces:

```text
build-main/lockina_gesture_test.uf2
```

Default: Pico W, I2C1, SDA GP2, SCL GP3, INT1 GP0. Pass `-SdkRoot` for a
different SDK installation or `-Board pico` for an original non-W Pico.
The project builds as C11 because the installed SDK headers use static
assertions. The reusable driver's application code uses C99 features.

Alternative **Grove 1 without INT1**:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1 -Wiring maker
```

That produces `build-maker/lockina_gesture_test.uf2`; do not mix up the two
builds. `main` denotes the wiring from the design review; both builds can run
on the Maker Pi Pico test carrier. Neither build requires Wi-Fi.

## Load firmware

Loading this firmware replaces the program currently on the Pico.

1. Close any serial monitors. Disconnect USB.
2. Hold the Pico's **BOOTSEL** button while reconnecting USB, then release it.
3. A drive named **RPI-RP2** should appear.
4. Copy `build-main/lockina_gesture_test.uf2` onto that drive.
5. The Pico reboots automatically and appears as a USB serial port.

If the serial-port number changes, use the new port. USB console speed is
115200 baud. USB stdio is enabled and UART stdio is disabled, leaving the
sensor pins available.

## Watch responses in VS Code Serial Monitor

The Microsoft Serial Monitor extension is already installed. The Pico was
last detected on **COM9**; select its new port if Windows changes that number.
If the gesture test firmware is already loaded, you do not need BOOTSEL or
another upload to watch it. Reload it if you have since tested another sensor.

1. Stop any Python monitor with **Ctrl+C** and close other serial connections.
2. Press **Ctrl+J** to open VS Code's bottom panel, then select **Serial
   Monitor**. If hidden, use **View > Open View...** and find **Serial Monitor**.
3. Select **COM9**, baud rate **115200**, and click **Start Monitoring**.
   If additional settings are shown, use 8 data bits, no parity, 1 stop bit,
   and no hardware flow control.
4. In the monitor's send box, send lowercase **h** for help, then **d** for
   directional gestures. Sending these with Enter/newline is fine.
5. Hold your hand about **10-20 cm** in front of the sensor and swipe in one
   direction at a time. Pause and remove your hand between attempts.

Illustrative output (your timestamps and counts will differ):

```text
[12345 ms] event=1 raw=0x0004 LEFT
STATUS: online events=1 errors=0
INT1 falling edges=1 level=1
```

| What you see | What it establishes |
| --- | --- |
| `STATUS: online` | The sensor was identified and subsequent I2C reads are succeeding |
| `LEFT`, `RIGHT`, `UP`, `DOWN`, etc. | The sensor reported that gesture; compare it with your actual hand movement |
| Increasing `events` | New gesture reports are being received |
| Increasing `INT1 falling edges` | The interrupt signal is reaching GP0 |
| `errors=0` | No I2C/probe errors have been recorded since the Pico started |

A status line appears every **5 seconds**, even with no hand present. Idle
event/interrupt counts can stay unchanged. A nonzero error count is cumulative;
it may reflect an earlier fault even if communication has recovered.
If output is blank, confirm monitoring is started and send `h`. If COM9 is
busy, close the Python monitor or another application using the port.

You can send **s** to scan the bus; it should report `Found 0x73`. To test
other gesture modes, send **w** for directions plus wave, **r** for directions
plus rotation, or **o** for hover only. Send **d** to restore directional mode.
Those additional modes have not yet been hardware-validated.

## Read gestures using Python instead

The project-local tools were installed in `.tools`. Alternatively, install
`pyserial` in your own Python environment. From the project root:

```powershell
python .\scripts\monitor.py
```

The monitor selects a single connected Raspberry Pi USB serial device. To
choose a specific port or make a timed capture:

```powershell
python .\scripts\monitor.py --port COM9 --seconds 30
```

Only one program can open the COM port at a time. Stop monitoring with Ctrl+C.
The port is released when monitoring ends. This monitor displays output;
use `--command` to select a mode when opening it, or use a serial terminal
to send commands interactively.

Expected successful initialization (PID depends on the device):

```text
GR10-30 OK: VID=0x3343 PID=0x.... enabled=0x003F
```

Hold a flat hand about 10-20 cm in front of the sensor, then move in one
direction. Remove the hand between attempts. Event lines look like this
(illustrative output, not a measurement):

```text
[12345 ms] event=1 raw=0x0004 LEFT
STATUS: online events=1 errors=0
INT1 falling edges=1 level=1
```

`FORWARD` means toward the sensor and `BACKWARD` means away. Direction labels
follow the sensor's own orientation; rotating the module changes their apparent
direction. Gestures are a bitmask, so multiple flags are printed when present.
The count records sensor event reports, not independently validated hand motions.

| Command | Recognition mode or action |
| --- | --- |
| `d` | Six movement directions; startup mode |
| `w` | Directions plus wave |
| `r` | Directions plus rotation and continuous rotation |
| `o` | Hover only |
| `s` | Scan I2C addresses; should find 0x73 |
| `h` | Print wiring and help |

For example:

```powershell
python .\scripts\monitor.py --command s --seconds 5
python .\scripts\monitor.py --command w --seconds 30
```

Wave and rotation are separated, and hover is isolated, following DFRobot's
recommendations. Mode selection remains active until changed or the Pico
restarts. Recognition thresholds are left at the sensor's existing values.

## How the test works

The driver selects an 8-bit register, issues STOP, and reads a big-endian
16-bit value, matching the manufacturer's I2C implementation. It checks VID
before configuring the gesture mask, reads data-ready at 0x06, and reads the
gesture result at 0x07 only when ready. Object-presence access uses 0x08.
Each I2C transfer has a 10 ms timeout, and failed/short transfers are reported.

For Grove 2, INT1 is an input with pull-up and a falling-edge ISR. The ISR
only increments a counter; the main loop performs I2C reads. A 100 ms polling
fallback handles missed interrupts or a line already low at startup.
`INT1 falling edges` helps check the physical interrupt connection independently
of gesture reports. Falling-edge interrupts were observed in the live test below.
Grove 1 uses polling every 10 ms and has no interrupt GPIO.

The console prints status every five seconds. On failure it rechecks the
sensor every two seconds. There is no automatic sensor reset or flash write.

## Hardware validation: 20 October 2026

The Grove 2 firmware was compiled and loaded onto the connected Pico W over
its RPI-RP2 USB drive, then monitored on **COM9**. The I2C scan found one
device, **0x73**, and the driver successfully identified and configured it.
The live 30-second capture received **11 gesture reports**, covering all six
movement labels: UP, DOWN, LEFT, RIGHT, FORWARD, and BACKWARD. Reported I2C
errors stayed at zero. The INT1 falling-edge counter increased during hand
gestures; its last status line in the capture showed 9 edges.

The capture is in `logs/gesture-test.txt` (ignored by Git). The event counter
was already 1 before this capture and reached 12 during it. These observations
verify communication, decoding and interrupt activity, not classification
accuracy or measured response latency. Wave, rotation, hover, and operation
on the eventual main board have not been hardware-validated.

Both wiring profiles compiled successfully with warnings treated as errors
for the two application C files. The Python monitor passed a syntax check.

## Troubleshooting

- **Sensor not ready:** confirm Grove 2, I2C mode, 3V3/GND, SDA GP2 and SCL
  GP3. Check that the flashed build matches the port. Run a scan with `s`.
- **0x73 responds but identification fails:** inspect mode/cable connections;
  the test requires the GR10-30 vendor ID 0x3343 and successful register reads.
- **Online but no events:** check the mode, sensor orientation, hand distance,
  and unobstructed sensing face. Try `d` or `o` separately. Communication
  success does not establish gesture recognition accuracy.
- **Events but no INT1 edges:** the polling fallback may be receiving events;
  check INT1 vs INT2 and the jumper to GP0. This is not proof that IRQ works.
- **Port busy:** close Thonny, VS Code Serial Monitor, or another terminal.
- **Pico visible but printing pulse counts:** the old firmware is still loaded.
- **No serial port and RPI-RP2 visible:** copy the UF2 to finish loading it.

## Later integration

Reuse `components/gesture/include/gr10_30.h` and
`components/gesture/src/gr10_30.c`. Configure the main board's I2C1
on GP2/GP3 and call `gr10_probe`, `gr10_enable`, and `gr10_poll` from the task
that owns that bus. Retain GP0 for INT1 if using interrupt wake-ups. Replace
this demo's ISR counter with the RTOS's appropriate event notification;
never perform I2C transactions inside the ISR. A failed read must remain a
sensor fault rather than being interpreted as an ordinary no-gesture result.

The main-board wiring above is reference context from the supplied Week 6
review, not a claim that the full RTOS integration has been implemented.

## Sources

- [DFRobot GR10-30 register definitions and implementation](https://github.com/DFRobot/DFRobot_GR10_30/tree/master/src)
- [DFRobot sensor pinout and specifications](https://wiki.dfrobot.com/sen0561/)
- [DFRobot mode restrictions and API reference](https://wiki.dfrobot.com/sen0561/docs/20873)
- [Cytron Maker Pi Pico board resources](https://github.com/CytronTechnologies/MAKER-PI-PICO)
- [Raspberry Pi Pico SDK](https://github.com/raspberrypi/pico-sdk)

The supplied `P2-G4 Lockina Week6 Design Review.pdf` was used to understand
the intended later wiring and integration context.
