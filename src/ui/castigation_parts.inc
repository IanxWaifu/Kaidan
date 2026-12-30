// Written with cut-ins/castigation.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pBody, pBird, pScript, pArm, pTail, pBirdB, pBirdC, pRays, pMist0, pMist1, pMist2, pFire, pRound, pSmoke0, pSmoke1, pShard, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1129.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 517.0f, 793.0f, 217.0f, 226.0f, 1.81818f },  // Body
    { 520.0f, 0.0f, 665.0f, 689.0f, 4.0f, 190.0f, 1.00000f },  // Bird
    { 1188.0f, 0.0f, 148.0f, 452.0f, 474.0f, 254.0f, 1.99324f },  // Script
    { 1339.0f, 0.0f, 381.0f, 413.0f, 931.0f, 445.0f, 1.38845f },  // Arm
    { 1723.0f, 0.0f, 237.0f, 400.0f, 722.0f, 1010.0f, 1.81857f },  // Tail
    { 1339.0f, 416.0f, 329.0f, 341.0f, 1117.0f, 165.0f, 1.17629f },  // BirdB
    { 1671.0f, 416.0f, 336.0f, 338.0f, 1024.0f, 965.0f, 1.38988f },  // BirdC
    { 520.0f, 692.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 823.0f, 692.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 1246.0f, 760.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 0.0f, 796.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 823.0f, 993.0f, 599.0f, 133.0f, 0.0f, 0.0f, 1.28214f },  // Fire
    { 1671.0f, 757.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1802.0f, 757.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1915.0f, 757.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 1802.0f, 870.0f, 227.0f, 103.0f, 962.0f, 540.0f, 1.66960f },  // Shard
};
