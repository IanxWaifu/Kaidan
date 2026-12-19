#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// screen.hpp  —  Base interface every screen implements
// ─────────────────────────────────────────────────────────────────────────────

namespace kaidan {

class App;  // forward

class IScreen {
public:
    virtual ~IScreen() = default;

    // Called once when the screen becomes active
    virtual void OnEnter() {}

    // Called once when the screen is about to be replaced
    virtual void OnExit()  {}

    // Called every frame. Render all ImGui widgets here.
    // Implementations call app.GoTo() or app.RequestQuit() to navigate.
    virtual void Render(App& app) = 0;

    // Escape was pressed and nothing above the screen took it — no settings
    // overlay, no ImGui popup, no text field with focus, no local handler that
    // called skin::ClaimEscape(). Close the screen's topmost window if it has
    // one; otherwise do what Escape means here (leave, forfeit, ask to quit).
    // Return true when the press did something. Called from App::RouteEscape
    // after Render, once per press.
    virtual bool OnEscape(App& app) { (void)app; return false; }
};

} // namespace kaidan
