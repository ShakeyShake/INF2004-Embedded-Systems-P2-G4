#!/usr/bin/env bash
# pico build for macos / linux - same firmware as build.ps1
#   scripts/build.sh [main|main-fast|reactions|selftest|base|bringup|ui]
# needs PICO_SDK_PATH -> a pico-sdk 1.5.1 checkout (see docs/REACTIONS_DEMO.md)
set -euo pipefail

test_name="${1:-reactions}"
case "$test_name" in
    reactions) target=lockina_reactions_demo ;;
    main) target=lockina_main ;;
    main-fast) target=lockina_main_fast ;;
    selftest)  target=lockina_selftest ;;
    base)      target=lockina_base_demo ;;
    bringup)   target=lockina_bringup ;;
    ui)        target=lockina_ui_preview ;;
    track_tune) target=lockina_track_tune ;;
    head_scan) target=lockina_head_scan ;;
    servo_hold) target=lockina_servo_hold ;;
    power_soak) target=lockina_power_soak ;;
    *) echo "unknown target '$test_name' (main|main-fast|reactions|selftest|base|bringup|ui|track_tune|head_scan|servo_hold|power_soak)" >&2; exit 2 ;;
esac

: "${PICO_SDK_PATH:?set PICO_SDK_PATH to your pico-sdk 1.5.1 folder}"
command -v arm-none-eabi-gcc >/dev/null || { echo "arm-none-eabi-gcc not on PATH" >&2; exit 1; }

root="$(cd "$(dirname "$0")/.." && pwd)"
build="$root/build-integration"
generator="Unix Makefiles"
command -v ninja >/dev/null && generator="Ninja"

# a cache from build.ps1 (windows paths) or another generator poisons the configure
if [ -f "$build/CMakeCache.txt" ] && ! grep -q "CMAKE_GENERATOR:INTERNAL=$generator" "$build/CMakeCache.txt"; then
    rm -rf "$build"
fi

cmake -S "$root/pico" -B "$build" -G "$generator" \
    -DPICO_SDK_PATH="$PICO_SDK_PATH" -DPICO_BOARD=pico_w -DCMAKE_BUILD_TYPE=Debug
cmake --build "$build" --target "$target" --parallel 4
echo "firmware: build-integration/$target.uf2"
