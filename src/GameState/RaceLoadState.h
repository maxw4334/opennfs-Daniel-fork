#pragma once

#include <memory>

#include "GameState.h"
#include "MainMenuState.h"
#include "../Menu/RaceLoadingScreen.h"

namespace OpenNFS {
    class Track;
    class RaceLoadState : public IState {
      public:
        explicit RaceLoadState(GameContext &context);

        void OnEnter() override;
        void OnUpdate(float deltaTime) override;
        void OnExit() override;
        GameState GetNextState() const override;

      private:
        GameContext &m_context;
        GameState m_nextState{GameState::RaceLoad};
        std::unique_ptr<RaceLoadingScreen> m_screen;
        std::shared_ptr<Track> m_track;
        void LoadReplayStage();
        void Refuse(std::string const &why);
        std::optional<Replay::Archive> m_replayFile;
        Replay::Header m_replay;
        std::shared_ptr<Car> m_car;
        unsigned m_stage{};
        bool m_presented{};
    };
} // namespace OpenNFS
