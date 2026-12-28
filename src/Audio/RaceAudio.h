#pragma once
#include "NFS3/EnginePlayback.h"
#include "NFS3/RainPlayback.h"
#include "NFS4/EnginePlayback.h"
#include "NFS4/MusicSelection.h"
#include "NFS4/NearbyCars.h"
#include "NFS4/StartingGridEngine.h"
#include "NFS4/TrackPlayback.h"
#include "OneShotBank.h"
#include "../Race/Announcer.h"
#include "SkidPlayback.h"
#include "StreamingMusic.h"
#include "../Race/RacerManager.h"
#include "../Camera/BaseCamera.h"
#include "../Race/Replay/Recording.h"
#include "../Renderer/WeatherDraw.h"

namespace OpenNFS {
    namespace PS1 {
        class Horn final : public AudioSource {
            PcmSample sample;
            SampleVoice voice;
          public:
            std::atomic<bool> held{};
            explicit Horn(PcmSample pcm) : sample(std::move(pcm)) {}
            void Render(std::span<float> out) noexcept override {
                std::fill(out.begin(),out.end(),0.f);
                if (!held.load()) { voice.Stop(); return; }
                if (!voice.Playing()) voice.Start(sample);
                voice.Mix(out,44100,4096,.25f,.25f);
            }
        };
    }
    class RaceAudio {
      public:
        RaceAudio(std::shared_ptr<Track> const &track, std::shared_ptr<PlayerAgent> const &player,
                  RacerManager const &racers, PhysicsManager const &physics);
        ~RaceAudio();
        void UpdatePlayerEngineAudio();
        void UpdateEngineAudio(NFS4::SimulationContext const &context, BaseCamera const &camera,
                               CameraMode cameraMode, unsigned cameraTarget);
        void UpdateMusic();
        void UpdateListener(BaseCamera const &activeCamera, std::uint64_t ticks);
        void UpdateWeather(unsigned intensity, std::span<WeatherEffects::RainDropSound const> sounds);
        void SetHorn(bool held) { if (m_horn) m_horn->held.store(held); }
        void PlayCountdown(unsigned sound);
        // One line after the other; UpdateAnnouncer starts the next when the last has ended.
        void Announce(std::vector<Announcer::Line> const &lines);
        void UpdateAnnouncer(float seconds);
        [[nodiscard]] bool Announcing() const { return m_announcerBusy > 0 || !m_announcements.empty(); }
        void SetPaused(bool paused);
        void SetMusicPaused(bool paused) { if (m_music) m_music->SetPaused(paused); }
        // Replays: what a car sounds like now, and all cars as they sounded then, heard from the replay's camera.
        void SetRecording(Replay::Recording *recording) { m_recording = recording; }
        void Describe(Car const &car, Replay::CarMoment &moment) const;
        void PlayMoment(std::span<Replay::CarMoment const> cars, std::span<glm::vec3 const> velocities, BaseCamera const &camera,
                        glm::vec3 listenerVelocity, std::uint64_t ticks, float seconds);
        void PlaySound(Replay::Sound const &sound, std::span<Replay::CarMoment const> cars, BaseCamera const &camera);
        void ApplyVolumes();
      private:
        // One car for the High Stakes engine mixer, in the original's coordinates.
        struct EngineSource {
            NFS4::AudioVector position{}, velocity{}, forward{};
            int rpm{}, idle{}, redline{};
            std::uint8_t throttle{};
            bool present{};
        };
        [[nodiscard]] EngineSource SourceOf(Car const &car, glm::vec3 position, glm::vec3 velocity, glm::vec3 forward, int rpm, float throttle) const;
        void DriveEngines(std::span<EngineSource const> cars, BaseCamera const &camera, NFS4::AudioVector listenerVelocity,
                          int tick, int raceStartTick);
        void UpdateAmbience(BaseCamera const &camera, std::uint64_t ticks);
        static float TyreSound(Car const &car);
        Replay::Recording *m_recording{};
        float m_engineSeconds{};
        std::vector<EngineSource> m_engineSources;
        std::shared_ptr<Track> m_track;
        std::shared_ptr<PlayerAgent> m_playerAgent;
        RacerManager const &m_racerManager;
        PhysicsManager const &m_physicsManager;
        std::shared_ptr<std::atomic<unsigned>> m_musicIntensity;
        std::unique_ptr<PS1::Horn> m_horn;
        std::unique_ptr<AudioOutput> m_hornOutput;
        std::unique_ptr<StreamingMusic> m_music;
        std::unique_ptr<OneShotBank> m_countdownSpeech;
        // Destroy the device before its source, so no callback outlives samples.
        std::unique_ptr<AudioOutput> m_countdownOutput;
        std::unique_ptr<OneShotBank> m_announcerSpeech;
        std::unique_ptr<AudioOutput> m_announcerOutput;
        std::array<float, std::size_t(Announcer::Line::Count)> m_announcerSeconds{};
        std::vector<Announcer::Line> m_announcements;
        float m_announcerBusy{};
        void LoadAnnouncer();
        std::unique_ptr<NFS3::RainPlayback> m_rainSounds;
        std::unique_ptr<AudioOutput> m_rainOutput;
        std::unique_ptr<SkidPlayback> m_skidAudio;
        std::unique_ptr<AudioOutput> m_skidOutput;
        glm::vec3 m_previousAudioCameraPosition{};
        CameraMode m_previousAudioCameraMode{CameraMode::FREE_LOOK};
        bool m_hasAudioCameraPosition{};
        std::vector<NFS4::NearbyCar> m_nearbyAudioCandidates;
        std::array<NFS4::StartingGridEngine, 3> m_startingGridEngines{};
        NFS4::MusicRandom m_engineRandom;
        std::unique_ptr<NFS3::EnginePlayback> m_nfs3EngineAudio;
        std::unique_ptr<AudioOutput> m_nfs3EngineOutput;
        std::unique_ptr<NFS4::EnginePlayback> m_engineAudio;
        std::unique_ptr<NFS4::TrackPlayback> m_trackAudio;
        NFS4::RoadContact m_audioRoadContact;
        std::optional<NFS4::RoadScene> m_ambienceRoads; // when the race itself drives on NFS III roads
        std::uint64_t m_engineTick{};
    };
}
