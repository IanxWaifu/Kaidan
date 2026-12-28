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
