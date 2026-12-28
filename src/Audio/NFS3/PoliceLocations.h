#pragma once
#include <span>

namespace OpenNFS::NFS3 {
    // Every place the police name on the nine PC tracks, exactly as nfs3.exe lists them (pointer table at
    // 0x560aa0). Rows are road rows; id is the speech slot for "at/by X" and id + 32 the one for
    // "near X" or "from X". Read from the original, not estimated: please do not hand-edit.
    struct PoliceLocation {
        // Spot: "near X" when outside it. Measured: "half a mile from X" when far. Zone: either wording.
        enum Kind : unsigned char { Spot, Measured, Zone };
        unsigned short start, end;
        Kind kind;
        unsigned char id;
    };
    inline constexpr PoliceLocation PoliceLocations0[]{ // Hometown
        {171, 224, PoliceLocation::Measured, 67}, {266, 274, PoliceLocation::Measured, 66},
        {322, 341, PoliceLocation::Measured, 64}, {409, 418, PoliceLocation::Spot, 72},
        {469, 491, PoliceLocation::Measured, 65}, {492, 555, PoliceLocation::Zone, 69},
        {556, 574, PoliceLocation::Measured, 65}, {602, 614, PoliceLocation::Spot, 70}, {622, 628, PoliceLocation::Spot, 71},
        {667, 700, PoliceLocation::Spot, 73}, {876, 911, PoliceLocation::Measured, 68},
    };
    inline constexpr PoliceLocation PoliceLocations1[]{ // Redrock Ridge
        {0, 7, PoliceLocation::Zone, 67}, {8, 16, PoliceLocation::Zone, 68}, {17, 25, PoliceLocation::Zone, 71},
        {26, 100, PoliceLocation::Spot, 73}, {101, 123, PoliceLocation::Zone, 74}, {124, 159, PoliceLocation::Spot, 73},
        {160, 169, PoliceLocation::Zone, 68}, {170, 178, PoliceLocation::Spot, 75}, {210, 314, PoliceLocation::Spot, 76},
        {362, 445, PoliceLocation::Spot, 77}, {446, 451, PoliceLocation::Spot, 69}, {551, 559, PoliceLocation::Spot, 90},
        {608, 641, PoliceLocation::Spot, 79}, {689, 693, PoliceLocation::Spot, 80}, {740, 781, PoliceLocation::Spot, 65},
        {853, 944, PoliceLocation::Spot, 81}, {969, 980, PoliceLocation::Measured, 64}, {1061, 1066, PoliceLocation::Spot, 82},
        {1103, 1236, PoliceLocation::Spot, 78}, {1235, 1242, PoliceLocation::Spot, 83}, {1342, 1350, PoliceLocation::Spot, 84},
        {1414, 1425, PoliceLocation::Spot, 70},
    };
    inline constexpr PoliceLocation PoliceLocations2[]{ // Atlantica
        {0, 1, PoliceLocation::Spot, 78}, {38, 66, PoliceLocation::Spot, 64}, {67, 120, PoliceLocation::Spot, 72},
        {121, 131, PoliceLocation::Spot, 73}, {237, 338, PoliceLocation::Spot, 67}, {343, 375, PoliceLocation::Spot, 75},
        {452, 505, PoliceLocation::Spot, 65}, {654, 697, PoliceLocation::Spot, 66}, {733, 756, PoliceLocation::Spot, 68},
        {772, 886, PoliceLocation::Spot, 76}, {929, 1066, PoliceLocation::Spot, 70}, {1154, 1189, PoliceLocation::Spot, 77},
        {1190, 1221, PoliceLocation::Spot, 71}, {1288, 1310, PoliceLocation::Spot, 79}, {1322, 1324, PoliceLocation::Spot, 78},
    };
    inline constexpr PoliceLocation PoliceLocations3[]{ // Rocky Pass
        {0, 42, PoliceLocation::Measured, 65}, {591, 651, PoliceLocation::Measured, 68}, {652, 673, PoliceLocation::Zone, 67},
        {674, 684, PoliceLocation::Zone, 69}, {685, 759, PoliceLocation::Zone, 67}, {760, 780, PoliceLocation::Zone, 70},
        {781, 818, PoliceLocation::Zone, 67}, {819, 838, PoliceLocation::Zone, 71}, {839, 889, PoliceLocation::Zone, 67},
        {890, 910, PoliceLocation::Zone, 64}, {911, 944, PoliceLocation::Zone, 67}, {945, 990, PoliceLocation::Spot, 72},
        {1050, 1069, PoliceLocation::Spot, 73}, {1169, 1260, PoliceLocation::Measured, 74},
        {1322, 1394, PoliceLocation::Spot, 66},
    };
    inline constexpr PoliceLocation PoliceLocations4[]{ // Country Woods
        {171, 224, PoliceLocation::Measured, 67}, {264, 271, PoliceLocation::Measured, 66},
        {300, 336, PoliceLocation::Spot, 75}, {353, 365, PoliceLocation::Spot, 76}, {383, 395, PoliceLocation::Spot, 77},
        {400, 406, PoliceLocation::Spot, 78}, {471, 509, PoliceLocation::Measured, 79},
        {595, 609, PoliceLocation::Measured, 80}, {791, 853, PoliceLocation::Measured, 81},
        {1021, 1061, PoliceLocation::Spot, 71}, {1111, 1140, PoliceLocation::Spot, 73},
        {1309, 1355, PoliceLocation::Measured, 68},
    };
    inline constexpr PoliceLocation PoliceLocations5[]{ // Lost Canyons
        {0, 7, PoliceLocation::Zone, 67}, {8, 16, PoliceLocation::Zone, 68}, {17, 25, PoliceLocation::Zone, 71},
        {26, 100, PoliceLocation::Spot, 73}, {101, 123, PoliceLocation::Zone, 74}, {124, 159, PoliceLocation::Spot, 73},
        {160, 169, PoliceLocation::Zone, 68}, {170, 178, PoliceLocation::Spot, 75}, {210, 314, PoliceLocation::Spot, 76},
        {362, 445, PoliceLocation::Spot, 77}, {446, 451, PoliceLocation::Spot, 69}, {485, 701, PoliceLocation::Spot, 88},
        {702, 904, PoliceLocation::Zone, 89}, {905, 912, PoliceLocation::Spot, 90}, {967, 1056, PoliceLocation::Spot, 87},
        {1057, 1082, PoliceLocation::Spot, 91}, {1083, 1487, PoliceLocation::Spot, 92}, {1488, 1559, PoliceLocation::Spot, 84},
        {1623, 1635, PoliceLocation::Spot, 70},
    };
    inline constexpr PoliceLocation PoliceLocations6[]{ // Aquatica
        {0, 1, PoliceLocation::Spot, 78}, {38, 66, PoliceLocation::Spot, 64}, {67, 120, PoliceLocation::Spot, 72},
        {121, 131, PoliceLocation::Spot, 73}, {181, 224, PoliceLocation::Spot, 82}, {255, 284, PoliceLocation::Spot, 83},
        {316, 361, PoliceLocation::Spot, 84}, {450, 498, PoliceLocation::Spot, 85}, {560, 722, PoliceLocation::Spot, 86},
        {746, 856, PoliceLocation::Spot, 81}, {857, 904, PoliceLocation::Spot, 87}, {905, 990, PoliceLocation::Spot, 81},
        {991, 1007, PoliceLocation::Spot, 88}, {1038, 1182, PoliceLocation::Spot, 70}, {1264, 1298, PoliceLocation::Spot, 77},
        {1299, 1327, PoliceLocation::Spot, 71}, {1398, 1418, PoliceLocation::Spot, 79}, {1432, 1433, PoliceLocation::Spot, 78},
    };
    inline constexpr PoliceLocation PoliceLocations7[]{ // The Summit
        {0, 42, PoliceLocation::Measured, 65}, {591, 651, PoliceLocation::Measured, 68}, {652, 673, PoliceLocation::Zone, 67},
        {674, 684, PoliceLocation::Zone, 69}, {685, 777, PoliceLocation::Zone, 67}, {778, 804, PoliceLocation::Zone, 77},
        {805, 940, PoliceLocation::Zone, 67}, {1081, 1139, PoliceLocation::Measured, 78},
        {1210, 1277, PoliceLocation::Spot, 79}, {1286, 1428, PoliceLocation::Spot, 80},
        {1463, 1480, PoliceLocation::Measured, 81}, {1551, 1632, PoliceLocation::Spot, 66},
    };
    inline constexpr PoliceLocation PoliceLocations8[]{ // Empire City
        {0, 77, PoliceLocation::Spot, 65}, {118, 178, PoliceLocation::Spot, 66}, {206, 213, PoliceLocation::Spot, 72},
        {214, 223, PoliceLocation::Spot, 67}, {224, 273, PoliceLocation::Zone, 74}, {274, 300, PoliceLocation::Spot, 67},
        {350, 383, PoliceLocation::Spot, 76}, {406, 419, PoliceLocation::Spot, 75}, {420, 429, PoliceLocation::Zone, 68},
        {430, 444, PoliceLocation::Spot, 75}, {445, 448, PoliceLocation::Zone, 70}, {449, 453, PoliceLocation::Zone, 82},
        {454, 467, PoliceLocation::Spot, 75}, {468, 473, PoliceLocation::Zone, 71}, {474, 486, PoliceLocation::Spot, 75},
        {487, 491, PoliceLocation::Zone, 84}, {492, 507, PoliceLocation::Spot, 75}, {508, 619, PoliceLocation::Spot, 73},
        {690, 741, PoliceLocation::Spot, 77}, {774, 809, PoliceLocation::Spot, 83}, {830, 838, PoliceLocation::Spot, 78},
        {868, 895, PoliceLocation::Spot, 79}, {927, 960, PoliceLocation::Spot, 80}, {974, 1120, PoliceLocation::Spot, 81},
        {1121, 1220, PoliceLocation::Spot, 64}, {1221, 1229, PoliceLocation::Spot, 65},
    };
    inline constexpr std::span<PoliceLocation const> PoliceLocations[]{
        PoliceLocations0, PoliceLocations1, PoliceLocations2, PoliceLocations3, PoliceLocations4,
        PoliceLocations5, PoliceLocations6, PoliceLocations7, PoliceLocations8,
    };

