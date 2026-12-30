// Written with cut-ins/nihilazanthis.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pBody, pHead, pWing, pSpikes, pMane, pCloud0, pRays, pArmL, pTailA, pCloud1, pMist0, pMist1, pMist2, pStarL, pOrb1, pBlade, pStarR, pFlameR, pOrb2, pOrb3, pArmR, pRound, pSmoke0, pSmoke1, pTail, pRibbon, pSpike, pTip, pHair, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1707.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 902.0f, 970.0f, 173.0f, 616.0f, 1.66741f },  // Body
    { 905.0f, 0.0f, 487.0f, 571.0f, 963.0f, 121.0f, 1.31622f },  // Head
    { 1395.0f, 0.0f, 529.0f, 555.0f, 1163.0f, 131.0f, 2.17580f },  // Wing
    { 1395.0f, 558.0f, 248.0f, 515.0f, 581.0f, 74.0f, 1.66532f },  // Spikes
    { 1646.0f, 558.0f, 202.0f, 379.0f, 1058.0f, 26.0f, 1.85644f },  // Mane
    { 905.0f, 574.0f, 341.0f, 310.0f, 0.0f, 0.0f, 1.61290f },  // Cloud0
    { 905.0f, 887.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 0.0f, 973.0f, 457.0f, 293.0f, 193.0f, 435.0f, 1.61269f },  // ArmL
    { 1646.0f, 940.0f, 384.0f, 292.0f, 101.0f, 1110.0f, 1.99740f },  // TailA
    { 460.0f, 973.0f, 322.0f, 273.0f, 0.0f, 0.0f, 1.61491f },  // Cloud1
    { 1208.0f, 1076.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 785.0f, 1190.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 0.0f, 1269.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1631.0f, 1235.0f, 205.0f, 205.0f, -128.0f, -128.0f, 1.24878f },  // StarL
    { 460.0f, 1249.0f, 304.0f, 181.0f, -290.0f, -129.0f, 1.61184f },  // Orb1
    { 767.0f, 1423.0f, 519.0f, 179.0f, -40.0f, -163.0f, 1.51445f },  // Blade
    { 1839.0f, 1235.0f, 166.0f, 166.0f, -104.0f, -104.0f, 1.25301f },  // StarR
    { 1289.0f, 1309.0f, 178.0f, 158.0f, 1161.0f, 703.0f, 1.85393f },  // FlameR
    { 423.0f, 1433.0f, 212.0f, 156.0f, -165.0f, -101.0f, 1.38679f },  // Orb2
    { 1470.0f, 1443.0f, 304.0f, 138.0f, -326.0f, -88.0f, 1.38816f },  // Orb3
    { 0.0f, 1502.0f, 323.0f, 131.0f, 1096.0f, 1024.0f, 1.61300f },  // ArmR
    { 1839.0f, 1404.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 638.0f, 1433.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 1289.0f, 1470.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 326.0f, 1605.0f, 1200.0f, 72.0f, 0.0f, 0.0f, 1.00000f },  // Tail
    { 1529.0f, 1584.0f, 420.0f, 72.0f, 0.0f, 0.0f, 1.00000f },  // Ribbon
    { 0.0f, 1636.0f, 300.0f, 46.0f, 0.0f, 0.0f, 1.00000f },  // Spike
    { 1529.0f, 1659.0f, 122.0f, 45.0f, -14.0f, -22.0f, 1.00000f },  // Tip
    { 1654.0f, 1659.0f, 360.0f, 40.0f, 0.0f, 0.0f, 1.00000f },  // Hair
};
