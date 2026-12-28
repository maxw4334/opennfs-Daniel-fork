#include "PatrolGrid.h"
#include "HighStakesPolice.h"
#include "PS1StakesCars.h"
#include <NFS4/PS1/CarLoader.h>
#include "OpponentRoster.h"
#include "RacerManager.h"
#include "PcTrackId.h"

#include <fstream>
#include <json/json.hpp>

#include "../Loaders/CarLoader.h"
#include "../Loaders/DiscImport.h"
#include "Agents/RacerAgent.h"
#include "NFS4/AIRaceAssets.h"
#include "OpponentRoster.h"
#include "../Audio/NFS3/PursuitSpeech.h"
#include "StartingGrid.h"
#include "RespawnSpot.h"
#include <random>
#include <span>
#include <map>
#include <optional>
#include <filesystem>
#include <cctype>
#include "../Physics/NFS4/NFS4CarpAdapter.h"
#include "../Physics/NFS3/NFS3CarpAdapter.h"
#include "../Physics/NFS3/NFS3Simulation.h"
#include "../Physics/NFS4/NFS4PlayStationTrack.h"
#include "Agents/RoadManners.h"

using json = nlohmann::json;

namespace OpenNFS {
    RacerManager::RacerManager(std::shared_ptr<PlayerAgent> const &playerAgent, PhysicsManager &physicsManager,
                               std::shared_ptr<Track> const &track, Replay::Header const *replay)
        : m_physicsManager(physicsManager), m_currentTrack(track) {
        this->_LoadRacerData(RACER_NAME_PATH);
        this->_InitialisePlayerVehicle(playerAgent, physicsManager);
        if (replay) this->_SpawnCast(physicsManager, *replay);
        else {
            this->_SpawnRacers(physicsManager);
            this->_PlaceStartingGrid();
            competitors = racers.size();
        }
        if (!replay && Config::get().race.hotPursuit && playerAgent->vehicle->OriginalPhysics()) this->_SpawnPolice(physicsManager);
        if (!replay && Config::get().race.traffic && playerAgent->vehicle->OriginalPhysics()) this->_SpawnTraffic(physicsManager);
        if (playerAgent->vehicle->OriginalPhysics()) {
            physicsManager.SetControlTick([this] {
                if (!m_simulationEnabled) return;
                for (std::size_t index = 0; index < racers.size(); ++index)
                    if (auto const &racer = racers[index]; racer->Type() == AgentType::AI && (racer->vehicle->GetNFS3Simulation() || racer->vehicle->ownDriver)) {
                        auto &driver = static_cast<RacerAgent &>(*racer);
                        driver.traffic.clear();
                        for (auto const &other : racers) {
                            if (other == racer) continue;
                            auto &car = *other->vehicle;
                            auto const &pos = car.GetVehicleRigidBody()->getWorldTransform().getOrigin();
                            driver.traffic.push_back({{pos.x(), pos.y(), pos.z()}, car.GetSpeedKmHour() / 3.6f, car.GetWorldVelocity(), other->RoadRow(),
                                                      other->civilian ? std::max(.8f, car.assetData.metadata.nfs3ModelHalfSize.x) : 0.f});
                        }
                        driver.Simulate();
                        if (m_nfs4Race && driver.racingAI) m_nfs4Race->StandAside(index, !driver.LeftToRacingAI());
                    }
            });
        }
        if (playerAgent->vehicle->GetNFS4Simulation()) {
            m_nfs4Rules = std::make_unique<NFS4::RaceRules>(2);
            auto const *collision = track->Assets().nfs4Collision.get();
            auto const *disc = track->Assets().ps1HighStakesRoad.get();
            auto const &roads = *physicsManager.GetNFS4RoadScene();
            std::string const place = disc ? PS1Stakes::PcPlace(track->Assets().name) : track->Assets().name;
            auto const profile = [&](bool reversed) {
                if (!disc) return NFS4::RaceProfileFromTrack(reversed ? collision->reverseSpeed : collision->forwardSpeed, roads, reversed);
                LibOpenNFS::NFS4::SpeedFile speeds;
                auto const file = std::filesystem::path(RESOURCE_PATH) / "NFS_4/data/tracks" / place / (reversed ? "spdra.bin" : "spdfa.bin");
                // One or two tracks have a row more on one of the discs.
                for (std::size_t const rows : {roads.rows.size(), roads.rows.size() - 1, roads.rows.size() + 1})
                    if (LibOpenNFS::NFS4::LoadSpeedFile(file, rows, speeds)) break;
                if (!reversed) LOG(INFO) << "Rivals follow the disc's racing line at " << (speeds.packedSpeeds.empty() ? "speeds from its bends" : "the PC game's speeds");
                return NFS4::RaceProfileFromPS1(*disc, roads, speeds, reversed);
            };
            // Reproducible startup state from the original image's separate AI
            // generator (0x005b2c44/48); race seed selection remains external.
            constexpr NFS4::AILaunchRandom initialLaunchRandom{0xf874af01u,1};
            m_nfs4Race = std::make_unique<NFS4::AIRaceSimulation>(
                profile(false),profile(true),initialLaunchRandom);
            int const trackIndex = NFS4::OriginalTrackIndex(place);
            for (std::size_t index=0; index<racers.size(); ++index) {
                auto &car = *racers[index]->vehicle;
                auto *simulation = car.GetNFS4Simulation();
                if (!simulation) throw std::logic_error("NFS4 race contains an incompatible vehicle");
                bool const player = racers[index] == playerAgent;
                simulation->parameters.road.playerVehicle = player;
                simulation->parameters.road.playerHandling = car.ownDriver;
                bool const racing = replay || index < competitors; // patrols and traffic are no part of the ranking
                if (racing) m_nfs4Rules->Register(*simulation);
                NFS4::AIRaceDecisionParameters policy;
                policy.lane.track = trackIndex;
                policy.fieldSize = policy.racerCount = int(racing ? std::min(competitors, racers.size()) : racers.size());
                // The original's three grades of driver: 0.91, 0.95 and 1.05 of the track's own speed record.
                float const grade = Config::get().race.aiSkill;
                policy.speed.driver.skill = grade < .475f ? 0 : grade < .825f ? 1 : 2;
                // Rivals in a pursuit race with the original's AI too, and with our driver when the police have them.
                bool const rival = car.ownDriver && !replay && racing && !player;
                m_nfs4Race->Register(*simulation,player || (car.ownDriver && !rival) ? std::nullopt :
                    std::optional{NFS4::AIControllerFromCarp(car.assetData.physicsData)},policy);
                if (rival) {
                    static_cast<RacerAgent &>(*racers[index]).racingAI = true;
                    m_nfs4Race->StandAside(index, true);
                }
            }
            auto callbacks = m_nfs4Race->Callbacks();
            callbacks.statistics = [this](auto const &road, auto const &context) { m_nfs4Rules->RecordStatistics(road, context); };
            callbacks.finishTick = [this](auto const &context) {
                m_nfs4Rules->FinishTick(context);
                for (unsigned i = 0; i < competitors; ++i)
                    m_nfs4Race->Driver(i).decision.position = m_nfs4Rules->Standing(i).position;
            };
            physicsManager.SetNFS4RaceCallbacks(std::move(callbacks));
        }
    }

