#pragma once

#include "lvgl.h"

// Watch face (2.06 watch only): time, date, battery, listening, newest verse.
// An overlay on the main screen, so listening and suggestions carry on
// underneath. Swipe down from the status line shows it, swipe up hides it
// (see ui_live.cpp).

void ui_watch_build(lv_obj_t *screen);  // hidden until shown
void ui_watch_show(bool on);
bool ui_watch_shown();
