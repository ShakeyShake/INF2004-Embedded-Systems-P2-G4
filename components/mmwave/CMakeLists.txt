add_executable(lockina_mmwave_test EXCLUDE_FROM_ALL src/main.c src/ld2450.c)
target_include_directories(lockina_mmwave_test PRIVATE include)
target_compile_options(lockina_mmwave_test PRIVATE -Wall -Wextra -Werror)
target_link_libraries(lockina_mmwave_test pico_stdlib hardware_uart)
pico_enable_stdio_usb(lockina_mmwave_test 1)
pico_enable_stdio_uart(lockina_mmwave_test 0)
pico_set_program_name(lockina_mmwave_test "LOCKINA LD2450 test")
pico_set_program_version(lockina_mmwave_test "1.0")
set_target_properties(lockina_mmwave_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
pico_add_extra_outputs(lockina_mmwave_test)
