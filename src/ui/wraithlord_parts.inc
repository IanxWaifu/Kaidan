// Written with cut-ins/wraithlord.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pBody, pShroud0, pShroud1, pShroud2, pArmL, pArmR, pCloud0, pCloud1, pCloud2, pVeil, pMist0, pMist1, pMist2, pRound, pRingL, pSmoke0, pSmoke1, pSideL, pRing, pSide, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 2005.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 864.0f, 1325.0f, 63.0f, 59.0f, 1.05324f },  // Body
    { 867.0f, 0.0f, 420.0f, 620.0f, 0.0f, 0.0f, 1.00000f },  // Shroud0
    { 1290.0f, 0.0f, 420.0f, 620.0f, 0.0f, 0.0f, 1.00000f },  // Shroud1
    { 867.0f, 623.0f, 420.0f, 620.0f, 0.0f, 0.0f, 1.00000f },  // Shroud2
    { 1290.0f, 623.0f, 662.0f, 413.0f, -230.0f, 461.0f, 1.08761f },  // ArmL
    { 1290.0f, 1039.0f, 621.0f, 404.0f, 609.0f, 43.0f, 1.05314f },  // ArmR
    { 867.0f, 1246.0f, 380.0f, 290.0f, 0.0f, 0.0f, 1.00000f },  // Cloud0
    { 0.0f, 1328.0f, 380.0f, 290.0f, 0.0f, 0.0f, 1.00000f },  // Cloud1
    { 383.0f, 1328.0f, 380.0f, 290.0f, 0.0f, 0.0f, 1.00000f },  // Cloud2
    { 766.0f, 1539.0f, 900.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Veil
    { 0.0f, 1621.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 423.0f, 1772.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 846.0f, 1772.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1914.0f, 1039.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1669.0f, 1446.0f, 212.0f, 124.0f, -106.0f, -62.0f, 1.00000f },  // RingL
    { 1914.0f, 1170.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1914.0f, 1283.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 1669.0f, 1573.0f, 216.0f, 74.0f, -108.0f, -37.0f, 1.00000f },  // SideL
    { 1914.0f, 1396.0f, 89.0f, 52.0f, -106.0f, -62.0f, 2.38202f },  // Ring
    { 1888.0f, 1451.0f, 91.0f, 31.0f, -108.0f, -37.0f, 2.37363f },  // Side
};
