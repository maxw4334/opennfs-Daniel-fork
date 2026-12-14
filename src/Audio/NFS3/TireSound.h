#pragma once
#include <algorithm>
#include <cmath>

namespace OpenNFS::NFS3 {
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
