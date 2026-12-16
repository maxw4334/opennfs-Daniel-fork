#pragma once

#include "NFS3TrackAdapter.h"
#include <NFS3/NFS3Loader.h>
#include <filesystem>
#include <optional>
#include <string>

namespace OpenNFS::NFS3 {
    // Nine PS1 NFS III tracks share their road layout with a PC track row for row (centres within
    // 0.2 m). Where the PC game is installed, those races use the PC collision: its real walls, open
    // areas without walls (Empire City's crate passage), surfaces, posts and tunnel ceilings, instead
    // of the strips generated from the PS1 virtual road. Other PS1 tracks keep the strips.
    inline char const *PCTrackForPS1(std::string const &ps1Track) {
        struct Pair { char const *ps1, *pc; };
        static constexpr Pair pairs[]{{"zzztr00a", "trk000"}, {"zzztr00b", "trk004"}, {"zzztr01a", "trk001"},
                                      {"zzztr01b", "trk005"}, {"zzztr02a", "trk008"}, {"zzztr02b", "trk008"}, {"zzztr03a", "trk002"},
                                      {"zzztr03b", "trk006"}, {"zzztr04a", "trk003"}, {"zzztr04b", "trk007"}};
        for (auto const &pair : pairs)
            if (ps1Track == pair.ps1) return pair.pc;
        return nullptr;
    }

    // Returns road rows using PC collision wherever the PS1 layout matches a PC track (all rows for
    // the nine shared tracks, the shared stretches for Empire City's alternate), else nothing.
    inline std::optional<std::vector<RoadRow>> PCRoadsForPS1(std::string const &ps1Track, std::vector<RoadRow> const &ps1Rows,
                                                             std::filesystem::path const &pcTracks = "../resources/NFS_3/gamedata/tracks") {
        auto const *pc = PCTrackForPS1(ps1Track);
        std::error_code ec;
        if (!pc || !std::filesystem::is_directory(pcTracks / pc, ec)) return std::nullopt;
        try {
            auto const collision = LibOpenNFS::NFS3::Loader::LoadCollision((pcTracks / pc).string());
            if (!collision) return std::nullopt;
            auto pcRows = RoadsFromTrack(*collision);
            std::size_t const n = ps1Rows.size(), m = pcRows.size();
            if (!m) return std::nullopt;
            // Map each PS1 row to the PC row with the same centre. Index order first (whole-track
            // matches), then a search; Empire City's alternate layout shares only some stretches.
            auto same = [&](std::size_t i, std::size_t j) {
                double const dx = (double(pcRows[j].center[0]) - ps1Rows[i].center[0]) / 65536.0;
                double const dz = (double(pcRows[j].center[2]) - ps1Rows[i].center[2]) / 65536.0;
                return dx * dx + dz * dz <= 1.0;
            };
            std::vector<long> match(n, -1);
            for (std::size_t i = 0; i < n; ++i) {
                if (i > 0 && match[i - 1] >= 0 && same(i, (match[i - 1] + 1) % m)) { match[i] = (match[i - 1] + 1) % m; continue; }
                if (i < m && same(i, i)) { match[i] = long(i); continue; }
                for (std::size_t j = 0; j < m; ++j)
                    if (same(i, j)) { match[i] = long(j); break; }
            }
            // A row uses PC collision only well inside a run: 12 rows (~60 m) either side map to
            // consecutive PC rows. Where the alternate route leaves the PC road, the PC track blocks the
            // branch it never uses (a car stopped dead at Empire City alternate row 351), so
            // changeovers must happen on generated strips some way from the branch.
            auto consecutive = [&](std::size_t i) {
                for (int d = -12; d < 12; ++d) {
                    long const a = match[(i + n + d) % n], b = match[(i + n + d + 1) % n];
                    if (a < 0 || b < 0 || std::size_t(b) != (std::size_t(a) + 1) % m) return false;
                }
                return true;
            };
            std::vector<long> pcToPs1(m, -1);
            for (std::size_t i = 0; i < n; ++i) if (match[i] >= 0) pcToPs1[match[i]] = long(i);
            std::vector<RoadRow> rows = ps1Rows;
            std::size_t used = 0;
            for (std::size_t i = 0; i < n; ++i) {
                if (!consecutive(i)) continue;
                rows[i] = pcRows[match[i]];
                for (auto &neighbour : rows[i].extraNeighbours)
                    if (neighbour >= 0) neighbour = neighbour < long(m) ? int(pcToPs1[neighbour]) : -1;
                ++used;
            }
            if (used < n / 4) return std::nullopt;
            return rows;
        } catch (std::exception const &) {
            return std::nullopt;
        }
    }
} // namespace OpenNFS::NFS3
