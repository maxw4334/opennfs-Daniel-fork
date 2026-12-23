#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace OpenNFS {
    struct GraphicsOptions {
        int width{}, height{}, fps{60}, samples{}, anisotropy{8}, shadowSize{2048};
        bool fullscreen{}, vsync{}, crispHud{}, crispParticles{}, crispWorld{};
        bool hdr{};          // an extra, off until asked for; also needs Windows HDR
        int hdrPeak{};       // nits of the brightest highlight; 0 uses what the screen reports to Windows
        int hdrPaperWhite{}; // nits of ordinary white; 0 follows Windows' SDR brightness slider
        int hdrBlack{};      // -10 to 10: darker or lighter shadows; 0 leaves them as drawn
        int night{1};        // 0 original, 1 dark, 2 darkest
        static constexpr std::array nights{0, 1, 2};
        float NightLight() const { return night == 0 ? 1.f : night == 1 ? .5f : .28f; }
        static constexpr std::array caps{0, 30, 60, 90, 120, 144, 165, 180, 240, 360, 480};
        static constexpr std::array aa{0, 2, 4, 8};
        static constexpr std::array af{1, 2, 4, 8, 16};
        static constexpr std::array shadows{1024, 2048, 4096};
        static int Index(auto const &choices, int value) {
            auto it = std::find(choices.begin(), choices.end(), value);
            return it == choices.end() ? -1 : static_cast<int>(it - choices.begin());
        }
        void Validate() {
            if (Index(caps, fps) < 0) fps = 60;
            if (Index(aa, samples) < 0) samples = 0;
            if (Index(af, anisotropy) < 0) anisotropy = 8;
            if (Index(shadows, shadowSize) < 0) shadowSize = 2048;
            if (hdrPeak) hdrPeak = std::clamp(hdrPeak, 250, 4000);
            if (hdrPaperWhite) hdrPaperWhite = std::clamp(hdrPaperWhite, 80, 500);
            hdrBlack = std::clamp(hdrBlack, -10, 10);
            if (Index(nights, night) < 0) night = 1;
            if (width < 640 || height < 480 || width > 16384 || height > 16384) width = height = 0;
        }
        float FilterLimit(float maximum, bool classic) const {
            return classic ? 1.f : std::clamp(float(anisotropy), 1.f, std::max(1.f, maximum));
        }
    };

    // Deadlines follow the original phase, without accumulating sleep overshoot.
    struct FrameSchedule {
        double next{};
        int previous{};
        double Deadline(double start, double now, int fps) {
            if (fps <= 0) { next = 0; previous = 0; return now; }
            double const step = 1.0 / fps;
            if (fps != previous || next < start - step || next > start + step) next = start;
            previous = fps;
            next += step;
            if (next < now - step) next = now;
            return std::max(now, next);
        }
    };
}
