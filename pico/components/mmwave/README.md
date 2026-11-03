# mmWave component test (candidate HLK-LD2450)

The supplied photograph matches the back of an HLK-LD2450 V1.1: blue PCB,
four-pin white socket, and the 5V / 3V / PA9 / GND and RX / TX / DP / DM
header labels. The hardware test also received valid LD2450-format UART
reports. The exact model marking has not been independently confirmed.

## Wiring

Disconnect USB before changing wires. On the Maker Pi Pico carrier:

| Radar signal | Carrier connection |
| --- | --- |
| 5V | V+ (middle) pin of servo header GP12 (see note below) |
| GND | GND |
| RX | GP4 (UART1 TX; left as an input by this receive-only test) |
| TX | GP5 (UART1 RX) |

Since 2026-11-03 the Robo Pico runs from its VIN screw terminal, and VBUS
has no power without USB, so the radar 5V moved to servo header GP12 V+
(equal to VIN). The firmware never drives GP12. See docs/INTEGRATION.md.

Use the printed sensor signal labels, not cable colors. Grove 3 provides
GP4, GP5 and GND, but its power contact is 3V3. Leave that 3V3 contact
unconnected and use a separate jumper from servo header GP12 V+ for radar 5V. Direct header
jumpers are also suitable. Leave PA9, 3V, DP and DM unconnected.

The LD2450 requires a 5 V supply capable of more than 200 mA and uses
3.3 V UART signals. These specifications apply to LD2450; check the
antenna-side marking if identification is in doubt. The photo does not
show enough of every wire endpoint to verify the actual wiring.

## Build and load

Run from the project root (two directories above this guide):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1 -Test mmwave
```

Output: `build-mmwave/lockina_mmwave_test.uf2`.

1. Stop Serial Monitor and disconnect USB.
2. Hold BOOTSEL while reconnecting the Pico USB, then release it.
3. Copy the mmWave UF2 to the RPI-RP2 drive. This replaces the running
   gesture test firmware on the Pico.
4. Open the Pico's current COM port in VS Code Serial Monitor at 115200.
   Send `h` for help. The radar UART independently uses 256000 baud, 8N1.

This firmware only receives reports. It does not send radar commands,
change settings, or reset the radar. The gesture firmware can be restored
from `build-main/lockina_gesture_test.uf2`.

## Test and interpret

Aim the antenna face (opposite the component side shown in the photo) into
the room. Keep the sensor stationary and walk across its field of view,
then approach and move away. Start about 1-3 metres away.

Illustrative output, not a hardware measurement:

```text
[12345 ms] report=120 targets=1
  T1 x=-782 mm y=1713 mm speed=-16 cm/s resolution=320 mm
STATUS: online bytes=3600 frames=120 bad_frames=0
```

The sensor normally sends ten reports per second, with up to three target
slots. The console displays the latest report twice per second and status
every five seconds. X and Y are sensor-relative coordinates, not gesture
labels. Resolution is the sensor's distance-bin size, not target distance.
Slots are not stable person identities. This is a motion tracking sensor;
do not treat absence of a target as proof that a room is unoccupied.

| Observation | Meaning |
| --- | --- |
| `online`, increasing `frames` | Valid LD2450-format reports arrived within the last two seconds |
| `targets=0` with increasing frames | Communication works; no target is currently reported |
| Positions change as you walk | Basic tracking is responding to movement |
| `bytes=0` | Check power, common GND, and sensor TX to GP5 |
| Bytes increase but frames stay zero | Check sensor model, TX wiring, and whether its baud rate was changed |
| `bad_frames` increases | A matching header had an invalid footer; check wiring and baud |
| `offline` after earlier reports | No valid report arrived for two seconds |

The stream has no checksum. Frame validation does not measure tracking
accuracy, detect every UART error, or prove Pico-to-radar transmission.
Hardware testing produced `STATUS: online bytes=6451 frames=215 bad_frames=0`
and reports with one target whose position changed. Later reports changed
from zero targets to one, and the tester confirmed basic operation. These
observations confirm UART communication and basic target reporting; they
do not establish distance accuracy or reliable stationary-person detection.

## Decoder check

With a native C compiler available, from the project folder:

```powershell
New-Item -ItemType Directory -Force -Path build-tests | Out-Null
gcc -std=c11 -Wall -Wextra -Werror -I components/mmwave/include components/mmwave/tests/test_ld2450.c components/mmwave/src/ld2450.c -o build-tests/test_ld2450.exe
.\build-tests\test_ld2450.exe
```

Checks cover the manufacturer's example, signed decoding, empty/multiple
targets, fragmented reports and recovery after noise or malformed frames.

## Manufacturer references

- [LD2450 product and downloads](https://www.hlktech.com/cn/Goods-352.html)
- [LD2450 manual V1.02: layout, electrical requirements and reports](https://h.hlktech.com/download/HLK-LD2450-24G/1/HLK%20LD2450%201T2R%E8%BF%90%E5%8A%A8%E7%9B%AE%E6%A0%87%E6%A3%80%E6%B5%8B%E8%BF%BD%E8%B8%AA%E6%A8%A1%E7%BB%84%E8%AF%B4%E6%98%8E%E4%B9%A6%20V1.02%20.pdf)
