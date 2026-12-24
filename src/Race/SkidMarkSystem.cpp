#include "SkidMarkSystem.h"
#include <algorithm>
#include "../Physics/Car.h"
#include "Agents/CarAgent.h"
#include "NFS4/SkidMarkSimulation.h"
#include "NFS3/SkidMarkSimulation.h"

#include <glm/gtc/matrix_transform.hpp>

namespace OpenNFS {

    void WheelTrail::AddSegment(TrailSegment const &segment) {
        size_t const insertIdx = (headIndex + count) % MAX_SEGMENTS;

        if (count < MAX_SEGMENTS) {
            segments[insertIdx] = segment;
            ++count;
        } else {
            // Buffer is full, overwrite oldest
            segments[headIndex] = segment;
            headIndex = (headIndex + 1) % MAX_SEGMENTS;
        }
    }

    void WheelTrail::Clear() {
        headIndex = 0;
        count = 0;
        wasInContact = false;
        lastPosition = glm::vec3(0.0f);
        for (auto &seg : segments) {
            seg.valid = false;
        }
    }

    SkidMarkSystem::SkidMarkSystem() {
        // Reserve space for a reasonable number of vehicles
        m_vehicleTrails.reserve(8);
    }

    void SkidMarkSystem::Clear() {
        m_originalVehicles.clear();
        m_originalBlocks.clear();
        for (auto &vehicleTrail : m_vehicleTrails) {
            for (auto &wheelTrail : vehicleTrail.wheelTrails) {
                wheelTrail.Clear();
            }
        }
    }

    void SkidMarkSystem::InitializeOriginalVehicle(Car const &car, OriginalVehicleTrails &trails) {
        if (!trails.initialized) {
            // Original order is front-left, front-right, rear-right, rear-left.
            std::array<GLCarModel const *, 4> const models{&car.leftFrontWheelModel, &car.rightFrontWheelModel,
                &car.rightRearWheelModel, &car.leftRearWheelModel};
            for (unsigned wheel = 0; wheel < 4; ++wheel) {
                trails.dimensions[wheel] = {.18f, .19f, .19f};
                if (!models[wheel]->m_vertices.empty()) {
                    auto const [minimum, maximum] = Utils::GenDimensions(models[wheel]->m_vertices);
                    trails.dimensions[wheel] = (maximum - minimum) * .5f;
                }
            }
            trails.initialized = true;
        }
    }

    void SkidMarkSystem::UpdateNFS4(std::uint32_t tick, NFS4::RoadScene const &scene, Track const &track,
                                   std::vector<std::shared_ptr<CarAgent>> const &racers) {
        m_originalBlocks.resize(scene.blocks.size());
        m_originalVehicles.resize(racers.size());
        for (std::size_t racer = 0; racer < racers.size(); ++racer) {
            auto const &car = *racers[racer]->vehicle;
            auto const *simulation = car.GetNFS4Simulation();
            if (!simulation) continue;
            auto &trails = m_originalVehicles[racer];
            InitializeOriginalVehicle(car, trails);
            auto const &state = simulation->state;
            for (unsigned wheel = 0; wheel < 4; ++wheel) {
                auto const &contact = state.wheelRoads[wheel];
                auto quad = NFS4::SampleWheelMark(state, scene, tick, wheel, trails.dimensions[wheel], trails.wheels[wheel]);
                if (quad && contact.block < track.Assets().trackBlocks.size()) {
                    auto origin = track.Assets().trackBlocks[contact.block].position;
                    origin.x = -origin.x; // Storage stays in original game coordinates.
                    m_originalBlocks[contact.block].Add(*quad, origin, m_markRandom);
                    if (onMark) onMark({0, contact.block, origin, *quad});
                }
            }
        }
    }

    void SkidMarkSystem::UpdateNFS3(Track const &track, std::vector<std::shared_ptr<CarAgent>> const &racers) {
        m_originalBlocks.resize(track.Assets().trackBlocks.size());
        m_originalVehicles.resize(racers.size());
        for (std::size_t racer = 0; racer < racers.size(); ++racer) {
            auto const &car = *racers[racer]->vehicle;
            auto const *simulation = car.GetNFS3Simulation();
            if (!simulation) continue;
            auto &trails = m_originalVehicles[racer];
            InitializeOriginalVehicle(car, trails);
            for (unsigned wheel = 0; wheel < 4; ++wheel) {
                auto quad = NFS3::SampleWheelMark(*simulation, wheel, trails.dimensions[wheel], trails.wheels[wheel]);
                if (!quad) continue;
                auto const row = simulation->WheelContacts()[wheel].row;
                for (std::size_t block = 0; block < track.Assets().trackBlocks.size(); ++block) {
                    auto const &source = track.Assets().trackBlocks[block];
                    if (row < source.virtualRoadStartIndex || row >= source.virtualRoadStartIndex + source.nVirtualRoadPositions) continue;
                    auto origin = source.position;
                    origin.x = -origin.x;
                    m_originalBlocks[block].Add(*quad, origin, m_markRandom);
                    if (onMark) onMark({0, unsigned(block), origin, *quad});
                    break;
                }
            }
        }
    }

