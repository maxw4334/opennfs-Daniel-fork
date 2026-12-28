#include <algorithm>
#include <array>
#include <set>
#include "RacerAgent.h"
#include "../PoliceStrength.h"
#include "../RespawnSpot.h"
#include "RoadManners.h"
#include "../../Util/Utils.h"

#include "../../Physics/Car.h"
#include "../../Physics/NFS3/NFS3Simulation.h"

namespace OpenNFS {
    RacerAgent::RacerAgent(RacerData const &racerData, std::shared_ptr<Car> const &car, std::shared_ptr<Track> const &raceTrack,
                           uint32_t racerID)
        : CarAgent(AgentType::AI, car, raceTrack), m_racerID(racerID), m_resetRandom(Config::get().race.opponents.seed + racerID) {
        name = racerData.name;
        this->vehicle = std::make_shared<Car>(car->assetData, car->assetPath);
        vehicle->physicsModel = Config::get().race.physicsModel;
    }

    void RacerAgent::SetDriverPolicy(std::unique_ptr<DriverPolicy> policy) {
        if (!policy)
            throw std::invalid_argument("Driver policy must not be null");
        if (vehicle->Model() == PhysicsModel::NFS4_PC)
            throw std::invalid_argument("Use the High Stakes race decision policy for original HS handling");
        m_driver = std::move(policy);
    }

    void RacerAgent::Simulate(float seconds) {
        // Update data required for track physics update
        this->_UpdateRoadLocation();

        // Original NFS4 decisions and handling run at simulation priorities,
        // independently of rendering frequency and this legacy controller.
        if (vehicle->physicsModel == PhysicsModel::NFS4_PC && !vehicle->ownDriver)
            return;

        m_leftToRacingAI = false;
        // Countdown time must not count as a stuck car. Keep policy ownership
        // outside the physics model so the original AI can replace this follower.
        if (vehicle->OriginalPhysics() && !vehicle->RaceRunning()) {
            // Every driver plans the whole track once. Done on first use, that fell in the middle of a race each
            // time another patrol joined a chase: a 20-30 ms frame.
            if (!m_rehearsed) {
                m_rehearsed = true;
                _Drive(true);
            }
            if (racingAI) { m_leftToRacingAI = true; return; }
            // The countdown holds the brake and neutral. Build revs before
            // first gear engages, just as a player holding the pedal can.
            if (vehicle->TicksToStart() <= 64) {
                VehicleControls launch{};
                launch.throttleAxis = .78f + .035f * float((m_racerID * 3) % 7);
                vehicle->ApplyControls(launch);
            }
            return;
        }

        // A parked police car waits on the shoulder with the brake on; it does not count as stuck.
        if (m_retired) {
            // Handbrake, not the brake pedal: in the NFS III automatic box, brake held at a standstill
            // selects reverse.
            VehicleControls parked;
            parked.handbrake = true;
            parked.brakeAxis = 0.f;
            parked.throttleAxis = 0.f;
            vehicle->ApplyControls(parked);
            return;
        }
        if (m_police || civilian) vehicle->SetYawAssist(0.f);
        if (m_police && m_giveWay && !m_chase) {
            auto const &body = vehicle->GetVehicleRigidBody()->getWorldTransform();
            auto offset = *m_giveWay - Utils::bulletToGlm(body.getOrigin());
            offset.y = 0;
            float const range = glm::length(offset);
            if (range < 11.f && glm::dot(offset, Utils::bulletToGlm(vehicle->GetVehicle()->getForwardVector())) > .4f * range) {
                VehicleControls back;
                back.gear = Gear::REVERSE;
                back.throttleAxis = .7f;
                vehicle->ApplyControls(back);
                return;
            }
        }
        if (m_holdStop && !m_chase) {
            VehicleControls stop;
            // Handbrake once slow: the brake pedal selects reverse at a standstill.
            if (std::abs(vehicle->GetSpeedKmHour()) > 12.f) stop.brakeAxis = .8f;
            else stop.handbrake = true;
            m_pinnedSeconds = m_backingSeconds = 0.f;
            vehicle->ApplyControls(stop);
            return;
        }
        if ((m_police || civilian) && _PoliceUnstick(seconds)) return;
        if (civilian || (m_police && !m_chase)) {
            _Patrol();
            return;
        }
        if (!m_police && !civilian && _BreakOut(seconds)) return;
        auto const &transform = vehicle->GetVehicleRigidBody()->getWorldTransform();
        auto const previous = m_recovery.State();
        if (previous == RacerState::RESETTING) {
            // Repeated failed reversals can mean an obstruction at the road centre itself: end up past it, in the clear.
            bool const moved = m_recovery.Attempts() >= 3 && Unstick(8.f, _Others());
            if (!moved) ResetToVroad(m_nearestVroadID, static_cast<float>(m_resetRandom() / double(std::mt19937::max()) - .5));
            m_recovery.Reset(Utils::bulletToGlm(vehicle->GetVehicleRigidBody()->getWorldTransform().getOrigin()));
        } else {
            m_recovery.Update(Utils::bulletToGlm(transform.getOrigin()), vehicle->GetSpeedKmHour(), transform.getBasis().getColumn(1).y(),
                              seconds);
        }
        if (previous != m_recovery.State())
            LOG(DEBUG) << "Racer " << m_racerID << " recovery: " << magic_enum::enum_name(m_recovery.State());
        if (racingAI && !m_chase && m_recovery.State() == RacerState::TRACK_FOLLOWING && !vehicle->GetNFS4Simulation()->parameters.help.flatTyres) {
            m_leftToRacingAI = true;
            return;
        }
        _Drive();
    }