    // The place an officer at this row would name, and how far away it is in rows (0 inside it).
    struct NearestPlace {
        PoliceLocation const *place{};
        unsigned rows{};
        bool inside{};
        constexpr explicit operator bool() const { return place != nullptr; }
    };
    // 0x4c8550 (inside a stretch), then 0x4c8470 (nearer of the stretches either side).
    constexpr NearestPlace LocatePlace(int track, unsigned row) {
        NearestPlace best;
        if (track < 0 || track >= 9 || row == ~0u) return best; // custom track, or row unknown
        for (auto const &p : PoliceLocations[track]) {
            if (row >= p.start && row < p.end) return {&p, 0, true};
            unsigned const rows = row < p.start ? p.start - row : row - p.end;
            if (!best || rows <= best.rows) best = {&p, rows, false};
        }
        return best;
    }

    // High Stakes PC, location tables at 0x5ad058 and 0x5ad188.
    // TLOC slot zero is valid. Offset into the shared mixer's place range.
    inline constexpr PoliceLocation British12[]{
        {4, 8, PoliceLocation::Measured, 64 + 0},
        {35, 64, PoliceLocation::Measured, 64 + 1},
        {65, 130, PoliceLocation::Measured, 64 + 10},
        {160, 350, PoliceLocation::Measured, 64 + 3},
        {366, 452, PoliceLocation::Measured, 64 + 4},
        {569, 572, PoliceLocation::Measured, 64 + 5},
        {681, 682, PoliceLocation::Measured, 64 + 6},
        {711, 743, PoliceLocation::Measured, 64 + 7},
        {875, 889, PoliceLocation::Measured, 64 + 8},
        {890, 925, PoliceLocation::Measured, 64 + 9},
        {1066, 1069, PoliceLocation::Measured, 64 + 6},
    };
    inline constexpr PoliceLocation British14[]{
        {32, 74, PoliceLocation::Measured, 64 + 0},
        {116, 158, PoliceLocation::Measured, 64 + 1},
        {249, 301, PoliceLocation::Measured, 64 + 2},
        {330, 334, PoliceLocation::Measured, 64 + 1},
        {348, 426, PoliceLocation::Measured, 64 + 3},
        {515, 536, PoliceLocation::Measured, 64 + 4},
        {537, 538, PoliceLocation::Measured, 64 + 5},
        {540, 577, PoliceLocation::Measured, 64 + 4},
        {627, 720, PoliceLocation::Measured, 64 + 6},
        {767, 785, PoliceLocation::Measured, 64 + 7},
    };
    constexpr NearestPlace BritishPlace(unsigned bank, unsigned row) {
        std::span<PoliceLocation const> zones;
        if (bank == 12) zones = British12;
        if (bank == 14) zones = British14;
        for (auto const &p : zones)
            if (row >= p.start && row < p.end) return {&p, 0, true};
        return {};
    }
}
