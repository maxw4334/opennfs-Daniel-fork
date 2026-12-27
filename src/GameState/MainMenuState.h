#pragma once

#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <memory>
#include <deque>

#include "../Input/InputManager.h"
#include "../UI/HdrCalibration.h"
#include "../UI/UIManager.h"
#include "../Util/Logger.h"
#include "GameState.h"
#include "../Audio/MenuMusic.h"
#include "../Race/OpponentRoster.h"
#include "../Menu/ImportNotice.h"
#include "../Menu/ReplayLibraryPage.h"
#include "../Race/RaceResults.h"
#include <filesystem>

namespace OpenNFS {
    class Car;
    class RaceSession;
    class VehicleSelection;
    class TrackPreviewCache;
    // Context shared between all states
    struct GameContext {
        std::shared_ptr<GLFWwindow> window;
        std::shared_ptr<Logger> logger;
        std::vector<NfsAssetList> installedNFS;
        AssetData loadedAssets;
        std::string menuPage{"mainMenu"};
        bool showroomOnly{false};
        bool classicMenu{false};
        bool hotPursuit{false};
        std::shared_ptr<Car> menuCar;
        std::string menuCarKey;
        // Small render-thread cache; revisiting recent cars avoids disk and GPU uploads.
        std::deque<std::pair<std::string, std::shared_ptr<Car>>> recentMenuCars;
        std::shared_ptr<TrackPreviewCache> trackPreviews;
        std::shared_ptr<MenuMusic> menuMusic;
        std::shared_ptr<RaceSession> preparedRace;
        std::optional<RaceResults> raceResults;
        // The race just finished, kept while its results are up so that it can be watched.
        std::shared_ptr<RaceSession> finishedRace;
        bool watchReplay{false};
        std::filesystem::path savedReplay; // chosen from the list: to be loaded, then watched
        AssetData replayAssets{};
        bool replayList{false};            // back to the list, with this to say if it went wrong
        std::string replayNotice;
        std::vector<std::string> importNotice; // games found or not at this start, until read
        std::shared_ptr<Car> LoadMenuCar();
        std::string MenuLayoutPath(std::string const &page) const {
            // Modern Play is the race setup page; keep one source for its controls.
            auto const layout = !classicMenu && page == "mainMenu" ? "raceSetup" : page;
            return "../resources/ui/menu/layout/" + std::string(classicMenu ? "classic/" : "") + layout + ".json";
        }
    };

    class MainMenuState : public IState {
      public:
        explicit MainMenuState(GameContext &context);

        void OnEnter() override;
        void OnUpdate(float deltaTime) override;
        void OnExit() override;
        GameState GetNextState() const override;

        // Callback for starting race
        void OnStartRaceClicked();

      private:
        GameContext &m_context;
        InputManager m_inputManager;
        std::unique_ptr<UIManager> m_uiManager;
        GameState m_nextState{GameState::MainMenu};
        std::string m_pendingPage;
        std::shared_ptr<VehicleSelection> m_showroom;
        HdrCalibration m_calibration;
        ReplayLibraryPage m_replays;
        ImportNotice m_importNotice;
        float m_sirenTime{0};
        int m_musicSelection{};
        NFSVersion m_opponentCatalogVersion{NFSVersion::UNKNOWN};
        OpponentCatalog m_opponentCatalog;
        std::vector<AssetData> m_releases;
        std::vector<std::string> m_releaseNames;
        std::vector<std::string> m_opponentChoices;
        UILayoutLoader::CallbackRegistry m_callbacks;
        void ShowPage(std::string const &page);
        std::vector<std::pair<int, int>> m_modes;
        void VideoOptions(bool apply);
        void RefreshSummary();
    };
} // namespace OpenNFS
