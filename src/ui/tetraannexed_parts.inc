// Written with cut-ins/tetraannexed.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pBody, pWing, pLights, pArmR, pArmL, pRays, pHooks, pMist0, pMist1, pMist2, pLightsR, pTail, pRound, pSmoke0, pSmoke1, pBlade, pTrail, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1535.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 697.0f, 1102.0f, 733.0f, 483.0f, 1.78479f },  // Body
    { 700.0f, 0.0f, 585.0f, 787.0f, 33.0f, 85.0f, 1.61368f },  // Wing
    { 1288.0f, 0.0f, 465.0f, 658.0f, 859.0f, 529.0f, 2.38065f },  // Lights
    { 1288.0f, 661.0f, 337.0f, 493.0f, 1724.0f, 753.0f, 1.78338f },  // ArmR
    { 1628.0f, 661.0f, 304.0f, 486.0f, 464.0f, 1084.0f, 1.78618f },  // ArmL
    { 700.0f, 790.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1003.0f, 790.0f, 224.0f, 293.0f, 1018.0f, 239.0f, 1.91964f },  // Hooks
    { 700.0f, 1093.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 0.0f, 1105.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1123.0f, 1157.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1935.0f, 0.0f, 90.0f, 164.0f, 1897.0f, 892.0f, 2.00000f },  // LightsR
    { 0.0f, 1390.0f, 1425.0f, 142.0f, 0.0f, 0.0f, 1.05263f },  // Tail
    { 1628.0f, 1150.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1935.0f, 167.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1935.0f, 280.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 1935.0f, 393.0f, 64.0f, 58.0f, 1716.0f, 999.0f, 1.79688f },  // Blade
    { 1935.0f, 454.0f, 64.0f, 16.0f, 0.0f, 0.0f, 1.00000f },  // Trail
};
