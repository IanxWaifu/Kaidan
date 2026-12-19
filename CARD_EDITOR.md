# Kaidan Card Editor — integration notes

An in-game, TCG-Editor-style card maker that opens as a **draggable overlay
window** (press **F4**) on top of whatever screen is active. The form on the left
feeds a live card preview on the right; the preview is composited from the
genuine card-base assets (frames, attribute orbs, level/rank pips, card fonts)
imported from TCG Editor, while the **window chrome uses Kaidan's own theme**
(crimson/gold, Cinzel) so it matches the rest of the game.

It can **save real, playable cards** (EdoPro `.cdb` schema) and **export a PNG**.

---

## What was added / changed

**New files**
- `include/ui/card_editor.hpp` — public API (`Render`, `Toggle`, `Open`, `Close`,
  `IsOpen`, `LoadFonts`).
- `src/ui/card_editor.cpp` — the editor: form, live preview, `.cdb` save, PNG export.
- `assets/cardgen/…` — the imported card assets (see mapping below).

**Edited files** (small, marked diffs)
- `src/app.cpp` — three hooks:
  1. `card_editor::LoadFonts();` in the font block, **before** `Fonts->Build()`.
  2. `card_editor::Render();` in `RenderCurrentScreen()`, after `settings::Render()`.
  3. Plain **F4** (no Alt) in the event loop → `card_editor::Toggle()`
     (Alt+F4 still quits).
