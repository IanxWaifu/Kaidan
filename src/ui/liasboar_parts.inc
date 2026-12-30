// Written with cut-ins/liasboar.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pBody, pArmR, pCloud0, pCloud1, pCloud2, pVeil, pMist0, pMist1, pMist2, pArmL, pMaw, pRound, pStream, pSmoke0, pSmoke1, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1167.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 809.0f, 923.0f, 745.0f, 0.0f, 1.00000f },  // Body
    { 812.0f, 0.0f, 213.0f, 319.0f, 1394.0f, 89.0f, 1.00000f },  // ArmR
    { 1028.0f, 0.0f, 380.0f, 290.0f, 0.0f, 0.0f, 1.00000f },  // Cloud0
    { 1411.0f, 0.0f, 380.0f, 290.0f, 0.0f, 0.0f, 1.00000f },  // Cloud1
    { 1028.0f, 293.0f, 380.0f, 290.0f, 0.0f, 0.0f, 1.00000f },  // Cloud2
    { 812.0f, 586.0f, 900.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Veil
    { 812.0f, 819.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 1235.0f, 819.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 0.0f, 926.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1715.0f, 293.0f, 264.0f, 218.0f, 698.0f, 403.0f, 1.00000f },  // ArmL
    { 1715.0f, 514.0f, 98.0f, 137.0f, 1040.0f, 61.0f, 1.00000f },  // Maw
    { 1816.0f, 514.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 423.0f, 1052.0f, 900.0f, 112.0f, 0.0f, 0.0f, 1.00000f },  // Stream
    { 1816.0f, 645.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1929.0f, 645.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
};
