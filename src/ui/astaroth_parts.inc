// Written with cut-ins/astaroth.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pHer, pHair, pTree, pGleamB, pLocks, pGleamH, pArm, pShafts, pRing, pTrain, pRays, pRibbon0, pRibbon1, pMist0, pMist1, pMist2, pFeather0, pRound, pCrow, pMoon, pSmoke0, pSmoke1, pLids, pBeam, pWing, pShut, pSly, pPetal, pIris, pHalf, pMouth, pGrin, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 2918.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 748.0f, 1390.0f, 798.0f, 174.0f, 1.42781f },  // Her
    { 751.0f, 0.0f, 868.0f, 861.0f, 1424.0f, 355.0f, 1.81797f },  // Hair
    { 751.0f, 864.0f, 884.0f, 772.0f, 1313.0f, 0.0f, 1.99887f },  // Tree
    { 1638.0f, 0.0f, 266.0f, 579.0f, 1133.0f, 175.0f, 2.37970f },  // GleamB
    { 1638.0f, 582.0f, 329.0f, 571.0f, 895.0f, 397.0f, 1.66565f },  // Locks
    { 0.0f, 1393.0f, 568.0f, 563.0f, 1424.0f, 355.0f, 2.77641f },  // GleamH
    { 1638.0f, 1156.0f, 335.0f, 547.0f, 830.0f, 765.0f, 1.42687f },  // Arm
    { 571.0f, 1639.0f, 440.0f, 460.0f, 0.0f, 0.0f, 1.00000f },  // Shafts
    { 1014.0f, 1639.0f, 420.0f, 420.0f, 0.0f, 0.0f, 1.00000f },  // Ring
    { 1014.0f, 2062.0f, 883.0f, 367.0f, 1365.0f, 1344.0f, 2.22197f },  // Train
    { 0.0f, 1959.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 0.0f, 2262.0f, 860.0f, 250.0f, 0.0f, 0.0f, 1.00000f },  // Ribbon0
    { 863.0f, 2432.0f, 860.0f, 250.0f, 0.0f, 0.0f, 1.00000f },  // Ribbon1
    { 0.0f, 2515.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 423.0f, 2515.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 846.0f, 2685.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1976.0f, 0.0f, 41.0f, 145.0f, 17.0f, 19.0f, 4.00000f },  // Feather0
    { 1900.0f, 1706.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1726.0f, 2432.0f, 209.0f, 124.0f, 7.0f, 9.0f, 2.38278f },  // Crow
    { 1726.0f, 2559.0f, 111.0f, 111.0f, 14.0f, 14.0f, 1.25225f },  // Moon
    { 1840.0f, 2559.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1840.0f, 2672.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 1269.0f, 2685.0f, 114.0f, 96.0f, 1333.0f, 542.0f, 1.00000f },  // Lids
    { 2031.0f, 0.0f, 12.0f, 96.0f, 0.0f, 0.0f, 1.00000f },  // Beam
    { 1386.0f, 2685.0f, 273.0f, 92.0f, 14.0f, 34.0f, 2.17216f },  // Wing
    { 1953.0f, 1837.0f, 85.0f, 71.0f, 1347.0f, 548.0f, 1.00000f },  // Shut
    { 1953.0f, 1911.0f, 85.0f, 70.0f, 1347.0f, 548.0f, 1.00000f },  // Sly
    { 1953.0f, 1984.0f, 37.0f, 59.0f, 0.0f, 1.0f, 1.67568f },  // Petal
    { 1953.0f, 2046.0f, 53.0f, 56.0f, 1365.0f, 561.0f, 1.00000f },  // Iris
    { 1953.0f, 2105.0f, 85.0f, 51.0f, 1347.0f, 548.0f, 1.00000f },  // Half
    { 1953.0f, 2159.0f, 44.0f, 35.0f, 1279.0f, 632.0f, 1.00000f },  // Mouth
    { 1953.0f, 2197.0f, 46.0f, 35.0f, 1279.0f, 632.0f, 1.00000f },  // Grin
};
