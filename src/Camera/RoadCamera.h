#pragma once
#include "../Physics/NFS3/NFS3RoadGeometry.h"
#include <algorithm>
#include <glm/glm.hpp>
#include <limits>
#include <span>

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
