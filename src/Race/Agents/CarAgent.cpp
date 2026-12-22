#include "CarAgent.h"
#include "RoadLocation.h"
#include "../RespawnSpot.h"
#include "../../Physics/NFS3/NFS3Simulation.h"

#include "../../Physics/Car.h"

namespace OpenNFS {
    CarAgent::CarAgent(AgentType const agentType, std::shared_ptr<Car> const &car, std::shared_ptr<Track> const &track)
        : vehicle(car), m_track(track), m_agentType(agentType) {
    }

    void CarAgent::ResetToIndexInTrackblock(int trackBlockIndex, int const posIndex, float const offset) {
        CHECK_F(offset <= 1.f, "Cannot reset to offset larger than +- 1.f on VROAD (Will spawn off track!)");

        // Can move this by trk[trackBlockIndex].nodePositions
        uint32_t nodeNumber{m_track->Assets().trackBlocks[trackBlockIndex].virtualRoadStartIndex};
        uint32_t nPositions{m_track->Assets().trackBlocks[trackBlockIndex].nVirtualRoadPositions};

        if (posIndex <= nPositions) {
            nodeNumber += posIndex;
        } else {
            // Advance the trackblock until we can get to posIndex
            int nExtra = posIndex - static_cast<int>(nPositions);
            while (true) {
                nodeNumber = m_track->Assets().trackBlocks[++trackBlockIndex].virtualRoadStartIndex;
                nPositions = m_track->Assets().trackBlocks[trackBlockIndex].nVirtualRoadPositions;
                if (nExtra < nPositions) {
                    nodeNumber += nExtra;
                    break;
                }
                nExtra -= static_cast<int>(nPositions);
            }
        }
        this->ResetToVroad(nodeNumber, offset);
    }

    void CarAgent::ResetToVroad(int const vroadIndex, float const offset) {
        CHECK_F(offset <= 1.f, "Cannot reset to offset larger than +- 1.f on VROAD (Will spawn off track!)");
        CHECK_F(vroadIndex < m_track->Assets().virtualRoad.size(), "Requested reset to vroad index: %d outside of num vroad chunks", vroadIndex);

        // Go and find the Vroad Data to reset to
        glm::vec3 vroadPoint{m_track->Assets().virtualRoad[vroadIndex].position + m_track->Assets().virtualRoad[vroadIndex].respawn};
        vroadPoint.y -= 0.1;
        glm::quat const carOrientation{glm::conjugate(glm::toQuat(
            glm::lookAt(vroadPoint, vroadPoint - m_track->Assets().virtualRoad[vroadIndex].forward, m_track->Assets().virtualRoad[vroadIndex].normal)))};
        // Offset horizontally across the right vector from center
        vroadPoint += offset * m_track->Assets().virtualRoad[vroadIndex].right;

        PlaceOnRoad(vroadPoint, carOrientation, static_cast<unsigned>(vroadIndex));
    }

    bool CarAgent::Unstick(float least, std::span<glm::vec3 const> others, bool along) {
        auto const &road = m_track->Assets().virtualRoad;
        std::span<NFS3::RoadRow const> rows;
        if (auto const *simulation = vehicle->GetNFS3Simulation()) rows = simulation->Roads();
        auto const spot = FindRespawn(road, rows, m_nearestVroadID, least, others, along);
        if (!spot) return false;
        auto const &point = road[spot->row];
        glm::vec3 const at = spot->position - glm::vec3(0, .1f, 0), heading = glm::vec3(point.forward) * (along ? 1.f : -1.f);
        PlaceOnRoad(at, glm::conjugate(glm::toQuat(glm::lookAt(at, at - heading, glm::vec3(point.normal)))), spot->row);
        return true;
    }

    void CarAgent::PlaceOnRoad(glm::vec3 position, glm::quat orientation, unsigned roadRow) {
        vehicle->SetPositionOnRoad(position, orientation);
        m_nearestVroadID = roadRow;
        m_hasRoadLocation = true;
        _UpdateTrackblockFromRoad();
    }

    void CarAgent::_UpdateRoadLocation() {
        auto const origin = vehicle->GetVehicleRigidBody()->getWorldTransform().getOrigin();
        m_nearestVroadID = LocateRoad(m_track->Assets().virtualRoad, {origin.x(), origin.y(), origin.z()},
                                     m_hasRoadLocation ? std::optional{m_nearestVroadID} : std::nullopt);
        m_hasRoadLocation = !m_track->Assets().virtualRoad.empty();
        _UpdateTrackblockFromRoad();
    }

    void CarAgent::_UpdateTrackblockFromRoad() {
        for (auto const &block : m_track->Assets().trackBlocks) {
            if (m_nearestVroadID >= block.virtualRoadStartIndex &&
                m_nearestVroadID - block.virtualRoadStartIndex < block.nVirtualRoadPositions) {
                m_nearestTrackblockID = block.id;
                return;
            }
        }
    }
} // namespace OpenNFS
