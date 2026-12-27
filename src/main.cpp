#include <LibOpenNFS.h>
#include <algorithm>
#include <cstdlib>
#include <thread>
#include <chrono>
#include <filesystem>
#include <string>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <iostream>
#endif

#include "Config.h"
#include "Loaders/DiscImport.h"
#include "GameState/GameStateManager.h"
#include "GameState/MainMenuState.h"
#include "GameState/RaceLoadState.h"
#include "GameState/RaceState.h"
#include "GameState/TrackSelectionState.h"
#include "GameState/VehicleSelectionState.h"
#include "Renderer/Renderer.h"
#include "Util/FrameTrace.h"
#include "Util/Logger.h"
#include "Util/PreciseSleep.h"
#include "Util/Watchdog.h"
#include "UI/PerformanceOverlay.h"
#include "UI/UIAssets.h"
#include "Audio/AudioOutput.h"

using namespace std::filesystem;
using namespace OpenNFS;

#ifdef __APPLE__
namespace {
    void SetBundleWorkingDirectory() {
        uint32_t size = 0;
        _NSGetExecutablePath(nullptr, &size);
        std::vector<char> executable(size);
        if (_NSGetExecutablePath(executable.data(), &size) != 0)
            throw std::runtime_error("Cannot locate the application bundle");
        auto const contents = canonical(executable.data()).parent_path().parent_path();
        auto const resources = contents / "Resources";
        if (!exists(contents / "Info.plist") || !is_directory(resources / "shaders")) return;

        auto const home = std::getenv("HOME");
        if (!home) throw std::runtime_error("HOME is not set");
        path const data = path(home) / "Library/Application Support/OpenNFS";
        create_directories(data / "runtime");
        create_directories(data / "resources");
        // Refresh links after the app moves or updates; keep installed game data outside the bundle.
        auto link = [](path const &source, path const &destination) {
            if (is_symlink(destination)) {
                if (read_symlink(destination) == source) return;
                remove(destination);
            }
            if (!exists(destination)) create_directory_symlink(source, destination);
        };
        link(resources / "shaders", data / "shaders");
        for (auto const directory : {"asset", "misc", "ui"})
            link(resources / "resources" / directory, data / "resources" / directory);
        current_path(data / "runtime");
    }
}
#endif

class OpenNFSEngine {
  public:
    explicit OpenNFSEngine(std::shared_ptr<Logger> const &onfs_logger) : logger(onfs_logger) {
        if (Config::get().renameAssets) {
            OpenNFS::Utils::RenameAssetsToLowercase();
        }
        InitDirectories();
        // Drop .bin/.cue/.iso images of the original discs into "discs" next to "resources".
        for (auto const &result : OpenNFS::DiscImport::ImportFolder(std::filesystem::path(RESOURCE_PATH) / ".." / "discs", RESOURCE_PATH)) {
            if (result.ok) LOG(INFO) << result.message;
            else LOG(WARNING) << result.message;
            importNotice.push_back(result.message);
        }
        {
            int const police = OpenNFS::DiscImport::RestoreOriginalPolice(RESOURCE_PATH, std::filesystem::path(RESOURCE_PATH) / ".." / "discs");
            if (police == 6) LOG(INFO) << "Hot Pursuit: original regional police cars present in NFS_3/gamedata/carmodel/traffic/origpursuit";
            else LOG(WARNING) << "Hot Pursuit: " << police << " of 6 original police cars found. Put the modern patch's PATCHFL2 folder "
                              << "(it holds BACKUP/Original_cars/TRAFFIC/PURSUIT) in discs/ or resources/NFS_3 to get the regional cruisers";
        }
        installedNFS = OpenNFS::Utils::PopulateAssets();
        auto const have = [&](NFSVersion tag) { return std::ranges::any_of(installedNFS, [&](auto const &game) { return game.tag == tag; }); };
        // The PlayStation disc looks right and imports, yet gives nothing to drive.
        if (have(NFSVersion::NFS_4_PS1) && !have(NFSVersion::NFS_4)) {
            bool const news = !importNotice.empty(); // say it when files came in, not at every start
            importNotice.push_back("The High Stakes disc here is the PlayStation one, which can't be played yet. High Stakes needs the PC game: its CD "
                                   "image (it has NFSHS.EXE and a DATA folder on it) or the folder it is installed in, put in \"discs\".");
            LOG(WARNING) << importNotice.back();
            if (!news) importNotice.clear();
        }

        run();
    }

