#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// app.hpp  —  Top-level application object for Kaidan TCG client
// ─────────────────────────────────────────────────────────────────────────────

#include "version.hpp"
#include <string>
#include <functional>

// Forward-declare SDL types so headers don't bleed everywhere
struct SDL_Window;
typedef void* SDL_GLContext;

namespace kaidan {

// Which screen is currently active
enum class Screen {
    MainMenu,
    Multiplayer,
    LAN,
    DeckEditor,
    Duel,
    // The Multiplayer waiting room. Deliberately the SAME class as LAN — a
    // second ScreenLAN instance put into "multiplayer mode" — rather than a
    // duplicate of a 900-line lobby. The lobby is identical because it IS the
    // same lobby; what differs is the title, where BACK goes, and that it never
    // shows the LAN browser. See ScreenLAN::SetMultiplayerMode.
    //
    // Added at the END: these values index g_screens, so inserting one in the
    // middle would silently renumber every screen after it.
    MPLobby,
};

class App {
public:
    App();
    ~App();

    // Initialise SDL2, OpenGL, ImGui. Returns false on failure.
    bool Init();

    // Run the main loop until the user quits.
    void Run();

    // Called by screens to request a transition
    void GoTo(Screen s);

    // ── Navigate behind a short fade ─────────────────────────────────────────
    // What every menu navigation should use. GoTo alone switches screens on the
    // frame it is called, so the new screen's first frame — laid out before its
    // fit solver has run, with none of its art resident — is on the glass. That
    // is why the LAN and Multiplayer pages each grew a private entry curtain;
    // this is the same cover, once, for every screen, and it also covers the
    // OUTGOING one so a click no longer cuts straight to the next page.
    //
    // Not RequestTransition's profile: that one holds opaque for the better part
    // of a second because it is covering engine::StartDuel. See TransSpeed.
    void GoToFaded(Screen s);

    // ── Covered transition ───────────────────────────────────────────────────
    // Run `action` (typically engine::StartDuel + GoTo) behind an opaque black
    // curtain, one frame from now, then fade the curtain out.
    //
    // Why not just call the action directly? Because starting a duel is the one
    // genuinely blocking thing this client does: engine::StartDuel shuffles both
    // decks, creates the OCG duel, and — the expensive part — pulls card data
    // and COMPILES A LUA SCRIPT OFF DISK for every distinct passcode in play.
    // On a cold cache that is a visible freeze, and it happens while the deck
    // editor or LAN lobby is still the thing on screen, so the player watches
    // the UI they just clicked lock up. Then the duel appears all at once and
    // spends the next several frames popping card art in, because textures load
    // lazily and only eight new ones may be created per frame.
    //
    // The fix is a curtain, and the ORDER is the whole trick:
    //
    //   frame N    RequestTransition() is called. Nothing runs. The curtain is
    //              raised to full opacity and this frame is drawn and PRESENTED
    //              with it up, so the screen is already black.
    //   frame N+1  The action runs, before any screen renders. Whatever it costs
    //              is paid against a black screen nobody can see moving.
    //              ScreenDuel::OnEnter fires here and kicks off its asset warm.
    //   then       The curtain holds opaque for kHoldMs, giving the async texture
    //              workers a covered window to land in, then fades out.
    //
    // The hold is a fixed duration, not "until the assets report ready": in a LAN
    // duel a variable hold would put the two players on different clocks, and one
    // of them would be looking at a board the other cannot see yet.
    //
    // The duel renders normally BEHIND the curtain the entire time, so LAN board
    // messages keep draining on schedule — the curtain is a lid, not a pause.
    //
    // If the action does not actually change screens (engine::StartDuel returning
    // false is the real case — the LAN host paths check it and set their own
    // duel_start_failed_ flag), the curtain is dropped instantly rather than
    // fading, so a failure reads as "nothing happened" instead of a mystery blink.
    //
    // A second request while one is pending is ignored.
    // How long the curtain takes. Heavy is the original profile: it exists to
    // cover engine::StartDuel, which shuffles two decks, creates the OCG duel
    // and compiles a Lua script per passcode, so it holds opaque long enough
    // for the worst of that to be over. Quick is for a plain screen change,
    // where there is nothing to hide but the switch itself — about a third of
    // the time, which reads as a wipe rather than as a load.
    enum class TransSpeed { Quick, Heavy };

