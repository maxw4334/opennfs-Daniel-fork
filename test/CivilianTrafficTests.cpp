#include "../src/Race/Agents/CivilianTraffic.h"
#include <gtest/gtest.h>

using namespace OpenNFS;

namespace {
    RaceLine Pass(std::vector<CivilianAhead> cars, float current = 0, float low = -4, float high = 4, float speed = 55) {
        return PassCivilians(cars, current, 0, low, high, speed);
    }
}

TEST(CivilianTraffic, KeepsItsLineWithNobodyNear) {
    EXPECT_FLOAT_EQ(Pass({}).offset, 0.f);
    EXPECT_FLOAT_EQ(Pass({{300, 0, 18}}).offset, 0.f);  // eight seconds off
    EXPECT_FLOAT_EQ(Pass({{-20, 0, 18}}).offset, 0.f);  // behind
    EXPECT_FLOAT_EQ(Pass({{40, 0, 60}}).offset, 0.f);   // pulling away
}

TEST(CivilianTraffic, MovesOverInGoodTimeWithoutSlowing) {
    auto const slow = Pass({{100, .5f, 18}});
    EXPECT_LT(slow.offset, -1.5f);
    EXPECT_GT(slow.speedLimit, 100.f);
    // Closing at 75 m/s: 40 m would be half a second.
    auto const oncoming = Pass({{170, -.5f, -20}});
    EXPECT_GT(oncoming.offset, 1.4f);
    EXPECT_GT(oncoming.speedLimit, 100.f);
}

TEST(CivilianTraffic, ThreadsBetweenBothDirections) {
    auto const line = Pass({{90, 3.5f, 18}, {180, -3.5f, -20}});
    EXPECT_NEAR(line.offset, 0.f, 1.2f);
    EXPECT_GT(line.speedLimit, 100.f);
}

TEST(CivilianTraffic, BrakesWhenThereIsNoWayRound) {
    auto const line = Pass({{70, 0, 15}}, 0, -1, 1);
    EXPECT_LT(line.speedLimit, 40.f);
    EXPECT_GE(line.speedLimit, 15.f);
}

TEST(CivilianTraffic, DoesNotSwerveThroughACarAlongside) {
    // A car beside on the left, another ahead: goes right or stays, never across the one alongside.
    auto const line = Pass({{1, -2.6f, 50}, {60, .3f, 18}}, 0);
    EXPECT_GT(line.offset, -.5f);
}

TEST(CivilianTraffic, KnowsALaneChangeTakesTime) {
    CivilianAhead car{100, 0, 18};
    car.Settle(24, 24, 0, 0);
    EXPECT_NEAR(car.At(4), 2.f, .2f); // half way after its look-ahead distance
    car.Settle(96, 24, 0, 0);
    EXPECT_NEAR(car.At(4), 4.f, .2f);
    car.Settle(0, 24, -3, 0);
    EXPECT_NEAR(car.At(4), -3.f, .01f);
    car.Settle(96, 24, -3, 0, -3); // running three metres wide throughout
    EXPECT_NEAR(car.At(0), -3.f, .2f);
}
