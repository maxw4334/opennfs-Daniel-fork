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
        // Tools only: drives instead of the person.
        std::function<void()> autopilot;

      private:
        InputManager const &m_inputManager;
        bool m_finished{};
    };
} // namespace OpenNFS
