#pragma once
#include <algorithm>
#include <glm/glm.hpp>
#include <span>

namespace OpenNFS {
    // PC object flags are ORed across faces. A tunnel span can therefore
    // acquire the same kind as a small roadside prop. Units are metres.
    inline bool IsStructuralSpan(std::span<glm::vec3 const> vertices) {
        if (vertices.empty()) return false;
        auto lo = vertices.front(), hi = lo;
        for (auto const &p : vertices) {
            lo = glm::min(lo, p);
            hi = glm::max(hi, p);
        }
        auto size = hi - lo;
        return std::max(size.x, size.z) >= 8.f ||
               (std::min(size.x, size.z) >= 3.f && std::max(size.x, size.z) >= 5.f);
    }
    // PS1 NFS III marks parts of Hometown's covered bridges knockable (type 2): 5.2 m tall boards that
    // toppled on their own. On PS1, anything 4 m tall is structure; PC road signs that tall stay knockable.
    inline bool IsPS1Structure(std::span<glm::vec3 const> vertices) {
        if (IsStructuralSpan(vertices)) return true;
        if (vertices.empty()) return false;
        float lo = vertices.front().y, hi = lo;
        for (auto const &p : vertices) { lo = std::min(lo, p.y); hi = std::max(hi, p.y); }
        return hi - lo >= 4.f;
    }
}
