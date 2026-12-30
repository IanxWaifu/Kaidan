// Written with cut-ins/sibylonetter.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pBody, pRibR, pRibL, pShafts, pRf1, pRth, pLf3, pPalmR, pLf2, pRays, pLf4, pPalmL, pRf2, pLf5, pLf1, pRf3, pMist0, pMist1, pMist2, pFore, pSmallL, pRound, pSmoke0, pSmoke1, pSmallR, pRfb, pRibbon, pThread, kParts
};
constexpr float kAtlasW = 2048.0f, kAtlasH = 2038.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 1010.0f, 1228.0f, 7.0f, 0.0f, 1.66634f },  // Body
    { 1013.0f, 0.0f, 201.0f, 600.0f, 1251.0f, 0.0f, 2.17910f },  // RibR
    { 1217.0f, 0.0f, 197.0f, 478.0f, 8.0f, 190.0f, 2.17766f },  // RibL
    { 1417.0f, 0.0f, 440.0f, 460.0f, 0.0f, 0.0f, 1.00000f },  // Shafts
    { 1417.0f, 463.0f, 407.0f, 423.0f, 581.0f, 576.0f, 1.35135f },  // Rf1
    { 1013.0f, 889.0f, 442.0f, 397.0f, 683.0f, 868.0f, 1.35068f },  // Rth
    { 1458.0f, 889.0f, 321.0f, 343.0f, 174.0f, 963.0f, 1.35202f },  // Lf3
    { 0.0f, 1231.0f, 301.0f, 338.0f, 1016.0f, 677.0f, 1.35216f },  // PalmR
    { 304.0f, 1231.0f, 294.0f, 336.0f, 215.0f, 901.0f, 1.35034f },  // Lf2
    { 601.0f, 1231.0f, 300.0f, 300.0f, 0.0f, 0.0f, 1.00000f },  // Rays
    { 1782.0f, 889.0f, 234.0f, 297.0f, 117.0f, 954.0f, 1.35043f },  // Lf4
    { 1782.0f, 1189.0f, 225.0f, 281.0f, 19.0f, 654.0f, 1.35111f },  // PalmL
    { 904.0f, 1289.0f, 566.0f, 280.0f, 443.0f, 708.0f, 1.35159f },  // Rf2
    { 1473.0f, 1235.0f, 166.0f, 275.0f, 13.0f, 955.0f, 1.35542f },  // Lf5
    { 1642.0f, 1473.0f, 361.0f, 255.0f, 251.0f, 824.0f, 1.35180f },  // Lf1
    { 304.0f, 1570.0f, 593.0f, 238.0f, 447.0f, 795.0f, 1.35245f },  // Rf3
    { 900.0f, 1572.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist0
    { 1323.0f, 1731.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist1
    { 900.0f, 1805.0f, 420.0f, 230.0f, 0.0f, 0.0f, 1.00000f },  // Mist2
    { 0.0f, 1572.0f, 220.0f, 207.0f, 1300.0f, 636.0f, 1.51818f },  // Fore
    { 1746.0f, 1731.0f, 234.0f, 193.0f, 30.0f, 411.0f, 1.61111f },  // SmallL
    { 0.0f, 1782.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.00000f },  // Round
    { 131.0f, 1782.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke0
    { 244.0f, 1811.0f, 110.0f, 110.0f, 0.0f, 0.0f, 1.00000f },  // Smoke1
    { 357.0f, 1811.0f, 183.0f, 107.0f, 1392.0f, 447.0f, 1.61202f },  // SmallR
    { 543.0f, 1811.0f, 282.0f, 87.0f, 650.0f, 786.0f, 1.51773f },  // Rfb
    { 357.0f, 1921.0f, 420.0f, 72.0f, 0.0f, 0.0f, 1.00000f },  // Ribbon
    { 828.0f, 1811.0f, 64.0f, 8.0f, 0.0f, 0.0f, 1.00000f },  // Thread
};
