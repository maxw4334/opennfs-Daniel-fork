#include "../Audio/NFS4/RegionalSpeech.h"
#include <random>
#include <cstdio>
#include "../Physics/CollisionMasks.h"
#include <imgui.h>
#include <cfloat>
#include "RaceSession.h"
#include "../Physics/PhysicsCompatibility.h"
#include "HighStakesFiles.h"
#include "PS1StakesCars.h"
#include "../Preferences.h"
#include "../Util/FrameTrace.h"
#include "RoadblockPlan.h"
#include "../Camera/RoadCamera.h"
#include "PursuitSight.h"
#include "../Physics/NFS3/NFS3Simulation.h"
#include <Shared/HRZ/TrackSky.h>
#include <Shared/ParticleAssets.h>
#include <limits>

namespace OpenNFS {
    RaceSession::RaceSession(std::shared_ptr<GLFWwindow> const &window, std::shared_ptr<Logger> const &onfsLogger,
                             std::vector<NfsAssetList> const &installedNFS, std::shared_ptr<Track> const &currentTrack,
                             std::shared_ptr<Car> const &currentCar, AssetData &assetData, Replay::Header const *replay)
        : m_loadedAssets(assetData), m_inputManager(window), m_track(currentTrack),
          m_playerAgent(std::make_shared<PlayerAgent>(m_inputManager, currentCar, currentTrack)),
          m_cameras(m_inputManager, *m_track), m_physicsManager(m_track),
          m_renderer(window, onfsLogger, installedNFS, m_track, m_physicsManager.debugDrawer),
          m_racerManager(m_playerAgent, m_physicsManager, m_track, replay) {
        m_fromFile = replay != nullptr;
        auto const &driven = *m_playerAgent->vehicle;
        RacePhysics() = PhysicsInUse(driven.physicsModel, driven.assetData.tag, m_track->Assets().nfsVersion);
        LOG(INFO) << "Physics in use: " << RacePhysics();
        m_orbitalManager.Configure(m_track->Assets().sky.get(), m_track->Assets().conditions.night, m_track->Assets().conditions.weather);
        bool const pcStart = m_track->Assets().nfsVersion == NFSVersion::NFS_3 || m_track->Assets().nfsVersion == NFSVersion::NFS_4;
        bool const stakesDisc = m_track->Assets().nfsVersion == NFSVersion::NFS_4_PS1;
        m_originalStart = pcStart || stakesDisc || m_track->Assets().nfsVersion == NFSVersion::NFS_3_PS1;
        if (m_originalStart) m_physicsManager.SetRaceStartTick(NFS3::kRaceStartTick);
        if (pcStart || stakesDisc) {
            try {
                auto const &assets = m_track->Assets();
                // The PlayStation tracks throw up the PC game's smoke and dirt.
                m_particles = VehicleParticles(LibOpenNFS::Shared::LoadVehicleParticles(
                    stakesDisc ? std::filesystem::path(RESOURCE_PATH) / "NFS_4/data" : std::filesystem::path(assets.basePath).parent_path().parent_path(),
                    stakesDisc ? NFSVersion::NFS_4 : assets.nfsVersion, assets.conditions.night));
            } catch (std::exception const &error) { LOG(WARNING) << "Vehicle particles unavailable: " << error.what(); }
        }
        if (m_track->Assets().conditions.night)
            for (auto const &racer : m_racerManager.racers) racer->vehicle->vehicleState.headlightsActive = true;
        m_audio = std::make_unique<RaceAudio>(m_track, m_playerAgent, m_racerManager, m_physicsManager);
        _BeginRecording();
        m_physicsManager.SetNFS4PostTick([this](NFS4::SimulationContext const &context) {
            auto const &camera = _GetActiveCamera();
            m_audio->UpdateEngineAudio(context, camera, m_cameras.Mode(), m_renderer.GetCameraTargetVehicleID());
            if (auto const *scene = m_physicsManager.GetNFS4RoadScene()) {
                m_skidMarkSystem.UpdateNFS4(context.tick, *scene, *m_track, m_racerManager.racers);
                m_particles.UpdateNFS4(context.tick, *scene, m_racerManager.racers);
            }
        });
        m_physicsManager.SetNFS3PostTick([this] {
            m_skidMarkSystem.UpdateNFS3(*m_track, m_racerManager.racers);
            m_particles.UpdateNFS3(m_racerManager.racers);
            m_audio->UpdatePlayerEngineAudio();
        });

    }

    RaceSession::~RaceSession() {
        m_audio->SetRecording(nullptr);
        m_inputManager.Feedback(0, 0, false);
        m_physicsManager.SetNFS4PostTick({});
        m_physicsManager.SetNFS3PostTick({});
    }

    void RaceSession::_UpdateRaceField(float deltaTime) {
        auto const &road = m_track->Assets().virtualRoad;
        if (road.size() < 2)
            return;
        if (!m_fieldTiming) {
            m_roadDistances.push_back(0.);
            for (std::size_t i = 0; i < road.size(); ++i)
                m_roadDistances.push_back(m_roadDistances.back() + glm::distance(road[i].position, road[(i + 1) % road.size()].position));
            m_fieldTiming = std::make_unique<RaceFieldTiming>(m_roadDistances.back());
            m_circuitTiming = std::make_unique<CircuitTiming>(m_roadDistances.back(), 2);
        }
        m_fieldSeconds += std::max(0.f, deltaTime);
        std::vector<double> distances;
        std::vector<std::string> names;
        std::vector<std::array<float, 3>> colours;
        std::size_t const competitors = m_racerManager.competitors ? m_racerManager.competitors : m_racerManager.racers.size();
        for (std::size_t competitor = 0; competitor < competitors; ++competitor) {
            auto const &racer = m_racerManager.racers[competitor];
            auto const position = racer->vehicle->carBodyModel.position;
            float closest = std::numeric_limits<float>::max();
            double distance = 0.;
            // Use the controller's road neighbourhood so an overlapping section
            // (e.g. Aquatica) cannot move timing onto a different part of the lap.
            for (int neighbour = -4; neighbour <= 4; ++neighbour) {
                int row = (int(racer->RoadRow()) + neighbour) % int(road.size());
                if (row < 0) row += int(road.size());
                auto const i = std::size_t(row);
                auto const edge = road[(i + 1) % road.size()].position - road[i].position;
                float const lengthSquared = glm::dot(edge, edge);
                if (lengthSquared < .001f)
                    continue;
                float const fraction = std::clamp(glm::dot(position - road[i].position, edge) / lengthSquared, 0.f, 1.f);
                auto const offset = position - (road[i].position + edge * fraction);
                float const squared = glm::dot(offset, offset);
                if (squared < closest) {
                    closest = squared;
                    distance = m_roadDistances[i] + fraction * (m_roadDistances[i + 1] - m_roadDistances[i]);
                }
            }
            distances.push_back(distance);
            names.push_back(racer == m_playerAgent ? "PLAYER" : racer->name);
            auto const colour = racer->vehicle->vehicleState.colour;
            colours.push_back({colour.r, colour.g, colour.b});
        }
        m_fieldTiming->Update(m_fieldSeconds, distances, names, colours);
        m_circuitTiming->Update(m_fieldSeconds, distances);
        m_results.racers.clear();
        if (m_pursuit) {
            m_results.hotPursuit = true;
            m_results.tickets = m_pursuit->Tickets(0);
            m_results.arrested = m_pursuit->Arrested(0);
        }
        if (m_duty) {
            m_results.hotPursuit = m_results.onDuty = true;
            m_results.tickets = m_duty->PlayerTickets();
            m_results.arrests = m_duty->PlayerArrests();
        }
        for (unsigned index = 0; index < competitors; ++index) {
            auto const original = m_racerManager.Standing(index);
            m_results.racers.push_back({names[index], index == 0,
                original ? *original : m_circuitTiming->Standing(index),
                original ? m_racerManager.LapTicks(index) : m_circuitTiming->LapTicks(index)});
            if (m_pursuit) {
                m_results.racers.back().tickets = m_pursuit->Tickets(index);
                m_results.racers.back().arrested = m_pursuit->Arrested(index);
            } else if (m_duty && index) {
                m_results.racers.back().tickets = m_duty->TicketsOf(index - 1);
                m_results.racers.back().arrested = m_duty->Arrested(index - 1);
            }
        }
        _Announce();
        if (!m_finishing && !m_duty && !m_results.racers.empty() && m_results.racers.front().standing.finished) {
            m_finishing = true;
            m_playerAgent->FinishRace();
            m_cameras.BeginFinish();
            LOG(INFO) << "Player finished; playing track finish camera";
        }
    }