    RacerManager::~RacerManager() {
        m_physicsManager.SetControlTick({});
        m_physicsManager.SetNFS4RaceCallbacks({});
    }

    void RacerManager::Simulate(bool enabled, float seconds) {
        m_simulationEnabled = enabled;
        if (!enabled) return;
        for (auto &racer : racers) {
            if (racer->Type() == AgentType::AI && (racer->vehicle->GetNFS3Simulation() || racer->vehicle->ownDriver)) continue;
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
        auto const &setup = Config::get().race;
        // A police player needs someone to stop: 0 opponents means the usual three.
        unsigned const wanted = setup.OnPoliceDuty() && !setup.nRacers ? 3 : setup.nRacers;
        unsigned const rivals = setup.hotPursuit ? std::min<unsigned>(wanted, 3) : wanted;
        if (rivals == 0)
            return;

        // Fallback to default racer data if loading failed
        if (m_racerData.empty()) {
            LOG(WARNING) << "No racer data loaded, using default racer";
            m_racerData.push_back({"Unknown Racer", ""});
        }

        auto const &player = racers.front()->vehicle;
        auto const catalog = LoadOpponentCatalog(player->assetData.tag);
        auto const roster = (Config::get().race.hotPursuit ? SelectPursuitRoster : SelectOpponentRoster)(catalog, player->assetData.id, Config::get().race.opponents, rivals);
        std::map<std::string, std::shared_ptr<Car>> templates;
        templates[player->assetData.id] = player;
        std::vector<std::string> paints;
        auto const paintOf = [](glm::vec4 const &c) { return NFS3::PaintCode(c.r, c.g, c.b); };
        paints.push_back(paintOf(player->vehicleState.colour));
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
            // In a pursuit the police call racers by colour, so no two share one if the cars' paints allow.
            if (auto const &colours = racerVehicle->assetData.metadata.colours; Config::get().race.hotPursuit && !colours.empty()) {
                std::size_t const start = Config::get().race.opponents.seed * 7 + racerIdx * 3;
                for (std::size_t i = 0; i < colours.size(); ++i) {
                    auto const &colour = colours[(start + i) % colours.size()];
                    if (std::ranges::find(paints, paintOf(colour.colour)) != paints.end()) continue;
                    racer->vehicle->SetColour(colour);
                    break;
                }
                paints.push_back(paintOf(racer->vehicle->vehicleState.colour));
            }
            racer->vehicle->ownDriver = Config::get().race.hotPursuit; // High Stakes' racing AI knows nothing of tickets
            physicsManager.RegisterVehicle(racer->vehicle);
            racers.emplace_back(racer);
        }
    }

