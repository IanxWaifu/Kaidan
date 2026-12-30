// Written with cut-ins/armanent.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pSword, pRays, pMist0, pMist1, pMist2, pStream, pSilk, pLining, pRound, pSmoke0, pSmoke1, pRunes, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1206.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 383.0f, 1203.0f, 453.0f, 18.0f, 1.61097f },  // Sword
    { 386.0f, 0.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 689.0f, 0.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 1112.0f, 0.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1535.0f, 0.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 689.0f, 233.0f, 832.0f, 180.0f, 0.0f, 0.0f, 1.00000f },  // Stream
    { 386.0f, 416.0f, 832.0f, 168.0f, 0.0f, 0.0f, 1.00000f },  // Silk
    { 386.0f, 587.0f, 832.0f, 168.0f, 0.0f, 0.0f, 1.00000f },  // Lining
    { 1524.0f, 233.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1655.0f, 233.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1768.0f, 233.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 1524.0f, 364.0f, 512.0f, 40.0f, 0.0f, 0.0f, 1.00000f },  // Runes
};
