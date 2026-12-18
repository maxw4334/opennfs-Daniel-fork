#include "RacerManager.h"

#include <fstream>
#include <json/json.hpp>

#include "../Loaders/CarLoader.h"
#include "Agents/RacerAgent.h"
#include "NFS4/AIRaceAssets.h"
#include "OpponentRoster.h"
#include "StartingGrid.h"
#include <map>
#include <optional>
#include <filesystem>
#include <cctype>
#include "../Physics/NFS4/NFS4CarpAdapter.h"
#include "../Physics/NFS3/NFS3CarpAdapter.h"
#include "../Physics/NFS3/NFS3Simulation.h"
#include "../Physics/NFS4/NFS4TrackAdapter.h"

using json = nlohmann::json;

namespace OpenNFS {
    RacerManager::RacerManager(std::shared_ptr<PlayerAgent> const &playerAgent, PhysicsManager &physicsManager,
                               std::shared_ptr<Track> const &track)
        : m_physicsManager(physicsManager), m_currentTrack(track) {
        this->_LoadRacerData(RACER_NAME_PATH);
        this->_InitialisePlayerVehicle(playerAgent, physicsManager);
        this->_SpawnRacers(physicsManager);
        this->_PlaceStartingGrid();
        competitors = racers.size();
        if (Config::get().race.hotPursuit && playerAgent->vehicle->GetNFS3Simulation()) this->_SpawnPolice(physicsManager);
        if (playerAgent->vehicle->GetNFS3Simulation()) {
            physicsManager.SetNFS3ControlTick([this] {
                if (!m_simulationEnabled) return;
                for (auto const &racer : racers)
                    if (racer->Type() == AgentType::AI && racer->vehicle->GetNFS3Simulation()) {
                        auto &driver = static_cast<RacerAgent &>(*racer);
                        driver.traffic.clear();
                        for (auto const &other : racers) {
                            if (other == racer) continue;
                            auto &car = *other->vehicle;
                            auto const &pos = car.GetVehicleRigidBody()->getWorldTransform().getOrigin();
                            driver.traffic.push_back({{pos.x(), pos.y(), pos.z()}, car.GetSpeedKmHour() / 3.6f});
                        }
                        driver.Simulate();
                    }
            });
        }
        if (playerAgent->vehicle->GetNFS4Simulation()) {
            m_nfs4Rules = std::make_unique<NFS4::RaceRules>(2);
            auto const &collision = *track->Assets().nfs4Collision;
            auto const roads = NFS4::RoadsFromTrack(collision);
            // Reproducible startup state from the original image's separate AI
            // generator (0x005b2c44/48); race seed selection remains external.
            constexpr NFS4::AILaunchRandom initialLaunchRandom{0xf874af01u,1};
            m_nfs4Race = std::make_unique<NFS4::AIRaceSimulation>(
                NFS4::RaceProfileFromTrack(collision.forwardSpeed,roads,false),
                NFS4::RaceProfileFromTrack(collision.reverseSpeed,roads,true),initialLaunchRandom);
            int const trackIndex = NFS4::OriginalTrackIndex(track->Assets().name);
            for (std::size_t index=0; index<racers.size(); ++index) {
                auto &car = *racers[index]->vehicle;
                auto *simulation = car.GetNFS4Simulation();
                if (!simulation) throw std::logic_error("NFS4 race contains an incompatible vehicle");
                bool const player = racers[index] == playerAgent;
                simulation->parameters.road.playerVehicle = player;
                m_nfs4Rules->Register(*simulation);
                NFS4::AIRaceDecisionParameters policy;
                policy.lane.track = trackIndex;
                policy.fieldSize = policy.racerCount = int(racers.size());
                m_nfs4Race->Register(*simulation,player ? std::nullopt :
                    std::optional{NFS4::AIControllerFromCarp(car.assetData.physicsData)},policy);
            }
            auto callbacks = m_nfs4Race->Callbacks();
            callbacks.statistics = [this](auto const &road, auto const &context) { m_nfs4Rules->RecordStatistics(road, context); };
            callbacks.finishTick = [this](auto const &context) {
                m_nfs4Rules->FinishTick(context);
                for (unsigned i = 0; i < racers.size(); ++i)
                    m_nfs4Race->Driver(i).decision.position = m_nfs4Rules->Standing(i).position;
            };
            physicsManager.SetNFS4RaceCallbacks(std::move(callbacks));
        }
    }

    RacerManager::~RacerManager() {
        m_physicsManager.SetNFS3ControlTick({});
        m_physicsManager.SetNFS4RaceCallbacks({});
    }