    // The cars of a saved replay: the same ones, in the same order and paint. They are shown, never driven.
    void RacerManager::_SpawnCast(PhysicsManager &physicsManager, Replay::Header const &replay) {
        std::map<std::pair<int, std::string>, std::shared_ptr<Car>> models;
        auto const paint = [](Car &car, Replay::CastMember const &member) {
            auto const &c = member.colour, &s = member.secondary;
            car.vehicleState.colour = {c[0], c[1], c[2], c[3]};
            car.vehicleState.colourSecondary = {s[0], s[1], s[2], s[3]};
        };
        racers.front()->name = replay.cast.front().name;
        competitors = replay.competitors;
        for (std::size_t i = 1; i < replay.cast.size(); ++i) {
            auto const &member = replay.cast[i];
            auto &model = models[{member.game, member.car}];
            if (!model) model = CarLoader::LoadCar(NFSVersion(member.game), member.car);
            auto agent = std::make_shared<RacerAgent>(RacerData{member.name, member.car}, model, m_currentTrack, std::uint32_t(i));
            agent->vehicle->ownDriver = true;
            physicsManager.RegisterVehicle(agent->vehicle);
            bool const everyday = i >= replay.cast.size() - replay.traffic;
            if (everyday) { agent->civilian = true; ++trafficCars; }
            else if (i >= competitors) agent->MakePolice();
            racers.push_back(agent);
        }
        _PlaceStartingGrid();
        for (std::size_t i = 0; i < racers.size(); ++i) paint(*racers[i]->vehicle, replay.cast[i]);
    }

