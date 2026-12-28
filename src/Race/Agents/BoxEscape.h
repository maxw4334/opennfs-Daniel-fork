#pragma once
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <optional>
#include <span>

namespace OpenNFS {
    // A racer with a slow car across its nose. Behind ordinary traffic waiting is right; with the police about, stopping
    // is how to get arrested. Go round the side with more room while still rolling, shoving past if need be; from a
    // standstill right behind it, back up first. Nothing but the pedals, the gears and the wheel. Independent of physics.
    class BoxEscape {
      public:
        struct Move { float steer{}; /* -1 left .. 1 right */ bool reverse{}; };

        // leftRoom, rightRoom: metres from this car's middle to the edges of the road. Nothing: drive on as usual.
        std::optional<Move> Update(glm::vec3 position, glm::vec3 forward, glm::vec3 road, float kmh, std::span<glm::vec3 const> others,
                                   float leftRoom, float rightRoom, float seconds) {
            forward.y = road.y = 0;
            if (glm::dot(forward, forward) < 1e-4f || glm::dot(road, road) < 1e-4f) return {};
            forward = glm::normalize(forward);
            road = glm::normalize(road);
            glm::vec3 const right{-road.z, 0, road.x}; // across the road, not across the car
            constexpr float Width = 2.3f, Quick = 62.f, Still = 10.f, Patience = .3f;
            float const reach = 7.2f + std::max(0.f, kmh) / 3.6f * .65f;
            float ahead = 1e9f, side = 0.f, behind = 1e9f, leftFree = leftRoom, rightFree = rightRoom;
            bool beside = false, inWay = false;
            for (auto const &other : others) {
                auto const d = other - position;
                float const along = glm::dot(d, road), across = glm::dot(d, right);
                if (std::abs(d.y) > 3.f) continue;
                if (along > .5f && along < reach && std::abs(across) < Width && along < ahead) { ahead = along; side = across; }
                if (along > -2.5f && along < reach + 3.f && std::abs(across) < Width + 1.6f) beside = true;
                if (along > .5f && along < reach + 3.f && std::abs(across) < Width) inWay = true; // still in the way after backing up
                if (along < 0.f && std::abs(across) < 1.8f) behind = std::min(behind, -along);
                // Somebody standing further out leaves only the gap up to them.
                if (along > -2.f && along < reach + 4.f) {
                    if (across <= -Width) leftFree = std::min(leftFree, -across - 1.f);
                    if (across >= Width) rightFree = std::min(rightFree, across - 1.f);
                }
            }
            bool const blocked = ahead < reach;
            if (m_phase == Phase::Driving) {
                bool const still = std::abs(kmh) < Still;
                m_waited = blocked && kmh < Quick ? m_waited + seconds : 0.f;
                if (m_waited < (still ? Patience : .05f)) return {};
                // Past the nearer end of what stands there; a little in favour of keeping going the way the nose points.
                float const left = leftFree + side, onRight = rightFree - side, nose = glm::dot(forward, right) * 4.f;
                m_side = left > onRight + nose ? -1.f : 1.f;
                m_phase = still && ahead < 6.2f && std::abs(side) < 1.f && behind > 7.f ? Phase::Back : Phase::Round;
                m_seconds = 0.f;
            }
            m_seconds += seconds;
            if (m_phase == Phase::Back) {
                constexpr float Longest = 1.2f, Enough = 7.8f;
                if (m_seconds < Longest && ahead < Enough && behind > 5.4f) return Move{-m_side, true}; // swings the nose to that side
                m_phase = Phase::Round;
                m_seconds = 0.f;
            }
            constexpr float GiveUp = 4.f;
            if (m_seconds > GiveUp || (!beside && m_seconds > .25f)) {
                Reset();
                return {};
            }
            // Out towards that side until clear of it, but not off the road; then along the road past it.
            float const room = m_side > 0.f ? rightRoom : leftRoom;
            float const lean = inWay && room > 1.7f ? .62f - std::clamp(kmh, 0.f, Quick) / Quick * .3f : 0.f;
            float const wanted = m_side * lean, now = std::asin(std::clamp(glm::dot(forward, right), -1.f, 1.f));
            return Move{std::clamp((wanted - now) * (kmh > 30.f ? 1.6f : 3.f), -1.f, 1.f), false};
        }
        void Reset() { m_phase = Phase::Driving; m_waited = m_seconds = 0.f; }
        [[nodiscard]] bool Active() const { return m_phase != Phase::Driving; }

      private:
        enum class Phase { Driving, Back, Round };
        Phase m_phase{Phase::Driving};
        float m_waited{}, m_seconds{}, m_side{1.f};
    };
}
