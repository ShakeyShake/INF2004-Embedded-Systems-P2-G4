set(GESTURE_I2C_BUS 1 CACHE STRING "Pico I2C controller: 0 or 1")
set(GESTURE_SDA_PIN 2 CACHE STRING "SDA GPIO number")
set(GESTURE_SCL_PIN 3 CACHE STRING "SCL GPIO number")
set(GESTURE_INT_PIN 0 CACHE STRING "INT1 GPIO, or -1 for polling only")

add_executable(lockina_gesture_test src/main.c src/gr10_30.c)
target_include_directories(lockina_gesture_test PRIVATE include)
target_compile_definitions(lockina_gesture_test PRIVATE
    GESTURE_I2C_BUS=${GESTURE_I2C_BUS}
    GESTURE_SDA_PIN=${GESTURE_SDA_PIN}
    GESTURE_SCL_PIN=${GESTURE_SCL_PIN}
    GESTURE_INT_PIN=${GESTURE_INT_PIN}
)
target_compile_options(lockina_gesture_test PRIVATE -Wall -Wextra -Werror)
target_link_libraries(lockina_gesture_test pico_stdlib hardware_i2c)
pico_enable_stdio_usb(lockina_gesture_test 1)
pico_enable_stdio_uart(lockina_gesture_test 0)
pico_set_program_name(lockina_gesture_test "LOCKINA GR10-30 test")
pico_set_program_version(lockina_gesture_test "1.0")
# Preserve the existing firmware paths at the build directory root.
set_target_properties(lockina_gesture_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
pico_add_extra_outputs(lockina_gesture_test)