    bool RacerAgent::_BreakOut(float seconds) {
        auto const &road = m_track->Assets().virtualRoad;
        if (!m_hunted || road.empty() || m_recovery.State() == RacerState::RESETTING) { m_escape.Reset(); return false; }
        auto const position = Utils::bulletToGlm(vehicle->GetVehicleRigidBody()->getWorldTransform().getOrigin());
        auto const forward = Utils::bulletToGlm(vehicle->GetVehicle()->getForwardVector());
        auto const &point = road[m_nearestVroadID % road.size()];
        // Facing the wrong way there is more to sort out than a car in front.
        if (glm::dot(forward, glm::vec3(point.forward)) < .5f) { m_escape.Reset(); return false; }
        glm::vec3 right{point.right.x, 0, point.right.z};
        if (glm::length(right) < .1f) return false;
        right = glm::normalize(right);
        float const across = glm::dot(position - glm::vec3(point.position), right);
        auto const others = _Others();
        bool const was = m_escape.Active();
        auto const move = m_escape.Update(position, forward, glm::vec3(point.forward), vehicle->GetSpeedKmHour(), others, glm::length(glm::vec3(point.leftWall)) + across,
                                          glm::length(glm::vec3(point.rightWall)) - across, seconds);
        if (!move) return false;
        if (!was) LOG(DEBUG) << "Racer " << m_racerID << " boxed in: " << (move->reverse ? "backs up" : "pushes past");
        VehicleControls controls;
        float const lock = vehicle->assetData.physicsData.steeringClamp;
        controls.steeringAngle = -move->steer * lock;
        controls.brakeAxis = 0.f;
        controls.throttleAxis = move->reverse ? .9f : 1.f;
        controls.accelerate = !move->reverse || vehicle->OriginalPhysics();
        controls.reverse = move->reverse && !vehicle->OriginalPhysics();
        if (vehicle->OriginalPhysics()) {
            if (move->reverse) controls.gear = Gear::REVERSE;
            else if (vehicle->vehicleState.requestedGear < Gear::GEAR_1) controls.gear = Gear::GEAR_1;
        }
        vehicle->ApplyControls(controls);
        return true;
    }

    void RacerAgent::PutBack(float along) {
        m_escape.Reset();
        if (!Unstick(along, _Others())) ResetToVroad(m_nearestVroadID, 0.f);
        m_recovery.Reset(Utils::bulletToGlm(vehicle->GetVehicleRigidBody()->getWorldTransform().getOrigin()));
    }

    std::vector<glm::vec3> RacerAgent::_Others() const {
        std::vector<glm::vec3> cars;
        for (auto const &other : traffic) cars.push_back(other.position);
        return cars;
    }

