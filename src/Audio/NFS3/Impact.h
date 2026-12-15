#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <span>

namespace OpenNFS::NFS3 {
    // Procedural fallback until the original crash bank slots are mapped.
    // The simulation posts the strongest nearby hit since the last callback.
    class Impact {
        std::atomic<unsigned> pending{};
        unsigned remaining{};
        std::uint32_t noise{137};
        float gain{}, low{};
      public:
        void Post(float speedChange, float distance) {
            if (!std::isfinite(speedChange) || !std::isfinite(distance)) return;
            unsigned level = unsigned(255 * std::clamp((speedChange - 1.2f) / 9.f, 0.f, 1.f)
                                          * std::clamp(1.f - distance / 55.f, 0.f, 1.f));
            auto previous = pending.load();
            while (previous < level && !pending.compare_exchange_weak(previous, level)) {}
        }
        // Stereo at the skid mixer's 44100 Hz. Short noise burst plus a
        // falling low-frequency resonance; merge duplicate car-pair reports.
        void Mix(std::span<float> stereo) noexcept {
            unsigned level = pending.exchange(0);
            if (level && (remaining < 8300 || level > gain * 320.f)) {
                remaining = 13230;
                gain = level / 255.f;
            }
            for (std::size_t i = 0; remaining && i + 1 < stereo.size(); i += 2, --remaining) {
                float t = (13230 - remaining) / 44100.f;
                noise = 1664525u * noise + 1013904223u;
                float x = float(noise >> 8) / 8388608.f - 1.f;
                low += .18f * (x - low);
                float value = gain * (1.f - t/.3f) *
                    (.42f * std::sin(t * (670.f - 710.f*t)) * std::exp(-16.f*t)
                     + (.35f*x + .65f*low) * std::exp(-24.f*t));
                for (unsigned c=0; c<2; ++c)
                    stereo[i+c] = std::clamp(stereo[i+c] + value, -1.f, 1.f);
            }
        }
    };
}
