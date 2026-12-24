#pragma once
#include <algorithm>
#include <cstddef>
#include <glm/glm.hpp>
#include <vector>

namespace OpenNFS {
    // A place on the map, x to the right and y up, from an offset in the world's x and z. Seen from above, the world's z
    // points down when x points right: taking them as they are drew every track mirrored.
    // forward: the driver's direction, which is then up; without one the whole track is drawn like the original's map.
    constexpr glm::vec2 OnMap(glm::vec2 offset) { return {-offset.x, offset.y}; }
    constexpr glm::vec2 OnMap(glm::vec2 offset, glm::vec2 forward) {
        return {offset.y * forward.x - offset.x * forward.y, offset.x * forward.x + offset.y * forward.y};
    }

    // How NFS III itself draws its map (read from the PC game, 0048cdb0 to 0048e760): a closed line through about 128 of
    // the road's rows, sized by the point furthest from the middle of the world. At zoom 1 that point touches the edge of
    // the map; the game starts at zoom 3 and goes up to 4, with the driver in the middle.
    struct OriginalMap {
        static constexpr float DefaultZoom = 3.f;
        std::vector<glm::vec2> line;
        float radius{1.f};
        explicit OriginalMap(std::vector<glm::vec2> const &rows = {}) {
            std::size_t const step = std::max<std::size_t>(1, rows.size() / 128);
            for (std::size_t i = 0; i < rows.size(); i += step) {
                line.push_back(rows[i]);
                radius = std::max(radius, glm::length(rows[i]));
            }
        }
        // Which way is up: where the road goes from twelve rows behind to twelve rows ahead. The car's own nose is not
        // used, so the map stays calm while sliding.
        static glm::vec2 Up(std::vector<glm::vec2> const &rows, std::size_t row) {
            if (rows.size() < 2) return {0, 1};
            std::size_t const n = rows.size(), reach = std::min<std::size_t>(12, (n - 1) / 2);
            glm::vec2 const way = rows[(row + reach) % n] - rows[(row % n + n - reach) % n];
            float const length = glm::length(way);
            return length > .001f ? way / length : glm::vec2(0, 1);
        }
        // Dots are the car's paint at up to four times its brightness, so dark cars can be told apart too.
        static glm::vec3 Dot(glm::vec3 paint) {
            float const value = std::max({paint.r, paint.g, paint.b});
            if (value < .001f) return glm::vec3(.1f);
            return paint * (std::clamp(value * 4.f, .1f, 1.f) / value);
        }
    };
}
