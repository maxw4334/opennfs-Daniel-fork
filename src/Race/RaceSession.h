#pragma once
#include "../Audio/RaceAudio.h"

#include <GL/glew.h>
#include <GLFW/glfw3.h>

#include "../Camera/RaceCameras.h"
#include "../Config.h"
#include "../Input/InputManager.h"
#include "../Physics/PhysicsManager.h"
#include "../Renderer/Renderer.h"
#include "../Scene/Track.h"
#include "../Util/Logger.h"
#include "Agents/PlayerAgent.h"
#include "NFS3/RaceStartSequence.h"
#include "OrbitalManager.h"
#include "RaceField.h"
#include "RaceResults.h"
#include "TrackRecords.h"
#include "CircuitTiming.h"
#include "../UI/RacePauseMenu.h"
#include "../UI/ReplayBar.h"
#include "../Camera/ReplayCamera.h"
#include "Replay/Director.h"
#include "Replay/Library.h"
#include "RacerManager.h"
#include "PursuitDirector.h"
#include "PoliceDuty.h"
#include "TrafficStop.h"
#include "PursuitSupport.h"
#include "../Audio/SirenPlayback.h"
#include "../Audio/OneShotBank.h"
#include "SkidMarkSystem.h"
#include "VehicleParticles.h"
#include <deque>

namespace OpenNFS {
    class RaceSession {
    public:
        RaceSession(std::shared_ptr<GLFWwindow> const &window, std::shared_ptr<Logger> const &onfsLogger,
                    std::vector<NfsAssetList> const &installedNFS, std::shared_ptr<Track> const &currentTrack,
                    std::shared_ptr<Car> const &currentCar, AssetData &assetData, Replay::Header const *replay = nullptr);
        ~RaceSession();

        // New state-friendly interface
        void Update(float deltaTime);
        void SetPaused(bool paused);
        bool IsPaused() const { return m_paused; }
        [[nodiscard]] unsigned ActiveParticleCount() const { return m_particles.ActiveCount(); }
        [[nodiscard]] bool IsFinished() const;
        [[nodiscard]] bool AssetChanged() const;
        // Watch what has been driven so far. False when there is nothing to see yet. From the pause menu it ends back
        // there; after the race ReplayClosed tells when the viewer has left.
        bool StartReplay();
        [[nodiscard]] bool Replaying() const { return m_show != nullptr; }
        [[nodiscard]] bool HasReplay() const { return !m_recording.Empty(); }
        [[nodiscard]] Replay::Playhead *ReplayTape() { return m_show ? &m_show->tape : nullptr; } // for tools
        [[nodiscard]] float _Sight(glm::vec3 from, glm::vec3 to) const;
        [[nodiscard]] Replay::Director *ReplayDirector() { return m_show ? &m_show->director : nullptr; }
        // Saved replays. A session made for one (the constructor's last argument) is only good for watching it.
        std::string SaveReplay(std::string const &name);
        void LoadReplay(Replay::Archive &file);
        // Quiet while another screen is up, with the race kept for its replay.
        void PutAside();
        [[nodiscard]] PoliceDuty const *Duty() const { return m_duty.get(); }
        // For tools: per police car the racer it is on, or -1; whether it is on a roadblock; who is not to be chased now.
        [[nodiscard]] std::vector<int> const &PoliceTargets() const { return m_policeTargets; }
        [[nodiscard]] bool OnRoadblock(std::size_t racer) const { return _OnRoadblock(racer); }
        [[nodiscard]] std::size_t Competitors() const { return m_racerManager.competitors; }
        [[nodiscard]] bool Spared(std::size_t racer) const { return !m_pursuit || m_pursuit->LetGo(racer) || m_pursuit->Arrested(racer); }
        // As if the player pressed the siren key or one of the radio calls (0 backup, 1 roadblock, 2 spikes).
        void PressDuty(bool siren, int call = -1);
        [[nodiscard]] bool IsArrested(std::size_t racer) const { return m_pursuit && m_pursuit->Arrested(racer); }
        [[nodiscard]] bool StoppedOrArrested(std::size_t racer) const { return m_pursuit && (m_pursuit->Stopped(racer) || m_pursuit->Arrested(racer)); }
        [[nodiscard]] double RecordedSeconds() const { return m_recording.End(); }
        [[nodiscard]] int PursuitTickets() const { return m_pursuit ? m_pursuit->Tickets() : -1; }
        [[nodiscard]] PlayerAgent &Player() { return *m_playerAgent; }
        [[nodiscard]] std::vector<std::shared_ptr<CarAgent>> const &Racers() const { return m_racerManager.racers; }
        [[nodiscard]] LibOpenNFS::Track const &TrackAssets() const { return m_track->Assets(); }
        [[nodiscard]] bool Arrested() const { return m_pursuit && m_pursuit->Arrested(); }
        [[nodiscard]] std::optional<RaceResults> Results() const {
            return m_finishing && m_finished ? std::optional{m_results} : std::nullopt;
        }
        [[nodiscard]] AssetData const &GetLoadedAssets() const {
            return m_loadedAssets;
        }

