#include "../src/Race/PursuitDirector.h"
#include <iostream>

using namespace OpenNFS;
int main() {
    PursuitDirector director(2, 2);
    std::vector<glm::vec3> cops{{0, 0, 200}, {0, 0, 2000}};
    std::vector<PursuitDirector::Car> racers{{{0, 0, 0}, 150}, {{0, 0, 5000}, 150}};
    auto orders = director.Update(.1f, racers, cops);
    if (orders.target[0] != -1 || orders.target[1] != -1) return 1;
    // The rival passes cop 1: it chases the rival, not the player.
    racers[1].position = {0, 0, 1960};
    orders = director.Update(.1f, racers, cops);
    if (orders.target[1] != 1) return 2;
    // Player passes cop 0: chased, siren on.
    racers[0].position = {0, 0, 150};
    orders = director.Update(.1f, racers, cops);
    if (orders.target[0] != 0 || orders.sirenVolume <= 0) return 3;
    // Escape: chase ends.
    racers[0].position = {0, 0, 700};
    for (int i = 0; i < 90; ++i) orders = director.Update(.1f, racers, cops);
    if (orders.target[0] != -1) return 4;
    // Rival stops by its cop: two tickets, then arrest.
    for (int bust = 1; bust <= 3; ++bust) {
        racers[1] = {{0, 0, 2005}, 5};
        bool done = false;
        for (int i = 0; i < 400 && !done; ++i) {
            orders = director.Update(.05f, racers, cops);
            done = director.Tickets(1) == std::min(bust, 2) && (bust < 3 || director.Arrested(1));
        }
        if (!done) { std::cerr << "rival bust " << bust << " failed\n"; return 5; }
        for (int i = 0; i < 100; ++i) director.Update(.1f, {{racers[0].position, 150}, {{0, 0, 9000}, 0}}, cops);
    }
    if (!director.Arrested(1) || director.Arrested(0)) return 6;
    {
        PursuitDirector chase(2,1);
        std::vector<PursuitDirector::Car> car{{{0,0,0},150}};
        chase.Update(.1f,car,{{0,0,10},{0,0,20}});
        auto o=chase.Update(8.5f,car,{{0,0,500},{0,0,20}});
        if (!chase.Chased() || o.message || o.target[0]!=-1) return 10;
        o=chase.Update(8.5f,car,{{0,0,500},{0,0,500}});
        if (chase.Chased() || o.message!="You lost the police") return 11;
    }
    // Break-off: a cop chasing a racer it cannot catch gives up after 90 s and rests.
    {
        PursuitDirector chase(1, 1);
        std::vector<glm::vec3> cop{{0, 0, 0}};
        std::vector<PursuitDirector::Car> car{{{0, 0, 30}, 150}};
        auto o = chase.Update(.1f, car, cop);
        if (o.target[0] != 0) return 7;
        for (int i = 0; i < 910; ++i) o = chase.Update(.1f, car, cop);
        if (o.target[0] != 0) return 18; // right behind: no giving up
        car[0].position.z = 200;
        o = chase.Update(.1f, car, cop);
        if (o.target[0] != -1) return 8;
        car[0].position.z = 60;
        for (int i = 0; i < 100; ++i) o = chase.Update(.1f, car, cop);
        if (o.target[0] != -1) return 9; // still leaves this racer alone
        for (int i = 0; i < 60; ++i) o = chase.Update(.1f, car, cop);
        if (o.target[0] != 0) return 19; // and then no longer
    }
    // A cop that let one racer go still takes another, unless it is on a roadblock.
    {
        PursuitDirector chase(1, 2);
        std::vector<PursuitDirector::Car> cars{{{0, 0, 30}, 150}, {{0, 0, 5000}, 150}};
        chase.Update(.1f, cars, {{0, 0, 0}});
        cars[0].position.z = 200;
        for (int i = 0; i < 910; ++i) chase.Update(.1f, cars, {{0, 0, 0}});
        cars[0].position.z = 60;
        cars[1].position.z = 90;
        if (chase.Update(.1f, cars, {{0, 0, 0}}).target[0] != 1) return 20;
        if (chase.Update(.1f, cars, {{0, 0, 0}}, {true}).target[0] != -1) return 21;
    }
    // A cruising patrol far from where it spawned still chases (its chase is measured from where it woke).
    {
        PursuitDirector chase(1, 1);
        std::vector<PursuitDirector::Car> car{{{0, 0, 5000}, 150}};
        chase.Update(.1f, car, {{0, 0, 0}});
        car[0].position = {0, 0, 2050};
        PursuitDirector::Orders o;
        for (int i = 0; i < 30; ++i) o = chase.Update(.1f, car, {{0, 0, 2000}});
        if (o.target[0] != 0) return 12;
    }
    // Player arrives just as the rival chase reaches its distance limit.
    {
        PursuitDirector chase(1,2);
        std::vector<PursuitDirector::Car> cars{{{0,0,1540},160},{{0,0,20},120}};
        if (chase.Update(.1f,cars,{{0,0,0}}).target[0]!=1) return 13;
        if (chase.Update(.1f,cars,{{0,0,1520}}).target[0]!=0) return 14;
        cars[0].position.z=1900;
        if (chase.Update(.1f,cars,{{0,0,1700}}).target[0]!=0) return 15;
        // Close pressure survives the new distance limit, but a gap ends it.
        cars[0].position.z=3150;
        if (chase.Update(.1f,cars,{{0,0,3120}}).target[0]!=0) return 16;
        cars[0].position.z=3300;
        if (chase.Update(.1f,cars,{{0,0,3120}}).target[0]!=-1) return 17;
    }
    std::cout << "Pursuit rules: per-racer chase, tickets, arrest, break-off\n";
}
