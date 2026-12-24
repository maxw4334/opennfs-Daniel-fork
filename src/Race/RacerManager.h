#pragma once
#include "PoliceScript.h"

#include "../Physics/PhysicsManager.h"
#include "../Race/Agents/PlayerAgent.h"
#include "../Race/Agents/RacerAgent.h"
#include "../Scene/Track.h"
#include "Replay/Library.h"
#include "NFS4/AIRaceSimulation.h"
#include "NFS4/RaceRules.h"

#include <unordered_set>
#include <vector>

namespace OpenNFS {
    class RacerManager {
      public:
        explicit RacerManager(std::shared_ptr<PlayerAgent> const &playerAgent, PhysicsManager &physicsManager,
                              std::shared_ptr<Track> const &track, Replay::Header const *replay = nullptr);
        ~RacerManager();
        RacerManager(RacerManager const &) = delete;
        RacerManager &operator=(RacerManager const &) = delete;
        void Simulate(bool enabled = true, float seconds = 1.f/32);
        void SetHighStakesDecisionPolicy(NFS4::AIRaceSimulation::DecisionPolicy policy) {
            if (!m_nfs4Race || !policy) throw std::invalid_argument("High Stakes decision policy requires an active HS race");
            m_nfs4Race->decide = std::move(policy);
        }
        [[nodiscard]] std::vector<uint32_t> GetRacerResidentTrackblocks() const;
        [[nodiscard]] std::optional<RaceStanding> PlayerStanding() const {
            return m_nfs4Rules ? std::optional{m_nfs4Rules->Standing(0)} : std::nullopt;
        }
        [[nodiscard]] std::optional<RaceStanding> Standing(unsigned index) const {
            return m_nfs4Rules ? std::optional{m_nfs4Rules->Standing(index)} : std::nullopt;
        }
        [[nodiscard]] std::vector<int> LapTicks(unsigned index) const {
            return m_nfs4Rules ? m_nfs4Rules->LapTicks(index) : std::vector<int>{};
        }

        std::vector<std::shared_ptr<CarAgent>> racers;
        // Racers [0, competitors) race; any after them are Hot Pursuit police.
        std::size_t competitors{};
        // The last roadblockUnits racers are parked police used only for roadblocks (they patrol and chase in between).
        std::size_t roadblockUnits{};
        // Ordinary traffic comes last of all; police are racers [competitors, PoliceEnd()).
        std::size_t trafficCars{};
        std::optional<PoliceScript> policeScript; // the original game's own police positions
        [[nodiscard]] std::size_t PoliceEnd() const { return racers.size() - trafficCars; }
        // Police duty: where the player would have stood on the grid. The track's intro shots are framed around it.
        std::optional<glm::vec3> gridView;

      private:
        void _InitialisePlayerVehicle(std::shared_ptr<PlayerAgent> const &playerAgent, PhysicsManager &physicsManager);
        void _SpawnRacers(PhysicsManager &physicsManager);
        void _SpawnCast(PhysicsManager &physicsManager, Replay::Header const &replay);
        void _PlaceStartingGrid();
        void _PlaceOnDuty();
        void _SpawnPolice(PhysicsManager &physicsManager);
        void _SpawnTraffic(PhysicsManager &physicsManager);
        void _LoadRacerData(std::string const &jsonPath);

        PhysicsManager &m_physicsManager; // Outlives this manager and its callbacks.
        bool m_simulationEnabled{true};
        std::shared_ptr<Track> m_currentTrack;
        std::vector<RacerData> m_racerData;
        std::unique_ptr<NFS4::AIRaceSimulation> m_nfs4Race;
        std::unique_ptr<NFS4::RaceRules> m_nfs4Rules;
    };
} // namespace OpenNFS
