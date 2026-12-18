#pragma once
#include <string_view>

namespace OpenNFS::NFS3 {
    // The PC loader stores tr02 in name and trk002 in tag.
    constexpr int PcTrackIndex(std::string_view track) {
        if ((track.size()==6 && track.starts_with("trk00")) ||
            (track.size()==4 && track.starts_with("tr0"))) {
            if (track.back()>='0' && track.back()<='8') return track.back()-'0';
        }
        return -1;
    }
    constexpr unsigned PatrolSlot(std::string_view track) {
        constexpr unsigned slots[]{0,2,3,4};
        int const index=PcTrackIndex(track);
        return index<0 ? 0 : slots[index%4];
    }
}
