#include "../src/Loaders/AlternateEmpire.h"
#include <gtest/gtest.h>

using namespace OpenNFS;

namespace {
    float Area(std::vector<glm::vec3> const &outline, std::vector<std::array<unsigned, 3>> const &triangles) {
        float area = 0;
        for (auto const &t : triangles)
            area += .5f * glm::length(glm::cross(outline[t[1]] - outline[t[0]], outline[t[2]] - outline[t[0]]));
        return area;
    }
}

TEST(AlternateEmpire, FillsAHoleWithACorner) {
    std::vector<glm::vec3> hole{{0, 0, 0}, {10, 0, 0}, {10, 0, 4}, {4, 0, 4}, {4, 0, 10}, {0, 0, 10}};
    EXPECT_EQ(AlternateEmpire::Triangulate(hole).size(), 4u);
    EXPECT_NEAR(Area(hole, AlternateEmpire::Triangulate(hole)), 64.f, .01f);
    std::reverse(hole.begin(), hole.end());
    EXPECT_NEAR(Area(hole, AlternateEmpire::Triangulate(hole)), 64.f, .01f);
}

TEST(AlternateEmpire, LeavesOtherTracksAlone) {
    LibOpenNFS::Track track;
    auto const done = AlternateEmpire::Finish(track);
    EXPECT_EQ(done.painted + done.holes + done.cliffs + done.narrowed, 0u);
    EXPECT_TRUE(track.globalObjects.empty());
}
