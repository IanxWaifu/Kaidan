// Written with cut-ins/belial.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pSword, pUpper, pShroudL, pShroudR, pShafts, pLower, pBladeR, pRays, pMist0, pMist1, pMist2, pVisor, pStrand0, pStrand1, pStrand2, pRound, pSmoke0, pSmoke1, pBeam, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 2134.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 404.0f, 1148.0f, 2075.0f, 441.0f, 1.72277f },  // Sword
    { 407.0f, 0.0f, 878.0f, 932.0f, 1331.0f, -146.0f, 1.66743f },  // Upper
    { 1288.0f, 0.0f, 538.0f, 558.0f, 21.0f, 210.0f, 2.77881f },  // ShroudL
    { 1288.0f, 561.0f, 482.0f, 557.0f, 2474.0f, 21.0f, 2.77593f },  // ShroudR
    { 407.0f, 935.0f, 440.0f, 460.0f, 0.0f, 0.0f, 1.00000f },  // Shafts
    { 0.0f, 1398.0f, 1574.0f, 414.0f, 268.0f, 1246.0f, 2.22173f },  // Lower
    { 1829.0f, 0.0f, 132.0f, 304.0f, 2332.0f, 1405.0f, 3.33333f },  // BladeR
    { 1577.0f, 1121.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1577.0f, 1424.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 1577.0f, 1657.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 0.0f, 1815.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 423.0f, 1815.0f, 176.0f, 143.0f, 1875.0f, 253.0f, 1.00000f },  // Visor
    { 602.0f, 1815.0f, 640.0f, 132.0f, 0.0f, 0.0f, 1.00000f },  // Strand0
    { 1245.0f, 1890.0f, 640.0f, 132.0f, 0.0f, 0.0f, 1.00000f },  // Strand1
    { 602.0f, 1950.0f, 640.0f, 132.0f, 0.0f, 0.0f, 1.00000f },  // Strand2
    { 1888.0f, 1890.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 423.0f, 1961.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1888.0f, 2021.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 2019.0f, 0.0f, 12.0f, 96.0f, 0.0f, 0.0f, 1.00000f },  // Beam
};
