// Written with cut-ins/gaiaranthis.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pFore, pLegN, pBody, pTail, pLegF, pHind, pFlw, pArmN, pWhisk, pSpray, pBeam, pRays, pLeaves, pArmF, pMist0, pMist1, pMist2, pBloom1, pRound, pBloom0, pSpraySoft, pLeavesSoft, pSmoke0, pSmoke1, pPetal0, pPetal1, pBloomSoft, pVine, pPetalSoft0, pPetalSoft1, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1765.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 319.0f, 815.0f, 526.0f, -78.0f, 1.42947f },  // Fore
    { 322.0f, 0.0f, 324.0f, 687.0f, 221.0f, 1025.0f, 1.38889f },  // LegN
    { 649.0f, 0.0f, 823.0f, 638.0f, 399.0f, 607.0f, 1.25030f },  // Body
    { 649.0f, 641.0f, 808.0f, 486.0f, 264.0f, 1194.0f, 1.42946f },  // Tail
    { 1475.0f, 0.0f, 96.0f, 474.0f, 606.0f, 1193.0f, 1.52083f },  // LegF
    { 0.0f, 1130.0f, 710.0f, 463.0f, -77.0f, 415.0f, 1.47042f },  // Hind
    { 1574.0f, 0.0f, 406.0f, 330.0f, 949.0f, 257.0f, 1.34975f },  // Flw
    { 1574.0f, 333.0f, 163.0f, 322.0f, 763.0f, 1196.0f, 1.31288f },  // ArmN
    { 1460.0f, 658.0f, 392.0f, 318.0f, 862.0f, 563.0f, 1.25000f },  // Whisk
    { 1460.0f, 979.0f, 450.0f, 317.0f, -6.0f, -235.0f, 1.28222f },  // Spray
    { 713.0f, 1130.0f, 160.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Beam
    { 876.0f, 1130.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1179.0f, 1299.0f, 404.0f, 284.0f, -6.0f, -235.0f, 1.42822f },  // Leaves
    { 1913.0f, 333.0f, 127.0f, 279.0f, 929.0f, 1196.0f, 1.38583f },  // ArmF
    { 1586.0f, 1299.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 713.0f, 1433.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1586.0f, 1532.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1136.0f, 1586.0f, 138.0f, 141.0f, -68.0f, -65.0f, 1.00000f },  // Bloom1
    { 1277.0f, 1586.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1408.0f, 1586.0f, 131.0f, 116.0f, -71.0f, -52.0f, 1.00000f },  // Bloom0
    { 0.0f, 1596.0f, 154.0f, 112.0f, -10.0f, -250.0f, 3.84416f },  // SpraySoft
    { 157.0f, 1596.0f, 154.0f, 112.0f, -10.0f, -250.0f, 3.84416f },  // LeavesSoft
    { 314.0f, 1596.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 427.0f, 1596.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 540.0f, 1596.0f, 73.0f, 55.0f, -36.68070678710937f, -25.0f, 1.00000f },  // Petal0
    { 616.0f, 1596.0f, 83.0f, 51.0f, -42.58571014404297f, -21.0f, 1.00000f },  // Petal1
    { 616.0f, 1650.0f, 53.0f, 48.0f, -79.14153137207032f, -61.0f, 2.77358f },  // BloomSoft
    { 540.0f, 1701.0f, 512.0f, 36.0f, 0.0f, 0.0f, 1.00000f },  // Vine
    { 2009.0f, 615.0f, 35.0f, 28.0f, -43.63100128173828f, -32.0f, 2.48571f },  // PetalSoft0
    { 1542.0f, 1586.0f, 38.0f, 26.0f, -48.41308937072753f, -28.0f, 2.52632f },  // PetalSoft1
};