    private:
        BaseCamera &_GetActiveCamera() {
            return m_cameras.Active(m_userParams, m_originalStart && m_startSequence.Waiting());
        }
        void _UpdateRaceField(float deltaTime);

        // Replays (RaceReplay.cpp).
        void _BeginRecording();
        void _ExchangeReplay(Replay::Archive &file);
        void _Record(float deltaTime);
        void _UpdateReplay(float deltaTime);
        void _EndReplay();
        void _Chirp(unsigned slot, float gain);
        struct PropPose { glm::vec3 position{}; glm::quat rotation{1, 0, 0, 0}; };
        struct Prop { std::shared_ptr<Entity> entity; Replay::Changes<PropPose> poses; PropPose const *shown{}; };
        Replay::Recording m_recording;
        bool m_fromFile{};
        std::vector<SkidMarkSystem::Mark> m_recordedMarks;
        std::deque<VehicleParticles::Puff> m_recordedPuffs;
        Replay::Changes<std::optional<SpikeStrip>> m_recordedStrips;
        std::vector<Prop> m_props;
        Replay::Changes<RaceStanding> m_recordedStandings;
        struct Show {
            Replay::Playhead tape;
            Replay::Director director;
            ReplayCamera camera;
            ReplayBar bar;
            SkidMarkSystem marks;
            VehicleParticles puffs;
            std::size_t marksShown{};
            std::size_t car{};
            bool atStop{};
            float stopReach{-1.f};
            double drawnSeconds{};  // runs on in either direction, for weather and moving scenery
            double puffTicks{};
            // To put back afterwards.
            struct Kept { VehicleRenderPose::Transforms pose; bool brakes{}, headlights{}, emergency{}; };
            std::vector<Kept> cars;
        };
        std::unique_ptr<Show> m_show;

        RacePauseMenu m_pauseMenu;
        bool m_paused{}, m_escapeHeld{true}, m_finished{};
        AssetData &m_loadedAssets;
        std::optional<Entity *> m_targetedEntity;

        InputManager m_inputManager;
        std::shared_ptr<Track> m_track;
        std::shared_ptr<PlayerAgent> m_playerAgent;
        RaceCameras m_cameras;
        ChaseClearance m_clearance;

        PhysicsManager m_physicsManager;
        Renderer m_renderer;
        RacerManager m_racerManager;
        OrbitalManager m_orbitalManager;
        SkidMarkSystem m_skidMarkSystem;
        VehicleParticles m_particles;
        UIManager m_uiManager;

