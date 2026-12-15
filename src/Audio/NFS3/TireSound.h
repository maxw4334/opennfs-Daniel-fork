#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace OpenNFS::NFS3 {
    // Longitudinal wheelspin may produce very little lateral skid.
    // Give hard standing starts a short chirp while first gear engages.
    inline float LaunchSkid(std::uint64_t tick, int gear, float throttle, float kmh, bool wheelspin, bool airborne) {
        if (tick <= 512 || gear != 2 || airborne || throttle <= .6f || kmh < 0 || kmh >= 45.f) return 0.f;
        float const age = float(tick - 512);
        float const chirp = std::clamp((60.f - age) / 32.f, 0.f, 1.f);
        float const load = std::clamp((throttle - .6f) / .35f, 0.f, 1.f);
        return 7.f * load * std::max(chirp, wheelspin ? 1.f : 0.f) * std::min(1.f, (45.f - kmh) / 20.f);
    }

    // A wet road can still squeal even when it cannot take a rubber decal.
    inline float TireSound(float effect, bool grounded, unsigned surface, unsigned weather) {
        if (!grounded || !std::isfinite(effect) || effect <= 0) return 0;
        switch (surface & 15) {
        case 1: case 4: case 7: case 10: case 11: case 12: case 14: break;
        default: return 0;
        }
        float const gain = weather == 0 ? 1.f : weather == 1 ? .65f : .35f;
        return gain * std::sqrt(std::clamp(effect * .1f, 0.f, 1.f));
    }
}