- `src/screens/screen_main_menu.cpp` — bottom-right **“F4  CARD EDITOR”** hint.
- `include/ui/textures.hpp` / `src/ui/textures.cpp` — new
  `textures::GetExternal(path)` (loads any image by path; used for the frames
  and the user's chosen artwork).
- `CMakeLists.txt` — added `src/ui/card_editor.cpp` to the target.

No other engine code is touched. The editor follows the same overlay pattern as
`ui/settings_overlay` and uses your existing `theme` / `fonts` / `textures`
helpers.

---

## Build & run

Nothing new to install — it uses the SDL2 + OpenGL + ImGui + SQLite stack you
already link. Just reconfigure so CMake picks up the new source:

```
cmake --build build --config Release
```

The exe runs from the project root, so `assets/cardgen/` is found automatically.

---

## Using it

- **F4** opens/closes the window. Drag it by its title bar; it floats over the
  game.
- Fill in the fields (Name, Card Type, Attribute, Level/Rank, Type/Race,
  abilities, ATK/DEF, effect text, Pendulum scales + effect, passcode, set code,
  artwork path). The preview updates live.
- **Artwork**: paste a path to a `.png`/`.jpg` into the *Artwork file* box. On
  save it's copied to `Expansions/pics/<passcode>.<ext>` so the deck editor and
  duel field show it too.
- **Save to .cdb** writes the card to `Expansions/kaidan-custom.cdb` using the
  full EdoPro `datas`/`texts` schema (so it's compatible with ygopro-core /
  EdoPro), then reloads the card DB so the card is immediately searchable.
- **Export PNG** renders the card at full **813×1185** into an off-screen
  framebuffer and writes `Expansions/exports/<name>.png`.

---

## How the “real card” look is produced

- **Frames / orbs / pips** are the imported PNGs, drawn 1:1 in card-space.
- **Fonts** are the genuine card fonts (`assets/cardgen/fonts/`): Matrix
  SmallCaps for the name, StoneSerif SC Bold for the `[Type]` line, Stone Serif
  for effect text, Matrix Fractions for ATK/DEF. They're registered into the
  ImGui atlas in `card_editor::LoadFonts()`.
- **Box-fit effect text** (`DrawFittedText`) word-wraps the rules text and
  shrinks the point size until it fits the text box — the trick that makes the
  text sit cleanly like a printed card.
- The whole card is drawn by one function, `DrawCard()`, in 813×1185 reference
  space scaled to the preview (or to 1:1 for export), so the preview and the
  exported PNG are identical.

---

## Asset mapping (TCG Editor resource ID → file)

Frames (monster): 3000 normal · 3002 effect · 3003 ritual · 3001 fusion ·
3004 synchro · 3007 xyz · 3006 token · 3005 special. Pendulum variants 3008–3015
in the same colour order. Spell 3016 · Trap 3018 · 3017 skill/gray. Attribute
orbs 3100–3109 (the meme **"Laugh" attribute 3104 is intentionally omitted**).
**Level star 3300 · Rank star 3301.** Spell/Trap **property icons 3151–3156**
(∞ Continuous, Counter, Equip, Field, Quick-Play, Ritual). Fonts 3350–3354.

## Name styles (the "silver text" look)

The card name renders with TCG Editor's metallic styling — a dark outline plus a
vertical gradient fill. The **Name Style** dropdown offers Auto / Silver / Gold /
White / Black. **Auto** picks silver for Spell/Trap/Xyz and black for other
monsters (matching real cards); pick a specific style to override. The silver
ramp is reproduced from TCG Editor's own gradient strip (resource 3309).

For Spell/Trap, the **`[ Spell/Trap Card ]` line is drawn above the art,
right-aligned**, with the property icon composited inline (e.g. `[ Trap Card ∞ ]`
for a Continuous Trap) — exactly like the reference. Monster type lines stay
below the art.

Tune any element by editing the fractions in the `lay::` block at the top of
`card_editor.cpp` (all coordinates are fractions of the 813×1185 frame; the art
window was measured directly from the PNGs).

### Things you may want to tweak
- **Pendulum geometry** (art window / scale positions / pendulum text box) is set
  to sensible approximate fractions in `lay::PART_*` / `lay::PEND_*` — nudge to
  taste against the pendulum frames.
- Frame **3005 (special, brown)** and **3017 (skill, gray)** were ambiguous in
  the source set; rename/remap if you identify them differently.
- The bundled effect font is the *italic* Stone Serif cut (the only rules-text
  serif TCG Editor shipped). Drop an upright cut into
  `assets/cardgen/fonts/effect.ttf` if you prefer.

---

## A note on the imported assets

The card frames are Konami's official card design and the Matrix / Stone Serif
fonts are licensed commercial typefaces — the same category as everything else
in an EdoPro-compatible stack (ygopro-core is AGPL; the Project Ignis scripts
have their own terms). Fine for a private/fan build; if you ever distribute
Kaidan, those assets carry the usual fan-project caveats. Flagging it so it's a
deliberate choice, not a surprise — same spirit as the licensing note in
`ENGINE_SETUP.md`.


## Revision: matching TCG Editor exactly (effect-monster pass)

Calibrated against a real TCG Editor effect-monster export:
- **Effect/rules text** now uses **Matrix-Book (upright)** — the previous build wrongly used the italic Stone Serif *flavour* font. Normal monsters still use the italic flavour font for their flavour text.
- **Name** enlarged (~62px, fit-to-width) and re-centred in the header.
- **Type line** for monsters moved to the top of the text box (y~0.77) and enlarged (~38px bold), formatted `[ Race / Sub / Effect ]` with spaces.
- **ATK/DEF**: the monster frames bake in the `ATK/` `DEF/` labels and the divider line, so the editor now draws **only the numbers**, right-aligned after each baked label (this fixes the earlier doubled/mismatched ATK-DEF).
- Attribute orb, level/rank pips and effect-box bounds re-measured from the reference.

## Batch .cdb target + archetypes (setcodes)

The **DATABASE** section of the form controls where cards are written:
- **Target .cdb (this batch)** — type a name and press **Create / Use** to make/attach
  a `.cdb` in `Expansions/`. The chosen target stays attached as you make more cards
  (pressing *New* keeps it). You can also pick an existing `.cdb` from the dropdown.
  Left blank, the editor exports to `Expansions/kaidan-cdb.cdb`.
- **Archetypes** — comma-separated, e.g. `Sylvestrie,Zefra`. These never appear on the
  card face; they exist only for the database.

On **Save to .cdb**, the editor parses `!setname 0xHEX Name` entries from a top-level
`strings.conf` and any `.conf` in `Expansions/`, matches each archetype name (case-
insensitive), and packs up to four 16-bit setcodes into the card's 64-bit `setcode`
column (`code0 | code1<<16 | code2<<32 | code3<<48`). Example: `Sylvestrie,Zefra` with
`!setname 0x68 Sylvestrie` and `!setname 0x10c Zefra` becomes `0x10C0068` (decimal
17563752). Any name not found in the strings is reported in the status line so you can
fix a typo or add the `!setname`.

## Updates: hex setcodes, hot-reload, remembered project

- **Archetypes accept hex too.** Each comma-separated token may be a literal hex
  setcode (e.g. `0x68,0x10c`) or a name (`Sylvestrie,Zefra`) — or a mix. Hex tokens
  are used directly and don't need `strings.conf`; names are still resolved from it.
- **Named .cdb creation** stays attached to the batch (DATABASE section): type a name,
  press *Create / Use*, or pick an existing one from the dropdown.
- **Live refresh on save.** After *Save to .cdb*, the editor reloads the card database
  (`card_db::Load()` rescans every `Expansions/*.cdb`) and invalidates the card's cached
  art texture, so new/updated cards and pics take effect in-engine without restarting.
- **Remembered project.** The last-used `.cdb` name (plus set code and archetypes) is
  written to `Expansions/.card_editor.cfg` on save/close and restored the next time the
  editor window is opened.

## ID at top (mandatory) + Lua script generation

- **ID / Passcode** now sits at the very top of the form, above Name. Both **ID and
  Name are mandatory** — *Save to .cdb* and *Export PNG* refuse with a status message
  until both are set. (The live preview still renders while you edit.) A *Random* button
  rolls a passcode if you want one.
- **Lua script on export.** Saving generates `Expansions/script/c<id>.lua` from a minimal
  template (`local s,id,o=GetID()` …) **only if that file doesn't already exist** — it is
  **never overwritten**. Re-exporting the same id (e.g. new art after a text fix) keeps
  your existing script untouched.
- **Auto-open toggle** (SCRIPTING section): when checked, a *newly generated* script opens
  in your OS default editor for `.lua`. It only opens when a new script is actually created,
  not on re-export. The toggle is saved to `Expansions/.card_editor.cfg` and restored next
  time you open the editor.

## Link Monsters (proxied to the Ritual frame)

There is no dedicated Link template yet, so **Link** (added to the Frame dropdown)
borrows the Ritual frame art for now.

- **LR (Link Rating)** sits next to Level/Rank. It is grayed out (uninteractable)
  unless the Link frame is selected; conversely, Level/Rank grays out while Link is
  active. The rating writes to the card's `level` field (where EdoPro reads it).
- **No DEF.** With Link selected, the DEF input and its `?` toggle gray out. On export
  the `def` column is set to 0 (the link-marker bitmask; markers UI is future work).
  The type bit `TYPE_LINK` is set, so the card is a real Link Monster in-engine.
- On the face: no level stars, ATK is shown, and the Link Rating appears in the DEF
  slot. The type line reads `[ Race / Link / Effect ]`.

The Lua script's first line remains `--<card name>` for every generated card.

## Round-trip editing + card browser + string output

- **LIBRARY section.** A scrollable list of every card in the active `.cdb` (id + name),
  click any row to load it into the editor. A **Load by ID** box + **Load** button pulls a
  specific id; **Refresh** re-reads the list. The list refreshes on open and after each save.
- **Load decodes everything** back into the form: category, frame (incl. Link), abilities,
  attribute, race, ATK/DEF (`?` preserved), level / rank / link rating / pendulum scales,
  and the setcode (reverse-resolved to archetype names where the strings allow, else hex).
  Name, desc, and str1–16 are read back; the card's saved art is shown in the preview.
- **Re-save preserves the script** (never overwritten), so loading an existing card, tweaking
  text/stats, and saving is safe.
- **String output.** The `texts` row now writes `name`, `desc`, and `str1`–`str16`. A new
  **STRINGS** section lets you edit str1–16 (used by scripts for menus, materials, etc.).
  Empty values are written as a single space `" "` — never NULL, which ygopro-core rejects —
  and a lone space reads back as empty.

## Drag-and-drop / clipboard art, and PNG export sizing

- **Drag-and-drop art.** Drop an image file onto the window (handled via SDL_DROPFILE in
  the app event loop) and it becomes the current card's artwork when the editor is open.
- **Clipboard paste.** A **Paste** button next to the Artwork field grabs an image from the
  clipboard. On Windows a copied bitmap (CF_DIB) is saved to a PNG and used; on any platform,
  clipboard text that is a path to an image file is also accepted.
- **PNG-only export at a remembered size.** Cards export only as PNG. The **EXPORT** section
  sets the pixel size (default **560 x 816**, a real-card aspect). The card is drawn to fit
  that canvas preserving aspect (centered, transparent margins if the aspect differs). The
  size is cached in `.card_editor.cfg`; **Standardize size** resets it to 560 x 816.

## Note on script reloading

The engine already re-reads each card's `c<id>.lua` fresh from disk every duel
(`KaidanScriptReader` in `duel_engine.cpp` does `ifstream` -> `OCG_LoadScript` with no
cache), so edited scripts take effect on the next duel without a restart — no hot-reload
button needed.

## Authentic Silver / Gold name text (real TCG Editor chrome)

The Silver/Gold name styles previously used a hand-coded vertical gradient. The real
TCG Editor name fill is a chrome texture with a diagonal sheen (asset 3309), which a
vertical gradient can't reproduce. Now the genuine chrome is used:

- `assets/cardgen/nametex/silver.png` (= 3309) fills the name glyphs. Because ImGui
  can't multitexture text inline, the name glyph mask is pre-rendered to an FBO,
  composited with the chrome on the CPU, and cached as a GL texture (rebuilt only when
  the name/style/size changes, in `PrepareNameTexture()`), then drawn in `DrawCard`.
- **Silver** uses the chrome as-is; **Gold** maps the chrome luminance through a gold
  ramp (dark gold -> bright gold), matching how TCG Editor tints the same metal.
- A dark 8-way emboss outline is drawn under the fill. White/Black stay flat. If the
  texture build is ever unavailable, it falls back to the previous gradient so the card
  still renders.

## More name colours + alignment nudge

- Attribute orb nudged up 3px (ORB_TOP 0.0441 -> 0.0416); card name nudged down 6px
  (NAME_CY 0.079 -> 0.0841).
- Name Style dropdown gains three chrome-sheen colours alongside Silver/Gold:
  **Black Sheen**, **White Sheen**, **Crimson Sheen**. Each reuses the real chrome
  texture's diagonal sheen, mapping its luminance through a {dark -> bright} ramp
  (black: near-black + steel; white: pearl; crimson: deep -> bright red), with a
  matching dark emboss outline. White/Black (flat) remain for non-metallic names.

## Real Link template + clickable Link arrows

- The uploaded Link template (827x1200) was scaled to the project's 813x1185 and added
  as `assets/cardgen/frames/link.png`; the Frame dropdown's "Link" now uses it (no more
  Ritual proxy). Pendulum is forced off and grayed out while Link is selected.
