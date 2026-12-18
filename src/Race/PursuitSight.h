#pragma once
#include <glm/glm.hpp>
#include <algorithm>

namespace OpenNFS {
    // Supplement Bullet's static mesh ray with the original simulation's road
    // boundaries. Reject shortcuts through hills, walls and stacked roads.
    template<class Road>
    bool ClearRoadSight(Road const &road, unsigned start, unsigned end, glm::vec3 from, glm::vec3 to) {
        unsigned n=unsigned(road.size());
        if (start>=n || end>=n) return false;
        unsigned forward=(end+n-start)%n;
        unsigned steps=std::min(forward,n-forward);
        if (steps>32) return false; // 120 m radio range at ~6 m per row
        for (unsigned k=1;k<steps;++k) {
            auto const &r=road[(start+(forward==steps ? k : n-k))%n];
            float denom=glm::dot(to-from,r.forward);
            if (std::abs(denom)<.001f) continue;
            float t=glm::dot(r.position-from,r.forward)/denom;
            if (t<=0 || t>=1) continue;
            auto p=from+(to-from)*t-r.position;
            float side=glm::dot(p,r.right);
            if (side < -glm::length(r.leftWall) || side > glm::length(r.rightWall)) return false;
            if (glm::dot(p,r.normal)<-.2f) return false;
        }
        return true;
    }
}
