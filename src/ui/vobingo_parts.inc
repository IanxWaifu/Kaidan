// Written with cut-ins/binghoul.png: where each piece of it is. Atlas x, y, w, h; the
// painting's x, y at its corner; painting pixels to one of the picture's.
enum Part {
    pBody, pTooth0, pTooth1, pTooth2, pTooth3, pTooth4, pTooth5, pTooth6, pTooth7, pTooth8, pTooth9, pTooth10, pTooth11, pTooth12, pTooth13, pTooth14, pTooth15, pShard0, pShard1, pShard2, pLetterB, pLetterI, pLetterN, pLetterG, pLetterO, pWhiteB, pWhiteI, pWhiteN, pWhiteG, pWhiteO, pSoftB, pSoftI, pSoftN, pSoftG, pSoftO, pGlowWhite, pGlowPink, pBoltL, pBoltTL, pBoltT, pBoltR, pBoltBR, pBoltBL, pBoltSL, pBoltSR, pRound, pStar, kParts
};
constexpr float kAtlasW = 2304.0f, kAtlasH = 1818.0f;
constexpr float kPart[kParts][7] = {
    { 0.0f, 0.0f, 1004.0f, 1176.0f, 11.0f, 118.0f, 1.0f },  // Body
    { 0.0f, 1691.0f, 180.0f, 124.0f, 107.0f, 850.0f, 1.0f },  // Tooth0
    { 2196.0f, 139.0f, 95.0f, 120.0f, 238.0f, 853.0f, 1.0f },  // Tooth1
    { 2025.0f, 824.0f, 76.0f, 131.0f, 335.0f, 826.0f, 1.0f },  // Tooth2
    { 819.0f, 1691.0f, 66.0f, 98.0f, 398.0f, 808.0f, 1.0f },  // Tooth3
    { 1381.0f, 824.0f, 122.0f, 175.0f, 267.0f, 928.0f, 1.0f },  // Tooth4
    { 483.0f, 1691.0f, 63.0f, 111.0f, 355.0f, 961.0f, 1.0f },  // Tooth5
    { 2196.0f, 0.0f, 91.0f, 136.0f, 430.0f, 902.0f, 1.0f },  // Tooth6
    { 888.0f, 1691.0f, 63.0f, 98.0f, 480.0f, 775.0f, 1.0f },  // Tooth7
    { 1338.0f, 1017.0f, 55.0f, 89.0f, 530.0f, 759.0f, 1.0f },  // Tooth8
    { 1396.0f, 1017.0f, 54.0f, 78.0f, 578.0f, 742.0f, 1.0f },  // Tooth9
    { 409.0f, 1691.0f, 71.0f, 113.0f, 519.0f, 892.0f, 1.0f },  // Tooth10
    { 758.0f, 1691.0f, 58.0f, 103.0f, 660.0f, 711.0f, 1.0f },  // Tooth11
    { 1911.0f, 824.0f, 111.0f, 135.0f, 680.0f, 692.0f, 1.0f },  // Tooth12
    { 549.0f, 1691.0f, 64.0f, 111.0f, 642.0f, 856.0f, 1.0f },  // Tooth13
    { 2216.0f, 824.0f, 74.0f, 124.0f, 700.0f, 822.0f, 1.0f },  // Tooth14
    { 1245.0f, 824.0f, 133.0f, 190.0f, 784.0f, 725.0f, 1.0f },  // Tooth15
    { 1245.0f, 1017.0f, 90.0f, 91.0f, 1015.0f, 380.0f, 1.0f },  // Shard0
    { 1453.0f, 1017.0f, 64.0f, 71.0f, 141.0f, 685.0f, 1.0f },  // Shard1
    { 2229.0f, 610.0f, 66.0f, 123.0f, 671.0f, 1038.0f, 1.0f },  // Shard2
    { 183.0f, 1691.0f, 110.0f, 121.0f, 254.0f, 387.0f, 1.0f },  // LetterB
    { 616.0f, 1691.0f, 68.0f, 106.0f, 373.0f, 353.0f, 1.0f },  // LetterI
    { 1669.0f, 824.0f, 118.0f, 144.0f, 466.0f, 284.0f, 1.0f },  // LetterN
    { 1844.0f, 610.0f, 124.0f, 128.0f, 608.0f, 226.0f, 1.0f },  // LetterG
    { 2104.0f, 824.0f, 109.0f, 129.0f, 749.0f, 175.0f, 1.0f },  // LetterO
    { 296.0f, 1691.0f, 110.0f, 121.0f, 254.0f, 387.0f, 1.0f },  // WhiteB
    { 687.0f, 1691.0f, 68.0f, 106.0f, 373.0f, 353.0f, 1.0f },  // WhiteI
    { 1790.0f, 824.0f, 118.0f, 144.0f, 466.0f, 284.0f, 1.0f },  // WhiteN
    { 1971.0f, 610.0f, 124.0f, 128.0f, 608.0f, 226.0f, 1.0f },  // WhiteG
    { 1732.0f, 610.0f, 109.0f, 129.0f, 749.0f, 175.0f, 1.0f },  // WhiteO
    { 816.0f, 1597.0f, 51.0f, 53.0f, 205.0f, 338.0f, 4.0f },  // SoftB
    { 870.0f, 1597.0f, 40.0f, 50.0f, 327.0f, 308.0f, 4.0f },  // SoftI
    { 643.0f, 1597.0f, 54.0f, 57.0f, 420.0f, 240.0f, 4.0f },  // SoftN
    { 757.0f, 1597.0f, 56.0f, 56.0f, 554.0f, 179.0f, 4.0f },  // SoftG
    { 700.0f, 1597.0f, 54.0f, 57.0f, 695.0f, 124.0f, 4.0f },  // SoftO
    { 1007.0f, 0.0f, 722.0f, 821.0f, -140.0f, -140.0f, 2.0f },  // GlowWhite
    { 995.0f, 1179.0f, 361.0f, 410.0f, -140.0f, -140.0f, 4.0f },  // GlowPink
    { 1359.0f, 1179.0f, 363.0f, 406.0f, -2.0f, 566.0f, 1.0f },  // BoltL
    { 0.0f, 1179.0f, 452.0f, 509.0f, 163.0f, -2.0f, 1.0f },  // BoltTL
    { 2031.0f, 1179.0f, 251.0f, 357.0f, 627.0f, -4.0f, 1.0f },  // BoltT
    { 643.0f, 1179.0f, 349.0f, 415.0f, 825.0f, 47.0f, 1.0f },  // BoltR
    { 1732.0f, 0.0f, 461.0f, 607.0f, 708.0f, 776.0f, 1.0f },  // BoltBR
    { 1725.0f, 1179.0f, 303.0f, 365.0f, 143.0f, 999.0f, 1.0f },  // BoltBL
    { 1007.0f, 824.0f, 235.0f, 290.0f, 60.0f, 259.0f, 1.0f },  // BoltSL
    { 455.0f, 1179.0f, 185.0f, 477.0f, 974.0f, 355.0f, 1.0f },  // BoltSR
    { 2098.0f, 610.0f, 128.0f, 128.0f, 0.0f, 0.0f, 1.0f },  // Round
    { 1506.0f, 824.0f, 160.0f, 160.0f, 0.0f, 0.0f, 1.0f },  // Star
};
// Each tooth: its root and its tip.
constexpr float kTooth[16][4] = {
    { 262.0f, 882.0f, 120.0f, 962.0f },
    { 310.0f, 872.0f, 250.0f, 966.0f },
    { 392.0f, 838.0f, 371.0f, 949.0f },
    { 438.0f, 826.0f, 415.0f, 898.0f },
    { 338.0f, 1078.0f, 288.0f, 934.0f },
    { 396.0f, 1058.0f, 369.0f, 965.0f },
    { 490.0f, 1012.0f, 446.0f, 909.0f },
    { 525.0f, 788.0f, 498.0f, 865.0f },
    { 565.0f, 772.0f, 555.0f, 841.0f },
    { 612.0f, 755.0f, 586.0f, 813.0f },
    { 556.0f, 986.0f, 540.0f, 897.0f },
    { 690.0f, 725.0f, 679.0f, 806.0f },
    { 758.0f, 706.0f, 687.0f, 822.0f },
    { 676.0f, 948.0f, 656.0f, 864.0f },
    { 738.0f, 930.0f, 704.0f, 827.0f },
    { 862.0f, 895.0f, 786.0f, 729.0f },
};
// Each gold letter: its middle, and how far down and right its dark spot is.
constexpr float kLetter[5][4] = {
    { 309.5f, 447.0f, 56.0f, 11.0f },
    { 407.5f, 406.5f, 58.0f, 13.0f },
    { 525.0f, 356.0f, 49.0f, 15.0f },
    { 669.5f, 290.5f, 41.0f, 19.0f },
    { 803.5f, 239.5f, 32.0f, 22.0f },
};
