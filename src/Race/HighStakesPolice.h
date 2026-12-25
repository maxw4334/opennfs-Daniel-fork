#pragma once
#include "PcTrackId.h"
#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace OpenNFS::HighStakes {
    // High Stakes keeps four patrol cars in traffic/pursuit, painted for the same regions as NFS III's, and pursuit
    // versions of its own cars with liveries for Germany, France and Britain. Which ran on which track is not decoded:
    // the nine tracks both games have get the car of the same region, the European ones the local livery.
    struct Beat {
        std::string_view patrol, livery;
        bool town{};
    };
    constexpr Beat BeatOf(std::string_view track) {
        constexpr std::array<std::string_view, 5> regions{"traffic/pursuit/caprice", "pdia", "traffic/pursuit/hatchbk", "traffic/pursuit/sedan", "traffic/pursuit/suv"};
        if (int const shared = NFS3::PcTrackIndex(track); shared >= 0)
            return {regions[NFS3::PcRegions[shared].patrol], "", shared == 0 || shared == 2 || shared == 6 || shared == 8};
        if (track == "germany") return {"pbmw", "germ", false};
        if (track == "france") return {"pbmw", "fran", false};
        if (track == "uk" || track == "hills") return {"pbmw", "uk", track == "uk"};
        if (track == "park" || track == "snowy") return {"traffic/pursuit/suv", "", false};
        if (track == "coastal") return {"traffic/pursuit/sedan", "", true};
        return {"traffic/pursuit/caprice", "", true};
    }

    // "pbmw@germ" is pbmw painted with germ.tga; cars without that livery keep their own paint.
    inline std::string Painted(std::string_view car, std::string_view livery) {
        return livery.empty() ? std::string(car) : std::string(car) + "@" + std::string(livery);
    }

    // Eight patrols: mostly the local car, two faster ones among them, as on NFS III's tracks.
    inline std::vector<std::string> PatrolCars(std::string_view track) {
        auto const beat = BeatOf(track);
        auto const local = Painted(beat.patrol, beat.livery), first = Painted("pcor", beat.livery), second = Painted("pp91", beat.livery);
        return {local, local, local, first, local, local, local, second};
    }

    inline std::vector<std::string> TrafficCars(std::string_view track) {
        if (track == "germany" || track == "france" || track == "uk" || track == "hills")
            return {"traffic/esedan", "traffic/hatchbk", "traffic/ebus", "traffic/wagon", "traffic/esemi", "traffic/sedan2", "traffic/esedan", "traffic/minivan"};
        if (track == "snowy") return {"traffic/suv", "traffic/pickup", "traffic/snowplow", "traffic/wagon", "traffic/sedan4", "traffic/semi", "traffic/minivan"};
        if (BeatOf(track).town) return {"traffic/sedan2", "traffic/bus", "traffic/hatchbk", "traffic/minivan", "traffic/sedan4", "traffic/wagon", "traffic/pickup", "traffic/suv", "traffic/semi"};
        return {"traffic/pickup", "traffic/suv", "traffic/truck50s", "traffic/watertrk", "traffic/wagon", "traffic/semi", "traffic/sedan4", "traffic/minivan"};
    }
}
