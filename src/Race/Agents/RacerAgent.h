#pragma once

#include "CarAgent.h"
#include "DriverPolicy.h"
#include "RecoveryController.h"
#include <optional>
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

        // Hot Pursuit: a police car parks until the race director sets a chase target, then drives
        // the road toward it and goes straight for it at close range.
        void MakePolice(bool reverse = false);
        [[nodiscard]] bool Police() const { return m_police; }
        void SetChase(std::optional<glm::vec3> target, glm::vec3 velocity = {}) { m_chase = target; m_chaseVelocity = velocity; }
        [[nodiscard]] bool Chasing() const { return m_chase.has_value(); }
        [[nodiscard]] std::optional<glm::vec3> ChasingPosition() const { return m_chase; }
        // Arrested in Hot Pursuit: pull over and stay stopped for the rest of the race.
        void Retire() { m_retired = true; }
        [[nodiscard]] bool Retired() const { return m_retired; }

        std::vector<RaceContact> traffic;
        uint32_t m_futureVroadID = 0;
        glm::vec3 targetVroadPosition;

      private:
        void _Drive();
        void _Patrol();

        // AI state
        std::unique_ptr<DriverPolicy> m_driver{std::make_unique<TrackFollowingDriver>(Config::get().race.aiSkill)};
        RecoveryController m_recovery;

        // Identity and tracking
        uint32_t m_racerID = 0;
        bool m_police{}, m_retired{}, m_patrolReverse{};
        std::optional<glm::vec3> m_chase;
        glm::vec3 m_chaseVelocity{};
        std::vector<glm::vec4> m_obstacles;
        bool m_obstaclesGathered{};
        std::vector<std::vector<glm::vec4>> m_blockedSpans;
        std::mt19937 m_resetRandom;
    };
} // namespace OpenNFS
