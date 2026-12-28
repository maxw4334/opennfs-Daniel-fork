#include "RaceLoadState.h"
#include "../Loaders/CarLoader.h"
#include "../Loaders/TrackLoader.h"
#include "../Race/OpponentRoster.h"
#include "../Race/RaceSession.h"

namespace OpenNFS {
    namespace {
        // The loaders stop the whole game over a missing file, so a replay's are looked for first.
        void RequireFiles(Replay::Header const &replay) {
            namespace fs = std::filesystem;
            fs::path const root(RESOURCE_PATH);
            auto const there = [](fs::path const &path) { std::error_code ec; return fs::exists(path, ec); };
            auto const relative = [](std::string const &id) { // a file from elsewhere must not point outside the game's folders
                return !id.empty() && id.find("..") == std::string::npos && id.find(':') == std::string::npos && id.front() != '/' && id.front() != '\\';
            };
            for (auto const &member : replay.cast) {
                bool found = relative(member.car);
                if (found) switch (NFSVersion(member.game)) {
                case NFSVersion::NFS_3: found = there(root / "NFS_3/gamedata/carmodel" / member.car / "car.viv"); break;
                case NFSVersion::NFS_4: found = there(root / "NFS_4/data/cars" / member.car.substr(0, member.car.find('@')) / "car.viv"); break;
                case NFSVersion::NFS_3_PS1: found = there(root / "NFS_3_PS1" / (member.car + ".geo")); break;
                case NFSVersion::NFS_4_PS1: found = OnStakesDisc(member.car); break;
                default: break;
                }
                if (!found) throw std::runtime_error("A car in this replay is not installed: " + member.car);
            }
            bool found = relative(replay.track);
            if (found) switch (NFSVersion(replay.trackGame)) {
            case NFSVersion::NFS_3: found = there(root / "NFS_3/gamedata/tracks" / replay.track); break;
            case NFSVersion::NFS_4: found = there(root / "NFS_4/data/tracks" / replay.track); break;
            case NFSVersion::NFS_4_PS1: found = there(root / "NFS_4_PS1" / (replay.track + ".grp")); break;
            default: break;
            }
            if (!found) throw std::runtime_error("The track of this replay is not installed: " + replay.track);
        }
    }
    RaceLoadState::RaceLoadState(GameContext &context) : m_context(context) {
    }

    void RaceLoadState::OnEnter() {
        m_replayFile.reset();
        if (!m_context.savedReplay.empty()) {
            if (m_context.menuMusic) m_context.menuMusic->Update(false, false, 0);
            m_context.preparedRace.reset();
            m_context.finishedRace.reset();
            m_stage = 0;
            m_presented = false;
            m_nextState = GameState::RaceLoad;
            try {
                m_replayFile.emplace(Replay::Library::Read(m_context.savedReplay));
                m_replay.Exchange(*m_replayFile);
                RequireFiles(m_replay);
                m_screen = std::make_unique<RaceLoadingScreen>(NFSVersion(m_replay.trackGame), m_replay.track);
            } catch (std::exception const &error) { Refuse(error.what()); }
            return;
        }
        Config::get().race.ResolvePhysics(m_context.loadedAssets.carTag, m_context.loadedAssets.trackTag);
        if (m_context.menuMusic)
            m_context.menuMusic->Update(false, false, 0);
        CHECK_F(m_context.loadedAssets.trackTag != NFSVersion::UNKNOWN, "Unknown track type!");
        CHECK_F(m_context.loadedAssets.carTag != NFSVersion::UNKNOWN, "Unknown car type!");
        m_context.preparedRace.reset();
        m_stage = 0;
        m_presented = false;
        m_nextState = GameState::RaceLoad;
        m_screen = std::make_unique<RaceLoadingScreen>(m_context.loadedAssets.trackTag, m_context.loadedAssets.track);
    }

