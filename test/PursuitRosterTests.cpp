#include "../src/Race/OpponentRoster.h"
#include <gtest/gtest.h>
#include <set>

using namespace OpenNFS;

namespace {
    OpponentCatalog Catalog() {
        OpponentCatalog result;
        auto add = [&](char const *id, int vehicleClass, bool police = false) {
            auto car = std::make_shared<CarMenuData>(NFSVersion::NFS_3, id);
            car->id = id;
            car->nfsVersion = NFSVersion::NFS_3;
            car->vehicleClass = static_cast<decltype(car->vehicleClass)>(vehicleClass);
            car->availableToAI = true;
            car->police = police;
            result.push_back(car);
        };
        for (auto const *id : {"diab", "jxjr", "lstm", "scig", "ff50", "merc"}) add(id, 0);
        add("pdiab", 0, true);
        for (auto const *id : {"corv", "cout", "walm", "f355"}) add(id, 1);
        for (auto const *id : {"amd7", "jxk8", "sr42", "hgts"}) add(id, 2);
        return result;
    }
}

TEST(PursuitRoster, EveryRacerIsADifferentCarThePoliceCanName) {
    auto const catalog = Catalog();
    for (auto const *player : {"diab", "ff50", "walm", "jxk8", "hgts"})
        for (std::uint32_t seed = 1; seed < 40; ++seed)
            for (auto const mode : {OpponentMode::SameClass, OpponentMode::Mixed}) {
                auto const field = SelectPursuitRoster(catalog, player, {mode, "", seed}, 3);
                ASSERT_EQ(field.size(), 3u);
                std::set<std::string> makes{RadioMake(player)};
                for (auto const &car : field) {
                    EXPECT_NE(car, "pdiab");
                    EXPECT_TRUE(makes.insert(RadioMake(car)).second) << player << " " << car;
                }
            }
}

TEST(PursuitRoster, KeepsAnExplicitChoiceAndFillsLargeFields) {
    auto const catalog = Catalog();
    EXPECT_EQ(SelectPursuitRoster(catalog, "diab", {OpponentMode::SameCar, "", 1}, 3), (std::vector<std::string>(3, "diab")));
    EXPECT_EQ(SelectPursuitRoster(catalog, "diab", {OpponentMode::SpecificCar, "f355", 1}, 2), (std::vector<std::string>(2, "f355")));
    auto const field = SelectPursuitRoster(catalog, "diab", {OpponentMode::SameClass, "", 1}, 13);
    EXPECT_EQ((std::set<std::string>(field.begin(), field.end())).size(), 13u);
}
