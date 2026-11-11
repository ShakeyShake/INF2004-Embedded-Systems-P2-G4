# Shared by the Pico (plain CMake) and the XIAO (ESP-IDF component).
if(ESP_PLATFORM)
    idf_component_register(SRCS "src/lockina_link.c" INCLUDE_DIRS "include")
    target_compile_options(${COMPONENT_LIB} PRIVATE
        -Wall -Wextra -Werror -Wdouble-promotion -Wfloat-conversion)
else()
    add_library(lockina_link STATIC src/lockina_link.c)
    target_include_directories(lockina_link PUBLIC include)
    target_compile_options(lockina_link PRIVATE
        -Wall -Wextra -Werror -Wdouble-promotion -Wfloat-conversion)
endif()
