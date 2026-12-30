// Written with cut-ins/conduit.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pBody, pLeft, pTop, pRays, pRight, pMist0, pMist1, pMist2, pRound, pSmoke0, pSmoke1, pRunes, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1077.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 704.0f, 1074.0f, 314.0f, 211.0f, 1.35227f },  // Body
    { 707.0f, 0.0f, 210.0f, 680.0f, 26.0f, 331.0f, 1.60952f },  // Left
    { 920.0f, 0.0f, 601.0f, 403.0f, 758.0f, 54.0f, 1.51581f },  // Top
    { 1524.0f, 0.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1524.0f, 303.0f, 299.0f, 278.0f, 943.0f, 402.0f, 1.61204f },  // Right
    { 920.0f, 406.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 1343.0f, 584.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 920.0f, 639.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1827.0f, 0.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1827.0f, 131.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1827.0f, 244.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 1343.0f, 817.0f, 512.0f, 40.0f, 0.0f, 0.0f, 1.00000f },  // Runes
};
