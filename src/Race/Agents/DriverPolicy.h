#pragma once
#include "../PoliceStrength.h"
#include "CivilianTraffic.h"
#include "RaceTraffic.h"
#include "../../Physics/VehiclePhysics.h"
#include <Entities/TrackVRoad.h>
#include <algorithm>
#include <array>
#include <optional>
#include <span>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace OpenNFS {
    // Adjacent road polygons overlap once widened for car clearance. Otherwise
    // projecting out of one polygon can put the driver straight back into another.
    inline void MergeBlockedSpans(std::vector<glm::vec2> &spans) {
        if (spans.size() < 2) return;
        std::sort(spans.begin(), spans.end(), [](auto a, auto b) { return a.x < b.x; });
        std::size_t last = 0;
        for (std::size_t i = 1; i < spans.size(); ++i) {
            if (spans[i].x <= spans[last].y)
                spans[last].y = std::max(spans[last].y, spans[i].y);
            else spans[++last] = spans[i];
        }
        spans.resize(last + 1);
    }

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
        // Fixed collidable track objects (posts, poles) in world space: xyz and radius.
        std::span<glm::vec4 const> obstacles;
        // Per road row: solid or non-road floor polygons inside the walls (e.g. closed-off lanes),
        // as their two cross-road extremes in world space (x, z, x, z).
        std::span<std::vector<glm::vec4> const> blockedSpans;
        bool assistedGrip{}; // the car's physics gives it the original's x1.41 assisted grip
        // Hot Pursuit: where the chased car is (world space) and how it moves.
        std::optional<glm::vec3> chaseTarget;
        glm::vec3 chaseVelocity{};
        int chaseRole{};  // 0 aggressor, 1 blocker, 2+ flank, -1 tail only
        bool usePursuitBrakePlan{}; // opt in for forward pursuit only
    };
    struct DriverDecision {
        VehicleControls controls;
        unsigned targetRow{};
        glm::vec3 targetPosition{};
        float yawRate{}; // police steering help, radians/s, positive left; 0 for none
        float pursuitSpeed{}, pursuitGain{}; // police catch-up help: forward speed to reach (m/s) and how hard to pull (m/s2)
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
            if (!view.chaseTarget || view.state != RacerState::TRACK_FOLLOWING) m_turnSign = 0;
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
            // The racing line (below) keeps rivals off solid surfaces and posts, so Normal and Hard can
            // carry more of the car's grip: +15% / +30% over the centre-line driver.
            // The speed planner's curvature estimate is far more cautious than the NFS3 physics needs:
            // on PC Hometown Hard rivals planned for 3x the grip still hit nothing (141 -> 189 km/h
            // average). Normal and Hard plan 1.75x / 2.5x cornering and 1.3x / 1.6x braking; Easy unchanged.
            static float const latOverride = std::getenv("ONFS_AI_LAT") ? std::atof(std::getenv("ONFS_AI_LAT")) : 0.f;
            static float const brkOverride = std::getenv("ONFS_AI_BRK") ? std::atof(std::getenv("ONFS_AI_BRK")) : 0.f;
            float const latK = latOverride > 0 ? latOverride : 1.f + 1.5f * pace;
            float const brkK = brkOverride > 0 ? brkOverride : 1.f + .6f * pace;
            float const LateralAcceleration = latK * (4.5f + 5.f * m_skill + 3.6f * pace) * (1.f + .3f * pace) * (view.assistedGrip ? 1.25f : 1.f) * (1.f + .105f * trait(7));
            float const BrakingAcceleration = brkK * (6.f + 4.f * m_skill) * (1.f + .14f * trait(3));
            float const CruiseSpeed = 90.f;                            // the car's own top speed limits first
            constexpr float MinimumLookahead = 5.f, MaximumLookahead = 24.f, LookaheadSeconds = .65f;
            constexpr float BendSampleSpacing = 8.f, PlanningDistance = 88.f;
            constexpr float FrontBumperClearance = 2.5f, RangefinderNoHit = 5.f;
            float const speed = std::max(0.f, view.speedKmh / 3.6f);
            // Learn from contact: losing speed faster than the brakes can (a wall or kerb strike) marks
            // the stretch just behind as a spot to take 10% slower for the rest of the race.
            if (view.driverId && m_caution.size() == view.road.size() && m_lastSpeed - speed > 1.4f && m_lastSpeed > 15.f)
                for (int back = 0; back < 12; ++back) m_caution[(view.roadRow + view.road.size() - back) % view.road.size()] = 1;
            m_lastSpeed = speed;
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
            if (view.driverId && m_racingLine.size() != count) BuildRacingLine(view.road, view.obstacles, view.blockedSpans);
            if (view.driverId && m_caution.size() != count) m_caution.assign(count, 0);
            auto lineOffset = [&](unsigned index) {
                auto offset = view.road[index].drivingLineOffset;
                if (index < m_racingLine.size()) offset += m_racingLine[index];
                return offset;
            };
            bool const rival = racing && !view.chaseTarget;
            auto roadPoint = [&](unsigned index) { return view.road[index].position + lineOffset(index); };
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
                auto bounds = [&](unsigned i) -> std::optional<glm::vec2> {
                    auto const &point = view.road[i];
                    if (glm::length(flat(point.right)) < .1f) return std::nullopt;
                    float bias = glm::dot(lineOffset(i), glm::normalize(flat(point.right)));
                    glm::vec2 room{std::max(-4.f, std::min(0.f, 1.65f - glm::length(point.leftWall) - bias)),
                                   std::min(4.f, std::max(0.f, glm::length(point.rightWall) - 1.65f - bias))};
                    // Keep a pass on the same side of posts and closed lanes as the planned line.
                    if ((rival || view.chaseTarget) && i < m_passBounds.size()) {
                        room.x = std::max(room.x, m_passBounds[i].x);
                        room.y = std::min(room.y, m_passBounds[i].y);
                    }
                    return room;
                };
                float low = -4.f, high = 4.f;
                for (unsigned i = row;; i = (i + 1) % count) {
                    auto const room = bounds(i);
                    if (!room) {
                        low = high = 0;
                        break;
                    }
                    low = std::max(low, room->x);
                    high = std::min(high, room->y);
                    if (i == result.targetRow) break;
                }
                if (glm::length(flat(view.road[row].right)) > .1f) {
                    auto right = glm::normalize(flat(view.road[row].right));
                    // Civilian cars are looked at on their own, further ahead and along the road.
                    m_field.clear();
                    m_civilians.clear();
                    for (auto const &car : view.traffic) {
                        if (!car.Civilian()) { m_field.push_back(car); continue; }
                        int rows = int(car.row % count) - int(row);
                        if (rows > int(count) / 2) rows -= int(count);
                        if (rows < -int(count) / 2) rows += int(count);
                        if (rows < -4 || rows > 60) continue;
                        unsigned at = car.row % count;
                        if (std::abs(car.position.y - view.road[at].position.y) > 5.f || glm::length(flat(view.road[at].right)) < .1f) continue;
                        auto side = [&](unsigned i) { return glm::normalize(flat(view.road[i].right)); };
                        auto length = [&](unsigned i) { return glm::distance(view.road[i].position, view.road[(i + 1) % count].position); };
                        float ahead = 0;
                        if (std::abs(rows) <= 3) ahead = glm::dot(flat(car.position - view.position), glm::normalize(flat(segment)));
                        else
                            for (int i = 0; i < std::abs(rows); ++i)
                                ahead += rows > 0 ? length((row + unsigned(i)) % count) : -length((row + count - unsigned(i) - 1) % count);
                        float const going = glm::dot(car.velocity, glm::normalize(flat(view.road[at].forward)));
                        auto const seconds = SecondsToMeet(ahead, going, speed);
                        if (!seconds || *seconds > 12.f) continue;
                        // It keeps its place across the road until they meet, further on or nearer.
                        float const place = glm::dot(flat(car.position - view.road[at].position - view.road[at].drivingLineOffset), side(at));
                        float travel = going * *seconds;
                        float const meet = ahead + travel;
                        for (float step; travel > 0 && travel > (step = std::max(.5f, length(at))) * .5f; travel -= step) at = (at + 1) % count;
                        for (float step; travel < 0 && -travel > (step = std::max(.5f, length((at + count - 1) % count))) * .5f; travel += step) at = (at + count - 1) % count;
                        auto const room = bounds(at);
                        if (!room) continue;
                        CivilianAhead seen{ahead, place - glm::dot(lineOffset(at) - view.road[at].drivingLineOffset, side(at)), going, car.halfWidth};
                        seen.low = room->x;
                        seen.high = room->y;
                        if (auto const nose = flat(forward); glm::length(nose) > .01f)
                            seen.Settle(meet - 4.f, lookahead, glm::dot(view.position - origin, right),
                                        std::clamp(glm::dot(glm::normalize(nose), right), -.7f, .7f), m_drift);
                        m_civilians.push_back(seen);
                    }
                    auto line = ChooseRaceLine(m_field, view.position, glm::normalize(flat(segment)), right,
                                               glm::dot(view.position - origin, right), 1.35f * trait(5), low, high, speed,
                                               rival ? pace * (.85f + .15f * trait(3)) : 0.f);
                    if (!m_civilians.empty()) {
                        auto const pass = PassCivilians(m_civilians, glm::dot(view.position - origin, right), line.offset, low, high, speed);
                        line = {pass.offset, std::min(line.speedLimit, pass.speedLimit)};
                    }
                    result.targetPosition += right * line.offset;
                    // How far off the chosen line the car really runs, allowing for the time a change of lane takes.
                    m_aimed += (line.offset - m_aimed) * .06f;
                    m_drift += (std::clamp(glm::dot(view.position - origin, right) - m_aimed, -8.f, 8.f) - m_drift) * .1f;
                    // Police in pursuit do not queue behind traffic.
                    if (!view.chaseTarget) trafficLimit = line.speedLimit;
                }
            }
            auto const delta = flat(result.targetPosition - view.position);
            auto const facing = glm::normalize(forward);
            float const lateral = facing.z * delta.x - facing.x * delta.z;
            float const steer = std::atan2(2.f * view.wheelbase * lateral, std::max(glm::dot(delta, delta), 1.f));
            controls.steeringAngle = std::clamp(steer, -view.maximumSteer, view.maximumSteer);
            float topSpeed = view.maximumSpeedKmh > 0 ? view.maximumSpeedKmh / 3.6f : CruiseSpeed;
            // A patrol saloon could never see a supercar again: in pursuit its own top speed does not count (owner:
            // police may be given whatever it takes to catch up; rivals may not).
            if (view.chaseTarget && view.assistedGrip) topSpeed = std::max(topSpeed, 100.f);
            float const reserve = view.driverId ? .012f * (1.f + trait(8)) : 0.f;
            float const straight = std::min(1.f, .88f + .12f * m_skill + .05f * pace);
            float desiredSpeed = std::min(topSpeed * (straight - reserve), trafficLimit);
            // The local samples cannot see a hairpin beyond 88 m. Propagate
            // braking requirements around the circuit, leaving acceleration
            // to the car's own drivetrain. Each driver owns its own plan.
            bool const pursuitPlan = racing && view.chaseTarget && view.usePursuitBrakePlan &&
                                     glm::dot(delta, facing) > 1.f;
            if ((rival || pursuitPlan) && count >= 16) {
                if (m_brakePlan.size() != count || m_planGrip != LateralAcceleration || m_planBrake != BrakingAcceleration)
                    BuildBrakePlan(view.road, LateralAcceleration, BrakingAcceleration);
                float const limit = glm::mix(m_brakePlan[row], m_brakePlan[(row + 1) % count], fraction);
                desiredSpeed = std::min(desiredSpeed, std::sqrt(limit));
            }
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
                // The first 8 m sample can straddle a single mesh vertex.
                // Cross-check it over two typical road rows. Only relax the
                // limit for a continuing bend, never a reversal or sharp turn.
                if (rival && pace > 0 && distance == BendSampleSpacing && turn > .025f && turn < .16f) {
                    auto const mid = sample(12.f);
                    auto const p = flat(mid - origin), q = flat(sample(24.f) - mid);
                    float const lp = glm::length(p), lq = glm::length(q);
                    if (lp > 11.f && lq > 11.f && (p.z*q.x - p.x*q.z) * (a.z*b.x - a.x*b.z) > 0) {
                        float const arc = std::acos(std::clamp(glm::dot(p,q)/(lp*lq), -1.f, 1.f)) / ((lp+lq)*.5f);
                        curvature = std::clamp(arc, curvature * (1.f - .22f * pace), curvature);
                    }
                }
                unsigned at = row;
                (void)sample(distance, &at);
                float const caution = at < m_caution.size() && m_caution[at] ? .9f : 1.f;
                float const cornerSpeed = caution * std::sqrt(LateralAcceleration / std::max(curvature, .001f));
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
            if (view.chaseTarget) {
                // Police takedown driving.
                glm::vec3 const targetVelocity = flat(view.chaseVelocity);
                float const targetSpeed = glm::length(targetVelocity);
                auto const toCar = flat(*view.chaseTarget - view.position);
                float const range = glm::length(toCar);
                glm::vec3 const targetForward = targetSpeed > 2.f ? targetVelocity / targetSpeed : facing;
                glm::vec3 const targetRight{targetForward.z, 0, -targetForward.x};
                bool const headOn = glm::dot(targetForward, facing) < -.5f && glm::dot(toCar, facing) > 0.f;
                auto steerAt = [&](glm::vec3 point, float gain) {
                    auto const to = flat(point - view.position);
                    float const side = facing.z * to.x - facing.x * to.z;
                    float const aim = std::atan2(2.f * view.wheelbase * side, std::max(glm::dot(to, to), 1.f));
                    controls.steeringAngle = std::clamp(aim * gain, -view.maximumSteer, view.maximumSteer);
                    // Police corner harder than the car's own tyres allow (the owner wants them brutal).
                    if (view.assistedGrip && speed > 4.f) {
                        float const most = std::min(2.4f, PoliceLateral / speed);
                        result.yawRate = std::clamp(speed * 2.f * side / std::max(glm::dot(to, to), 1.f) * std::min(gain, 1.2f), -most, most);
                    }
                };
                // Hard driving that still respects the road: full power up to the road's own corner-speed
                // plan (desiredSpeed, from the same curvature and braking planner the rivals use), brakes
                // above it. Inside 30 m of the car a cop may carry well over the speed of the car it is hitting,
                // since that car is already taking the bend at that speed. (Flooring it regardless of the
                // plan sent cruisers into walls in the owner's captures.)
                glm::vec3 const roadAim = result.targetPosition;
                // The planner reads the road in the race direction. A cop facing against it (a patrol coming
                // the other way, or one that has just turned round) gets a path behind it and a 3 m/s cap, so
                // it crept at 11 km/h (chase trace). Then drive on the clear road ahead instead: top speed,
                // braking only for what the front rangefinder sees, and steer straight at the aim.
                bool const planValid = glm::dot(flat(roadAim - view.position), facing) > 1.f;
                float const sightCap = view.clearance[FrontRay] < RangefinderNoHit ? std::sqrt(2 * BrakingAcceleration * clearance) : topSpeed;
                // Facing against the race: the same road path and corner speeds, read the other way round. Such a cop used
                // to aim straight at the car it was after, through the wall on the inside of any bend between them.
                glm::vec3 againstAim = roadAim;
                float againstCap = topSpeed;
                if (!planValid) {
                    int const n = int(count), step = glm::dot(flat(view.road[row].forward), facing) >= 0.f ? 1 : -1;
                    auto wrap = [&](int at) { return std::size_t((at % n + n) % n); };
                    float const reach = std::clamp(speed * .7f, 10.f, 35.f);
                    float gone = 0.f;
                    bool aimed = false;
                    for (int i = 0; i < 80 && gone < 180.f; ++i) {
                        auto const a = wrap(int(row) + i * step), b = wrap(int(row) + (i + 1) * step), c = wrap(int(row) + (i + 4) * step);
                        gone += glm::length(flat(view.road[b].position - view.road[a].position));
                        if (!aimed && gone >= reach) {
                            againstAim = view.road[b].position + lineOffset(unsigned(b));
                            aimed = true;
                        }
                        glm::vec3 const from = flat(view.road[b].forward), to = flat(view.road[c].forward);
                        float const run = glm::length(flat(view.road[c].position - view.road[b].position));
                        float const turn = std::acos(std::clamp(glm::dot(from, to) / std::max(glm::length(from) * glm::length(to), 1e-4f), -1.f, 1.f));
                        float const bend = turn > .02f ? std::sqrt(14.f * run / turn) : topSpeed;
                        againstCap = std::min(againstCap, std::sqrt(bend * bend + 2 * BrakingAcceleration * std::max(0.f, gone - 5.f)));
                    }
                }
                // Police run the original's assisted grip (x1.41 lateral), worth ~1.19x the corner speed the
                // planner assumes; use it so they stay with the car through sweepers.
                // The further behind, the harder they corner: up to 1.5x beyond 100 m.
                float const gripScale = view.assistedGrip ? 1.15f + .35f * PoliceStrength * std::clamp((range - 30.f) / 70.f, 0.f, 1.f) : 1.f;
                float const roadCap = planValid ? desiredSpeed * gripScale : std::min(againstCap, sightCap);
                auto flatOut = [&] {
                    float cap = roadCap;
                    // Brutal at contact range: hit the car ~20 km/h faster than it is going.
                    if (range < 30.f) cap = std::max(cap, targetSpeed * 1.08f + 5.f);
                    if (view.assistedGrip) {
                        // Close at a rate that falls with the distance left, so a cop arrives beside the car instead
                        // of flying past it.
                        float const closing = PoliceStrength * std::clamp(range * .25f, 6.f, 25.f);
                        cap = std::min(cap, std::max(targetSpeed + closing, 20.f));
                        result.pursuitSpeed = cap;
                        result.pursuitGain = PoliceStrength * (range > 40.f ? 10.f : 7.f);
                    }
                    controls.throttleAxis = std::clamp((cap - speed) / 2.f, 0.f, 1.f);
                    controls.brakeAxis = std::clamp((speed - cap) / 4.f, 0.f, 1.f);
                    controls.accelerate = false;
                    controls.brake = false;
                    controls.handbrake = false;
                };
                // Steer at a point only while the straight line to it stays on the road all the way: inside the
                // walls, clear of posts and closed lanes. Otherwise follow the road path, so the cop reaches
                // the car round the corner, not through the wall on its inside.
                auto lineClear = [&](glm::vec3 point) {
                    auto const to = flat(point - view.position);
                    float const length = glm::length(to);
                    if (length < 8.f) return true;
                    glm::vec3 const along = to / length;
                    int const step = glm::dot(flat(view.road[row].forward), along) >= 0.f ? 1 : -1;
                    for (int i = 1; i < 60; ++i) {
                        auto const at = std::size_t(((int(row) + i * step) % int(count) + int(count)) % int(count));
                        auto const &r = view.road[at];
                        glm::vec3 const ahead = flat(r.forward), right = flat(r.right);
                        float const cross = glm::dot(along, ahead);
                        if (std::abs(cross) < .3f || glm::length(right) < .1f) return false;
                        float const t = glm::dot(flat(r.position - view.position), ahead) / cross;
                        if (t < 0.f) continue;
                        if (t > length) return true;
                        float const across = glm::dot(flat(view.position - r.position) + along * t, glm::normalize(right));
                        if (across < 1.8f - glm::length(r.leftWall) || across > glm::length(r.rightWall) - 1.8f) return false;
                        if (at < m_passBounds.size()) {
                            float const line = glm::dot(flat(lineOffset(unsigned(at))), glm::normalize(right));
                            if (across < line + m_passBounds[at].x || across > line + m_passBounds[at].y) return false;
                        }
                    }
                    return false;
                };
                auto pursue = [&](glm::vec3 point, float gain) {
                    bool const acrossBend = !lineClear(point);
                    steerAt(acrossBend ? againstAim : point, acrossBend ? 1.f : gain);
                    flatOut();
                };
                float const ahead = glm::dot(toCar, facing);
                float const alignment = ahead / std::max(range, 1.f);
                if (alignment > .72f || range > 300.f) m_turnSign = 0;
                // In front of a car that is still coming, going the same way: hold station instead of turning across
                // the road, which left narrow roads impassable. The second unit slows the car from the front where
                // there is room to go round it; the others drop back beside it for another try.
                bool const inFront = ahead < 0.f && targetSpeed > 8.f && glm::dot(targetForward, facing) > .5f && range < 80.f;
                if (inFront) m_turnSign = 0;
                if (view.chaseRole != 0 || range > 25.f || targetSpeed < 11.f) m_pitSeconds = 0.f;
                if (inFront && planValid) {
                    auto const &r = view.road[row];
                    glm::vec3 const right = glm::normalize(flat(r.right) + glm::vec3(1e-5f, 0, 0));
                    float const width = glm::length(r.leftWall) + glm::length(r.rightWall);
                    float const mine = glm::dot(flat(view.position - r.position), right), theirs = mine + glm::dot(toCar, right);
                    bool const block = view.chaseRole == 1 && width > 10.f && range < 40.f;
                    float const middle = (glm::length(r.rightWall) - glm::length(r.leftWall)) * .5f;
                    float const side = mine > theirs + .3f ? 1.f : mine < theirs - .3f ? -1.f : theirs > middle ? -1.f : 1.f;
                    float const lateral = std::clamp(block ? theirs : theirs + side * 3.2f, 2.f - glm::length(r.leftWall),
                                                     glm::length(r.rightWall) - 2.f);
                    unsigned at = row;
                    (void)sample(std::clamp(speed * .6f, 10.f, 30.f), &at);
                    auto const &next = view.road[at];
                    steerAt(glm::vec3(next.position) + glm::normalize(flat(next.right) + glm::vec3(1e-5f, 0, 0)) * lateral, 1.f);
                    float const want = std::min(roadCap, block ? targetSpeed * .85f : targetSpeed - 6.f);
                    controls.throttleAxis = std::clamp((want - speed) / 2.f, 0.f, 1.f);
                    controls.brakeAxis = std::clamp((speed - want) / 4.f, 0.f, .7f);
                    controls.accelerate = controls.brake = controls.handbrake = false;
                    if (want > speed && view.assistedGrip) { result.pursuitSpeed = want; result.pursuitGain = 5.f; }
                } else if (!m_turnSign && ahead < -3.f && range < 300.f && speed > 13.f) {
                    // Turning round starts with the brakes, straight along the road. Full lock at 100 km/h and more slid
                    // the car sideways into the wall on the far side.
                    steerAt(againstAim, 1.f);
                    controls.throttleAxis = 0.f;
                    controls.brakeAxis = 1.f;
                    controls.accelerate = controls.brake = controls.handbrake = false;
                } else if (m_turnSign || (ahead < -3.f && range < 300.f)) {
                    // Commit until facing the escape route. A moving target crossing
                    // the rear axle must not reverse full lock halfway through.
                    if (!m_turnSign) {
                        // Free width either side: the road's walls, or anything solid the side rays see first.
                        auto const &r = view.road[row];
                        glm::vec3 const right{facing.z, 0, -facing.x};
                        glm::vec3 const across = flat(r.right);
                        bool const with = glm::dot(across, right) >= 0.f;
                        float const offset = glm::dot(flat(view.position - r.position), right);
                        float const wallRight = glm::length(with ? r.rightWall : r.leftWall) - offset;
                        float const wallLeft = glm::length(with ? r.leftWall : r.rightWall) + offset;
                        float const roomRight = std::min(wallRight, view.clearance[RightRay]);
                        float const roomLeft = std::min(wallLeft, view.clearance[LeftRay]);
                        float const side = glm::dot(toCar, right);
                        m_turnSign = std::abs(roomRight - roomLeft) > 1.f ? (roomRight > roomLeft ? 1 : -1) : (side >= 0 ? 1 : -1);
                        // The half circle must fit in that width, less half a car's length at the nose.
                        m_turnSpeed = std::clamp(PoliceTurnRate * (std::max(roomRight, roomLeft) - 3.f) * .5f, 4.f, 9.f);
                    }
                    // Brake down to the speed whose circle fits, then swing round with the police steering help.
                    controls = {};
                    controls.steeringAngle = float(m_turnSign) * view.maximumSteer;
                    controls.throttleAxis = std::clamp((m_turnSpeed - speed) / 2.f, 0.f, 1.f);
                    controls.brakeAxis = std::clamp((speed - m_turnSpeed - .5f) / 2.f, 0.f, 1.f);
                    if (view.assistedGrip) result.yawRate = float(m_turnSign) * std::min(PoliceTurnRate, 2.f * PoliceLateral / std::max(speed, 1.f));
                } else if (headOn && range < 160.f) {
                    // Account for both cars closing during braking. Keep a rolling
                    // entry speed so the rear can pivot as the suspect passes.
                    float const closing = std::max(targetSpeed + speed, 5.f);
                    float const meet = range / closing;
                    pursue(*view.chaseTarget + targetVelocity * std::min(meet, 2.5f), 1.6f);
                    float const entry = 12.f + 8.f * std::max(0.f, meet - .35f);
                    if (speed > entry) {
                        controls.throttleAxis = 0.f;
                        controls.brakeAxis = std::max(*controls.brakeAxis, std::min(1.f, (speed-entry)/3.f));
                    }
                } else if (range < 60.f && glm::dot(toCar, facing) > 0.f) {
                    if (targetSpeed < 30.f / 3.6f && range < 30.f) {
                        // Pulling a slow or stopped car over: stop ~7 m behind it rather than shove it away.
                        steerAt(*view.chaseTarget, 1.5f);
                        float const want = std::clamp((range - 7.f) * 1.2f, 0.f, 12.f) + targetSpeed;
                        controls.throttleAxis = std::clamp((want - speed) / 3.f, 0.f, 1.f);
                        controls.brakeAxis = std::clamp((speed - want) / 3.f, 0.f, 1.f);
                        controls.accelerate = false;
                        controls.brake = false;
                        controls.handbrake = range < 7.f && speed < 1.f; // hold, without selecting reverse
                    } else {
                        // Takedown: odd units go for a rear corner (PIT), even units for the nose to box
                        // the car in; both lead the target by a fraction of a second.
                        // Coordinated roles from the race director: the nearest cop (0) goes for a rear
                        // corner (PIT), the second (1) runs past to block the nose, others (2+) take the
                        // opposite flank. A negative role requests tailing only.
                        glm::vec3 const lead = *view.chaseTarget + targetVelocity * .25f;
                        float const sideSign = view.driverId % 2 ? 1.f : -1.f;
                        glm::vec3 aim = lead;
                        if (view.chaseRole == 1) {
                            // Cut off the nose along the road, not straight across a bend: a point 7 m
                            // past the car on the cop's road path, kept inside the walls.
                            unsigned at = row;
                            glm::vec3 const ahead = sample(std::max(0.f, glm::dot(toCar, facing)) + 7.f, &at);
                            glm::vec3 rightAt{view.road[at].right.x, 0, view.road[at].right.z};
                            float const across = glm::length(rightAt) > .1f
                                ? std::clamp(glm::dot(lead - view.road[at].position, glm::normalize(rightAt)),
                                             2.f - glm::length(view.road[at].leftWall), glm::length(view.road[at].rightWall) - 2.f)
                                : 0.f;
                            aim = glm::length(rightAt) > .1f ? view.road[at].position + glm::normalize(rightAt) * across : ahead;
                        }
                        else if (view.chaseRole == 2) aim = lead + targetRight * (-3.2f * sideSign);
                        else if (view.chaseRole > 2) aim = lead - targetForward * (12.f + 8.f * float(view.chaseRole - 2));
                        else aim = lead - targetForward * 9.f;
                        if (view.chaseRole == 0 && targetSpeed > 11.f) Pit(view, row, toCar, targetVelocity, facing, speed, result, steerAt, flatOut);
                        else {
                            pursue(aim, view.chaseRole < 0 || view.chaseRole > 2 ? 1.2f : 1.8f);
                            // Fourth and later units queue behind, so there is always a way past the others.
                            if (view.chaseRole > 2 && range < 24.f) {
                                float const want = targetSpeed - 2.f;
                                controls.throttleAxis = std::clamp((want - speed) / 2.f, 0.f, 1.f);
                                controls.brakeAxis = std::clamp((speed - want) / 4.f, 0.f, 1.f);
                                result.pursuitSpeed = 0;
                            }
                        }
                        if (view.chaseRole < 0 && range < 14.f) { controls.throttleAxis = .3f; controls.accelerate = false; }
                    }
                } else if (range < 160.f && glm::dot(toCar, facing) > 0.f) {
                    // Closing from behind: full plan speed, cutting straight at the car only where the road
                    // between is straight enough (pursue checks).
                    pursue(*view.chaseTarget + targetVelocity * .4f, 1.2f);
                } else {
                    steerAt(againstAim, 1.f);
                    flatOut();
                }
                // ONFS_CHASE_DEBUG=1: about once a second per chasing cop, range, speeds and pedals.
                static bool const chaseDebug = std::getenv("ONFS_CHASE_DEBUG") != nullptr;
                if (chaseDebug && ++m_chaseDebugTick % 64 == 0)
                    std::printf("chase cop %u role %d range %.0f m ahead %.0f v %.0f plan %.0f target %.0f km/h thr %.2f brk %.2f hb %d\n",
                                view.driverId, view.chaseRole, range, glm::dot(toCar, facing), speed * 3.6f, roadCap * 3.6f,
                                targetSpeed * 3.6f, controls.throttleAxis.value_or(-1.f), controls.brakeAxis.value_or(-1.f),
                                int(controls.handbrake));
            }
            if (view.explicitReverseGear && view.currentGear == Gear::REVERSE)
                controls.gear = Gear::GEAR_1;
            // ONFS_AI_DEBUG=1 prints the speed plan (driver 1 only) for tuning with RaceSceneProbe.
            static bool const debug = std::getenv("ONFS_AI_DEBUG") != nullptr;
            if (debug && view.driverId == 1)
                std::printf("aidbg row %u v %.0f want %.0f traffic %.0f throttle %.2f brake %.2f steer %.2f\n", row, speed * 3.6f,
                            desiredSpeed * 3.6f, trafficLimit * 3.6f, *controls.throttleAxis, *controls.brakeAxis, *controls.steeringAngle);
            return result;
        }

      private:
        // The PIT: draw level with one rear corner, match speed, then turn the nose into the rear wheel and keep
        // pushing until the car comes round. Where there is no room beside the car, ram the corner from behind.
        template<class Steer, class Flat>
        void Pit(DriverObservation const &view, unsigned row, glm::vec3 toCar, glm::vec3 targetVelocity, glm::vec3 facing, float speed,
                 DriverDecision &result, Steer const &steerAt, Flat const &flatOut) {
            constexpr float Tick = 1.f / 64.f, Beside = 2.15f, Behind = 3.1f; // centre to centre: nose at the rear wheel
            auto flat = [](glm::vec3 v) { v.y = 0; return v; };
            float const targetSpeed = glm::length(targetVelocity);
            glm::vec3 const forward = targetVelocity / targetSpeed, right{forward.z, 0, -forward.x};
            float const back = glm::dot(toCar, forward), across = -glm::dot(toCar, right); // mine relative to theirs
            auto const &r = view.road[row];
            glm::vec3 const roadRight = glm::normalize(flat(r.right) + glm::vec3(1e-5f, 0, 0));
            float const same = glm::dot(roadRight, right) >= 0.f ? 1.f : -1.f;
            float const theirs = glm::dot(flat(*view.chaseTarget - r.position), roadRight) * same;
            float const roomRight = glm::length(same > 0 ? r.rightWall : r.leftWall) - theirs;
            float const roomLeft = glm::length(same > 0 ? r.leftWall : r.rightWall) + theirs;
            auto &controls = result.controls;
            if (m_pitSeconds > 0.f) {
                m_pitSeconds -= Tick;
                if (m_pitSeconds <= 0.f || back < -1.f || back > 7.f) { m_pitSeconds = 0.f; m_pitRest = 8.f / PoliceStrength; } // then a breather, so the driver can get away
                else {
                    flatOut();
                    float const heading = facing.z * forward.x - facing.x * forward.z; // positive: they point left of me
                    float const into = -m_pitSide;
                    // Up to about 25 degrees across the car's path.
                    result.yawRate = std::clamp((into * .42f + heading) * 5.f, -PoliceTurnRate, PoliceTurnRate);
                    controls.steeringAngle = std::copysign(view.maximumSteer * .6f, into);
                    controls.throttleAxis = 1.f;
                    controls.brakeAxis = 0.f;
                    result.pursuitSpeed = targetSpeed + 4.5f * PoliceStrength;
                    result.pursuitGain = 9.f * PoliceStrength;
                    return;
                }
            }
            m_pitRest = std::max(0.f, m_pitRest - Tick);
            // Keep to the side already taken unless there is no room on it.
            float const need = Beside + 1.3f;
            if (std::abs(across) > .8f) m_pitSide = across > 0 ? 1.f : -1.f;
            else if (m_pitSide == 0.f) m_pitSide = roomRight > roomLeft ? 1.f : -1.f;
            if ((m_pitSide > 0 ? roomRight : roomLeft) < need && (m_pitSide > 0 ? roomLeft : roomRight) >= need && back > 5.f) m_pitSide = -m_pitSide;
            bool const room = (m_pitSide > 0 ? roomRight : roomLeft) >= need;
            float const beside = room ? Beside : .9f;
            float const reach = std::clamp(speed * .45f, 6.f, 20.f);
            // Aim along the car's own path: it is already taking this bend.
            float const lead = std::max(0.f, back - Behind);
            glm::vec3 const aim = *view.chaseTarget + right * (m_pitSide * beside) + forward * (back < 9.f ? reach - back : -Behind + lead * .1f);
            steerAt(aim, 1.3f);
            flatOut();
            // Match speeds as the nose reaches the rear wheel; without room, arrive hard.
            float const want = room ? targetSpeed + std::clamp((back - Behind) * 1.3f, -5.f, 25.f) : targetSpeed + 6.f;
            controls.throttleAxis = std::clamp((want - speed) / 2.f, 0.f, 1.f);
            controls.brakeAxis = std::clamp((speed - want - .5f) / 4.f, 0.f, 1.f);
            result.pursuitSpeed = want;
            result.pursuitGain = 9.f * PoliceStrength;
            if (room && m_pitRest <= 0.f && back > 1.2f && back < 4.6f && std::abs(across - m_pitSide * Beside) < .8f) m_pitSeconds = 1.1f;
        }

        // A corner-cutting line: the road centre relaxed toward its neighbours (a discrete
        // minimum-curvature line) inside the walls, so rivals use the width of the road through bends
        // instead of tracing the centre line. Offsets are horizontal, along each row's right vector.
        void BuildRacingLine(std::span<LibOpenNFS::TrackVRoad const> road, std::span<glm::vec4 const> obstacles,
                             std::span<std::vector<glm::vec4> const> blockedSpans) {
            std::size_t const n = road.size();
            m_brakePlan.clear();
            m_passBounds.clear();
            m_racingLine.assign(n, glm::vec3(0));
            if (n < 16) return;
            constexpr float Margin = 2.6f; // half a car plus room for traffic and errors
            std::vector<glm::vec3> right(n), base(n);
            std::vector<float> low(n), high(n), offset(n, 0.f);
            for (std::size_t i = 0; i < n; ++i) {
                glm::vec3 r{road[i].right.x, 0, road[i].right.z};
                float const length = glm::length(r);
                right[i] = length > .1f ? r / length : glm::vec3(0);
                base[i] = road[i].position + road[i].drivingLineOffset;
                float const bias = glm::dot(road[i].drivingLineOffset, right[i]);
                low[i] = std::min(0.f, Margin - glm::length(road[i].leftWall) - bias);
                high[i] = std::max(0.f, glm::length(road[i].rightWall) - Margin - bias);
                if (length <= .1f) low[i] = high[i] = 0;
            }
            // Use only width that persists: a wall that jumps out for a few rows usually bounds a
            // verge, car park or junction (PC Hometown row 308: 10 -> 33 m), not racing surface.
            {
                constexpr int Window = 6;
                auto const rawLow = low, rawHigh = high;
                for (std::size_t i = 0; i < n; ++i)
                    for (int d = -Window; d <= Window; ++d) {
                        std::size_t const j = (i + n + d) % n;
                        low[i] = std::max(low[i], std::min(0.f, rawLow[j]));
                        high[i] = std::min(high[i], std::max(0.f, rawHigh[j]));
                    }
            }
            // Hazards are no-go intervals across each row: solid surface polygons (closed-off lanes) and
            // fixed objects (posts), widened by a car's half-width plus margin. During smoothing a point
            // inside one moves to its nearer edge, so the line commits to one side of a hazard rather
            // than choosing per row (which made a slalom on Redrock Ridge).
            std::vector<std::vector<glm::vec2>> blocked(n);
            if (blockedSpans.size() == n)
                for (std::size_t i = 0; i < n; ++i) {
                    if (right[i] == glm::vec3(0)) continue;
                    // Neighbouring rows' polygons too: rows are skewed and the car looks ahead.
                    for (int d = -2; d <= 2; ++d)
                        for (auto const &span : blockedSpans[(i + n + d) % n]) {
                            float const a = glm::dot(glm::vec3(span.x, base[i].y, span.y) - base[i], right[i]);
                            float const b = glm::dot(glm::vec3(span.z, base[i].y, span.w) - base[i], right[i]);
                            blocked[i].emplace_back(std::min(a, b) - 1.9f, std::max(a, b) + 1.9f);
                        }
                }
            for (auto const &object : obstacles) {
                glm::vec3 const p{object.x, object.y, object.z};
                for (std::size_t i = 0; i < n; ++i) {
                    if (right[i] == glm::vec3(0)) continue;
                    glm::vec3 const d = p - base[i];
                    glm::vec3 const along = glm::normalize(glm::cross(right[i], glm::vec3(0, 1, 0)));
                    if (std::abs(glm::dot(d, along)) > 7.f || std::abs(d.y) > 6.f) continue;
                    float const lateral = glm::dot(d, right[i]);
                    float const clear = 2.2f + object.w;
                    blocked[i].emplace_back(lateral - clear, lateral + clear);
                }
            }
            for (auto &spans : blocked) MergeBlockedSpans(spans);
            auto avoid = [&](std::size_t i, float value) {
                for (auto const &span : blocked[i]) {
                    if (value <= span.x || value >= span.y) continue;
                    bool const leftFits = span.x >= low[i], rightFits = span.y <= high[i];
                    if (leftFits && (!rightFits || value - span.x < span.y - value)) return span.x;
                    if (rightFits) return span.y;
                    break; // no free route inside this row's safe limits
                }
                return value;
            };
            // A point-to-point road must not be smoothed across its two ends.
            bool const closed = glm::distance(road.front().position, road.back().position) < 50.f;
            auto point = [&](std::size_t i) { return base[i] + right[i] * offset[i]; };
            for (int iteration = 0; iteration < 600; ++iteration) {
                int const reach = iteration < 400 ? 4 : 2; // wide first for long bends, then local
                for (std::size_t i = 0; i < n; ++i) {
                    if (!closed && (i < std::size_t(reach) || i + reach >= n)) continue;
                    auto const a = point((i + n - reach) % n), b = point((i + reach) % n);
                    float const target = glm::dot((a + b) * .5f - base[i], right[i]);
                    offset[i] = avoid(i, std::clamp(offset[i] + (target - offset[i]) * .5f, low[i], high[i]));
                }
            }
            m_passBounds.assign(n, glm::vec2(-4.f, 4.f));
            for (std::size_t i = 0; i < n; ++i) {
                m_racingLine[i] = right[i] * offset[i];
                auto &bounds = m_passBounds[i];
                for (auto const &span : blocked[i]) {
                    if (span.x >= offset[i]) bounds.y = std::min(bounds.y, span.x - offset[i]);
                    else if (span.y <= offset[i]) bounds.x = std::max(bounds.x, span.y - offset[i]);
                    else bounds = glm::vec2(0.f);
                }
            }
        }
        void BuildBrakePlan(std::span<LibOpenNFS::TrackVRoad const> road, float grip, float brake) {
            auto const n = road.size();
            m_planGrip = grip;
            m_planBrake = brake;
            m_brakePlan.assign(n, 90.f * 90.f);
            auto point = [&](std::size_t i) {
                return road[i].position + road[i].drivingLineOffset + m_racingLine[i];
            };
            bool const loop = glm::distance(point(0), point(n-1)) < 50.f;
            for (std::size_t i = 0; i < n; ++i) {
                if (!loop && (i < 2 || i + 2 >= n)) continue;
                auto a = point(i) - point((i+n-2)%n);
                auto b = point((i+2)%n) - point(i);
                a.y = b.y = 0.f;
                // Circumcircle through three points tolerates uneven row spacing.
                float const twiceArea = std::abs(a.x*b.z - a.z*b.x);
                if (twiceArea < .001f) continue;
                float const radius = glm::length(a) * glm::length(b) * glm::length(a+b) / (2.f*twiceArea);
                m_brakePlan[i] = std::min(m_brakePlan[i], 1.12f * grip * radius); // leave mild bends to the finer local samples
            }
            // Squared speeds make v^2 = u^2 + 2as linear. The second sweep
            // carries constraints across the start line on closed circuits.
            for (int pass = 0; pass < (loop ? 2 : 1); ++pass) {
                for (std::size_t i = loop ? n : n-1; i-- > 0;) {
                    auto const next = (i+1)%n;
                    float const distance = glm::distance(point(i), point(next));
                    m_brakePlan[i] = std::min(m_brakePlan[i], m_brakePlan[next] + 2.f * brake * distance);
                }
            }
        }
        float m_planGrip{}, m_planBrake{};
        std::vector<float> m_brakePlan;
        std::vector<glm::vec2> m_passBounds;
        std::vector<glm::vec3> m_racingLine;
        std::vector<std::uint8_t> m_caution;
        std::vector<RaceContact> m_field;          // the cars ChooseRaceLine deals with
        float m_aimed{}, m_drift{};
        std::vector<CivilianAhead> m_civilians;    // and those PassCivilians does
        float m_lastSpeed{};
        int m_turnSign{};
        float m_pitSeconds{}, m_pitRest{}, m_pitSide{};
        float m_turnSpeed{};
        static constexpr float PoliceLateral = 60.f; // m/s2: the most sideways pull the steering help may ask for
        static constexpr float PoliceTurnRate = 2.4f; // m/s2, radians/s
        unsigned m_chaseDebugTick{};
        float m_skill;
    };
} // namespace OpenNFS
