#include "../src/Preferences.h"
#include <chrono>

int main() {
    using namespace OpenNFS;
    UserSettings u;
    auto &v = u.graphics;
    if (v.fps != 60) return 10;
    if (v.FilterLimit(16, false) != 8 || v.FilterLimit(16, true) != 1) return 1;
    v.width = 3840; v.height = 2160; v.fullscreen = true;
    v.fps = 240; v.samples = 4; v.shadowSize = 4096; v.anisotropy = 16;
    v.vsync = v.crispWorld = v.crispHud = v.crispParticles = true;
    if (v.FilterLimit(4, false) != 4 || v.FilterLimit(16, false) != 16) return 2;
    auto const dir = std::filesystem::temp_directory_path() /
        ("onfs-video-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!std::filesystem::create_directory(dir)) return 3;
    auto const path = dir / "settings.json";
    auto saved = Preferences::Snapshot(u);
    Preferences::Save(path, saved);
    if (Preferences::Snapshot(Preferences::Load(path, dir)) != saved) return 4;
    Preferences::Save(path, {{"msaa", 7}, {"frameLimit", 17}, {"windowWidth", 3},
                             {"shadowSize", 9999}, {"anisotropy", 9}});
    auto const clean = Preferences::Load(path, dir).graphics;
    std::filesystem::remove(path);
    std::filesystem::remove(dir);
    if (clean.samples || clean.fps != 60 || clean.width || clean.height || clean.shadowSize != 2048 ||
        clean.anisotropy != 8) return 5;
    for (int fps : v.caps) {
        FrameSchedule schedule;
        double start = 1;
        if (!fps) {
            if (schedule.Deadline(start, 1.001, 0) != 1.001) return 6;
            continue;
        }
        for (int n = 1; n <= 1000; ++n) {
            double end = schedule.Deadline(start, start + .001, fps);
            if (std::abs(end - (1. + double(n)/fps)) > 1e-8) return 7;
            start = end + .0002;
        }
        if (schedule.Deadline(start, start+2, fps) != start+2) return 8;
    }
}
