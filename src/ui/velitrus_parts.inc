// Written with cut-ins/velitrus.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pWingBack, pRowsL, pLow, pUp, pArmA, pArmB, pFin, pCresL, pLegL, pLegR, pSpike, pClothL, pRib2, pRib1, pHead, pArmC, pArmD, pTorso, pRowsR, pHorn, pFan, pOrbBlue, pOrbRed, pSmoke0, pSmoke1, pFlameR0, pFlameB0, pFlameR1, pFlameB1, pStreamR, pStreamB, pRound, pStar, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 2643.0f;
constexpr float kPart[kParts][7] = {
    { 291.0f, 2308.0f, 130.0f, 226.0f, 1544.0f, 874.0f, 1.25385f },  // WingBack
    { 544.0f, 1706.0f, 242.0f, 306.0f, 1428.0f, 980.0f, 1.24793f },  // RowsL
    { 456.0f, 0.0f, 872.0f, 631.0f, 275.0f, 713.0f, 1.47018f },  // Low
    { 0.0f, 1303.0f, 810.0f, 400.0f, 292.0f, 452.0f, 1.51605f },  // Up
    { 0.0f, 799.0f, 437.0f, 501.0f, 956.0f, 139.0f, 1.16247f },  // ArmA
    { 696.0f, 2322.0f, 391.0f, 198.0f, 288.0f, 565.0f, 1.08696f },  // ArmB
    { 1709.0f, 1981.0f, 213.0f, 302.0f, 788.0f, 2.0f, 1.24883f },  // Fin
    { 0.0f, 2309.0f, 131.0f, 182.0f, 503.0f, 311.0f, 1.25191f },  // CresL
    { 1331.0f, 594.0f, 346.0f, 580.0f, 637.0f, 924.0f, 1.25145f },  // LegL
    { 1331.0f, 0.0f, 457.0f, 591.0f, 771.0f, 809.0f, 1.24945f },  // LegR
    { 1090.0f, 2337.0f, 234.0f, 150.0f, 1010.0f, 1077.0f, 1.25214f },  // Spike
    { 1791.0f, 0.0f, 203.0f, 459.0f, 482.0f, 843.0f, 1.25123f },  // ClothL
    { 1152.0f, 2029.0f, 554.0f, 305.0f, 807.0f, 668.0f, 1.24910f },  // Rib2
    { 456.0f, 634.0f, 471.0f, 562.0f, 770.0f, 794.0f, 1.25053f },  // Rib1
    { 1541.0f, 1600.0f, 347.0f, 378.0f, 562.0f, 100.0f, 1.00000f },  // Head
    { 0.0f, 1706.0f, 541.0f, 336.0f, 836.0f, 457.0f, 1.11091f },  // ArmC
    { 0.0f, 2045.0f, 288.0f, 261.0f, 360.0f, 675.0f, 1.08681f },  // ArmD
    { 0.0f, 0.0f, 453.0f, 796.0f, 576.0f, 282.0f, 1.08609f },  // Torso
    { 813.0f, 1686.0f, 336.0f, 370.0f, 1300.0f, 807.0f, 1.25000f },  // RowsR
    { 1844.0f, 2286.0f, 163.0f, 232.0f, 1531.0f, 820.0f, 1.25153f },  // Horn
    { 930.0f, 1177.0f, 608.0f, 506.0f, 1192.0f, 1046.0f, 1.28125f },  // Fan
    { 1541.0f, 1177.0f, 420.0f, 420.0f, 0.0f, 0.0f, 2.61905f },  // OrbBlue
    { 1152.0f, 1686.0f, 340.0f, 340.0f, 0.0f, 0.0f, 2.52941f },  // OrbRed
    { 544.0f, 2015.0f, 260.0f, 260.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 807.0f, 2059.0f, 260.0f, 260.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 291.0f, 2045.0f, 132.0f, 260.0f, 0.0f, 0.0f, 1.00000f },  // FlameR0
    { 426.0f, 2278.0f, 132.0f, 260.0f, 0.0f, 0.0f, 1.00000f },  // FlameB0
    { 561.0f, 2278.0f, 132.0f, 260.0f, 0.0f, 0.0f, 1.00000f },  // FlameR1
    { 1709.0f, 2286.0f, 132.0f, 260.0f, 0.0f, 0.0f, 1.00000f },  // FlameB1
    { 1327.0f, 2337.0f, 336.0f, 150.0f, 0.0f, 0.0f, 1.00000f },  // StreamR
    { 1090.0f, 2490.0f, 336.0f, 150.0f, 0.0f, 0.0f, 1.00000f },  // StreamB
    { 134.0f, 2309.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 134.0f, 2440.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Star
};
