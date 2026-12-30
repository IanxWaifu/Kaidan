// Written with cut-ins/miasma.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pHer, pArmW, pHerRim, pBillow2, pWingL, pWingR, pBillow0, pBillow1, pArmRim, pRays, pFireL, pMist0, pMist1, pMist2, pFireR, pWispR, pRound, pTassel, pSmoke0, pSmoke1, pWispL, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1963.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 1050.0f, 1090.0f, 70.0f, 77.0f, 1.24952f },  // Her
    { 1053.0f, 0.0f, 339.0f, 828.0f, 884.0f, -220.0f, 1.25074f },  // ArmW
    { 1395.0f, 0.0f, 525.0f, 544.0f, 70.0f, 77.0f, 2.49905f },  // HerRim
    { 1395.0f, 547.0f, 480.0f, 480.0f, -240.0f, -240.0f, 1.00000f },  // Billow2
    { 1053.0f, 831.0f, 224.0f, 479.0f, 40.0f, 280.0f, 1.11161f },  // WingL
    { 1280.0f, 1030.0f, 338.0f, 464.0f, 975.0f, 470.0f, 1.25148f },  // WingR
    { 0.0f, 1093.0f, 544.0f, 464.0f, -272.0f, -232.0f, 1.00000f },  // Billow0
    { 547.0f, 1313.0f, 544.0f, 464.0f, -272.0f, -232.0f, 1.00000f },  // Billow1
    { 1621.0f, 1030.0f, 170.0f, 414.0f, 884.0f, -220.0f, 2.49412f },  // ArmRim
    { 1621.0f, 1447.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1924.0f, 0.0f, 93.0f, 245.0f, 529.0f, 770.0f, 1.00000f },  // FireL
    { 1094.0f, 1497.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 0.0f, 1560.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1094.0f, 1730.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1517.0f, 1750.0f, 122.0f, 201.0f, 927.0f, 753.0f, 1.10656f },  // FireR
    { 1642.0f, 1750.0f, 202.0f, 193.0f, 790.0f, 354.0f, 1.00000f },  // WispR
    { 1847.0f, 1750.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 423.0f, 1780.0f, 136.0f, 123.0f, 423.0f, 324.0f, 1.00000f },  // Tassel
    { 562.0f, 1780.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 675.0f, 1780.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 788.0f, 1780.0f, 197.0f, 100.0f, 399.0f, 419.0f, 1.00000f },  // WispL
};
