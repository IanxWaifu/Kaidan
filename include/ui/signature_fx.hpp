#pragma once
// ui/signature_fx.hpp: cut-ins of their own for single cards. Which card shows
// which, and what plays it, is written in .cfg files (ui/signature_rules.cpp). Those and the
// pictures come with the cards, in the cut-ins folder of their repository; without its picture
// a cut-in does not play, and the card gets the usual one.
//
// Azhimaou - Aeternum: the figure of its art, cut out, rises out of the altar's
// light when the card is activated, strikes the board with his staff and leaves.
// The layers are packed in cut-ins/aeternum.png and one shader
// (native/shaders/aeternum.fx, the same text for OpenGL, Direct3D 11 and
// Vulkan) draws the whole of it in a single pass over the duel.
//
// Poltiquette Binghoul: the bingo card with teeth, as its effect is activated in
// the hand or on the field. Pieces of cut-ins/binghoul.png drawn as plain
// meshes (ui/signature_vobingo.cpp).
//
// Geas-Atma, Sins of Yore: the beast of its art lunges, makes a fist and roars as it is
// Fusion Summoned. Pieces of cut-ins/geas.png, bent as meshes (ui/signature_geas.cpp).
//
// Zorga, Necromancer of Woe: the figure of his art lifts his staff, its star lights, and he looks
// at us. Pieces of cut-ins/zorga.png, bent as meshes (ui/signature_zorga.cpp).
//
// Velitrus: he spreads his claws, a spark in each upper hand; then he throws his arms wide, the sparks
// burst into two burning orbs and their fire whirls round him. Pieces of cut-ins/velitrus.png, bent as
// meshes (ui/signature_velitrus.cpp).
// Angramalog: a small black hole opens behind his head and grows with every crystal of his staff that
// lights; then it tears wide open, the six orbs of the attributes circle him, and at the end the hole
// drinks him and them. Pieces of cut-ins/angramalog.png (ui/signature_angramalog.cpp).
// Hotaru: she stands with her head bowed; the fire of her art wakes behind her, she looks up, it burns
// a little higher, and dies down. Her figure of cut-ins/hotaru.png, bent as one mesh (ui/signature_hotaru.cpp).
// Tenshin: she sinks out of the dark folded in on herself, her cloth filling with air like wings; a feather
// settles in her hand and becomes a flame, a red mist opens out of it behind her and she opens her eyes; the flame
// leaves her and she shuts them again; where it went a halo opens, and she rises into its light after it.
// Pieces of cut-ins/tenshin.png (ui/signature_tenshin.cpp).
// Amakagami: she hangs over still black water with only the fire in her hand alight; a tear falls, its
// rings wake the pale mirror behind her, a red mist stands up, her tails open and streams of light break through them, all of it doubled in the water, and it goes dark.
// Pieces of cut-ins/amakagami.png (ui/signature_amakagami.cpp). ui/signature_pen.hpp is what the two share.
// Malbriva: she floats before a dim ring of light; lightning strikes it, it shines out and she opens in it, crimson
// mist gathering round her, until the ring closes on her. Pieces of cut-ins/malbriva.png (ui/signature_malbriva.cpp).
// Plagrixva: a shape under turning smog throws its wings open, rears and screams: the beak opens, its chest fills with
// golden light and the red runs out along the wings, until the smog comes down on it. Pieces of cut-ins/plagrixva.png
// (ui/signature_plagrixva.cpp).
// Belial: the last light on a knight goes out; red swells up behind him, black smoke climbs over him and tendrils
// reach round him, he drives his sword down and all of it breaks open in red, until the dark closes. Pieces of
// cut-ins/belial.png (ui/signature_belial.cpp).
// Astaroth: the moon lights up behind a dead tree and crows circle her; she draws her dress forward, turns her head and
// looks at us, and the moon beats once: its light goes over her, she smirks, and every bird leaves. Pieces of
// cut-ins/astaroth.png (ui/signature_astaroth.cpp).
//
// Poltiquette, Accursed Lord: his cloak held shut flies open on all he has taken, he plants his foot,
// raises his glass and his eyes catch the light. Pieces of cut-ins/accursed.png, bent as meshes
// (ui/signature_accursed.cpp).
#include "imgui.h"
#include <cstdint>
#include <string>
#include <vector>

