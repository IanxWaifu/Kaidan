// Written with cut-ins/garupegrim.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pMain, pHead, pRays, pGreat, pMist0, pMist1, pMist2, pRound, pSmoke0, pSmoke1, pPlume0, pPlume1, pPlume2, pFeb, pFea, pEye0, pEye1, pEye3, pEye2, pTrail, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 903.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 713.0f, 738.0f, 209.0f, 149.0f, 1.51473f },  // Main
    { 716.0f, 0.0f, 424.0f, 367.0f, 474.0f, 419.0f, 1.25000f },  // Head
    { 1143.0f, 0.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1143.0f, 303.0f, 860.0f, 250.0f, -430.0f, -125.0f, 1.00000f },  // Great
    { 716.0f, 370.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 1139.0f, 556.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1562.0f, 556.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 716.0f, 603.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 847.0f, 603.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 960.0f, 603.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 0.0f, 741.0f, 768.0f, 72.0f, 0.0f, 0.0f, 1.00000f },  // Plume0
    { 771.0f, 789.0f, 768.0f, 72.0f, 0.0f, 0.0f, 1.00000f },  // Plume1
    { 0.0f, 816.0f, 768.0f, 72.0f, 0.0f, 0.0f, 1.00000f },  // Plume2
    { 1542.0f, 789.0f, 263.0f, 66.0f, 43.0f, -31.0f, 0.74144f },  // Feb
    { 1808.0f, 789.0f, 171.0f, 55.0f, -4.0f, -21.0f, 1.00000f },  // Fea
    { 1808.0f, 847.0f, 66.0f, 53.0f, -32.5f, -26.0f, 1.00000f },  // Eye0
    { 1877.0f, 847.0f, 71.0f, 47.0f, -35.5f, -23.0f, 1.00000f },  // Eye1
    { 1985.0f, 556.0f, 51.0f, 39.0f, -25.0f, -19.0f, 1.00000f },  // Eye3
    { 1982.0f, 789.0f, 62.0f, 30.0f, -30.5f, -14.5f, 1.00000f },  // Eye2
    { 1951.0f, 847.0f, 64.0f, 16.0f, 0.0f, 0.0f, 1.00000f },  // Trail
};
