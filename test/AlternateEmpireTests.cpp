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

TEST(AlternateEmpire, PostsLineTheFacesOfAPillar) {
    // Five metres square, as in the tunnel.
    AlternateEmpire::Outline pillar{{{0, 0}, {5, 0}}, {{5, 0}, {5, 5}}, {{5, 5}, {0, 5}}, {{0, 5}, {0, 0}}};
    auto const posts = AlternateEmpire::LineWithPosts(pillar, 1.f);
    ASSERT_FALSE(posts.empty());
    for (auto const &post : posts) { // none sticks out
        EXPECT_GE(std::min({post.at.x, post.at.z, 5 - post.at.x, 5 - post.at.z}), post.radius - .01f);
        EXPECT_FLOAT_EQ(post.at.y, 1.f);
    }
    for (float s = 0; s <= 5.f; s += .25f) { // and nothing gets far into a face or a corner
        float gap = 9.f;
        for (auto const &post : posts) gap = std::min(gap, glm::distance(glm::vec2(post.at.x, post.at.z), glm::vec2(s, 0)) - post.radius);
        EXPECT_LT(gap, .6f) << s;
    }
}
