#pragma once
#include "RaceTraffic.h"
#include "../../Physics/VehiclePhysics.h"
#include <Entities/TrackVRoad.h>
#include <algorithm>
#include <array>
#include <span>

namespace OpenNFS {
    enum class RacerState {
        TRACK_FOLLOWING,
        STUCK_REVERSING,
        RESETTING
    };
    struct DriverObservation {
        RacerState state{};
        float speedKmh{}, maximumSpeedKmh{};
        float wheelbase{2.6f}, maximumSteer{.6f};
        unsigned roadRow{}, reverseAttempts{};
        glm::vec3 position{}, forward{};
        std::span<LibOpenNFS::TrackVRoad const> road;
        std::array<float, 19> clearance{};
        bool explicitReverseGear{};
        Gear currentGear{Gear::NEUTRAL};
        unsigned driverId{};
        std::span<RaceContact const> traffic;
    };
    struct DriverDecision {
        VehicleControls controls;
        unsigned targetRow{};
        glm::vec3 targetPosition{};
        bool apply{};
    };
    class DriverPolicy {
      public:
        virtual ~DriverPolicy() = default;
        virtual DriverDecision Decide(DriverObservation const &observation) = 0;
    };
    // Distance-based pursuit and curvature speed planning. No game-specific
    // asset data or physics implementation is needed by this driver.
    class TrackFollowingDriver final : public DriverPolicy {
      public:
        // skill 0..1 scales cornering grip, braking and top speed (Easy ~0.3, Normal ~0.65, Hard 1).
        explicit TrackFollowingDriver(float skill = .65f) : m_skill(std::clamp(skill, 0.f, 1.f)) {}
        DriverDecision Decide(DriverObservation const &view) override {
            DriverDecision result;
            auto &controls = result.controls;
            if (view.state == RacerState::RESETTING || view.road.empty())
                return result;
            result.apply = true;
            constexpr unsigned LeftRay = 0, FrontLeftRay = 8, FrontRay = 9, FrontRightRay = 10, RightRay = 18;
            if (view.state == RacerState::STUCK_REVERSING) {
                float const left = view.clearance[LeftRay] + view.clearance[FrontLeftRay] * 3.f;
                float const right = view.clearance[RightRay] + view.clearance[FrontRightRay] * 3.f;
                float steer = std::clamp((right - left) / 20.f, -1.f, 1.f) * .5f;
                if (std::abs(steer) < .1f)
                    steer = view.reverseAttempts % 2 ? .3f : -.3f;
                controls.steeringAngle = steer;
                controls.accelerate = view.explicitReverseGear;
                controls.reverse = !view.explicitReverseGear;
                if (view.explicitReverseGear)
                    controls.gear = Gear::REVERSE;
                return result;
            }
            // Stable per grid slot. A late braker need not be the fastest in bends.
            auto trait = [&](unsigned stride) {
                return view.driverId ? (int((view.driverId * stride) % 11) - 5) / 5.f : 0.f;
            };
            // NFS3 rivals use more of the available grip. Leave the generic
            // follower and its speed limits alone.
            bool const racing = view.driverId && view.explicitReverseGear;
            float const pace = racing ? std::clamp((m_skill - .3f) / .7f, 0.f, 1.f) : 0.f;
            float const LateralAcceleration = (4.5f + 5.f * m_skill + 3.6f * pace + .85f * pace * (2.f - pace)) * (1.f + .105f * trait(7));
            float const BrakingAcceleration = (6.f + 4.f * m_skill) * (1.f + .14f * trait(3));
            float const CruiseSpeed = 90.f;                            // the car's own top speed limits first
            constexpr float MinimumLookahead = 5.f, MaximumLookahead = 24.f, LookaheadSeconds = .65f;
            constexpr float BendSampleSpacing = 8.f, PlanningDistance = 88.f;
            constexpr float FrontBumperClearance = 2.5f, RangefinderNoHit = 5.f;
            float const speed = std::max(0.f, view.speedKmh / 3.6f);
            auto flat = [](glm::vec3 v) { return glm::vec3(v.x, 0, v.z); };
            auto const forward = flat(view.forward);
            if (glm::dot(forward, forward) < .001f) {
                controls.brake = true;
                return result;
            }
            unsigned const count = static_cast<unsigned>(view.road.size());
            unsigned const row = view.roadRow % count;
            // The asset loader supplies a safe driving path independently of
            // the reference line used for road indexing and collision data.
            auto roadPoint = [&](unsigned index) { return view.road[index].position + view.road[index].drivingLineOffset; };
            auto const segment = roadPoint((row + 1) % count) - roadPoint(row);
            float const lengthSquared = glm::dot(segment, segment);
            float const fraction =
                lengthSquared > .001f ? std::clamp(glm::dot(view.position - roadPoint(row), segment) / lengthSquared, 0.f, 1.f) : 0.f;
            auto const origin = roadPoint(row) + fraction * segment;
            auto sample = [&](float distance, unsigned *target = nullptr) {
                auto start = origin;
                for (unsigned step = 0; step < count; ++step) {
                    unsigned const next = (row + step + 1) % count;
                    auto const end = roadPoint(next);
                    float const length = glm::length(end - start);
                    if (length > .001f && distance <= length) {
                        if (target)
                            *target = next;
                        return glm::mix(start, end, distance / length);
                    }
                    distance -= length;
                    start = end;
                }
                if (target)
                    *target = row;
                return origin;
            };
            float const lookahead = std::clamp(MinimumLookahead + speed * LookaheadSeconds, MinimumLookahead, MaximumLookahead);
            result.targetPosition = sample(lookahead, &result.targetRow);
            float trafficLimit = CruiseSpeed;
            if (view.driverId && glm::length(flat(segment)) > .01f) {
                // Intersect wall margins through the steering horizon. Unknown
                // widths leave the authored line untouched.
                float low = -4.f, high = 4.f;
                for (unsigned i = row;; i = (i + 1) % count) {
                    auto const &point = view.road[i];
                    if (glm::length(flat(point.right)) < .1f) {
                        low = high = 0;
                        break;
                    }
                    float bias = glm::dot(point.drivingLineOffset, glm::normalize(flat(point.right)));
                    low = std::max(low, std::min(0.f, 1.65f - glm::length(point.leftWall) - bias));
                    high = std::min(high, std::max(0.f, glm::length(point.rightWall) - 1.65f - bias));
                    if (i == result.targetRow) break;
                }
                if (glm::length(flat(view.road[row].right)) > .1f) {
                    auto right = glm::normalize(flat(view.road[row].right));
                    auto line = ChooseRaceLine(view.traffic, view.position, glm::normalize(flat(segment)), right,
                                               glm::dot(view.position - origin, right), 1.35f * trait(5), low, high, speed);
                    result.targetPosition += right * line.offset;
                    trafficLimit = line.speedLimit;
                }
            }
            auto const delta = flat(result.targetPosition - view.position);
            auto const facing = glm::normalize(forward);
            float const lateral = facing.z * delta.x - facing.x * delta.z;
            float const steer = std::atan2(2.f * view.wheelbase * lateral, std::max(glm::dot(delta, delta), 1.f));
            controls.steeringAngle = std::clamp(steer, -view.maximumSteer, view.maximumSteer);
            float const topSpeed = view.maximumSpeedKmh > 0 ? view.maximumSpeedKmh / 3.6f : CruiseSpeed;
            float const reserve = view.driverId ? .012f * (1.f + trait(8)) : 0.f;
            float const straight = std::min(1.f, .88f + .12f * m_skill + .05f * pace);
            float desiredSpeed = std::min(topSpeed * (straight - reserve), trafficLimit);
            // Plan far enough ahead to brake for a bend before reaching it.
            for (float distance = BendSampleSpacing; distance <= PlanningDistance; distance += BendSampleSpacing) {
                auto a = flat(sample(distance) - sample(distance - BendSampleSpacing));
                auto b = flat(sample(distance + BendSampleSpacing) - sample(distance));
                float const la = glm::length(a), lb = glm::length(b);
                if (la < .1f || lb < .1f)
                    continue;
                float const turn = std::acos(std::clamp(glm::dot(a, b) / (la * lb), -1.f, 1.f));
                float curvature = turn / ((la + lb) * .5f);
                // A single kink in a polygonal driving line need not force
                // braking for a hairpin. Check the longer arc too, retaining
                // the local estimate for sharp corners and direction changes.
                if (pace > 0 && turn > .025f && turn < .24f && distance >= 16.f) {
                    auto const p = flat(sample(distance) - sample(distance - 16.f));
                    auto const q = flat(sample(distance + 16.f) - sample(distance));
                    float const lp = glm::length(p), lq = glm::length(q);
                    if (lp > 14.f && lq > 14.f && (p.z*q.x - p.x*q.z) * (a.z*b.x - a.x*b.z) > 0) {
                        float const arc = std::acos(std::clamp(glm::dot(p,q)/(lp*lq), -1.f, 1.f)) / ((lp+lq)*.5f);
                        curvature = std::clamp(arc, curvature * (.85f - .15f * pace), curvature);
                    }
                }
                float const cornerSpeed = std::sqrt(LateralAcceleration / std::max(curvature, .001f));
                desiredSpeed = std::min(desiredSpeed, std::sqrt(cornerSpeed * cornerSpeed +
                                                                2 * BrakingAcceleration * std::max(0.f, distance - BendSampleSpacing)));
            }
            // Large heading errors need a slow turn, not full throttle toward a
            // target behind the car. Forward clearance also reserves braking room.
            if (glm::dot(delta, facing) < 1.f)
                desiredSpeed = std::min(desiredSpeed, 3.f);
            float const clearance = std::max(0.f, view.clearance[FrontRay] - FrontBumperClearance);
            // The short rangefinders report 5 m when no geometry was hit.
            if (view.clearance[FrontRay] < RangefinderNoHit)
                desiredSpeed = std::min(desiredSpeed, std::sqrt(2 * BrakingAcceleration * clearance));
            // Proportional pedals: ease off near the target instead of on/off pumping. Physics
            // models without analog input still get the digital flags.
            float const error = desiredSpeed - speed;
            bool const blocked = view.clearance[FrontRay] <= FrontBumperClearance;
            controls.brake = blocked || error < -2.f;
            controls.accelerate = !controls.brake && error > 1.5f;
            controls.throttleAxis = blocked ? 0.f : std::clamp(error / (3.f - pace), 0.f, 1.f);
            if (view.driverId) {
                float const launch = std::clamp(1.f - speed / 24.f, 0.f, 1.f);
                controls.throttleAxis = *controls.throttleAxis * (1.f - launch * .07f * (1.f + trait(4)));
            }
            controls.brakeAxis = blocked ? 1.f : std::clamp(-error / 4.f, 0.f, 1.f);
            // Car::ApplyControls gives digital buttons priority over analog pedals.
            if (view.driverId && view.explicitReverseGear) {
                controls.accelerate = *controls.throttleAxis >= 1.f;
                controls.brake = *controls.brakeAxis >= 1.f;
            }
            if (view.explicitReverseGear && view.currentGear == Gear::REVERSE)
                controls.gear = Gear::GEAR_1;
            return result;
        }

      private:
        float m_skill;
    };
} // namespace OpenNFS
