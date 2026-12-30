// Written with cut-ins/temporis.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pClock, pRays, pCat, pMist0, pMist1, pMist2, pRound, pSmoke0, pSmoke1, pSpade, pMoon, pMoon2, pRail, pRod, pTrail, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1439.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 886.0f, 1436.0f, 223.0f, 284.0f, 1.42777f },  // Clock
    { 889.0f, 0.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1192.0f, 0.0f, 232.0f, 294.0f, 769.0f, 1641.0f, 1.42672f },  // Cat
    { 1427.0f, 0.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 1427.0f, 233.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 889.0f, 303.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1850.0f, 0.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1850.0f, 131.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1850.0f, 244.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 1312.0f, 466.0f, 215.0f, 108.0f, -10.0f, -64.0f, 1.11163f },  // Spade
    { 1850.0f, 357.0f, 96.0f, 96.0f, -48.0f, -48.0f, 1.00000f },  // Moon
    { 1949.0f, 357.0f, 96.0f, 96.0f, -48.0f, -48.0f, 1.00000f },  // Moon2
    { 889.0f, 577.0f, 768.0f, 64.0f, 0.0f, 0.0f, 1.00000f },  // Rail
    { 889.0f, 644.0f, 512.0f, 20.0f, 0.0f, 0.0f, 1.00000f },  // Rod
    { 1850.0f, 456.0f, 64.0f, 10.0f, 0.0f, 0.0f, 1.00000f },  // Trail
};
