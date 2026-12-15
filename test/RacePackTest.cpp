#include "../src/Race/Agents/DriverPolicy.h"
#include <cstdio>
#include <vector>
using namespace OpenNFS;

// Simultaneous 32 Hz bicycle updates on a straight. The optional scripted
// player holds its lane and brakes for traffic. No collision solver is used.
int run(float skill, float width, bool player) {
    std::vector<LibOpenNFS::TrackVRoad> road(400);
    for (unsigned i = 0; i < road.size(); ++i) {
        road[i].position = {0,0,5.f*i};
        road[i].right = {1,0,0};
        road[i].leftWall = {-width,0,0};
        road[i].rightWall = {width,0,0};
    }
    std::array<RaceContact,8> cars{};
    std::array<float,8> yaw{};
    for (unsigned i=0;i<8;++i)
        cars[i] = {{i%2 ? 1.5f : -1.5f,0,32.f-6.5f*(i/2)},0};
    constexpr float dt = 1.f/32;
    TrackFollowingDriver driver(skill);
    int overlaps = 0;
    for (int tick=0;tick<640;++tick) {
        auto next = cars;
        for (unsigned i=0;i<8;++i) {
            DriverObservation v{};
            v.road = road;
            v.clearance.fill(5);
            v.driverId = i+1;
            v.explicitReverseGear = true;
            v.maximumSpeedKmh = 220;
            v.position = cars[i].position;
            v.speedKmh = cars[i].speed*3.6f;
            v.roadRow = unsigned(v.position.z/5);
            v.forward = {std::sin(yaw[i]),0,std::cos(yaw[i])};
            std::vector<RaceContact> field;
            for (unsigned j=0;j<8;++j) if (i!=j) {
                field.push_back(cars[j]);
                if (j<i && std::abs(cars[j].position.z-v.position.z)<4.5f &&
                    std::abs(cars[j].position.x-v.position.x)<2.f) ++overlaps;
            }
            v.traffic = field;
            auto c = driver.Decide(v).controls;
            if (player && i == 7) {
                float limit = 55.f;
                for (auto car : field) {
                    auto delta = car.position - v.position;
                    if (delta.z > 0.f && std::abs(delta.x) < 2.6f)
                        limit = std::min(limit, car.speed + .8f * (delta.z - 6.f - cars[i].speed * .5f));
                }
                next[i].speed = std::max(0.f, cars[i].speed + std::clamp(limit - cars[i].speed, -9.f*dt, 3.6f*dt));
                next[i].position.z += next[i].speed*dt;
                continue;
            }
            float &speed = next[i].speed;
            speed = std::max(0.f,speed+dt*(4*(c.accelerate ? 1.f : c.throttleAxis.value())-9*(c.brake ? 1.f : c.brakeAxis.value())));
            yaw[i] += dt*speed*std::tan(c.steeringAngle.value())/v.wheelbase;
            next[i].position += v.forward*speed*dt;
        }
        cars = next;
    }
    int split = 0, passes = 0;
    for (unsigned i=0;i<8;++i) {
        if (i%2 && std::abs(cars[i].position.z-cars[i-1].position.z)>5) ++split;
        for (unsigned j=0;j<i;++j)
            if (j/2<i/2 && cars[i].position.z>cars[j].position.z+5) ++passes;
    }
    std::printf("%.2f %.1f player %d overlaps %d split %d passes %d\n",skill,width,player,overlaps,split,passes);
    return overlaps || split < 2 || passes == 0;
}

int main() {
    int failures = 0;
    for (float skill : {.3f,.65f,1.f})
        for (float width : {5.f,7.f,10.f})
            for (bool player : {false,true}) failures += run(skill,width,player);
    return failures;
}
