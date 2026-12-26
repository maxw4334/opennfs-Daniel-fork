#include "../src/Race/Agents/DriverPolicy.h"
#include <cmath>
#include <cstdio>
#include <vector>

using namespace OpenNFS;

// Measure the steady pedal crossover on a constant-radius turn. This
// measures requested speed, independent of the tyres and drivetrain.
static float pace(float skill, float radius) {
    std::vector<LibOpenNFS::TrackVRoad> road(100);
    for (unsigned i = 0; i < road.size(); ++i) {
        float a = 6.2831853f * i / road.size();
        road[i].position = {radius * (1 - std::cos(a)), 0, radius * std::sin(a)};
        road[i].right = {std::cos(a), 0, -std::sin(a)};
        road[i].leftWall = -6.f * road[i].right;
        road[i].rightWall = 6.f * road[i].right;
    }
    DriverObservation v{};
    v.road = road;
    v.forward = {0,0,1};
    v.clearance.fill(5);
    v.maximumSpeedKmh = 300;
    v.explicitReverseGear = true;
    TrackFollowingDriver driver(skill);
    float total = 0;
    for (v.driverId = 1; v.driverId <= 7; ++v.driverId) {
        float low = 0, high = 300;
        for (int i = 0; i < 16; ++i) {
            v.speedKmh = (low + high) * .5f;
            if (driver.Decide(v).controls.throttleAxis.value() > 0) low = v.speedKmh;
            else high = v.speedKmh;
        }
        total += low;
    }
    return total / 7;
}

int main() {
    // Projecting zero onto either inner edge (-1 or 1) still hits the island.
    std::vector<glm::vec2> islands{{-1,4},{6,7},{-4,1},{7,8}};
    MergeBlockedSpans(islands);
    if (islands.size() != 2 || islands[0] != glm::vec2(-4,4) || islands[1] != glm::vec2(6,8)) return 1;
    for (float radius : {40.f, 80.f, 150.f}) {
        float easy = pace(.3f,radius), normal = pace(.65f,radius), hard = pace(1.f,radius);
        std::printf("%.0f m: %.1f %.1f %.1f km/h\n", radius, easy, normal, hard);
        // Owner: rivals a minute a lap slower, wanted fair (no grip or power help). The planner was far
        // more cautious than the NFS3 physics needs; Hard plans ~2.5x the old lateral limit, Normal ~1.75x.
        // This is the planner's target on an ideal arc, not achieved speed. Upper bound guards runaway.
        if (radius == 80.f && (normal < 125.f || hard < 190.f || hard > 240.f)) return 1;
        if (!(easy < normal && normal < hard)) return 1;
    }
}
