#include "../src/Race/PursuitSupport.h"
#include <gtest/gtest.h>
#include <vector>

using namespace OpenNFS;
using Support = PursuitSupport;

namespace {
    struct Row { glm::vec3 position{}, normal{0, 1, 0}, forward{0, 0, 1}, right{1, 0, 0}, leftWall{}, rightWall{}; };
    std::vector<Row> Road(float left, float right) { return {{{}, {0, 1, 0}, {0, 0, 1}, {1, 0, 0}, {-left, 0, 0}, {right, 0, 0}}}; }
}

TEST(PursuitSupport, AsksThenWaitsForTheAnswerBeforeSettingUp) {
    Support support;
    float time = 0;
    Support::Step step;
    while (step.order == Support::Order::None && time < 60) step = support.Update(.1f, time += .1f, true, false, true);
    EXPECT_EQ(step.order, Support::Order::Ask);
    EXPECT_EQ(step.kind, Support::Kind::Roadblock);
    EXPECT_NEAR(time, Support::ChaseBeforeAsking, .3f);
    float waited = 0;
    step = {};
    while (step.order == Support::Order::None && waited < 60) step = support.Update(.1f, time += .1f, true, (waited += .1f) < 7.f, true);
    EXPECT_EQ(step.order, Support::Order::SetUp);
    EXPECT_NEAR(waited, 7.f, .3f); // the radio exchange ends first
    support.Placed();
    EXPECT_EQ(support.Update(100.f, 200.f, true, false, true).order, Support::Order::None);
}

TEST(PursuitSupport, NeverAsksWithoutAChaseOrAnOfficerAndCancelsWithTheChase) {
    Support support;
    for (int i = 0; i < 100; ++i) {
        EXPECT_EQ(support.Update(1.f, 5.f, true, false, true).order, Support::Order::None);
        EXPECT_EQ(support.Update(1.f, 50.f, false, false, true).order, Support::Order::None);
    }
    EXPECT_EQ(support.Update(1.f, 50.f, true, false, true).order, Support::Order::Ask);
    EXPECT_EQ(support.Update(1.f, 0.f, true, true, true).order, Support::Order::None);
    EXPECT_TRUE(support.Asked()); // a ticket is not an escape
    EXPECT_EQ(support.Update(Support::GiveUp, 0.f, true, true, true).order, Support::Order::None);
    EXPECT_FALSE(support.Asked());
}

TEST(PursuitSupport, TakesTurnsBetweenKindsAndSides) {
    Support support;
    int left[2]{}, total[2]{};
    for (int i = 0; i < 8; ++i) {
        Support::Step step;
        for (int k = 0; k < 100 && step.order != Support::Order::SetUp; ++k) step = support.Update(1.f, 50.f, true, false, true);
        ASSERT_EQ(step.order, Support::Order::SetUp);
        ++total[int(step.kind)];
        left[int(step.kind)] += step.openLeft;
        support.Placed();
        support.Finish();
    }
    EXPECT_EQ(total[0], 4); EXPECT_EQ(total[1], 4);
    EXPECT_EQ(left[0], 2); EXPECT_EQ(left[1], 2);
}

TEST(PursuitSupport, GivesUpWhenThereIsNowhereToPlaceIt) {
    Support support;
    (void)support.Update(1.f, 50.f, true, false, true);
    for (int i = 0; i < 60 && support.Asked(); ++i)
        if (support.Update(1.f, 50.f, true, false, true).order == Support::Order::SetUp) support.NowhereToPlace();
    EXPECT_FALSE(support.Asked());
}

TEST(SpikeStrip, AlwaysLeavesAWayRoundOnTheStatedSide) {
    for (float width = 7.f; width < 40.f; width += .5f)
        for (bool const openLeft : {false, true}) {
            auto const strip = LaySpikeStrip(Road(width * .4f, width * .6f), 0, openLeft);
            if (!strip) { EXPECT_LT(width, 8.f); continue; }
            float const left = std::min(11.f, width * .4f), right = std::min(11.f, width * .6f);
            EXPECT_GE(openLeft ? strip->from + left : right - strip->to, 3.59f);
            EXPECT_GE(strip->Length(), 2.9f);
        }
}

TEST(SpikeStrip, OnlyBurstsTyresThatCrossIt) {
    auto const strip = *LaySpikeStrip(Road(6, 6), 0, true); // open 4.8 m on the left
    auto pass = [&](float x, float from, float to) { return strip.Crossed({x, 0, from}, {x, 0, to}, .9f); };
    EXPECT_EQ(pass(3.f, -1, 1), SpikeStrip::Pass::Hit);
    EXPECT_EQ(pass(3.f, 1, -1), SpikeStrip::Pass::Hit);     // from the other side
    EXPECT_EQ(pass(-3.6f, -1, 1), SpikeStrip::Pass::Clear); // through the gap
    EXPECT_EQ(pass(-2.f, -1, 1), SpikeStrip::Pass::Hit);    // one wheel on it
    EXPECT_EQ(pass(3.f, -3, -1), SpikeStrip::Pass::None);
    EXPECT_EQ(pass(3.f, -300, 1), SpikeStrip::Pass::None);  // put back on the road
}
