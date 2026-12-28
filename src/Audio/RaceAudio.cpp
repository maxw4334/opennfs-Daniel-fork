#include "../Physics/NFS4/NFS4TrackAdapter.h"
#include "RaceAudio.h"
#include "../Race/HighStakesFiles.h"
#include "PS1Audio.h"
#include "NFS3/RaceMusic.h"
#include "NFS3/RainSound.h"
#include "NFS4/BankAssets.h"
#include "NFS4/CameraListener.h"
#include "NFS4/MusicSelection.h"
#include "PS1StakesMusic.h"
#include "NFS4/NearbyVoice.h"
#include "../Physics/NFS3/NFS3Simulation.h"
#include "../Race/NFS3/WheelEffects.h"
#include "NFS3/TireSound.h"
#include "../Race/NFS4/WheelEffects.h"
#include "../Race/RaceTelemetry.h"
#include <random>
#include <Shared/HRZ/TrackSky.h>
#include <bit>
#include <cmath>

namespace OpenNFS {
    RaceAudio::RaceAudio(std::shared_ptr<Track> const &track, std::shared_ptr<PlayerAgent> const &player,
                         RacerManager const &racers, PhysicsManager const &physics)
        : m_track(track), m_playerAgent(player), m_racerManager(racers), m_physicsManager(physics) {
        auto const &currentCar = player->vehicle;
        ApplyVolumes();
        auto const tag = currentCar->assetData.tag;
        if (tag == NFSVersion::NFS_3 || tag == NFSVersion::NFS_4 || tag == NFSVersion::NFS_4_PS1) {
            // PC horn bank slots are unverified. Use a periodic dual-tone
            // sample independent of PS1 assets and the engine bank.
            try {
                constexpr unsigned frames = 4410;
                std::vector<std::int16_t> samples(frames);
                for (unsigned i = 0; i < frames; ++i) {
                    double const phase = 6.283185307179586 * i / frames;
                    samples[i] = static_cast<std::int16_t>(10000 * (std::sin(40 * phase) + std::sin(50 * phase))
                                                         + 3000 * (std::sin(80 * phase) + std::sin(100 * phase)));
                }
                m_horn = std::make_unique<PS1::Horn>(PcmSample({44100, 1, frames}, std::move(samples), 0, frames));
                m_hornOutput = std::make_unique<AudioOutput>(*m_horn, 44100);
            } catch (std::exception const &error) {
                LOG(WARNING) << "PC horn unavailable: " << error.what();
            }
        }
        LoadAnnouncer();
        bool const stakesDisc = m_track->Assets().nfsVersion == NFSVersion::NFS_4_PS1;
        auto const psRoot = std::filesystem::path(RESOURCE_PATH) / "NFS_3_PS1";
        bool const psTrack = m_track->Assets().nfsVersion == NFSVersion::NFS_3_PS1;
        if ((psTrack || stakesDisc) && Config::get().audio.effectsVolume > 0) {
            try {
                PS1::Bank speech((stakesDisc ? std::filesystem::path(RESOURCE_PATH) / "NFS_4_PS1" : psRoot) / "zcnteng.bnk");
                std::vector<PcmSample> samples;
                for (unsigned i=0; i<4; ++i) samples.push_back(speech.Load(i,false).pcm);
                m_countdownSpeech = std::make_unique<OneShotBank>(std::move(samples));
                m_countdownOutput = std::make_unique<AudioOutput>(*m_countdownSpeech, OneShotBank::OutputRate);
            } catch (std::exception const &error) { LOG(WARNING) << "PS1 countdown unavailable: " << error.what(); }
        }
        if (Config::get().audio.effectsVolume > 0 &&
            (m_track->Assets().nfsVersion == NFSVersion::NFS_3 || m_track->Assets().nfsVersion == NFSVersion::NFS_4)) {
            try {
                auto const path = std::filesystem::path(m_track->Assets().basePath).parent_path().parent_path() /
                                  "audio/speech/english/cnteng.bnk";
                m_countdownSpeech = std::make_unique<OneShotBank>(LibOpenNFS::Shared::EaSoundBank(path));
                m_countdownOutput = std::make_unique<AudioOutput>(*m_countdownSpeech, OneShotBank::OutputRate);
            } catch (std::exception const &error) {
                m_countdownSpeech.reset();
                LOG(WARNING) << "Countdown speech unavailable: " << error.what();
            }
        }
        if (Config::get().audio.effectsVolume > 0 && (m_track->Assets().nfsVersion==NFSVersion::NFS_3 || m_track->Assets().nfsVersion==NFSVersion::NFS_4) && m_track->Assets().conditions.weather &&
            m_track->Assets().sky && m_track->Assets().sky->weather.type==LibOpenNFS::Shared::TrackPrecipitation::Rain) {
            try {
                auto const path=std::filesystem::path(m_track->Assets().basePath).parent_path().parent_path()/"audio/sfx/rain.bnk";
                m_rainSounds=std::make_unique<NFS3::RainPlayback>(LibOpenNFS::Shared::EaSoundBank(path),
                    m_track->Assets().nfsVersion==NFSVersion::NFS_4 ? RainGame::HighStakes : RainGame::NFS3);
                m_rainOutput=std::make_unique<AudioOutput>(*m_rainSounds,NFS3::RainPlayback::OutputRate);
            } catch (std::exception const &error) {
                m_rainSounds.reset();
                LOG(WARNING)<<"Rain impacts unavailable: "<<error.what();
            }
        }
        if (Config::get().audio.effectsVolume > 0 && !EngineSoundFiles(*currentCar).empty() && currentCar->physicsModel!=PhysicsModel::BULLET) {
            try {
                auto const carDirectory=EngineSoundFiles(*currentCar);
                auto const fallback=std::filesystem::path(RESOURCE_PATH)/"NFS_4/data/audio/sfx";
                std::vector<std::filesystem::path> racerDirectories;
                for (auto const &racer : m_racerManager.racers) {
                    auto const &car = *racer->vehicle;
                    auto const own = EngineSoundFiles(car);
                    racerDirectories.push_back(own.empty() ? std::filesystem::path(CAR_PATH) / "NFS_3" / car.Folder() : own);
                }
                m_engineAudio=std::make_unique<NFS4::EnginePlayback>(carDirectory,fallback,racerDirectories);
                m_nearbyAudioCandidates.reserve(m_racerManager.racers.size());
                if (tag == NFSVersion::NFS_4_PS1 && carDirectory != HighStakesFiles(*currentCar)) {
                    // Its horn lies in the same bank.
                    constexpr std::size_t HornSlot = 3;
                    try {
                        auto horn = std::make_unique<PS1::Horn>(PcmSample::FromBank(LibOpenNFS::Shared::EaSoundBank(carDirectory / "careng.bnk"), HornSlot));
                        m_hornOutput.reset();
                        m_horn = std::move(horn);
                        m_hornOutput = std::make_unique<AudioOutput>(*m_horn, 44100);
                    } catch (std::exception const &error) { LOG(WARNING) << "Horn unavailable: " << error.what(); }
                }
                LOG(INFO) << "High Stakes engine bank: "
                          << NFS4::ResolveCarSoundBank(carDirectory, fallback, NFS4::SoundBank::Player).string()
                          << " coast=" << NFS4::EngineTable(carDirectory, fallback, "ctb").string()
                          << " load=" << NFS4::EngineTable(carDirectory, fallback, "ltb").string();
            } catch (std::exception const &error) { LOG(WARNING)<<"Engine audio unavailable: "<<error.what(); }
        }
        if (Config::get().audio.effectsVolume > 0 && currentCar->assetData.tag == NFSVersion::NFS_3_PS1) {
            try {
                auto const path = psRoot / PS1::CarBank(currentCar->assetPath);
                PS1::Bank bank(path);
                m_nfs3EngineAudio = std::make_unique<NFS3::EnginePlayback>(bank.Load(0), bank.Load(1));
                for (auto const &racer : m_racerManager.racers) {
                    if (racer == m_playerAgent) continue;
                    std::unique_ptr<NFS3::NearbyEngine> engine;
                    try {
                        if (racer->vehicle->assetData.tag == NFSVersion::NFS_3) {
                            auto file = std::filesystem::path(CAR_PATH) / "NFS_3" / racer->vehicle->assetPath / "ocar.bnk";
                            if (!std::filesystem::is_regular_file(file))
                                file = std::filesystem::path(RESOURCE_PATH) / "NFS_3/gamedata/audio/sfx/genocar.bnk";
                            engine = std::make_unique<NFS3::NearbyEngine>(file);
                        } else {
                            PS1::Bank other(psRoot / PS1::CarBank(racer->vehicle->assetPath,true));
                            engine = std::make_unique<NFS3::NearbyEngine>(other.Load(0));
                        }
                    } catch (std::exception const &error) { LOG(WARNING) << "PS1 opponent unavailable: " << error.what(); }
                    m_nfs3EngineAudio->AddNearbySample(std::move(engine));
                }
                UpdatePlayerEngineAudio();
                m_nfs3EngineOutput = std::make_unique<AudioOutput>(*m_nfs3EngineAudio, NFS3::EnginePlayback::OutputRate);
                LOG(INFO) << "PS1 engine bank " << path.string();
                try {
                    m_horn = std::make_unique<PS1::Horn>(bank.Load(3).pcm);
                    m_hornOutput = std::make_unique<AudioOutput>(*m_horn,44100);
                } catch (std::exception const &error) { LOG(WARNING) << "PS1 horn unavailable: " << error.what(); }
            } catch (std::exception const &error) { LOG(WARNING) << "PS1 engine unavailable: " << error.what(); }
        }
        if (Config::get().audio.effectsVolume > 0 && currentCar->assetData.tag == NFSVersion::NFS_3) {
            try {
                auto bank = std::filesystem::path(CAR_PATH) / "NFS_3" / currentCar->assetPath / "car.bnk";
                if (!std::filesystem::is_regular_file(bank))
                    bank = std::filesystem::path(RESOURCE_PATH) / "NFS_3/gamedata/audio/sfx/gencar.bnk";
                m_nfs3EngineAudio = std::make_unique<NFS3::EnginePlayback>(bank);
                for (auto const &racer : m_racerManager.racers) {
                    if (racer == m_playerAgent) continue;
                    auto nearbyBank = !EngineSoundFiles(*racer->vehicle).empty()
                        ? EngineSoundFiles(*racer->vehicle) / "ocareng.bnk"
                        : std::filesystem::path(CAR_PATH) / "NFS_3" / racer->vehicle->assetPath / "ocar.bnk";
                    if (!std::filesystem::is_regular_file(nearbyBank))
                        nearbyBank = std::filesystem::path(RESOURCE_PATH) / "NFS_3/gamedata/audio/sfx/genocar.bnk";
                    try { m_nfs3EngineAudio->AddNearby(nearbyBank); }
                    catch (std::exception const &error) { LOG(WARNING) << "Opponent engine unavailable: " << error.what(); }
                }
                UpdatePlayerEngineAudio();
                m_nfs3EngineOutput = std::make_unique<AudioOutput>(*m_nfs3EngineAudio, NFS3::EnginePlayback::OutputRate);
                LOG(INFO) << "Started NFS3 player engine audio from " << bank.string();
            } catch (std::exception const &error) {
                m_nfs3EngineAudio.reset();
                LOG(WARNING) << "NFS3 engine audio unavailable: " << error.what();
            }
        }
        if (Config::get().audio.effectsVolume > 0 && m_track->Assets().nfsVersion == NFSVersion::NFS_4 && m_track->Assets().nfs4Collision) {
            try {
                if (!m_physicsManager.GetNFS4RoadScene()) m_ambienceRoads = NFS4::RoadsFromTrack(*m_track->Assets().nfs4Collision);
                auto scene = NFS4::TrackAudioFromAssets(m_track->Assets());
                auto const directory = std::filesystem::path(m_track->Assets().basePath).parent_path().parent_path() / "audio" / "sfx";
                auto const bank = directory / NFS4::TrackSoundBankName(scene.originalTrack, m_track->Assets().conditions.night, m_track->Assets().conditions.weather);
                m_trackAudio = std::make_unique<NFS4::TrackPlayback>(std::move(scene), bank);
                LOG(INFO) << "Started static track audio from " << bank.string();
            } catch (std::exception const &error) { LOG(WARNING) << "Track audio unavailable: " << error.what(); }
        }
        if (Config::get().audio.effectsVolume > 0) {
            auto const directory = std::filesystem::path(RESOURCE_PATH) /
                                   (m_track->Assets().nfsVersion == NFSVersion::NFS_4 ? "NFS_4/data/audio/sfx" : "NFS_3/gamedata/audio/sfx");
            try {
                if (psTrack)
                    m_skidAudio = std::make_unique<SkidPlayback>(PS1::Bank(psRoot / "zgen.bnk").Load(SkidPlayback::AsphaltSkidSlot), m_racerManager.racers.size());
                else if (stakesDisc) m_skidAudio = std::make_unique<SkidPlayback>(std::filesystem::path(RESOURCE_PATH) / "NFS_4_PS1/zgeneng.bnk", m_racerManager.racers.size(), SkidPlayback::PcSquealSlot);
                else m_skidAudio = std::make_unique<SkidPlayback>(directory / "gen.bnk", m_racerManager.racers.size(),
                    SkidPlayback::PcSquealSlot);
                m_skidOutput = std::make_unique<AudioOutput>(*m_skidAudio, SkidPlayback::OutputRate);
            } catch (std::exception const &error) {
                LOG(WARNING) << "Skid audio unavailable: " << error.what();
            }
        }
        if (Config::get().audio.musicVolume > 0) {
            try {
                StreamingMusic::Selection selectNext;
                if (m_track->Assets().nfsVersion==NFSVersion::NFS_4) {
                    auto const directory=std::filesystem::path(m_track->Assets().basePath).parent_path().parent_path()/"audio"/"music";
                    if (std::filesystem::is_directory(directory))
                        selectNext=[directory,random=NFS4::MusicRandom{}]() mutable {
                            return directory/("game"+std::to_string(NFS4::SelectRaceSong(random.Next()))+".asf");
                        };
                }
                if (m_track->Assets().nfsVersion == NFSVersion::NFS_3) {
                    auto const directory = std::filesystem::path(RESOURCE_PATH) / "NFS_3/gamedata/audio/pc";
                    auto const song = NFS3::RaceMusicPath(directory, m_track->Assets().tag, Config::get().race.opponents.seed);
                    m_musicIntensity = std::make_shared<std::atomic<unsigned>>(0);
                    m_music = std::make_unique<StreamingMusic>(NFS3::RaceMusicSelection(song, m_musicIntensity),
                        static_cast<float>(Config::get().audio.musicVolume));
                    LOG(INFO) << "Started NFS3 dynamic race music: " << song.string();
                }
                if (psTrack) {
                    auto const &id = m_track->Assets().name;
                    auto const family = id.starts_with("zzztr0") && id.size()>=8 && id[6]<='4' && id[6]>='0'
                        ? id.substr(5,2) : std::string("04");
                    auto const song = psRoot / ("zzztr"+family+(Config::get().race.opponents.seed%2 ? "b.trm" : "a.trj"));
                    m_musicIntensity = std::make_shared<std::atomic<unsigned>>(0);
                    m_music = std::make_unique<StreamingMusic>(NFS3::RaceMusicSelection(song,m_musicIntensity),
                        static_cast<float>(Config::get().audio.musicVolume));
                    LOG(INFO) << "Started PS1 race music " << song.string();
                }
                if (m_track->Assets().nfsVersion == NFSVersion::NFS_4_PS1) {
                    auto const archive = std::filesystem::path(RESOURCE_PATH) / "NFS_4_PS1/zzzzymus.viv";
                    if (std::filesystem::is_regular_file(archive)) {
                        m_music = std::make_unique<StreamingMusic>(PS1Stakes::RaceSongs(archive, std::random_device{}()),
                            static_cast<float>(Config::get().audio.musicVolume));
                        LOG(INFO) << "Started PlayStation High Stakes race music";
                    }
                }
                if (selectNext) {
                    m_music=std::make_unique<StreamingMusic>(std::move(selectNext),static_cast<float>(Config::get().audio.musicVolume));
                    LOG(INFO) << "Started original race music";
                }
            } catch (std::exception const &error) { LOG(WARNING) << "Music unavailable: " << error.what(); }
        }
    }

