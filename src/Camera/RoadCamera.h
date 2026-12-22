#pragma once
#include "../Physics/NFS3/NFS3RoadGeometry.h"
#include <algorithm>
#include <glm/glm.hpp>
#include <limits>
#include <span>
#include <tuple>
#include <utility>

namespace OpenNFS {
    // Keeps the chase camera out of the road and inside tunnels, from the original's road rows. The collision
    // world has no tunnel walls or roofs, so a ray cannot see them (Aquatica). Positions are OpenNFS world
    // space; NFS3 road space mirrors it on X. row is the car's road row.
    inline glm::vec3 KeepChaseViewOnRoad(glm::vec3 focus, glm::vec3 eye, std::span<NFS3::RoadRow const> rows, std::size_t row) {
        if (rows.empty()) return eye;
        constexpr float FloorGap = .9f, RoofGap = .5f, WallGap = .6f, ShortestBoom = .2f;
        int const n = int(rows.size());
        auto road = [](glm::vec3 p) { return NFS3::Vector3{-p.x, p.y, p.z}; };
        auto nearest = [&](NFS3::Vector3 const &p) {
            std::size_t best = row % rows.size();
            float distance = std::numeric_limits<float>::max();
            for (int step = -8; step <= 8; ++step) {
                auto const at = std::size_t(((int(row % rows.size()) + step) % n + n) % n);
                float const dx = rows[at].center[0] / 65536.f - p.x, dz = rows[at].center[2] / 65536.f - p.z;
                if (dx * dx + dz * dz < distance) distance = dx * dx + dz * dz, best = at;
            }
            return best;
        };
        auto inside = [&](glm::vec3 point) {
            auto const p = road(point);
            auto const &r = rows[nearest(p)];
            if (!NFS3::HasRoadCeiling(p, r)) return true; // open road: seeing over the barrier is fine
            float const across = (p.x - r.center[0] / 65536.f) * r.frame[0] + (p.z - r.center[2] / 65536.f) * r.frame[2];
            return across > WallGap - r.leftLimit && across < r.rightLimit - WallGap;
        };
        // Never beyond the road's edges either: slide back in sideways, along edges blended between rows so the view
        // does not step. A car that is itself over the edge may take the camera with it.
        {
            auto const p = road(eye), f = road(focus);
            auto const at = nearest(p);
            auto const &a = rows[at];
            float const along = (p.x - a.center[0] / 65536.f) * -a.frame[2] + (p.z - a.center[2] / 65536.f) * a.frame[0];
            auto side = [&](std::size_t other) {
                float const dx = (rows[other].center[0] - a.center[0]) / 65536.f, dz = (rows[other].center[2] - a.center[2]) / 65536.f;
                return std::pair(dx * -a.frame[2] + dz * a.frame[0], &rows[other]);
            };
            auto [step, b] = side((at + 1) % rows.size());
            if (step * along < 0) std::tie(step, b) = side((at + rows.size() - 1) % rows.size());
            float const blend = std::abs(step) > .1f ? std::clamp(along / step, 0.f, 1.f) : 0.f;
            auto across = [&](NFS3::Vector3 const &v) {
                return (v.x - a.center[0] / 65536.f) * a.frame[0] + (v.z - a.center[2] / 65536.f) * a.frame[2];
            };
            float const x = across(p), car = across(f);
            float const low = std::min(WallGap - glm::mix(float(a.leftLimit), float(b->leftLimit), blend), car);
            float const high = std::max(glm::mix(float(a.rightLimit), float(b->rightLimit), blend) - WallGap, car);
            float const shift = low < high ? std::clamp(x, low, high) - x : 0.f;
            eye += glm::vec3(-shift * a.frame[0], 0, shift * a.frame[2]);
        }
        // Shorten the boom to the tunnel wall, then refine so the view does not step.
        if (!inside(eye)) {
            float bad = 1.f, good = ShortestBoom;
            for (float t = .95f; t > ShortestBoom; t -= .05f) {
                if (inside(glm::mix(focus, eye, t))) { good = t; break; }
                bad = t;
            }
            for (int i = 0; i < 5; ++i) {
                float const middle = (good + bad) * .5f;
                (inside(glm::mix(focus, eye, middle)) ? good : bad) = middle;
            }
            eye = glm::mix(focus, eye, good);
        }
        // Ride above the road behind the car on a steep drop, and under the roof.
        auto const p = road(eye);
        NFS3::RoadContact from;
        from.row = nearest(p);
        auto const contact = NFS3::QueryRoad(p, rows, from);
        if (contact.frame[4] < .5f) return eye;
        float const floor = contact.point.y - ((p.x - contact.point.x) * contact.frame[3] + (p.z - contact.point.z) * contact.frame[5]) / contact.frame[4];
        auto const &r = rows[contact.row];
        if (std::abs(floor - focus.y) > 12.f) return eye; // off the road's edge: nothing useful below
        eye.y = std::max(eye.y, floor + FloorGap);
        if (r.ceilingHeight && *r.ceilingHeight > FloorGap + RoofGap && NFS3::HasRoadCeiling(p, r))
            eye.y = std::min(eye.y, floor + *r.ceilingHeight - RoofGap);
        return eye;
    }
}
