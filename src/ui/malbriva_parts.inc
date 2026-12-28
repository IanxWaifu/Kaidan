// Written with cut-ins/malbriva.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pBody, pShafts, pBack, pHairL, pArm, pHairR, pSleeveR, pRays, pMist0, pMist1, pMist2, pHip, pRound, pShard0, pSmoke0, pSmoke1, pBeam, pShard2, pShard1, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1666.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 778.0f, 1360.0f, 413.0f, 258.0f, 1.25064f },  // Body
    { 781.0f, 0.0f, 440.0f, 460.0f, 0.0f, 0.0f, 1.00000f },  // Shafts
    { 1224.0f, 0.0f, 305.0f, 440.0f, 1050.0f, 825.0f, 1.61311f },  // Back
    { 1532.0f, 0.0f, 374.0f, 428.0f, 103.0f, 259.0f, 1.39037f },  // HairL
    { 1532.0f, 431.0f, 504.0f, 391.0f, 124.0f, 699.0f, 1.25000f },  // Arm
    { 781.0f, 825.0f, 794.0f, 390.0f, 711.0f, 162.0f, 1.38917f },  // HairR
    { 1578.0f, 825.0f, 258.0f, 302.0f, 993.0f, 488.0f, 1.35271f },  // SleeveR
    { 1578.0f, 1130.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 781.0f, 1218.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 0.0f, 1363.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1204.0f, 1433.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1881.0f, 825.0f, 109.0f, 164.0f, 731.0f, 894.0f, 1.34862f },  // Hip
    { 1881.0f, 992.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1881.0f, 1123.0f, 85.0f, 121.0f, 1143.0f, 513.0f, 1.61176f },  // Shard0
    { 1881.0f, 1247.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1881.0f, 1360.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 2012.0f, 825.0f, 12.0f, 96.0f, 0.0f, 0.0f, 1.00000f },  // Beam
    { 423.0f, 1363.0f, 97.0f, 82.0f, 223.0f, 861.0f, 1.61856f },  // Shard2
    { 523.0f, 1363.0f, 115.0f, 78.0f, 1123.0f, 683.0f, 1.60870f },  // Shard1
};