    RaceAudio::~RaceAudio() {
        AudioOutput::SetEffectsPaused(false);
        if (m_music) LOG(INFO) << "Race music: " << m_music->PlayedFrames() << " audio frames consumed";
        if (m_trackAudio) {
            auto const stats = m_trackAudio->Stats();
            LOG(INFO) << "Race track audio: " << stats.audibleFrames << " audible frames, " << stats.requests << " requests, "
                      << stats.starts << " starts, " << stats.failedStarts << " failed starts, " << stats.droppedUpdates << " dropped updates";
        }
        if (m_engineAudio) {
            LOG(INFO) << "Race engine audio: " << m_engineAudio->AudibleFrames() << " audible frames, "
                      << m_engineAudio->NearbyAudibleFrames() << " nearby-car frames, "
                      << m_engineAudio->DroppedUpdates() << " dropped control updates";
        }
    }

    void RaceAudio::UpdatePlayerEngineAudio() {
        if (!m_nfs3EngineAudio) return;
        auto const &car = *m_playerAgent->vehicle;
        auto const state = ReadRaceTelemetry(car);
        // Bullet has not stepped during the opening camera animation. The
        // engine should already idle while the grid is waiting to start.
        int const rpm = state.rpm > 0 ? state.rpm : static_cast<int>(car.assetData.physicsData.engineMinimumRpm);
        m_nfs3EngineAudio->Update(rpm, state.redlineRpm,
            static_cast<std::uint8_t>(std::clamp(state.throttle, 0.f, 1.f) * 255.f), state.airborneTicks);
    }

