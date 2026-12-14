#pragma once
#include <algorithm>
#include <cmath>

namespace OpenNFS {
    struct MotorLevels { float low{}, high{}; };
    class PadFeedback {
        float previous{}, impact{};
        bool tracking{};
      public:
        MotorLevels Step(float dt, float kmh, float brake, bool handbrake, bool driving) {
            if (!driving || !(dt > 0 && dt < .25f) || !std::isfinite(kmh)) {
                *this = {};
                return {};
            }
            float const speed = std::abs(kmh);
            impact = std::max(0.f, impact - dt * 5.f);
            // A sharp speed loss is a proxy for an impact across all three solvers.
            if (tracking)
                impact = std::max(impact, std::clamp((previous - speed - 60.f * dt - 5.f) / 28.f, 0.f, 1.f));
            previous = speed;
            tracking = true;
            float const moving = std::clamp((speed - 5.f) / 45.f, 0.f, 1.f);
            return {std::max(impact, .22f * moving * std::clamp(brake, 0.f, 1.f)),
                    std::max(.55f * impact, handbrake ? .42f * moving : 0.f)};
        }
    };
}
