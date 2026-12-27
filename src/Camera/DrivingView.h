#pragma once
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cmath>

namespace OpenNFS {
    enum class DrivingView { Cockpit, Near, Far, Orbit };
    constexpr DrivingView NextDrivingView(DrivingView view) {
        return static_cast<DrivingView>((static_cast<unsigned>(view) + 1) % 4);
    }

    // Retract along the sight line, leaving room for the near plane.
    // Never feed the shortened boom back into the follow filter.
    inline glm::vec3 ClearChaseView(glm::vec3 focus, glm::vec3 desired, float hitFraction) {
        auto const boom = desired - focus;
        float const distance = glm::length(boom);
        if (distance < .01f || hitFraction >= 1.f) return desired;
        return focus + boom * std::clamp(hitFraction - .3f/distance, .01f, 1.f);
    }

    // Obstacles can shorten the boom immediately. Ease back out once clear,
    // and limit vertical travel when successive corner rays disagree.
    struct ChaseClearance {
        float lift{}, reach{-1.f};
        bool behind{};
        template<class Trace>
        glm::vec3 Follow(glm::vec3 focus, glm::vec3 eye, float dt, bool reverse, Trace trace) {
            if (reverse != behind) { reach = -1.f; lift = 0.f; behind = reverse; }
            auto sample = [&](float height) {
                auto const wanted = eye + glm::vec3(0,height,0);
                return ClearChaseView(focus,wanted,trace(focus,wanted));
            };
            auto best = sample(0.f);
            float height = 0.f;
            float const goal = std::min(4.5f,glm::distance(eye,focus));
            for (float h : {1.5f,3.f,5.f,8.f}) {
                if (glm::distance(best,focus) >= goal) break;
                auto const candidate = sample(h);
                if (glm::distance(candidate,focus) > glm::distance(best,focus)) {
                    best = candidate;
                    height = h;
                }
            }
            float const step = 10.f * std::max(0.f,dt);
            lift += std::clamp(height-lift,-step,step);
            if (lift != height) {
                auto const gradual = sample(lift);
                if (glm::distance(gradual,focus) >= std::min(2.6f,glm::distance(best,focus))) best = gradual;
                else lift = height;
            }
            float const distance = glm::distance(best,focus);
            reach = reach < 0.f ? distance : std::min(distance,reach + step);
            return distance > .001f ? glm::mix(focus,best,reach/distance) : best;
        }
    };

    // NFS3 camera modes 4 and 3: base height/distance 1/4 and 1.65/5.5.
    // 00423fb0 scales their .25 follow coefficient by .27027027. Preserve
    // the trailing offset independently of car yaw, producing the visible pivot.
    // The exponential extension makes that response independent of render rate.
    class ChaseOffset {
      public:
        glm::vec3 Update(glm::vec3 desired, float seconds, bool reset) {
            constexpr float FollowPerTick = .25f * .27027027f;
            constexpr float CameraTicksPerSecond = 64.f;
            float const blend = 1.f - std::pow(1.f - FollowPerTick, std::max(0.f, seconds) * CameraTicksPerSecond);
            m_offset = reset || !m_ready ? desired : glm::mix(m_offset, desired, blend);
            // A 180-degree yaw can interpolate through the roof, leaving
            // lookAt parallel to its up vector. Reacquire behind the car.
            if (seconds > 0 && m_offset.x*m_offset.x + m_offset.z*m_offset.z < 2.25f)
                m_offset = desired;
            m_ready = true;
            return m_offset;
        }
      private:
        glm::vec3 m_offset{};
        bool m_ready{};
    };
}
