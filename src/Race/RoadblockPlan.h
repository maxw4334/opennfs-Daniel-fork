#pragma once
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <optional>
#include <span>
#include <vector>

namespace OpenNFS {
    struct RoadblockCar {
        glm::vec3 position{};
        glm::quat orientation{1, 0, 0, 0};
    };
    struct RoadblockPlan {
        unsigned row{};
        float width{}, opening{};
        std::vector<RoadblockCar> cars; // at most one per size given; often fewer
    };

    // Cars stand side-on in one line from the closed wall. Only as many are used as fit without touching, and one
    // opening wide enough to drive through always stays. sizes are half width and half length in metres.
    template<class Road>
    std::optional<RoadblockPlan> LayRoadblock(Road const &road, unsigned row, std::span<glm::vec2 const> sizes, bool openLeft) {
        constexpr float WallMargin = .6f, Between = .8f, WidestBetween = 1.7f, Opening = 3.4f, Slant = .15f;
        auto const &point = road[row];
        glm::vec3 const flatRight{point.right.x, 0, point.right.z}, flatForward{point.forward.x, 0, point.forward.z};
        if (sizes.empty() || glm::length(flatRight) < .1f || glm::length(flatForward) < .1f) return {};
        // Follow the road's bank, so cars near the edges do not start in the air or in the ground.
        glm::vec3 const right = glm::normalize(glm::vec3(point.right)), forward = glm::normalize(glm::vec3(point.forward));
        // Plazas and wide verges: hold the carriageway, not the grass 25 m away.
        constexpr float Reach = 11.f;
        float const left = std::min(Reach, glm::length(point.leftWall)), rightWidth = std::min(Reach, glm::length(point.rightWall));
        float const width = left + rightWidth;
        float const sine = Slant / std::sqrt(1.f + Slant * Slant), cosine = 1.f / std::sqrt(1.f + Slant * Slant);
        auto extent = [&](glm::vec2 half) { return 2.f * (half.y * cosine + half.x * sine); };
        std::size_t count = 0;
        float used = WallMargin;
        while (count < sizes.size()) {
            float const next = used + extent(sizes[count]) + (count ? Between : 0.f);
            if (next > width - Opening) break;
            used = next;
            ++count;
        }
        if (!count) return {};
        float const spare = width - Opening - used;
        float const between = count > 1 ? std::min(WidestBetween, Between + spare / float(count - 1)) : 0.f;
        RoadblockPlan plan{row, width, 0, {}};
        float edge = WallMargin;
        for (std::size_t k = 0; k < count; ++k) {
            float const length = extent(sizes[k]);
            if (k) edge += between;
            float const fromWall = edge + length * .5f;
            edge += length;
            float const lateral = openLeft ? rightWidth - fromWall : fromWall - left;
            glm::vec3 const up = glm::normalize(glm::vec3(point.normal));
            glm::vec3 const position = glm::vec3(point.position) + right * lateral + up * .3f;
            glm::vec3 const facing = glm::normalize(right * (k % 2 == 0 ? 1.f : -1.f) + forward * Slant);
            plan.cars.push_back({position, glm::conjugate(glm::toQuat(glm::lookAt(position, position - facing, up)))});
        }
        plan.opening = width - edge;
        return plan;
    }

    // Of the rows in the next few hundred metres, take the straightest, most level one of ordinary width.
    template<class Road, class Usable>
    std::optional<unsigned> RoadblockRow(Road const &road, std::span<double const> distances, unsigned start, double range, Usable usable) {
        unsigned const n = unsigned(road.size());
        std::optional<unsigned> best;
        float bestScore = 1e9f;
        double travelled = 0;
        for (unsigned row = start % n, steps = 0; steps < n && travelled < range; ++steps) {
            auto const &point = road[row];
            float const width = glm::length(point.leftWall) + glm::length(point.rightWall);
            if (width >= 9.f && usable(row)) {
                auto direction = [&](unsigned r) { return glm::normalize(glm::vec3(road[r % n].forward)); };
                float const bend = 1.f - glm::dot(direction(row + n - 5), direction(row + 5));
                float const grade = std::abs(direction(row).y) + std::abs(glm::normalize(glm::vec3(point.right)).y);
                float const score = bend * 20.f + grade * 4.f + std::max(0.f, width - 22.f) * .2f + std::max(0.f, 12.f - width) * .2f;
                if (score < bestScore) { bestScore = score; best = row; }
            }
            travelled += distances[row + 1] - distances[row];
            row = (row + 1) % n;
        }
        return best;
    }

    template<class Road, class Usable>
    std::optional<RoadblockPlan> PlanRoadblock(Road const &road, std::span<double const> distances, unsigned start, double range,
                                               std::span<glm::vec2 const> sizes, bool openLeft, Usable usable) {
        auto const row = RoadblockRow(road, distances, start, range, usable);
        return row ? LayRoadblock(road, *row, sizes, openLeft) : std::nullopt;
    }
}