    void RacerManager::_SpawnPolice(PhysicsManager &physicsManager) {
        // Patrol paths below always refer to the PC carmodel tree, even
        // when the player and opponents use PS1 GEO models.
        auto const catalog = LoadOpponentCatalog(NFSVersion::NFS_3);
        bool const highStakes = m_currentTrack->Assets().nfsVersion == NFSVersion::NFS_4;
        bool const stakesDisc = m_currentTrack->Assets().nfsVersion == NFSVersion::NFS_4_PS1;
        // Regional patrol cars of the original game: Crown Victoria (Hometown / Country Woods / Empire),
        // Eagle Talon (Redrock / Lost Canyons), Falcon EL (Atlantica / Aquatica), Land Rover Discovery
        // (Rocky Pass / Summit); the black-and-white Diablo and Corvette back them up. They are the
        // original traffic/pursuit/0000-0005. The modern patch replaces those with playable cars but keeps
        // the originals in PATCHFL2/BACKUP; copy them out to traffic/origpursuit once if so.
        namespace fs = std::filesystem;
        fs::path const nfs3 = fs::path(RESOURCE_PATH) / "NFS_3";
        fs::path const carmodel = nfs3 / "gamedata/carmodel";
        std::error_code ec;
        // Startup (DiscImport::RestoreOriginalPolice) copies the patch's backed-up originals here; run it again in
        // case the files arrived after launch.
        OpenNFS::DiscImport::RestoreOriginalPolice(RESOURCE_PATH, fs::path(RESOURCE_PATH) / ".." / "discs");
        auto const &track = m_currentTrack->Assets();
        int const index = NFS3::ResolvePcTrack(track.tag, track.name);
        auto const &region = NFS3::RegionOrDefault(index);
        int const family = int(region.patrol);
        // Partial backups are valid. A missing backup interceptor must not disable the regional car.
        auto model = [&](unsigned slot) {
            auto const suffix = "000" + std::to_string(slot);
            auto const original = "traffic/origpursuit/" + suffix;
            if (fs::is_regular_file(carmodel / original / "car.viv", ec)) return original;
            LOG(WARNING) << "Missing original patrol " << (carmodel / original / "car.viv").string()
                         << ", checking installed slot " << suffix;
            return "traffic/pursuit/" + suffix;
        };
        auto const regional = highStakes ? HighStakes::PatrolCars(track.name)[0] : stakesDisc ? PS1Stakes::PatrolCars(track.name)[0] : model(region.patrol);
        LOG(INFO) << "Hot Pursuit: " << track.tag << " (" << track.name << ") -> "
                  << (index < 0 ? "unknown, default " : "") << std::string(region.tag)
                  << " -> " << regional << " -> disp0" << region.radio << ".bnk";
        std::vector<std::string> models{regional, regional, regional, model(1), regional, regional, regional, model(5)};
        // The PS1 tracks get the PS1 game's own patrol cars. It has seven: no Falcon, but a Chevrolet sheriff and a
        // Lamborghini LM002. Which ran where is not decoded; they stand in where the PC game has its Falcon.
        fs::path const disc = fs::path(RESOURCE_PATH) / "NFS_3_PS1";
        std::vector<std::string> discModels;
        if (track.nfsVersion == NFSVersion::NFS_3_PS1) {
            std::string const own = std::array{"zcrow", "", "ztaln", index == 2 ? "zchev" : "zlam", "zlrov"}[std::min(region.patrol, 4u)];
            discModels = {own, own, own, "zcop2", own, own, own, "zcop1"};
        }
        // So do High Stakes' tracks: its own four patrol cars and pursuit models.
        if (highStakes) discModels = HighStakes::PatrolCars(track.name);
        if (stakesDisc) discModels = PS1Stakes::PatrolCars(track.name);
        auto const ownVersion = highStakes ? NFSVersion::NFS_4 : stakesDisc ? NFSVersion::NFS_4_PS1 : NFSVersion::NFS_3_PS1;
        auto const ownFile = [&](std::string const &id) {
            return highStakes ? fs::path(RESOURCE_PATH) / "NFS_4/data/cars" / id.substr(0, id.find('@')) / "car.viv"
                : stakesDisc ? LibOpenNFS::NFS4::PS1::CarArchive(fs::path(RESOURCE_PATH) / "NFS_4_PS1", id) : disc / (id + ".geo");
        };
        if (highStakes || stakesDisc) models.assign(8, model(region.patrol)); // NFS III's, should one of them not load
        bool const expert = Config::get().race.aiSkill >= .825f;
        policeScript = LoadPoliceScript(disc, track.name, index, expert);
        for (auto const &car : catalog)
            if (car->police) models.push_back(car->id); // fallbacks if the originals fail to load
        auto const &road = m_currentTrack->Assets().virtualRoad;
        if (road.size() < 50) return;
        // Patrols about every 900 m of lap (at least 4), alternating direction of travel. The original game's own
        // placement data is not decoded yet; this approximates its density.
        PatrolGrid placement(road);
        double const length = placement.distance.back();
        unsigned const kPatrols = std::clamp(unsigned(length / 900.0), 4u, 12u);
        // Plus three that dispatch prefers for roadblocks; in between they patrol like the rest.
        constexpr unsigned kRoadblockUnits = 3; // the plan uses only as many as fit the road without touching
        std::map<std::string, std::shared_ptr<Car>> patterns; // each model read once; agents make their own copies
        std::vector<unsigned> trapRows;
        for (unsigned i = 0; i < kPatrols + kRoadblockUnits; ++i) {
            bool const roadblock = i >= kPatrols;
            std::shared_ptr<Car> car;
            bool const stakesOnly = racers.front()->vehicle->physicsModel == PhysicsModel::NFS4_PC; // its physics takes its own cars
            for (std::size_t attempt = 0; attempt < (stakesOnly ? discModels.size() : models.size()) && !car; ++attempt) {
                auto const &wanted = stakesOnly ? discModels[(i + attempt) % 8] : discModels.empty() ? models[i % 8] : discModels[i % 8];
                bool const own = (stakesOnly || attempt == 0) && !discModels.empty() && fs::is_regular_file(ownFile(wanted), ec);
                if (stakesOnly && !own) continue;
                auto const &id = own ? wanted : attempt == 0 ? models[i % 8] : models[(8 + attempt - 1) % models.size()];
                try {
                    auto &loaded = patterns[id];
                    if (!loaded) loaded = CarLoader::LoadCar(own ? ownVersion : NFSVersion::NFS_3, id);
                    auto candidate = loaded;
                    auto const &size = candidate->assetData.metadata.nfs3ModelHalfSize;
                    auto const body = NFS3::PrepareBody(candidate->assetData.physicsData.mass, {size.x, size.y, size.z});
                    (void)NFS3::ParametersFromCarp(candidate->assetData.physicsData, NFS3::Transmission::Automatic, body.inverseYawInertia);
                    LOG(INFO) << "Patrol requested " << (discModels.empty() ? models[i % 8] : discModels[i % 8]) << ", loaded " << id;
                    car = candidate;
                } catch (std::exception const &error) {
                    LOG(WARNING) << "Police car " << id << " unusable: " << error.what();
                }
            }
            if (!car) return;
            auto cop = std::make_shared<RacerAgent>(RacerData{"Police", car->assetData.id}, car, m_currentTrack, uint32_t(racers.size()));
            bool const reverse = !roadblock && i % 2 == 1; // every other patrol drives against the race
            cop->vehicle->ownDriver = true;
            physicsManager.RegisterVehicle(cop->vehicle);
            // Interleave reserve units with patrols, as they also cruise between roadblocks.
            unsigned const slot = roadblock ? 2 * (i - kPatrols) + 1 : i + std::min(i, kRoadblockUnits);
            unsigned const row = placement.Pick(road, slot, kPatrols + kRoadblockUnits);
            auto const &point = road[row];
            glm::vec3 right{point.right.x, 0, point.right.z};
            right = glm::length(right) > .1f ? glm::normalize(right) : glm::vec3(1, 0, 0);
            // The same lane _Patrol drives (driving line, at most 3.5 m across, 2.5 m off the wall), so a cruiser
            // starts parallel to the road and clear of walls and medians. (Parking up to 7 m off the reference
            // line put Hometown cruisers onto Main Street's rail.)
            glm::vec3 const position = point.position + point.drivingLineOffset + point.respawn + right * KeepRight(m_currentTrack->Assets(), row, reverse);
            glm::vec3 const heading = reverse ? -point.forward : point.forward;
            glm::quat const orientation{glm::conjugate(glm::toQuat(glm::lookAt(position, position - heading, point.normal)))};
            cop->PlaceOnRoad(position, orientation, row);
            // Empire City: one started with its nose against a pillar, every race. Move such a car along to an open place.
            if (auto const *rows = cop->vehicle->RoadRows(); rows && rows->size() == road.size() &&
                !ClearForCar(*rows, row, position, heading, 20.f))
                if (auto const spot = FindRespawn(road, *rows, row, 0.f, {}, !reverse);
                    spot && placement.Clear(spot->row, spot->position)) {
                    auto const &there = road[spot->row];
                    glm::vec3 const way = reverse ? -there.forward : there.forward;
                    cop->PlaceOnRoad(spot->position, glm::quat{glm::conjugate(glm::toQuat(glm::lookAt(spot->position, spot->position - way, there.normal)))}, spot->row);
                    LOG(INFO) << "Patrol moved from row " << row << " to a clear start at row " << spot->row;
                }
            cop->MakePolice(reverse);
            if (roadblock) {
                cop->Retire(); // until the race starts
                ++roadblockUnits;
            }
            // Every third patrol waits in one of the original speed traps instead, the nearest to its share of the lap.
            if (auto const *rows = cop->vehicle->RoadRows();
                policeScript && !roadblock && i % 3 == 2 && !Config::get().race.OnPoliceDuty() && rows && rows->size() == road.size()) {
                PoliceScript::Trap const *best{};
                unsigned nearest = unsigned(road.size()) / (kPatrols + 1);
                for (auto const &trap : policeScript->traps) {
                    if (trap.row >= road.size() || !trap.direction || !placement.Clear(trap.row, trap.position)) continue; // side-on ones cannot pull out here yet
                    unsigned const apart = trap.row > row ? trap.row - row : row - trap.row;
                    if (apart >= nearest || glm::distance(trap.position, glm::vec3(road[trap.row].position)) > 26.f) continue;
                    if (std::ranges::any_of(trapRows, [&](unsigned other) { return std::max(other, trap.row) - std::min(other, trap.row) < 30; })) continue;
                    if (!ClearForCar(*rows, trap.row, trap.position, trap.facing, 12.f)) continue;
                    best = &trap;
                    nearest = apart;
                }
                if (best) {
                    glm::vec3 const spot = best->position + glm::vec3(0, .4f, 0), facing = glm::normalize(best->facing);
                    cop->PlaceOnRoad(spot, glm::quat{glm::conjugate(glm::toQuat(glm::lookAt(spot, spot - facing, road[best->row].normal)))}, best->row);
                    cop->MakePolice(best->direction < 0);
                    cop->Retire();
                    cop->trap = true;
                    trapRows.push_back(best->row);
                    LOG(INFO) << "Speed trap at road row " << best->row << (best->direction < 0 ? ", facing the race" : ", facing with the race");
                }
            }
            LOG(INFO) << (roadblock ? "Roadblock unit " : "Police patrol ") << i + 1 << ": " << car->assetData.id << " at road row " << row
                      << " (track " << m_currentTrack->Assets().name << ", region " << family << ")";
            racers.emplace_back(cop);
        }
    }