    void RaceSession::_Announce() {
        if (m_duty || m_results.racers.empty()) return; // the police car is not in the race
        auto const &own = m_results.racers.front();
        std::string const track = std::to_string(int(m_track->Assets().nfsVersion)) + ":" + m_track->Assets().name + (m_pursuit ? " (Hot Pursuit)" : "");
        try {
            if (!m_records) m_records = std::make_unique<TrackRecords>(Preferences::Records());
            if (own.lapTicks.size() > m_lapsAnnounced && !own.arrested) {
                m_lapsAnnounced = own.lapTicks.size();
                auto const lap = m_records->Of(track).lap;
                if (!own.standing.finished) m_audio->Announce(Announcer::AtLap(own.lapTicks, own.standing.lapCount, lap ? std::optional(lap->ticks) : std::nullopt));
            }
            if (own.standing.finished && !own.arrested && !m_placed) {
                m_placed = m_records->Add(track, m_playerAgent->vehicle->assetData.id, own.standing.elapsedTicks, own.standing.bestLapTicks.value_or(0));
                m_audio->Announce(Announcer::AtFinish(own.standing.position, own.standing.fieldSize, *m_placed));
                m_records->Save();
            }
        } catch (std::exception const &error) { LOG(WARNING) << "Track records: " << error.what(); }
        if (m_placed && m_records) {
            auto const table = m_records->Of(track);
            m_results.topTen = m_placed->rank;
            if (table.lap) m_results.lapRecordTicks = table.lap->ticks;
            if (!table.races.empty()) m_results.bestTimeTicks = table.races.front().ticks;
        }
    }

    void RaceSession::_LoadPoliceAudio() {
        // PlayStation High Stakes tracks are policed with the PC game's voices and officers for the same place.
        bool const stakesDisc = m_track->Assets().nfsVersion == NFSVersion::NFS_4_PS1;
        bool const highStakes = stakesDisc || m_track->Assets().nfsVersion == NFSVersion::NFS_4;
        std::string const place = stakesDisc ? PS1Stakes::PcPlace(m_track->Assets().name) : m_track->Assets().name;
        m_renderer.PrepareOfficer(_LocalOfficer(), highStakes);
        auto &racers = m_racerManager.racers;
        std::size_t const first = m_racerManager.competitors;
        try {
            LibOpenNFS::Shared::EaSoundBank bank(std::filesystem::path(RESOURCE_PATH) / "NFS_3/gamedata/audio/sfx/siren.bnk");
            std::vector<PcmSample> chirps;
            for (auto slot : {49,48}) chirps.push_back(PcmSample::FromBank(bank,slot));
            try {
                // The bang the original keeps for one special impact: a tyre bursting.
                LibOpenNFS::Shared::EaSoundBank const effects(std::filesystem::path(RESOURCE_PATH) / "NFS_3/gamedata/audio/sfx/gen.bnk");
                chirps.push_back(PcmSample::FromBank(effects, 18));
            } catch (std::exception const &error) { LOG(WARNING) << "Tyre burst sound unavailable: " << error.what(); }
            m_radarSound = std::make_unique<OneShotBank>(std::move(chirps));
            m_radarOutput = std::make_unique<AudioOutput>(*m_radarSound, OneShotBank::OutputRate);
        } catch (std::exception const &error) {
            LOG(WARNING) << "Radar detector sound unavailable: " << error.what();
            m_radarSound.reset();
        }
        try {
            m_siren = std::make_unique<SirenPlayback>();
            if (m_track->Assets().nfsVersion == NFSVersion::NFS_3 || m_track->Assets().nfsVersion == NFSVersion::NFS_3_PS1 || highStakes) {
                auto const colour=m_playerAgent->vehicle->vehicleState.colour;
                auto speechFolder = [](Car const &car) {
                    return HighStakesFiles(car);
                };
                auto const speech = stakesDisc ? std::filesystem::path(RESOURCE_PATH) / "NFS_4/data/audio/speech" : highStakes ?
                    std::filesystem::path(m_track->Assets().basePath).parent_path().parent_path() / "audio/speech" :
                    std::filesystem::path{};
                // The PlayStation disc has police of its own for the other places: French on Route Adonf, German on Landstrasse.
                std::filesystem::path local;
                auto language = highStakes ? NFS4::LocalRadio(place) : NFS4::RadioLanguage::None;
                if (language != NFS4::RadioLanguage::None) {
                    if (Config::get().audio.englishPolice) language = NFS4::RadioLanguage::English;
                    local = std::filesystem::path(RESOURCE_PATH) / "NFS_4_PS1" / (language == NFS4::RadioLanguage::French ? "zzzzzfre.viv"
                        : language == NFS4::RadioLanguage::German ? "zzzzzger.viv" : "zzzzzeng.viv");
                }
                m_siren->radio.Load(std::filesystem::path(RESOURCE_PATH)/"NFS_3/gamedata/audio", stakesDisc ? place : m_track->Assets().tag,
                                    m_playerAgent->vehicle->assetPath, NFS3::PaintCode(colour.r,colour.g,colour.b),
                                    place, speechFolder(*m_playerAgent->vehicle), speech, local);
                for (std::size_t i = 1; i < first; ++i) {
                    auto const &car = *racers[i]->vehicle;
                    auto const paint = car.vehicleState.colour;
                    m_siren->radio.LoadRival(unsigned(i - 1), std::filesystem::path(RESOURCE_PATH)/"NFS_3/gamedata/audio",
                                             car.assetPath, NFS3::PaintCode(paint.r, paint.g, paint.b), speechFolder(car));
                }
                if (m_siren->radio.UsesDiscRadio()) LOG(INFO) << "High Stakes police speech: " << place << " -> " << local.string();
                else if (highStakes) {
                    if (!local.empty()) LOG(WARNING) << "PlayStation police speech not used: " << m_siren->radio.DiscTrouble();
                    if (NFS4::BritishPolice(place) && !m_siren->radio.UsesBritishRadio())
                        LOG(WARNING) << "British dispatch/officer banks unavailable under " << speech.string();
                    LOG(INFO) << "High Stakes police speech: " << m_track->Assets().name << " (" << place << ")" << " -> "
                              << (m_siren->radio.UsesBritishRadio() ? "British" : "North American");
                    bool const loaded = NFS4::LoadWindowBank(speech, m_siren->radio.UsesBritishRadio(), [&](auto const &path) {
                        if (!m_siren->radio.LoadWindowSpeech(path)) return false;
                        LOG(INFO) << "High Stakes warning/arrest bank: " << path.string();
                        return true;
                    });
                    if (!loaded)
                        LOG(WARNING) << "High Stakes warning/arrest bank unavailable in " << speech.string();
                }
                if (!m_siren->radio.Ready()) LOG(WARNING) << "Incomplete PC police audio banks";
            }
            m_sirenOutput = std::make_unique<AudioOutput>(*m_siren, SirenPlayback::OutputRate);
        } catch (std::exception const &error) {
            LOG(WARNING) << "Siren unavailable: " << error.what();
            m_siren.reset();
        }
    }

