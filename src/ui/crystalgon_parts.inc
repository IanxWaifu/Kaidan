// Written with cut-ins/crystalgon.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pBody, pWing, pBlade, pRays, pMist0, pMist1, pMist2, pRound, pTail, pSmoke0, pSmoke1, pTrail, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1443.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 938.0f, 1094.0f, 66.0f, 81.0f, 1.35181f },  // Body
    { 941.0f, 0.0f, 763.0f, 776.0f, 560.0f, -402.0f, 1.51507f },  // Wing
    { 941.0f, 779.0f, 573.0f, 346.0f, -501.0f, -350.0f, 1.11169f },  // Blade
    { 1707.0f, 0.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1517.0f, 779.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 1517.0f, 1012.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 0.0f, 1097.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 423.0f, 1097.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 423.0f, 1245.0f, 1590.0f, 120.0f, 0.0f, 0.0f, 1.00000f },  // Tail
    { 0.0f, 1330.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 113.0f, 1330.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 226.0f, 1330.0f, 64.0f, 16.0f, 0.0f, 0.0f, 1.00000f },  // Trail
};
