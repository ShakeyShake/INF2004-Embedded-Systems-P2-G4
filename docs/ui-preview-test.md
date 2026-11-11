# LOCKINA UI preview test

This standalone preview displays 12 screens on the Robo Pico. It uses the touch sensor and Button A to simulate screen changes.

## Build and load

Run this from the repository root in PowerShell:

```powershell
powershell.exe -NoProfile -ExecutionPolicy RemoteSigned -File ".\scripts\build.ps1" -Test ui
```

Put the Pico in BOOTSEL mode and copy `build-integration\lockina_ui_preview.uf2` to the `RPI-RP2` drive. The board restarts into the preview.

## Session screens

1. On startup, check that the LOCKINA logo appears.
2. Tap the touch sensor once per screen, lifting your finger between taps: Hello → Studying → Session paused → Tap to resume → Studying.
3. Check that Studying displays the sample values XP: 25 and Level 2.
4. Hold Button A for 3 seconds to show Session ended. Its XP and Level fields are blank in this preview.
5. Tap once to return to Hello.

## Artwork gallery

1. From Hello, hold Button A for 3 seconds. Getting ready… appears.
2. Tap to cycle through Look at the camera → Registration complete → Please try again → 30 minutes! → Level up! → Getting ready….
3. Hold Button A for 3 seconds to return to Hello.

## Test results and integration notes

- All 12 screens were checked on the Robo Pico using the preview controls above.
- Camera prompts and rewards are selected manually in the gallery. Real registration, session and XP events still need to be connected. Touch response time was not measured in this test.
- The shared button module now posts `EV_BUTTON_A_HOLD` after a 3-second hold. Other firmware that uses `buttons_poll()` can receive this event.
- The original JPGs are in `display_artwork/`. The preview uses converted 240 × 240 RGB565 images.
- To return the board to the team demo after testing, flash the team demo UF2 again.