    void RaceSession::_UpdatePursuit(float deltaTime) {
        auto &racers = m_racerManager.racers;
        std::size_t const first = m_racerManager.competitors;
        if (!first || first >= m_racerManager.PoliceEnd()) return;
        // Roadblock crews are police like the rest between roadblocks.
        std::size_t const patrolEnd = m_racerManager.PoliceEnd();
        if (m_duty || (!m_pursuit && Config::get().race.OnPoliceDuty() && first > 1)) {
            _UpdateDuty(deltaTime);
            return;
        }
        if (!m_pursuit) {
            m_pursuit = std::make_unique<PursuitDirector>(patrolEnd - first, first);
            _LoadPoliceAudio();
        }
        m_pursuitMessageSeconds = std::max(0.f, m_pursuitMessageSeconds - deltaTime);
        if (deltaTime <= 0.f) {
            if (m_siren) m_siren->Set(0, 0);
            return;
        }
        std::vector<PursuitDirector::Car> cars;
        for (std::size_t i = 0; i < first; ++i)
            cars.push_back({racers[i]->vehicle->carBodyModel.position, std::abs(racers[i]->vehicle->GetSpeedKmHour())});
        std::vector<glm::vec3> cops;
        std::vector<bool> busy;
        for (std::size_t i = first; i < patrolEnd; ++i) {
            cops.push_back(racers[i]->vehicle->carBodyModel.position);
            // A speed trap springs once somebody is close enough to be caught pulling out behind them.
            if (racers[i]->trap)
                for (std::size_t r = 0; r < cars.size() && racers[i]->trap; ++r)
                    if (glm::distance(cars[r].position, cops.back()) < std::clamp(cars[r].kmh / 3.6f * 1.6f, 45.f, 110.f)) {
                        racers[i]->trap = false;
                        LOG(INFO) << "Pursuit: speed trap " << i << " sprung by " << (r ? "a rival" : "the player") << " at " << int(cars[r].kmh) << " km/h";
                    }
            busy.push_back(_OnRoadblock(i) || racers[i]->trap);
        }
        bool const racing = !(m_originalStart && m_startSequence.Waiting()) && !m_finishing;
        auto const orders = m_pursuit->Update(racing ? deltaTime : 0.f, cars, cops, busy);
        // Radar detector: nearest police car, chasing or patrolling, within 600 m.
        {
            float nearest = 1e9f;
            for (auto const &cop : cops) nearest = std::min(nearest, glm::distance(cop, cars[0].position));
            float const level = racing ? std::clamp(1.f - nearest / 600.f, 0.f, 1.f) : 0.f;
            m_radarLevel += (level - m_radarLevel) * std::min(1.f, deltaTime * 6.f);
            if (level > 0.f) {
                float const interval = 1.2f - 1.08f * level;
                if ((m_radarTimer += deltaTime) >= interval) {
                    m_radarTimer = 0.f;
                    // AudioOutput applies the effects slider.
                    if (m_radarSound) _Chirp(nearest<150.f ? 1 : 0, .55f);
                }
            } else m_radarTimer = 0.f;
        }
        // Roles per chased racer: nearest cop first (aggressor), then blocker, then flankers.
        std::vector<int> role(patrolEnd - first, 0);
        for (std::size_t i = first; i < patrolEnd; ++i) {
            int const target = orders.target[i - first];
            if (target < 0) continue;
            float const mine = glm::distance(cops[i - first], cars[std::size_t(target)].position);
            int rank = 0;
            for (std::size_t j = first; j < patrolEnd; ++j)
                if (j != i && orders.target[j - first] == target &&
                    glm::distance(cops[j - first], cars[std::size_t(target)].position) < mine) ++rank;
            role[i - first] = rank;
        }
        m_policeTargets = orders.target;
        for (std::size_t r = 1; r < first; ++r) std::static_pointer_cast<RacerAgent>(racers[r])->Hunted(racing && m_pursuit->Chased(r));
        m_nearestChaser = -1;
        for (std::size_t i = 0; i < orders.target.size(); ++i)
            if (orders.target[i] == 0 && role[i] == 0) m_nearestChaser = int(i);
        for (std::size_t i = first; i < patrolEnd; ++i) {
            if (busy[i - first]) continue; // _UpdateRoadblock drives these
            auto cop = std::static_pointer_cast<RacerAgent>(racers[i]);
            cop->Unretire();
            cop->trap = false;
            int const target = orders.target[i - first];
            if (racing && target >= 0) {
                auto const &chased = *racers[std::size_t(target)]->vehicle;
                auto const v = chased.GetWorldVelocity();
                cop->SetChase(chased.carBodyModel.position, v, role[i - first]);
            } else cop->SetChase(std::nullopt);
            cop->GiveWay(racing && m_pursuit->LetGo() ? std::optional(cars.front().position) : std::nullopt);
            bool const writing = racing && target < 0 && orders.writing[i - first];
            cop->HoldStop(writing);
            cop->vehicle->vehicleState.emergencyLights = racing && (target >= 0 || writing);
        }
        for (auto const index : orders.arrested)
            if (index > 0) std::static_pointer_cast<RacerAgent>(racers[index])->Retire();
        if (orders.message) {
            m_pursuitMessage = *orders.message;
            m_pursuitMessageSeconds = 4.f;
            LOG(INFO) << "Pursuit: " << m_pursuitMessage;
        }
        if (m_siren) {
            float pan = 0.f;
            if (orders.sirenVolume > 0) {
                auto const &camera = _GetActiveCamera();
                glm::vec3 const right{camera.viewMatrix[0][0], camera.viewMatrix[1][0], camera.viewMatrix[2][0]};
                auto const offset = racers[first + orders.sirenCop]->vehicle->carBodyModel.position - camera.position;
                float const distance = glm::length(offset);
                if (distance > .001f) pan = glm::dot(offset, right) / distance;
            }
            if (racing) {
                int nearest = -1;
                float range = std::numeric_limits<float>::max();
                unsigned pursuing = 0, visible = 0;
                auto eye=[](glm::vec3 p) { return btVector3(p.x,p.y+1.1f,p.z); };
                auto const playerEye=eye(cars.front().position);
                for (std::size_t i=0; i<orders.target.size(); ++i) {
                    if (orders.target[i]!=0) continue;
                    ++pursuing;
                    float d = glm::distance(cops[i],cars.front().position);
                    if (d>NFS3::PoliceRadio::SightRange || i>=32) continue;
                    glm::vec3 const height{0,1.1f,0};
                    if (!ClearRoadSight(m_track->Assets().virtualRoad,racers[first+i]->RoadRow(),
                                        m_playerAgent->RoadRow(),cops[i]+height,cars.front().position+height)) continue;
                    auto const from=eye(cops[i]);
                    btCollisionWorld::ClosestRayResultCallback sight(from,playerEye);
                    sight.m_collisionFilterGroup=COL_RAY;
                    sight.m_collisionFilterMask=COL_TRACK;
                    m_physicsManager.GetDynamicsWorld()->rayTest(from,playerEye,sight);
                    if (sight.hasHit()) continue;
                    visible|=1u<<i;
                    if (d<range) { nearest=int(i); range=d; }
                }
                m_siren->radio.Update(deltaTime,nearest,range,cars.front().kmh,
                                      m_pursuit->Tickets(),m_pursuit->Arrested(),pursuing,
                                      m_playerAgent->vehicle->PeakImpact()>7.f, false, visible,
                                      m_playerAgent->RoadRow());
                for (std::size_t r = 1; r < first; ++r) {
                    int unit = -1;
                    float closest = std::numeric_limits<float>::max();
                    for (std::size_t i = 0; i < orders.target.size(); ++i)
                        if (orders.target[i] == int(r))
                            if (float const d = glm::distance(cops[i], cars[r].position); d < closest) { closest = d; unit = int(i); }
                    bool const caught = std::ranges::find(orders.arrested, r) != orders.arrested.end();
                    if (m_siren->radio.Rival(deltaTime, unsigned(r - 1), unit, caught, cars[r].kmh, racers[r]->RoadRow()))
                        LOG(INFO) << "Radio: unit " << unit << " on rival " << r << " (" << racers[r]->vehicle->assetPath << ")";
                }
            }
            m_siren->Set(orders.sirenVolume, pan); // AudioOutput applies effects volume.
        }
        _UpdateRoadblock(racing ? deltaTime : 0.f);
        _UpdateSpikeStrip(racing ? deltaTime : 0.f);
        if (m_pursuit->Arrested(0) && !m_finishing) {
            m_finishing = true;
            m_playerAgent->FinishRace();
            m_cameras.BeginFinish(false, 6.5);
        }
        for (std::size_t r = 0; r < first; ++r) _UpdateStop(r, m_pursuit->Stopped(r) && (racing || r > 0), m_pursuit->Arrested(r), deltaTime);
        _ShowOfficers();
    }


    unsigned RaceSession::FirstSupport() {
        // ONFS_SUPPORT_FIRST=0..3 fixes it for tools: roadblock or spike strip, open on one side or the other.
        if (auto const *fixed = std::getenv("ONFS_SUPPORT_FIRST")) return unsigned(std::atoi(fixed));
        return std::random_device{}() % 4;
    }

    bool RaceSession::_OnRoadblock(std::size_t racer) const {
        return (m_roadblockRow || m_roadblockChase > 0.f) && std::ranges::find(m_roadblockUnits, racer) != m_roadblockUnits.end();
    }

