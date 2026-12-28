#pragma once
#include "TrackRecords.h"
#include <array>
#include <optional>
#include <vector>

// The race announcer of NFS III and High Stakes. Both games have the same lines in the same bank slots.
namespace OpenNFS::Announcer {
    enum class Line : unsigned {
        YourBestLap, LapRecord, FinalLap, ItsTheFinalLap, Lap2, Lap3, Lap4, Lap5, Lap6, Lap7,
        First, WonTheRace, Second, Third, Fourth, Fifth, Sixth, Seventh, Eighth, Last,
        BestTime, TopTen, BestLap, BestTimeAndLap, TopTenAndLap, Count
    };
    struct Slot { char const *bank; unsigned slot; };
    inline constexpr std::array<Slot, std::size_t(Line::Count)> Slots{{
        {"lapeng", 2}, {"lapeng", 4}, {"lapeng", 5}, {"lapeng", 6}, {"lapeng", 7}, {"lapeng", 8}, {"lapeng", 9}, {"lapeng", 10}, {"lapeng", 11}, {"lapeng", 12},
        {"lapeng", 16}, {"lapeng", 18}, {"lapeng", 19}, {"lapeng", 21}, {"lapeng", 23}, {"lapeng", 24}, {"lapeng", 25}, {"lapeng", 26}, {"lapeng", 27}, {"lapeng", 28},
        {"pgnorm", 0}, {"pgnorm", 1}, {"pgnorm", 2}, {"pgnorm", 3}, {"pgnorm", 4},
    }};

    // Crossing the line with `laps` done and at least one to go. `record` is the lap record from before this race.
    inline std::vector<Line> AtLap(std::vector<int> const &laps, int lapCount, std::optional<int> record) {
        std::vector<Line> lines;
        if (laps.empty() || int(laps.size()) >= lapCount) return lines;
        int const last = laps.back();
        bool own = laps.size() > 1;
        for (std::size_t i = 0; i + 1 < laps.size(); ++i) {
            own = own && last < laps[i];
            if (record && laps[i] < *record) record = laps[i]; // already announced
        }
        if (record && last < *record) lines.push_back(Line::LapRecord);
        else if (own) lines.push_back(Line::YourBestLap);
        int const next = int(laps.size()) + 1;
        if (next == lapCount) lines.push_back(last % 2 ? Line::FinalLap : Line::ItsTheFinalLap);
        else if (next <= 7) lines.push_back(Line(unsigned(Line::Lap2) + unsigned(next - 2)));
        return lines;
    }

    inline std::vector<Line> AtFinish(int position, int fieldSize, TrackRecords::Placed const &placed) {
        std::vector<Line> lines;
        if (fieldSize > 1 && position >= 1) {
            if (position == 1) lines.push_back(Line::WonTheRace);
            else if (position == fieldSize && fieldSize > 3) lines.push_back(Line::Last);
            else if (position <= 8) lines.push_back(Line(unsigned(Line::Second) + unsigned(position - 2)));
        }
        if (placed.bestTime) lines.push_back(placed.lapRecord ? Line::BestTimeAndLap : Line::BestTime);
        else if (placed.rank) lines.push_back(placed.lapRecord ? Line::TopTenAndLap : Line::TopTen);
        else if (placed.lapRecord) lines.push_back(Line::BestLap);
        return lines;
    }
}
