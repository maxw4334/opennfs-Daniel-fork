#pragma once
#include "../Race/RaceResults.h"
#include "../UI/UIManager.h"
#include <algorithm>
#include <format>

namespace OpenNFS {
    inline std::string RaceTimeText(int ticks) {
        int const hundredths = std::max(0, ticks) * 100 / 64;
        return std::format("{}:{:02}.{:02}", hundredths / 6000, (hundredths / 100) % 60, hundredths % 100);
    }

    inline void PopulateRaceResults(UIManager &ui, RaceResults const &results) {
        auto racers = results.racers;
        std::stable_sort(racers.begin(), racers.end(), [](auto const &a, auto const &b) {
            return a.standing.position < b.standing.position;
        });
        if (results.onDuty) {
            // The police car is not in the race.
            std::erase_if(racers, [](auto const &racer) { return racer.player; });
            int caught = 0;
            for (std::size_t i = 0; i < racers.size(); ++i) {
                racers[i].standing.position = int(i + 1);
                caught += racers[i].arrested;
            }
            ui.SetText("resultSummary", std::format("{} of {} racers arrested    By you: {} arrest{}, {} ticket{}", caught, racers.size(),
                results.arrests, results.arrests == 1 ? "" : "s", results.tickets, results.tickets == 1 ? "" : "s"));
            ui.SetText("resultLaps", "");
        }
        for (unsigned row = 0; row < 8; ++row) {
            std::string const id = "result" + std::to_string(row);
            for (auto column : {"Position", "Name", "Laps", "Best", "Total"}) ui.SetText(id + column, "");
            if (row >= racers.size()) continue;
            auto const &racer = racers[row];
            auto const &standing = racer.standing;
            ui.SetText(id + "Position", std::to_string(standing.position));
            ui.SetText(id + "Name", racer.player ? "YOU" : racer.name);
            ui.SetText(id + "Laps", std::format("{}/{}", racer.lapTicks.size(), standing.lapCount));
            ui.SetText(id + "Best", standing.bestLapTicks ? RaceTimeText(*standing.bestLapTicks) : "--:--.--");
            ui.SetText(id + "Total", racer.arrested ? "Arrested" : standing.finished ? RaceTimeText(standing.elapsedTicks) : "Unfinished");
            if (results.hotPursuit && !racer.player && racer.tickets > 0)
                ui.SetText(id + "Name", std::format("{}  ({} ticket{})", racer.name, racer.tickets, racer.tickets == 1 ? "" : "s"));
            if (racer.player) {
                ui.SetText("resultSummary", std::format("Position {} of {}    Total {}    Best lap {}",
                    standing.position, standing.fieldSize, RaceTimeText(standing.elapsedTicks),
                    standing.bestLapTicks ? RaceTimeText(*standing.bestLapTicks) : "--:--.--"));
                if (results.hotPursuit)
                    ui.SetText("resultSummary", results.arrested ? std::string("ARRESTED by the police")
                        : std::format("Position {} of {}    Total {}    Tickets {}", standing.position, standing.fieldSize,
                                      RaceTimeText(standing.elapsedTicks), results.tickets));
                std::string laps;
                for (std::size_t i = 0; i < racer.lapTicks.size(); ++i) {
                    if (!laps.empty()) laps += "     ";
                    laps += std::format("Lap {}: {}", i + 1, RaceTimeText(racer.lapTicks[i]));
                }
                if (results.topTen) laps += std::format("     No. {} of your ten best here", results.topTen);
                if (results.bestTimeTicks && results.lapRecordTicks)
                    laps += std::format("     Track best {}, lap {}", RaceTimeText(*results.bestTimeTicks), RaceTimeText(*results.lapRecordTicks));
                ui.SetText("resultLaps", laps);
            }
        }
    }
}
