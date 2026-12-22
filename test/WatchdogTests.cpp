#include "../src/Util/Watchdog.h"
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <vector>

using namespace OpenNFS;
using Verdict = Watchdog::Verdict;

namespace {
    constexpr std::uint64_t MB = 1ull << 20;
    std::string Text(char const *file) {
        std::ifstream in(file);
        return {std::istreambuf_iterator<char>(in), {}};
    }
    void Fill(std::vector<char> &data, std::size_t size) { data.assign(size, 1); }
}

TEST(Watchdog, JudgesMemoryFreezesAndClosing) {
    Watchdog::Limits const limits;
    EXPECT_EQ(Watchdog::Judge(limits, 1500 * MB, 0, .01, false), Verdict::Fine);
    EXPECT_EQ(Watchdog::Judge(limits, 1500 * MB, 1200 * MB, 2, false), Verdict::Fine); // a track loading
    EXPECT_EQ(Watchdog::Judge(limits, 900 * MB, 0, 25, false), Verdict::Note);
    EXPECT_EQ(Watchdog::Judge(limits, 2900 * MB, 1200 * MB, 5, false), Verdict::GrowingWhileFrozen);
    EXPECT_EQ(Watchdog::Judge(limits, 6200 * MB, 0, .01, false), Verdict::TooMuchMemory);
    EXPECT_EQ(Watchdog::Judge(limits, 900 * MB, 0, 5, true), Verdict::Fine);
    EXPECT_EQ(Watchdog::Judge(limits, 900 * MB, 0, 11, true), Verdict::StuckClosing);
}

#ifndef _WIN32
TEST(WatchdogDeathTest, EndsARunaway) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    std::filesystem::remove("watchdog-test.txt");
    EXPECT_EXIT({
        Watchdog guard({Watchdog::Memory() + 60 * MB, 1ull << 40, 100, 10}, "watchdog-test.txt");
        std::vector<char> data;
        Fill(data, 100 * MB);
        for (int i = 0; i < 100; ++i) { guard.Beat("racing"); std::this_thread::sleep_for(std::chrono::milliseconds(50)); }
    }, testing::ExitedWithCode(3), "");
    EXPECT_NE(Text("watchdog-test.txt").find("too much memory"), std::string::npos);
    EXPECT_NE(Text("watchdog-test.txt").find("doing: racing"), std::string::npos);
}

TEST(WatchdogDeathTest, EndsAStuckExit) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    std::filesystem::remove("watchdog-test2.txt");
    EXPECT_EXIT({
        Watchdog guard({1ull << 40, 1ull << 40, 100, .5}, "watchdog-test2.txt");
        guard.Closing();
        std::this_thread::sleep_for(std::chrono::seconds(8));
    }, testing::ExitedWithCode(0), "");
    EXPECT_NE(Text("watchdog-test2.txt").find("stuck while closing"), std::string::npos);
}
#endif
