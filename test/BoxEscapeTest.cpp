#include "../src/Race/Agents/BoxEscape.h"
#include <iostream>
#include <vector>

using namespace OpenNFS;

int main() {
    // A little car on a road 12 m wide with a cruiser across its nose.
    auto const drive = [](std::vector<glm::vec3> const &others, float left, float right, bool &reversed) {
        BoxEscape escape;
        glm::vec3 at{0, 0, 0};
        float heading = 0.f, speed = 0.f; // to the right, m/s
        constexpr float Step = 1.f / 32;
        for (float time = 0.f; time < 5.f; time += Step) {
            glm::vec3 const forward{-std::sin(heading), 0, std::cos(heading)};
            auto const move = escape.Update(at, forward, {0, 0, 1}, speed * 3.6f, others, left - at.x, right + at.x, Step);
            float steer = 0.f, push = 0.f; // the ordinary driver waits
            if (move) { steer = move->steer * .5f; push = (move->reverse ? -5.f : 5.f) * (move->reverse == (speed > 0.f) && speed != 0.f ? 2.f : 1.f); reversed |= move->reverse; }
            if (speed > 34.f / 3.6f * .8f || at.z > others.front().z + 1.f) return time; // too fast to count as stopped
            speed += push * Step;
            heading += speed / 2.6f * std::tan(steer) * Step;
            at += forward * speed * Step;
        }
        return 99.f;
    };
    bool reversed = false;
    // Out in less time than it takes the police to call it a stop (4 s), backing up first.
    if (float const took = drive({{0, 0, 5}}, 6.f, 6.f, reversed); took > 3.8f || !reversed) { std::cerr << "took " << took << " s\n"; return 1; }
    // Still rolling: round it without stopping.
    {
        BoxEscape rolling;
        glm::vec3 at{0, 0, 0};
        float heading = 0.f;
        constexpr float Step = 1.f / 32, Speed = 9.f;
        glm::vec3 const cruiser{.3f, 0, 16};
        float closest = 1e9f;
        for (float time = 0.f; time < 3.f; time += Step) {
            glm::vec3 const forward{-std::sin(heading), 0, std::cos(heading)};
            if (auto const move = rolling.Update(at, forward, {0, 0, 1}, Speed * 3.6f, std::vector<glm::vec3>{cruiser}, 6.f - at.x, 6.f + at.x, Step)) {
                if (move->reverse) return 5;
                heading += Speed / 2.6f * std::tan(move->steer * .45f) * Step;
            }
            at += forward * Speed * Step;
            if (std::abs(at.z - cruiser.z) < 3.f) closest = std::min(closest, std::abs(at.x - cruiser.x));
        }
        if (at.z < 20.f || closest < 1.7f) { std::cerr << "past at " << closest << " m\n"; return 6; }
    }
    // With somebody right behind there is no room for that.
    reversed = false;
    if (drive({{.9f, 0, 5}, {0, 0, -4.8f}}, 6.f, 6.f, reversed) > 4.5f || reversed) return 2;
    // To the side with room: a wall on the left.
    BoxEscape escape;
    std::optional<BoxEscape::Move> move;
    std::vector<glm::vec3> const cop{{0, 0, 5}};
    for (int i = 0; i < 60; ++i) if (auto const now = escape.Update({}, {0, 0, 1}, {0, 0, 1}, 0.f, cop, 2.f, 8.f, 1.f / 32); now && !now->reverse) move = now;
    if (!move || move->steer <= 0.f) return 3;
    // Nobody in front, or still rolling: no business of this.
    BoxEscape idle;
    for (int i = 0; i < 60; ++i)
        if (idle.Update({}, {0, 0, 1}, {0, 0, 1}, 0.f, {}, 6.f, 6.f, 1.f / 32) || idle.Update({}, {0, 0, 1}, {0, 0, 1}, 90.f, cop, 6.f, 6.f, 1.f / 32)) return 4;
    std::cout << "Boxed in: backs up, goes round, picks the open side\n";
}
