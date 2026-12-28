set(srcs "main.cpp" "bible.cpp" "board.cpp" "button.cpp" "display.cpp" "touch_cal.cpp" "settings.cpp" "live.cpp"
         "wifi.cpp" "audio.cpp" "soniox.cpp" "ui_live.cpp" "suggest.cpp" "portal.cpp" "ui_settings.cpp" "screen_sleep.cpp" "claude.cpp" "clock.cpp" "transcript.cpp" "ota.cpp" "battery.cpp" "display_link.cpp")
# The watch face is only on the 2.06 watch.
if(CONFIG_KJV_BOARD_AMOLED_2_06)
    list(APPEND srcs "ui_watch.cpp" "font_clock_112.c")
endif()
idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "."
)
