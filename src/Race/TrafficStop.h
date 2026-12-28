#pragma once
#include "PcTrackId.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <glm/glm.hpp>
#include <optional>
#include <span>

namespace OpenNFS {
    // The officer who made a stop, on foot beside the car.
    struct Officer {
        glm::vec3 position{}; // where the feet are
        glm::vec3 facing{0, 0, 1};
        unsigned model{};
        bool operator==(Officer const &) const = default;
    };

    // The roadside scene of a ticket or an arrest: the officer at the window while the camera goes round the car.
    // Independent of rendering and physics.
    namespace TrafficStop {
        constexpr unsigned Models = 5; // cop0..cop4 in both games
        // They are numbered like the radio's regions: town, desert, coast, mountains, and Empire City's own.
        constexpr unsigned ModelFor(std::string_view track, bool highStakes) {
            int const shared = NFS3::PcTrackIndex(track);
            if (shared >= 0) return std::min(NFS3::PcRegions[shared].radio, Models - 1);
            if (track == "snowy" || track == "ztr00") return 3;
            return highStakes ? 2 : 0;
        }

        struct Box { glm::vec3 position{}, forward{0, 0, 1}; float halfWidth{1.f}, halfLength{2.4f}; };

        inline glm::vec3 Level(glm::vec3 v, glm::vec3 fallback = {0, 0, 1}) {
            v.y = 0;
            return glm::dot(v, v) > 1e-4f ? glm::normalize(v) : fallback;
        }

        // The driver's door first, then the places round the car an officer could stand in. ground(point) gives the
        // height to stand at, or nothing where there is no floor or something is in the way.
        template <class Ground>
        std::optional<Officer> Place(Box const &car, std::span<Box const> others, unsigned model, Ground ground) {
            constexpr float Gap = .75f, Body = .35f;
            glm::vec3 const forward = Level(car.forward), left{forward.z, 0, -forward.x};
            float const side = car.halfWidth + Gap, end = car.halfLength + Gap;
            // Side, forward.
            std::array<glm::vec2, 8> const spots{{{side, .3f}, {-side, .3f}, {side, 1.6f}, {-side, 1.6f}, {side, -1.4f}, {-side, -1.4f}, {.4f, end}, {.4f, -end}}};
            for (auto const &spot : spots) {
                glm::vec3 at = car.position + left * spot.x + forward * spot.y;
                bool const taken = std::ranges::any_of(others, [&](Box const &other) {
                    glm::vec3 const f = Level(other.forward), d = at - other.position;
                    return std::abs(d.y) < 3.f && std::abs(glm::dot(d, f)) < other.halfLength + Body &&
                           std::abs(d.x * f.z - d.z * f.x) < other.halfWidth + Body;
                });
                if (taken) continue;
                auto const height = ground(at);
                if (!height) continue;
                at.y = *height;
                // Looking at the driver, who sits a little ahead of the middle.
                return Officer{at, Level(car.position + forward * .3f - at, -left), model};
            }
            return {};
        }

        // Where the camera is this long into the scene: once round the car, starting on the officer's side.
        struct View { glm::vec3 eye{}, target{}; };
        inline View Orbit(float seconds, float length, Box const &car, std::optional<Officer> const &officer) {
            constexpr float Radius = 5.6f, Height = 2.1f, Sweep = 5.2f; // radians, not quite a full turn
            glm::vec3 const forward = Level(car.forward), left{forward.z, 0, -forward.x};
            glm::vec3 const towards = officer ? Level(officer->position - car.position, left) : left;
            float const t = std::clamp(seconds / length, 0.f, 1.f), eased = t * t * (3.f - 2.f * t);
            float const angle = std::atan2(towards.x, towards.z) + .75f - Sweep * (1.f - eased);
            View view;
            view.eye = car.position + glm::vec3(std::sin(angle) * Radius, Height, std::cos(angle) * Radius);
            view.target = car.position + glm::vec3(0, .7f, 0) + (officer ? towards * .9f : glm::vec3(0));
            return view;
        }
    }
}
