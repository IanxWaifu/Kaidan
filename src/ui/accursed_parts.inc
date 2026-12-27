// Written with cut-ins/accursed.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pCloak, pCloakL, pHairL, pHairR, pHead, pTorso, pSkirt, pArmR, pHand, pGHand, pGlass, pCuff, pCollar, pUpper, pFore, pLeg, pShin, pHeel, pLegR, pOut, pCutlery, pPlate1, pBookG, pBookB, pMaskR, pTumbler, pShard1, pPlate2, pScissors, pKnife, pBookO, pTumblerP, pShard2, pKnifeL, pMaskB, pIrisG, pIrisY, pIrisO, pIrisB, pSmoke0, pSmoke1, pFire0, pFire1, pRound, pStar, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 2012.0f;
constexpr float kPart[kParts][7] = {
    { 519.0f, 0.0f, 561.0f, 802.0f, 595.0f, 519.0f, 1.61319f },  // Cloak
    { 1651.0f, 0.0f, 387.0f, 502.0f, 0.0f, 559.0f, 1.81912f },  // CloakL
    { 1486.0f, 1283.0f, 211.0f, 286.0f, 240.0f, 376.0f, 1.27962f },  // HairL
    { 973.0f, 1640.0f, 321.0f, 197.0f, 793.0f, 381.0f, 1.28037f },  // HairR
    { 1486.0f, 779.0f, 516.0f, 501.0f, 427.0f, 34.0f, 1.00000f },  // Head
    { 1083.0f, 779.0f, 400.0f, 571.0f, 331.0f, 330.0f, 1.28250f },  // Torso
    { 519.0f, 805.0f, 454.0f, 330.0f, 114.0f, 711.0f, 1.66520f },  // Skirt
    { 909.0f, 1353.0f, 427.0f, 284.0f, 683.0f, 433.0f, 1.28337f },  // ArmR
    { 301.0f, 1753.0f, 149.0f, 153.0f, 1170.0f, 496.0f, 1.11409f },  // Hand
    { 114.0f, 1753.0f, 184.0f, 157.0f, 99.0f, 787.0f, 1.11413f },  // GHand
    { 1539.0f, 1572.0f, 149.0f, 203.0f, 102.0f, 623.0f, 1.00000f },  // Glass
    { 1387.0f, 1782.0f, 117.0f, 128.0f, 256.0f, 818.0f, 1.28205f },  // Cuff
    { 1700.0f, 1508.0f, 334.0f, 219.0f, 426.0f, 330.0f, 1.25150f },  // Collar
    { 114.0f, 1913.0f, 317.0f, 88.0f, 44.0f, 84.0f, 1.28391f },  // Upper
    { 1235.0f, 1917.0f, 253.0f, 82.0f, 50.0f, 248.0f, 1.28063f },  // Fore
    { 0.0f, 1507.0f, 780.0f, 243.0f, 0.0f, 8.0f, 1.28205f },  // Leg
    { 1700.0f, 1283.0f, 184.0f, 222.0f, 531.0f, 1381.0f, 1.28261f },  // Shin
    { 664.0f, 1900.0f, 94.0f, 101.0f, 665.0f, 1378.0f, 1.28723f },  // Heel
    { 0.0f, 0.0f, 516.0f, 898.0f, 619.0f, 1140.0f, 1.28101f },  // LegR
    { 1083.0f, 0.0f, 565.0f, 776.0f, 294.0f, 294.0f, 1.61239f },  // Out
    { 592.0f, 1753.0f, 172.0f, 144.0f, 656.0f, 824.0f, 1.28488f },  // Cutlery
    { 1691.0f, 1730.0f, 180.0f, 185.0f, 892.0f, 866.0f, 1.28333f },  // Plate1
    { 1339.0f, 1572.0f, 197.0f, 207.0f, 1129.0f, 856.0f, 1.27919f },  // BookG
    { 0.0f, 1753.0f, 111.0f, 163.0f, 772.0f, 1077.0f, 1.27928f },  // BookB
    { 767.0f, 1846.0f, 141.0f, 127.0f, 928.0f, 1130.0f, 1.28369f },  // MaskR
    { 1539.0f, 1778.0f, 94.0f, 136.0f, 1124.0f, 1138.0f, 1.28723f },  // Tumbler
    { 1297.0f, 1782.0f, 87.0f, 132.0f, 1316.0f, 1141.0f, 1.28736f },  // Shard1
    { 453.0f, 1753.0f, 136.0f, 152.0f, 845.0f, 1313.0f, 1.28676f },  // Plate2
    { 1874.0f, 1730.0f, 138.0f, 179.0f, 1058.0f, 1315.0f, 1.28261f },  // Scissors
    { 1491.0f, 1917.0f, 151.0f, 80.0f, 1228.0f, 1316.0f, 1.28477f },  // Knife
    { 783.0f, 1640.0f, 187.0f, 203.0f, 1164.0f, 1450.0f, 1.28342f },  // BookO
    { 592.0f, 1900.0f, 69.0f, 103.0f, 305.0f, 1214.0f, 1.27536f },  // TumblerP
    { 1645.0f, 1918.0f, 119.0f, 75.0f, 412.0f, 1175.0f, 1.27731f },  // Shard2
    { 1874.0f, 1912.0f, 101.0f, 84.0f, 4.0f, 1119.0f, 1.27723f },  // KnifeL
    { 453.0f, 1908.0f, 122.0f, 101.0f, 592.0f, 1264.0f, 1.28689f },  // MaskB
    { 911.0f, 1846.0f, 48.0f, 48.0f, 0.0f, 0.0f, 2.00000f },  // IrisG
    { 911.0f, 1897.0f, 48.0f, 48.0f, 0.0f, 0.0f, 2.00000f },  // IrisY
    { 1978.0f, 1912.0f, 48.0f, 48.0f, 0.0f, 0.0f, 2.00000f },  // IrisO
    { 1767.0f, 1918.0f, 48.0f, 48.0f, 0.0f, 0.0f, 2.00000f },  // IrisB
    { 0.0f, 901.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 303.0f, 1138.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 606.0f, 1138.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Fire0
    { 0.0f, 1204.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Fire1
    { 973.0f, 1840.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1104.0f, 1840.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Star
};
// The eyes worked into his clothes and his books: the opening's middle, half its length and width, its slant;
// how large the iris is; which iris; the piece they are on.
struct Eye { float x, y, len, wide, slant, r; int iris, on; };
constexpr Eye kEyes[] = {
    { 606.0f, 368.0f, 17.0f, 6.0f, 1.3265f, 7.0f, pIrisY, pHead },
    { 669.0f, 387.0f, 28.0f, 10.0f, -0.9425f, 8.5f, pIrisG, pHead },
    { 899.0f, 219.0f, 19.0f, 10.5f, 1.8326f, 8.5f, pIrisG, pHead },
    { 850.5f, 256.0f, 33.0f, 11.0f, 1.8850f, 9.0f, pIrisG, pHead },
    { 789.0f, 301.0f, 22.0f, 7.5f, 1.6930f, 7.5f, pIrisG, pHead },
    { 383.0f, 547.0f, 20.0f, 7.5f, 1.1868f, 8.0f, pIrisY, pTorso },
    { 523.0f, 627.0f, 16.0f, 6.5f, 1.0821f, 6.5f, pIrisY, pTorso },
    { 487.5f, 654.5f, 18.0f, 6.0f, 1.1519f, 6.5f, pIrisY, pTorso },
    { 598.0f, 643.5f, 19.0f, 6.5f, -0.2094f, 6.5f, pIrisG, pTorso },
    { 614.0f, 690.0f, 16.0f, 6.0f, -0.6283f, 6.5f, pIrisY, pTorso },
    { 454.0f, 680.0f, 13.0f, 5.0f, 1.3265f, 6.0f, pIrisO, pTorso },
    { 641.0f, 731.5f, 14.0f, 6.0f, -0.8029f, 6.5f, pIrisY, pTorso },
    { 677.5f, 766.0f, 14.0f, 4.8f, -1.0472f, 5.0f, pIrisY, pTorso },
    { 720.0f, 778.0f, 17.0f, 6.0f, 1.3614f, 6.0f, pIrisG, pTorso },
    { 734.0f, 736.0f, 15.0f, 5.5f, 0.7330f, 6.0f, pIrisO, pTorso },
    { 879.0f, 500.0f, 26.0f, 10.0f, -0.8378f, 9.0f, pIrisG, pArmR },
    { 1060.0f, 625.5f, 14.0f, 5.2f, 0.0000f, 5.5f, pIrisY, pArmR },
    { 1039.0f, 668.0f, 17.0f, 6.2f, 0.0000f, 6.5f, pIrisG, pArmR },
    { 381.0f, 886.0f, 11.0f, 5.8f, 0.1047f, 6.5f, pIrisO, pCuff },
    { 665.0f, 1520.0f, 23.0f, 7.0f, 1.4661f, 6.5f, pIrisG, pShin },
    { 1241.0f, 976.0f, 24.0f, 11.0f, -0.1396f, 9.5f, pIrisB, pBookG },
    { 1293.0f, 957.0f, 17.0f, 10.0f, -1.2217f, 8.0f, pIrisB, pBookG },
    { 1318.0f, 998.0f, 19.0f, 10.0f, 0.1745f, 9.0f, pIrisB, pBookG },
    { 1265.0f, 1033.0f, 26.0f, 11.0f, 1.5359f, 9.0f, pIrisB, pBookG },
    { 825.0f, 1146.0f, 18.0f, 10.0f, -0.8727f, 8.5f, pIrisB, pBookB },
    { 839.0f, 1203.0f, 14.0f, 8.0f, 0.0873f, 7.0f, pIrisB, pBookB },
    { 1073.0f, 2007.0f, 37.0f, 10.5f, 1.8500f, 9.0f, pIrisG, pLegR },
};
