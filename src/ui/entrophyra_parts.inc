// Written with cut-ins/entrophyra.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pHer, pMace, pClaw, pHairR, pHairL, pHalo, pWolf, pChain, pRays, pMist0, pMist1, pMist2, pHairO, pRound, pSmoke0, pSmoke1, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1508.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 635.0f, 1181.0f, 290.0f, 77.0f, 1.25039f },  // Her
    { 638.0f, 0.0f, 472.0f, 668.0f, 770.0f, 721.0f, 1.05297f },  // Mace
    { 1113.0f, 0.0f, 357.0f, 533.0f, 59.0f, 537.0f, 1.31653f },  // Claw
    { 1473.0f, 0.0f, 277.0f, 517.0f, 711.0f, 403.0f, 1.78700f },  // HairR
    { 1753.0f, 0.0f, 183.0f, 449.0f, 322.0f, 483.0f, 1.78142f },  // HairL
    { 1113.0f, 536.0f, 632.0f, 440.0f, 177.0f, 51.0f, 1.51424f },  // Halo
    { 638.0f, 979.0f, 595.0f, 432.0f, 321.0f, 1103.0f, 1.31597f },  // Wolf
    { 1753.0f, 452.0f, 262.0f, 432.0f, 223.0f, 670.0f, 1.31679f },  // Chain
    { 1236.0f, 979.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1539.0f, 979.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 0.0f, 1184.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1539.0f, 1212.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 423.0f, 1184.0f, 101.0f, 226.0f, 115.0f, 798.0f, 1.79208f },  // HairO
    { 1236.0f, 1282.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1367.0f, 1282.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1367.0f, 1395.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
};
