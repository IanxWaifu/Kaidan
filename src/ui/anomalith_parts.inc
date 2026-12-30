// Written with cut-ins/anomalith.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pHer, pHair, pBubble, pSpear, pRays, pVeil, pMist0, pMist1, pMist2, pRound, pSmoke0, pSmoke1, pSmall, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1542.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 765.0f, 1050.0f, 763.0f, 0.0f, 1.38954f },  // Her
    { 768.0f, 0.0f, 334.0f, 700.0f, 1477.0f, 98.0f, 1.61377f },  // Hair
    { 1105.0f, 0.0f, 465.0f, 499.0f, 39.0f, 132.0f, 1.08602f },  // Bubble
    { 0.0f, 1053.0f, 1365.0f, 486.0f, 24.0f, 59.0f, 1.61319f },  // Spear
    { 1573.0f, 0.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1573.0f, 303.0f, 302.0f, 290.0f, 878.0f, 561.0f, 1.66887f },  // Veil
    { 1368.0f, 596.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 1368.0f, 829.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1368.0f, 1062.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1878.0f, 0.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1878.0f, 131.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1878.0f, 244.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 1878.0f, 357.0f, 105.0f, 101.0f, 8.0f, 50.0f, 1.00000f },  // Small
};
