#!/usr/bin/env bash
# flash a lockina firmware onto the pico over usb, saying what it's doing at each step
#   tools/flash.sh track_tune      (or reactions_demo, base_demo, selftest ...)
set -u

name="${1:-}"
root="$(cd "$(dirname "$0")/.." && pwd)"
uf2="$root/build-integration/lockina_${name#lockina_}.uf2"
drive="/Volumes/RPI-RP2"

if [ -z "$name" ]; then
    echo "which firmware? e.g.  tools/flash.sh track_tune"
    ls "$root"/build-integration/*.uf2 2>/dev/null | sed 's|.*/lockina_|  |; s|\.uf2$||'
    exit 1
fi
if [ ! -f "$uf2" ]; then
    echo "can't find $uf2"
    exit 1
fi

echo "1/3  putting the pico into flashing mode..."
if [ -d "$drive" ]; then
    echo "     already in flashing mode"
else
    port=$(ls /dev/cu.usbmodem* 2>/dev/null | head -n 1)
    if [ -z "$port" ]; then
        echo "     no pico found - is the micro-usb cable plugged into the pico?"
        exit 1
    fi
    echo "     found it on $port"
    # opening the port at 1200 baud = the pico sdk's 'reboot into bootloader' signal
    stty -f "$port" 1200 2>/dev/null || stty -F "$port" 1200 2>/dev/null
    for _ in $(seq 1 20); do
        [ -d "$drive" ] && break
        sleep 0.5
    done
    if [ ! -d "$drive" ]; then
        echo "     the RPI-RP2 drive didn't appear. hold BOOTSEL on the pico, unplug and"
        echo "     replug the usb, let go, then run this again"
        exit 1
    fi
    echo "     ok, RPI-RP2 drive is up"
fi

echo "2/3  copying $(basename "$uf2")..."
if ! cp "$uf2" "$drive/"; then
    echo "     copy failed"
    exit 1
fi
echo "     copied"

echo "3/3  waiting for the pico to restart..."
for _ in $(seq 1 20); do
    [ -d "$drive" ] || break
    sleep 0.5
done
sleep 2
if ls /dev/cu.usbmodem* >/dev/null 2>&1; then
    echo "     done - $(basename "$uf2" .uf2) is running"
else
    echo "     done - the pico restarted (no usb serial yet, give it a few seconds)"
fi
