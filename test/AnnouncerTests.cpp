#include "../src/Race/Announcer.h"
#include <gtest/gtest.h>

using namespace OpenNFS;
using Announcer::Line;
using Lines = std::vector<Line>;

TEST(Announcer, LapLines) {
    EXPECT_EQ(Announcer::AtLap({4001}, 2, {}), Lines{Line::FinalLap});
    EXPECT_EQ(Announcer::AtLap({4000}, 2, {}), Lines{Line::ItsTheFinalLap});
    EXPECT_EQ(Announcer::AtLap({4001}, 2, 4100), (Lines{Line::LapRecord, Line::FinalLap}));
    EXPECT_EQ(Announcer::AtLap({4000}, 4, {}), Lines{Line::Lap2});
    EXPECT_EQ(Announcer::AtLap({4000, 3901}, 4, {}), (Lines{Line::YourBestLap, Line::Lap3}));
    EXPECT_EQ(Announcer::AtLap({3800, 3901}, 4, 3950), Lines{Line::Lap3}); // the record is now 3800
    EXPECT_TRUE(Announcer::AtLap({4000, 3900}, 2, {}).empty());          // finished
    EXPECT_TRUE(Announcer::AtLap({}, 2, {}).empty());
}
TEST(Announcer, FinishLines) {
    EXPECT_EQ(Announcer::AtFinish(1, 4, {1, false, false}), (Lines{Line::WonTheRace, Line::TopTen}));
    EXPECT_EQ(Announcer::AtFinish(3, 4, {1, true, true}), (Lines{Line::Third, Line::BestTimeAndLap}));
    EXPECT_EQ(Announcer::AtFinish(4, 4, {0, false, true}), (Lines{Line::Last, Line::BestLap}));
    EXPECT_EQ(Announcer::AtFinish(2, 2, {}), Lines{Line::Second});
    EXPECT_EQ(Announcer::AtFinish(8, 9, {4, false, true}), (Lines{Line::Eighth, Line::TopTenAndLap}));
    EXPECT_EQ(Announcer::AtFinish(1, 1, {2, false, false}), Lines{Line::TopTen}); // alone, nobody to beat
}
TEST(TrackRecords, KeepsTheTenBestAndSurvivesAReload) {
    auto const folder = std::filesystem::temp_directory_path() / "opennfs-records-test";
    std::filesystem::remove_all(folder);
    auto const file = folder / "records.txt";
    {
        TrackRecords records(file);
        auto placed = records.Add("4:Empire City", "bmw m5", 8000, 3900);
        EXPECT_EQ(placed.rank, 1);
        EXPECT_FALSE(placed.bestTime || placed.lapRecord); // nothing to beat yet
        placed = records.Add("4:Empire City", "f355", 7900, 3950);
        EXPECT_TRUE(placed.bestTime);
        EXPECT_FALSE(placed.lapRecord);
        for (int i = 0; i < 8; ++i) (void)records.Add("4:Empire City", "f355", 8100 + i, 4000);
        EXPECT_EQ(records.Add("4:Empire City", "slow", 9000, 3800).rank, 0);
        records.Save();
    }
    TrackRecords const records(file);
    auto const table = records.Of("4:Empire City");
    ASSERT_EQ(table.races.size(), 10u);
    EXPECT_EQ(table.races.front().ticks, 7900);
    EXPECT_EQ(table.races[1].car, "bmw_m5");
    EXPECT_EQ(table.races.back().ticks, 8107);
    ASSERT_TRUE(table.lap);
    EXPECT_EQ(table.lap->ticks, 3800);
    EXPECT_TRUE(records.Of("3:Hometown").races.empty());
    { std::ofstream(file, std::ios::app) << "race nonsense\nlap -4 x y\n\nrace 5\n"; }
    EXPECT_EQ(TrackRecords(file).Of("4:Empire City").races.size(), 10u);
    std::filesystem::remove_all(folder);
}
