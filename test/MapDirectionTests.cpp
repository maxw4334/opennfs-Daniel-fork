#include "../src/Renderer/MapDirection.h"
#include <gtest/gtest.h>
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
