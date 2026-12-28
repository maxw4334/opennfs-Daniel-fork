#pragma once
#include <string_view>

namespace OpenNFS::NFS3 {
    // Folder tag, FRD basename, legacy folder and menu label, in PC track order.
    struct PcRegion {
        std::string_view tag, name, folder, label;
        unsigned patrol, radio;
    };
    inline constexpr PcRegion PcRegions[]{
        {"trk000","tr00","hometown","hometown",0,0},
        {"trk001","tr01","redrock","redrockridge",2,1},
        {"trk002","tr02","atlantic","atlantica",3,2},
        {"trk003","tr03","rockypas","rockypass",4,3},
        {"trk004","tr04","country","countrywoods",0,0},
        {"trk005","tr05","lostcany","lostcanyons",2,1},
        {"trk006","tr06","aquatica","aquatica",3,2},
        {"trk007","tr07","summit","thesummit",4,3},
        {"trk008","tr08","empire","empirecity",0,8},
    };

    // PS1 uses paired routes per scenery set, not the PC circuit order.
    constexpr int DiscRoute(std::string_view id) {
        if (id.size()!=8 || id.substr(0,6)!="zzztr0" || id[6]<'0' || id[6]>'4' ||
            (id[7]!='a' && id[7]!='b')) return -1;
        constexpr int routes[][2]={{0,4},{1,5},{8,8},{2,6},{3,7}};
        return routes[id[6]-'0'][id[7]-'a'];
    }

    // The alternate Empire City (zzztr02b) leaves the released route after row 350 and joins it again at 1149, 281 rows
    // further on. The released track's row there, or -1 in between.
    constexpr int ReleasedEmpireRow(unsigned alternate) {
        return alternate < 350 ? int(alternate) : alternate >= 1149 && alternate < 1511 ? int(alternate) - 281 : -1;
    }

    constexpr int PcTrackIndex(std::string_view track) {
        char key[32]{};
        unsigned count = 0;
        for (char c : track) {
            if (c == ' ' || c == '_' || c == '-') continue;
            if (count == sizeof(key)) return -1;
            key[count++] = c >= 'A' && c <= 'Z' ? char(c + 'a' - 'A') : c;
        }
        auto const id = std::string_view(key, count);
        for (int i = 0; i < 9; ++i) {
            auto const &r = PcRegions[i];
            if (id == r.tag || id == r.name || id == r.folder || id == r.label) return i;
        }
        return DiscRoute(id);
    }
    constexpr int ResolvePcTrack(std::string_view tag, std::string_view name) {
        int const index = PcTrackIndex(tag);
        return index < 0 ? PcTrackIndex(name) : index;
    }
    // Lost Canyons' ruins lie in one huge cave: no sky from a little way into the entrance until just before daylight
    // shows ahead. The track's own fog goes black over the same rows.
    constexpr bool InsideCave(int track, int row) { return track == 5 && row >= 915 && row < 1072; }
    constexpr PcRegion const &RegionOrDefault(int index) {
        return PcRegions[index >= 0 && index < 9 ? index : 0];
    }
    constexpr unsigned PatrolSlot(std::string_view track) {
        return RegionOrDefault(PcTrackIndex(track)).patrol;
    }
    static_assert(PcTrackIndex("lostcany") == 5 && PatrolSlot("lostcany") == 2 && PatrolSlot("LostCany") == 2);
    static_assert(PatrolSlot("trk005") == 2 && PatrolSlot("tr02") == 3 && PatrolSlot("rockypas") == 4 && PatrolSlot("empire") == 0);
}