- A new `assets/cardgen/link_arrow.png` (orange fill + metallic silver/white border) is
  the "active marker" asset. One apex-up asset is rotated 45deg*dir to cover all 8 arrow
  positions.
- The preview is clickable for Link monsters: each of the 8 arrow slots toggles its
  marker on/off (left-click again removes). Arrow centres/values live in `kLinkArrows`
  (tweak the cx/cy there to nudge alignment).
- Marker hex values follow EdoPro: BL 0x1, B 0x2, BR 0x4, L 0x8, R 0x20, TL 0x40,
  T 0x80, TR 0x100. The OR of the active arrows is written to the **def** column on
  export (e.g. LINK-7 w/o top = 0x16F) and read back on load — separate from the
  editor's ATK/DEF inputs. The Link template has no baked stat labels, so the editor
  draws the divider, "ATK/<atk>" and "LINK-<rating>" itself.

## Two link-arrow assets (middle vs corner)

Corner arrows are smaller and a different shape than the edge arrows, so the single
asset was replaced by two, both cut from the uploaded reference and reoriented apex-up:
- `assets/cardgen/link_arrow_mid.png` — the slender isosceles edge arrow (T/B/L/R).
- `assets/cardgen/link_arrow_corner.png` — the smaller right-isosceles corner arrow
  (TL/TR/BL/BR).