    void RaceSession::_UpdateRoadblock(float deltaTime) {
        auto &racers = m_racerManager.racers;
        std::size_t const available = m_racerManager.roadblockUnits;
        auto const &road = m_track->Assets().virtualRoad;
        if (!available || deltaTime <= 0.f || road.size() < 50 || m_roadDistances.size() != road.size() + 1) return;
        std::size_t const n = road.size();
        unsigned const playerRow = racers[m_quarry]->RoadRow() % unsigned(n); // of whoever it is for
        auto unit = [&](std::size_t racer) -> RacerAgent & { return static_cast<RacerAgent &>(*racers[racer]); };
        // Units released from a roadblock without a chase (or after one) cruise on as ordinary patrols, so no
        // dark car is left parked across the road.
        auto release = [&] {
            for (auto const k : m_roadblockUnits) {
                unit(k).SetChase(std::nullopt);
                unit(k).Unretire();
                unit(k).vehicle->vehicleState.emergencyLights = false;
            }
        };
        auto const &player = *racers[m_quarry]->vehicle;
        float const rest = m_duty ? 10.f : PursuitSupport::Rest;
        auto *radio = m_siren && m_siren->radio.Ready() ? &m_siren->radio : nullptr;
        bool const strip = m_support.Current() == PursuitSupport::Kind::SpikeStrip;
        // A breached roadblock breaks formation: every unit turns out and chases the player for a while.
        if (m_roadblockChase > 0.f) {
            m_roadblockChase -= deltaTime;
            auto const v = player.GetWorldVelocity();
            if (m_roadblockChase > 0.f) {
                int role = 2;
                for (auto const k : m_roadblockUnits) {
                    unit(k).Unretire();
                    unit(k).SetChase(player.carBodyModel.position, v, role++);
                    unit(k).vehicle->vehicleState.emergencyLights = true;
                }
            } else release();
        }
        // On duty nobody asks unless the player does.
        m_chasedSeconds = m_duty ? 1.f : m_pursuit->Chased(0) ? m_chasedSeconds + deltaTime : 0.f;
        if (m_roadblockRow) {
            unsigned const ahead = (*m_roadblockRow + unsigned(n) - playerRow) % unsigned(n);
            m_roadblockSeconds += deltaTime;
            // Warn when it comes into view (~350 m), not when dispatch places it.
            double const metresAhead = ahead < n / 2 ? m_roadDistances[(playerRow + ahead) % n] - m_roadDistances[playerRow] : 0.0;
            if (!m_duty && !m_roadblockWarned && ahead < n / 2 && (metresAhead < 0 ? metresAhead + m_roadDistances.back() : metresAhead) < 350.0) {
                m_roadblockWarned = true;
                m_pursuitMessage = strip ? (m_strip && m_strip->from + m_strip->to > 0.f ? "Spike strip ahead! Keep left" : "Spike strip ahead! Keep right")
                                         : "Roadblock ahead!";
                m_pursuitMessageSeconds = 3.f;
            }
            bool const passed = ahead > n / 2 && ahead < n - 1;
            bool rammed = false;
            if (!strip)
                for (auto const k : m_roadblockUnits)
                    rammed |= glm::distance(unit(k).vehicle->carBodyModel.position, player.carBodyModel.position) < 7.f;
            if ((passed && n - ahead < 80) || rammed) {
                // Through it (or into it): the whole roadblock gives chase, whether or not a patrol was on the player.
                m_roadblockChase = 25.f;
                m_roadblockRow.reset();
                m_support.Finish(rest);
                if (radio && !strip) radio->SupportFailed(false, int(m_roadblockUnits.front()));
                if (m_duty) {
                    m_pursuitMessage = racers[m_quarry]->name + (strip ? " is past the spikes" : rammed ? " hit the roadblock" : " ran the roadblock");
                    m_pursuitMessageSeconds = 3.f;
                }
                LOG(INFO) << "Pursuit: " << (strip ? "spike strip" : "roadblock") << (rammed ? " rammed" : " passed") << "; units give chase";
                return;
            }
            // It stands for a minute, whether or not the officers behind keep up.
            if (passed || m_roadblockSeconds > 60.f) {
                release();
                m_roadblockRow.reset();
                m_strip.reset();
                m_support.Finish(rest);
            }
            return;
        }
        if (m_roadblockChase > 0.f) return;
        // Spikes act through the original physics; without it officers only ask for roadblocks.
        auto const step = m_support.Update(deltaTime, m_chasedSeconds, m_nearestChaser >= 0, radio && !radio->Idle(),
                                           player.OriginalPhysics());
        bool const wantsStrip = step.kind == PursuitSupport::Kind::SpikeStrip;
        if (step.order == PursuitSupport::Order::Ask) {
            if (radio) radio->AskSupport(wantsStrip, m_nearestChaser);
            LOG(INFO) << "Pursuit: unit " << m_nearestChaser << " asks for a " << (wantsStrip ? "spike strip" : "roadblock");
            return;
        }
        if (step.order != PursuitSupport::Order::SetUp) return;
        // Units near the player stay in traffic: nobody should see a police car vanish.
        std::vector<std::size_t> units;
        std::vector<glm::vec2> sizes;
        // The crew cars first, then any patrol; never one that is on a racer.
        std::size_t const first = m_racerManager.competitors;
        for (std::size_t back = 0; back < m_racerManager.PoliceEnd() - first && units.size() < available; ++back) {
            std::size_t const k = m_racerManager.PoliceEnd() - 1 - back;
            if (k - first < m_policeTargets.size() && m_policeTargets[k - first] >= 0) continue;
            auto const at = racers[k]->vehicle->carBodyModel.position;
            if (glm::distance(at, player.carBodyModel.position) < 250.f ||
                glm::distance(at, m_playerAgent->vehicle->carBodyModel.position) < 250.f) continue;
            auto const half = racers[k]->vehicle->assetData.metadata.nfs3ModelHalfSize;
            units.push_back(k);
            sizes.push_back({half.x > .1f ? half.x : 1.f, half.z > .1f ? half.z : 2.4f});
        }
        // Somewhere 700-1100 m ahead, out of sight: open sky, straight, level, and clear of other cars.
        auto const &environment = m_track->Assets().environmentRoad;
        unsigned start = playerRow;
        for (double travelled = 0; travelled < 700.0; start = (start + 1) % unsigned(n)) travelled += m_roadDistances[start + 1] - m_roadDistances[start];
        auto const usable = [&](unsigned r) {
            for (int offset = -3; offset <= 3; ++offset) {
                unsigned const e = (r + unsigned(int(n) + offset)) % unsigned(n);
                if (e < environment.size() && (environment[e].leftCovered || environment[e].rightCovered)) return false;
            }
            for (std::size_t i = 0; i < racers.size(); ++i)
                if (std::ranges::find(units, i) == units.end())
                if (glm::distance(racers[i]->vehicle->carBodyModel.position, glm::vec3(road[r].position)) < (m_duty && i == 0 ? 150.f : 40.f)) return false;
            return true;
        };
        // Where the original game had its roadblocks, if there is such a place ahead; else the best stretch of road.
        std::optional<unsigned> row;
        if (auto const &script = m_racerManager.policeScript) {
            double nearest = 900.0;
            for (auto const &spot : script->roadblocks) {
                if (spot.row >= unsigned(n)) continue;
                double const lap = m_roadDistances[std::size_t(n)];
                double const ahead = std::fmod(m_roadDistances[spot.row] - m_roadDistances[start] + lap, lap);
                if (ahead < nearest && usable(spot.row) && LayRoadblock(road, spot.row, std::array{glm::vec2(1.f, 2.4f)}, step.openLeft)) { nearest = ahead; row = spot.row; }
            }
            if (row) LOG(INFO) << "Pursuit: original roadblock place at row " << *row;
        }
        if (!row) row = RoadblockRow(road, m_roadDistances, start, 400.0, usable);
        std::optional<RoadblockPlan> plan;
        std::optional<SpikeStrip> spikes;
        if (row && !units.empty()) {
            if (wantsStrip) {
                // One car stands behind the spikes, on the side they close.
                unsigned const behind = (*row + 2) % unsigned(n);
                spikes = LaySpikeStrip(road, *row, step.openLeft);
                plan = LayRoadblock(road, behind, std::span<glm::vec2 const>(sizes).first(1), step.openLeft);
                if (!spikes || (plan && plan->opening < spikes->opening - .5f)) plan.reset();
            } else plan = LayRoadblock(road, *row, sizes, step.openLeft);
        }
        if (!plan) {
            m_support.NowhereToPlace(); // look again a little further on
            if (m_duty && !m_support.Asked()) {
                m_pursuitMessage = "No good spot for it here";
                m_pursuitMessageSeconds = 3.f;
            }
            return;
        }
        // Units that do not fit stay where they are; they are not squeezed in or stacked behind.
        units.resize(plan->cars.size());
        m_roadblockUnits = units;
        for (std::size_t k = 0; k < units.size(); ++k) {
            unit(units[k]).SetChase(std::nullopt);
            unit(units[k]).Retire(); // handbrake on until breached
            unit(units[k]).trap = false;
            unit(units[k]).PlaceOnRoad(plan->cars[k].position, plan->cars[k].orientation, plan->row);
            unit(units[k]).vehicle->vehicleState.emergencyLights = true;
        }
        m_strip = wantsStrip ? spikes : std::nullopt;
        m_stripBefore.clear();
        m_roadblockRow = row;
        m_roadblockSeconds = 0.f;
        m_roadblockWarned = false;
        m_support.Placed();
        if (m_duty) {
            m_pursuitMessage = wantsStrip ? "Spike strip deployed" : "Roadblock set";
            m_pursuitMessageSeconds = 3.f;
        }
        if (radio) radio->SupportReady(wantsStrip, !step.openLeft, int(units.front()));
        LOG(INFO) << "Pursuit: " << (wantsStrip ? "spike strip" : "roadblock") << " at road row " << *row << ", " << units.size() << " cars on "
                  << plan->width << " m of road, " << (wantsStrip ? spikes->opening : plan->opening) << " m open on the "
                  << (step.openLeft ? "left" : "right");
    }

