#pragma once
#include <algorithm>
#include <cmath>
#include <span>
#include <glm/glm.hpp>

namespace OpenNFS {
    struct RaceContact {
        glm::vec3 position;
        float speed; // m/s
        // Filled in where the driver may need more than the two above.
        glm::vec3 velocity{};
        unsigned row{};
        float halfWidth{};      // 0: a racer or police car
        [[nodiscard]] bool Civilian() const { return halfWidth > 0.f; }
    };

    struct RaceLine {
        float offset;
        float speedLimit;
    };

    // All lateral distances are relative to the authored driving line.
    inline RaceLine ChooseRaceLine(std::span<RaceContact const> field, glm::vec3 position, glm::vec3 forward,
                                   glm::vec3 right, float current, float preferred, float low, float high, float speed,
                                   float commitment = 0.f) {
        constexpr float separation = 3.f;
        float target = std::clamp(preferred, low, high);
        float gap = 40.f, leadOffset = 0.f, leadSpeed = 0.f;
        bool alongside = false;
        for (auto const &car : field) {
            auto delta = car.position - position;
            if (std::abs(delta.y) > 4.f) continue;
            float distance = glm::dot(delta, forward);
            float lateral = glm::dot(delta, right);
            if (distance > -7.f && distance < 7.f && std::abs(lateral) < 5.f && std::abs(lateral) > 1.4f) alongside = true;
            if (distance > 0.f && distance < gap && std::abs(lateral) < separation) {
                gap = distance;
                leadOffset = current + lateral;
                leadSpeed = std::max(car.speed, 0.f);
            }
        }
        // Check the swept lane, including a faster car approaching from behind.
        auto clear = [&](float lane) {
            if (lane < low || lane > high) return false;
            for (auto const &car : field) {
                auto delta = car.position - position;
                float distance = glm::dot(delta, forward);
                if (std::abs(delta.y) > 4.f || distance < -7.f - std::max(0.f, car.speed - speed) ||
                    distance > std::min(46.f, gap + 6.f)) continue;
                float side = glm::dot(delta, right);
                if (distance >= 5.f && std::abs(side) < 2.3f && std::abs(side - (lane-current)) >= 2.5f) continue;
                if (std::abs(side - (lane-current)) < 2.5f || side * (lane-current) > side * side) return false;
            }
            return true;
        };
        float limit = 1000.f;
        if (alongside || !clear(target)) target = std::clamp(current, low, high);
        if (gap < 40.f) {
            float sign = current == leadOffset ? (preferred < 0 ? -1.f : 1.f) : (current < leadOffset ? -1.f : 1.f);
            if (!alongside && speed + .5f >= leadSpeed) {
                for (float side : {sign, -sign}) {
                    float lane = leadOffset + side * 3.4f;
                    if (clear(lane)) {
                        target = lane;
                        break;
                    }
                }
            }
            if (std::abs(current - leadOffset) < 2.5f) {
                float headway = std::abs(target - leadOffset) >= separation ? .22f : .38f;
                // Once a clear passing lane is selected, preserve momentum if
                // there is time to move across. Keep normal braking for a fast approach.
                float const closing = std::max(0.f, speed - leadSpeed);
                if (!alongside && std::abs(target - leadOffset) >= separation && gap > 9.f + closing * 1.4f)
                    headway -= .10f * commitment;
                limit = std::max(0.f, leadSpeed + (gap - 5.f - headway * speed) * .85f);
            }
        }
        return {target, limit};
    }
}
