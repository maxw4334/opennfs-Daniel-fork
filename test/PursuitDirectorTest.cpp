#include "../src/Race/PatrolGrid.h"
#include "../src/Camera/DrivingView.h"
#include "../src/Race/PursuitDirector.h"
#include <iostream>

using namespace OpenNFS;
int main() {
    {
        struct Row { glm::vec3 position; };
        for (unsigned n : {300u, 1000u, 1800u}) {
            std::vector<Row> circuit;
            for (unsigned i=0; i<n; ++i) {
                float const t = 6.2831853f*i/n;
                circuit.push_back({{900.f*std::cos(t),0,900.f*std::sin(t)}});
            }
            PatrolGrid grid(circuit);
            for (unsigned i=0; i<9; ++i) {
                auto const row = grid.Pick(circuit,i,9);
                if (!grid.Clear(row,circuit[row].position) || grid.distance[row]<850.f ||
                    grid.distance.back()-grid.distance[row]<850.f) return 33;
            }
            if (grid.Clear(n/2,circuit.front().position)) return 34;
        }
    }
    {
        ChaseClearance camera;
        glm::vec3 const focus(0), eye(0,1,-6);
        auto clear = [](auto,auto) { return 1.f; };
        camera.Follow(focus,eye,.01f,false,clear);
        auto const blocked = camera.Follow(focus,eye,.01f,false,[](auto,auto p){return 3.f/glm::length(p);});
        auto const released = camera.Follow(focus,eye,.01f,false,clear);
        if (glm::length(blocked)>2.71f || glm::length(released)>2.81f) return 35;
        if (glm::distance(camera.Follow(focus,-eye,.01f,true,clear),-eye)>.001f) return 36;
    }
    {
        PursuitDirector pack(2, 2);
        std::vector<PursuitDirector::Car> field{{{0,0,12},70},{{0,0,20},180}};
        auto const split = pack.Update(.1f, field, {{0,0,0},{0,0,1}});
        if (split.target[0] != 1 || split.target[1] != 0) return 30;
        field[0].position.z = 1;
        if (pack.Update(.1f,field,{{0,0,0},{0,0,1}}).target[0] != 1) return 31;
        PursuitDirector passing(1,2);
        field[1].position.z = 300;
        passing.Update(.1f,field,{{0,0,0}});
        field[0].position.z = 130;
        field[1].position.z = 8;
        if (passing.Update(1.1f,field,{{0,0,0}}).target[0] != 1) return 32;
    }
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
    // Break-off: a cop chasing a racer it cannot catch gives up after 28 s and rests.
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
        car[0].position.z = 130;
        for (int i = 0; i < 100; ++i) o = chase.Update(.1f, car, cop);
        if (o.target[0] != -1) return 9; // still leaves this racer alone
        car[0].position.z = 45;
        o = chase.Update(.1f, car, cop);
        if (o.target[0] != 0) return 19; // unless it comes back within reach
    }
    // After a ticket the unit stands writing it for as long as the driver is left alone, then takes up the chase at once.
    {
        PursuitDirector chase(1, 1);
        std::vector<PursuitDirector::Car> car{{{0, 0, 8}, 5}};
        PursuitDirector::Orders o;
        for (int i = 0; i < 100 && chase.Tickets() == 0; ++i) o = chase.Update(.1f, car, {{0, 0, 0}});
        if (chase.Tickets() != 1) return 22;
        car[0] = {{0, 0, 140}, 150};
        int writing = 0;
        for (int i = 0; i < 300; ++i) {
            o = chase.Update(.1f, car, {{0, 0, 0}});
            if (o.target[0] == 0) break;
            // Back on patrol for a moment before that racer counts for it again.
            if (!o.writing[0] && writing < 145) return 23;
            ++writing;
        }
        if (o.target[0] != 0 || writing < 190 || writing > 202) return 24;
    }
    // A cop that let one racer go still takes another, unless it is on a roadblock.
    {
        PursuitDirector chase(1, 2);
        std::vector<PursuitDirector::Car> cars{{{0, 0, 30}, 150}, {{0, 0, 5000}, 150}};
        chase.Update(.1f, cars, {{0, 0, 0}});
        cars[0].position.z = 200;
        for (int i = 0; i < 290; ++i) chase.Update(.1f, cars, {{0, 0, 0}}); // just past the 28 s limit, still resting
        cars[0].position.z = 130;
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