namespace kaidan::signature_fx {

// Something a card does that can play its cut-in.
struct Moment {
    enum Kind : uint8_t { Card, Effect, Summon };      // the Spell or Trap itself is activated; an effect of it is; it is Summoned
    uint32_t code = 0;
    Kind     kind = Effect;
    uint8_t  from = 0;                                 // where it is, or is Summoned from: LOCATION_*
    uint8_t  line = 0;                                 // the effect's number in the script: e1 = 1 (0 = not known)
    uint32_t summon = 0;                               // SUMMON_TYPE_*
};

// Find the files that say which card has which cut-in, and read them if any was
// added, changed or removed since. At start-up and as each duel starts.
void LoadRules();
// Every card that has a cut-in which can play here: the game can draw it and its picture is there.
// `repo`: the folder of the repository that says so, empty = the player's own cut-ins folder.
struct Listed { uint32_t code = 0; std::string cutin, repo; };
std::vector<Listed> AllListed();
// The cut-in this plays, or 0. Below, `which` is that number.
int For(const Moment& m);
// The cut-in of this name, or 0.
int Named(const char* name);
const char* NameOf(int which);
// Its picture's name, "cut-ins/geas", and the file that is: in the player's own cut-ins folder or a
// repository's that is turned on. Empty = nobody has it. Any thread.
const char* Picture(int which);
std::string PictureFile(const std::string& name);
// How long it runs, in seconds.
float Duration(int which);

// Ask for the picture and compile the shaders, so the activation does not wait
// for either. Cheap to call again.
void Warm(int which);
// The same for every cut-in this card has.
void WarmFor(uint32_t code);
// Loaded and compiled: 1 ready, 0 not yet, -1 it cannot play here.
int Ready(int which);

// Queue it at `t` seconds into `dl`, centred on the board (screen pixels).
// `top_down`: the board is seen from straight above, so its light lies round.
void Draw(int which, ImDrawList* dl, float t, float board_x, float board_y, bool top_down);

// How far it darkens the duel this frame, 0 to 1, for what is drawn above it.
float Veil();

// ── Field Spells that live on the duel mat ──────────────────────────────────
// Instead of its still artwork, a Field Spell can have a scene that moves on the mat ("mat = ..." in the .cfg). When
// the cut-in of the same name plays while it lies there, the scene itself comes up off the table and goes back down.
// The scene is drawn over the mat dimmed, and the mat's own picture is laid over it once more as light: the same look
// as the still artworks have, whatever lies over what in the scene.
struct Mat {
    float x = 0, y = 0, w = 0, h = 0;                  // the mat's picture on the screen
    float warp[9] = {};                                // 3D: the nine numbers that lay the flat mat into it
    bool  deep = false;                                // false: seen from above, and `warp` is not used
    float light = 0.7f;                                // how strongly the scene shows
    float (*seen)(float nx, float ny) = nullptr;       // how much of it is there, at a point of the mat (0..1 across and down)
    ImVec2 at(float nx, float ny) const {
        if (!deep) return { x + nx * w, y + ny * h };
        const float k = warp[6] * nx + warp[7] * ny + warp[8], d = k != 0.0f ? 1.0f / k : 0.0f;
        return { x + (warp[0] * nx + warp[1] * ny + warp[2]) * d * w, y + (warp[3] * nx + warp[4] * ny + warp[5]) * d * h };
    }
};
// The scene this card has on the mat, or 0.
int MatFor(uint32_t code);
bool HasMat(int which);
// Draw it there, once a frame. `cloth`: the mat's own picture, which fills x, y, w, h.
void OnMat(int which, ImDrawList* dl, const Mat& mat, ImTextureID cloth, float dt);
// Where the mat is this frame, with or without a scene on it.
void SetMat(const Mat& mat);
// Its cut-in is the scene coming up off the mat.
bool Rises(int which);
// `t` seconds into its coming up; how long that takes.
void Rise(int which, ImDrawList* dl, float t, float board_x, float board_y);
float RiseDuration(int which);

// Give the pictures back (leaving a duel).
void Release();
// Free the GPU objects. Call while the renderer is still up.
void Shutdown();

} // namespace kaidan::signature_fx
