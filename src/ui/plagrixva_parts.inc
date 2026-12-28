// Written with cut-ins/plagrixva.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pBody, pWingR, pWingL, pShafts, pRays, pGlowR, pMist0, pMist1, pMist2, pGlowN, pGold, pGlowL, pBatR, pTail, pFeather0, pFeather1, pBatL, pJaw, pRound, pSmoke0, pSmoke1, pStreak0, pStreak1, pBeam, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1485.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 648.0f, 1157.0f, 547.0f, 350.0f, 1.35185f },  // Body
    { 651.0f, 0.0f, 626.0f, 717.0f, 974.0f, -53.0f, 1.56230f },  // WingR
    { 1280.0f, 0.0f, 433.0f, 673.0f, 121.0f, -43.0f, 1.56351f },  // WingL
    { 1280.0f, 676.0f, 440.0f, 460.0f, 0.0f, 0.0f, 1.00000f },  // Shafts
    { 1723.0f, 0.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1723.0f, 303.0f, 152.0f, 239.0f, 1151.0f, 361.0f, 2.50658f },  // GlowR
    { 651.0f, 720.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 651.0f, 953.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1074.0f, 1139.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1878.0f, 303.0f, 153.0f, 218.0f, 741.0f, 614.0f, 2.00000f },  // GlowN
    { 1723.0f, 545.0f, 202.0f, 198.0f, 686.0f, 996.0f, 2.00000f },  // Gold
    { 1928.0f, 524.0f, 112.0f, 196.0f, 365.0f, 456.0f, 2.50000f },  // GlowL
    { 0.0f, 1160.0f, 584.0f, 179.0f, 1074.0f, 809.0f, 1.72432f },  // BatR
    { 1497.0f, 1139.0f, 409.0f, 175.0f, 1115.0f, 1104.0f, 1.56235f },  // Tail
    { 1928.0f, 723.0f, 41.0f, 145.0f, 17.0f, 19.0f, 4.00000f },  // Feather0
    { 1972.0f, 723.0f, 42.0f, 145.0f, 65.0f, 19.0f, 4.04762f },  // Feather1
    { 587.0f, 1186.0f, 328.0f, 144.0f, 239.0f, 958.0f, 1.61280f },  // BatL
    { 1497.0f, 1317.0f, 251.0f, 137.0f, 1064.0f, 643.0f, 1.05179f },  // Jaw
    { 1909.0f, 871.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1909.0f, 1002.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1909.0f, 1115.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 0.0f, 1342.0f, 560.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Streak0
    { 563.0f, 1372.0f, 560.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Streak1
    { 2022.0f, 1002.0f, 12.0f, 96.0f, 0.0f, 0.0f, 1.00000f },  // Beam
};