    void RacerManager::Simulate(bool enabled, float seconds) {
        m_simulationEnabled = enabled;
        if (!enabled) return;
        for (auto &racer : racers) {
            if (racer->Type() == AgentType::AI && racer->vehicle->GetNFS3Simulation()) continue;
            racer->Simulate(seconds);
        }
    }

    // Return a list of trackblocks on which racers directly reside
    std::vector<uint32_t> RacerManager::GetRacerResidentTrackblocks() const {
        std::unordered_set<uint32_t> activeTrackblockIDs;

        for (auto &racer : racers) {
            activeTrackblockIDs.insert(racer->m_nearestTrackblockID);
        }

        return {activeTrackblockIDs.begin(), activeTrackblockIDs.end()};
    }

    // Register the player before building the opponent roster and placing the grid.
    void RacerManager::_InitialisePlayerVehicle(std::shared_ptr<PlayerAgent> const &playerAgent, PhysicsManager &physicsManager) {
        physicsManager.RegisterVehicle(playerAgent->vehicle);
        racers.emplace_back(playerAgent);
    }

    // Construct and register opponents; grid placement needs the complete field.
    void RacerManager::_SpawnRacers(PhysicsManager &physicsManager) {
        // Hot Pursuit: up to 3 rivals until there are enough police for a full field (owner).
        unsigned const rivals = Config::get().race.hotPursuit ? std::min<unsigned>(Config::get().race.nRacers, 3) : Config::get().race.nRacers;
        if (rivals == 0)
            return;

        // Fallback to default racer data if loading failed
        if (m_racerData.empty()) {
            LOG(WARNING) << "No racer data loaded, using default racer";
            m_racerData.push_back({"Unknown Racer", ""});
        }

        auto const &player = racers.front()->vehicle;
        auto const catalog = LoadOpponentCatalog(player->assetData.tag);
        auto const roster = SelectOpponentRoster(catalog, player->assetData.id, Config::get().race.opponents, rivals);
        std::map<std::string, std::shared_ptr<Car>> templates;
        templates[player->assetData.id] = player;
        for (uint32_t racerIdx = 0; racerIdx < rivals; ++racerIdx) {
            uint32_t const racerDataIdx = racerIdx % m_racerData.size();
            auto &racerVehicle = templates[roster[racerIdx]];
            if (!racerVehicle) {
                try { racerVehicle = CarLoader::LoadCar(player->assetData.tag, roster[racerIdx]); }
                catch (std::exception const &error) {
                    LOG(WARNING) << "Cannot load opponent " << roster[racerIdx] << ": " << error.what()
                                 << "; substituting " << player->assetData.id;
                    racerVehicle = player;
                }
            }
            if (player->physicsModel == PhysicsModel::NFS3_PC) {
                try {
                    auto const &size = racerVehicle->assetData.metadata.nfs3ModelHalfSize;
                    auto const body = NFS3::PrepareBody(racerVehicle->assetData.physicsData.mass, {size.x, size.y, size.z});
                    (void)NFS3::ParametersFromCarp(racerVehicle->assetData.physicsData,
                        NFS3::Transmission::Automatic, body.inverseYawInertia);
                } catch (std::exception const &error) {
                    // A mod may contain CARP values outside the original model's
                    // domain. Keep the field on one model using the valid player car.
                    LOG(WARNING) << "Opponent " << roster[racerIdx] << " cannot use NFS3 physics: " << error.what()
                                 << "; substituting " << player->assetData.id;
                    racerVehicle = player;
                }
            }
            LOG(INFO) << "Opponent " << racerIdx + 1 << ": " << racerVehicle->assetData.id;
            auto racer{std::make_shared<RacerAgent>(m_racerData[racerDataIdx], racerVehicle, m_currentTrack, racerIdx + 1)};
            physicsManager.RegisterVehicle(racer->vehicle);
            racers.emplace_back(racer);
        }
    }

