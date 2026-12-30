// Written with cut-ins/plagrixva2.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pBody, pWingR, pWingL, pShafts, pLegH, pLegM, pRays, pGlowR, pMist0, pMist1, pMist2, pGlowN, pGold, pGlowL, pLegL, pBatR, pTail, pBatL, pFeather0, pFeather1, pJaw, pRound, pSmoke0, pSmoke1, pStreak0, pStreak1, pBeam, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1524.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 652.0f, 968.0f, 542.0f, 340.0f, 1.35123f },  // Body
    { 655.0f, 0.0f, 644.0f, 717.0f, 974.0f, -53.0f, 1.56366f },  // WingR
    { 1302.0f, 0.0f, 442.0f, 673.0f, 108.0f, -43.0f, 1.56109f },  // WingL
    { 1302.0f, 676.0f, 440.0f, 460.0f, 0.0f, 0.0f, 1.00000f },  // Shafts
    { 1747.0f, 0.0f, 172.0f, 374.0f, 1192.0f, 1555.0f, 1.00000f },  // LegH
    { 1747.0f, 377.0f, 192.0f, 336.0f, 880.0f, 1427.0f, 1.00000f },  // LegM
    { 1745.0f, 716.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 655.0f, 720.0f, 152.0f, 239.0f, 1151.0f, 361.0f, 2.50658f },  // GlowR
    { 810.0f, 720.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 810.0f, 953.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 0.0f, 971.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 423.0f, 971.0f, 153.0f, 218.0f, 741.0f, 614.0f, 2.00000f },  // GlowN
    { 579.0f, 971.0f, 202.0f, 198.0f, 686.0f, 996.0f, 2.00000f },  // Gold
    { 1745.0f, 1019.0f, 112.0f, 196.0f, 365.0f, 456.0f, 2.50000f },  // GlowL
    { 1233.0f, 1139.0f, 238.0f, 181.0f, 666.0f, 1449.0f, 1.00000f },  // LegL
    { 579.0f, 1186.0f, 584.0f, 179.0f, 1074.0f, 809.0f, 1.72432f },  // BatR
    { 0.0f, 1204.0f, 409.0f, 175.0f, 1115.0f, 1104.0f, 1.56235f },  // Tail
    { 1474.0f, 1218.0f, 328.0f, 154.0f, 239.0f, 958.0f, 1.61280f },  // BatL
    { 1860.0f, 1019.0f, 41.0f, 145.0f, 17.0f, 19.0f, 4.00000f },  // Feather0
    { 1904.0f, 1019.0f, 42.0f, 145.0f, 65.0f, 19.0f, 4.04762f },  // Feather1
    { 1166.0f, 1323.0f, 251.0f, 137.0f, 1064.0f, 643.0f, 1.05179f },  // Jaw
    { 1860.0f, 1167.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 423.0f, 1192.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1805.0f, 1298.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 412.0f, 1368.0f, 560.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Streak0
    { 1420.0f, 1411.0f, 560.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Streak1
    { 1991.0f, 1019.0f, 12.0f, 96.0f, 0.0f, 0.0f, 1.00000f },  // Beam
};