    // Everyday cars all round the lap, each in its own lane, half of them coming the other way. They stay on the road
    // for the whole race rather than appearing and vanishing near the player.
    void RacerManager::_SpawnTraffic(PhysicsManager &physicsManager) {
        auto const &road = m_currentTrack->Assets().virtualRoad;
        if (road.size() < 100) return;
        // NFS III's own: army truck, saloons, off-roaders, a box van, the school bus, a taxi. Which ones suit where:
        // the bus and taxis in towns, trucks and off-roaders in the hills.
        static constexpr int town[]{14, 1, 2, 13, 5, 16, 8, 11, 14, 10, 6, 9}, hills[]{3, 0, 6, 7, 15, 12, 16, 5, 1, 4, 11, 2};
        auto const &track = m_currentTrack->Assets();
        int const index = NFS3::ResolvePcTrack(track.tag, track.name); // Hometown, Atlantica, Aquatica and Empire City
        std::span<int const> const kinds = index == 0 || index == 2 || index == 6 || index == 8 ? std::span<int const>(town) : std::span<int const>(hills);
        double length = 0;
        for (std::size_t r = 0; r < road.size(); ++r) length += glm::distance(road[r].position, road[(r + 1) % road.size()].position);
        unsigned const count = std::clamp(unsigned(length / (Config::get().race.traffic > 1 ? 450. : 900.)), 4u, 18u);
        auto const *fixed = std::getenv("ONFS_TRAFFIC_SEED"); // for measurements
        std::mt19937 random{fixed ? unsigned(std::atoi(fixed)) : std::random_device{}()};
        std::size_t const offset = random();
        // PS1 tracks have the PS1 game's own everyday cars.
        static constexpr std::string_view discTown[]{"ztaxi", "zbmw5", "zcbus", "zvolw", "zton1", "zmerc", "zvan", "zquat", "ztaxi", "zmiat", "zton2", "ztbus", "zford", "zsbus"};
        static constexpr std::string_view discHills[]{"zjeep", "zarmy", "zpkup", "zland", "zcuda", "zcomc", "zvolw", "zton2", "zquat", "zsate", "zvan", "zford", "zsbus", "zbmw5"};
        bool const ps1 = track.nfsVersion == NFSVersion::NFS_3_PS1 && std::filesystem::is_regular_file(std::filesystem::path(RESOURCE_PATH) / "NFS_3_PS1/ztaxi.geo");
        std::span<std::string_view const> const discKinds = kinds.data() == town ? std::span<std::string_view const>(discTown) : std::span<std::string_view const>(discHills);
        // High Stakes tracks too.
        bool const highStakes = track.nfsVersion == NFSVersion::NFS_4;
        bool const stakesDisc = track.nfsVersion == NFSVersion::NFS_4_PS1 && OnStakesDisc("taxi");
        auto const stakesKinds = stakesDisc ? PS1Stakes::TrafficCars(track.name) : HighStakes::TrafficCars(track.name);
        std::size_t const choices = highStakes || stakesDisc ? stakesKinds.size() : ps1 ? discKinds.size() : kinds.size();
        auto const version = highStakes ? NFSVersion::NFS_4 : stakesDisc ? NFSVersion::NFS_4_PS1 : ps1 ? NFSVersion::NFS_3_PS1 : NFSVersion::NFS_3;
        std::map<std::string, std::shared_ptr<Car>> models; // each kept as a pattern for the agents' own copies
        for (unsigned i = 0; i < count; ++i) {
            std::shared_ptr<Car> car;
            for (std::size_t attempt = 0; attempt < choices && !car; ++attempt) {
                std::string id;
                if (highStakes || stakesDisc) id = stakesKinds[(offset + i + attempt) % choices];
                else if (ps1) id = discKinds[(offset + i + attempt) % choices];
                else {
                    char number[16];
                    std::snprintf(number, sizeof number, "traffic/%04d", kinds[(offset + i + attempt) % choices]);
                    id = number;
                }
                auto &model = models[id];
                try {
                    if (!model) {
                        auto candidate = CarLoader::LoadCar(version, id);
                        auto const &size = candidate->assetData.metadata.nfs3ModelHalfSize;
                        auto const body = NFS3::PrepareBody(candidate->assetData.physicsData.mass, {size.x, size.y, size.z});
                        (void)NFS3::ParametersFromCarp(candidate->assetData.physicsData, NFS3::Transmission::Automatic, body.inverseYawInertia);
                        model = candidate;
                    }
                    car = model;
                } catch (std::exception const &error) { LOG(WARNING) << "Traffic car " << id << " unusable: " << error.what(); }
            }
            if (!car) return;
            // Spread evenly, clear of the grid and of every car already out.
            std::optional<unsigned> row;
            for (unsigned step = 0; step < road.size() / count && !row; step += 5) {
                unsigned const at = unsigned((road.size() * (i + .5)) / count + step) % unsigned(road.size());
                if (std::ranges::none_of(racers, [&](auto const &other) {
                        return glm::distance(other->vehicle->carBodyModel.position, glm::vec3(road[at].position)) < 120.f ||
                               glm::distance(glm::vec3(road[other->RoadRow() % road.size()].position), glm::vec3(road[at].position)) < 60.f; })) row = at;
            }
            if (!row) continue;
            bool const reverse = i % 2 == 1;
            auto agent = std::make_shared<RacerAgent>(RacerData{"Traffic", car->assetData.id}, car, m_currentTrack, uint32_t(racers.size()));
            if (auto const &colours = car->assetData.metadata.colours; !colours.empty()) agent->vehicle->SetColour(colours[random() % colours.size()]);
            agent->vehicle->ownDriver = true;
            physicsManager.RegisterVehicle(agent->vehicle);
            auto const &point = road[*row];
            glm::vec3 right{point.right.x, 0, point.right.z};
            right = glm::length(right) > .1f ? glm::normalize(right) : glm::vec3(1, 0, 0);
            glm::vec3 position = point.position + point.drivingLineOffset + point.respawn + right * KeepRight(m_currentTrack->Assets(), *row, reverse);
            glm::vec3 const heading = reverse ? -point.forward : point.forward;
            unsigned at = *row;
            // A pillar or island in that lane: the nearest clear place along the road.
            if (auto const *rows = agent->vehicle->RoadRows(); rows && rows->size() == road.size() &&
                !ClearForCar(*rows, at, position, heading, 15.f))
                if (auto const spot = FindRespawn(road, *rows, at, 5.f, {}, !reverse)) { position = spot->position; at = spot->row; }
            agent->PlaceOnRoad(position, glm::quat{glm::conjugate(glm::toQuat(glm::lookAt(position, position - heading, point.normal)))}, at);
            agent->MakeTraffic(reverse, (55.f + float(random() % 26)) / 3.6f);
            racers.emplace_back(agent);
            ++trafficCars;
        }
        LOG(INFO) << "Traffic: " << trafficCars << " cars over " << int(length) << " m";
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
        bool const duty = Config::get().race.OnPoliceDuty() && racers.size() > 1 && racers.front()->vehicle->OriginalPhysics();
        if (duty) {
            _PlaceOnDuty();
            gridView = grid[racers.size() - 1].position;
        }
        for (size_t index = duty; index < racers.size(); ++index) {
            // Keep roster/rule indices stable: player is index zero, last on grid.
            auto const &slot = grid[index == 0 ? racers.size() - 1 : index - 1];
            racers[index]->PlaceOnRoad(slot.position, slot.orientation, slot.roadRow);
            if (auto *simulation = racers[index]->vehicle->GetNFS4Simulation()) {
                // The initial crossing starts lap one; it must not complete a lap.
                simulation->state.raceProgress.reverseCrossings = 1;
            }
        }
    }

