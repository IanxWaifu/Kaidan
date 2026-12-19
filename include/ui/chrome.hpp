#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// chrome.hpp  —  Shared top bar used by all sub-screens (back button + title).
// ─────────────────────────────────────────────────────────────────────────────

namespace kaidan::ui {

// Draws the chrome bar at the top of a sub-screen.
// Returns true if the "< MAIN MENU" button was clicked this frame.
bool ChromeBar(const char* title, float screen_w, float chrome_h);

} // namespace kaidan::ui