    void RacerManager::_SpawnPolice(PhysicsManager &physicsManager) {
        auto const &player = racers.front()->vehicle;
        auto const catalog = LoadOpponentCatalog(player->assetData.tag);
        // Regional patrol cars of the original game: Crown Victoria (Hometown / Country Woods / Empire),
        // Eagle Talon (Redrock / Lost Canyons), Falcon EL (Atlantica / Aquatica), Land Rover Discovery
        // (Rocky Pass / Summit); the black-and-white Diablo and Corvette back them up. They are the
        // original traffic/pursuit/0000-0005. The modern patch replaces those with playable cars but keeps
        // the originals in PATCHFL2/BACKUP; copy them out to traffic/origpursuit once if so.
        namespace fs = std::filesystem;
        fs::path const nfs3 = fs::path(RESOURCE_PATH) / "NFS_3";
        fs::path const carmodel = nfs3 / "gamedata/carmodel";
        std::error_code ec;
        // Find the patch's backup of the original cars: PATCHFL2 directly in NFS_3, or one folder down
        // (e.g. NFS_3/nfs3_modern_base_eng/PATCHFL2), matching names case-insensitively.
        auto lower = [](std::string text) { for (auto &c : text) c = char(std::tolower(static_cast<unsigned char>(c))); return text; };
        auto child = [&](fs::path const &dir, std::string const &name) -> std::optional<fs::path> {
            if (!fs::is_directory(dir, ec)) return std::nullopt;
            for (auto const &entry : fs::directory_iterator(dir, ec))
                if (lower(entry.path().filename().string()) == lower(name)) return entry.path();
            return std::nullopt;
        };
        std::optional<fs::path> backup;
        auto tryRoot = [&](fs::path const &root) {
            auto patch = child(root, "PATCHFL2");
            if (!patch) return;
            if (auto b = child(*patch, "BACKUP")) if (auto o = child(*b, "Original_cars")) if (auto t = child(*o, "TRAFFIC"))
                if (auto p = child(*t, "PURSUIT")) backup = *p;
        };
        tryRoot(nfs3);
        if (!backup && fs::is_directory(nfs3, ec))
            for (auto const &entry : fs::directory_iterator(nfs3, ec))
                if (!backup && entry.is_directory(ec)) tryRoot(entry.path());
        std::string pursuitDir = "traffic/pursuit/";
        if (backup) {
            pursuitDir = "traffic/origpursuit/";
            for (int k = 0; k < 6; ++k) {
                auto const name = std::string("000") + char('0' + k);
                auto const target = carmodel / "traffic/origpursuit" / name / "car.viv";
                if (fs::exists(target, ec)) continue;
                auto source = child(*backup, name);
                auto viv = source ? child(*source, "car.viv") : std::nullopt;
                if (!viv) continue;
                fs::create_directories(target.parent_path(), ec);
                fs::copy_file(*viv, target, ec);
                LOG(INFO) << "Hot Pursuit: copied original police car " << viv->string() << (ec ? " FAILED: " + ec.message() : "");
            }
            LOG(INFO) << "Hot Pursuit: original police cars found at " << backup->string();
        } else if (fs::exists(carmodel / "traffic/origpursuit/0000/car.viv", ec)) {
            pursuitDir = "traffic/origpursuit/";
            LOG(INFO) << "Hot Pursuit: using original police cars already in " << (carmodel / "traffic/origpursuit").string();
        } else {
            LOG(WARNING) << "Hot Pursuit: no PATCHFL2\\BACKUP\\Original_cars\\TRAFFIC\\PURSUIT under " << nfs3.string()
                         << "; using " << (carmodel / "traffic/pursuit").string()
                         << " (the modern patch puts playable pursuit cars there, not the regional cruisers)";
        }
        int family = 0;
        // NFS III PC tracks are named trk00N on disk and tr0N once loaded.
        auto const &trackName = m_currentTrack->Assets().name;
        if (!trackName.empty() && trackName.starts_with("tr") && std::isdigit(static_cast<unsigned char>(trackName.back())))
            family = trackName.back() == '8' ? 0 : (trackName.back() - '0') % 4;
        char const *regional[4] = {"0000", "0002", "0003", "0004"};
        std::vector<std::string> models{pursuitDir + regional[family], pursuitDir + regional[family], pursuitDir + regional[family],
                                        pursuitDir + "0001", pursuitDir + regional[family], pursuitDir + regional[family],
                                        pursuitDir + regional[family], pursuitDir + "0005"};
        for (auto const &car : catalog)
            if (car->police) models.push_back(car->id); // fallbacks if the originals fail to load
        auto const &road = m_currentTrack->Assets().virtualRoad;
        if (road.size() < 50) return;
        // Patrols about every 900 m of lap (at least 4), alternating direction of travel. The original game's own
        // placement data is not decoded yet; this approximates its density.
        double length = 0;
        for (std::size_t r = 0; r < road.size(); ++r) length += glm::distance(road[r].position, road[(r + 1) % road.size()].position);
        unsigned const kPatrols = std::clamp(unsigned(length / 900.0), 4u, 12u);
        // Plus two roadblock units: parked until dispatch moves them across the road ahead of a chase.
        constexpr unsigned kRoadblockUnits = 2;
        for (unsigned i = 0; i < kPatrols + kRoadblockUnits; ++i) {
            bool const roadblock = i >= kPatrols;
            std::shared_ptr<Car> car;
            for (std::size_t attempt = 0; attempt < models.size() && !car; ++attempt) {
                auto const &id = attempt == 0 ? models[i % 8] : models[(8 + attempt - 1) % models.size()];
                try {
                    auto candidate = CarLoader::LoadCar(player->assetData.tag, id);
                    auto const &size = candidate->assetData.metadata.nfs3ModelHalfSize;
                    auto const body = NFS3::PrepareBody(candidate->assetData.physicsData.mass, {size.x, size.y, size.z});
                    (void)NFS3::ParametersFromCarp(candidate->assetData.physicsData, NFS3::Transmission::Automatic, body.inverseYawInertia);
                    car = candidate;
                } catch (std::exception const &error) {
                    LOG(WARNING) << "Police car " << id << " unusable: " << error.what();
                }
            }
            if (!car) return;
            auto cop = std::make_shared<RacerAgent>(RacerData{"Police", car->assetData.id}, car, m_currentTrack, uint32_t(racers.size()));
            bool const reverse = !roadblock && i % 2 == 1; // every other patrol drives against the race
            physicsManager.RegisterVehicle(cop->vehicle);
            unsigned const row = roadblock ? unsigned(road.size() / 2 + (i - kPatrols) * 3) % road.size()
                                           : unsigned((road.size() * (2 * i + 1)) / (2 * kPatrols) + road.size() / 20) % road.size();
            auto const &point = road[row];
            glm::vec3 right{point.right.x, 0, point.right.z};
            right = glm::length(right) > .1f ? glm::normalize(right) : glm::vec3(1, 0, 0);
            float const side = reverse ? -1.f : 1.f; // in its own right-hand lane
            float const shoulder = std::max(0.f, glm::length(side > 0 ? point.rightWall : point.leftWall) - 3.f);
            glm::vec3 const position = point.position + point.respawn + right * (side * std::min(shoulder, 7.f));
            glm::vec3 const heading = reverse ? -point.forward : point.forward;
            glm::quat const orientation{glm::conjugate(glm::toQuat(glm::lookAt(position, position - heading, point.normal)))};
            cop->PlaceOnRoad(position, orientation, row);
            cop->MakePolice(reverse);
            if (roadblock) {
                cop->Retire(); // parked until placed in a roadblock
                ++roadblockUnits;
            }
            LOG(INFO) << (roadblock ? "Roadblock unit " : "Police patrol ") << i + 1 << ": " << car->assetData.id << " at road row " << row
                      << " (track " << m_currentTrack->Assets().name << ", region " << family << ")";
            racers.emplace_back(cop);
        }
    }