    void RaceAudio::UpdateEngineAudio(NFS4::SimulationContext const &context, BaseCamera const &camera, CameraMode cameraMode, unsigned cameraTarget) {
        // Physics integrates at 64 Hz; audio controls and handling advance at 32 Hz.
        if (!m_engineAudio || (context.tick & 1u)) return;
        auto const vector = [](auto const &v) { return NFS4::AudioVector{v.x, v.y, v.z}; };
        NFS4::AudioVector listenerVelocity{};
        if (cameraMode == FOLLOW_CAR) {
            auto const target = m_racerManager.racers.at(cameraTarget)->vehicle;
            if (auto const *followed = target->GetNFS4Simulation()) listenerVelocity = vector(followed->state.collision.body.velocity);
        } else if (m_hasAudioCameraPosition && m_previousAudioCameraMode == cameraMode) {
            // Original 00427320 uses 32 times the listener delta.
            listenerVelocity = NFS4::OriginalAudioVector((camera.position - m_previousAudioCameraPosition) * 32.f);
        }
        m_previousAudioCameraPosition = camera.position;
        m_previousAudioCameraMode = cameraMode;
        m_hasAudioCameraPosition = true;
        m_engineSources.assign(m_racerManager.racers.size(), {});
        for (std::size_t index = 0; index < m_racerManager.racers.size(); ++index) {
            auto const *simulation = m_racerManager.racers[index]->vehicle->GetNFS4Simulation();
            if (!simulation) continue;
            auto const &body = simulation->state.collision.body;
            auto const &parameters = simulation->parameters.handling.vehicle.powertrain;
            m_engineSources[index] = {vector(body.position), vector(body.velocity), {body.basis[6], body.basis[7], body.basis[8]},
                                      simulation->state.handling.powertrain.rpm, parameters.idleRPM, parameters.gears.redlineRPM,
                                      simulation->command.throttle, true};
        }
        DriveEngines(m_engineSources, camera, listenerVelocity, std::bit_cast<std::int32_t>(context.tick), context.raceStartTick);
    }

