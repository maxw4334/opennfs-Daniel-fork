#pragma once
#include "../Physics/NFS3/NFS3RoadGeometry.h"
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <optional>
#include <span>

namespace OpenNFS {
    struct RespawnSpot { unsigned row{}; glm::vec3 position{}; };

    // Whether a car fits here with open road in front of it: on drivable floor, off walls, pillars and fixed objects.
    // Positions are in world space; NFS III's road data mirrors X.
    inline bool ClearForCar(std::span<NFS3::RoadRow const> rows, std::size_t row, glm::vec3 at, glm::vec3 heading, float ahead, float half = 1.5f,
                            float start = -3.f) {
        heading.y = 0;
        heading = glm::normalize(heading);
        glm::vec3 const side{heading.z, 0, -heading.x};
        NFS3::RoadContact from;
        from.row = row;
        for (float along = start; along <= ahead; along += 1.5f)
            for (float const across : {0.f, -half, half}) {
                glm::vec3 const p = at + heading * along + side * across;
                NFS3::Vector3 const point{-p.x, p.y, p.z};
                auto const contact = NFS3::QueryRoad(point, rows, from);
                if (!contact.onPolygon || contact.surface == 0 || contact.surface == 14 || contact.frame[4] < .7f) return false;
                auto const &here = rows[contact.row];
                float const lateral = (point.x - here.center[0] / 65536.f) * here.frame[0] + (point.z - here.center[2] / 65536.f) * here.frame[2];
                if (lateral < .2f - here.leftLimit || lateral > here.rightLimit - .2f) return false;
                if (!here.obstacles) continue;
                for (auto const &object : *here.obstacles) {
                    if (object.broken && *object.broken) continue;
                    float const dx = object.position.x - point.x, dz = object.position.z - point.z;
                    if (std::abs(object.position.y - point.y) < 6.f && std::hypot(dx, dz) < object.radius + .8f) return false;
                }
            }
        return true;
    }

    // Where to put a stuck car: at least `least` metres along the road, in the first place that is clear. Resetting to
    // the middle of the road at the same row could be the very pillar the car was stuck on (owner's capture, Empire City).
    // Without NFS III road data the row at that distance is used as it is.
    template<class Road>
    std::optional<RespawnSpot> FindRespawn(Road const &road, std::span<NFS3::RoadRow const> rows, unsigned from, float least,
                                           std::span<glm::vec3 const> others = {}, bool along = true) {
        constexpr float Reach = 50.f, Lookahead = 15.f, Room = 7.f;
        unsigned const n = unsigned(road.size());
        if (n < 20) return {};
        from %= n;
        std::optional<RespawnSpot> fallback;
        float moved = 0.f;
        for (unsigned step = 0, row = from; step < n && moved < least + Reach; ++step) {
            unsigned const next = along ? (row + 1) % n : (row + n - 1) % n;
            moved += glm::distance(glm::vec3(road[row].position), glm::vec3(road[next].position));
            row = next;
            if (moved < least) continue;
            auto const &point = road[row];
            glm::vec3 right{point.right.x, 0, point.right.z};
            right = glm::length(right) > .1f ? glm::normalize(right) : glm::vec3(1, 0, 0);
            glm::vec3 const base = glm::vec3(point.position) + glm::vec3(point.respawn);
            glm::vec3 const heading = glm::vec3(point.forward) * (along ? 1.f : -1.f);
            if (!fallback) fallback = RespawnSpot{row, base};
            for (float const offset : {0.f, 2.f, -2.f, 4.f, -4.f, 6.f, -6.f, 8.f, -8.f}) {
                glm::vec3 const at = base + right * offset;
                if (std::ranges::any_of(others, [&](auto const &car) { return glm::distance(car, at) < Room; })) continue;
                if (rows.size() == road.size() && !ClearForCar(rows, row, at, heading, Lookahead)) continue;
                return RespawnSpot{row, at};
            }
        }
        return fallback;
    }
}