    void RacerManager::_PlaceStartingGrid() {
        float width = 0, length = 0;
        for (auto const &racer : racers) {
            auto const [low, high] = Utils::GenDimensions(racer->vehicle->carBodyModel.m_vertices);
            width = std::max(width, high.x - low.x);
            length = std::max(length, high.z - low.z);
        }
        auto const grid = BuildStartingGrid(m_currentTrack->Assets().virtualRoad,
                                            static_cast<unsigned>(racers.size()), width, length);
        for (size_t index = 0; index < racers.size(); ++index) {
            // Keep roster/rule indices stable: player is index zero, last on grid.
            auto const &slot = grid[index == 0 ? racers.size() - 1 : index - 1];
            racers[index]->PlaceOnRoad(slot.position, slot.orientation, slot.roadRow);
            if (auto *simulation = racers[index]->vehicle->GetNFS4Simulation()) {
                // The initial crossing starts lap one; it must not complete a lap.
                simulation->state.raceProgress.reverseCrossings = 1;
            }
        }
    }

    void RacerManager::_LoadRacerData(std::string const &jsonPath) {
        std::ifstream file(jsonPath);
        if (!file.is_open()) {
            LOG(WARNING) << "Failed to open racer data file: " << jsonPath;
            return;
        }

        try {
            json racerJson;
            file >> racerJson;

            m_racerData.clear();
            for (auto const &racerEntry : racerJson["racers"]) {
                RacerData racer;
                racer.name = racerEntry.value("name", "Unknown");
                racer.favouriteVehicle = racerEntry.value("favouriteVehicle", "");
                m_racerData.push_back(racer);
            }

            LOG(INFO) << "Loaded " << m_racerData.size() << " racer profiles from " << jsonPath;
        } catch (json::exception const &e) {
            LOG(WARNING) << "Failed to parse racer data JSON: " << e.what();
        }
    }
} // namespace OpenNFS
