// Written with cut-ins/castigationalt.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pFire, pHim, pBody, pBigB, pBigC, pSweep, pBigA, pRays, pPet, pRingB, pMist0, pMist1, pMist2, pRingC, pRingA, pRingG, pRingF, pRound, pSmoke0, pSmoke1, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1728.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 755.0f, 979.0f, 17.0f, 17.0f, 1.78675f },  // Fire
    { 758.0f, 0.0f, 511.0f, 881.0f, 417.0f, 75.0f, 1.08611f },  // Him
    { 1272.0f, 0.0f, 660.0f, 832.0f, 25.0f, 34.0f, 1.99848f },  // Body
    { 1272.0f, 835.0f, 403.0f, 403.0f, 2.0f, 2.0f, 1.00000f },  // BigB
    { 758.0f, 884.0f, 381.0f, 381.0f, 2.0f, 2.0f, 1.00000f },  // BigC
    { 0.0f, 982.0f, 682.0f, 361.0f, 9.0f, 1044.0f, 2.00147f },  // Sweep
    { 1678.0f, 835.0f, 354.0f, 354.0f, 2.0f, 2.0f, 1.00000f },  // BigA
    { 1678.0f, 1192.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1142.0f, 1241.0f, 410.0f, 241.0f, 157.0f, 230.0f, 1.00000f },  // Pet
    { 685.0f, 1268.0f, 230.0f, 230.0f, 934.0f, 632.0f, 1.00000f },  // RingB
    { 0.0f, 1346.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 918.0f, 1485.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1341.0f, 1495.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 423.0f, 1346.0f, 218.0f, 218.0f, 797.0f, 794.0f, 1.00000f },  // RingC
    { 1764.0f, 1495.0f, 203.0f, 203.0f, 726.0f, 547.0f, 1.00000f },  // RingA
    { 644.0f, 1501.0f, 147.0f, 147.0f, 364.0f, 389.0f, 1.00000f },  // RingG
    { 423.0f, 1567.0f, 141.0f, 141.0f, 192.0f, 437.0f, 1.00000f },  // RingF
    { 0.0f, 1579.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 794.0f, 1501.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 131.0f, 1579.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
};
