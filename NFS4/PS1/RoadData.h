#pragma once
#include <array>
#include <cstdint>
#include <vector>
#include <glm/glm.hpp>

namespace LibOpenNFS::NFS4::PS1 {
    // What cars drive on, in the disc's own coordinates (metres, X not reflected). NFS III's scale: the PC game's is 1.3 times smaller.
    struct RoadQuad {
        std::array<glm::vec3, 4> corners; // two on this row, two on the next, around the edge
        std::uint8_t surface{};           // as in PC tracks: low bits the ground, 0x80 wall, 0x40 objects near, 0x20 covered
    };
    struct RoadSlice {
        glm::vec3 centre{}, right{}, normal{}, forward{};
        float leftLimit{}, rightLimit{};
        unsigned leftLanes{1}, rightLanes{1};
        float leftLaneWidth{}, rightLaneWidth{};
        std::uint16_t laneMask{}; // as in PC tracks: bit 14 is the leftmost of fourteen lanes, 7 and 6 those beside the centre
        bool covered{};           // a tunnel, bridge or overhang
        std::vector<RoadQuad> quads; // side by side across the road
    };
    struct SolidObject {
        glm::vec3 position{};
        float radius{};
        std::uint8_t type{}; // 1 fixed, 2 breaks loose
        std::uint32_t entity{~0u};
    };
    struct RoadData {
        std::vector<RoadSlice> slices;
        std::vector<std::vector<SolidObject>> objects; // per block of rows
        std::vector<unsigned> firstSlice;              // of each block
        // The game's own racing line, a value for each row: metres right of the centre, and how sharply it bends (1 / radius).
        std::vector<float> lineOffset, lineCurvature;
    };
}
