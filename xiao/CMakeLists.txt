cmake_minimum_required(VERSION 3.16.0)
# The Pico-XIAO frame protocol is shared with the Pico firmware. Append:
# PlatformIO passes its own EXTRA_COMPONENT_DIRS (including src).
list(APPEND EXTRA_COMPONENT_DIRS
     "${CMAKE_CURRENT_LIST_DIR}/../shared/lockina_link"
     "${CMAKE_CURRENT_LIST_DIR}/../shared/expr_net")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(lockina_xiao)
