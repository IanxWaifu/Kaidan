#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// ui/repo_install.hpp  —  The standard card repositories, offered on the menu.
//
// Three pieces, all on the main menu:
//   * the launch prompt: "Would you like to install commonly used custom card
//     repositories?", Yes / No and a "Don't ask me again" tick box. Shown once
//     per launch, and never when every standard repository is already tracked
//     or the player ticked the box;
//   * the install page Yes opens: each standard repository with an Install
//     button (whole repositories only), Install All and Close;
//   * the download box in the top-left corner: one bar per repository that is
//     downloading, 0-100% with its name, while a sync brings files down.
// The repositories themselves are net::repo_sync::StandardRepos().
// ─────────────────────────────────────────────────────────────────────────────
#include "imgui.h"

namespace kaidan::ui::repo_install {

// The download box. Call inside the menu's background window, so dialogs sit
// over it. Draws nothing while nothing is downloading.
void DrawProgressBox(ImDrawList* dl);

// The launch prompt and the install page. Call once per menu frame, after the
// menu's own windows; `blocked` holds the prompt back (another dialog is up).
void Frame(float sw, float sh, bool blocked);

// Open the install page directly.
void OpenPage();

} // namespace kaidan::ui::repo_install
