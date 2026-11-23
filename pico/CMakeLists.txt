cmake_minimum_required(VERSION 3.13)

if(NOT PICO_SDK_PATH AND DEFINED ENV{PICO_SDK_PATH})
    set(PICO_SDK_PATH "$ENV{PICO_SDK_PATH}")
endif()
if(NOT PICO_SDK_PATH)
    message(FATAL_ERROR "Set PICO_SDK_PATH or use scripts/build.ps1")
endif()
include("${PICO_SDK_PATH}/external/pico_sdk_import.cmake")

project(lockina_component_tests C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
pico_sdk_init()

# Original single-component tests (Liv).
add_subdirectory(components/gesture)
add_subdirectory(components/mmwave)

# ---- Integration base ------------------------------------------------
# Every team-written source is listed here so the strict warnings (AAI04:
# no float) apply to our code only, not to the Pico SDK sources that are
# compiled into the same firmware.
set(LOCKINA_WARNINGS
    -Wall -Wextra -Werror -Wdouble-promotion -Wfloat-conversion)
set(LOCKINA_ROOT "${CMAKE_CURRENT_LIST_DIR}")
set(LOCKINA_SHARED "${CMAKE_CURRENT_LIST_DIR}/../shared")

set(LOCKINA_SOURCES
    ${LOCKINA_ROOT}/components/core/src/ring_buffer.c
    ${LOCKINA_ROOT}/components/core/src/event_queue.c
    ${LOCKINA_ROOT}/components/core/src/debounce.c
    ${LOCKINA_ROOT}/components/core/src/health.c
    ${LOCKINA_ROOT}/components/touch/src/touch.c
    ${LOCKINA_ROOT}/components/buttons/src/buttons.c
    ${LOCKINA_ROOT}/components/mmwave/src/ld2450.c
    ${LOCKINA_ROOT}/components/mmwave/src/radar.c
    ${LOCKINA_ROOT}/components/mmwave/src/radar_presence.c
    ${LOCKINA_ROOT}/components/gesture/src/gr10_30.c
    ${LOCKINA_ROOT}/components/gesture/src/gesture.c
    ${LOCKINA_ROOT}/components/gesture/src/gesture_confirm.c
    ${LOCKINA_ROOT}/components/display/src/display.c
    ${LOCKINA_ROOT}/components/display/src/gfx.c
    ${LOCKINA_ROOT}/components/servo/src/servo_math.c
    ${LOCKINA_ROOT}/components/servo/src/servo.c
    ${LOCKINA_ROOT}/components/feedback/src/feedback.c
    ${LOCKINA_ROOT}/components/link/src/link.c
    ${LOCKINA_ROOT}/components/xp/src/xp.c
    ${LOCKINA_ROOT}/components/persist/src/persist_log.c
    ${LOCKINA_ROOT}/components/persist/src/persist.c
    ${LOCKINA_ROOT}/components/reactions/src/reaction_player.c
    ${LOCKINA_ROOT}/components/reactions/src/reactions.c
    ${LOCKINA_ROOT}/components/motion/src/motion_player.c
    ${LOCKINA_ROOT}/components/motion/src/motion.c
    ${LOCKINA_ROOT}/components/session/src/session.c
    ${LOCKINA_SHARED}/lockina_link/src/lockina_link.c
)
set(LOCKINA_INCLUDES
    ${LOCKINA_ROOT}/include
    ${LOCKINA_ROOT}/components/core/include
    ${LOCKINA_ROOT}/components/touch/include
    ${LOCKINA_ROOT}/components/buttons/include
    ${LOCKINA_ROOT}/components/mmwave/include
    ${LOCKINA_ROOT}/components/gesture/include
    ${LOCKINA_ROOT}/components/display/include
    ${LOCKINA_ROOT}/components/servo/include
    ${LOCKINA_ROOT}/components/feedback/include
    ${LOCKINA_ROOT}/components/link/include
    ${LOCKINA_ROOT}/components/xp/include
    ${LOCKINA_ROOT}/components/persist/include
    ${LOCKINA_ROOT}/components/reactions/include
    ${LOCKINA_ROOT}/components/motion/include
    ${LOCKINA_ROOT}/components/session/include
    ${LOCKINA_SHARED}/lockina_link/include
)

# Creates one integration firmware: lockina_add_app(name app_sources...)
function(lockina_add_app name)
    set(app_sources ${ARGN})
    add_executable(${name} ${app_sources} ${LOCKINA_SOURCES})
    set_source_files_properties(${app_sources} ${LOCKINA_SOURCES}
        PROPERTIES COMPILE_OPTIONS "${LOCKINA_WARNINGS}")
    target_include_directories(${name} PRIVATE ${LOCKINA_INCLUDES})
    pico_generate_pio_header(${name}
        ${LOCKINA_ROOT}/components/feedback/ws2812.pio)
    target_link_libraries(${name}
        pico_stdlib hardware_uart hardware_i2c hardware_spi hardware_dma
        hardware_pwm hardware_pio hardware_watchdog hardware_flash
        hardware_sync hardware_irq hardware_clocks)
    # GP0 is the gesture INT pin, so stdio is USB only.
    pico_enable_stdio_usb(${name} 1)
    pico_enable_stdio_uart(${name} 0)
    set_target_properties(${name} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
    pico_add_extra_outputs(${name})
endfunction()

lockina_add_app(lockina_bringup ${LOCKINA_ROOT}/apps/bringup/main.c)
if(EXISTS ${LOCKINA_ROOT}/apps/selftest/main.c)
    file(GLOB SELFTEST_SOURCES ${LOCKINA_ROOT}/apps/selftest/*.c)
    lockina_add_app(lockina_selftest ${SELFTEST_SOURCES})
endif()
if(EXISTS ${LOCKINA_ROOT}/apps/base_demo/main.c)
    file(GLOB BASE_SOURCES ${LOCKINA_ROOT}/apps/base_demo/*.c)
    lockina_add_app(lockina_base_demo ${BASE_SOURCES})
endif()

lockina_add_app(lockina_ui_preview
    ${LOCKINA_ROOT}/apps/ui_preview/main.c
    ${LOCKINA_ROOT}/components/display/src/session_ui.c
)

# xp, flash persistence, reactions and servo moves (Olivia Lam)
lockina_add_app(lockina_reactions_demo
    ${LOCKINA_ROOT}/apps/reactions_demo/main.c
    ${LOCKINA_ROOT}/apps/base_demo/tracker.c
)
# shi qi's radar tracker, shared with the base demo
target_include_directories(lockina_reactions_demo PRIVATE ${LOCKINA_ROOT}/apps/base_demo)

# The product: every part together under the session controller (Shi Qi).
# lockina_main_fast is the same code with time x60 for testing.
foreach(lockina_variant lockina_main lockina_main_fast)
    lockina_add_app(${lockina_variant}
        ${LOCKINA_ROOT}/apps/lockina/main.c
        ${LOCKINA_ROOT}/apps/lockina/final_art.c
        ${LOCKINA_ROOT}/apps/base_demo/tracker.c
    )
    # tracker (base demo), artwork (ui preview, reactions demo)
    target_include_directories(${lockina_variant} PRIVATE
        ${LOCKINA_ROOT}/apps/base_demo
        ${LOCKINA_ROOT}/apps/ui_preview
        ${LOCKINA_ROOT}/apps/reactions_demo
    )
endforeach()
target_compile_definitions(lockina_main_fast PRIVATE LOCKINA_TIME_SCALE=60U)

# guided tracking test for sensitivity tuning, logs for tools/track_tune.py (Olivia Lam)
lockina_add_app(lockina_track_tune
    ${LOCKINA_ROOT}/apps/track_tune/main.c
    ${LOCKINA_ROOT}/apps/base_demo/tracker.c
)
target_include_directories(lockina_track_tune PRIVATE ${LOCKINA_ROOT}/apps/base_demo)

# radar-on-head check: holds the head at fixed angles, logs where the radar
# sees a seated person (radar and gesture, 2026-11-18)
# P8's moves with the pico measuring its own supply - no multimeter (Olivia Lam)
lockina_add_app(lockina_power_soak ${LOCKINA_ROOT}/apps/power_soak/main.c)
target_link_libraries(lockina_power_soak hardware_adc)

# holds the pan servo at fixed angles to find the buzz (Olivia Lam)
lockina_add_app(lockina_servo_hold ${LOCKINA_ROOT}/apps/servo_hold/main.c)

lockina_add_app(lockina_head_scan
    ${LOCKINA_ROOT}/apps/head_scan/main.c
    ${LOCKINA_ROOT}/apps/base_demo/tracker.c
)
target_include_directories(lockina_head_scan PRIVATE ${LOCKINA_ROOT}/apps/base_demo)
