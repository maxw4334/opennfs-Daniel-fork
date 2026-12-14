#include "../src/Race/Agents/DriverPolicy.h"
#include <cstdio>
#include <set>
#include <vector>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Failed: %s\n", #expr); return 1; } } while (false)

int main() {
    using namespace OpenNFS;
    std::vector<LibOpenNFS::TrackVRoad> road(80);
    for (unsigned i = 0; i < road.size(); ++i) {
        road[i].position = {0,0,5.f*i};
        road[i].right = {1,0,0};
        road[i].leftWall = {-7,0,0};
        road[i].rightWall = {7,0,0};
    }
    DriverObservation view{};
    view.road = road;
    view.forward = {0,0,1};
    view.speedKmh = 90;
    view.clearance.fill(5);
    TrackFollowingDriver driver;
    std::set<float> lines;
    for (unsigned i = 1; i <= 7; ++i) {
        view.driverId = i;
        lines.insert(driver.Decide(view).targetPosition.x);
    }
    CHECK(lines.size() == 7);
    view.driverId = 2;
    std::vector<RaceContact> field{{{0,0,16}, 20}};
    view.traffic = field;
    CHECK(driver.Decide(view).targetPosition.x > 3);
    field.push_back({{3,0,-10}, 35});
    view.traffic = field;
    CHECK(driver.Decide(view).targetPosition.x < -3);
    field.push_back({{-3,0,10}, 20});
    view.traffic = field;
    auto boxed = driver.Decide(view);
    CHECK(boxed.controls.brake && std::abs(boxed.targetPosition.x) < 2);
    field.resize(1);
    view.traffic = field;
    view.position.x = 3.4f;
    field[0].position.z = -3;
    CHECK(driver.Decide(view).targetPosition.x > 3);
    field[0].position.z = -12;
    CHECK(driver.Decide(view).targetPosition.x < 2);
    view.position.x = 0;
    field[0].position.z = 16;
    road[3].rightWall.x = 3;
    road[3].leftWall.x = -3;
    auto narrow = driver.Decide(view);
    CHECK(narrow.controls.brake && std::abs(narrow.targetPosition.x) < 1.5f);
    view.traffic = {};
    view.maximumSpeedKmh = 200;
    view.speedKmh = 192;
    CHECK(TrackFollowingDriver(.3f).Decide(view).controls.brake);
    CHECK(TrackFollowingDriver(1.f).Decide(view).controls.accelerate);

    // Feed steering and pedals back through a simple bicycle model at 32 Hz.
    // A complete pass must clear the leader before merging back in.
    road[3].rightWall.x = 7;
    road[3].leftWall.x = -7;
    view.traffic = field;
    float yaw = 0, speed = 25;
    field[0] = {{0,0,24}, 20};
    constexpr float dt = 1.f / 32;
    for (int tick = 0; tick < 200; ++tick) {
        view.speedKmh = speed * 3.6f;
        view.roadRow = unsigned(view.position.z / 5);
        view.forward = {std::sin(yaw), 0, std::cos(yaw)};
        auto c = driver.Decide(view).controls;
        speed += dt * (4 * c.throttleAxis.value() - 9 * c.brakeAxis.value());
        yaw += dt * speed * std::tan(c.steeringAngle.value()) / view.wheelbase;
        view.position += view.forward * speed * dt;
        field[0].position.z += dt * field[0].speed;
        CHECK(std::abs(view.position.x) < 5.35f);
        if (std::abs(view.position.z - field[0].position.z) < 5)
            CHECK(std::abs(view.position.x) > 2.3f);
    }
    CHECK(view.position.z > field[0].position.z + 7);
    CHECK(std::abs(view.position.x - 1.35f) < .5f);
}