    // Shows the first `count` of the marks. Only the blocks that gain or lose one change: the renderer uploads a changed
    // block anew, and touching all of them for every new mark made replays stutter wherever tyres slid.
    void SkidMarkSystem::Show(std::span<Mark const> marks, std::size_t count, std::size_t blocks) {
        if (m_originalBlocks.size() != blocks || m_marksOf.size() != blocks || m_marksKnown != marks.size()) {
            m_originalBlocks.assign(blocks, {});
            // Never a revision the renderer has seen, from the race itself or an earlier replay.
            static std::uint64_t shows = 0;
            ++shows;
            for (auto &block : m_originalBlocks) block.revision = shows << 40;
            m_marksOf.assign(blocks, {});
            for (std::size_t i = 0; i < marks.size(); ++i)
                if (marks[i].block < blocks) m_marksOf[marks[i].block].push_back(std::uint32_t(i));
            m_marksKnown = marks.size();
            m_marksShown = 0;
        }
        // The same picture for the same mark every time, or they would flicker while rewinding.
        struct { unsigned at{}; unsigned Next() const { return at * 2654435761u >> 16; } } pick;
        auto const add = [&](std::size_t i) {
            pick.at = unsigned(i);
            m_originalBlocks[marks[i].block].Add(marks[i].quad, marks[i].origin, pick);
        };
        count = std::min(count, marks.size());
        if (count > m_marksShown && count - m_marksShown < 2 * NFS4::SkidMarks::MarksPerBlock) {
            for (; m_marksShown < count; ++m_marksShown)
                if (marks[m_marksShown].block < blocks) add(m_marksShown);
            return;
        }
        // Backwards, or a long jump: the blocks concerned get the newest marks they had by then.
        std::vector<bool> changed(blocks);
        for (std::size_t i = std::min(count, m_marksShown); i < std::max(count, m_marksShown); ++i)
            if (marks[i].block < blocks) changed[marks[i].block] = true;
        for (std::size_t b = 0; b < blocks; ++b) {
            if (!changed[b]) continue;
            auto &block = m_originalBlocks[b];
            block.next = block.count = 0;
            ++block.revision;
            auto const &own = m_marksOf[b];
            auto const end = std::size_t(std::ranges::lower_bound(own, std::uint32_t(count)) - own.begin());
            for (std::size_t k = end - std::min(end, NFS4::SkidMarks::MarksPerBlock); k < end; ++k) add(own[k]);
        }
        m_marksShown = count;
    }

    // Legacy Bullet surface categories; original simulations use their surface tables above.
    SurfaceCategory SkidMarkSystem::MapSurfaceType(int const nfsSurfaceType) {
        switch (nfsSurfaceType) {
            case 0:
                return SurfaceCategory::ASPHALT;
            case 1:
                return SurfaceCategory::DIRT;
            case 2:
                return SurfaceCategory::GRASS;
            case 3:
                return SurfaceCategory::GRAVEL;
            case 4:
                return SurfaceCategory::SNOW;
            case 5:
                return SurfaceCategory::SAND;
            default:
                return SurfaceCategory::UNKNOWN;
        }
    }

    bool SkidMarkSystem::ShouldEmitSkidMark(std::shared_ptr<Car> const &car, int const wheelIndex) const {
        auto *vehicle = car->GetVehicle();
        if (!vehicle) {
            return false;
        }

        auto const &contact = vehicle->getWheelInfo(wheelIndex).m_raycastInfo;

        // Must be in contact with ground
        if (!contact.m_isInContact) {
            return false;
        }

        auto const &state = car->vehicleState;
        if (state.handbrake && (wheelIndex == 2 || wheelIndex == 3)) return true;
        if (state.gBrakingForce > 50.f && std::abs(car->GetSpeedKmHour()) > 5.f) return true;

        return false;
    }

    float SkidMarkSystem::CalculateSkidIntensity(std::shared_ptr<Car> const &car, int const wheelIndex) {
        auto const &vehicleState = car->vehicleState;

        if (vehicleState.handbrake && (wheelIndex == 2 || wheelIndex == 3)) {
            return 0.8f;
        }

        if (vehicleState.gBrakingForce > 50.0f) {
            return std::min(1.0f, vehicleState.gBrakingForce / 100.0f);
        }

        return 0.5f;
    }