    void RacerAgent::SetChase(std::optional<glm::vec3> target, glm::vec3 velocity, int role) {
        m_chase = target;
        m_chaseVelocity = velocity;
        m_chaseRole = role;
        // Pursuing police get extra drive force to close after a flyby: 80% while more than 40 m
        // behind, 25% once on the car (owner: cops must out-accelerate the player to catch up).
        // Patrols and rivals keep the original power.
        if (m_police)
            if (vehicle->OriginalPhysics()) {
                float power = 1.f;
                if (target) power = glm::distance(vehicle->carBodyModel.position, *target) > 40.f ? 1.f + 1.3f * PoliceStrength : 1.f + .45f * PoliceStrength;
                vehicle->SetDrivePower(power, target ? 1.6f : 1.f);
                m_chasePower = power;
                if (!target) vehicle->SetPursuitSpeed(0, 0);
            }
    }

    void RacerAgent::MakePolice(bool reverse) {
        m_patrolReverse = reverse;
        // Police drive at Hard and with the original's assisted grip: they are meant to be hard to
        // shake. (Rivals in the race stay on the player's physics.)
        m_police = true;
        m_driver = std::make_unique<TrackFollowingDriver>(1.f);
        vehicle->SetAssistedGrip(true);
        vehicle->SetLeastPull(4.f);
        vehicle->SetUndamaged(true); // ramming is their job
    }

    void RacerAgent::MakeTraffic(bool reverse, float cruise) {
        civilian = true;
        m_patrolReverse = reverse;
        m_cruise = cruise;
        // Loaded lorries could not pull away uphill.
        vehicle->SetLeastPull(2.5f);
        vehicle->SetUndamaged(true);
    }

