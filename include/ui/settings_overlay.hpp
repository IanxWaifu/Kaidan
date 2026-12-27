#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// settings_overlay.hpp  —  Persistent "Settings" tab + overlay panel.
//
// Rendered on every screen (Main Menu, Multiplayer, LAN, Deck Editor) by calling
// settings::Render() near the end of the screen's own Render(). The tab sits at
// the very top-left; clicking it toggles the overlay open/closed. The open state
// is global so it persists as you move between screens.
// ─────────────────────────────────────────────────────────────────────────────

namespace kaidan { class App; }
namespace kaidan::settings {

// Draw the Settings tab and (if open) the overlay panel. Call once per frame,
// after the screen's main content so it layers on top.
void Render(App& app, bool in_duel);

// Whether the overlay is currently open (some screens may want to know).
bool IsOpen();
void DevOpenRepos();   // dev screenshot harness only
// Close it. Escape's first job on any screen is the topmost window, and when
// the overlay is up that is the overlay (App::RouteEscape).
void Close();

// True when the mouse pointer is over the Settings tab or the open overlay panel
// (using the panel's cached screen rect). Screens with their own RAW mouse
// hit-tests (not ImGui widgets) should skip those tests when this returns true,
// so clicks meant for the overlay don't also fall through to the board behind it.
bool PointerInPanel();

// ── Card back ────────────────────────────────────────────────────────────────
// Which back is printed on every face-down card. Chosen in the overlay, persisted
// to configs/settings.conf, and applied instantly — the duel reads the texture
// NAME each frame, so switching just points at a different (already cached)
// texture. Gold is the default.
enum class CardBack : int { Gold = 0, Black = 1, Red = 2, Custom = 3, COUNT };

// The band round the outside of it, picked on its own. Auto = the one made for that cover (a custom
// cover gets none, it may have its own).
enum class CardBand : int { Auto = 0, None, Russet, Charcoal, Ochre, Crimson, Royal, Violet, Emerald, Ivory, Gold, Silver, COUNT };
CardBand GetCardBand();
void     SetCardBand(CardBand b);         // persists immediately
// The sides of card backs and of the piles: the grey-black stock of a real card, or the band's colour.
enum class CardEdges : int { Stock = 0, Band, COUNT };
CardEdges GetCardEdges();
void      SetCardEdges(CardEdges e);      // persists immediately

CardBack GetCardBack();
void     SetCardBack(CardBack cb);        // persists immediately

// The textures::GetUI() name for the current back and band, e.g. "cards/card_back_gold+band_ochre".
// Every face-down card in the duel resolves through this, so there is exactly one
// place that decides what a card back looks like.
const char* CardBackTexture();

// ── Background ───────────────────────────────────────────────────────────────
// The backdrop shown behind the main menu AND behind the (transparent) duel mat.
// Two independent choices, MODE-switched (only one plays at a time):
//   Video — the built-in live "main_menu" background (ui/menu_bg, no file
//           needed, the default) plus whatever .webm files sit in
//           assets/background/, scanned at startup, so dropping a clip in that
//           folder is all it takes to add one.
//   Image — a static picture. Options are whatever .png/.jpg/.jpeg/.bmp files sit
//           in assets/background/, PLUS a built-in "Black" (a blank black fill,
//           no file needed) which is index -1 and the default — so switching to
//           Image mode always has something to show even with no files dropped in.
// Both choices are persisted by NAME (file stem, or "" for the built-in Black),
// not by index — adding or removing a file must not silently re-point an
// existing preference at a different clip/image. Mode is persisted separately.
enum class BackgroundMode : int { Video = 0, Image = 1 };

BackgroundMode GetBackgroundMode();
void           SetBackgroundMode(BackgroundMode m);   // persists immediately

int         BackgroundCount();              // number of video clips found
const char* BackgroundLabel(int i);         // display name (the file stem)
int         GetBackground();                // index, or -1 for "None"
void        SetBackground(int i);           // -1 = None; persists immediately
const char* BackgroundPath();               // resolved video path, "" when None/missing

int         BackgroundImageCount();         // number of image files found (excludes Black)
const char* BackgroundImageLabel(int i);    // display name; i == -1 is "Black"
int         GetBackgroundImage();           // index, or -1 for the built-in Black (default)
void        SetBackgroundImage(int i);      // -1 = Black; persists immediately
const char* BackgroundImagePath();          // resolved image path; "" for Black or missing

// ── Battle log verbosity ─────────────────────────────────────────────────────
//
// The duel's battle log records everything it can derive from a per-frame state
// diff, which is honest but noisy: the opening five draws, a phase marker every
// time the turn moves on, and a row for every card that reaches a graveyard.
// Aimer's ask is for the log to be mostly "what a card did and to what", so each
// of the three noise sources gets its own switch.
//
// The log is only ever WRITTEN through ScreenDuel::PushLog, so these are read at
// the emit site: a row that is filtered is never recorded at all rather than
// recorded and hidden. That matters because the log keeps only the last 48
// entries — a filtered row that still occupied a slot would push a real one out.
//
// All three default ON, so an existing install's log is unchanged until the
// player says otherwise.
bool LogPhasesShown();
void SetLogPhasesShown(bool shown);     // "- MP1 -" markers
bool LogDrawsShown();
void SetLogDrawsShown(bool shown);      // "Drew 5 cards", including the opening hand
bool LogMovesShown();
void SetLogMovesShown(bool shown);      // "X to Graveyard" / "X banished"
// Each line of the battle log shows its card's picture instead of the two icons.
bool LogPicturesShown();                // default off
void SetLogPicturesShown(bool shown);

// ── The game's data folder ───────────────────────────────────────────────────
//
// Where decks, replays, logs, configs and custom cards live — the working
// directory the game was started in. Opens it in the platform's file browser;
// a no-op on a platform with no way to ask.
const char* DataFolderPath();
void        OpenDataFolder();

// ── Card preview text size ───────────────────────────────────────────────────
// Scales the card TEXT in the previewer panels (duel + deck editor) only — not the
// rest of the UI. Effect text is the densest thing on screen and the hardest to
// read at a glance, so it gets its own control.
//   Small  = 1.00x  (the baseline)
//   Medium = 1.25x
//   Large  = 1.50x
//   XLarge = 1.875x  (Large +25%)
enum class PreviewText : int { Small = 0, Medium = 1, Large = 2, XLarge = 3, COUNT };

PreviewText GetPreviewText();
void        SetPreviewText(PreviewText p);   // persists immediately
// The multiplier for the current setting: 1.0 / 1.25 / 1.5.
float       PreviewTextScale();

// ── Window resolution ────────────────────────────────────────────────────────
// A real window SIZE, distinct from the UI scale below. The two solve different
// halves of the same complaint and both are needed:
//   Resolution  — how many pixels the game window actually occupies.
//   UI Scale    — how big the interface is drawn WITHIN those pixels.
//
// Picking a resolution RESIZES AND RE-CENTRES the window; it does not switch the
// display mode. That is deliberate. This client already fakes fullscreen (F11) as
// a borderless window sized to the display, because a true SDL fullscreen window
// bypasses DWM composition and flickers badly whenever the Card Editor's second
// window is open. A mode-switching resolution picker would reintroduce exactly
// that problem, and would also be a far ruder thing to do to someone's desktop
// than resizing one window. So: windowed resize only, F11 untouched.
//
// The list is the handful of sizes that actually matter — 720p through 4K, plus
// the two laptop oddballs (1366x768 and 1600x900) that are still extremely common
// and are precisely the machines the interface was hardest to read on.
//
// A chosen size is clamped against the display's usable bounds by the caller
// (App), so picking 4K on a 1080p monitor gives you the biggest window that fits
// rather than a window with its bottom half off-screen.
enum class Resolution : int {
    R1280x720 = 0,
    R1366x768 = 1,
    R1600x900 = 2,      // the historical default window size
    R1920x1080 = 3,
    R2560x1440 = 4,
    R3840x2160 = 5,
    COUNT
};

Resolution  GetResolution();
void        SetResolution(Resolution r);    // persists immediately + requests a resize
// Pixel size of a given entry. Out-of-range input yields the default 1600x900.
void        ResolutionSize(Resolution r, int& w, int& h);

// The size the app should OPEN at — i.e. ResolutionSize(GetResolution(), ...).
// Called once by App::Init, before any screen renders, so the very first window
// is already the size the user last chose instead of snapping a frame later.
void        StartupResolutionSize(int& w, int& h);

// One-shot handshake with the app loop. SetResolution() raises a flag; App::Run
// polls this once per iteration and, when it returns true, performs the actual
// SDL_SetWindowSize + re-centre. Returns true AT MOST once per selection.
//
// Done this way rather than by handing the overlay an SDL_Window* because the
// overlay deliberately includes no SDL and no app.hpp, and App::window_ is
// private with no accessor. A bool and two ints keep the dependency at zero.
bool        ConsumeResolutionRequest(int& w, int& h);

// ── Window mode ──────────────────────────────────────────────────────────────
// Windowed or (borderless) fullscreen, remembered between launches. The switch
// itself is App::ToggleFullscreen; this side only keeps the choice and raises a
// one-shot request the app loop consumes (also at start-up, so a player who
// left the game fullscreen gets it back fullscreen).
bool        GetWindowFullscreen();
void        SetWindowFullscreen(bool on);     // persists + requests the switch
void        NoteWindowFullscreen(bool on);    // F11 switched it: persist only
bool        ConsumeFullscreenRequest(bool& want);

// ── V-Sync ────────────────────────────────────────────────────────────────────
// Independent of the frame-rate limit below — the two used to be one knob, and
// that was the whole bug. ON (default): present only on a display vblank, so
// there is never any tearing, at the cost of tying the game to whatever the
// panel divides evenly into. OFF: present the instant a frame is ready — lower
// input latency, possible tearing — which is also the only way the frame-rate
// limit below can ever be genuinely UNLIMITED, since vsync alone always caps
// at the display's refresh rate no matter what the limit is set to.
//
// App::Run re-reads this live, same as the frame-rate limit, and applies it
// within a frame or two of being changed.
bool GetVsyncEnabled();
void SetVsyncEnabled(bool on);    // persists immediately; applied within a frame

// ── Frame-rate limit ─────────────────────────────────────────────────────────
// How many frames per second the game may present. 0 = unlimited — i.e. no cap
// of ours on top of whatever V-Sync above is already doing. With V-Sync on
// that is still the display's refresh rate; with V-Sync off it is genuinely
// uncapped.
//
// This is the single largest CPU control in the program, and it exists because
// plain vsync ties the WORK rate to the PANEL: on a 144Hz monitor the game
// rebuilt and submitted 144 complete frames a second — every card, every
// ornament, the whole draw list — for a board that is usually not moving at all.
// That is where 12-16% of a CPU was going. Not one expensive thing: everything,
// done two and a half times more often than a card game needs it done.
//
// 60 is the default. Every animation here — card motion, cut-ins, the attack
// swing — is authored well inside 60fps, and nobody has a reference for a static
// board's refresh rate.
//
// A target that divides the refresh rate evenly (30/60 on a 60Hz panel, any of
// them on a 120/144Hz one) is reached through the swap interval alone, at zero
// CPU cost. One that doesn't — 60 on a 144Hz panel, or any target above the
// panel's own refresh — is reached through a precise wall-clock limiter
// instead, so the number in this menu is always the number actually delivered,
// never silently rounded to the nearest vblank multiple the way it used to be.
//
// App::Run re-reads this live and applies it within a frame or two, so a
// change takes effect without a restart. Hand-edited out-of-range values are
// clamped.
enum class Pacing { Efficient, Balanced, Precise };
Pacing GetPacing();
int  GetFpsCap();
void SetFpsCap(int fps);          // persists immediately; applied within a frame

// Frames per second while the DUEL is not on screen — menu, deck editor, lobby.
// Those screens animate nothing anyone is timing (a particle drift, a logo
// pulse, a 30fps background clip), so they are held lower still. 0 = use the
// main cap everywhere.
int  GetMenuFpsCap();
void SetMenuFpsCap(int fps);

// ── Global UI scale ──────────────────────────────────────────────────────────
// A user multiplier on top of the automatic window-height scaling in
// theme::SetUIScaleFromWindow. The automatic curve is linear against a 1440p
// reference (g_ui_scale = win_h / 1440 * 2), which means a 1080p laptop gets
// 0.75 of the scale a 1440p desktop does and every element — buttons, rows,
// glyphs — comes out at 75% of its designed size. Text that is already
// sub-scaled inside a panel lands around 7-9px there and stops being readable.
//
// The honest fix is a knob, because the tradeoff is genuinely a matter of taste
// and screen: turning the scale UP makes everything legible but fits fewer
// cards per row in the deck editor and less board on screen in a duel. 100% is
// the default and is EXACTLY the behaviour that existed before this setting, so
// nobody's layout moves unless they choose to move it.
// 150% was removed: it was over the top at every window size this game is played
// at, and nothing else in the UI is designed against it. Dropping the enumerator
// rather than just hiding the button is deliberate — it makes COUNT 4, so the
// clamp in InitPrefs turns a saved value of 4 back into P100 on the next launch
// with no migration code. Anyone currently sitting on 150% simply comes back at
// 100%.
enum class UiScale : int { P90 = 0, P100 = 1, P110 = 2, P125 = 3, COUNT };

UiScale GetUiScale();
void    SetUiScale(UiScale s);      // persists immediately
// The multiplier for the current setting: 0.90 / 1.00 / 1.10 / 1.25.
float   UiScaleFactor();

// ── Card animations ─────────────────────────────────────────────────────────
// Every duel animation that can be switched off on its own. All ON by default.
// One that is off is simply not played: the card moves the plain way instead.
// The numbers are bits of the saved "card_anims_off" value (31 of them, then
// "card_anims_off2"): add new ones at the end, never reorder.
enum class CardAnim : int {
    Ritual = 0, Fusion, Synchro, Xyz, Link, Pendulum,
    ToGrave, Banish, BattleBreak, EffectBurn, ReturnHome, Token,
    Landing, AttributeGlow, Piles, FieldArt,
    DamageNumber, FinishingBlow, DirectAttack, LowLife,
    Material, ChainStack, ResolveCall,
    Negated, Targeted, StatChange, AttackStopped,
    Control, Equip, Position, Barrier,
    FlipUp, Discard, LifeGain, Revive, Unbanish,
    Detach, SetDown, Clash, Unaffected, Locked,
    Ambush, Manifest, Astral, LinkArrows, BossAura, AttrAttack, LockBreak, Stolen, BoardWipe,
    RankUp, CoLink, Pierce, WinningBlow,
    Milled, Activation,
    CounterTrap, FieldMood,
    Search,
    OwnCutin,
    COUNT
};
bool CardAnimOn(CardAnim a);
void SetCardAnim(CardAnim a, bool on);      // persists immediately
void SetAllCardAnims(bool on);              // persists immediately
// Field Spell art: show only your own, never the opponent's. Off by default. Each
// player's own choice; nothing about it is sent to the other side.
bool FieldArtMineOnly();
void SetFieldArtMineOnly(bool on);          // persists immediately
// How strongly that art shows, 0-100. 100 is the normal look.
int  FieldArtStrength();
void SetFieldArtStrength(int pct);          // persists immediately

// Effect-spotlight auto-focus: whether hovering elsewhere gets briefly overridden
// so the previewer snaps to a card whose effect just activated. Default ON.
// Stored as the disable flag.
bool        EffectSpotlightAutoFocusEnabled();
void        SetEffectSpotlightAutoFocusDisabled(bool disabled);   // persists immediately

// ── Duel view perspective ─────────────────────────────────────────────────────
// "Top Down" (flat, the default) or "3D Perspective" (the field zones + their
// cards recede with a tabletop tilt). Applies live to the duel field.
enum class DuelView : int { TopDown = 0, Perspective3D = 1, COUNT };

DuelView GetDuelView();
bool     Is3DPerspective();                 // GetDuelView() == Perspective3D
void     SetDuelView(DuelView v);           // persists immediately

// ── MD Hands ─────────────────────────────────────────────────────────────────
// Lays the hand out on a gentle arc instead of a flat row, with each card tilted
// to the curve — the fanned look Master Duel uses.
//
// The rule that makes this behave at every hand size: there is ONE fixed curve,
// baked into the hand band and identical for a 1-card hand and a 20-card hand.
// Cards do not define the curve, they SIT on it, at whatever x the existing
// spacing math already gives them. So a small hand clusters around the apex and
// reads almost flat, and a large hand spreads out onto the flanks where the
// curve is steep — the arc visibly "grows" with the hand while the curve itself
// never changes. Because the curve is a parabola, the drop grows with the SQUARE
// of a card's distance from centre, which is why the growth reads as sudden
// rather than gradual once a hand gets wide.
//
// Purely presentational: it moves where hand cards are drawn and how they are
// tilted, and nothing else. Hit-testing follows the moved cards (the clickable
// rect becomes the tilted card's bounding box), so it is safe to flip mid-duel.
// Default OFF — the flat row is the layout everything else was tuned against.
bool MdHandsEnabled();
void SetMdHandsEnabled(bool enabled);       // persists immediately

// ── Attack animation ─────────────────────────────────────────────────────────
// How a declared attack is presented on the field. Both read the same engine
// state (engine::CurrentAttack / AttackAnimId); only the presentation differs,
// so switching mid-duel is safe and takes effect on the very next attack.
//   Arrow — the classic curved crimson bolt that grows from the attacker to its
//           target, with a travelling orb and an arrowhead. The original look.
//   Swing — the attacking CARD itself performs the attack: it floats off the
//           board the moment you pick it, winds BACK out of its zone, then
//           lunges forward and strikes the defending monster (or the opponent
//           directly), recoils, and settles home. No arrow is drawn.
enum class AttackAnimation : int { Arrow = 0, Swing = 1, COUNT };

AttackAnimation GetAttackAnimation();
// Convenience: GetAttackAnimation() == Swing. The duel screen calls this in a
// few hot spots (per card cell, per frame), so it stays a trivial comparison.
bool            AttackSwingEnabled();
void            SetAttackAnimation(AttackAnimation a);   // persists immediately

// ── Card Speed ───────────────────────────────────────────────────────────────
// How fast cards travel between hand, field and piles: 0 Relaxed, 1 Standard
// (default), 2 Swift. CardSpeedScale() is the rate multiplier the duel screen
// divides every flight duration by (0.85 / 1.0 / 1.25).
// Dev screenshot harness only (see App::RenderCurrentScreen): open the panel
// without a click, optionally detached, optionally pinned to the bottom of its
// scroll with the scroll range logged.
void  DevOpen(bool detached, bool scroll_bottom);
// Dev screenshots only: as if category `page` was clicked on the rail.
void  DevJump(int page);
// ── Rebindable keys ──────────────────────────────────────────────────────────
// The three global shortcuts. Values are SDL keycodes; the app's event loop
// compares against KeyFor() and, while a Controls row is waiting for a key,
// hands the next key press to KeyCaptureFeed instead of acting on it.
enum class KeyAction : int { Settings = 0, CardEditor = 1, Fullscreen = 2, COUNT };
int   KeyFor(KeyAction a);
void  SetKey(KeyAction a, int sdl_keycode);
bool  KeyCaptureActive();
void  KeyCaptureFeed(int sdl_keycode);
void  ToggleDetachedFromKey();          // what the Settings shortcut does

// Show the current deck's ace card behind the main menu (default on).
bool  AceCardShown();
void  SetAceCardShown(bool on);
// A small FPS / frame-time readout in the corner (default off).
bool  PerfOverlayShown();
void  SetPerfOverlayShown(bool on);

int   GetCardSpeed();
void  SetCardSpeed(int level);      // persists immediately
float CardSpeedScale();

// ── Close-up arts ────────────────────────────────────────────────────────────
// Optional transparent "close-up" artwork that hovers above a monster while it
// sits in a Monster Zone or the Extra Monster Zone, anchored to the card so it
// follows every animation the card already has (including the attack swing).
// Only cards that actually have a Closeup/<id>.png get one — most won't — so
// this is purely additive. Default ON; the toggle reads as "Close-Up Arts:
// On / Off", and unlike the summon-animation prefs it stores the ENABLED value
// because that's how the row is phrased.
bool CloseupArtsEnabled();
void SetCloseupArtsEnabled(bool enabled);   // persists immediately

// ── Turn glow ────────────────────────────────────────────────────────────────
// The per-side light on the duel mat: a wash that rises off a player's BACK edge
// — the outer border of their Spell/Trap row, the side nearest their hand — and
// spills forward across that row, blue on your side and red on the opponent's,
// for whoever currently owns the action window. It answers "who is being asked
// right now" in the place the player is already looking, instead of only in the
// LP bar's turn crest up in the corner.
//
// Purely decorative: it is drawn under every card and reads nothing the LP bars
// and the phase strip don't already say, so it is safe to turn off and safe to
// flip mid-duel. Default ON, and like Close-Up Arts it stores the ENABLED value
// rather than a "disable_" inversion, because that is how the row is phrased.
bool TurnGlowEnabled();
void SetTurnGlowEnabled(bool enabled);   // persists immediately

// How bright the glow is drawn, 0..100, where 100 is the full-strength effect
// and everything below it scales the whole thing down — wash, rim and motes
// together — rather than fading one part and leaving the others.
//
// A percentage rather than a float because prefs has no float channel, and
// because a percentage is what the slider shows: no rounding happens between
// what the player sets and what is stored. Clamped on the way in, so a
// hand-edited settings.conf cannot push it out of range.
int  TurnGlowStrength();
void SetTurnGlowStrength(int pct);       // persists immediately; clamps to 0..100

// ── Face-Down Shown ──────────────────────────────────────────────────────────
// A study aid. When ON, a face-down card WHOSE IDENTITY YOU ALREADY KNOW draws
// its front underneath the card back, and the back's opacity breathes so the art
// shows through it. Your own Set cards qualify, as do the opponent's face-down
// cards that were public at some point (a monster flipped down by Book of Moon,
// say) — exactly the set the card previewer will already show you on hover.
//
// It reveals NOTHING new: the gate is the duel screen's existing LocalCanSee(),
// the same predicate that decides what the hover preview may display, so this
// cannot leak an opponent's Set card or anyone's deck order however it is
// toggled. What it changes is only the effort of recall — the information was
// already yours, one hover away, and this puts it on the board.
//
// Default OFF: it is a deliberate aid, not the intended reading of a board, and
// a player who has not asked for it should see a Set card as a Set card.
bool FaceDownShown();
void SetFaceDownShown(bool shown);       // persists immediately

// ── Hide IP addresses ────────────────────────────────────────────────────────
// For streaming/recording. When ON, the LAN screen stops printing any address in
// readable form: your own "Your IP:" line, the addresses of the hosts found on
// the network, and the Host Address you type in are all masked. Nothing about
// the networking changes — discovery, hosting and joining all still use the real
// addresses; this only decides what is drawn on screen, so it is safe to flip at
// any time, including mid-lobby. Default OFF, because hiding your own address by
// default would make "read it out to your friend" needlessly confusing.
bool HideIpEnabled();
void SetHideIpEnabled(bool enabled);        // persists immediately
// The string to PRINT for an address. Returns `ip` unchanged when the setting is
// off, and a fixed mask of the same shape when it is on. One place decides what
// a hidden address looks like, so every call site agrees.
const char* MaskIp(const char* ip);

// Load the persisted card back + background (and any future prefs). Call once at
// startup, before any screen renders.
void InitPrefs();

} // namespace kaidan::settings
