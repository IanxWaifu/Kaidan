// Written with cut-ins/amakagami.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pTails, pCore, pShafts, pAura0, pAura1, pAura2, pAura3, pMirror, pRays, pRing, pStaffL, pStaffR, pRound, pSmoke0, pSmoke1, kParts
};
constexpr float kAtlasW = 2304.0f, kAtlasH = 2289.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 2246.0f, 1123.0f, 0.0f, 0.0f, 1.92342f },  // Tails
    { 0.0f, 1126.0f, 1096.0f, 815.0f, 1556.0f, 56.0f, 1.17609f },  // Core
    { 1099.0f, 1126.0f, 440.0f, 460.0f, 0.0f, 0.0f, 1.00000f },  // Shafts
    { 1542.0f, 1126.0f, 312.0f, 456.0f, 0.0f, 0.0f, 1.00000f },  // Aura0
    { 1857.0f, 1126.0f, 312.0f, 456.0f, 0.0f, 0.0f, 1.00000f },  // Aura1
    { 1542.0f, 1585.0f, 312.0f, 456.0f, 0.0f, 0.0f, 1.00000f },  // Aura2
    { 1857.0f, 1585.0f, 312.0f, 456.0f, 0.0f, 0.0f, 1.00000f },  // Aura3
    { 1099.0f, 1589.0f, 340.0f, 340.0f, 0.0f, 0.0f, 1.00000f },  // Mirror
    { 1099.0f, 1932.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 0.0f, 1944.0f, 256.0f, 256.0f, 0.0f, 0.0f, 1.00000f },  // Ring
    { 259.0f, 1944.0f, 489.0f, 243.0f, 1015.0f, 133.0f, 1.61145f },  // StaffL
    { 1402.0f, 2044.0f, 438.0f, 242.0f, 2677.0f, 133.0f, 1.61187f },  // StaffR
    { 2172.0f, 1126.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 2172.0f, 1257.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 2172.0f, 1370.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
};