    void RacerAgent::_Patrol() {
        // Police cruise their own right-hand lane, with the race (m_patrolReverse false) or against it,
        // until the race director gives them someone to chase.
        auto const &road = m_track->Assets().virtualRoad;
        if (road.size() < 20) return;
        int const n = int(road.size());
        int const row = int(m_nearestVroadID);
        int const step = m_patrolReverse ? -1 : 1;
        float const speed = vehicle->GetSpeedKmHour() / 3.6f;
        int const ahead = 3 + int(speed / 5.f);
        auto const &target = road[std::size_t(((row + step * ahead) % n + n) % n)];
        glm::vec3 right{target.right.x, 0, target.right.z};
        right = glm::length(right) > .1f ? glm::normalize(right) : glm::vec3(1, 0, 0);
        // Keep right of centre relative to the patrol's own direction of travel.
        int const targetRow = ((row + step * ahead) % n + n) % n;
        glm::vec3 const usual = target.position + target.drivingLineOffset + right * KeepRight(m_track->Assets(), std::size_t(targetRow), m_patrolReverse);
        // The nearest car in front in this lane. One that has stopped is driven round, below.
        glm::vec3 const place = Utils::bulletToGlm(vehicle->GetVehicleRigidBody()->getWorldTransform().getOrigin());
        glm::vec3 onward = glm::vec3(road[std::size_t(row)].forward) * float(step);
        onward.y = 0;
        onward = glm::length(onward) > .1f ? glm::normalize(onward) : glm::vec3(0, 0, 1);
        glm::vec3 const across{onward.z, 0, -onward.x};
        float gapLimit = 100.f;
        std::vector<glm::vec3> stopped;
        for (auto const &car : traffic) {
            auto const offset = car.position - place;
            float const front = glm::dot(offset, onward), beside = glm::dot(offset, across);
            if (std::abs(offset.y) > 4.f || front < 0.f || front > 70.f) continue;
            float const going = glm::dot(car.velocity, onward);
            if (std::abs(car.speed) < 2.f) stopped.push_back(car.position);
            if (std::abs(beside) > 2.3f) continue;
            // Two seconds behind it, or stopping short of one that is not moving on.
            gapLimit = std::min(gapLimit, going > 2.f ? going + (front - 10.f - going * 1.2f) * .5f : std::sqrt(std::max(0.f, 2.f * 4.f * (front - 11.f))));
        }
        gapLimit = std::max(0.f, gapLimit);
        m_waiting = gapLimit < 1.f && speed < 2.f ? m_waiting + 1.f / 32.f : 0.f;
        bool const lookAgain = m_waiting > 0.f && std::fmod(m_waiting, 1.f) < 1.f / 32.f;
        if (m_waiting > 12.f && !traffic.empty() && glm::distance(traffic.front().position, place) > 120.f) {
            m_waiting = 0.f; // boxed in, and the player is not there to see it
            if (Unstick(15.f, _Others(), !m_patrolReverse)) return;
        }
        // Round pillars, islands and barriers standing in that lane (Empire City): the nearest clear line to the one
        // being driven. Without this patrols ran into one pillar after another and were put back each time.
        if (auto const *rows = vehicle->RoadRows(); rows && (targetRow != m_patrolRow || lookAgain) && rows->size() == road.size()) {
            m_patrolRow = targetRow;
            auto const here = Utils::bulletToGlm(vehicle->GetVehicleRigidBody()->getWorldTransform().getOrigin());
            glm::vec3 const beyond = glm::normalize(glm::vec3(target.forward)) * float(step);
            float const body = vehicle->assetData.metadata.nfs3ModelHalfSize.x;
            float const wide = civilian ? std::max(1.5f, body + .6f) : 1.5f; // lorries are wide
            float const narrow = std::min(wide, body > .5f ? body + .25f : 1.25f);
            // Clear all the way from the car to the spot, and on along the road from there.
            auto clear = [&](float shift, float length, float half) {
                glm::vec3 const spot = usual + right * shift, way = spot - here;
                float const distance = glm::length(glm::vec2(way.x, way.z));
                for (auto const &car : stopped)
                    for (float t = 0; t <= 1.f; t += .1f)
                        if (glm::distance(glm::vec2(car.x, car.z), glm::vec2(here.x, here.z) + glm::vec2(way.x, way.z) * t) < 2.6f ||
                            glm::distance(glm::vec2(car.x, car.z), glm::vec2(spot.x, spot.z) + glm::vec2(beyond.x, beyond.z) * (length * t)) < 2.6f) return false;
                return distance > 1.f && ClearForCar(*rows, std::size_t(row), here, way, distance, half) &&
                       ClearForCar(*rows, std::size_t(targetRow), spot, beyond, length, half);
            };
            float const now = m_patrolShift;
            // Back to the usual lane when it is open, else a line near both the one being driven and the usual one: going
            // by the first alone, a car could end up on the far side of the road for good.
            bool found = clear(0.f, 24.f, wide);
            if (found) m_patrolShift = 0.f;
            else {
                std::array<float, 45> lines; // a split road's other half can be 20 m away
                for (std::size_t i = 0; i < lines.size(); ++i) lines[i] = float(i) - 22.f;
                std::ranges::sort(lines, {}, [&](float line) { return std::abs(line - now) + .8f * std::abs(line); });
                // Where the road narrows on one side and then the other, no line along it fits: then just to the spot,
                // and through a gap little wider than the car.
                for (auto const &[length, half] : {std::pair{24.f, wide}, {6.f, wide}, {0.f, wide}, {6.f, narrow}, {0.f, narrow}})
                    for (float const line : lines)
                        if (!found && clear(line, length, half)) { m_patrolShift = line; found = true; }
                if (!found) {
                    // Slowly along whichever stays clear the furthest.
                    float best = 0.f;
                    m_patrolShift = now * .5f;
                    for (float const line : lines) {
                        glm::vec3 const way = usual + right * line - here;
                        float const distance = glm::length(glm::vec2(way.x, way.z));
                        float reached = 1.5f;
                        while (reached < distance && ClearForCar(*rows, std::size_t(row), here, way, reached, narrow, reached)) reached += 1.5f;
                        if (reached > best + .1f) { best = reached; m_patrolShift = line; }
                    }
                }
            }
            m_patrolBlocked = !found;
            if (std::getenv("ONFS_PATROL_TRACE")) std::printf("patrol %u row %d shift %.0f -> %.0f %s\n", m_racerID, row, now, m_patrolShift, found ? "" : "nothing clear");
        }
        if (m_patrolBlocked) gapLimit = std::min(gapLimit, 5.f); // gently, whatever comes
        glm::vec3 const aim = usual + right * m_patrolShift;
        auto const position = Utils::bulletToGlm(vehicle->GetVehicleRigidBody()->getWorldTransform().getOrigin());
        glm::vec3 forward = Utils::bulletToGlm(vehicle->GetVehicle()->getForwardVector());
        forward.y = 0;
        forward = glm::length(forward) > .01f ? glm::normalize(forward) : glm::vec3(0, 0, 1);
        glm::vec3 delta = aim - position;
        delta.y = 0;
        float const lateral = forward.z * delta.x - forward.x * delta.z;
        float wheelbase = 2.6f;
        if (auto const *wheels = vehicle->GetVehicle(); wheels->getNumWheels() >= 4)
            wheelbase = std::max(1.f, std::abs(wheels->getWheelInfo(0).m_chassisConnectionPointCS.z() - wheels->getWheelInfo(2).m_chassisConnectionPointCS.z()));
        float const maxSteer = vehicle->assetData.physicsData.steeringClamp;
        VehicleControls controls;
        controls.steeringAngle = std::clamp(std::atan2(2.f * wheelbase * lateral, std::max(glm::dot(delta, delta), 1.f)), -maxSteer, maxSteer);
        // Slower into bends, by the road ahead and by how sharply it has to turn to reach its aim: heavy traffic on
        // full lock at 40 km/h ran wide into the wall.
        float const grip = civilian ? 2.5f : 4.f;
        float const turning = 2.f * std::abs(lateral) / std::max(glm::dot(delta, delta), 1.f);
        float const cruise = std::min({m_cruise, gapLimit, BendSpeed(road, std::size_t(row), step, grip), std::max(4.f, std::sqrt(grip * 1.3f / std::max(turning, 1e-4f)))});
        // The physics gives lorries so little lock that they could not follow a bend at walking pace.
        if (civilian)
            vehicle->SetYawAssist(speed > 1.f && glm::dot(delta, forward) > 0.f ? std::clamp(2.f * lateral / std::max(glm::dot(delta, delta), 1.f) * speed, -.9f, .9f) : 0.f);
        bool const facingAway = glm::dot(glm::normalize(delta + forward * .001f), forward) < 0.f;
        controls.throttleAxis = facingAway ? .35f : std::clamp((cruise - speed) / 4.f, 0.f, 1.f);
        controls.brakeAxis = speed > 3.f ? std::clamp((speed - cruise) / 6.f, 0.f, 1.f) : 0.f;
        // Waiting behind something on a slope: hold it there, or it rolls away backwards.
        if (civilian && cruise < .5f && speed < 3.f) { controls.throttleAxis = 0.f; controls.handbrake = true; }
        if (facingAway) controls.steeringAngle = lateral >= 0 ? maxSteer : -maxSteer; // turn round onto the patrol lane
        if (vehicle->OriginalPhysics() && vehicle->vehicleState.requestedGear == Gear::REVERSE) controls.gear = Gear::GEAR_1;
        vehicle->ApplyControls(controls);
    }