    // Burst tyres for whoever drives over the spikes, rivals included; the police know where they are.
    void RaceSession::_UpdateSpikeStrip(float deltaTime) {
        auto &racers = m_racerManager.racers;
        std::size_t const field = std::min<std::size_t>(m_racerManager.competitors, racers.size());
        if (deltaTime <= 0.f || (!m_pursuit && !m_duty)) return;
        constexpr float Limping = 11.f;
        m_flat.resize(field);
        for (std::size_t i = 0; i < field; ++i) {
            if (m_flat[i].seconds <= 0.f) continue;
            m_flat[i].seconds -= deltaTime;
            if (_TicketsOf(i) != m_flat[i].tickets) m_flat[i].seconds = 0.f; // ticketed: on fresh tyres
            if (m_flat[i].seconds <= 0.f)
                racers[i]->vehicle->SetFlatTyres(false);
        }
        if (!m_strip) return;
        std::vector<glm::vec3> now;
        for (std::size_t i = 0; i < field; ++i) now.push_back(racers[i]->vehicle->carBodyModel.position);
        if (m_stripBefore.size() == field)
            for (std::size_t i = m_duty ? 1 : 0; i < field; ++i) {
                float const halfWidth = std::max(.6f, racers[i]->vehicle->assetData.metadata.nfs3ModelHalfSize.x);
                auto const pass = m_strip->Crossed(m_stripBefore[i], now[i], halfWidth);
                if (pass == SpikeStrip::Pass::None) continue;
                if (pass == SpikeStrip::Pass::Hit) {
                    racers[i]->vehicle->SetFlatTyres(true);
                    float const away = glm::distance(now[i], now[0]);
                    if (m_radarSound && away < 150.f) _Chirp(2, std::clamp(1.f - away / 150.f, 0.f, 1.f));
                    m_flat[i] = {Limping, _TicketsOf(i)};
                    m_pursuitMessage = m_duty ? racers[i]->name + " hit the spikes!" : i ? "A rival hit the spike strip" : "Your tyres are gone!";
                    m_pursuitMessageSeconds = 3.f;
                } else if (i == m_quarry && m_siren && m_siren->radio.Ready()) m_siren->radio.SupportFailed(true, m_nearestChaser);
                LOG(INFO) << "Pursuit: racer " << i << (pass == SpikeStrip::Pass::Hit ? " hit" : " missed") << " the spike strip";
            }
        m_stripBefore = std::move(now);
        // Rolled up once the player is well past it.
        if (!m_roadblockRow && glm::distance(m_strip->centre, racers[m_quarry]->vehicle->carBodyModel.position) > 200.f) m_strip.reset();
    }

    int RaceSession::_TicketsOf(std::size_t racer) const {
        if (m_duty) return racer ? m_duty->TicketsOf(racer - 1) + m_duty->Arrested(racer - 1) : 0;
        return m_pursuit ? m_pursuit->Tickets(racer) : 0;
    }

    namespace { constexpr int kPlayerUnit = 7; } // "Unit seventeen": not a patrol's number on most tracks

    void RaceSession::PressDuty(bool siren, int call) {
        if (!m_duty || m_finishing) return;
        if (siren) m_sirenOn = !m_sirenOn;
        if (call == 0) {
            if (m_duty->CallBackup(m_dutyRacers, m_dutyUnits, m_playerAgent->vehicle->carBodyModel.position)) {
                if (m_siren && m_siren->radio.Ready()) m_siren->radio.AskBackup(kPlayerUnit);
                m_pursuitMessage = "Backup on the way";
                LOG(INFO) << "Pursuit: backup called";
            } else m_pursuitMessage = "Backup is not available yet";
            m_pursuitMessageSeconds = 3.f;
        }
        if (call == 1) _CallSupport(PursuitSupport::Kind::Roadblock);
        if (call == 2) _CallSupport(PursuitSupport::Kind::SpikeStrip);
    }

    void RaceSession::_CallSupport(PursuitSupport::Kind kind) {
        bool const strip = kind == PursuitSupport::Kind::SpikeStrip;
        int const quarry = m_duty->Quarry(m_dutyRacers, m_playerAgent->vehicle->carBodyModel.position);
        m_pursuitMessageSeconds = 3.f;
        if (quarry < 0 || !m_support.Ready() || m_roadblockChase > 0.f) {
            m_pursuitMessage = "The crew is not ready yet";
            return;
        }
        m_quarry = std::size_t(quarry) + 1;
        (void)m_support.Ask(kind);
        if (m_siren && m_siren->radio.Ready()) m_siren->radio.AskSupport(strip, kPlayerUnit);
        m_pursuitMessage = std::string(strip ? "Spike strip" : "Roadblock") + " requested for " + m_racerManager.racers[m_quarry]->name;
        LOG(INFO) << "Pursuit: " << m_pursuitMessage;
    }

