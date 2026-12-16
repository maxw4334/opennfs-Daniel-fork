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
        // Tall pieces are structure too: PS1 Hometown's covered bridges have 5.2 m boards marked knockable.
        return std::max(size.x, size.z) >= 8.f || size.y >= 4.f ||
               (std::min(size.x, size.z) >= 3.f && std::max(size.x, size.z) >= 5.f);
    }
}
