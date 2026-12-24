#include "../src/Renderer/MapDirection.h"
#include <gtest/gtest.h>
#include <cmath>
#include <vector>

using OpenNFS::OnMap;

TEST(MapDirection, RightOfTheCarIsRightOnTheMap) {
    for (glm::vec2 const f : {glm::vec2(1, 0), glm::vec2(0, 1), glm::vec2(-.6f, .8f)}) {
        auto const right = glm::cross(glm::vec3(f.x, 0, f.y), glm::vec3(0, 1, 0)); // as the camera sees it
        EXPECT_NEAR(OnMap({right.x, right.z}, f).x, 1.f, 1e-5f);
        EXPECT_NEAR(OnMap({right.x, right.z}, f).y, 0.f, 1e-5f);
        EXPECT_NEAR(OnMap(f, f).y, 1.f, 1e-5f);
        // The whole-track map turns the same way round.
        auto const a = OnMap(f), b = OnMap({right.x, right.z});
        EXPECT_NEAR(a.x * b.y - a.y * b.x, -1.f, 1e-5f);
    }
}

TEST(OriginalMap, FollowsTheRoadLikeThePcGame) {
    std::vector<glm::vec2> rows;
    for (int i = 0; i < 1000; ++i) rows.emplace_back(500.f * std::cos(i * .0062831853f), 300.f * std::sin(i * .0062831853f));
    OpenNFS::OriginalMap const map(rows);
    EXPECT_EQ(map.line.size(), 143u); // every seventh row
    EXPECT_NEAR(map.radius, 500.f, .01f);
    // The road runs along +z where it starts, also seen from the last row across the seam.
    for (std::size_t const row : {std::size_t(0), std::size_t(999)}) EXPECT_GT(OpenNFS::OriginalMap::Up(rows, row).y, .99f);
    EXPECT_NEAR(OpenNFS::OriginalMap::Dot({.2f, .1f, 0}).r, .8f, 1e-4f);
    EXPECT_NEAR(OpenNFS::OriginalMap::Dot({1, .5f, 0}).g, .5f, 1e-4f);
}
