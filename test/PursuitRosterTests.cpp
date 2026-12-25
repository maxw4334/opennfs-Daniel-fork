#include "../src/Race/OpponentRoster.h"
#include "../src/Race/HighStakesPolice.h"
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

TEST(PursuitRoster, RacersNeverDrivePoliceCars) {
    OpponentCatalog catalog;
    for (auto const *id : {"diab", "corv", "sr42", "lstm", "lcop", "vcop"}) {
        auto car = std::make_shared<CarMenuData>(NFSVersion::NFS_3, id);
        car->availableToAI = true;
        car->police = std::string(id) == "lcop" || std::string(id) == "vcop";
        catalog.push_back(car);
    }
    for (std::string const player : {"traffic/origpursuit/0005", "lcop", "diab"})
        for (auto const mode : {OpponentMode::SameClass, OpponentMode::Mixed, OpponentMode::SameCar, OpponentMode::SpecificCar})
            for (std::string const chosen : {"vcop", "corv"}) {
                OpponentSettings settings;
                settings.mode = mode;
                settings.car = chosen;
                auto const roster = SelectPursuitRoster(catalog, player, settings, 3);
                ASSERT_EQ(roster.size(), 3u);
                for (auto const &car : roster) {
                    EXPECT_NE(car, "lcop"); EXPECT_NE(car, "vcop");
                    EXPECT_EQ(car.find("traffic"), std::string::npos);
                }
            }
}

TEST(PursuitRoster, HighStakesOfficersRaceNobodyInAPursuitCar) {
    OpponentCatalog catalog;
    auto add = [&](char const *id, int serial, std::uint32_t flags) {
        auto car = std::make_shared<CarMenuData>(NFSVersion::NFS_4, id);
        car->serial = decltype(car->serial)(serial);
        car->vehicleFlags = flags;
        car->police = flags & 0x10;
        catalog.push_back(car);
    };
    add("mcf1", 1, 0); add("ldia", 2, 0); add("pcor", 3, 0x10); add("p911", 4, 0); add("pbmw", 5, 0x10); add("bmw5", 6, 0);
    for (auto const *player : {"pcor", "traffic/pursuit/suv", "mcf1"})
        for (std::uint32_t seed = 1; seed < 20; ++seed) {
            auto const field = SelectPursuitRoster(catalog, player, {OpponentMode::SameClass, "", seed}, 3);
            ASSERT_EQ(field.size(), 3u);
            for (auto const &car : field) EXPECT_TRUE(car != "pcor" && car != "pbmw" && car != player) << car;
            EXPECT_EQ(std::set<std::string>(field.begin(), field.end()).size(), 3u);
        }
}

TEST(HighStakesPolice, TracksGetTheirOwnPatrols) {
    EXPECT_EQ(HighStakes::PatrolCars("germany")[0], "pbmw@germ");
    EXPECT_EQ(HighStakes::PatrolCars("france")[3], "pcor@fran");
    EXPECT_EQ(HighStakes::PatrolCars("hometown")[0], "traffic/pursuit/caprice");
    EXPECT_EQ(HighStakes::PatrolCars("rockypas")[0], "traffic/pursuit/suv");
    EXPECT_EQ(HighStakes::PatrolCars("gt1")[0], "traffic/pursuit/caprice");
}
