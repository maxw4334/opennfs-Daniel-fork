#pragma once
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <span>
#include <vector>

namespace OpenNFS {
    // Hot Pursuit with the player in a police car: stop every racer before the race is over. Two tickets each, then an
    // arrest. Patrols take on any racer they meet; a backup call brings the nearest two from anywhere. Independent of rendering and physics.
    class PoliceDuty {
      public:
        static constexpr float SpotRange = 200.f, SearchSeconds = 4.f;
        static constexpr float StopRange = 14.f, StopSpeed = 34.f, StopSeconds = 2.5f;
        static constexpr float UnitStopSeconds = 4.f; // the player's own stops are quicker than the patrols'
        static constexpr float JoinRange = 160.f, DropRange = 450.f, DropSeconds = 8.f;
        static constexpr float BurstStopSpeed = 52.f; // burst tyres still roll at 45 km/h
        static constexpr float AtWindow = 5.f;        // the racer stands while the ticket is written
        static constexpr float AfterTicket = 8.f;     // time to drive off before the next stop counts
        static constexpr float BackupSeconds = 75.f, BackupRest = 30.f;
        static constexpr int Tickets = 2;
        static constexpr std::size_t BackupUnits = 2;

        struct Racer { glm::vec3 position{}; float kmh{}; bool burst{}, finished{}; };
        // engaged: racer a unit outside this class's control is stopping (roadblock crews), -1 for a free patrol, -2 for a
        // parked crew nobody has called out.
        struct Unit { glm::vec3 position{}; int engaged{-1}; };
        struct Stop { int racer{}; bool arrest{}, byPlayer{}; };
        struct Orders {
            std::vector<int> target; // per unit: racer to chase, or -1
            std::vector<bool> writing; // per unit: standing at a stop it has just made
            std::vector<Stop> stops; // tickets and arrests made this frame
        };

        explicit PoliceDuty(std::size_t racers) : m_racers(racers) {}

        Orders Update(float seconds, glm::vec3 player, bool siren, std::span<Racer const> racers, std::span<Unit const> units) {
            Orders orders;
            orders.target.assign(units.size(), -1);
            orders.writing.assign(units.size(), false);
            m_backupRest = std::max(0.f, m_backupRest - seconds);
            std::size_t const count = std::min(racers.size(), m_racers.size());
            for (std::size_t r = 0; r < count; ++r) {
                m_racers[r].free = std::max(0.f, m_racers[r].free - seconds);
                m_racers[r].finished = racers[r].finished;
            }
            _Follow(seconds, player, siren, racers);

            _Join(seconds, racers, units, orders);

            // Backup stays with the racer it was called for, and moves on with the player once that one is caught.
            if (m_backupSeconds > 0.f) {
                m_backupSeconds -= seconds;
                if (!Wanted(m_backupTarget)) m_backupTarget = Wanted(m_suspect) ? m_suspect : -1;
                if (m_backupSeconds <= 0.f || m_backupTarget < 0) {
                    m_backupSeconds = 0.f;
                    m_backup.clear();
                    m_backupRest = BackupRest;
                }
                for (auto const unit : m_backup)
                    if (unit < orders.target.size()) orders.target[unit] = m_backupTarget;
            }

            for (std::size_t u = 0; u < units.size(); ++u) orders.writing[u] = orders.target[u] < 0 && m_patrols[u].writing > 0.f;

            for (std::size_t r = 0; r < count; ++r) {
                auto &racer = m_racers[r];
                if (racer.arrested || racer.finished) { racer.held = 0.f; continue; }
                float const mine = siren ? glm::distance(player, racers[r].position) : 1e9f;
                float others = 1e9f;
                for (std::size_t u = 0; u < units.size(); ++u)
                    if (orders.target[u] == int(r) || units[u].engaged == int(r))
                        others = std::min(others, glm::distance(units[u].position, racers[r].position));
                bool const held = racer.free <= 0.f && std::min(mine, others) < StopRange &&
                                  racers[r].kmh < (racers[r].burst ? BurstStopSpeed : StopSpeed);
                racer.held = held ? racer.held + (mine < StopRange ? seconds : seconds * StopSeconds / UnitStopSeconds) : std::max(0.f, racer.held - seconds / 3.f);
                if (racer.held < StopSeconds) continue;
                racer.held = 0.f;
                bool const byPlayer = mine < StopRange;
                if (racer.tickets >= Tickets) racer.arrested = true;
                else { ++racer.tickets; racer.free = AtWindow + AfterTicket; }
                (racer.arrested ? m_arrests : m_written) += byPlayer;
                orders.stops.push_back({int(r), racer.arrested, byPlayer});
                for (std::size_t u = 0; u < units.size(); ++u)
                    if (orders.target[u] == int(r)) m_patrols[u].writing = racer.arrested ? AtWindow : racer.free;
            }
            return orders;
        }

        // Sends the nearest patrols after the player's suspect. False when there is nobody to chase or they are resting.
        bool CallBackup(std::span<Racer const> racers, std::span<Unit const> units, glm::vec3 player) {
            int const quarry = Quarry(racers, player);
            if (!BackupReady() || quarry < 0 || units.empty()) return false;
            std::vector<std::size_t> order;
            for (std::size_t u = 0; u < units.size(); ++u)
                if (units[u].engaged == -1 && (u >= m_patrols.size() || m_patrols[u].target != quarry)) order.push_back(u);
            auto const from = racers[std::size_t(quarry)].position;
            std::ranges::sort(order, {}, [&](std::size_t u) { return glm::distance(units[u].position, from); });
            order.resize(std::min(order.size(), BackupUnits));
            if (order.empty()) return false;
            m_backup = order;
            m_backupTarget = quarry;
            m_backupSeconds = BackupSeconds;
            return true;
        }