    RaceAudio::EngineSource RaceAudio::SourceOf(Car const &car, glm::vec3 position, glm::vec3 velocity, glm::vec3 forward, int rpm, float throttle) const {
        int idle = int(car.assetData.physicsData.engineMinimumRpm), redline = int(car.assetData.physicsData.engineRedlineInRpm);
        if (auto const *simulation = car.GetNFS4Simulation()) {
            idle = simulation->parameters.handling.vehicle.powertrain.idleRPM;
            redline = simulation->parameters.handling.vehicle.powertrain.gears.redlineRPM;
        }
        return {NFS4::OriginalAudioVector(position), NFS4::OriginalAudioVector(velocity), NFS4::OriginalAudioVector(forward),
                std::max(rpm, idle), idle, redline, std::uint8_t(std::clamp(throttle, 0.f, 1.f) * 255.f), redline > idle};
    }

    // The player's car is the first.
    void RaceAudio::DriveEngines(std::span<EngineSource const> cars, BaseCamera const &camera, NFS4::AudioVector listenerVelocity,
                                 int tick, int raceStartTick) {
        if (cars.empty() || !cars[0].present) return;
        try {
            auto const &player = cars[0];
            NFS4::EngineAudioInput input{player.rpm, player.idle, player.redline, player.throttle};
            auto const listener = NFS4::ListenerFromView(camera.position, camera.viewMatrix);
            int const distance = NFS4::ListenerDistance(listener.position, player.position);
            input.distanceControl = std::bit_cast<std::int32_t>(std::uint32_t(distance) * std::uint32_t(distance));
            input.directionControl = distance ? NFS4::ListenerDirectionProjection(listener.position, player.position, player.forward) / distance : 0;
            input.panControl = NFS4::ListenerPan(listener.position, listener.right, listener.forward, player.position, false);
            input.rateControl = NFS4::ListenerDoppler(listener.position, player.position, &player.velocity, &listenerVelocity);
            m_nearbyAudioCandidates.clear();
            for (std::size_t index = 0; index < cars.size(); ++index)
                if (cars[index].present)
                    m_nearbyAudioCandidates.push_back({static_cast<std::uint32_t>(index + 1),
                        NFS4::ListenerDistance(listener.position, cars[index].position), index == 0, false, true});
            auto const nearby = NFS4::SelectNearbyCars(m_nearbyAudioCandidates, 1, 0, 4);
            for (unsigned rank = 0; rank < nearby.count; ++rank) {
                auto const &selected = nearby.slots[rank];
                auto const &other = cars[selected.id - 1];
                auto &sound = input.nearby[rank];
                sound.active = true;
                sound.carIndex = selected.id - 1;
                sound.distanceSquared = selected.distanceSquared;
                sound.pan = NFS4::ListenerPan(listener.position, listener.right, listener.forward, other.position, false);
                sound.doppler = NFS4::ListenerDoppler(listener.position, other.position, &other.velocity, &listenerVelocity);
                if (sound.doppler < 0) {
                    sound.active = false;
                    continue;
                }
                if (tick < raceStartTick && rank < m_startingGridEngines.size()) {
                    sound.pitch = NFS4::AdvanceStartingGridEngine(m_startingGridEngines[rank], rank, other.redline,
                                                                 tick, raceStartTick, m_engineRandom);
                } else if (std::int64_t(tick) < std::int64_t(raceStartTick) - 192) {
                    sound.pitch = 54; // Original fourth-slot early-grid fallback: 64 - 10.
                } else {
                    sound.pitch = NFS4::NearbyEnginePitch(other.rpm, other.redline);
                }
            }
            m_engineAudio->Update(input);
        } catch (std::exception const &error) {
            LOG(WARNING)<<"Engine audio stopped: "<<error.what();
            m_engineAudio.reset();
        }
    }

