#include "../src/Race/PursuitDirector.h"
#include "../src/Race/TrafficStop.h"
#include <iostream>
#include <vector>

using namespace OpenNFS;

int main() {
    auto const flat = [](glm::vec3) -> std::optional<float> { return 0.f; };
    TrafficStop::Box const car{{10, .5f, 5}, {0, 0, 1}, .95f, 2.2f};
    // At the driver's door, on the ground, looking at the car.
    auto const officer = TrafficStop::Place(car, {}, 1, flat);
    if (!officer || officer->position.y != 0.f || officer->position.x < 11.f || officer->model != 1) return 1;
    if (glm::dot(officer->facing, glm::vec3(-1, 0, 0)) < .9f) return 2;
    // A cruiser there, or a wall: the other side.
    std::vector<TrafficStop::Box> const cruiser{{{12.2f, .5f, 5}, {0, 0, 1}, .95f, 2.4f}};
    auto const other = TrafficStop::Place(car, cruiser, 1, flat);
    if (!other || other->position.x > 9.f) return 3;
    auto const walled = TrafficStop::Place(car, {}, 1, [](glm::vec3 at) { return at.x > 10.f ? std::nullopt : std::optional(0.f); });
    if (!walled || walled->position.x > 10.f) return 4;
    if (TrafficStop::Place(car, {}, 1, [](glm::vec3) { return std::optional<float>{}; })) return 5;
    // The camera never comes through the car and goes most of the way round it.
    float turned = 0.f;
    glm::vec3 before{};
    for (int i = 0; i <= 100; ++i) {
        auto const view = TrafficStop::Orbit(i * .068f, 6.8f, car, officer);
        glm::vec3 out = view.eye - car.position;
        if (out.y < 1.5f || glm::length(glm::vec2(out.x, out.z)) < 4.f) return 6;
        out = glm::normalize(glm::vec3(out.x, 0, out.z));
        if (i) turned += std::acos(std::clamp(glm::dot(out, before), -1.f, 1.f));
        before = out;
    }
    if (turned < 4.f || turned > 6.3f) return 7;
    // One model per region.
    if (TrafficStop::ModelFor("trk008", false) != 4 || TrafficStop::ModelFor("trk001", false) != 1 || TrafficStop::ModelFor("hometown", true) != 0 ||
        TrafficStop::ModelFor("zzztr02a", false) != 4 || TrafficStop::ModelFor("snowy", true) != 3) return 8;

    // A ticket is the same length for everyone: a stop, then a head start nobody chases in.
    for (std::size_t racer : {0u, 1u}) {
        PursuitDirector chase(1, 2);
        std::vector<PursuitDirector::Car> cars{{{0, 0, 9000}, 150}, {{0, 0, 9000}, 150}};
        cars[racer] = {{0, 0, 8}, 5};
        for (int i = 0; i < 200 && !chase.Tickets(racer); ++i) chase.Update(.05f, cars, {{0, 0, 0}});
        if (chase.Tickets(racer) != 1 || !chase.Stopped(racer)) return 9;
        float stood = 0.f, free = 0.f;
        while (chase.LetGo(racer) && stood + free < 60.f) {
            (chase.Stopped(racer) ? stood : free) += .05f;
            if (chase.Update(.05f, cars, {{0, 0, 0}}).target[0] >= 0 && chase.LetGo(racer)) return 10;
        }
        if (std::abs(stood - PursuitDirector::kStopSeconds) > .2f || std::abs(free - PursuitDirector::kGraceSeconds) > .2f) return 11;
    }
    PursuitDirector chase(1, 1);
    for (int i = 0; i < 200 && !chase.Tickets(); ++i) chase.Update(.05f, {{{0, 0, 8}, 5}}, {{0, 0, 0}});
    chase.EndStop();
    if (chase.Stopped() || !chase.LetGo()) return 12;
    // A rival is stopped, stands there, is put back past the cruisers and drives off: it gets clear and to the finish, and
    // the units that stopped it do not simply do it again.
    {
        constexpr float Step = .05f, Acceleration = 4.5f, Top = 50.f, PutBack = 15.f, Finish = 9000.f, CopTop = 55.f;
        PursuitDirector field(2, 2);
        float rival = 300.f, speed = 0.f, freed = -1.f, finished = -1.f;
        std::vector<float> cops{295.f, 292.f}, copSpeed{0.f, 0.f};
        bool was = false;
        int tickets = 0;
        for (float time = 0.f; time < 600.f && finished < 0.f; time += Step) {
            auto const orders = field.Update(Step, {{{0, 0, 90000}, 150}, {{0, 0, rival}, speed * 3.6f}}, {{0, 0, cops[0]}, {3, 0, cops[1]}});
            bool const now = field.Stopped(1);
            if (now && !was) ++tickets;
            if (was && !now) { rival += PutBack; freed = time; }
            was = now;
            if (field.Tickets(1) == 0 || now) speed = 0.f;
            else speed = std::min(Top, speed + Acceleration * Step);
            rival += speed * Step;
            for (std::size_t c = 0; c < cops.size(); ++c) {
                copSpeed[c] = orders.target[c] == 1 ? std::min(CopTop, copSpeed[c] + 6.f * Step) : 0.f;
                cops[c] = std::min(cops[c] + copSpeed[c] * Step, rival - 4.f);
            }
            if (freed >= 0.f && time < freed + PursuitDirector::kGraceSeconds && (orders.target[0] == 1 || orders.target[1] == 1)) return 13;
            if (freed >= 0.f && std::abs(time - freed - PursuitDirector::kGraceSeconds) < Step && rival - cops[0] < 100.f) return 14;
            if (rival > Finish) finished = time;
        }
        if (finished < 0.f || tickets != 1 || field.Arrested(1)) return 15;
    }
    std::cout << "Traffic stops: officer's place, camera, equal stops\n";
}
