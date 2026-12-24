#pragma once
#include "PcTrackId.h"
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <glm/glm.hpp>
#include <iterator>
#include <optional>
#include <vector>

namespace OpenNFS {
    // Where NFS III itself put its police, from the PS1 disc's ztrNNbeg.cop (Beginner) and ztrNNexp.cop (Expert).
    // Rows are road rows, the same on the PC track. Directions: 1 with the race, -1 against it, 0 side-on.
    struct PoliceScript {
        struct Spot { unsigned row{}; int direction{}; };
        struct Trap { unsigned row{}; int direction{}; glm::vec3 position{}, facing{}; };
        std::vector<Spot> patrols, roadblocks;
        std::vector<Trap> traps; // parked beside the road, waiting for someone
    };

    // The file: a count, then records of 32-bit integers led by their kind. 1 patrol: row, direction, 1, 1.
    // 2 roadblock: row, direction, 2, 0. 3 trap: row, direction, position and 3x3 orientation in 16.16, two more
    // numbers (50-80 and 90 or 96, not understood) and the row they watch.
    inline std::optional<PoliceScript> ParsePoliceScript(std::vector<char> const &bytes) {
        std::vector<std::int32_t> v(bytes.size() / 4);
        std::memcpy(v.data(), bytes.data(), v.size() * 4);
        if (v.empty() || v[0] <= 0 || v[0] > 1000) return std::nullopt;
        PoliceScript script;
        std::size_t at = 1;
        for (int k = 0; k < v[0]; ++k) {
            if (at >= v.size()) return std::nullopt;
            int const kind = v[at];
            std::size_t const size = kind == 1 || kind == 2 ? 5 : kind == 3 ? 18 : 0;
            if (!size || at + size > v.size() || v[at + 1] < 0 || std::abs(v[at + 2]) > 1) return std::nullopt;
            unsigned const row = unsigned(v[at + 1]);
            int const direction = v[at + 2];
            if (kind == 1) script.patrols.push_back({row, direction});
            else if (kind == 2) script.roadblocks.push_back({row, direction});
            else {
                // Game space mirrors X.
                auto number = [&](std::size_t i) { return float(v[at + i]) / 65536.f; };
                script.traps.push_back({row, direction, {-number(3), number(4), number(5)}, {-number(12), number(13), number(14)}});
            }
            at += size;
        }
        return at == v.size() ? std::optional(script) : std::nullopt;
    }

    // The released Empire City's script, for the parts of the road the alternate one shares.
    inline void MoveToAlternateEmpire(PoliceScript &script) {
        auto move = [](auto &spots) {
            std::erase_if(spots, [](auto &spot) {
                // Clear of the two junctions, where the road ahead is another one.
                if (spot.row < 335) return false;
                if (spot.row < 1161 - 281) return true;
                spot.row += 281;
                return false;
            });
        };
        move(script.patrols);
        move(script.roadblocks);
        move(script.traps);
    }

    // Nothing without the PS1 disc or on other tracks.
    inline std::optional<PoliceScript> LoadPoliceScript(std::filesystem::path const &ps1, std::string_view track, int pcTrack, bool expert) {
        constexpr char const *files[]{"00", "01", "03", "04", "16", "17", "19", "20", "02"}; // by PC track
        if (pcTrack < 0 || pcTrack > 8) return std::nullopt;
        std::ifstream file(ps1 / (std::string("ztr") + files[pcTrack] + (expert ? "exp.cop" : "beg.cop")), std::ios::binary);
        if (!file) return std::nullopt;
        auto script = ParsePoliceScript({std::istreambuf_iterator<char>(file), {}});
        if (script && track == "zzztr02b") MoveToAlternateEmpire(*script);
        return script;
    }
}