    namespace {
        // Distance to a sound and how far to the right of the view it is, -1 to 1.
        std::pair<float, float> Heard(glm::vec3 from, BaseCamera const &camera) {
            glm::vec3 const right{camera.viewMatrix[0][0], camera.viewMatrix[1][0], camera.viewMatrix[2][0]};
            auto const offset = from - camera.position;
            float const distance = glm::length(offset);
            return {distance, distance > .001f ? glm::dot(offset, right) / distance : 0.f};
        }
    }

    void RaceAudio::Describe(Car const &car, Replay::CarMoment &moment) const {
        auto const state = ReadRaceTelemetry(car);
        moment.kmh = car.GetSpeedKmHour();
        moment.skid = TyreSound(car);
        moment.throttle = std::clamp(state.throttle, 0.f, 1.f);
        moment.rpm = std::uint16_t(std::clamp(state.rpm > 0 ? state.rpm : int(car.assetData.physicsData.engineMinimumRpm), 0, 65535));
        moment.redline = std::uint16_t(std::clamp(state.redlineRpm, 0, 65535));
        moment.airborne = state.airborneTicks;
    }

    void RaceAudio::PlayMoment(std::span<Replay::CarMoment const> cars, std::span<glm::vec3 const> velocities, BaseCamera const &camera,
                               glm::vec3 listenerVelocity, std::uint64_t ticks, float seconds) {
        if (cars.empty()) return;
        if (m_musicIntensity)
            m_musicIntensity->store(unsigned(std::clamp(std::abs(cars[0].kmh) / 2.f, 0.f, 100.f)), std::memory_order_relaxed);
        for (std::size_t i = 0; i < cars.size(); ++i) {
            auto const [distance, lateral] = Heard(cars[i].position[0], camera);
            if (m_skidAudio) m_skidAudio->Update(i, cars[i].skid, distance, lateral);
            if (!m_nfs3EngineAudio) continue;
            if (i) m_nfs3EngineAudio->UpdateNearby(i - 1, cars[i].rpm, cars[i].redline, distance, lateral);
            else {
                m_nfs3EngineAudio->Update(cars[i].rpm, cars[i].redline, std::uint8_t(cars[i].throttle * 255.f), cars[i].airborne);
                float const closeness = std::clamp(1.f - (distance - 9.f) / 130.f, 0.f, 1.f);
                m_nfs3EngineAudio->Place(closeness * closeness, distance > 9.f ? lateral : 0.f);
            }
        }
        if (m_horn) m_horn->held.store(cars[0].horn && Heard(cars[0].position[0], camera).first < 90.f);
        m_engineSeconds += seconds;
        if (m_engineAudio && m_engineSeconds >= 1.f / 32) {
            m_engineSeconds = std::fmod(m_engineSeconds, 1.f / 32.f);
            m_engineSources.assign(cars.size(), {});
            for (std::size_t i = 0; i < cars.size() && i < m_racerManager.racers.size() && i < velocities.size(); ++i) {
                m_engineSources[i] = SourceOf(*m_racerManager.racers[i]->vehicle, cars[i].position[0], velocities[i],
                                              cars[i].rotation[0] * glm::vec3(0, 0, 1), cars[i].rpm, cars[i].throttle);
            }
            DriveEngines(m_engineSources, camera, NFS4::OriginalAudioVector(listenerVelocity), 1, 0);
        }
        UpdateAmbience(camera, ticks);
    }