    void run() const {
        auto const title = "OpenNFS v" + ONFS_VERSION + " | PS1 audio + PC track filter | " __DATE__ " " __TIME__;
        LOG(INFO) << title;
        LOG(INFO) << "Resource directory " << absolute(RESOURCE_PATH).lexically_normal().string();

        std::shared_ptr<GLFWwindow> const window{Renderer::InitOpenGL(title)};
        Watchdog guard;
        double memorySeconds = 0;

        {
            auto const uiAssets = UIAssets::Acquire();
            // Create game context shared between all states
            GameContext context{
                .window = window,
                .logger = logger,
                .installedNFS = installedNFS,
                .loadedAssets = {get_enum(Config::get().carTag), Config::get().car, get_enum(Config::get().trackTag), Config::get().track}};
            context.importNotice = importNotice;

            CHECK_F(context.loadedAssets.trackTag != NFSVersion::UNKNOWN, "Unknown track type!");
            context.classicMenu = Config::get().classicMenu;
            context.menuMusic = std::make_shared<MenuMusic>(RESOURCE_PATH, Config::get().audio.excludedMenuSongs);
            AudioOutput::SetEffectsVolume(Config::get().audio.effectsVolume);

            // Create and register game states
            GameStateManager stateManager;
            stateManager.RegisterState(GameState::MainMenu, std::make_unique<MainMenuState>(context));
            stateManager.RegisterState(GameState::Race, std::make_unique<RaceState>(context));
            stateManager.RegisterState(GameState::RaceLoad, std::make_unique<RaceLoadState>(context));
            stateManager.RegisterState(GameState::TrackSelection, std::make_unique<TrackSelectionState>(context));
            stateManager.RegisterState(GameState::VehicleSelection, std::make_unique<VehicleSelectionState>(context));

            // Start with main menu (if explicitly opted in with arg)
            stateManager.TransitionTo(Config::get().ui ? GameState::MainMenu : GameState::Race);

            // Main game loop
            FrameSchedule schedule;
            bool vsync = Config::get().graphics.vsync;
            double lastTime = glfwGetTime();
            std::string lastMusicError;
            float preferencesSeconds = 0;
            PerformanceOverlay overlay;
            bool overlayKey = false;

            while (!stateManager.ShouldExit() && !glfwWindowShouldClose(window.get())) {
                // Calculate delta time
                double const currentTime = glfwGetTime();
                // After a stall the game carries on from where it was, rather than driving on unseen.
                auto const deltaTime = static_cast<float>(std::min(currentTime - lastTime, 1. / 15.));
                auto const frameMs = static_cast<float>((currentTime - lastTime) * 1000);
                lastTime = currentTime;
                auto &performance = Config::get().display.performance;
                bool const pressed = glfwGetKey(window.get(), GLFW_KEY_F3) == GLFW_PRESS;
                if (pressed && !overlayKey) performance = (performance + 1) % 3;
                overlayKey = pressed;

                guard.Beat(magic_enum::enum_name(stateManager.GetCurrentState()).data());
                if ((memorySeconds += frameMs / 1000.) >= 60.) {
                    memorySeconds = 0;
                    LOG(INFO) << "Memory: " << (Watchdog::Memory() >> 20) << " MB";
                }
                auto &trace = FrameTrace::Get();
                Renderer::NewFrame();
                overlay.BeginGpu(performance);
                trace.Mark("display check");

                // Update current state
                stateManager.Update(deltaTime);
                trace.Mark("rest of the game");
                auto const state = stateManager.GetCurrentState();
                context.menuMusic->Update(state == GameState::MainMenu || state == GameState::VehicleSelection ||
                                          state == GameState::TrackSelection, Config::get().audio.musicVolume <= 0,
                                          static_cast<float>(Config::get().audio.musicVolume));
                if (context.menuMusic->Error() != lastMusicError) {
                    lastMusicError = context.menuMusic->Error();
                    if (!lastMusicError.empty()) LOG(WARNING) << "Menu music: " << lastMusicError;
                }

                overlay.Draw(performance, frameMs);
                Renderer::EndFrame();
                overlay.EndGpu();

                // One shared save path also covers changes from pause/debug UI.
                // Polling is cheap: unchanged snapshots never touch the filesystem.
                if (ImGui::GetIO().WantSaveIniSettings) {
                    Config::get().debugWindowLayout = ImGui::SaveIniSettingsToMemory();
                    ImGui::GetIO().WantSaveIniSettings = false;
                }
                preferencesSeconds += deltaTime;
                if (preferencesSeconds >= .5f) {
                    Config::get().SavePreferences();
                    preferencesSeconds = 0;
                }

                trace.Mark("interface and settings");
                auto const &video = Config::get().graphics;
                if (vsync != video.vsync) {
                    vsync = video.vsync;
                    glfwSwapInterval(vsync ? 1 : 0);
                }
                Renderer::Present(window.get());
                trace.Mark("showing the frame");
                double const deadline = schedule.Deadline(currentTime, glfwGetTime(), video.fps);
                if (video.fps > 0) {
                    double const remaining = deadline - glfwGetTime();
                    if (remaining > .001) PreciseSleep(remaining - .001);
                    while (glfwGetTime() < deadline) std::this_thread::yield();
                }
                trace.Mark("frame limit");
                glfwPollEvents();
                trace.Mark("window events");
                if (auto const hitch = trace.Finish(); hitch && state == GameState::Race) LOG(INFO) << *hitch;
            }
            LOG(INFO) << "Exiting OpenNFS";
            guard.Closing();
            Config::get().debugWindowLayout = ImGui::SaveIniSettingsToMemory();
            Config::get().SavePreferences();

        } // Destroy states and shared UI assets while the GL context is current.

        Renderer::Shutdown();
    }

