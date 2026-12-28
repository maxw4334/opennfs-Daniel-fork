#pragma once

#include "CarAgent.h"
#include "DriverPolicy.h"
#include "BoxEscape.h"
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
        // Ordinary traffic: keeps to its lane at this speed (m/s), with the race or against it.
        void MakeTraffic(bool reverse, float cruise);
        [[nodiscard]] bool Police() const { return m_police; }
        // role: 0 aggressor (rear corner), 1 blocker (nose), 2+ flank; -1 tail only (rivals).
        void SetChase(std::optional<glm::vec3> target, glm::vec3 velocity = {}, int role = 0);
        // A unit whose nose is against a driver it has just ticketed backs off so they can leave.
        void GiveWay(std::optional<glm::vec3> driver) { m_giveWay = driver; }
        // Police writing a ticket, or a racer being given one: stands still until let go.
        void HoldStop(bool hold) { m_holdStop = hold; }
        // After a ticket: back on the road, clear of the cars that made the stop.
        void PutBack(float along);
        // After an arrest.
        bool OutOfTheWay() { return ParkAside(_Others()); }
        [[nodiscard]] bool Chasing() const { return m_chase.has_value(); }
        [[nodiscard]] std::optional<glm::vec3> ChasingPosition() const { return m_chase; }
        // Arrested in Hot Pursuit: pull over and stay stopped for the rest of the race.
        void Retire() { m_retired = true; }
        void Unretire() { m_retired = false; }
        [[nodiscard]] bool Retired() const { return m_retired; }

        // Hot Pursuit: the police are after this racer.
        void Hunted(bool hunted) { m_hunted = hunted; }
        // High Stakes' own racing AI can drive this car. It knows nothing of tickets, police boxes or flat tyres:
        // those stay with this driver, which says each tick who has the wheel.
        bool racingAI{};
        [[nodiscard]] bool LeftToRacingAI() const { return m_leftToRacingAI; }

        std::vector<RaceContact> traffic;
        uint32_t m_futureVroadID = 0;
        glm::vec3 targetVroadPosition;

      private:
        // rehearse: work out the whole-track plans without touching the controls.
        std::vector<glm::vec3> _Others() const;
        void _Drive(bool rehearse = false);
        bool m_rehearsed{};
        void _Patrol();
        // Police only: a cruiser pinned nose-first against a wall or rail backs out with opposite lock,
        // swinging its nose back toward the road (or its target), and is put back on the road after two
        // failed tries. Returns true while it is backing out (it owns the controls then).
        bool _PoliceUnstick(float seconds);
        float m_pinnedSeconds{}, m_stillSeconds{}, m_backingSeconds{}, m_pinnedSpeed{};
        unsigned m_backingTries{};
        glm::vec3 m_pinnedAnchor{}, m_backingAnchor{};

        // AI state
        std::unique_ptr<DriverPolicy> m_driver{std::make_unique<TrackFollowingDriver>(Config::get().race.aiSkill)};
        RecoveryController m_recovery;

        // Identity and tracking
        uint32_t m_racerID = 0;
        bool m_police{}, m_retired{}, m_patrolReverse{};
        std::optional<glm::vec3> m_chase, m_giveWay;
        bool m_holdStop{}, m_hunted{}, m_leftToRacingAI{};
        BoxEscape m_escape;
        bool _BreakOut(float seconds);
        float m_cruise{75.f / 3.6f};
        float m_waiting{};        // seconds behind something that does not move
        int m_patrolRow{-1};      // row the patrol lane was last chosen for
        float m_patrolShift{};    // metres off the usual lane, to pass pillars and islands
        bool m_patrolBlocked{};
        glm::vec3 m_chaseVelocity{};
        int m_chaseRole{};
        float m_chasePower{1.f}; // engine help while chasing
        std::vector<glm::vec4> m_obstacles;
        bool m_obstaclesGathered{};
        std::vector<std::vector<glm::vec4>> m_blockedSpans;
        std::mt19937 m_resetRandom;
    };
} // namespace OpenNFS
