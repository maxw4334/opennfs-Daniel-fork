#pragma once
#include "RaceStanding.h"
#include <string>
#include <vector>

namespace OpenNFS {
    struct RacerResult {
        std::string name;
        bool player{};
        RaceStanding standing;
        std::vector<int> lapTicks;
        int tickets{};       // Hot Pursuit
        bool arrested{};
    };
    // Owns its data so it survives race/physics teardown and menu transitions.
    struct RaceResults {
        std::vector<RacerResult> racers;
        bool arrested{};      // Hot Pursuit: the player was arrested (third bust)
        int tickets{};        // Hot Pursuit tickets collected
        bool hotPursuit{};
        bool onDuty{};        // the player was the police: arrests and tickets are the ones they made
        int arrests{};
        int topTen{};          // 1 to 10: the player's place among their own best times on this track
        std::optional<int> lapRecordTicks, bestTimeTicks;
    };
}
