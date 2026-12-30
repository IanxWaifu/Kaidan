// Written with cut-ins/ledger.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pBook, pLit, pRays, pUnder, pMist0, pMist1, pMist2, pLink, pRibbon, pPen, pRound, pSmoke0, pSmoke1, pEdge, pThread, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1225.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 965.0f, 1074.0f, 26.0f, 360.0f, 1.61244f },  // Book
    { 968.0f, 0.0f, 445.0f, 580.0f, 477.0f, 560.0f, 1.61124f },  // Lit
    { 1416.0f, 0.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1416.0f, 303.0f, 580.0f, 270.0f, 589.0f, 1774.0f, 1.61207f },  // Under
    { 1416.0f, 576.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 968.0f, 583.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 1391.0f, 809.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 968.0f, 816.0f, 324.0f, 210.0f, -54.0f, -35.0f, 0.33333f },  // Link
    { 968.0f, 1029.0f, 287.0f, 156.0f, 820.0f, 2096.0f, 1.66551f },  // Ribbon
    { 0.0f, 1077.0f, 835.0f, 145.0f, 1.0f, -75.0f, 1.25030f },  // Pen
    { 1839.0f, 576.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1839.0f, 707.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1814.0f, 820.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 1258.0f, 1042.0f, 324.0f, 78.0f, -54.0f, -13.0f, 0.33333f },  // Edge
    { 1970.0f, 576.0f, 64.0f, 8.0f, 0.0f, 0.0f, 1.00000f },  // Thread
};