    void RaceLoadState::OnUpdate(float const deltaTime) {
        // Present the initial screen before starting any expensive work. Each
        // completed stage is presented by the normal main-loop buffer swap.
        if (!m_presented) {
            m_presented = true;
            if (m_screen) m_screen->Render(0);
            return;
        }
        if (m_replayFile) {
            try { LoadReplayStage(); }
            catch (std::exception const &error) { Refuse(error.what()); }
            return;
        }
        auto const &assets = m_context.loadedAssets;
        switch (m_stage) {
        case 0:
            m_track = TrackLoader::Load(assets.trackTag, assets.track, {Config::get().race.raceNight, Config::get().race.raceWeather});
            break;
        case 1:
        {
            auto const &race = Config::get().race;
            bool const duty = race.OnPoliceDuty() && race.physicsModel != PhysicsModel::BULLET;
            // Someone in an ordinary car gets a pursuit car: the disc's own on PS1, else a PC one.
            auto id = duty ? DutyCar(assets.carTag, assets.car) : assets.car;
            bool const borrow = duty && assets.carTag == NFSVersion::NFS_3_PS1 && !IsPoliceCar(assets.carTag, id);
            if (borrow) id = DutyCar(NFSVersion::NFS_3, assets.car);
            if (id != assets.car) LOG(INFO) << "Police duty: driving " << id << " instead of " << assets.car;
            m_car = CarLoader::LoadCar(borrow && id != assets.car ? NFSVersion::NFS_3 : assets.carTag, id);
            if (id != assets.car) break; // the chosen paint belongs to the other car
        }
            if (assets.colour >= 0 && assets.colour < static_cast<int>(m_car->assetData.metadata.colours.size())) {
                auto const &paint = m_car->assetData.metadata.colours[assets.colour];
                m_car->SetColour(paint);
            }
            break;
        case 2:
            m_context.preparedRace = std::make_shared<RaceSession>(m_context.window, m_context.logger, m_context.installedNFS, m_track,
                                                                   m_car, m_context.loadedAssets);
            break;
        default:
            m_nextState = GameState::Race;
            return;
        }
        ++m_stage;
        m_screen->Render(m_stage);
    }

    // A replay that cannot be shown: back to the list, which says why.
    void RaceLoadState::Refuse(std::string const &why) {
        LOG(WARNING) << "Replay " << m_context.savedReplay.string() << ": " << why;
        m_context.preparedRace.reset();
        m_context.savedReplay.clear();
        m_context.replayList = true;
        m_context.replayNotice = why;
        m_context.menuPage = "mainMenu";
        m_nextState = GameState::MainMenu;
    }

    void RaceLoadState::LoadReplayStage() {
        // The race as it was set up then. The player's own settings are back before anything can save them.
        struct Kept {
            RaceSetup setup{Config::get().race};
            ~Kept() { Config::get().race = setup; }
        } const kept;
        auto &race = Config::get().race;
        race.raceNight = m_replay.night;
        race.raceWeather = m_replay.weather;
        race.physicsModel = PhysicsModel(m_replay.physics);
        race.hotPursuit = race.policePlayer = false; // the cars come from the file
        race.traffic = 0;
        auto const &player = m_replay.cast.front();
        switch (m_stage) {
        case 0:
            m_track = TrackLoader::Load(NFSVersion(m_replay.trackGame), m_replay.track, {m_replay.night, m_replay.weather});
            break;
        case 1:
            m_car = CarLoader::LoadCar(NFSVersion(player.game), player.car);
            break;
        case 2:
            m_context.replayAssets = {NFSVersion(player.game), player.car, NFSVersion(m_replay.trackGame), m_replay.track};
            m_context.preparedRace = std::make_shared<RaceSession>(m_context.window, m_context.logger, m_context.installedNFS, m_track, m_car,
                                                                   m_context.replayAssets, &m_replay);
            m_context.preparedRace->LoadReplay(*m_replayFile);
            break;
        default:
            m_context.finishedRace = std::move(m_context.preparedRace);
            m_context.watchReplay = true;
            m_nextState = GameState::Race;
            return;
        }
        ++m_stage;
        m_screen->Render(m_stage);
    }

    void RaceLoadState::OnExit() {
        m_replayFile.reset();
        m_screen.reset();
        m_car.reset();
        m_track.reset();
    }

    GameState RaceLoadState::GetNextState() const {
        return m_nextState;
    }
} // namespace OpenNFS
