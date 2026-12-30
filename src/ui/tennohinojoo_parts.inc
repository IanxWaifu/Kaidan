// Written with cut-ins/tennohinojoo.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pArm, pMain, pBlade, pWhite, pFly, pDisc, pRays, pVeil0, pVeil1, pCloud0, pMist0, pMist1, pMist2, pSilk0, pSilk1, pCloud1, pLock0, pCorona, pLock1, pRound, pStar, pWave, pSmoke0, pSmoke1, pStream, pRibbon, pPetal, pWisp, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 2645.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 546.0f, 1476.0f, 764.0f, -39.0f, 1.08791f },  // Arm
    { 549.0f, 0.0f, 888.0f, 1446.0f, 7.0f, 0.0f, 1.42905f },  // Main
    { 1440.0f, 0.0f, 322.0f, 832.0f, 771.0f, 38.0f, 1.81988f },  // Blade
    { 1765.0f, 0.0f, 235.0f, 627.0f, 785.0f, 49.0f, 2.38298f },  // White
    { 549.0f, 1449.0f, 688.0f, 539.0f, 111.0f, 2.0f, 1.66715f },  // Fly
    { 1440.0f, 835.0f, 521.0f, 521.0f, 0.0f, 0.0f, 1.19002f },  // Disc
    { 1440.0f, 1359.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1743.0f, 1359.0f, 182.0f, 275.0f, 0.0f, 0.0f, 1.81319f },  // Veil0
    { 1240.0f, 1449.0f, 182.0f, 275.0f, 0.0f, 0.0f, 1.81319f },  // Veil1
    { 0.0f, 1479.0f, 210.0f, 255.0f, 0.0f, 0.0f, 2.00000f },  // Cloud0
    { 1425.0f, 1662.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 0.0f, 1737.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1240.0f, 1895.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 0.0f, 1991.0f, 790.0f, 210.0f, 0.0f, 0.0f, 1.18987f },  // Silk0
    { 793.0f, 2128.0f, 790.0f, 210.0f, 0.0f, 0.0f, 1.18987f },  // Silk1
    { 1848.0f, 1637.0f, 190.0f, 205.0f, 0.0f, 0.0f, 2.00000f },  // Cloud1
    { 0.0f, 2204.0f, 779.0f, 142.0f, 0.0f, 0.0f, 1.05263f },  // Lock0
    { 782.0f, 2341.0f, 810.0f, 135.0f, 0.0f, 0.0f, 1.11111f },  // Corona
    { 0.0f, 2349.0f, 779.0f, 133.0f, 0.0f, 0.0f, 1.05263f },  // Lock1
    { 1848.0f, 1845.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1663.0f, 1895.0f, 120.0f, 120.0f, 0.0f, 0.0f, 1.25000f },  // Star
    { 782.0f, 2479.0f, 810.0f, 117.0f, 0.0f, 0.0f, 1.11111f },  // Wave
    { 1786.0f, 1976.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1899.0f, 1976.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 0.0f, 2485.0f, 495.0f, 82.0f, 0.0f, 0.0f, 1.81818f },  // Stream
    { 0.0f, 2570.0f, 684.0f, 72.0f, 0.0f, 0.0f, 1.11111f },  // Ribbon
    { 1663.0f, 2018.0f, 56.0f, 56.0f, 0.0f, 0.0f, 1.25000f },  // Petal
    { 687.0f, 2599.0f, 574.0f, 31.0f, 0.0f, 0.0f, 1.42857f },  // Wisp
};
