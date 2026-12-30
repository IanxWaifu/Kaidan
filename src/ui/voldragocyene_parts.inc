// Written with cut-ins/voldragocyene.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pBody, pArmR, pGear, pDisc, pTop, pFeath, pRays, pMist0, pMist1, pMist2, pBack, pMid, pRound, pSmoke0, pSmoke1, pBand, pTrail, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1257.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 707.0f, 1150.0f, 306.0f, 363.0f, 1.00000f },  // Body
    { 710.0f, 0.0f, 269.0f, 458.0f, 881.0f, 400.0f, 1.00000f },  // ArmR
    { 982.0f, 0.0f, 391.0f, 440.0f, 796.0f, 822.0f, 1.10997f },  // Gear
    { 1376.0f, 0.0f, 440.0f, 440.0f, -220.0f, -220.0f, 1.00000f },  // Disc
    { 982.0f, 443.0f, 426.0f, 425.0f, 874.0f, 153.0f, 1.16197f },  // Top
    { 1411.0f, 443.0f, 271.0f, 344.0f, 1000.0f, 700.0f, 1.16236f },  // Feath
    { 1685.0f, 443.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1411.0f, 790.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 710.0f, 871.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1133.0f, 1023.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1556.0f, 1023.0f, 242.0f, 203.0f, 405.0f, 563.0f, 1.24793f },  // Back
    { 710.0f, 1104.0f, 279.0f, 150.0f, 1015.0f, 574.0f, 1.16129f },  // Mid
    { 1834.0f, 746.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1834.0f, 877.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1834.0f, 990.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 0.0f, 1153.0f, 640.0f, 48.0f, 0.0f, 0.0f, 1.00000f },  // Band
    { 1965.0f, 746.0f, 64.0f, 16.0f, 0.0f, 0.0f, 1.00000f },  // Trail
};
