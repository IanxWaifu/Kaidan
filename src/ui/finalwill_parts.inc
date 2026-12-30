// Written with cut-ins/finalwill.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pFigure, pStaff, pRays, pHalo, pMist0, pMist1, pMist2, pStreambeam, pRound, pSmoke0, pSmoke1, pStreamscript, pStreamtrail, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1318.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 996.0f, 1315.0f, 40.0f, 13.333333333333334f, 0.66667f },  // Figure
    { 999.0f, 0.0f, 331.0f, 984.0f, 620.6666666666666f, 50.666666666666664f, 0.66667f },  // Staff
    { 1333.0f, 0.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1636.0f, 0.0f, 245.0f, 274.0f, -34.0f, -24.0f, 3.33878f },  // Halo
    { 1333.0f, 303.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 1333.0f, 536.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1333.0f, 769.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 999.0f, 1002.0f, 512.0f, 192.0f, 0.0f, 0.0f, 1.00000f },  // Streambeam
    { 1884.0f, 0.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1884.0f, 131.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1884.0f, 244.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 999.0f, 1197.0f, 1024.0f, 72.0f, 0.0f, 0.0f, 1.00000f },  // Streamscript
    { 999.0f, 1272.0f, 64.0f, 12.0f, 0.0f, 0.0f, 1.00000f },  // Streamtrail
};
