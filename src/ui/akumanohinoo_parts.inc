// Written with cut-ins/akumanohinoo.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pBody, pTail, pSleeveL, pCloud0, pCloud1, pRays, pWisp0, pWisp1, pHorn, pWaveF, pSleeveR, pMist0, pMist1, pMist2, pLick0, pLick1, pLick2, pHand, pBlaze0, pBlaze1, pBlaze2, pWaveM, pRound, pStreamF, pStreamM, pSmoke0, pSmoke1, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1787.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 961.0f, 1170.0f, 359.0f, 268.0f, 1.35068f },  // Body
    { 964.0f, 0.0f, 293.0f, 436.0f, 275.0f, 90.0f, 1.78498f },  // Tail
    { 1260.0f, 0.0f, 496.0f, 367.0f, 42.0f, 510.0f, 1.66532f },  // SleeveL
    { 1260.0f, 370.0f, 428.0f, 312.0f, 0.0f, 0.0f, 1.66822f },  // Cloud0
    { 964.0f, 685.0f, 384.0f, 312.0f, 0.0f, 0.0f, 1.66667f },  // Cloud1
    { 1691.0f, 370.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1691.0f, 673.0f, 182.0f, 294.0f, 0.0f, 0.0f, 1.42857f },  // Wisp0
    { 1351.0f, 685.0f, 182.0f, 294.0f, 0.0f, 0.0f, 1.42857f },  // Wisp1
    { 1536.0f, 970.0f, 243.0f, 272.0f, 753.0f, 268.0f, 1.25103f },  // Horn
    { 0.0f, 1173.0f, 1015.0f, 258.0f, 0.0f, 0.0f, 1.16256f },  // WaveF
    { 1782.0f, 970.0f, 236.0f, 252.0f, 1034.0f, 291.0f, 1.85169f },  // SleeveR
    { 1018.0f, 1000.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 1018.0f, 1233.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1441.0f, 1245.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1864.0f, 1225.0f, 112.0f, 224.0f, 0.0f, 0.0f, 1.25000f },  // Lick0
    { 0.0f, 1434.0f, 112.0f, 224.0f, 0.0f, 0.0f, 1.25000f },  // Lick1
    { 115.0f, 1434.0f, 112.0f, 224.0f, 0.0f, 0.0f, 1.25000f },  // Lick2
    { 230.0f, 1434.0f, 271.0f, 199.0f, 1110.0f, 748.0f, 1.05166f },  // Hand
    { 504.0f, 1434.0f, 198.0f, 198.0f, 0.0f, 0.0f, 1.81818f },  // Blaze0
    { 705.0f, 1434.0f, 198.0f, 198.0f, 0.0f, 0.0f, 1.81818f },  // Blaze1
    { 906.0f, 1466.0f, 198.0f, 198.0f, 0.0f, 0.0f, 1.81818f },  // Blaze2
    { 1107.0f, 1478.0f, 732.0f, 186.0f, 0.0f, 0.0f, 1.61202f },  // WaveM
    { 1864.0f, 1452.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 0.0f, 1661.0f, 684.0f, 117.0f, 0.0f, 0.0f, 1.11111f },  // StreamF
    { 687.0f, 1667.0f, 684.0f, 117.0f, 0.0f, 0.0f, 1.11111f },  // StreamM
    { 1842.0f, 1583.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1374.0f, 1667.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
};
