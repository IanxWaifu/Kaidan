// Written with cut-ins/angramalog.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pChain, pLow, pMane, pStaff, pGemV, pGemG, pGemO, pBandL, pLegL, pLegR, pArmR, pCore, pFront, pHead, pOrbDark, pOrbWater, pOrbWind, pOrbLight, pOrbEarth, pOrbFire, pHole, pSmoke0, pSmoke1, pFlameW0, pFlameF0, pFlameW1, pFlameF1, pStreamW, pStreamG, pShard, pRound, pStar, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 2754.0f;
constexpr float kPart[kParts][7] = {
    { 1628.0f, 0.0f, 204.0f, 651.0f, 1632.0f, 1034.0f, 1.22059f },  // Chain
    { 328.0f, 0.0f, 1236.0f, 728.0f, 5.0f, 829.0f, 1.42799f },  // Low
    { 0.0f, 1456.0f, 761.0f, 557.0f, 484.0f, 61.0f, 1.16294f },  // Mane
    { 0.0f, 2016.0f, 723.0f, 502.0f, 1214.0f, 237.0f, 1.13693f },  // Staff
    { 1021.0f, 2623.0f, 101.0f, 76.0f, 1340.0f, 378.0f, 1.00000f },  // GemV
    { 150.0f, 2674.0f, 146.0f, 69.0f, 1234.0f, 466.0f, 1.00000f },  // GemG
    { 0.0f, 2674.0f, 147.0f, 75.0f, 1253.0f, 567.0f, 1.00000f },  // GemO
    { 1628.0f, 654.0f, 297.0f, 498.0f, 256.0f, 457.0f, 1.21886f },  // BandL
    { 1835.0f, 0.0f, 178.0f, 535.0f, 1090.0f, 1353.0f, 1.21910f },  // LegL
    { 0.0f, 0.0f, 325.0f, 934.0f, 1108.0f, 948.0f, 1.21846f },  // LegR
    { 905.0f, 1454.0f, 487.0f, 612.0f, 413.0f, 581.0f, 1.08624f },  // ArmR
    { 328.0f, 731.0f, 574.0f, 722.0f, 810.0f, 512.0f, 1.08711f },  // Core
    { 1522.0f, 2474.0f, 294.0f, 202.0f, 1074.0f, 1399.0f, 1.21769f },  // Front
    { 1395.0f, 1454.0f, 604.0f, 435.0f, 552.0f, 224.0f, 1.00000f },  // Head
    { 1395.0f, 1892.0f, 288.0f, 288.0f, 0.0f, 0.0f, 0.57639f },  // OrbDark
    { 1686.0f, 1892.0f, 288.0f, 288.0f, 0.0f, 0.0f, 2.22222f },  // OrbWater
    { 726.0f, 2069.0f, 288.0f, 288.0f, 0.0f, 0.0f, 1.02778f },  // OrbWind
    { 1017.0f, 2069.0f, 288.0f, 288.0f, 0.0f, 0.0f, 1.18750f },  // OrbLight
    { 1308.0f, 2183.0f, 288.0f, 288.0f, 0.0f, 0.0f, 1.18750f },  // OrbEarth
    { 1599.0f, 2183.0f, 288.0f, 288.0f, 0.0f, 0.0f, 3.29861f },  // OrbFire
    { 905.0f, 731.0f, 720.0f, 720.0f, 0.0f, 0.0f, 1.66667f },  // Hole
    { 726.0f, 2360.0f, 260.0f, 260.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 989.0f, 2360.0f, 260.0f, 260.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 1890.0f, 2183.0f, 132.0f, 260.0f, 0.0f, 0.0f, 1.00000f },  // FlameW0
    { 1890.0f, 2446.0f, 132.0f, 260.0f, 0.0f, 0.0f, 1.00000f },  // FlameF0
    { 1252.0f, 2474.0f, 132.0f, 260.0f, 0.0f, 0.0f, 1.00000f },  // FlameW1
    { 1387.0f, 2474.0f, 132.0f, 260.0f, 0.0f, 0.0f, 1.00000f },  // FlameF1
    { 0.0f, 2521.0f, 336.0f, 150.0f, 0.0f, 0.0f, 1.00000f },  // StreamW
    { 339.0f, 2521.0f, 336.0f, 150.0f, 0.0f, 0.0f, 1.00000f },  // StreamG
    { 922.0f, 2623.0f, 96.0f, 96.0f, 0.0f, 0.0f, 1.00000f },  // Shard
    { 678.0f, 2623.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 809.0f, 2623.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Star
};
