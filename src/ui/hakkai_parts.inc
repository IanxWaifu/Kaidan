// Written with cut-ins/hakkai.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pLord, pHead, pCoil, pCloud0, pRays, pCloud1, pJaw, pMist0, pMist1, pMist2, pRound, pSmoke0, pSmoke1, pBolt, pBolt2, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1379.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 795.0f, 942.0f, 643.0f, 299.0f, 1.38868f },  // Lord
    { 798.0f, 0.0f, 932.0f, 790.0f, 1504.0f, 695.0f, 1.19099f },  // Head
    { 798.0f, 793.0f, 752.0f, 350.0f, 0.0f, 0.0f, 1.42819f },  // Coil
    { 1733.0f, 0.0f, 312.0f, 324.0f, 0.0f, 0.0f, 1.66667f },  // Cloud0
    { 1733.0f, 327.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1553.0f, 793.0f, 375.0f, 240.0f, 0.0f, 0.0f, 2.00000f },  // Cloud1
    { 0.0f, 945.0f, 324.0f, 239.0f, 1620.0f, 1419.0f, 1.19136f },  // Jaw
    { 327.0f, 945.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 1553.0f, 1036.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 750.0f, 1146.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1173.0f, 1146.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1304.0f, 1146.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1417.0f, 1146.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 327.0f, 1178.0f, 420.0f, 64.0f, 0.0f, 0.0f, 1.00000f },  // Bolt
    { 0.0f, 1245.0f, 420.0f, 64.0f, 0.0f, 0.0f, 1.00000f },  // Bolt2
};