    bool RacerAgent::_PoliceUnstick(float seconds) {
        vehicle->SetPursuitSpeed(0, 0); // set again by _Drive
        float const PinnedSeconds = m_chase ? .4f : .75f;
        constexpr float BackingSeconds = 1.5f, PinnedKmh = 4.f;
        float const dt = std::clamp(seconds, 0.f, .25f);
        auto const &road = m_track->Assets().virtualRoad;
        if (road.size() < 20) return false;
        auto const position = Utils::bulletToGlm(vehicle->GetVehicleRigidBody()->getWorldTransform().getOrigin());
        glm::vec3 forward = Utils::bulletToGlm(vehicle->GetVehicle()->getForwardVector());
        forward.y = 0;
        if (glm::length(forward) < .01f) return false;
        forward = glm::normalize(forward);
        // Where the nose should point: at the chased car, or along the patrol's direction of travel.
        auto const &point = road[m_nearestVroadID % road.size()];
        glm::vec3 desired = glm::vec3(point.forward.x, 0, point.forward.z) * (m_patrolReverse && !m_chase ? -1.f : 1.f);
        if (m_chase) desired = glm::vec3(m_chase->x - position.x, 0, m_chase->z - position.z);
        if (m_chase && glm::length(desired) > 18.f) {
            // Whatever it ran into stands between it and the car: back toward the open road leading there, or it drives
            // straight into the same thing again.
            int const n = int(road.size()), way = glm::dot(desired, glm::vec3(point.forward.x, 0, point.forward.z)) >= 0.f ? 4 : -4;
            auto const &open = road[std::size_t((int(m_nearestVroadID % road.size()) + way + n) % n)];
            glm::vec3 const middle = open.position + open.drivingLineOffset + open.respawn;
            if (glm::vec3 const to{middle.x - position.x, 0, middle.z - position.z}; glm::length(to) > 4.f) desired = to;
        }
        if (glm::length(desired) < .01f) return false;
        desired = glm::normalize(desired);
        float const speed = std::abs(vehicle->GetSpeedKmHour());
        // Signed along the nose: a car rolling to a stop after backing out, then pulling away, is gaining all the while.
        float const onward = vehicle->GetSpeedKmHour();

        if (m_backingSeconds > 0.f) {
            m_backingSeconds -= dt;
            bool const aligned = glm::dot(forward, desired) > std::cos(glm::radians(35.f));
            // Back out for at least half a second, then stop once the nose points down the road again.
            if (m_backingSeconds <= 0.f || (aligned && m_backingSeconds < BackingSeconds - .5f)) {
                m_backingSeconds = 0.f;
                m_pinnedSeconds = m_stillSeconds = 0.f;
                m_pinnedAnchor = position;
                m_pinnedSpeed = onward;
                return false;
            }
            // Reversing swings the nose the opposite way to the steering, so steer away from the desired side.
            float const lateral = forward.z * desired.x - forward.x * desired.z;
            float const maxSteer = vehicle->assetData.physicsData.steeringClamp;
            VehicleControls controls;
            controls.steeringAngle = lateral >= 0.f ? -maxSteer : maxSteer;
            if (m_chase && !aligned)
                vehicle->SetYawAssist(lateral >= 0.f ? 1.6f : -1.6f);
            if (vehicle->OriginalPhysics()) {
                controls.gear = Gear::REVERSE;
                controls.accelerate = true;
                controls.throttleAxis = .8f;
            } else
                controls.reverse = true;
            controls.brakeAxis = 0.f;
            vehicle->ApplyControls(controls);
            return true;
        }

        // A chaser deliberately stopped behind a slow car is not pinned.
        bool const holding = m_waiting > 0.f || (m_chase && (glm::distance(position, *m_chase) < 14.f ||
                                         (glm::length(m_chaseVelocity) < 3.f && glm::distance(position, *m_chase) < 40.f)));
        // A car still gathering speed (a slow launch in first gear creeps at 3-4 km/h) is not pinned either:
        // against a wall the speed stays flat.
        if (holding || speed > PinnedKmh || glm::distance(position, m_pinnedAnchor) > 1.5f) {
            m_pinnedSeconds = m_stillSeconds = 0.f;
            m_pinnedAnchor = position;
            m_pinnedSpeed = onward;
        } else if (onward > m_pinnedSpeed + 1.f) {
            m_pinnedSeconds = 0.f;
            m_stillSeconds += dt;
            m_pinnedSpeed = onward;
        } else {
            m_pinnedSeconds += dt;
            m_stillSeconds += dt;
            m_pinnedSpeed = std::min(m_pinnedSpeed, onward);
        }
        if (glm::distance(position, m_backingAnchor) > 15.f) m_backingTries = 0; // got going again
        // Rocking against something for two seconds without getting anywhere counts too.
        if (m_pinnedSeconds < PinnedSeconds && m_stillSeconds < 2.f) return false;
        m_pinnedSeconds = m_stillSeconds = 0.f;
        if (m_backingTries >= 2) {
            // Still wedged after two tries: back onto the road at this row, facing its direction of travel.
            m_backingTries = 0;
            // Ten metres further along its direction of travel, past whatever held it and in a clear spot.
            if (!Unstick(10.f, _Others(), !(m_patrolReverse && !m_chase))) return false;
            m_recovery.Reset(Utils::bulletToGlm(vehicle->GetVehicleRigidBody()->getWorldTransform().getOrigin()));
            m_pinnedSeconds = -1.f; // settling onto the road
            m_pinnedAnchor = Utils::bulletToGlm(vehicle->GetVehicleRigidBody()->getWorldTransform().getOrigin());
            m_pinnedSpeed = 0.f;
            LOG(INFO) << (civilian ? "Traffic " : "Police ") << m_racerID << " wedged: put back on the road at row " << m_nearestVroadID;
            return false;
        }
        if (m_backingTries == 0) m_backingAnchor = position;
        ++m_backingTries;
        m_backingSeconds = BackingSeconds;
        LOG(INFO) << (civilian ? "Traffic " : "Police ") << m_racerID << " pinned: backing out (try " << m_backingTries << ") at row " << m_nearestVroadID
                  << ", " << speed << " km/h, gear " << int(vehicle->vehicleState.requestedGear) << ", heading dot "
                  << glm::dot(forward, desired) << (m_chase ? ", chasing" : m_patrolReverse ? ", patrol against race" : ", patrol");
        return true;
    }

