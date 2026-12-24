#include "../src/Race/PS1Cars.h"
#include "../src/Race/PoliceScript.h"
#include <gtest/gtest.h>
#include <set>

using namespace OpenNFS;

namespace {
    std::vector<char> Bytes(std::vector<std::int32_t> const &v) {
        std::vector<char> bytes(v.size() * 4);
        std::memcpy(bytes.data(), v.data(), bytes.size());
        return bytes;
    }
}

TEST(PoliceScript, ReadsAllThreeKinds) {
    constexpr int One = 65536;
    auto const script = ParsePoliceScript(Bytes({3, 1, 50, 1, 1, 1, 2, 175, -1, 2, 0,
        3, 33, -1, 10 * One, 2 * One, -5 * One, One, 0, 0, 0, One, 0, One / 2, 0, -One, 70, 90, 42}));
    ASSERT_TRUE(script);
    ASSERT_EQ(script->patrols.size(), 1u);
    EXPECT_EQ(script->patrols[0].row, 50u);
    ASSERT_EQ(script->roadblocks.size(), 1u);
    EXPECT_EQ(script->roadblocks[0].direction, -1);
    ASSERT_EQ(script->traps.size(), 1u);
    EXPECT_FLOAT_EQ(script->traps[0].position.x, -10.f); // game space mirrors X
    EXPECT_FLOAT_EQ(script->traps[0].position.z, -5.f);
    EXPECT_FLOAT_EQ(script->traps[0].facing.x, -.5f);
    EXPECT_FLOAT_EQ(script->traps[0].facing.z, -1.f);
}

TEST(PoliceScript, RejectsDamagedFiles) {
    EXPECT_FALSE(ParsePoliceScript({}));
    EXPECT_FALSE(ParsePoliceScript(Bytes({2, 1, 50, 1, 1, 1})));    // one record missing
    EXPECT_FALSE(ParsePoliceScript(Bytes({1, 9, 50, 1, 1, 1})));    // unknown kind
    EXPECT_FALSE(ParsePoliceScript(Bytes({1, 1, 50, 1, 1, 1, 7}))); // something left over
}

TEST(PoliceScript, AlternateEmpireKeepsSharedRoad) {
    PoliceScript script;
    script.roadblocks = {{100, 1}, {349, 1}, {500, 1}, {879, 1}, {900, -1}};
    MoveToAlternateEmpire(script);
    ASSERT_EQ(script.roadblocks.size(), 2u);
    EXPECT_EQ(script.roadblocks[0].row, 100u);
    EXPECT_EQ(script.roadblocks[1].row, 1181u);
    EXPECT_EQ(NFS3::ReleasedEmpireRow(700), -1);
    EXPECT_EQ(NFS3::ReleasedEmpireRow(1510), 1229);
}

TEST(PoliceScript, NothingWithoutTheDisc) {
    EXPECT_FALSE(LoadPoliceScript("nowhere", "zzztr02b", 8, false));
    EXPECT_FALSE(LoadPoliceScript("nowhere", "trk000", -1, false));
}

TEST(PS1Cars, EachListedOnceWithHandling) {
    std::set<std::string_view> ids;
    for (auto const &car : PS1::Cars) {
        EXPECT_TRUE(ids.insert(car.id).second) << car.id;
        EXPECT_FALSE(car.handling.empty());
    }
    EXPECT_EQ(PS1::FindCar("zcop1")->kind, PS1::CarKind::Police);
    EXPECT_EQ(PS1::FindCar("zsdiab"), nullptr);
}
