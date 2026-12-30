// Written with cut-ins/andrometeor.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pKnight, pDark, pRays, pSword, pMist0, pMist1, pMist2, pRound, pSmoke0, pSmoke1, pSa, pFa, pSb, pTrail, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1282.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 1221.0f, 813.0f, 22.0f, 490.0f, 1.31532f },  // Knight
    { 1224.0f, 0.0f, 787.0f, 807.0f, 512.0f, 54.0f, 1.31639f },  // Dark
    { 1224.0f, 810.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1527.0f, 810.0f, 492.0f, 264.0f, 598.0f, 506.0f, 1.31707f },  // Sword
    { 0.0f, 816.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 423.0f, 816.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 0.0f, 1049.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 846.0f, 816.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 977.0f, 816.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1090.0f, 816.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 423.0f, 1113.0f, 863.0f, 80.0f, -456.5926818847656f, -37.0f, 1.05214f },  // Sa
    { 423.0f, 1196.0f, 810.0f, 76.0f, -419.58148193359375f, -40.0f, 1.05309f },  // Fa
    { 1289.0f, 1113.0f, 601.0f, 48.0f, -484.5444030761719f, -39.0f, 1.61398f },  // Sb
    { 1893.0f, 1077.0f, 64.0f, 16.0f, 0.0f, 0.0f, 1.00000f },  // Trail
};
