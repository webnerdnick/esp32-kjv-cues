#pragma once

// Sizes for the board's screen. Layouts are written in pixels for the 1.8's
// 368x448 screen; the 2.06's 410x502 screen has about the same pixel density,
// so everything is scaled by 9/8 there and looks the same, just bigger.
// On the 1.8 both helpers return their argument unchanged.

#include "lvgl.h"
#include "sdkconfig.h"

namespace ui {

#if CONFIG_KJV_BOARD_AMOLED_2_06
constexpr int kNum = 9, kDen = 8;
#else
constexpr int kNum = 1, kDen = 1;
#endif

// A length in 1.8 pixels, for this screen (rounded to the nearest pixel).
constexpr int px(int v)
{
    return (v * kNum + (v >= 0 ? kDen / 2 : -kDen / 2)) / kDen;
}

// Gap under the bottom button (Listen, Back). The 1.8's touch stops ~35 px
// above the bottom edge, so its buttons sit above that band; the 2.06's
// touch reaches lower.
#if CONFIG_KJV_BOARD_AMOLED_2_06
constexpr int kButtonBottom = 12;
#else
constexpr int kButtonBottom = 48;
#endif

// A Montserrat size in 1.8 pixels (14, 20, 24, 32 or 40), as the font to use
// on this screen.
inline const lv_font_t *font(int size)
{
#if CONFIG_KJV_BOARD_AMOLED_2_06
    switch (size) {
    case 14: return &lv_font_montserrat_16;
    case 20: return &lv_font_montserrat_22;
    case 24: return &lv_font_montserrat_28;
    case 32: return &lv_font_montserrat_36;
    default: return &lv_font_montserrat_44;
    }
#else
    switch (size) {
    case 14: return &lv_font_montserrat_14;
    case 20: return &lv_font_montserrat_20;
    case 24: return &lv_font_montserrat_24;
    case 32: return &lv_font_montserrat_32;
    default: return &lv_font_montserrat_40;
    }
#endif
}

}  // namespace ui
