// Written with cut-ins/divineeye.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pFire, pBall, pPupil, pStone, pSmoke3, pBlaze1, pRays, pSmoke4, pSmoke2, pBlaze0, pMist0, pMist1, pMist2, pBlaze2, pRimUp, pRimLow, pRound, pSmoke0, pSmoke1, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1672.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 1082.0f, 941.0f, 53.0f, 93.0f, 0.80037f },  // Fire
    { 1085.0f, 0.0f, 494.0f, 454.0f, 323.0f, 260.0f, 0.66599f },  // Ball
    { 1582.0f, 0.0f, 96.0f, 386.0f, 488.0f, 274.0f, 0.66667f },  // Pupil
    { 1681.0f, 0.0f, 362.0f, 333.0f, 323.0f, 260.0f, 0.90884f },  // Stone
    { 1681.0f, 336.0f, 202.0f, 324.0f, 0.0f, 0.0f, 1.11386f },  // Smoke3
    { 1085.0f, 457.0f, 369.0f, 306.0f, 0.0f, 0.0f, 1.11111f },  // Blaze1
    { 1457.0f, 663.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1085.0f, 766.0f, 360.0f, 288.0f, 0.0f, 0.0f, 1.25000f },  // Smoke4
    { 1760.0f, 663.0f, 270.0f, 279.0f, 0.0f, 0.0f, 1.11111f },  // Smoke2
    { 0.0f, 944.0f, 385.0f, 265.0f, 0.0f, 0.0f, 1.00000f },  // Blaze0
    { 388.0f, 944.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 1448.0f, 966.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 811.0f, 1057.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 388.0f, 1177.0f, 260.0f, 190.0f, 0.0f, 0.0f, 1.00000f },  // Blaze2
    { 651.0f, 1290.0f, 950.0f, 188.0f, 0.0f, 0.0f, 0.80000f },  // RimUp
    { 0.0f, 1481.0f, 950.0f, 188.0f, 0.0f, 0.0f, 0.80000f },  // RimLow
    { 1871.0f, 945.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1871.0f, 1076.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1871.0f, 1189.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
};