    RacerState RacerAgent::State() const {
        return m_recovery.State();
    }

    void RacerAgent::_Drive(bool rehearse) {
        DriverObservation observation;
        if (auto const *roads = vehicle->RoadRows()) {
            observation.driverId = m_racerID;
            observation.traffic = traffic;
            if (!m_obstaclesGathered) {
                m_obstaclesGathered = true;
                std::set<void const *> seen;
                for (auto const &row : *roads) {
                    if (!row.obstacles || !seen.insert(row.obstacles.get()).second) continue;
                    // NFS3 physics space mirrors OpenNFS world space on X.
                    for (auto const &object : *row.obstacles)
                        m_obstacles.emplace_back(-object.position.x, object.position.y, object.position.z, object.radius + (object.type == NFS3::TrackObstacle::Pillar ? 1.5f : 0.f)); // bends are cut
                }
                // Solid or non-road floor polygons inside the walls (closed-off lanes, islands).
                auto const &rows = *roads;
                m_blockedSpans.resize(rows.size());
                for (std::size_t r = 0; r < rows.size(); ++r) {
                    auto const &row = rows[r];
                    float const cx = row.center[0] / 65536.f, cz = row.center[2] / 65536.f;
                    // NFS3 paved surfaces (those that squeal); others are verges, dirt or grass.
                    auto paved = [](unsigned surface) {
                        return surface == 1 || surface == 4 || surface == 7 || surface == 10 || surface == 11 || surface == 12;
                    };
                    // High Stakes numbers its surfaces differently (10 is Atlantica's grass) but says where the lanes are.
                    auto const &stakes = m_track->Assets().nfs4Collision;
                    float const lanes[2]{stakes ? LaneEdge(stakes->virtualRoad.at(r), true) : 0.f, stakes ? LaneEdge(stakes->virtualRoad.at(r), false) : 0.f};
                    auto middleOf = [&](auto const &polygon) {
                        float sum = 0;
                        for (auto const &v : polygon.vertices) sum += ((v.x - cx) * row.frame[0] + (v.z - cz) * row.frame[2]) * .25f;
                        return sum;
                    };
                    std::array<bool, 16> laneSurface{};
                    if (stakes)
                        for (auto const &polygon : row.polygons)
                            if (float const at = middleOf(polygon); at > -lanes[0] && at < lanes[1]) laneSurface[polygon.flags & 0xf] = true;
                    bool const hasPaving = stakes || std::any_of(row.polygons.begin(), row.polygons.end(),
                                                       [&](auto const &p) { return paved(p.flags & 0xf) && p.frame[4] >= .7f; });
                    for (auto const &polygon : row.polygons) {
                        unsigned const surface = polygon.flags & 0xf;
                        // Flat floor polygons only; walls and banks stand at the road limits anyway.
                        if (polygon.frame[4] < .7f) continue;
                        bool const solid = surface == 0 || surface == 0xe;
                        // Unpaved verges (Aquatica row 409: a grass shoulder with roadside objects) are
                        // avoided where the row has paving; the policy's 1.9 m margin is cut to ~1 m for flat ones.
                        static bool const allowVerges = std::getenv("ONFS_AI_VERGES") != nullptr;
                        float const off = stakes ? middleOf(polygon) : 0.f;
                        bool const roadway = stakes ? laneSurface[surface] || (off > -lanes[0] && off < lanes[1]) : paved(surface);
                        bool const verge = !allowVerges && !solid && hasPaving && !roadway;
                        if (!solid && !verge) continue;
                        float lo = 1e9f, hi = -1e9f;
                        glm::vec2 loPoint{}, hiPoint{};
                        for (auto const &v : polygon.vertices) {
                            float const lateral = (v.x - cx) * row.frame[0] + (v.z - cz) * row.frame[2];
                            if (lateral < lo) { lo = lateral; loPoint = {-v.x, v.z}; }
                            if (lateral > hi) { hi = lateral; hiPoint = {-v.x, v.z}; }
                        }
                        if (verge && polygon.frame[4] >= .95f) {
                            // Flat verges: shrink 0.9 m from each end (unless too narrow to matter). Banks
                            // keep the full margin (PC Rocky Pass row 338: a car climbed one and rolled).
                            if (hi - lo < 2.f) continue;
                            glm::vec2 const dir = (hiPoint - loPoint) / std::max(glm::length(hiPoint - loPoint), .001f);
                            loPoint += dir * .9f;
                            hiPoint -= dir * .9f;
                        }
                        if (hi > -row.leftLimit && lo < row.rightLimit)
                            m_blockedSpans[r].emplace_back(loPoint.x, loPoint.y, hiPoint.x, hiPoint.y);
                    }
                }
            }
            observation.obstacles = m_obstacles;
            observation.assistedGrip = vehicle->AssistedGrip();
            if (m_blockedSpans.size() == m_track->Assets().virtualRoad.size()) observation.blockedSpans = m_blockedSpans;
        }
        observation.state = m_recovery.State();
        observation.maximumSteer = vehicle->assetData.physicsData.steeringClamp;
        auto const *wheels = vehicle->GetVehicle();
        if (wheels->getNumWheels() >= 4)
            observation.wheelbase = std::max(1.f, std::abs(wheels->getWheelInfo(0).m_chassisConnectionPointCS.z() -
                                                           wheels->getWheelInfo(2).m_chassisConnectionPointCS.z()));
        observation.speedKmh = vehicle->GetSpeedKmHour();
        observation.maximumSpeedKmh = vehicle->assetData.physicsData.maxSpeed;
        observation.roadRow = m_nearestVroadID;
        observation.reverseAttempts = m_recovery.Attempts();
        observation.position = Utils::bulletToGlm(vehicle->GetVehicleRigidBody()->getWorldTransform().getOrigin());
        observation.forward = Utils::bulletToGlm(vehicle->GetVehicle()->getForwardVector());
        observation.road = m_track->Assets().virtualRoad;
        std::copy_n(vehicle->rangefinderInfo.rangefinders, observation.clearance.size(), observation.clearance.begin());
        observation.explicitReverseGear = vehicle->OriginalPhysics();
        observation.currentGear = vehicle->vehicleState.requestedGear;
        if (m_chase) {
            observation.chaseTarget = m_chase;
            observation.chaseVelocity = m_chaseVelocity;
            observation.chaseRole = m_chaseRole;
            observation.usePursuitBrakePlan = m_police; // GPT's whole-lap braking plan, forward pursuit only
        }
        if (rehearse && m_police) {
            observation.chaseTarget = observation.position + observation.forward * 30.f;
            observation.chaseRole = 0;
            observation.usePursuitBrakePlan = true;
        }
        auto const decision = m_driver->Decide(observation);
        if (rehearse) return;
        if (!decision.apply)
            return;
        if (m_recovery.State() == RacerState::TRACK_FOLLOWING) {
            m_futureVroadID = decision.targetRow;
            targetVroadPosition = decision.targetPosition;
        }
        if (m_police && m_chase)
            if (vehicle->OriginalPhysics()) {
                vehicle->SetYawAssist(decision.yawRate);
                vehicle->SetPursuitSpeed(decision.pursuitSpeed, decision.pursuitGain);
                // The extra chase power is for straights: feed it out of the car as it corners, or it runs wide.
                float const lateral = std::abs(decision.yawRate * observation.speedKmh / 3.6f);
                float const straight = std::clamp(1.f - lateral / 15.f, 0.f, 1.f);
                vehicle->SetDrivePower(1.f + (m_chasePower - 1.f) * straight, 1.6f);
            }
        vehicle->ApplyControls(decision.controls);
    }
} // namespace OpenNFS
