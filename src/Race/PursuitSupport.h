#pragma once
#include "PoliceStrength.h"
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <optional>

namespace OpenNFS {
    // Help a chasing officer calls for over the radio. Nothing is on the road until it has been asked for, approved
    // and set up; losing the police in between cancels it.
    class PursuitSupport {
      public:
        enum class Kind { Roadblock, SpikeStrip };
        enum class Order { None, Ask, SetUp };
        struct Step { Order order{Order::None}; Kind kind{Kind::Roadblock}; bool openLeft{}; };
        static constexpr float ChaseBeforeAsking = 9.f / PoliceStrength, GiveUp = 15.f, LeastWait = 5.f, LongestWait = 14.f, Rest = 25.f / PoliceStrength;

        // first: which of the four turns (kind and side) this race starts on.
        explicit PursuitSupport(unsigned first = 0) : m_count(first % 4) {}

        // chased: seconds the driver has been chased without a break. officer: a unit is close enough to ask.
        // radioBusy: something is being said, so the question waits and the units wait for the answer.
        Step Update(float seconds, float chased, bool officer, bool radioBusy, bool strips) {
            m_rest = std::max(0.f, m_rest - seconds);
            if (m_standing) return {};
            if (!m_asked) {
                if (chased < ChaseBeforeAsking || m_rest > 0.f || !officer) { m_held = 0.f; return {}; }
                if (radioBusy && (m_held += seconds) < LongestWait) return {};
                return Ask(strips && m_count % 2 == 1 ? Kind::SpikeStrip : Kind::Roadblock);
            }
            // A ticket or a short break in the chase does not call off units already on their way.
            m_unchased = chased > 0.f ? 0.f : m_unchased + seconds;
            if (m_unchased > GiveUp) { Finish(8.f); return {}; }
            m_waited += seconds;
            if (m_waited < LeastWait || (radioBusy && m_waited < LongestWait)) return {};
            return {Order::SetUp, m_kind, m_openLeft};
        }
        // Someone asks now: an officer above, or a player driving a police car.
        Step Ask(Kind kind) {
            if (m_asked || m_standing) return {};
            m_kind = kind;
            m_openLeft = ((m_count + 1) / 2) % 2 == 0; // both kinds take turns on both sides
            ++m_count;
            m_asked = true;
            m_waited = m_held = m_unchased = 0.f;
            return {Order::Ask, m_kind, m_openLeft};
        }
        // The outcome of SetUp: it stands, or there was nowhere suitable just now (tried again, then dropped).
        void Placed() { m_standing = true; m_asked = false; m_tries = 0; }
        void NowhereToPlace() {
            m_waited = LeastWait - 2.f;
            if (++m_tries >= 5) Finish(10.f);
        }
        void Finish(float rest = Rest) { m_asked = m_standing = false; m_tries = 0; m_rest = rest; }
        // Free for a new call.
        [[nodiscard]] bool Ready() const { return !m_asked && !m_standing && m_rest <= 0.f; }
        [[nodiscard]] bool Asked() const { return m_asked; }
        [[nodiscard]] bool Standing() const { return m_standing; }
        [[nodiscard]] Kind Current() const { return m_kind; }

      private:
        Kind m_kind{Kind::Roadblock};
        bool m_asked{}, m_standing{}, m_openLeft{};
        float m_waited{}, m_held{}, m_unchased{}, m_rest{};
        unsigned m_count{};
        int m_tries{};
    };

    // Spikes across one side of the road. Offsets are metres along right from the road's centre.
    struct SpikeStrip {
        glm::vec3 centre{}, right{1, 0, 0}, forward{0, 0, 1}, up{0, 1, 0};
        float from{}, to{}, opening{};
        unsigned row{};
        [[nodiscard]] float Length() const { return to - from; }
        enum class Pass { None, Clear, Hit };
        // Whether a car whose middle moved from before to now went over the line, and over the spikes.
        [[nodiscard]] Pass Crossed(glm::vec3 before, glm::vec3 now, float halfWidth) const {
            float const a = glm::dot(before - centre, forward), b = glm::dot(now - centre, forward);
            // A jump of 30 m in a frame is a car being put back on the road, not driving.
            if ((a < 0.f) == (b < 0.f) || std::abs(a - b) > 30.f) return Pass::None;
            glm::vec3 const at = glm::mix(before, now, a / (a - b)) - centre;
            if (std::abs(glm::dot(at, up)) > 4.f) return Pass::None; // another level of the road
            float const across = glm::dot(at, right);
            // Beyond the walls: a different stretch that crosses the same line.
            if (across < from - 40.f || across > to + 40.f) return Pass::None;
            return across > from - halfWidth && across < to + halfWidth ? Pass::Hit : Pass::Clear;
        }
    };

    // Leaves at least 3.6 m, and 40% of a wider road, for a driver who sees it in time.
    template<class Road> std::optional<SpikeStrip> LaySpikeStrip(Road const &road, unsigned row, bool openLeft) {
        constexpr float Reach = 11.f, Margin = .3f, LeastOpening = 3.6f, LeastLength = 3.f;
        auto const &point = road[row];
        float const left = std::min(Reach, glm::length(point.leftWall)), right = std::min(Reach, glm::length(point.rightWall));
        float const width = left + right, opening = std::max(LeastOpening, width * .4f);
        if (width - opening - Margin < LeastLength || glm::length(glm::vec3(point.right)) < .1f || glm::length(glm::vec3(point.forward)) < .1f)
            return {};
        SpikeStrip strip;
        strip.centre = point.position;
        strip.right = glm::normalize(glm::vec3(point.right));
        strip.forward = glm::normalize(glm::vec3(point.forward));
        strip.up = glm::normalize(glm::vec3(point.normal));
        strip.from = openLeft ? opening - left : Margin - left;
        strip.to = openLeft ? right - Margin : right - opening;
        strip.opening = opening;
        strip.row = row;
        return strip;
    }
}