    void RaceSession::_UpdateDuty(float deltaTime) {
        auto &racers = m_racerManager.racers;
        std::size_t const first = m_racerManager.competitors, patrolEnd = m_racerManager.PoliceEnd();
        auto &own = *m_playerAgent->vehicle;
        if (!m_duty) {
            m_duty = std::make_unique<PoliceDuty>(first - 1);
            _LoadPoliceAudio();
            m_pursuitMessage = "Stop every racer. Siren: H / L3";
            m_pursuitMessageSeconds = 8.f;
        }
        m_pursuitMessageSeconds = std::max(0.f, m_pursuitMessageSeconds - deltaTime);
        if (deltaTime <= 0.f) {
            if (m_siren) m_siren->Set(0, 0);
            return;
        }
        bool const racing = !(m_originalStart && m_startSequence.Waiting()) && !m_finishing;
        m_dutyRacers.clear();
        for (std::size_t i = 1; i < first; ++i)
            m_dutyRacers.push_back({racers[i]->vehicle->carBodyModel.position, std::abs(racers[i]->vehicle->GetSpeedKmHour()),
                                    i < m_flat.size() && m_flat[i].seconds > 0.f, m_results.racers.size() > i && m_results.racers[i].standing.finished});
        m_dutyUnits.clear();
        // A crew at a roadblock answers to it; otherwise its cars are patrols like the rest.
        for (std::size_t i = first; i < patrolEnd; ++i)
            m_dutyUnits.push_back({racers[i]->vehicle->carBodyModel.position, _OnRoadblock(i) ? int(m_quarry) - 1 : -1});
        bool const pressed = m_inputManager.horn && !m_sirenHeld;
        m_sirenHeld = m_inputManager.horn;
        if (racing && pressed) PressDuty(true);
        if (racing) PressDuty(false, m_inputManager.callBackup ? 0 : m_inputManager.callRoadblock ? 1 : m_inputManager.callSpikes ? 2 : -1);

        auto const position = own.carBodyModel.position;
        auto const orders = m_duty->Update(racing ? deltaTime : 0.f, position, racing && m_sirenOn, m_dutyRacers, m_dutyUnits);
        own.vehicleState.emergencyLights = m_sirenOn;
        int const suspect = m_duty->Suspect();
        // Help to catch up, for the police only: with the siren on and the throttle down, on the way to a suspect.
        if (own.OriginalPhysics()) {
            float const range = suspect < 0 ? 0.f : glm::distance(m_dutyRacers[std::size_t(suspect)].position, position);
            bool const throttle = std::max(m_inputManager.throttleAxis, m_inputManager.accelerate ? 1.f : 0.f) > .5f || m_playerAgent->autopilot;
            bool const straight = std::abs(m_inputManager.steeringAxis) < .35f && !m_inputManager.left && !m_inputManager.right;
            bool const help = racing && throttle && straight && range > 25.f;
            own.SetDrivePower(m_sirenOn ? 1.3f : 1.f, 1.25f);
            own.SetLeastPull(4.f);
            own.SetPursuitSpeed(help ? std::min(95.f, m_dutyRacers[std::size_t(suspect)].kmh / 3.6f + std::min(18.f, range * .15f)) : 0.f, help ? 4.f : 0.f);
        }
        for (std::size_t r = 1; r < first; ++r)
            std::static_pointer_cast<RacerAgent>(racers[r])->Hunted(racing && !m_duty->LetGo(r - 1) && !m_duty->Arrested(r - 1) &&
                (suspect == int(r) - 1 || std::ranges::find(orders.target, int(r) - 1) != orders.target.end()));
        // Units on a racer, nearest first: one goes for the rear corner, the next gets in front.
        m_policeTargets = orders.target;
        for (std::size_t i = first; i < patrolEnd; ++i) {
            if (_OnRoadblock(i)) continue; // _UpdateRoadblock drives these
            auto cop = std::static_pointer_cast<RacerAgent>(racers[i]);
            cop->Unretire();
            int const target = racing ? orders.target[i - first] : -1;
            if (target >= 0) {
                auto const &chased = *racers[std::size_t(target) + 1]->vehicle;
                float const mine = glm::distance(m_dutyUnits[i - first].position, chased.carBodyModel.position);
                int rank = 0;
                for (std::size_t j = 0; j < patrolEnd - first; ++j)
                    rank += j != i - first && orders.target[j] == target && glm::distance(m_dutyUnits[j].position, chased.carBodyModel.position) < mine;
                cop->SetChase(chased.carBodyModel.position, chased.GetWorldVelocity(), rank);
            } else cop->SetChase(std::nullopt);
            std::optional<glm::vec3> leaving;
            for (std::size_t r = 0; r + 1 < first; ++r)
                if (m_duty->LetGo(r) && glm::distance(m_dutyRacers[r].position, m_dutyUnits[i - first].position) < 11.f) leaving = m_dutyRacers[r].position;
            cop->GiveWay(leaving);
            bool const writing = racing && target < 0 && orders.writing[i - first];
            cop->HoldStop(writing);
            cop->vehicle->vehicleState.emergencyLights = target >= 0 || writing;
        }
        for (auto const &stop : orders.stops) {
            auto const &name = racers[std::size_t(stop.racer) + 1]->name;
            if (stop.arrest) std::static_pointer_cast<RacerAgent>(racers[std::size_t(stop.racer) + 1])->Retire();
            if (stop.byPlayer) {
                _WatchStop(std::size_t(stop.racer) + 1);
                if (m_siren && m_siren->radio.Ready())
                    m_siren->radio.AtWindow(stop.arrest, m_duty->TicketsOf(std::size_t(stop.racer)) >= PoliceDuty::Tickets);
            }
            m_pursuitMessage = stop.arrest ? (stop.byPlayer ? "You arrested " : "Your units arrested ") + name
                                           : (stop.byPlayer ? "Ticket for " : "Your units ticketed ") + name + ": " +
                                                 std::to_string(m_duty->TicketsOf(std::size_t(stop.racer))) + " of " + std::to_string(PoliceDuty::Tickets);
            m_pursuitMessageSeconds = 4.f;
            LOG(INFO) << "Pursuit: " << m_pursuitMessage;
        }
        float const nearest = suspect < 0 ? 1e9f : glm::distance(m_dutyRacers[std::size_t(suspect)].position, position);
        m_radarLevel += (std::clamp(1.f - nearest / 600.f, 0.f, 1.f) - m_radarLevel) * std::min(1.f, deltaTime * 6.f);
        m_nearestChaser = kPlayerUnit;
        if (m_siren) {
            if (racing && m_siren->radio.Ready()) {
                m_siren->radio.OnDuty(deltaTime);
                for (std::size_t r = 0; r + 1 < first; ++r) {
                    int unit = suspect == int(r) ? kPlayerUnit : -1;
                    for (std::size_t u = 0; unit < 0 && u < patrolEnd - first; ++u)
                        if (orders.target[u] == int(r)) unit = int(u);
                    bool const caught = std::ranges::any_of(orders.stops, [&](auto const &stop) { return stop.racer == int(r) && stop.arrest; });
                    (void)m_siren->radio.Rival(deltaTime, unsigned(r), unit, caught, m_dutyRacers[r].kmh, racers[r + 1]->RoadRow());
                }
            }
            // The yelp takes over close behind a suspect.
            m_siren->Set(m_sirenOn && racing ? (nearest < 60.f ? 1.f : .85f) : 0.f, 0.f);
        }
        if (m_watched == 0) m_watched = kNobody;
        for (std::size_t r = 1; r < first; ++r) _UpdateStop(r, m_duty->Stopped(r - 1), m_duty->Arrested(r - 1), deltaTime);
        _ShowOfficers();
        _UpdateRoadblock(racing ? deltaTime : 0.f);
        _UpdateSpikeStrip(racing ? deltaTime : 0.f);
        if (racing && m_duty->Over()) {
            int caught = 0;
            for (std::size_t r = 0; r + 1 < first; ++r) caught += m_duty->Arrested(r);
            m_pursuitMessage = caught + 1 == int(first) ? "Every racer arrested" : std::to_string(caught) + " of " + std::to_string(first - 1) + " racers arrested";
            m_pursuitMessageSeconds = 8.f;
            LOG(INFO) << "Pursuit: " << m_pursuitMessage;
            m_finishing = true;
            m_playerAgent->FinishRace();
            m_cameras.BeginFinish(false, 6.5);
        }
    }