    void RaceAudio::PlaySound(Replay::Sound const &sound, std::span<Replay::CarMoment const> cars, BaseCamera const &camera) {
        if (sound.kind == Replay::Sound::Kind::Countdown) PlayCountdown(sound.slot);
        if (sound.kind == Replay::Sound::Kind::Announcer && m_announcerSpeech) (void)m_announcerSpeech->Play(sound.slot);
        if (sound.kind == Replay::Sound::Kind::Impact && m_skidAudio && sound.car < cars.size())
            m_skidAudio->ImpactSound(sound.strength, Heard(cars[sound.car].position[0], camera).first);
    }

    void RaceAudio::UpdateMusic() {
        if (m_musicIntensity) {
            // Host speed-to-intensity mapping; the original game's exact control
            // calculation is not recovered. MAP branches remain asset-authored.
            constexpr float FullIntensitySpeedKmh = 200.f;
            float const speed = std::abs(m_playerAgent->vehicle->GetSpeedKmHour());
            m_musicIntensity->store(static_cast<unsigned>(std::clamp(speed / FullIntensitySpeedKmh * 100.f, 0.f, 100.f)),
                std::memory_order_relaxed);
        }
        if (m_music) {
            auto const error=m_music->Error();
            if (!error.empty()) {
                LOG(WARNING) << "Music stopped: " << error;
                m_music.reset();
            }
        }
    }
    // How hard a car's tyres are heard to slide, 0 to 1.
    float RaceAudio::TyreSound(Car const &car) {
        float strength = 0.f;
        float launch = 0.f;
        if (auto sim = car.GetNFS3Simulation()) {
            auto const &s = sim->State();
            launch = NFS3::LaunchSkid(sim->TickCount(), s.powertrain.gear, s.inputs.normalizedThrottle,
                                      car.GetSpeedKmHour(), s.powertrain.wheelspin, sim->Airborne());
        }
        for (unsigned wheel = 0; wheel < 4; ++wheel) {
            if (auto simulation = car.GetNFS3Simulation()) {
                auto const &state = simulation->State();
                auto const &contact = simulation->WheelContacts()[wheel];
                float const effect = NFS3::WheelEffectStrength(state.tires.frontSkid, state.tires.rearSkid, wheel,
                                                               simulation->Airborne(), simulation->RoadAlignment());
                strength = std::max(strength, NFS3::TireSound(std::max(effect, launch), contact.onPolygon, contact.surface,
                                                              unsigned(simulation->WeatherCondition())));
            } else if (auto simulation = car.GetNFS4Simulation()) {
                auto const &state = simulation->state;
                NFS4::WheelEffectInput input;
                input.roadAlignment = state.collision.body.normalInBody.y;
                input.airborne = state.road.landing.airborneTicks != 0;
                input.frontSlip = state.handling.tires.frontSlip;
                input.rearSlip = state.handling.tires.rearSlip;
                input.slipRatio = state.handling.slipRatio;
                float const effect = NFS4::WheelEffectStrength(input, wheel);
                // Wet pavement leaves no decal but the tyres are still audible.
                if (NFS4::SelectWheelMark(effect, state.preparedRoad.surface, 0) == NFS4::WheelMarkType::Rubber) {
                    auto const weather = state.preparedRoad.weather;
                    float const gain = weather == 0 ? 1.f : weather == 1 ? .65f : .35f;
                    strength = std::max(strength, gain * std::sqrt(effect));
                }
            } else {
                auto const &info = car.GetVehicle()->getWheelInfo(wheel);
                if (info.m_raycastInfo.m_isInContact && std::abs(car.GetSpeedKmHour()) > 5.f)
                    strength = std::max(strength, 1.f - float(info.m_skidInfo));
            }
        }
        return strength;
    }
    void RaceAudio::UpdateListener(BaseCamera const &activeCamera, std::uint64_t ticks) {
        if (m_skidAudio) {
            glm::vec3 const right{activeCamera.viewMatrix[0][0], activeCamera.viewMatrix[1][0], activeCamera.viewMatrix[2][0]};
            for (std::size_t index = 0; index < m_racerManager.racers.size(); ++index) {
                auto const &car = *m_racerManager.racers[index]->vehicle;
                float const strength = TyreSound(car);
                auto const offset = car.carBodyModel.position - activeCamera.position;
                float const distance = glm::length(offset);
                if (car.OriginalPhysics()) {
                    float const impact = car.TakeImpact();
                    if (auto const sim = car.GetNFS3Simulation(); sim && index == 0 && impact > 1.2f && m_track->Assets().nfsVersion == NFSVersion::NFS_4) {
                        auto const &hit = sim->Contact();
                        LOG(INFO) << "HS impact " << m_track->Assets().tag << " row=" << hit.row
                                  << " polygon=" << hit.polygon << " edges=" << hit.outsideEdges
                                  << " speedKmh=" << car.GetSpeedKmHour() << " strength=" << impact;
                    }
                    m_skidAudio->ImpactSound(impact, distance);
                    if (m_recording && impact > 1.2f) m_recording->Note({.kind = Replay::Sound::Kind::Impact, .car = unsigned(index), .strength = impact});
                }
                m_skidAudio->Update(index, strength, distance, distance > .001f ? glm::dot(offset, right) / distance : 0.f);
            }
        }
        if (m_nfs3EngineAudio) {
            glm::vec3 const right{activeCamera.viewMatrix[0][0], activeCamera.viewMatrix[1][0], activeCamera.viewMatrix[2][0]};
            std::size_t index = 0;
            for (auto const &racer : m_racerManager.racers) {
                if (racer == m_playerAgent) continue;
                auto const &car = *racer->vehicle;
                auto const state = ReadRaceTelemetry(car);
                auto const offset = car.carBodyModel.position - activeCamera.position;
                float const distance = glm::length(offset);
                int const rpm = state.rpm > 0 ? state.rpm : static_cast<int>(car.assetData.physicsData.engineMinimumRpm);
                m_nfs3EngineAudio->UpdateNearby(index++, rpm, state.redlineRpm, distance,
                    distance > .001f ? glm::dot(offset, right) / distance : 0.f);
            }
        }
        // High Stakes engines of cars on NFS III physics: nothing ticks UpdateEngineAudio then.
        auto const *player = m_playerAgent->vehicle->GetNFS3Simulation();
        if (m_engineAudio && player && player->TickCount() / 2 != m_engineTick) {
            m_engineTick = player->TickCount() / 2;
            m_engineSources.clear();
            for (auto const &racer : m_racerManager.racers) {
                auto const &car = *racer->vehicle;
                auto const state = ReadRaceTelemetry(car);
                m_engineSources.push_back(SourceOf(car, car.carBodyModel.position, car.GetWorldVelocity(),
                                                   car.carBodyModel.orientation * glm::vec3(0, 0, 1), state.rpm, state.throttle));
            }
            DriveEngines(m_engineSources, activeCamera, NFS4::OriginalAudioVector(m_playerAgent->vehicle->GetWorldVelocity()), 1, 0);
        }
        UpdateAmbience(activeCamera, ticks);
    }
    void RaceAudio::UpdateAmbience(BaseCamera const &activeCamera, std::uint64_t ticks) {
        if (m_trackAudio) {
            if (m_trackAudio->Stats().failed) {
                LOG(WARNING) << "Track audio stopped after a playback error";
                m_trackAudio.reset();
            } else {
                auto const listener = NFS4::ListenerFromView(activeCamera.position, activeCamera.viewMatrix);
                auto const &position = listener.position;
                (void)NFS4::QueryRoad(m_ambienceRoads ? *m_ambienceRoads : *m_physicsManager.GetNFS4RoadScene(), {position[0], position[1], position[2]}, m_audioRoadContact);
                NFS4::TrackAmbienceView view{listener.position, listener.right, listener.forward};
                view.originalTrack = NFS4::OriginalTrackIndex(m_track->Assets().name);
                m_trackAudio->Update(m_audioRoadContact.block, view, static_cast<std::uint32_t>(ticks));
            }
        }
    }
    void RaceAudio::UpdateWeather(unsigned intensity, std::span<WeatherEffects::RainDropSound const> sounds) {
        if (!m_rainSounds) return;
        m_rainSounds->SetIntensity(intensity);
        for (auto const &sound : sounds)
            (void)m_rainSounds->PlayImpact(sound.sample, sound.volume, static_cast<std::uint16_t>(sound.pan));
    }
    // The game of the track first; the PS1 disc has no such lines, so there it is the PC game's, the same voice.
    void RaceAudio::LoadAnnouncer() {
        if (Config::get().audio.effectsVolume <= 0) return;
        auto const version = m_track->Assets().nfsVersion;
        auto const root = std::filesystem::path(RESOURCE_PATH);
        std::filesystem::path const stakes = root / "NFS_4/data/audio/speech/english", third = root / "NFS_3/gamedata/audio/speech/english";
        if (version != NFSVersion::NFS_3 && version != NFSVersion::NFS_3_PS1 && version != NFSVersion::NFS_4 && version != NFSVersion::NFS_4_PS1) return;
        for (auto const &folder : version == NFSVersion::NFS_4 || version == NFSVersion::NFS_4_PS1 ? std::array{stakes, third} : std::array{third, stakes}) {
            try {
                LibOpenNFS::Shared::EaSoundBank const laps(folder / "lapeng.bnk"), finish(folder / "pgnorm.bnk");
                std::vector<PcmSample> samples;
                for (std::size_t i = 0; i < Announcer::Slots.size(); ++i) {
                    auto const &line = Announcer::Slots[i];
                    samples.push_back(PcmSample::FromBank(line.bank[0] == 'l' ? laps : finish, line.slot));
                    auto const &format = samples.back().Format();
                    m_announcerSeconds[i] = float(format.sampleFrames) / float(format.sampleRate);
                }
                m_announcerSpeech = std::make_unique<OneShotBank>(std::move(samples));
                m_announcerOutput = std::make_unique<AudioOutput>(*m_announcerSpeech, OneShotBank::OutputRate);
                return;
            } catch (std::exception const &error) {
                m_announcerSpeech.reset();
                LOG(WARNING) << "Announcer unavailable: " << error.what();
            }
        }
    }

