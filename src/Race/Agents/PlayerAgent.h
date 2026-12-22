#pragma once

#include "../../Input/InputManager.h"
#include "CarAgent.h"
#include <functional>

namespace OpenNFS {
    class PlayerAgent final : public CarAgent {
      public:
        PlayerAgent(InputManager const &inputManager, std::shared_ptr<Car> const &car, std::shared_ptr<Track> const &raceTrack);
        void Simulate(float seconds = 1.f/32) override;
        void FinishRace();
        // Where the other cars are, so that a reset does not land on one.
        std::vector<glm::vec3> others;
        // Tools only: drives instead of the person.
        std::function<void()> autopilot;

      private:
        InputManager const &m_inputManager;
        bool m_finished{}, m_resetHeld{};
        float m_resetRest{};
    };
} // namespace OpenNFS
