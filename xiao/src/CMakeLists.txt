FILE(GLOB app_sources ${CMAKE_SOURCE_DIR}/src/*.c ${CMAKE_SOURCE_DIR}/src/*.cpp)

# No REQUIRES: like Belle's original, src sees every component, including
# the managed esp32-camera component and the shared lockina_link.
idf_component_register(SRCS ${app_sources})
# No target_compile_options here: PlatformIO applies this component's
# flags to all of ESP-IDF. The integer-only checks for team code are
# pragmas in app.h instead.
