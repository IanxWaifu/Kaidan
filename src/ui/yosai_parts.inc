// Written with cut-ins/yosai.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pGirl, pWolf, pRim, pWhite, pRays, pDog, pFore2, pHind2, pWisp0, pWisp1, pWolfF1, pMist0, pMist1, pMist2, pHead, pDogF1, pTail, pFox, pWhiteF1, pRimh, pDogH2, pFoxL2, pRound, pHind1, pFoot, pWhiteH2, pWhiteF2, pSmoke0, pSmoke1, pDogF2, pDogH1, pWhiteH1, pLids, pFoxL1, pFlower, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 1670.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 864.0f, 885.0f, 343.0f, 32.0f, 1.19097f },  // Girl
    { 867.0f, 0.0f, 875.0f, 457.0f, 16.0f, 102.0f, 1.35086f },  // Wolf
    { 867.0f, 460.0f, 432.0f, 442.0f, 344.0f, 32.0f, 2.37963f },  // Rim
    { 1302.0f, 460.0f, 441.0f, 353.0f, 242.0f, 583.0f, 1.16327f },  // White
    { 1302.0f, 816.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 0.0f, 888.0f, 571.0f, 280.0f, 820.0f, 636.0f, 1.11033f },  // Dog
    { 1746.0f, 0.0f, 213.0f, 279.0f, 133.0f, 623.0f, 1.61502f },  // Fore2
    { 1605.0f, 816.0f, 303.0f, 255.0f, 1023.0f, 563.0f, 1.42904f },  // Hind2
    { 574.0f, 888.0f, 156.0f, 252.0f, 0.0f, 0.0f, 1.66667f },  // Wisp0
    { 733.0f, 905.0f, 156.0f, 252.0f, 0.0f, 0.0f, 1.66667f },  // Wisp1
    { 892.0f, 905.0f, 360.0f, 241.0f, 27.0f, 553.0f, 1.42778f },  // WolfF1
    { 1605.0f, 1074.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 892.0f, 1149.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 0.0f, 1171.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 1315.0f, 1119.0f, 164.0f, 215.0f, 700.0f, 14.0f, 1.00000f },  // Head
    { 1482.0f, 1119.0f, 95.0f, 195.0f, 944.0f, 863.0f, 1.17895f },  // DogF1
    { 423.0f, 1382.0f, 900.0f, 180.0f, 0.0f, 0.0f, 1.66667f },  // Tail
    { 1482.0f, 1317.0f, 537.0f, 169.0f, 582.0f, 86.0f, 1.08752f },  // Fox
    { 1326.0f, 1337.0f, 92.0f, 167.0f, 261.0f, 918.0f, 1.17391f },  // WhiteF1
    { 0.0f, 1404.0f, 115.0f, 150.0f, 700.0f, 14.0f, 1.42609f },  // Rimh
    { 118.0f, 1404.0f, 110.0f, 150.0f, 1134.0f, 859.0f, 1.17273f },  // DogH2
    { 231.0f, 1404.0f, 67.0f, 137.0f, 944.0f, 863.0f, 1.67164f },  // FoxL2
    { 1421.0f, 1489.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 1552.0f, 1489.0f, 430.0f, 127.0f, 1003.0f, 497.0f, 1.42791f },  // Hind1
    { 301.0f, 1404.0f, 82.0f, 125.0f, 785.0f, 842.0f, 1.10976f },  // Foot
    { 1326.0f, 1507.0f, 90.0f, 123.0f, 1134.0f, 859.0f, 1.43333f },  // WhiteH2
    { 301.0f, 1532.0f, 84.0f, 116.0f, 241.0f, 917.0f, 1.17857f },  // WhiteF2
    { 0.0f, 1557.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 113.0f, 1557.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 388.0f, 1565.0f, 118.0f, 73.0f, 870.0f, 880.0f, 1.17797f },  // DogF2
    { 509.0f, 1565.0f, 196.0f, 63.0f, 1119.0f, 832.0f, 1.17857f },  // DogH1
    { 708.0f, 1565.0f, 162.0f, 52.0f, 1119.0f, 832.0f, 1.42593f },  // WhiteH1
    { 873.0f, 1565.0f, 74.0f, 49.0f, 729.0f, 113.0f, 1.00000f },  // Lids
    { 950.0f, 1565.0f, 139.0f, 44.0f, 1119.0f, 832.0f, 1.66187f },  // FoxL1
    { 1985.0f, 1489.0f, 35.0f, 29.0f, 720.0f, 195.0f, 1.00000f },  // Flower
};
