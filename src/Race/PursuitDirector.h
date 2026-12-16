#pragma once
#include <algorithm>
#include <glm/glm.hpp>
#include <optional>
#include <string>
#include <vector>

namespace OpenNFS {
    // Hot Pursuit rules, independent of rendering and physics so they can be tested on their own.
    // Police wake when the player passes close, chase until they lose the player, and bust a player
    // who stops near a chasing cop. Two busts are tickets; the third is an arrest, ending the race.
    class PursuitDirector {
      public:
        static constexpr float kWakeRange = 80.f;       // m: a parked cop starts a chase
        static constexpr float kLoseRange = 350.f;      // m: beyond this for kLoseSeconds the cop gives up
        static constexpr float kLoseSeconds = 6.f;
        static constexpr float kBustRange = 14.f;       // m: a chasing cop this close...
        static constexpr float kBustSpeed = 20.f;       // km/h: ...while the player is this slow...
        static constexpr float kBustSeconds = 2.f;      // ...for this long is a bust
        static constexpr float kCooldownSeconds = 8.f;  // after a ticket the police back off
        static constexpr int kTickets = 2;              // tickets before the next bust is an arrest

        struct Cop {
            glm::vec3 position{};
            bool chasing{};
        };
        struct Orders {
            std::vector<bool> chase;      // per cop: chase the player this frame
            std::optional<std::string> message;
            bool arrested{};
            float sirenVolume{};          // 0..1 from the nearest chasing cop
            std::size_t sirenCop{};       // which cop the siren is on
        };

        explicit PursuitDirector(std::size_t cops) : m_states(cops) {}

        Orders Update(float seconds, glm::vec3 player, float playerKmh, std::vector<Cop> const &cops) {
            Orders orders;
            orders.chase.resize(cops.size());
            m_cooldown = std::max(0.f, m_cooldown - seconds);
            float nearestChasing = 1e9f;
            for (std::size_t i = 0; i < cops.size() && i < m_states.size(); ++i) {
                auto &state = m_states[i];
                float const range = glm::distance(player, cops[i].position);
                if (m_cooldown > 0) state.chasing = false;
                else if (!state.chasing && range < kWakeRange) {
                    state.chasing = true;
                    state.lost = 0;
                    if (!m_announced) { orders.message = "Police in pursuit!"; m_announced = true; }
                } else if (state.chasing) {
                    state.lost = range > kLoseRange ? state.lost + seconds : 0.f;
                    if (state.lost > kLoseSeconds) {
                        state.chasing = false;
                        orders.message = "You lost the police";
                    }
                }
                orders.chase[i] = state.chasing && !m_arrested;
                if (state.chasing && range < nearestChasing) { nearestChasing = range; orders.sirenCop = i; }
            }
            if (nearestChasing < 1e8f) orders.sirenVolume = std::clamp(1.f - nearestChasing / 250.f, .05f, 1.f);
            if (m_arrested) { orders.sirenVolume = 0; return orders; }
            bool const cornered = nearestChasing < kBustRange && playerKmh < kBustSpeed;
            m_bust = cornered ? m_bust + seconds : std::max(0.f, m_bust - seconds);
            if (m_bust >= kBustSeconds) {
                m_bust = 0;
                ++m_busts;
                if (m_busts > kTickets) {
                    m_arrested = true;
                    orders.arrested = true;
                    orders.message = "ARRESTED";
                } else {
                    m_cooldown = kCooldownSeconds;
                    orders.message = "BUSTED! Ticket " + std::to_string(m_busts) + " of " + std::to_string(kTickets);
                }
                std::fill(orders.chase.begin(), orders.chase.end(), false);
            }
            return orders;
        }
        [[nodiscard]] int Tickets() const { return std::min(m_busts, kTickets); }
        [[nodiscard]] float BustProgress() const { return m_bust / kBustSeconds; }
        [[nodiscard]] bool Arrested() const { return m_arrested; }

      private:
        struct State { bool chasing{}; float lost{}; };
        std::vector<State> m_states;
        float m_bust{}, m_cooldown{};
        int m_busts{};
        bool m_arrested{}, m_announced{};
    };
} // namespace OpenNFS