Each marker picks its asset by direction parity and is rotated dir*45deg. On-card widths
are `lay::ARROW_MID_W` (132) and `lay::ARROW_CORNER_W` (100) ref-px; height follows the
asset's own aspect, so swapping in re-cut assets won't distort.

## Fixes: scripts folder, export crash, art import

- Generated scripts now write to `Expansions/scripts/` (was `Expansions/script/`). The
  engine already reads that root. Delete your old `Expansions/script/` folder; move any
  existing `c<id>.lua` files into `Expansions/scripts/`.
- Export PNG crash: the off-screen draw list was missing `_ResetForNewFrame()` before use
  (the classic standalone-ImDrawList crash). Added it in ExportPng (and the name-texture
  builder). The metallic name fill stays on the safe gradient path.
- Art import: added a **Browse...** button (native file dialog via GetOpenFileName, with
  OFN_NOCHANGEDIR so it can't break relative asset paths) next to the Artwork field. SDL
  file-drop events are now explicitly enabled. Paste-from-clipboard and type-a-path remain.

## Art crop/position window + pixel-exact art fit

- Art-window constants set to the frame's exact pixel bounds (x99..715 / y218..834 =
  616x616, square) and the art draw now overscans 1px so it always meets the bevel
  (removes the thin seam between art and frame).