    void SkidMarkSystem::ProcessVehicle(float const deltaTime, std::shared_ptr<CarAgent> const &racer, size_t const vehicleIndex) {
        // Ensure we have enough vehicle trail slots
        while (m_vehicleTrails.size() <= vehicleIndex) {
            VehicleTrails newTrails{};
            newTrails.vehicleID = static_cast<uint32_t>(m_vehicleTrails.size());
            m_vehicleTrails.push_back(newTrails);
        }

        auto &[wheelTrails, vehicleID] = m_vehicleTrails[vehicleIndex];
        auto car = racer->vehicle;
        auto *vehicle = car->GetVehicle();

        if (!vehicle || car->physicsModel != PhysicsModel::BULLET) {
            return;
        }

        float const tireHalfWidth = (car->assetData.physicsData.wheelWidth / 2) * m_tireHalfWidthMult;

        // Process each wheel
        for (int wheelIdx = 0; wheelIdx < 4; ++wheelIdx) {
            auto &wheelTrail = wheelTrails[wheelIdx];
            auto const &contact = vehicle->getWheelInfo(wheelIdx).m_raycastInfo;

            bool const shouldEmit = ShouldEmitSkidMark(car, wheelIdx);
            bool const isInContact = contact.m_isInContact;

            if (shouldEmit && isInContact) {
                // Get wheel position and axle direction
                glm::vec3 contactPos(contact.m_contactPointWS.x(), contact.m_contactPointWS.y(), contact.m_contactPointWS.z());
                glm::vec3 contactNormal(contact.m_contactNormalWS.x(), contact.m_contactNormalWS.y(), contact.m_contactNormalWS.z());
                glm::vec3 wheelAxle(contact.m_wheelAxleWS.x(), contact.m_wheelAxleWS.y(), contact.m_wheelAxleWS.z());

                // Check minimum distance from last segment
                float distFromLast = glm::length(contactPos - wheelTrail.lastPosition);

                if (!wheelTrail.wasInContact || distFromLast >= m_minSegmentDistance) {
                    // Create new segment
                    TrailSegment segment{};

                    // Calculate left and right positions using wheel axle direction
                    glm::vec3 axleNormalized = glm::normalize(wheelAxle);
                    segment.leftPosition = contactPos - axleNormalized * tireHalfWidth;
                    segment.rightPosition = contactPos + axleNormalized * tireHalfWidth;

                    // Add slight height offset above ground
                    segment.leftPosition += contactNormal * m_heightOffset;
                    segment.rightPosition += contactNormal * m_heightOffset;

                    segment.normal = contactNormal;
                    segment.age = 0.0f;
                    segment.intensity = CalculateSkidIntensity(car, wheelIdx);
                    segment.surface = MapSurfaceType(0);
                    segment.valid = true;

                    wheelTrail.AddSegment(segment);
                    wheelTrail.lastPosition = contactPos;
                }

                wheelTrail.wasInContact = true;
            } else {
                // Not emitting - mark gap in trail
                wheelTrail.wasInContact = false;
            }
        }
    }

    void SkidMarkSystem::AgeSegments(float const deltaTime) {
        for (auto &[wheelTrails, vehicleID] : m_vehicleTrails) {
            for (auto &wheelTrail : wheelTrails) {
                // Count valid segments after aging
                size_t newCount = 0;
                size_t newHead = wheelTrail.headIndex;
                bool foundFirst = false;

                for (size_t i = 0; i < wheelTrail.count; ++i) {
                    size_t const idx = (wheelTrail.headIndex + i) % WheelTrail::MAX_SEGMENTS;
                    auto &segment = wheelTrail.segments[idx];

                    if (segment.valid) {
                        segment.age += deltaTime;

                        if (segment.age >= m_lifetime) {
                            segment.valid = false;
                        } else {
                            if (!foundFirst) {
                                newHead = idx;
                                foundFirst = true;
                            }
                            ++newCount;
                        }
                    }
                }

                wheelTrail.headIndex = newHead;
                wheelTrail.count = newCount;
            }
        }
    }

    void SkidMarkSystem::Update(float const deltaTime, std::vector<std::shared_ptr<CarAgent>> const &racers) {
        // Process each vehicle
        for (size_t i = 0; i < racers.size(); ++i) {
            ProcessVehicle(deltaTime, racers[i], i);
        }

        // Age and cull old segments
        AgeSegments(deltaTime);
    }

} // namespace OpenNFS