    void RaceAudio::Announce(std::vector<Announcer::Line> const &lines) {
        if (m_announcerSpeech) m_announcements.insert(m_announcements.end(), lines.begin(), lines.end());
    }

    void RaceAudio::UpdateAnnouncer(float seconds) {
        m_announcerBusy = std::max(0.f, m_announcerBusy - seconds);
        if (m_announcerBusy > 0 || m_announcements.empty() || !m_announcerSpeech) return;
        auto const slot = unsigned(m_announcements.front());
        m_announcements.erase(m_announcements.begin());
        if (!m_announcerSpeech->Play(slot)) return;
        LOG(INFO) << "Announcer: " << Announcer::Slots[slot].bank << " " << Announcer::Slots[slot].slot;
        m_announcerBusy = m_announcerSeconds[slot] + .15f;
        if (m_recording) m_recording->Note({.kind = Replay::Sound::Kind::Announcer, .slot = slot});
    }

    void RaceAudio::PlayCountdown(unsigned sound) {
        if (m_countdownSpeech && !m_countdownSpeech->Play(sound)) LOG(WARNING) << "Countdown speech request dropped";
        if (m_recording) m_recording->Note({.kind = Replay::Sound::Kind::Countdown, .slot = sound});
    }
    void RaceAudio::SetPaused(bool paused) { AudioOutput::SetEffectsPaused(paused); }
    void RaceAudio::ApplyVolumes() {
        AudioOutput::SetEffectsVolume(Config::get().audio.effectsVolume);
        if (m_music) m_music->SetVolume(float(Config::get().audio.musicVolume));
    }
}