    // A police player waits on the shoulder some 350 m past the line, facing the way the race will come through.
    void RacerManager::_PlaceOnDuty() {
        auto const &road = m_currentTrack->Assets().virtualRoad;
        auto const &cover = m_currentTrack->Assets().environmentRoad;
        std::size_t row = 0;
        auto covered = [&](std::size_t r) { return r < cover.size() && (cover[r].leftCovered || cover[r].rightCovered); };
        for (float travelled = 0; row + 1 < road.size() / 2 && (travelled < 350.f || covered(row) || covered(row + 1)); ++row)
            travelled += glm::distance(road[row].position, road[row + 1].position);
        auto const &point = road[row];
        glm::vec3 right{point.right.x, 0, point.right.z};
        right = glm::length(right) > .1f ? glm::normalize(right) : glm::vec3(1, 0, 0);
        float const lane = std::max(0.f, std::min(glm::length(point.rightWall) - 2.5f, 6.f));
        glm::vec3 const position = point.position + point.drivingLineOffset + point.respawn + right * lane;
        glm::quat const orientation{glm::conjugate(glm::toQuat(glm::lookAt(position, position - point.forward, point.normal)))};
        racers.front()->PlaceOnRoad(position, orientation, unsigned(row));
        LOG(INFO) << "Police duty: waiting at road row " << row;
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
