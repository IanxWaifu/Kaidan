// Written with cut-ins/hotaru.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pHand, pAll, pBust, pFire, pPetal0, pPetal1, pSmoke0, pSmoke1, pRound, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1603.0f;
constexpr float kPart[kParts][7] = {
    { 1683.0f, 806.0f, 110.0f, 104.0f, 1581.0f, 1559.0f, 1.00000f },  // Hand
    { 0.0f, 0.0f, 2020.0f, 803.0f, -300.0f, 1068.0f, 1.36040f },  // All
    { 488.0f, 806.0f, 535.0f, 679.0f, 996.0f, 723.0f, 1.06355f },  // Bust
    { 0.0f, 806.0f, 485.0f, 794.0f, 0.0f, 0.0f, 1.00000f },  // Fire
    { 1796.0f, 806.0f, 66.0f, 46.0f, 18.0f, 7.0f, 1.00000f },  // Petal0
    { 1865.0f, 806.0f, 49.0f, 45.0f, 0.0f, 10.0f, 1.00000f },  // Petal1
    { 1026.0f, 806.0f, 260.0f, 260.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1289.0f, 806.0f, 260.0f, 260.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 1552.0f, 806.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
};
