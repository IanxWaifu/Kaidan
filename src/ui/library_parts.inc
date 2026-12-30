// Written with cut-ins/library.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pFloor, pInlay, pGlobe, pOrb, pShelf, pDome, pRays, pMist0, pMist1, pMist2, pFlame, pCandle, pRound, pSmoke0, pSmoke1, pDesk, pBronze, pSilver, pTrail, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1293.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 660.0f, 660.0f, -330.0f, -330.0f, 1.00000f },  // Floor
    { 663.0f, 0.0f, 660.0f, 660.0f, -330.0f, -330.0f, 1.00000f },  // Inlay
    { 1326.0f, 0.0f, 469.0f, 469.0f, -234.5f, -234.5f, 1.00000f },  // Globe
    { 1326.0f, 472.0f, 448.0f, 448.0f, -224.0f, -224.0f, 1.00000f },  // Orb
    { 0.0f, 663.0f, 300.0f, 400.0f, -150.0f, -200.0f, 1.00000f },  // Shelf
    { 303.0f, 663.0f, 868.0f, 347.0f, -434.0f, -173.5f, 1.00000f },  // Dome
    { 1174.0f, 923.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1477.0f, 923.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 303.0f, 1013.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 726.0f, 1013.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1900.0f, 0.0f, 80.0f, 160.0f, -40.0f, -80.0f, 1.00000f },  // Flame
    { 1900.0f, 163.0f, 64.0f, 150.0f, -32.0f, -75.0f, 1.00000f },  // Candle
    { 1900.0f, 316.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1900.0f, 447.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1900.0f, 560.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 1149.0f, 1226.0f, 768.0f, 64.0f, 0.0f, 0.0f, 1.00000f },  // Desk
    { 0.0f, 1246.0f, 512.0f, 34.0f, 0.0f, 0.0f, 1.00000f },  // Bronze
    { 515.0f, 1246.0f, 512.0f, 30.0f, 0.0f, 0.0f, 1.00000f },  // Silver
    { 1920.0f, 673.0f, 64.0f, 16.0f, 0.0f, 0.0f, 1.00000f },  // Trail
};