    void RaceSession::_DrawDutyHud() {
        auto *draw = ImGui::GetForegroundDrawList();
        auto *font = ImGui::GetFont();
        auto const size = ImGui::GetIO().DisplaySize;
        float const scale = size.y / 1080.f;
        // align: 0 left of x, .5 centred on it, 1 right-aligned.
        auto text = [&](std::string const &line, float x, float y, float height, ImU32 colour, float align) {
            auto const extent = font->CalcTextSizeA(height * scale, FLT_MAX, 0, line.c_str());
            ImVec2 const at{x - extent.x * align, y * scale};
            if (align == .5f) // a plate behind it: over snow or sky the letters alone could not be read
                draw->AddRectFilled({at.x - 12 * scale, at.y - 3 * scale}, {at.x + extent.x + 12 * scale, at.y + extent.y + 3 * scale}, IM_COL32(0, 0, 0, 165), 6 * scale);
            draw->AddText(font, height * scale, {at.x + 2 * scale, at.y + 2 * scale}, IM_COL32(0, 0, 0, 200), line.c_str());
            draw->AddText(font, height * scale, at, colour, line.c_str());
        };
        float const middle = size.x * .5f, edge = size.x - 24.f * scale;
        ImU32 const white = IM_COL32(255, 255, 255, 255), grey = IM_COL32(190, 190, 190, 220), amber = IM_COL32(255, 200, 60, 255);
        bool const blue = std::fmod(m_totalTime, .5f) < .25f;
        int const suspect = m_duty->Suspect();
        float const mph = Config::get().display.metricHud ? 1.f : 1.f / 1.609344f;
        char const *const unit = Config::get().display.metricHud ? " km/h" : " mph";
        if (suspect >= 0) {
            auto const &racer = m_dutyRacers[std::size_t(suspect)];
            float const range = glm::distance(racer.position, m_playerAgent->vehicle->carBodyModel.position);
            text(m_racerManager.racers[std::size_t(suspect) + 1]->name + "   " + std::to_string(int(racer.kmh * mph)) + unit + "   " +
                 std::to_string(int(range)) + " m", middle, 205, 34, blue ? IM_COL32(120, 170, 255, 255) : IM_COL32(255, 110, 110, 255), .5f);
            if (float const held = m_duty->Held(std::size_t(suspect)); held > .05f)
                text("Stopping... " + std::to_string(int(held * 100)) + "%", middle, 325, 30, amber, .5f);
        } else text(m_sirenOn ? "Siren on: looking for a racer..." : "Siren off", middle, 205, 30, grey, .5f);
        if (m_pursuitMessageSeconds > 0) text(m_pursuitMessage, middle, 270, 36, white, .5f);

        // Every racer: tickets, and how far along the road.
        auto const &road = m_roadDistances;
        double const lap = road.empty() ? 1. : road.back();
        auto along = [&](std::size_t racer) { return road.size() < 2 ? 0. : road[m_racerManager.racers[racer]->RoadRow() % (road.size() - 1)]; };
        float y = 330;
        draw->AddRectFilled({edge - 452 * scale, (y - 10) * scale}, {size.x, (y + 34 * float(m_dutyRacers.size()) + (m_sirenOn ? 112 : 142)) * scale}, IM_COL32(0, 0, 0, 165), 6 * scale);
        for (std::size_t r = 0; r < m_dutyRacers.size(); ++r, y += 34) {
            double ahead = along(r + 1) - along(0);
            ahead -= std::round(ahead / lap) * lap;
            bool const wanted = m_duty->Wanted(int(r));
            std::string line = m_racerManager.racers[r + 1]->name + "   ";
            if (m_duty->Arrested(r)) line += "ARRESTED";
            else if (!wanted) line += "GOT AWAY";
            else line += std::to_string(m_duty->TicketsOf(r)) + "/" + std::to_string(PoliceDuty::Tickets) + "   " + std::to_string(int(std::abs(ahead))) + (ahead >= 0 ? " m ahead" : " m behind");
            text(line, edge, y, 26, int(r) == suspect ? amber : wanted ? white : grey, 1.f);
        }
        // Radio calls.
        y += 14;
        bool const pad = m_inputManager.gamepadActive, crew = m_support.Ready() && m_roadblockChase <= 0.f;
        bool const strip = m_support.Current() == PursuitSupport::Kind::SpikeStrip;
        auto call = [&](std::string const &key, std::string const &name, std::string const &state, bool ready) {
            text(key + "  " + name + (state.empty() ? "" : "  " + state), edge, y, 24, ready ? white : grey, 1.f);
            y += 30;
        };
        auto state = [&](bool mine) -> std::string { return !mine ? "" : m_support.Asked() ? "(on the way)" : m_support.Standing() ? "(in place)" : ""; };
        call(pad ? "D-pad up" : "1", "Backup", m_duty->BackupOut() ? "(responding)" : "", m_duty->BackupReady());
        call(pad ? "D-pad right" : "2", "Roadblock", state(!strip), crew);
        call(pad ? "D-pad down" : "3", "Spike strip", state(strip), crew);
        if (!m_sirenOn) call(pad ? "L3" : "H", "Siren", "", true);
    }

    void RaceSession::_DrawPursuitHud() {
        if (m_duty) { _DrawDutyHud(); return; }
        if (!m_pursuit) return;
        auto *draw = ImGui::GetForegroundDrawList();
        auto const size = ImGui::GetIO().DisplaySize;
        float const scale = size.y / 1080.f;
        auto text = [&](std::string const &line, float y, float height, ImU32 colour) {
            auto *font = ImGui::GetFont();
            auto const extent = font->CalcTextSizeA(height * scale, FLT_MAX, 0, line.c_str());
            ImVec2 const at{(size.x - extent.x) * .5f, y * scale};
            draw->AddRectFilled({at.x - 12 * scale, at.y - 3 * scale}, {at.x + extent.x + 12 * scale, at.y + extent.y + 3 * scale}, IM_COL32(0, 0, 0, 165), 6 * scale);
            draw->AddText(font, height * scale, {at.x + 2 * scale, at.y + 2 * scale}, IM_COL32(0, 0, 0, 200), line.c_str());
            draw->AddText(font, height * scale, at, colour, line.c_str());
        };
        bool const chased = m_pursuit->Chased(0);
        // Radar detector bar under the mirror: ten lamps, green to amber to red.
        {
            constexpr int lamps = 10;
            float const width = 360.f * scale, height = 14.f * scale, gap = 4.f * scale;
            float const lampWidth = (width - gap * (lamps - 1)) / lamps;
            float const x0 = (size.x - width) * .5f, y0 = 205.f * scale;
            draw->AddRectFilled({x0 - 6 * scale, y0 - 5 * scale}, {x0 + width + 6 * scale, y0 + height + 5 * scale}, IM_COL32(0, 0, 0, 150), 4 * scale);
            int const lit = int(std::ceil(m_radarLevel * lamps - .05f));
            for (int i = 0; i < lamps; ++i) {
                ImU32 const on = i < 5 ? IM_COL32(60, 220, 80, 255) : i < 8 ? IM_COL32(255, 190, 40, 255) : IM_COL32(255, 60, 50, 255);
                float const x = x0 + i * (lampWidth + gap);
                draw->AddRectFilled({x, y0}, {x + lampWidth, y0 + height}, i < lit ? on : IM_COL32(60, 60, 60, 160), 2 * scale);
            }
        }
        std::string status = "Tickets " + std::to_string(m_pursuit->Tickets()) + "/" + std::to_string(PursuitDirector::kTickets);
        if (chased) status = "PURSUIT   " + status;
        // Lightbar flash on the status line while chased.
        bool const blue = std::fmod(m_totalTime, .5f) < .25f;
        text(status, 245, 34, chased ? (blue ? IM_COL32(80, 140, 255, 255) : IM_COL32(255, 70, 70, 255)) : IM_COL32(235, 235, 235, 255));
        if (m_pursuit->BustProgress() > 0.05f)
            text("Pulling over... " + std::to_string(int(m_pursuit->BustProgress() * 100)) + "%", 355, 30, IM_COL32(255, 200, 60, 255));
        if (m_pursuitMessageSeconds > 0)
            text(m_pursuitMessage, m_pursuit->BustProgress() > .05f ? 325 : 285, 36, IM_COL32(255, 255, 255, 255));
    }

    void RaceSession::SetPaused(bool paused) {
        m_paused = paused;
        m_inputManager.SetDrivingCapture(!paused);
        m_audio->SetPaused(paused);
        if (m_siren && paused) m_siren->Set(0, 0);
        if (paused) m_pauseMenu.Reset();
    }

