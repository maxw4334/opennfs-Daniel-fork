#include "../../src/Camera/DrivingView.h"
#include <stdexcept>

int main() {
    using namespace OpenNFS;
    auto require = [](bool ok) { if (!ok) throw std::runtime_error("Driving camera regression"); };
    auto view = DrivingView::Cockpit;
    for (auto expected : {DrivingView::Near, DrivingView::Far, DrivingView::Orbit, DrivingView::Cockpit}) {
        view = NextDrivingView(view);
        require(view == expected);
    }
    ChaseOffset at60, at144;
    glm::vec3 const initial{0, 1, -4}, turned{-4, 1, 0};
    at60.Update(initial, 0, true);
    at144.Update(initial, 0, true);
    auto const first = at60.Update(turned, 1.f / 60, false);
    require(first.x < 0 && first.x > turned.x && first.z < 0); // Visible lag, not rigid yaw.
    glm::vec3 a, b;
    for (unsigned i = 1; i < 60; ++i) a = at60.Update(turned, 1.f / 60, false);
    for (unsigned i = 0; i < 144; ++i) b = at144.Update(turned, 1.f / 144, false);
    require(glm::distance(a, b) < .0001f);
    require(at60.Update(initial, 0, true) == initial); // Reset/vehicle switch.
    auto const clipped = ClearChaseView({}, {0,0,-6}, .5f);
    require(std::abs(clipped.z + 2.7f) < .001f);
    require(ClearChaseView({}, initial, 1.f) == initial);
    ChaseOffset spin;
    spin.Update(initial, 0, true);
    for (int i=0;i<60;++i)
        require(std::abs(spin.Update({0,1,4}, 1.f/60, false).z) >= 1.5f);
    require(at60.Update(turned, 0, false) == initial); // Paused camera.
}
