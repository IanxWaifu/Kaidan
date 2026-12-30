// Written with cut-ins/kokuka.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pLord, pH4, pH1, pH3, pRays, pH2, pWisp0, pWisp1, pCloud0, pMist0, pMist1, pMist2, pCloud1, pBodyA, pRound, pBodyF, pSmoke0, pSmoke1, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1219.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 836.0f, 662.0f, 290.0f, 266.0f, 1.05263f },  // Lord
    { 839.0f, 0.0f, 279.0f, 561.0f, 1115.0f, 490.0f, 1.11111f },  // H4
    { 1121.0f, 0.0f, 311.0f, 387.0f, 225.0f, 26.0f, 1.05145f },  // H1
    { 1435.0f, 0.0f, 513.0f, 307.0f, 255.0f, 940.0f, 1.05263f },  // H3
    { 1435.0f, 310.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 839.0f, 564.0f, 433.0f, 296.0f, 982.0f, 57.0f, 1.05312f },  // H2
    { 1738.0f, 310.0f, 182.0f, 294.0f, 0.0f, 0.0f, 1.42857f },  // Wisp0
    { 1738.0f, 607.0f, 182.0f, 294.0f, 0.0f, 0.0f, 1.42857f },  // Wisp1
    { 1275.0f, 613.0f, 204.0f, 252.0f, 0.0f, 0.0f, 0.83333f },  // Cloud0
    { 0.0f, 665.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 423.0f, 863.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 846.0f, 863.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1269.0f, 868.0f, 264.0f, 156.0f, 0.0f, 0.0f, 0.83333f },  // Cloud1
    { 1269.0f, 1027.0f, 640.0f, 136.0f, 0.0f, 0.0f, 1.25000f },  // BodyA
    { 0.0f, 898.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 0.0f, 1096.0f, 640.0f, 120.0f, 0.0f, 0.0f, 1.25000f },  // BodyF
    { 1923.0f, 310.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1923.0f, 423.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
};
