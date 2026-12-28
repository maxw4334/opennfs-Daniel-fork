#pragma once
#include "PoliceStrength.h"
#include <algorithm>
#include <glm/glm.hpp>
#include <optional>
#include <string>
#include <vector>

namespace OpenNFS {
    // Hot Pursuit rules for any number of racers (index 0 = player), independent of rendering and
    // physics. Police wake when a racer passes close, chase the nearest racer in range, and bust a
    // racer who is slow near a chasing cop. Two busts are tickets; the third is an arrest.
    class PursuitDirector {
      public:
        static constexpr float kWakeRange = 160.f;
        static constexpr float kLoseRange = 260.f;
        static constexpr float kLoseSeconds = 3.5f;
        static constexpr float kBustRange = 14.f;
        static constexpr float kBustSpeed = 34.f * PoliceStrength * .8f; // km/h: under ~13 mph beside a cop counts as pulled over
        static constexpr float kBustSeconds = 3.6f / PoliceStrength; // time to recover from one hit: at 2.6 s each hit was a ticket
        static constexpr float kRivalBustSeconds = 4.f;  // rivals are worth less of the police's time
        // A ticket: the car stands beside the officer, is put back on the road, and has a head start before it counts
        // again. The same for every racer. The units that made the stop stand there writing for exactly as long, so none
        // of them ever cruises past a driver who counts again. Rivals used to get 8 s where they stood, in the middle of
        // the police who had stopped them: nearly all were arrested before the finish.
        static constexpr float kStopSeconds = 6.8f; // the longest thing an officer says takes 6.1 s
        static constexpr float kGraceSeconds = 8.f;
        static constexpr float kBackOffSeconds = 5.f; // the units that made the stop, on top of that
        static constexpr int kTickets = 2;
        // A cop breaks off after chasing this long or this far from its post, once the racer has a gap. It then leaves
        // that racer alone for a while but takes any other: a cop that cruises past a racer in reach and does nothing
        // is a bug (owner).
        static constexpr float kMaxChaseSeconds = 28.f;
        static constexpr float kMaxChaseDistance = 800.f;
        static constexpr float kPressRange = 50.f;
        static constexpr float kRestSeconds = 15.f;

        struct Car { glm::vec3 position{}; float kmh{}; };
        struct Orders {
            std::vector<int> target;          // per cop: racer to chase, or -1 (parked)
            std::vector<bool> writing;        // per cop: standing at a stop it has just made
            std::optional<std::string> message;  // for the player's HUD
            std::vector<std::size_t> arrested;   // racers arrested this frame
            float sirenVolume{};
            std::size_t sirenCop{};
        };

        PursuitDirector(std::size_t cops, std::size_t racers) : m_cops(cops), m_racers(racers) {}

