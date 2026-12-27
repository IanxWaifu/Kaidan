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
// Poltiquette, Accursed Lord: his cloak held shut flies open on all he has taken, he plants his foot,
// raises his glass and his eyes catch the light. Pieces of cut-ins/accursed.png, bent as meshes
// (ui/signature_accursed.cpp).
#include <cstdint>
#include <string>

struct ImDrawList;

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
// The cut-in this plays, or 0. Below, `which` is that number.
int For(const Moment& m);
// The cut-in of this name, or 0.
int Named(const char* name);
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

// Give the pictures back (leaving a duel).
void Release();
// Free the GPU objects. Call while the renderer is still up.
void Shutdown();

} // namespace kaidan::signature_fx
