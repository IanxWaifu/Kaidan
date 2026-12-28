// Written with cut-ins/tenshin.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pAll, pBust, pShafts, pAura0, pAura1, pAura2, pAura3, pHalo, pRays, pFlame0, pFlame1, pFeather0, pFeather1, pRound, pSmoke0, pSmoke1, pFace, kParts
};
constexpr float kAtlasW = 2304.0f, kAtlasH = 2422.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 2256.0f, 1501.0f, -775.9753356768281f, 306.46276136167273f, 1.71487f },  // All
    { 0.0f, 1504.0f, 753.0f, 577.0f, 978.764478764479f, 306.46276136167273f, 1.44034f },  // Bust
    { 756.0f, 1504.0f, 440.0f, 460.0f, 0.0f, 0.0f, 1.00000f },  // Shafts
    { 1199.0f, 1504.0f, 312.0f, 456.0f, 0.0f, 0.0f, 1.00000f },  // Aura0
    { 1514.0f, 1504.0f, 312.0f, 456.0f, 0.0f, 0.0f, 1.00000f },  // Aura1
    { 1829.0f, 1504.0f, 312.0f, 456.0f, 0.0f, 0.0f, 1.00000f },  // Aura2
    { 1199.0f, 1963.0f, 312.0f, 456.0f, 0.0f, 0.0f, 1.00000f },  // Aura3
    { 1514.0f, 1963.0f, 340.0f, 340.0f, 0.0f, 0.0f, 1.00000f },  // Halo
    { 1857.0f, 1963.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 2160.0f, 1504.0f, 106.0f, 208.0f, 0.0f, 0.0f, 1.24528f },  // Flame0
    { 2160.0f, 1715.0f, 106.0f, 208.0f, 0.0f, 0.0f, 1.24528f },  // Flame1
    { 2160.0f, 1926.0f, 41.0f, 145.0f, 17.0f, 19.0f, 4.00000f },  // Feather0
    { 2204.0f, 1926.0f, 43.0f, 145.0f, 64.0f, 19.0f, 3.97674f },  // Feather1
    { 756.0f, 1967.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 887.0f, 1967.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1000.0f, 1967.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 2160.0f, 2074.0f, 135.0f, 53.0f, 1282.74649916441f, 670.7850930245954f, 1.44034f },  // Face
};
