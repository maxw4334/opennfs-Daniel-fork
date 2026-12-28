#pragma once
#include <algorithm>
#include <cmath>

namespace OpenNFS {
    // Two cars touching. The original response turns a shove at the rear bumper into lift and roll as well: a cruiser
    // nudging a car at 45 mph on a sloping verge went over its roof (owner's capture). Speed and spin are kept as they
    // come out; only what throws a car up or over is limited, and nothing it was already doing before the touch.
    template <class Vector, class Basis>
    void SteadyAfterContact(Basis const &basis, Vector const &velocityBefore, Vector const &turningBefore, Vector &velocity, Vector &turning) {
        constexpr float Lift = .8f;     // m/s
        constexpr float Tumble = .06f;  // turns per second about anything but the car's own upright axis
        velocity.y = std::min(velocity.y, std::max(velocityBefore.y, 0.f) + Lift);
        Vector const up{basis[3], basis[4], basis[5]};
        auto const spin = [&](Vector const &v) { return v.x * up.x + v.y * up.y + v.z * up.z; };
        auto const rest = [&](Vector const &v) { float const s = spin(v); return Vector{v.x - up.x * s, v.y - up.y * s, v.z - up.z * s}; };
        auto const length = [](Vector const &v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); };
        auto const now = rest(turning);
        float const tumble = length(now), allowed = length(rest(turningBefore)) + Tumble;
        if (tumble <= allowed) return;
        float const keep = allowed / tumble, s = spin(turning);
        turning = Vector{up.x * s + now.x * keep, up.y * s + now.y * keep, up.z * s + now.z * keep};
    }
}