  private:
    std::shared_ptr<Logger> logger;
    std::vector<NfsAssetList> installedNFS{};
    std::vector<std::string> importNotice;

    static void InitDirectories() {
        if (!(exists(OpenNFS::CAR_PATH))) {
            create_directories(OpenNFS::CAR_PATH);
        }
        if (!(exists(OpenNFS::TRACK_PATH))) {
            create_directories(OpenNFS::TRACK_PATH);
        }
    }
};

namespace { int exitCode = EXIT_SUCCESS; }

int main(int const argc, char **argv) {
#ifdef _WIN32
    // Registered first, so it runs last: settings and log are safely written by then. Leaving through the clean-up of
    // every graphics and audio driver still loaded can hang the process for good.
    std::atexit([] { Watchdog::EndNow(exitCode); });
#endif
#ifdef __APPLE__
    try {
        SetBundleWorkingDirectory();
    } catch (std::exception const &error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
#endif
    // Init the logger first, as used everywhere in ONFS
    auto const logger{std::make_shared<Logger>()};
    Config::get().LoadPreferences();
    Config::get().InitFromCommandLine(argc, argv);

    // Pass through our g3log streams as callbacks to LibOpenNFS. This looks strange, but we define a lambda that
    // returns a std::function (the callback itself) to avoid duplicating broadly identical declarations for each log
    // level
    auto makeLogCallback{[=](auto &g3LogLevel) -> std::function<void(char const *, int, char const *, std::string)> {
        return [g3LogLevel](char const *file, int const line, char const *func, std::string const &logMessage) {
            LogCapture(file, line, func, g3LogLevel).stream() << logMessage;
        };
    }};

    // Map G3log levels to LibOpenNFS levels
    LibOpenNFS::RegisterLogCallback(LibOpenNFS::LogLevel::INFO, makeLogCallback(INFO));
    LibOpenNFS::RegisterLogCallback(LibOpenNFS::LogLevel::WARNING, makeLogCallback(WARNING));
    LibOpenNFS::RegisterLogCallback(LibOpenNFS::LogLevel::DEBUG, makeLogCallback(DEBUG));

    try {
        OpenNFSEngine game(logger);
    } catch (std::runtime_error const &e) {
        LOG(WARNING) << e.what();
        return exitCode = EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
