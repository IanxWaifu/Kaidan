// Written with cut-ins/geas.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pBody, pFarHorn, pClaw1, pClaw2, pClaw3, pClaw4, pClaw5, pBoltL1, pBoltL2, pBoltMain, pBoltR1, pBoltR2, pBoltTop, pBoltLow, pGlowHorns, pGlowLegs, pSmoke0, pSmoke1, pSmoke2, pRound, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1642.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 1558.0f, 751.0f, 190.0f, 9.0f, 1.33376f },  // Body
    { 1904.0f, 0.0f, 125.0f, 182.0f, 1703.0f, 179.0f, 1.33600f },  // FarHorn
    { 1561.0f, 0.0f, 340.0f, 444.0f, 207.0f, 195.0f, 1.00000f },  // Claw1
    { 640.0f, 1188.0f, 327.0f, 308.0f, 502.0f, 192.0f, 1.00000f },  // Claw2
    { 368.0f, 754.0f, 346.0f, 415.0f, 348.0f, 375.0f, 1.00000f },  // Claw3
    { 717.0f, 754.0f, 177.0f, 347.0f, 590.0f, 483.0f, 1.00000f },  // Claw4
    { 897.0f, 754.0f, 227.0f, 343.0f, 751.0f, 547.0f, 1.00000f },  // Claw5
    { 1388.0f, 1188.0f, 278.0f, 193.0f, 10.0f, 259.0f, 1.66906f },  // BoltL1
    { 1773.0f, 754.0f, 222.0f, 221.0f, 0.0f, 416.0f, 1.66667f },  // BoltL2
    { 0.0f, 754.0f, 365.0f, 431.0f, 205.0f, 585.0f, 1.66849f },  // BoltMain
    { 131.0f, 1511.0f, 113.0f, 107.0f, 1885.0f, 725.0f, 1.67257f },  // BoltR1
    { 323.0f, 1188.0f, 314.0f, 317.0f, 1696.0f, 805.0f, 1.66879f },  // BoltR2
    { 1669.0f, 1188.0f, 101.0f, 169.0f, 622.0f, 0.0f, 1.66337f },  // BoltTop
    { 1925.0f, 1188.0f, 110.0f, 137.0f, 877.0f, 898.0f, 1.66364f },  // BoltLow
    { 970.0f, 1188.0f, 415.0f, 242.0f, 703.0f, 5.0f, 2.22169f },  // GlowHorns
    { 1773.0f, 1188.0f, 149.0f, 139.0f, 1028.0f, 659.0f, 2.22819f },  // GlowLegs
    { 1127.0f, 754.0f, 320.0f, 320.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1450.0f, 754.0f, 320.0f, 320.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 0.0f, 1188.0f, 320.0f, 320.0f, 0.0f, 0.0f, 1.00000f },  // Smoke2
    { 0.0f, 1511.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
};