    // `in_place` says the action deliberately changes what the CURRENT screen
    // shows WITHOUT navigating away from it — hosting starting or stopping,
    // which swaps the LAN screen between its browser and its waiting room.
    //
    // It matters because of what happens when an action does not navigate. That
    // normally means the action DECLINED — engine::StartDuel refusing is the
    // case it was written for — and the curtain is dropped on the spot so the
    // player reads "that didn't work" rather than watching a mysterious black
    // blink. For a swap that worked, the same instant drop is a fade-out
    // followed by a hard cut, which is Aimer's "the fadeout isnt good enough ...
    // it is too short". Setting this asks for the ordinary fade back in.
    void RequestTransition(std::function<void()> action,
                           TransSpeed speed = TransSpeed::Heavy,
                           bool in_place = false);

    // True from the moment a transition is requested until its curtain has fully
    // faded. Screens can use it to stop accepting input they'd rather not queue
    // up behind a screen change.
    bool TransitionActive() const;

    // How much of the screen the curtain is currently covering, 0 (nothing) to 1
    // (solid black). 0 whenever no transition is running.
    //
    // For the one question a screen legitimately has to ask mid-transition: is
    // the picture covered YET? A screen that has to take something down without
    // the player seeing it go — the CREATE ROOM form, which is held up past its
    // own OK so the browser is never uncovered behind it — waits on this rather
    // than on a frame count, because the close-out is timed in milliseconds and
    // a frame is worth four times as much at 30 Hz as at 120.
    float CurtainAlpha() const;

    // Called by the Quit screen button
    void RequestQuit();

    // ── Escape ───────────────────────────────────────────────────────────────
    // One router for the whole game, run after the screen has rendered. In
    // order: a settings overlay closes; an ImGui popup that was open when the
    // frame began closes (a combo list, the deck editor's "..." menu); otherwise
    // the current screen's OnEscape decides. Skipped when a local handler has
    // already acted on the press (skin::EscapeClaimed), when a text field has
    // focus (ImGui gives Escape to the field), and while the curtain is up.
    void RouteEscape();

private:
    void BeginFrame();
    void EndFrame();
    void RenderCurrentScreen();
    void UpdateTransition();
    void DrawCurtain();

    SDL_Window*   window_   = nullptr;
    SDL_GLContext gl_ctx_   = nullptr;
    Screen        current_  = Screen::MainMenu;
    bool          running_  = true;
    bool          quit_dialog_open_ = false;

    // ── F11 borderless fullscreen ────────────────────────────────────────────
    // NOT SDL_WINDOW_FULLSCREEN_DESKTOP: a true fullscreen window makes Windows
    // bypass DWM composition, and with a SECOND window open (the Card Editor, F4)
    // the compositor can't reconcile the two — the result is heavy flicker. A
    // borderless window sized to the display looks identical, stays composited,
    // alt-tabs cleanly, and lets the editor float above it normally.
    // The pre-fullscreen geometry is saved so F11 restores exactly what you had.
    bool fullscreen_ = false;
    int  saved_x_ = 0, saved_y_ = 0, saved_w_ = kWinW, saved_h_ = kWinH;
    void ToggleFullscreen();

    // Window config
    static constexpr int   kWinW   = 1600;
    static constexpr int   kWinH   = 900;
    static constexpr const char* kTitle = "KAIDAN TCG  |  v" KAIDAN_VER_STR;
};

} // namespace kaidan
