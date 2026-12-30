// Written with cut-ins/crux.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pBody, pArm, pHand, pMarks, pShaft, pHot, pCross, pCloud0, pCloud1, pCloud2, pSleeve, pBoneA, pVeil, pMist0, pMist1, pMist2, pHair, pPalm, pTailR, pHalo, pShredL, pShredR, pRound, pBoneB, pTailL, pStream, pSmoke0, pSmoke1, pBoneD, pBoneE, pFlap, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1289.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 248.0f, 975.0f, 720.0f, 388.0f, 1.61290f },  // Body
    { 251.0f, 0.0f, 445.0f, 650.0f, 1035.0f, 631.0f, 1.61124f },  // Arm
    { 699.0f, 0.0f, 417.0f, 412.0f, 427.0f, 364.0f, 1.08633f },  // Hand
    { 1119.0f, 0.0f, 180.0f, 360.0f, 775.0f, 436.0f, 1.61111f },  // Marks
    { 1302.0f, 0.0f, 219.0f, 356.0f, 630.0f, 0.0f, 2.17352f },  // Shaft
    { 1524.0f, 0.0f, 158.0f, 313.0f, 818.0f, 597.0f, 1.10759f },  // Hot
    { 1685.0f, 0.0f, 234.0f, 308.0f, 1230.0f, 1035.0f, 1.61111f },  // Cross
    { 1524.0f, 316.0f, 380.0f, 290.0f, 0.0f, 0.0f, 1.00000f },  // Cloud0
    { 1119.0f, 363.0f, 380.0f, 290.0f, 0.0f, 0.0f, 1.00000f },  // Cloud1
    { 699.0f, 415.0f, 380.0f, 290.0f, 0.0f, 0.0f, 1.00000f },  // Cloud2
    { 1502.0f, 609.0f, 336.0f, 281.0f, 324.0f, 551.0f, 1.61310f },  // Sleeve
    { 251.0f, 653.0f, 224.0f, 230.0f, 975.0f, 75.0f, 2.00000f },  // BoneA
    { 478.0f, 708.0f, 900.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Veil
    { 1381.0f, 893.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 251.0f, 941.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 674.0f, 941.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1804.0f, 893.0f, 223.0f, 221.0f, 993.0f, 329.0f, 1.42601f },  // Hair
    { 1097.0f, 941.0f, 207.0f, 192.0f, 480.0f, 451.0f, 1.61353f },  // Palm
    { 0.0f, 978.0f, 130.0f, 156.0f, 955.0f, 835.0f, 2.00769f },  // TailR
    { 133.0f, 978.0f, 85.0f, 155.0f, 795.0f, 579.0f, 2.50588f },  // Halo
    { 1804.0f, 1117.0f, 126.0f, 146.0f, 559.0f, 299.0f, 1.99206f },  // ShredL
    { 1307.0f, 1126.0f, 192.0f, 133.0f, 1133.0f, 569.0f, 1.99479f },  // ShredR
    { 1502.0f, 1126.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1633.0f, 1126.0f, 148.0f, 126.0f, 1021.0f, 338.0f, 2.00676f },  // BoneB
    { 1097.0f, 1136.0f, 126.0f, 114.0f, 614.0f, 826.0f, 2.00794f },  // TailL
    { 0.0f, 1174.0f, 900.0f, 112.0f, 0.0f, 0.0f, 1.00000f },  // Stream
    { 1933.0f, 1117.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 903.0f, 1174.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 1226.0f, 1136.0f, 33.0f, 90.0f, 724.0f, 362.0f, 2.00000f },  // BoneD
    { 1016.0f, 1174.0f, 76.0f, 84.0f, 1013.0f, 585.0f, 2.00000f },  // BoneE
    { 1933.0f, 1230.0f, 108.0f, 56.0f, 1202.0f, 737.0f, 1.99074f },  // Flap
};
