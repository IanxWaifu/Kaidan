#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// foils.hpp  —  Card foils: the sheets in assets/ui/foils and how they are laid
// over a card face.
//
// assets/ui/foils/foils.cfg lists the foils, one per line:
//     key|Display Name|mode|strength|glint[|pulse[|gloss]]
// and each key has a card-sized <key>.png next to it (plus an optional
// <key>-edge.png, the sheet's own outlines, which the pulse lights up). A foil
// is referred to by its index in that list plus one, so 0 always means "no
// foil"; keys are what goes into deck files and over the network, because two
// installs may list their foils in a different order.
//
// Every foil is drawn alive: a soft band sweeps from the card's top-left corner
// to its bottom-right corner every few seconds and lights up the sheet's own pattern as it
// passes, and sheets with a gloss value also catch a slow diagonal sheen. Both
// come from the clock inside DrawQuad, so the call sites stay as they are.
// ─────────────────────────────────────────────────────────────────────────────

#include <string>
#include <vector>
#include "imgui.h"

namespace kaidan::foils {

enum class Mode { Multiply, Add, Over };

struct Foil {
    std::string key;        // file name without .png, lower case
    std::string name;       // shown in the Foils window
    Mode  mode     = Mode::Multiply;
    float strength = 0.55f; // multiply depth / added light / overlay alpha
    float glint    = 0.0f;  // Multiply only: the sheet added back on top
    float pulse    = 1.0f;  // scale on the band that sweeps across the card every few
                            // seconds; 0 turns it off for this sheet
    float gloss    = 0.0f;  // peak of the slow diagonal sheen; 0 = none
};

// Every foil the install has (read once).
const std::vector<Foil>& List();

// Foil number (1-based) for a key; 0 when empty or unknown here.
int Find(const std::string& key);

// Key for a foil number; "" for 0 or out of range.
const char* KeyOf(int foil);

// Lay foil `foil` over a card face already drawn into the quad a-b-c-d with the
// given UVs (pass the same UVs the face used, so a turned card's foil turns with
// it). `alpha` fades it with the face; `px_h` is roughly how tall the card is on
// screen, for picking a pre-filtered copy of the sheet. No-op for foil 0.
void DrawQuad(ImDrawList* dl, int foil,
              const ImVec2& a, const ImVec2& b, const ImVec2& c, const ImVec2& d,
              const ImVec2& uva, const ImVec2& uvb, const ImVec2& uvc, const ImVec2& uvd,
              float alpha = 1.0f, float px_h = 0.0f);

// Whether foils draw their motion (the pulse and the gloss). On by default.
// The duel turns it off for everything but its large card preview: on the
// board and in the hand the pulse runs the same way as the "this card can
// activate" sheen and would be read as one. A foil with motion off is still
// drawn, just still. MotionScope sets it for a block and puts it back after.
void SetMotion(bool on);
bool Motion();
struct MotionScope {
    explicit MotionScope(bool on) : prev_(Motion()) { SetMotion(on); }
    ~MotionScope() { SetMotion(prev_); }
    MotionScope(const MotionScope&) = delete;
    MotionScope& operator=(const MotionScope&) = delete;
private:
    bool prev_;
};

// Axis-aligned card face (uv 0..1, or upside down when flip180).
void DrawRect(ImDrawList* dl, int foil, const ImVec2& mn, const ImVec2& mx,
              float alpha = 1.0f, bool flip180 = false);

// The foil sheet itself, for the swatches in the Foils window. Each foil is
// loaded once and that one texture serves every size (px_h is ignored).
ImTextureID Texture(int foil, int px_h, int* w = nullptr, int* h = nullptr);

} // namespace kaidan::foils
