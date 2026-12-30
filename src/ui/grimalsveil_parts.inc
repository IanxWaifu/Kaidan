// Written with cut-ins/grimalsveil.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pBody, pWingL, pWingR, pFoot, pHaunch, pLeg, pRays, pArmL, pArmR, pStar, pHandL, pMist0, pMist1, pMist2, pHandR, pRim, pLidL, pLidR, pBone8, pSheath0, pSheath1, pBone9, pBone6, pBone5, pBone7, pRound, pTail, pSmoke0, pSmoke1, pBone0, pBone2, pBone1, pBone4, pBone3, pIris, pRay, pGlint, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1979.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 625.0f, 818.0f, 466.0f, 10.0f, 1.92160f },  // Body
    { 628.0f, 0.0f, 477.0f, 786.0f, -471.0f, -355.0f, 2.38155f },  // WingL
    { 1108.0f, 0.0f, 472.0f, 780.0f, 1653.0f, -340.0f, 2.38136f },  // WingR
    { 1108.0f, 783.0f, 741.0f, 491.0f, 421.0f, 1456.0f, 1.42780f },  // Foot
    { 0.0f, 821.0f, 512.0f, 305.0f, 637.0f, 1081.0f, 2.27148f },  // Haunch
    { 628.0f, 789.0f, 283.0f, 302.0f, 1252.0f, 1485.0f, 2.38163f },  // Leg
    { 515.0f, 1094.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 0.0f, 1129.0f, 292.0f, 257.0f, 61.0f, 968.0f, 2.38356f },  // ArmL
    { 818.0f, 1094.0f, 260.0f, 257.0f, 1632.0f, 968.0f, 2.37692f },  // ArmR
    { 1081.0f, 1277.0f, 256.0f, 256.0f, 0.0f, 0.0f, 1.00000f },  // Star
    { 1340.0f, 1277.0f, 313.0f, 248.0f, 371.0f, 623.0f, 1.92332f },  // HandL
    { 0.0f, 1389.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 423.0f, 1397.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1340.0f, 1528.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 846.0f, 1536.0f, 337.0f, 226.0f, 1510.0f, 574.0f, 1.92285f },  // HandR
    { 1852.0f, 0.0f, 109.0f, 197.0f, 1300.0f, 1270.0f, 1.24771f },  // Rim
    { 1964.0f, 0.0f, 47.0f, 159.0f, 1316.0f, 1290.0f, 1.25532f },  // LidL
    { 1964.0f, 162.0f, 43.0f, 159.0f, 1355.0f, 1290.0f, 1.25581f },  // LidR
    { 1852.0f, 200.0f, 86.0f, 158.0f, -55.0f, -128.0f, 1.27907f },  // Bone8
    { 0.0f, 1630.0f, 520.0f, 150.0f, 0.0f, 0.0f, 1.00000f },  // Sheath0
    { 1186.0f, 1761.0f, 520.0f, 150.0f, 0.0f, 0.0f, 1.00000f },  // Sheath1
    { 1852.0f, 361.0f, 140.0f, 140.0f, -89.5f, -111.0f, 1.27857f },  // Bone9
    { 1852.0f, 504.0f, 102.0f, 137.0f, -65.5f, -75.0f, 1.28431f },  // Bone6
    { 1957.0f, 504.0f, 80.0f, 133.0f, -51.0f, -68.0f, 1.27500f },  // Bone5
    { 1957.0f, 640.0f, 87.0f, 130.0f, -55.5f, -94.0f, 1.27586f },  // Bone7
    { 1852.0f, 773.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 0.0f, 1783.0f, 930.0f, 118.0f, 0.0f, 0.0f, 1.61290f },  // Tail
    { 1852.0f, 904.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1852.0f, 1017.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 1852.0f, 1130.0f, 154.0f, 106.0f, -99.0f, -62.0f, 1.28571f },  // Bone0
    { 1852.0f, 1239.0f, 73.0f, 106.0f, -46.5f, -83.0f, 1.27397f },  // Bone2
    { 1928.0f, 1239.0f, 48.0f, 102.0f, -30.5f, -69.0f, 1.27083f },  // Bone1
    { 1979.0f, 1239.0f, 66.0f, 97.0f, -42.5f, -51.0f, 1.28788f },  // Bone4
    { 1763.0f, 1277.0f, 47.0f, 82.0f, -30.0f, -65.0f, 1.27660f },  // Bone3
    { 1928.0f, 1344.0f, 78.0f, 78.0f, 1.0f, 1.0f, 1.25641f },  // Iris
    { 0.0f, 1904.0f, 1024.0f, 72.0f, 0.0f, 0.0f, 1.00000f },  // Ray
    { 1813.0f, 1277.0f, 26.0f, 27.0f, 34.0f, 33.0f, 1.23077f },  // Glint
};
