#pragma once

#include "CarAgent.h"
#include "DriverPolicy.h"
#include "RecoveryController.h"
#include <random>
#include <vector>
#include <stdexcept>
#include <string>

namespace OpenNFS {
    struct RacerData {
        std::string name;
        std::string favouriteVehicle;
    };

    class RacerAgent final : public CarAgent {
      public:
        RacerAgent(RacerData const &racerData, std::shared_ptr<Car> const &car, std::shared_ptr<Track> const &raceTrack,
                   uint32_t racerID = 0);
        void Simulate(float seconds = 1.f / 32) override;
        RacerState State() const;
        void SetDriverPolicy(std::unique_ptr<DriverPolicy> policy);

        std::vector<RaceContact> traffic;
        uint32_t m_futureVroadID = 0;
        glm::vec3 targetVroadPosition;

      private:
        void _Drive();

        // AI state
        std::unique_ptr<DriverPolicy> m_driver{std::make_unique<TrackFollowingDriver>(Config::get().race.aiSkill)};
        RecoveryController m_recovery;

        // Identity and tracking
        uint32_t m_racerID = 0;
        std::vector<glm::vec4> m_obstacles;
        bool m_obstaclesGathered{};
        bool m_assistDecided{};
        std::vector<std::vector<glm::vec4>> m_blockedSpans;
        std::mt19937 m_resetRandom;
    };
} // namespace OpenNFS
