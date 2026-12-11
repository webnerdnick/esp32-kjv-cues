#pragma once

// Live transcript screen: connection status, mic level meter, and the
// running transcript (committed text in white, in-progress words in grey),
// and a Listen/Stop button.
// Call with the display lock held.
void ui_live_build();
