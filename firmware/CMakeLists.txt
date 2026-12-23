cmake_minimum_required(VERSION 3.16)

# Two boards from one source tree. The default is the 1.8; the 2.06 watch
# builds in its own directory with its own sdkconfig:
#   idf.py -B build_2_06 -D KJV_BOARD=2.06 build
# (or ./board.sh 2.06 build). The project name differs per board, so an
# update for one board can never install on the other (see ota.cpp).
if(NOT DEFINED KJV_BOARD)
    set(KJV_BOARD "1.8")
endif()
set(KJV_BOARD "${KJV_BOARD}" CACHE STRING "Board: 1.8 or 2.06")
if(KJV_BOARD STREQUAL "2.06")
    set(SDKCONFIG "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.2_06")
    set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;sdkconfig.defaults.2_06")
    set(KJV_PROJECT kjv_cues_2_06)
elseif(KJV_BOARD STREQUAL "1.8")
    set(KJV_PROJECT kjv_cues)
else()
    message(FATAL_ERROR "KJV_BOARD must be 1.8 or 2.06, not '${KJV_BOARD}'")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
if(KJV_BOARD STREQUAL "2.06")
    idf_build_set_property(DEPENDENCIES_LOCK "${CMAKE_CURRENT_LIST_DIR}/dependencies.lock.2_06")
endif()
project(${KJV_PROJECT})

# Bible data (kjv.bin, built by `npm run device-data` at the repo root) goes
# in its own partition with its own target, so a normal `idf.py flash` doesn't
# rewrite 5 MB each time:   idf.py -p /dev/ttyACM0 bible-flash
# (Re-run `idf.py reconfigure` after generating kjv.bin for the first time.)
set(KJV_BIN "${CMAKE_CURRENT_LIST_DIR}/data/kjv.bin")
if(EXISTS "${KJV_BIN}")
    add_custom_target(bible_data DEPENDS "${KJV_BIN}")
    esptool_py_custom_target(bible-flash bible "bible_data")
    esptool_py_flash_to_partition(bible-flash "bible" "${KJV_BIN}")
else()
    message(WARNING "data/kjv.bin not found: run `npm run device-data`, then `idf.py reconfigure`")
endif()
