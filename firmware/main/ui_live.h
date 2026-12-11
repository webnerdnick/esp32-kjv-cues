#pragma once

// Main screen: connection status and mic level meter, the current verse
// suggestion (swipe left/right for older/newer ones), the last lines of the
// transcript (committed text light, in-progress words dim), and a
// Listen/Stop button. Swipe up from the bottom for settings.
// Call with the display lock held.
void ui_live_build();