        // Who a call is about: the suspect, else the nearest racer still wanted.
        [[nodiscard]] int Quarry(std::span<Racer const> racers, glm::vec3 player) const {
            if (Wanted(m_suspect)) return m_suspect;
            int best = -1;
            for (std::size_t r = 0; r < racers.size(); ++r)
                if (Wanted(int(r)) && (best < 0 || glm::distance(racers[r].position, player) < glm::distance(racers[std::size_t(best)].position, player)))
                    best = int(r);
            return best;
        }
        [[nodiscard]] bool Wanted(int racer) const {
            return racer >= 0 && std::size_t(racer) < m_racers.size() && !m_racers[std::size_t(racer)].arrested && !m_racers[std::size_t(racer)].finished;
        }
        [[nodiscard]] bool Over() const {
            for (std::size_t r = 0; r < m_racers.size(); ++r) if (Wanted(int(r))) return false;
            return true;
        }
        [[nodiscard]] int Suspect() const { return m_suspect; }
        [[nodiscard]] int TicketsOf(std::size_t racer) const { return m_racers.at(racer).tickets; }
        [[nodiscard]] bool Arrested(std::size_t racer) const { return m_racers.at(racer).arrested; }
        [[nodiscard]] bool LetGo(std::size_t racer) const { return m_racers.at(racer).free > 0.f; }
        // Written and handed over.
        void EndStop(std::size_t racer) { m_racers.at(racer).free = std::min(m_racers.at(racer).free, AfterTicket); }
        [[nodiscard]] bool Stopped(std::size_t racer) const { return m_racers.at(racer).free > AfterTicket; }
        [[nodiscard]] float Held(std::size_t racer) const { return m_racers.at(racer).held / StopSeconds; }
        [[nodiscard]] bool BackupReady() const { return m_backupSeconds <= 0.f && m_backupRest <= 0.f; }
        [[nodiscard]] bool BackupOut() const { return m_backupSeconds > 0.f; }
        [[nodiscard]] int PlayerTickets() const { return m_written; }
        [[nodiscard]] int PlayerArrests() const { return m_arrests; }

      private:
        struct Record { int tickets{}; bool arrested{}, finished{}; float held{}, free{}; };

        // A free patrol goes after a racer who comes within reach, rather the one with fewer units on it, and keeps to
        // that one until it is stopped or gone.
        void _Join(float seconds, std::span<Racer const> racers, std::span<Unit const> units, Orders &orders) {
            m_patrols.resize(units.size());
            auto fair = [&](int r) { return Wanted(r) && !LetGo(std::size_t(r)); };
            auto range = [&](std::size_t u, int r) { return glm::distance(units[u].position, racers[std::size_t(r)].position); };
            for (std::size_t u = 0; u < units.size(); ++u) {
                auto &patrol = m_patrols[u];
                patrol.writing = std::max(0.f, patrol.writing - seconds);
                if (units[u].engaged != -1) { patrol = {}; continue; }
                if (patrol.target >= 0) {
                    patrol.lost = range(u, patrol.target) > DropRange ? patrol.lost + seconds : 0.f;
                    if (!fair(patrol.target) || patrol.lost > DropSeconds) { patrol.target = -1; patrol.lost = 0.f; }
                }
                if (patrol.target < 0) {
                    float best = 1e9f;
                    for (int r = 0; r < int(std::min(racers.size(), m_racers.size())); ++r) {
                        if (!fair(r) || range(u, r) > JoinRange) continue;
                        float const cost = range(u, r) + 80.f * float(std::ranges::count_if(m_patrols, [&](auto const &p) { return p.target == r; }));
                        if (cost < best) { best = cost; patrol.target = r; }
                    }
                }
                orders.target[u] = patrol.target;
            }
        }

        // With the siren on the player goes after the nearest racer, and keeps to that one, however far ahead, unless
        // another is much closer.
        void _Follow(float seconds, glm::vec3 player, bool siren, std::span<Racer const> racers) {
            auto range = [&](int r) { return glm::distance(racers[std::size_t(r)].position, player); };
            if (!siren || !Wanted(m_suspect)) m_suspect = -1;
            if (!siren) { m_searching = 0.f; return; }
            int nearest = -1;
            for (int r = 0; r < int(std::min(racers.size(), m_racers.size())); ++r)
                if (Wanted(r) && !LetGo(std::size_t(r)) && (nearest < 0 || range(r) < range(nearest))) nearest = r;
            // Nobody in sight for a while: dispatch passes on the nearest racer, however far.
            m_searching = m_suspect < 0 ? m_searching + seconds : 0.f;
            if (nearest < 0 || nearest == m_suspect || (range(nearest) > SpotRange && m_searching < SearchSeconds)) return;
            if (m_suspect < 0 || range(nearest) + 80.f < range(m_suspect)) m_suspect = nearest;
        }

        struct Patrol { int target{-1}; float lost{}, writing{}; };

        std::vector<Record> m_racers;
        std::vector<Patrol> m_patrols;
        std::vector<std::size_t> m_backup;
        int m_suspect{-1}, m_backupTarget{-1}, m_written{}, m_arrests{};
        float m_searching{}, m_backupSeconds{}, m_backupRest{};
    };
}