        ParamData m_userParams;
        uint64_t m_ticks{0}; // Engine ticks elapsed
        float m_totalTime{0};
        bool m_assetChanged{false};
        std::unique_ptr<RaceFieldTiming> m_fieldTiming;
        std::unique_ptr<CircuitTiming> m_circuitTiming;
        RaceResults m_results;
        void _Announce(); // laps, the finish and the track's records
        std::unique_ptr<TrackRecords> m_records;
        std::size_t m_lapsAnnounced{};
        std::optional<TrackRecords::Placed> m_placed;
        bool m_finishing{};
        std::vector<double> m_roadDistances;
        double m_fieldSeconds{};
        void _UpdatePursuit(float deltaTime);
        void _DrawPursuitHud();
        // Tickets and arrests at the roadside (RaceStops.cpp): the officer beside the car, the camera round the player's,
        // and the car back on the road afterwards.
        struct Stopped { bool held{}; float seconds{}; std::optional<Officer> officer; };
        void _UpdateStop(std::size_t racer, bool stopped, bool arrested, float deltaTime);
        void _ShowOfficers();
        [[nodiscard]] unsigned _LocalOfficer() const;
        [[nodiscard]] TrafficStop::Box _BoxOf(std::size_t racer) const;
        std::vector<Stopped> m_stopped; // per racer
        // Whose stop the camera goes round: the player's own, or the one the player has just made on duty.
        static constexpr std::size_t kNobody = std::size_t(-1);
        std::size_t m_watched{};
        void _WatchStop(std::size_t racer);
        void _StopWatching();
        [[nodiscard]] TrafficStop::View _StopView(TrafficStop::Box const &car, std::optional<Officer> const &officer, float seconds, float length, float &reach, float deltaTime) const;
        float m_stopView{-1.f};          // how far out the camera is, held in by walls; negative at the start
        bool m_skipHeld{};
        Replay::Changes<std::vector<Officer>> m_recordedOfficers;
        std::vector<Officer> m_officers;
        std::unique_ptr<PursuitDirector> m_pursuit;
        void _LoadPoliceAudio();
        // The player in a police car (Hot Pursuit: Police). Racers in PoliceDuty are racers[1..] here.
        void _UpdateDuty(float deltaTime);
        void _DrawDutyHud();
        void _CallSupport(PursuitSupport::Kind kind);
        [[nodiscard]] int _TicketsOf(std::size_t racer) const;
        std::unique_ptr<PoliceDuty> m_duty;
        std::vector<PoliceDuty::Racer> m_dutyRacers;
        std::vector<PoliceDuty::Unit> m_dutyUnits;
        bool m_sirenOn{}, m_sirenHeld{};
        std::size_t m_quarry{}; // racer the roadblock or strip is for; 0 unless on duty
        std::unique_ptr<SirenPlayback> m_siren;
        // Radar detector: NFS III's chirp (gen.bnk slot 5) repeats faster as the nearest cop closes in.
        std::unique_ptr<OneShotBank> m_radarSound;
        std::unique_ptr<AudioOutput> m_radarOutput;
        float m_radarLevel{}, m_radarTimer{};
        // Roadblocks and spike strips an officer has asked for, set up on the road ahead of a chased player.
        bool _OnRoadblock(std::size_t racer) const;
        void _UpdateRoadblock(float deltaTime);
        void _UpdateSpikeStrip(float deltaTime);
        float m_chasedSeconds{}, m_roadblockSeconds{};
        PursuitSupport m_support{FirstSupport()}; // not the same order every race
        static unsigned FirstSupport();
        std::optional<SpikeStrip> m_strip;
        std::vector<glm::vec3> m_stripBefore; // each racer's position a frame ago
        struct FlatTyres { float seconds{}; int tickets{}; };
        std::vector<FlatTyres> m_flat;
        int m_nearestChaser{-1}; // patrol unit closest behind the player
        std::optional<unsigned> m_roadblockRow;
        std::vector<int> m_policeTargets; // per police car: the racer it is on, or -1
        std::vector<std::size_t> m_roadblockUnits; // racers in the current or last roadblock
        bool m_roadblockWarned{};
        float m_roadblockChase{}; // seconds the breached roadblock's cars keep chasing
        std::unique_ptr<AudioOutput> m_sirenOutput;
        std::string m_pursuitMessage;
        float m_pursuitMessageSeconds{};
        NFS3::RaceStartSequence m_startSequence;
        bool m_originalStart{};
        std::unique_ptr<RaceAudio> m_audio;
    };
} // namespace OpenNFS
