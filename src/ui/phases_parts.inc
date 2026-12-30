// Written with cut-ins/phases.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pCloudR, pCloudL, pCloudM, pMoon, pRays, pMist0, pMist1, pMist2, pStar, pRound, pSmoke0, pSmoke1, pTrail, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1054.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 505.0f, 747.0f, -252.5f, -373.5f, 1.00000f },  // CloudR
    { 508.0f, 0.0f, 569.0f, 684.0f, -284.5f, -342.0f, 1.00000f },  // CloudL
    { 1080.0f, 0.0f, 777.0f, 515.0f, -388.5f, -257.5f, 1.00000f },  // CloudM
    { 1080.0f, 518.0f, 420.0f, 420.0f, -210.0f, -210.0f, 1.00000f },  // Moon
    { 1503.0f, 518.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 508.0f, 687.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 0.0f, 750.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1503.0f, 821.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 931.0f, 687.0f, 128.0f, 128.0f, -64.0f, -64.0f, 1.00000f },  // Star
    { 931.0f, 818.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1926.0f, 0.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1926.0f, 113.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 1926.0f, 226.0f, 64.0f, 16.0f, 0.0f, 0.0f, 1.00000f },  // Trail
};
