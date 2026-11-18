# LOCKINA component tests

> Integration base (all parts together, self-test and demo): see
> [docs/INTEGRATION.md](docs/INTEGRATION.md).
> The product firmware (`lockina_main`): [docs/LOCKINA_MAIN.md](docs/LOCKINA_MAIN.md).

Separate sensor tests for a **Cytron Maker Pi Pico carrying a Pico W**,
sharing the Pico SDK, build script and USB serial monitor.

| Component | Files and wiring guide | Validation |
| --- | --- | --- |
| GR10-30 gesture sensor | [components/gesture](pico/components/gesture/README.md) | Direction reports and INT1 activity observed on hardware |
| LD2450-compatible mmWave radar | [components/mmwave](pico/components/mmwave/README.md) | Valid UART reports and target detection observed on hardware |

```text
lockina-component-tests/
├── components/
│   ├── gesture/       # Driver, test program, wiring guide, CMake target
│   └── mmwave/        # Decoder, test program, decoder tests, wiring guide
├── scripts/           # Shared build and USB monitor tools
├── CMakeLists.txt
├── lockina-component-tests.code-workspace
└── README.md
```

## Open in VS Code

Open `lockina-component-tests.code-workspace` using **File > Open Workspace
from File**. Its Explorer root is named `lockina-component-tests`.
Use **Terminal > Run Build Task** to select a sensor test.

## Build

Run from the project root in PowerShell:

```powershell
# Gesture: Grove 2, SDA GP2, SCL GP3, INT1 GP0 (default)
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1 -Test gesture

# mmWave: UART1, sensor RX to GP4, sensor TX to GP5
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1 -Test mmwave
```

The default SDK location is `C:\Program Files\Raspberry Pi\Pico SDK v1.5.1`.
Pass `-SdkRoot` for another installation or `-Board pico` for a non-W Pico.
CMake 3.24 or newer is needed to refresh old caches after a folder move;
the installed CMake is 3.25.2.

| Build | Firmware |
| --- | --- |
| Gesture, default | `build-main/lockina_gesture_test.uf2` |
| Gesture, `-Wiring maker` (Grove 1, no INT1) | `build-maker/lockina_gesture_test.uf2` |
| mmWave | `build-mmwave/lockina_mmwave_test.uf2` |

Existing build commands and firmware filenames are preserved. Each UF2 is
a separate test; loading one replaces the program currently on the Pico.
These are component tests, not the complete LOCKINA application.

## Load and monitor

Follow the selected component's wiring guide with USB disconnected.
Hold **BOOTSEL** while connecting USB, then copy the matching UF2 to
**RPI-RP2**. After the Pico reboots, open its current COM port in VS Code
Serial Monitor at **115200 baud** and send **h** for help.

The shared Python monitor also works with either test:

```powershell
python .\scripts\monitor.py --port COM9 --seconds 30
```

Use the current port if it differs from COM9. Only one monitor can open
the port at a time. The mmWave sensor's UART baud is configured separately
in its firmware; keep the USB console at 115200.