    void RaceSession::Update(float deltaTime) {
        if (m_show) {
            _UpdateReplay(deltaTime);
            return;
        }
        m_inputManager.Scan(!m_paused);
        bool const duty = m_duty != nullptr; // the horn button works the siren, the D-pad the radio
        m_audio->SetHorn(!m_paused && !duty && m_inputManager.horn);
        if (m_inputManager.escape && !m_escapeHeld) {
            if (!m_paused) SetPaused(true);
            else if (m_pauseMenu.Back()) SetPaused(false);
        }
        m_escapeHeld = m_inputManager.escape;
        // A paused frame still renders and processes UI, but contributes no time
        // to physics, AI, race rules, CAN, weather or track animation.
        if (m_paused) deltaTime = 0.f;
        if (!m_paused && !m_finishing && m_inputManager.cycleCamera) {
            m_cameras.Driving().CycleView();
            m_userParams.attachCamToCar = true;
            m_userParams.attachCamToHermite = false;
        }
        if (!m_paused && m_inputManager.cycleMap && !(duty && m_inputManager.callRoadblock))
            m_renderer.CycleMap();
        if (!m_paused && m_inputManager.mapZoom && !(duty && (m_inputManager.callBackup || m_inputManager.callSpikes)))
            m_renderer.ZoomMap(m_inputManager.mapZoom);
        float simulationTime = deltaTime;
        float raceTime = deltaTime;
        if (m_originalStart) {
            bool const waiting = m_startSequence.Waiting();
            simulationTime = m_startSequence.Advance(deltaTime, [this](NFS3::StartSignalEvent const &event) {
                m_audio->PlayCountdown(event.soundIndex);
            });
            raceTime = simulationTime;
            if (waiting && !m_startSequence.Waiting()) {
                m_userParams.attachCamToHermite = false;
                m_userParams.attachCamToCar = true;
            }
            // Original solvers advance their pre-start handling and engine revs.
            // Bullet begins integrating at GO.
            if (m_playerAgent->vehicle->GetNFS3Simulation() || m_playerAgent->vehicle->GetNFS4Simulation())
                simulationTime = deltaTime;
        }
        m_audio->UpdateMusic();

        FrameTrace::Get().Mark("input and music");
        // Controllers and tyre trails see completed simulation poses. Only the
        // renderer and its camera use the interpolated presentation pose.
        m_physicsManager.RestoreSimulationMeshes();
        if (simulationTime > 0.f) {
            if (m_inputManager.reset) {
                m_playerAgent->others.clear();
                for (auto const &racer : m_racerManager.racers)
                    if (racer.get() != m_playerAgent.get()) m_playerAgent->others.push_back(racer->vehicle->carBodyModel.position);
            }
            m_racerManager.Simulate(m_userParams.simulateCars, simulationTime);
            FrameTrace::Get().Mark("drivers");
            m_physicsManager.StepSimulation(simulationTime, m_racerManager.GetRacerResidentTrackblocks());
            m_skidMarkSystem.Update(simulationTime, m_racerManager.racers);
        } else
            m_physicsManager.UpdateTrackPresentation(deltaTime);
        if (!m_paused && !m_playerAgent->vehicle->GetNFS3Simulation()) m_audio->UpdatePlayerEngineAudio();
        m_inputManager.Feedback(raceTime, m_playerAgent->vehicle->GetSpeedKmHour(),
                                !m_paused && !m_finishing);
        FrameTrace::Get().Mark("physics");
        _UpdateRaceField(raceTime);
        _UpdatePursuit(raceTime);
        FrameTrace::Get().Mark("pursuit");
        m_physicsManager.InterpolateVehicleMeshes();

        // Select and update the camera after the car pose for this frame.
        auto &activeCamera{this->_GetActiveCamera()};
        if (!m_paused) m_cameras.Update(deltaTime, m_totalTime, m_playerAgent->vehicle,
            m_racerManager.racers.at(m_renderer.GetCameraTargetVehicleID())->vehicle,
            m_originalStart && m_startSequence.Waiting() ? &m_startSequence.Frame() : nullptr, m_racerManager.gridView);
        auto const drivingView = m_cameras.Driving().View();
        if (!m_paused && &activeCamera == &m_cameras.Driving() &&
            (drivingView == DrivingView::Near || drivingView == DrivingView::Far || m_inputManager.lookBehind) &&
            (m_track->Assets().nfsVersion == NFSVersion::NFS_3 ||
             m_racerManager.racers.at(m_renderer.GetCameraTargetVehicleID())->vehicle->OriginalPhysics())) {
            auto const &target = m_racerManager.racers.at(m_renderer.GetCameraTargetVehicleID())->vehicle;
            auto const focus = target->carBodyModel.position + glm::vec3(0, .5f, 0);
            auto eye = activeCamera.position;
            if (auto const *rows = target->RoadRows()) {
                auto const row = target->GetNFS3Simulation() ? target->GetNFS3Simulation()->Contact().row : std::size_t(m_racerManager.racers.at(m_renderer.GetCameraTargetVehicleID())->RoadRow());
                eye = KeepChaseViewOnRoad(focus, eye, *rows, row);
                activeCamera.position = eye;
                activeCamera.viewMatrix = glm::lookAt(eye, focus, glm::vec3(0, 1, 0));
            }
            if (m_track->Assets().nfsVersion == NFSVersion::NFS_3 || m_track->Assets().nfsVersion == NFSVersion::NFS_4 ||
                m_track->Assets().nfsVersion == NFSVersion::NFS_4_PS1) {
                auto const best = m_clearance.Follow(focus, eye, deltaTime, m_inputManager.lookBehind,
                    [this](glm::vec3 a, glm::vec3 b) { return _Sight(a,b); });
                if (best != eye) {
                    activeCamera.position = best;
                    activeCamera.viewMatrix = glm::lookAt(best, focus, glm::vec3(0, 1, 0));
                }
            }
        } else if (!m_paused) m_clearance = {};
        if (!m_paused) _Record(deltaTime);
        if (!m_paused) m_audio->UpdateAnnouncer(deltaTime);
        if (m_cameras.FinishComplete() && !m_audio->Announcing()) m_finished = true; // let the announcer end the sentence

        // Set the active camera dependent upon user input and update Frustum
        activeCamera.UpdateFrustum();
        if (!m_paused) m_audio->UpdateListener(activeCamera, m_ticks);

        m_orbitalManager.Update(activeCamera);

        if (m_inputManager.mouseLeft && m_inputManager.GetWindowStatus() == GAME) {
            std::optional targetedEntity{m_physicsManager.CheckForPicking(m_inputManager.cursorX, m_inputManager.cursorY,
                                                                          activeCamera.viewMatrix, activeCamera.projectionMatrix)};
            // Make the targeted entity 'sticky', else it vanishes after 1 frame
            if (targetedEntity.has_value()) {
                m_targetedEntity = targetedEntity;
            }
        }

        if (m_userParams.physicsDebugView) {
            m_physicsManager.GetDynamicsWorld()->debugDrawWorld();
        }

        std::optional<CameraTrackContact> cameraContact;
        if (m_cameras.Mode()==FOLLOW_CAR) {
            auto const target=m_renderer.GetCameraTargetVehicleID();
            if (target<m_racerManager.racers.size()) {
                auto const *vehicle=m_racerManager.racers[target]->vehicle->GetNFS4Simulation();
                auto const *scene=m_physicsManager.GetNFS4RoadScene();
                if (vehicle && scene) cameraContact=CameraContactFromRoad(*scene,vehicle->state.preparedRoad.contact);
            }
        }
        m_renderer.SetSpikeStrip(m_strip);
        FrameTrace::Get().Mark("camera and sound");
        ParamData shown = m_userParams;
        shown.drawMirror = shown.drawMirror && !m_cameras.AtStop();
        m_assetChanged = m_renderer.Render(m_totalTime, deltaTime, activeCamera, m_cameras.Spline(), m_orbitalManager.GetActiveGlobalLight(),
                                           m_cameras.AtStop() ? shown : m_userParams, m_loadedAssets, m_racerManager.racers, m_targetedEntity, &m_skidMarkSystem,
                                           m_results.racers.empty() || m_duty ? std::nullopt : std::optional{m_results.racers.front().standing},
                                           m_originalStart ? &m_startSequence.Frame() : nullptr,
                                           cameraContact, m_fieldTiming && !m_duty ? m_fieldTiming->Field() : std::span<RaceFieldEntry const>{}, &m_particles);

        FrameTrace::Get().Mark("drawing");
        if (!m_paused) m_audio->UpdateWeather(m_renderer.RainIntensity(), m_renderer.WeatherSounds());

        // Draw the Game UI
        if (!m_paused) m_uiManager.Update(m_inputManager);
        if (!m_paused) _DrawPursuitHud();
        else {
            auto view = m_cameras.Driving().View();
            auto const action = m_pauseMenu.Draw(m_userParams, view, m_inputManager.menuActions, !m_recording.Empty());
            if (view != m_cameras.Driving().View()) m_cameras.Driving().SetView(view);
            m_audio->ApplyVolumes();
            if (action == RacePauseMenu::Action::Continue) SetPaused(false);
            if (action == RacePauseMenu::Action::Replay) StartReplay();
            if (action == RacePauseMenu::Action::Restart) m_assetChanged = true;
            if (action == RacePauseMenu::Action::Quit) m_finished = true;
        }

        // Keep track of total elapsed time
        m_totalTime += deltaTime;
        if (!m_paused) ++m_ticks;
    }

    bool RaceSession::IsFinished() const {
        return m_finished;
    }

    bool RaceSession::AssetChanged() const {
        return m_assetChanged;
    }
} // namespace OpenNFS
