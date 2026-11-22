#!/usr/bin/env bash
# host unit tests for macos / linux - same set as run_host_tests.ps1, no hardware needed
set -uo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root"
mkdir -p build-host
cc="${CC:-cc}"
flags=(-std=c99 -O1 -g -Wall -Wextra -Werror -Wdouble-promotion -Wfloat-conversion -Wconversion)
# clang (macos cc) flags an int->uint16 promotion in ld2450.c that gcc lets through.
# warn, don't fail - fix belongs in liv's parser, not here
if "$cc" --version 2>/dev/null | grep -qi clang; then
    flags+=(-Wno-error=implicit-int-conversion)
fi
failed=0

run() {
    local name="$1"; shift
    if ! "$cc" "${flags[@]}" "$@" -o "build-host/$name"; then
        echo "FAIL $name: compile"; failed=$((failed + 1)); return
    fi
    if "build-host/$name"; then echo "PASS $name"; else echo "FAIL $name"; failed=$((failed + 1)); fi
}

run test_ld2450 -Ipico/components/mmwave/include \
    pico/components/mmwave/tests/test_ld2450.c pico/components/mmwave/src/ld2450.c
run test_lockina_link -Ishared/lockina_link/include \
    shared/lockina_link/tests/test_lockina_link.c shared/lockina_link/src/lockina_link.c
run test_pure_modules -Ipico/components/core/include -Ipico/components/servo/include -Ipico/include \
    pico/tests/test_pure_modules.c pico/components/core/src/event_queue.c \
    pico/components/core/src/debounce.c pico/components/servo/src/servo_math.c \
    pico/components/core/src/ring_buffer.c
run test_tracker -Ipico/apps/base_demo -Ipico/components/mmwave/include \
    pico/tests/test_tracker.c pico/apps/base_demo/tracker.c
run test_gesture_confirm -Ipico/components/gesture/include \
    pico/tests/test_gesture_confirm.c pico/components/gesture/src/gesture_confirm.c
run test_radar_presence -Ipico/components/mmwave/include \
    pico/tests/test_radar_presence.c pico/components/mmwave/src/radar_presence.c
run test_session -Ipico/components/session/include \
    pico/tests/test_session.c pico/components/session/src/session.c
run test_olivia_modules -Ishared/lockina_link/include -Ipico/include -Ipico/components/xp/include \
    -Ipico/components/persist/include -Ipico/components/reactions/include \
    -Ipico/components/motion/include \
    pico/tests/test_olivia_modules.c pico/components/xp/src/xp.c \
    pico/components/persist/src/persist_log.c pico/components/reactions/src/reaction_player.c \
    pico/components/motion/src/motion_player.c

run test_expr_preproc -Ishared/expr_preproc/include \
    shared/expr_preproc/tests/test_expr_preproc.c shared/expr_preproc/src/expr_preproc.c

run test_expr_net -Ishared/expr_net/include \
    shared/expr_net/tests/test_expr_net.c shared/expr_net/src/expr_net.c \
    shared/expr_net/src/expr_net_data.c

run test_progress -Ishared/lockina_link/include \
    shared/lockina_link/tests/test_progress.c shared/lockina_link/src/lockina_link.c

[ "$failed" -eq 0 ] && echo "All host tests passed." || { echo "$failed host test(s) failed"; exit 1; }
