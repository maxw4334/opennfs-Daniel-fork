#pragma once
#include "RaceTraffic.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <vector>

namespace OpenNFS {
    // A civilian car as a racing driver sees it, measured along the road: a straight line to a car 100 m off says
    // nothing useful on a bend.
    struct CivilianAhead {
        float ahead{};   // metres along the road, negative behind
        float lateral{}; // metres right of the driving line, where the two will meet: that line weaves across the road
        float speed{};   // m/s along the road, negative when it comes the other way
        float halfWidth{1.f};
        // Choosing a lane puts the driver at base + gain * lane there: close by, it is still on its way across (Settle).
        float base{}, gain{1.f};
        float low{-1e3f}, high{1e3f}; // room between the walls there
        [[nodiscard]] float At(float lane) const { return base + gain * std::clamp(lane, std::min(low, high), std::max(low, high)); }
        // Steering for a point `lookahead` metres ahead brings a car across like a damped spring: about half way after
        // that distance, nearly all after twice as far. offset: metres right of the line now; slope: its heading;
        // drift: how far off its aim it has been running, as in a fast bend.
        void Settle(float distance, float lookahead, float offset, float slope, float drift = 0.f) {
            float const u = std::max(0.f, distance) / std::max(1.f, lookahead), fade = std::exp(-u);
            gain = 1.f - fade * (std::cos(u) + std::sin(u));
            base = offset * (1.f - gain) + drift * gain + slope * lookahead * fade * std::sin(u);
        }
    };

    // Seconds until the noses meet at these speeds; nothing when the car is behind or pulling away.
    inline std::optional<float> SecondsToMeet(float ahead, float carSpeed, float speed) {
        float const closing = speed - carSpeed;
        if (ahead < -7.f || (ahead > 7.f && closing < 1.f)) return std::nullopt;
        return ahead <= 7.f ? 0.f : (ahead - 7.f) / closing;
    }

    // Where to drive to get past the civilian cars, starting from the line the racing planner wants. Its own look-ahead
    // is 40 m, less than half a second to a car coming the other way.
    inline RaceLine PassCivilians(std::span<CivilianAhead const> cars, float current, float wanted, float low, float high, float speed) {
        constexpr float Horizon = 3.5f, Room = 1.35f; // seconds; metres beyond the other car's half width
        constexpr float Braking = 6.f;
        struct Hazard { CivilianAhead car; float seconds; };
        std::vector<Hazard> hazards;
        for (auto const &car : cars) {
            auto const meeting = SecondsToMeet(car.ahead, car.speed, speed);
            if (!meeting) continue;
            float const seconds = *meeting, closing = speed - car.speed;
            // Early enough to brake as well, should there be no way round.
            if (seconds < Horizon || seconds < closing / (2.f * Braking) + 1.f) hazards.push_back({car, seconds});
        }
        if (hazards.empty() || low >= high) return {wanted, 1000.f};
        auto overlap = [&](Hazard const &h, float lane) { return h.car.halfWidth + Room - std::abs(h.car.At(lane) - h.car.lateral); };
        float best = std::clamp(wanted, low, high), least = 1e9f;
        for (float lane = low;; lane = std::min(lane + .4f, high)) {
            // More for leaving the line than for moving at all, or a car that has drifted would be led on further.
            float cost = .35f * std::abs(lane - wanted) + .15f * std::abs(lane - current);
            for (auto const &h : hazards) {
                float const over = overlap(h, lane);
                if (over > 0) cost += 25.f * over / (h.seconds + .4f);
                cost += 1.2f * std::clamp(over + 1.f, 0.f, 1.f); // rather a metre more than the least
                // Not through a car that is alongside.
                if (h.seconds <= 0.f && (h.car.lateral - current) * (lane - h.car.lateral) > 0) cost += 60.f;
            }
            if (cost < least) { least = cost; best = lane; }
            if (lane >= high) break;
        }
        float limit = 1000.f;
        for (auto const &h : hazards) {
            // Still on a collision course when all lanes are taken, or too late to move across: brake.
            if (h.seconds <= 0.f || overlap(h, best) < .2f) continue;
            float const room = std::max(0.f, h.car.ahead - 9.f), other = std::max(0.f, h.car.speed);
            limit = std::min(limit, std::sqrt(other * other + 2.f * Braking * room));
        }
        return {best, limit};
    }
}
