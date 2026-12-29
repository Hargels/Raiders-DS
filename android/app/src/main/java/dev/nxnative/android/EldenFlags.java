// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

/**
 * What the player has done in ELDEN RING, as the game keeps it in the save: one bit an event ("this grace is lit", "this foe is beaten", "this was picked up"). The bits lie in blocks of a thousand
 * (125 bytes, the first event the highest bit); which block comes where follows the world: the small numbers, the Land of Shadow's squares column by column, the Lands Between's, the dungeons.
 * That order is written here as its rule, found with ClayAmore's ER-Save-Lib and checked against it (EldenLandsJvmTest has its corners). No Android in here
 */
final class EldenFlags {
    private EldenFlags() {}
    static final int BYTES = 0x1BF99F;
    /** Of a map's ten blocks the seven a square of the open world has */
    private static final int[] SEVEN = {0, -1, 1, -1, 2, 3, -1, 4, 5, 6};
    // The Land of Shadow's squares: column and row of the first, how many upwards, the place of the first. The later ones lie in what the Lands Between's columns leave free, a pair or three to a column
    private static final int[][] SHADOW = {{41, 45, 5, 140}, {42, 39, 11, 175}, {43, 39, 18, 252}, {44, 37, 20, 378}, {45, 34, 23, 518}, {46, 34, 23, 679}, {47, 34, 23, 840}, {48, 34, 23, 1001}, {49, 35, 22, 1162}, {50, 35, 22, 1316}, {51, 35, 22, 1470}, {52, 35, 22, 1624}, {53, 37, 7, 1778}, {54, 56, 1, 1827}, {56, 53, 1, 1834}, {56, 54, 1, 2114}, {56, 55, 1, 2394}, {56, 56, 1, 2674}};
    // The dungeons: map (area and number), how many follow it, the place of the first; nine blocks each (0 to 5, 7 to 9)
    private static final int[][] BELOW = {{1000, 2, 11067}, {1100, 1, 11103}, {1105, 1, 11112}, {1110, 1, 11121}, {1200, 10, 11157}, {1300, 1, 11247}, {1400, 1, 11274}, {1500, 1, 11301}, {1600, 1, 11328}, {1700, 1, 11355}, {1800, 1, 11382}, {1900, 1, 11409}, {3500, 1, 11436}, {3920, 1, 11463},
            {3410, 6, 11607}, {4000, 1, 11697}, {4500, 3, 11706}, {3000, 21, 11787}, {3100, 16, 12057}, {3117, 6, 12201}, {3200, 3, 12327}, {3204, 1, 12354}, {3205, 1, 12372}, {3207, 2, 12381}, {3211, 1, 12399}, {2000, 2, 12417}, {2100, 3, 12453}, {2200, 1, 12489}, {2500, 1, 12507}, {2800, 1, 12561},
            {4001, 2, 12606}, {4100, 3, 12642}, {4200, 4, 12687}, {4300, 2, 12732},
            // (squares of the open world that hold more than one time or state of theirs)
            {124138, 1, 12867}, {124238, 1, 12876}, {124336, 1, 12885}, {124435, 1, 12894}, {124233, 1, 12903}, {124431, 1, 12912}, {123647, 1, 13137}, {123847, 1, 13146}, {123747, 2, 13155}, {123449, 1, 13173}, {123849, 1, 13182}, {124054, 1, 13407}, {124253, 1, 13416}, {124552, 1, 13425}, {125139, 1, 13677}, {125238, 1, 13686}, {115155, 1, 13947}, {125155, 1, 13956}, {115456, 1, 13965}, {125456, 1, 13974}, {125252, 2, 13983}, {125352, 1, 14001}, {124758, 1, 14010}, {124855, 1, 14019}, {114856, 1, 14028}, {124856, 1, 14037}, {124954, 1, 14046}, {125157, 1, 14055}, {225346, 1, 14217}, {225040, 1, 14226}, {224546, 1, 14235}, {224639, 1, 14244}, {224642, 1, 14253}, {224846, 1, 14262}, {225046, 1, 14271}, {225145, 1, 14280}, {224840, 1, 14289}};

    /** The place of a block of a thousand events, -1 for one the save does not keep */
    static int block(int b) {
        if (b < 0) return -1; if (b < 10) return b; if (b >= 60 && b <= 100) return b - 50; if (b > 100 && b < 1000) return b % 10 == 0 ? 51 + (b - 110) / 10 : -1;
        int d = b % 10, m = b / 10;
        if (b >= 1000000 && b < 1100000) { int x = m / 100 % 100, z = m % 100; return x < 30 || x > 62 || z < 29 || z > 64 || SEVEN[d] < 0 ? -1 : 1848 + (x - 30) * 280 + (z - 29) * 7 + SEVEN[d]; }
        if (b >= 2000000 && b < 2100000) {
            int x = m / 100 % 100, z = m % 100; if (SEVEN[d] < 0) return -1; for (int[] s : SHADOW) if (s[0] == x && z >= s[1] && z < s[1] + s[2]) return s[3] + (z - s[1]) * 7 + SEVEN[d];
            if (x == 53 && z >= 44 && z <= 56) return 2100 + (z - 44) * 280 + SEVEN[d]; if (x == 54 && z >= 37 && z <= 55) return 5740 + (z - 37) * 280 + SEVEN[d];
            if (x == 55 && z >= 39 && z <= 56) return 2107 + (z - 39) * 280 + SEVEN[d]; if (x == 56 && z >= 39 && z <= 52) return 7147 + (z - 39) * 280 + SEVEN[d]; return -1;
        }
        if (d != 6) for (int[] s : BELOW) if (m >= s[0] && m < s[0] + s[1]) return s[2] + (m - s[0]) * 9 + (d > 6 ? d - 1 : d);
        return -1;
    }
    static boolean on(byte[] save, int at, int event) {
        int b = event > 0 && at > 0 ? block(event / 1000) : -1; if (b < 0) return false; int k = event % 1000, i = b * 125 + k / 8; return i < BYTES && at + i < save.length && (save[at + i] >> 7 - k % 8 & 1) != 0;
    }
}
