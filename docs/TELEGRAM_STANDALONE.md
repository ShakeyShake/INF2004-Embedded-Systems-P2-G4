# Standalone XIAO Telegram test

This test joins the Wi-Fi configured in the local `xiao/src/secrets.h` file. The laptop sends the current UTC time over USB so the XIAO can validate HTTPS certificates without depending on network time. The XIAO then sends one text to the configured Telegram chat. The test leaves the camera, Pico link, and alert ledger unused.

1. Unplug the Robo Pico's micro-USB. Use only the XIAO's USB-C and keep its shared 5V feed isolated from other power. Turn on the configured hotspot.
2. Verify the live XIAO port in Device Manager. Start with BOOT released. If the uploader cannot connect, unplug the XIAO, hold **BOOT** on the XIAO, reconnect USB-C, and release BOOT. Then check the port again. **BOOTSEL** belongs to the Robo Pico.
3. From the repository root, flash the test environment and run the serial command. Substitute the verified XIAO COM port in both commands.

```powershell
$pioPython = Join-Path $env:USERPROFILE '.platformio\penv\Scripts\python.exe'
& $pioPython -m platformio run -d .\xiao -e telegram-test -j 2 -t upload --upload-port COM7
& $pioPython .\tools\run_xiao_telegram_test.py --port COM7
```

`TELEGRAM_ACCEPTED` means Telegram accepted **LOCKINA standalone Telegram test from XIAO.** The test sends at most one request per boot. If delivery is unconfirmed, check the chat before restarting the XIAO for another try.

Restore regular LOCKINA firmware on the verified XIAO port before using the assembled device again.

```powershell
& $pioPython -m platformio run -d .\xiao -e seeed_xiao_esp32s3 -j 2 -t upload --upload-port COM7
```
