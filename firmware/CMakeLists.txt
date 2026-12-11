cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(kjv_cues)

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
