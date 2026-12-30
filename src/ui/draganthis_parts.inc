// Written with cut-ins/draganthis.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pWing, pFire, pTorso, pFeelA, pWhirl, pWingLit, pLegs, pFlame, pArmR, pLegL, pRimTorso, pBand, pFeelB, pArmL, pRimLegs, pMist0, pMist1, pMist2, pRimArmR, pHeatT, pRimLegL, pHeatR, pRimArmL, pHeatL, pTail, pRound, pRimTail, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1901.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 758.0f, 688.0f, -1381.0f, -991.0f, 1.92348f },  // Wing
    { 761.0f, 0.0f, 576.0f, 576.0f, 0.0f, 0.0f, 1.00000f },  // Fire
    { 1340.0f, 0.0f, 542.0f, 556.0f, 810.0f, 784.0f, 1.42989f },  // Torso
    { 1885.0f, 0.0f, 97.0f, 499.0f, 852.0f, 586.0f, 1.65979f },  // FeelA
    { 1340.0f, 559.0f, 448.0f, 448.0f, 0.0f, 0.0f, 1.25000f },  // Whirl
    { 761.0f, 579.0f, 481.0f, 437.0f, -1381.0f, -991.0f, 3.03119f },  // WingLit
    { 0.0f, 691.0f, 306.0f, 389.0f, 596.0f, 1287.0f, 1.61438f },  // Legs
    { 1245.0f, 1010.0f, 512.0f, 384.0f, 0.0f, 0.0f, 1.00000f },  // Flame
    { 309.0f, 691.0f, 320.0f, 376.0f, 959.0f, 1331.0f, 1.47188f },  // ArmR
    { 632.0f, 1019.0f, 469.0f, 332.0f, 70.0f, 1301.0f, 1.61407f },  // LegL
    { 309.0f, 1070.0f, 310.0f, 317.0f, 810.0f, 784.0f, 2.50000f },  // RimTorso
    { 622.0f, 1354.0f, 315.0f, 313.0f, 678.0f, 1208.0f, 1.66667f },  // Band
    { 0.0f, 1390.0f, 365.0f, 275.0f, 1052.0f, 986.0f, 1.66849f },  // FeelB
    { 940.0f, 1397.0f, 324.0f, 260.0f, 426.0f, 928.0f, 1.46914f },  // ArmL
    { 1791.0f, 559.0f, 198.0f, 251.0f, 596.0f, 1287.0f, 2.49495f },  // RimLegs
    { 1267.0f, 1397.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 1267.0f, 1630.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 0.0f, 1668.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1791.0f, 813.0f, 188.0f, 221.0f, 959.0f, 1332.0f, 2.50532f },  // RimArmR
    { 1760.0f, 1037.0f, 285.0f, 221.0f, 839.0f, 922.0f, 2.22105f },  // HeatT
    { 1690.0f, 1397.0f, 302.0f, 214.0f, 70.0f, 1301.0f, 2.50331f },  // RimLegL
    { 423.0f, 1390.0f, 196.0f, 201.0f, 983.0f, 1387.0f, 2.21939f },  // HeatR
    { 423.0f, 1594.0f, 190.0f, 153.0f, 426.0f, 928.0f, 2.49474f },  // RimArmL
    { 1690.0f, 1614.0f, 181.0f, 138.0f, 489.0f, 983.0f, 2.22099f },  // HeatL
    { 940.0f, 1660.0f, 281.0f, 136.0f, 44.0f, 1274.0f, 1.78648f },  // Tail
    { 1874.0f, 1614.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 616.0f, 1670.0f, 194.0f, 97.0f, 44.0f, 1274.0f, 2.49485f },  // RimTail
};
