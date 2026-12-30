// Written with cut-ins/verdantine.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pTorso, pWheel, pArm, pSkirt, pWingL, pHand, pWingR, pVile1, pVile0, pRays, pArmR, pHandR, pMist0, pMist1, pMist2, pBig, pBigDead, pEye, pRound, pFly, pFlyDead, pSmoke0, pSmoke1, pBigSoft, pBigSoftDead, pOrb, pFlySoft, pFlySoftDead, pShaft, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1993.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 600.0f, 764.0f, 472.0f, -53.0f, 1.19000f },  // Torso
    { 603.0f, 0.0f, 596.0f, 754.0f, 1106.0f, 100.0f, 1.38926f },  // Wheel
    { 1202.0f, 0.0f, 626.0f, 688.0f, 203.0f, 435.0f, 1.38978f },  // Arm
    { 603.0f, 757.0f, 872.0f, 594.0f, 213.0f, 811.0f, 1.78670f },  // Skirt
    { 1478.0f, 691.0f, 451.0f, 556.0f, 43.0f, -123.0f, 1.56319f },  // WingL
    { 0.0f, 767.0f, 258.0f, 472.0f, 700.0f, 811.0f, 1.34884f },  // Hand
    { 261.0f, 767.0f, 321.0f, 453.0f, 1001.0f, -105.0f, 1.51713f },  // WingR
    { 0.0f, 1242.0f, 422.0f, 422.0f, -240.0f, -240.0f, 1.13744f },  // Vile1
    { 1478.0f, 1250.0f, 479.0f, 408.0f, -272.0f, -232.0f, 1.13570f },  // Vile0
    { 425.0f, 1354.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 728.0f, 1354.0f, 377.0f, 239.0f, 1039.0f, 294.0f, 1.61273f },  // ArmR
    { 1108.0f, 1354.0f, 152.0f, 237.0f, 1540.0f, 41.0f, 1.42763f },  // HandR
    { 728.0f, 1596.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 1151.0f, 1661.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1574.0f, 1661.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 425.0f, 1657.0f, 223.0f, 223.0f, -167.0f, -197.0f, 1.25112f },  // Big
    { 0.0f, 1667.0f, 216.0f, 219.0f, -162.0f, -195.0f, 1.25000f },  // BigDead
    { 219.0f, 1667.0f, 145.0f, 145.0f, 590.0f, 1162.0f, 1.00000f },  // Eye
    { 219.0f, 1815.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 651.0f, 1829.0f, 124.0f, 126.0f, -55.0f, -52.0f, 0.87097f },  // Fly
    { 778.0f, 1829.0f, 116.0f, 117.0f, -52.0f, -46.0f, 0.87069f },  // FlyDead
    { 897.0f, 1829.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1010.0f, 1829.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 350.0f, 1883.0f, 106.0f, 107.0f, -175.0f, -206.0f, 2.78302f },  // BigSoft
    { 459.0f, 1883.0f, 106.0f, 107.0f, -175.0f, -206.0f, 2.78302f },  // BigSoftDead
    { 0.0f, 1889.0f, 87.0f, 87.0f, -43.0f, -43.0f, 1.00000f },  // Orb
    { 568.0f, 1883.0f, 64.0f, 65.0f, -60.0f, -57.0f, 1.82812f },  // FlySoft
    { 90.0f, 1889.0f, 64.0f, 65.0f, -60.0f, -57.0f, 1.82812f },  // FlySoftDead
    { 1123.0f, 1894.0f, 270.0f, 29.0f, 0.0f, 0.0f, 1.00000f },  // Shaft
};
