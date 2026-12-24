#pragma once
#include <glm/glm.hpp>

namespace OpenNFS {
    // A place on the map, x to the right and y up, from an offset in the world's x and z. Seen from above, the world's z
    // points down when x points right: taking them as they are drew every track mirrored.
    // forward: the driver's direction, which is then up; without one the whole track is drawn like the original's map.
    constexpr glm::vec2 OnMap(glm::vec2 offset) { return {-offset.x, offset.y}; }
    constexpr glm::vec2 OnMap(glm::vec2 offset, glm::vec2 forward) {
        return {offset.y * forward.x - offset.x * forward.y, offset.x * forward.x + offset.y * forward.y};
    }
}
