#include "../src/UI/PerformanceOverlay.h"
#include <gtest/gtest.h>

using OpenNFS::FrameTimes;

TEST(FrameTimes, RateLowsAndOrder) {
    FrameTimes frames;
    EXPECT_EQ(frames.Fps(), 0.f);
    for (int i = 0; i < 990; ++i) frames.Add(10.f);
    for (int i = 0; i < 10; ++i) frames.Add(50.f);
    EXPECT_FLOAT_EQ(frames.Back(0), 50.f);
    EXPECT_FLOAT_EQ(frames.Back(10), 10.f);
    EXPECT_NEAR(frames.Low(), 20.f, .01f); // the slowest hundredth
    for (int i = 0; i < 200; ++i) frames.Add(5.f);
    EXPECT_NEAR(frames.Fps(), 200.f * 101 / 100, 60.f);
    for (int i = 0; i < 5000; ++i) frames.Add(4.f); // the old ones have been overwritten
    EXPECT_EQ(frames.Count(), FrameTimes::Kept);
    EXPECT_NEAR(frames.Fps(), 250.f, .01f);
    EXPECT_NEAR(frames.Low(), 250.f, .01f);
}
