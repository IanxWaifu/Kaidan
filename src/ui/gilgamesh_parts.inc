// Written with cut-ins/gilgamesh.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pBody, pCloak, pShafts, pHalo, pRays, pTail, pWingr, pFore, pMist0, pMist1, pMist2, pWingl, pRound, pSmoke0, pSmoke1, pDove, pStreamline, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1459.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 813.0f, 1239.0f, 1202.0f, 0.0f, 1.42804f },  // Body
    { 816.0f, 0.0f, 850.0f, 695.0f, 88.0f, 5.0f, 1.66706f },  // Cloak
    { 816.0f, 698.0f, 440.0f, 460.0f, 0.0f, 0.0f, 1.00000f },  // Shafts
    { 1669.0f, 0.0f, 275.0f, 346.0f, 1077.0f, -83.0f, 5.00727f },  // Halo
    { 1669.0f, 349.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1259.0f, 698.0f, 432.0f, 292.0f, 839.0f, 1185.0f, 2.00231f },  // Tail
    { 1694.0f, 652.0f, 139.0f, 282.0f, -9.0f, -334.0f, 1.25180f },  // Wingr
    { 1694.0f, 937.0f, 238.0f, 265.0f, 2049.0f, 584.0f, 1.18908f },  // Fore
    { 1259.0f, 993.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 816.0f, 1161.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1239.0f, 1226.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1935.0f, 652.0f, 97.0f, 215.0f, -94.0f, -251.0f, 1.24742f },  // Wingl
    { 1682.0f, 1205.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1935.0f, 870.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1935.0f, 983.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 1813.0f, 1205.0f, 168.0f, 79.0f, -62.0f, -12.0f, 1.25000f },  // Dove
    { 0.0f, 1242.0f, 64.0f, 12.0f, 0.0f, 0.0f, 1.00000f },  // Streamline
};