- New **Artwork** sub-window (button "Adjust crop / position..."), modelled on the TCG
  Editor: pick which square of the source fills the (square) art window. Drag the red box
  to move, drag its corner to resize, or type X/Y/Width/Height (source px). "Use card
  artwork's aspect ratio (square)" locks it square. "Center square" / "Full image" presets.
  Crop stored as source UV in State (art_u0..art_v1); applied in DrawCard for both the live
  preview and PNG export. Loading new art re-centers the crop.

## Multi-viewport: Card Editor + Artwork as separate OS windows

- app.cpp enables `ImGuiConfigFlags_DockingEnable | ViewportsEnable` and renders the
  extra platform windows each frame (UpdatePlatformWindows / RenderPlatformWindowsDefault).
  All guarded by `#ifdef IMGUI_HAS_DOCK`, so the stable branch still compiles unchanged.
- A `ForceOwnViewport()` helper sets `ImGuiWindowClass::ViewportFlagsOverrideSet =
  ImGuiViewportFlags_NoAutoMerge` on the Card Editor and the Artwork window only, so each
  opens as its own real OS window automatically — without affecting the game's own dialogs.
- REQUIRES the ImGui **docking branch** in third_party/imgui (stable branch = no-op).

## Card Editor in its own OS window (second SDL window)

Multi-viewport is disabled (it breaks the game's absolute-coordinate screens). Instead
the editor opens a dedicated second SDL window via `editor_window` (include/ui +
src/ui/editor_window.cpp):
- Second GL context created with SDL_GL_SHARE_WITH_CURRENT_CONTEXT → shares card-frame
  and art textures with the main window.
- Second ImGui context created with ImGui::CreateContext(sharedAtlas) → every font
  (Cinzel + card fonts) is valid in both windows with no reload.
- Per frame, after the main EndFrame: switch to the editor context/GL, NewFrame,
  card_editor::RenderStandalone() (fills the window), Render, swap, restore main.
- Events routed by windowID (editor_window::HandleEvent); the editor window's X hides it
  (doesn't quit the game). F4 toggles it. Falls back to the in-game overlay if the second
  window can't be created.
- card_editor gained RenderBody()/RenderStandalone()/SetExternal(); the in-game Render()
  is suppressed (g_external) while the separate window is shown, so it never double-draws.

## Layout and workflow update (2026-11)

The editor was reorganised for clarity without removing any function:

- **Sections** — the form is split into labelled plates that can be folded shut
  (the open/closed state is remembered), with a tab strip across the top.
- **Unsaved changes** — the title shows when the card has changed since it was
  last saved or loaded. Starting a new card, loading another or closing the
  editor asks first instead of silently discarding the edit.
- **Duplicate** — copies the current card into a new one with a fresh ID; the
  original is left as it is.
- **Export All** — exports every card in the target database as a PNG in one
  go, at the export size set in the editor, with a cancel button.
- **Library filter** — the card list can be searched by name or ID.
- **Keyboard shortcuts** (listed in the editor's footer):

  | Keys   | Action                          |
  |--------|---------------------------------|
  | Ctrl+S | Save the card to the database   |
  | Ctrl+N | Start a blank card              |
  | Ctrl+E | Export the preview as an image  |
  | Ctrl+D | Duplicate the card              |
  | Ctrl+F | Jump to the library search      |
