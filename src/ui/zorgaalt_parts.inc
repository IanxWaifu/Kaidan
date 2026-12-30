// Written with cut-ins/zorgaalt.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pStaff, pBody, pThrone, pCross, pCloud0, pCloud1, pCloud2, pVeil, pMist0, pMist1, pMist2, pArm, pRound, pStream, pSmoke0, pSmoke1, pFoot, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1460.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 345.0f, 1382.0f, 160.0f, 2.0f, 1.13623f },  // Staff
    { 348.0f, 0.0f, 459.0f, 989.0f, 162.0f, 448.0f, 1.13725f },  // Body
    { 810.0f, 0.0f, 357.0f, 799.0f, 256.0f, 288.0f, 1.24930f },  // Throne
    { 1170.0f, 0.0f, 285.0f, 370.0f, 196.0f, 14.0f, 1.24912f },  // Cross
    { 1458.0f, 0.0f, 380.0f, 290.0f, 0.0f, 0.0f, 1.00000f },  // Cloud0
    { 1458.0f, 293.0f, 380.0f, 290.0f, 0.0f, 0.0f, 1.00000f },  // Cloud1
    { 1170.0f, 586.0f, 380.0f, 290.0f, 0.0f, 0.0f, 1.00000f },  // Cloud2
    { 810.0f, 879.0f, 900.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Veil
    { 348.0f, 992.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 771.0f, 1112.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1194.0f, 1112.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1841.0f, 0.0f, 92.0f, 184.0f, 237.0f, 786.0f, 1.17391f },  // Arm
    { 1841.0f, 187.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 348.0f, 1345.0f, 900.0f, 112.0f, 0.0f, 0.0f, 1.00000f },  // Stream
    { 1841.0f, 318.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1841.0f, 431.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 1841.0f, 544.0f, 184.0f, 109.0f, 162.0f, 1267.0f, 1.25000f },  // Foot
};
