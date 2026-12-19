#pragma once
#include <cstddef>
#include <string_view>

namespace OpenNFS::NFS3 {
    // The PC loader stores tr02 in name and trk002 in tag.
    // Installs also name the folders (modern patch / renamed copies): hometown, redrock, atlantic, rockypas,
    // country, lostcany, aquatica, summit, empire. Without these every named track fell back to Hometown's
    // cruiser and County dispatcher (owner capture, Lost Canyons). Case-insensitive.
    constexpr int PcTrackIndex(std::string_view track) {
        if ((track.size()==6 && track.starts_with("trk00")) ||
            (track.size()==4 && track.starts_with("tr0"))) {
            if (track.back()>='0' && track.back()<='8') return track.back()-'0';
        }
        constexpr std::string_view names[]{"hometown","redrock","atlantic","rockypas","country","lostcany","aquatica","summit","empire"};
        for (int i = 0; i < 9; ++i) {
            auto const &name = names[i];
            if (track.size() < name.size()) continue;
            bool same = true;
            for (std::size_t c = 0; c < name.size() && same; ++c) {
                char ch = track[c];
                if (ch >= 'A' && ch <= 'Z') ch = char(ch - 'A' + 'a');
                same = ch == name[c];
            }
            // "atlantica" and "rockypass" style longer spellings start with the 8-letter folder name.
            if (same) return i;
        }
        return -1;
    }
    constexpr unsigned PatrolSlot(std::string_view track) {
        constexpr unsigned slots[]{0,2,3,4};
        int const index=PcTrackIndex(track);
        return index<0 ? 0 : slots[index%4];
    }
    static_assert(PcTrackIndex("lostcany") == 5 && PatrolSlot("lostcany") == 2 && PatrolSlot("LostCany") == 2);
    static_assert(PatrolSlot("trk005") == 2 && PatrolSlot("tr02") == 3 && PatrolSlot("rockypas") == 4 && PatrolSlot("empire") == 0);
}