        // busy: units on other work (roadblock crews), which take no chase of their own.
        Orders Update(float seconds, std::vector<Car> const &racers, std::vector<glm::vec3> const &cops, std::vector<bool> const &busy = {}) {
            bool const wasChased=Chased();
            Orders orders;
            orders.target.assign(cops.size(), -1);
            orders.writing.assign(cops.size(), false);
            for (auto &racer : m_racers) racer.cooldown = std::max(0.f, racer.cooldown - seconds);
            auto available = [&](std::size_t r) { return r < racers.size() && !m_racers[r].arrested && m_racers[r].cooldown <= 0; };
            float nearestToPlayer = 1e9f;
            for (std::size_t c = 0; c < cops.size() && c < m_cops.size(); ++c) {
                auto &cop = m_cops[c];
                if (!cop.posted) { cop.post = cops[c]; cop.posted = true; }
                cop.rest = std::max(0.f, cop.rest - seconds);
                cop.writing = std::max(0.f, cop.writing - seconds);
                if (c < busy.size() && busy[c]) { cop.target = -1; cop.writing = 0.f; continue; }
                if (cop.target >= 0 && !available(std::size_t(cop.target))) cop.target = -1;
                auto willing = [&](std::size_t r) { return available(r) && !(cop.rest > 0 && cop.spared == int(r) && glm::distance(racers[r].position, cops[c]) > kPressRange); };
                if (cop.target >= 0) {
                    cop.chased += seconds;
                    // Right behind a racer it keeps going, however long it has been.
                    bool const close = glm::distance(racers[std::size_t(cop.target)].position, cops[c]) < kPressRange;
                    if (!close && (cop.chased > kMaxChaseSeconds || glm::distance(cops[c], cop.post) > kMaxChaseDistance)) {
                        if (cop.target == 0) orders.message = "The police broke off the chase";
                        cop.spared = cop.target;
                        cop.target = -1;
                        cop.rest = kRestSeconds;
                    }
                }
                // Same detection and priority for every racer. Prefer fast, nearby
                // suspects and spread a group of officers across a passing pack.
                int nearest = -1;
                float best = 1e9f;
                for (std::size_t r = 0; r < std::min(racers.size(), m_racers.size()); ++r) {
                    if (!willing(r)) continue;
                    float const d = glm::distance(racers[r].position, cops[c]);
                    if (d > kWakeRange) continue;
                    unsigned assigned = 0;
                    for (std::size_t k = 0; k < std::min(m_cops.size(), cops.size()); ++k)
                        if (k != c && m_cops[k].target == int(r) && !(k < busy.size() && busy[k])) ++assigned;
                    float const score = d + 55.f * assigned - .25f * std::clamp(racers[r].kmh, 0.f, 240.f);
                    if (score < best) { best = score; nearest = int(r); }
                }
                // Don't abandon a close stop. A speeder passing a straggling
                // chase can take its place without waiting for the loss timer.
                if (cop.target >= 0 && nearest >= 0 && nearest != cop.target && cop.chased >= 1.f &&
                    racers[nearest].kmh >= 65.f && glm::distance(racers[nearest].position, cops[c]) < 40.f &&
                    glm::distance(racers[cop.target].position, cops[c]) > 100.f) {
                    if (cop.target == 0) orders.message = "The police broke off the chase";
                    cop.target = -1;
                }
                if (cop.target < 0 && nearest >= 0) {
                    // Each chase is measured from where it starts. Patrols cruise, so a post fixed at spawn was soon
                    // over 1.5 km away: those cops woke, broke off at once and rested, over and over, and looked
                    // blind (owner report).
                    cop.post = cops[c];
                    cop.target = nearest;
                    cop.lost = 0;
                    cop.chased = 0;
                } else if (cop.target >= 0) {
                    float const d = glm::distance(racers[cop.target].position, cops[c]);
                    cop.lost = d > kLoseRange ? cop.lost + seconds : 0.f;
                    if (cop.lost > kLoseSeconds) {
                        if (cop.target == 0) orders.message = "You lost the police";
                        cop.target = -1;
                    }
                }
                orders.target[c] = cop.target;
                orders.writing[c] = cop.target < 0 && cop.writing > 0.f;
                if (cop.target == 0) {
                    float const d = glm::distance(racers[0].position, cops[c]);
                    if (d < nearestToPlayer) { nearestToPlayer = d; orders.sirenCop = c; }
                }
            }
            // The siren is heard from any chasing cop near the player camera, not only the player's.
            for (std::size_t c = 0; c < cops.size() && c < m_cops.size() && !racers.empty(); ++c)
                if (m_cops[c].target >= 0) {
                    float const d = glm::distance(racers[0].position, cops[c]);
                    if (d < nearestToPlayer) { nearestToPlayer = d; orders.sirenCop = c; }
                }
            if (nearestToPlayer < 1e8f) orders.sirenVolume = std::clamp(1.f - nearestToPlayer / 250.f, 0.f, 1.f);
            for (std::size_t r = 0; r < racers.size() && r < m_racers.size(); ++r) {
                auto &racer = m_racers[r];
                if (racer.arrested) continue;
                float nearest = 1e9f;
                for (std::size_t c = 0; c < cops.size() && c < m_cops.size(); ++c)
                    if (m_cops[c].target == int(r)) nearest = std::min(nearest, glm::distance(racers[r].position, cops[c]));
                bool const cornered = nearest < kBustRange && racers[r].kmh < kBustSpeed;
                // Breaking away drains the meter at a third of the rate it fills: a car that crawls off at 25 mph from
                // 94% (owner capture) is still nearly caught if the cop closes again.
                racer.bust = cornered ? racer.bust + seconds : std::max(0.f, racer.bust - seconds / 3.f);
                if (racer.bust < (r == 0 ? kBustSeconds : kRivalBustSeconds)) continue;
                racer.bust = 0;
                ++racer.busts;
                if (racer.busts > kTickets) {
                    racer.arrested = true;
                    orders.arrested.push_back(r);
                    if (r == 0) orders.message = "ARRESTED";
                    else if (!orders.message) orders.message = "A rival was arrested";
                } else {
                    racer.cooldown = kStopSeconds + kGraceSeconds;
                    if (r == 0) orders.message = "BUSTED! Ticket " + std::to_string(racer.busts) + " of " + std::to_string(kTickets);
                    else if (!orders.message) orders.message = "A rival was ticketed";
                }
                // Those who made the stop leave that racer to the others for a little longer than it is left alone, or
                // they would pull out behind it again at once. After an arrest they are free as soon as the car is dealt with.
                auto const let = [&](CopState &cop) {
                    cop.target = -1;
                    cop.writing = racer.arrested ? kStopSeconds : racer.cooldown;
                    cop.spared = int(r);
                    cop.rest = racer.cooldown + kBackOffSeconds;
                };
                for (std::size_t c = 0; c < m_cops.size(); ++c)
                    if (m_cops[c].target == int(r)) { let(m_cops[c]); if (c < orders.target.size()) orders.target[c] = -1; }
            }
            if (Chased()) {
                if (!wasChased) orders.message="Police in pursuit!";
                else if (orders.message=="You lost the police" || orders.message=="The police broke off the chase")
                    orders.message.reset();
            }
            return orders;
        }
        // Being written a ticket.
        [[nodiscard]] bool Stopped(std::size_t racer = 0) const { return m_racers.at(racer).cooldown > kGraceSeconds; }
        // Just ticketed: not chased, whether still standing there or free to drive off.
        [[nodiscard]] bool LetGo(std::size_t racer = 0) const { return m_racers.at(racer).cooldown > 0.f; }
        // The driver has heard enough.
        void EndStop(std::size_t racer = 0) { m_racers.at(racer).cooldown = std::min(m_racers.at(racer).cooldown, kGraceSeconds); }
        [[nodiscard]] int Tickets(std::size_t racer = 0) const { return std::min(m_racers.at(racer).busts, kTickets); }
        [[nodiscard]] float BustProgress(std::size_t racer = 0) const { return m_racers.at(racer).bust / kBustSeconds; }
        [[nodiscard]] bool Arrested(std::size_t racer = 0) const { return m_racers.at(racer).arrested; }
        // Whether any cop is chasing this racer right now (HUD, radio).
        [[nodiscard]] bool Chased(std::size_t racer = 0) const {
            return std::any_of(m_cops.begin(), m_cops.end(), [&](auto const &cop) { return cop.target == int(racer); });
        }

      private:
        struct CopState { int target{-1}, spared{-1}; float lost{}, chased{}, rest{}, writing{}; glm::vec3 post{}; bool posted{}; };
        struct RacerState { float bust{}, cooldown{}; int busts{}; bool arrested{}; };
        std::vector<CopState> m_cops;
        std::vector<RacerState> m_racers;
    };
} // namespace OpenNFS
