#include "../src/Race/PursuitDirector.h"
#include <iostream>

using namespace OpenNFS;
int main() {
    PursuitDirector director(2);
    std::vector<PursuitDirector::Cop> cops{{{0, 0, 200}}, {{0, 0, 2000}}};
    // Far away: nobody chases.
    auto orders = director.Update(.1f, {0, 0, 0}, 150, cops);
    if (orders.chase[0] || orders.chase[1]) return 1;
    // Pass the first cop: it wakes, the far one does not.
    orders = director.Update(.1f, {0, 0, 150}, 150, cops);
    if (!orders.chase[0] || orders.chase[1] || orders.sirenVolume <= 0) return 2;
    // Escape beyond 350 m for over 6 s: the chase ends.
    for (int i = 0; i < 70; ++i) orders = director.Update(.1f, {0, 0, 700}, 200, cops);
    if (orders.chase[0]) return 3;
    // Stop next to a chasing cop: two tickets, then an arrest.
    for (int bust = 1; bust <= 3; ++bust) {
        cops[0].position = {0, 0, 100};
        orders = director.Update(.1f, {0, 0, 50}, 100, cops);                 // wake (outside cooldown)
        for (int i = 0; i < 200 && !orders.message; ++i) orders = director.Update(9.f / 200, {0, 0, 50}, 100, cops);
        cops[0].position = {0, 0, 55};
        bool busted = false;
        for (int i = 0; i < 300 && !busted; ++i) {
            orders = director.Update(.05f, {0, 0, 50}, 5, cops);
            busted = orders.message && (orders.message->starts_with("BUSTED") || *orders.message == "ARRESTED");
        }
        if (!busted) { std::cerr << "no bust " << bust << '\n'; return 4; }
        if (bust < 3 && (director.Arrested() || director.Tickets() != bust)) return 5;
        if (bust == 3 && !(director.Arrested() && orders.arrested)) return 6;
        // Wait out the cooldown away from the cop.
        for (int i = 0; i < 100; ++i) director.Update(.1f, {0, 0, 5000}, 0, cops);
    }
    std::cout << "Pursuit rules: wake, lose, two tickets, arrest\n";
}
