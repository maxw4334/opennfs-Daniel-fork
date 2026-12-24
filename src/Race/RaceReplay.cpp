#include "../Util/FrameTrace.h"
#include "Replay/Archive.h"
#include "RaceSession.h"
#include "../Physics/CollisionMasks.h"
#include <algorithm>
#include <cmath>

// Recording a race while it is driven, and showing it again. Nothing is simulated a second time: every car, wheel, skid
// mark, puff of smoke and knocked-over sign was written down, so a replay looks the same for every game and physics
// model and can run in either direction.
namespace OpenNFS {
    namespace {
        VehicleRenderPose::Transforms PoseOf(Replay::CarMoment const &moment) {
            VehicleRenderPose::Transforms pose;
            for (std::size_t i = 0; i < pose.size(); ++i) {
                auto const &r = moment.rotation[i];
                auto const &p = moment.position[i];
                pose[i].setRotation(btQuaternion(r.x, r.y, r.z, r.w));
                pose[i].setOrigin(btVector3(p.x, p.y, p.z));
            }
            return pose;
        }
    }

    void RaceSession::_BeginRecording() {
        m_audio->SetRecording(&m_recording);
        m_skidMarkSystem.onMark = [this](SkidMarkSystem::Mark const &mark) {
            m_recordedMarks.push_back(mark);
            m_recordedMarks.back().time = m_recording.Now();
        };
        m_particles.onPuff = [this](VehicleParticles::Puff const &puff) {
            m_recordedPuffs.push_back(puff);
            m_recordedPuffs.back().time = m_recording.Now();
            if (m_recordedPuffs.size() > 400000) m_recordedPuffs.pop_front();
        };
        auto const consider = [&](std::shared_ptr<Entity> const &entity) {
            if (entity->Dynamic() && !entity->Animated()) m_props.push_back({entity, {}});
        };
        for (auto const &block : m_track->perTrackblockEntities)
            for (auto const &entity : block) consider(entity);
        for (auto const &entity : m_track->globalEntities) consider(entity);
    }

    void RaceSession::_Chirp(unsigned slot, float gain) {
        if (m_radarSound && m_radarSound->Play(slot, gain))
            m_recording.Note({.kind = Replay::Sound::Kind::Radar, .slot = slot, .strength = gain});
    }

    void RaceSession::_Record(float deltaTime) {
        // From the last moments on the grid; the flight round the cars before that is no race.
        if (m_originalStart && m_startSequence.Waiting() && m_startSequence.Frame().tick < NFS3::kRaceStartTick - 256) return;
        bool const due = m_recording.Advance(deltaTime);
        if (m_siren)
            m_siren->radio.Heard([&](std::array<unsigned, 12> const &words, unsigned count) {
                m_recording.Note({.kind = count ? Replay::Sound::Kind::Radio : Replay::Sound::Kind::RadioCut, .words = words, .wordCount = count});
            });
        if (!due) return;
        std::vector<Replay::CarMoment> cars(m_racerManager.racers.size());
        for (std::size_t i = 0; i < cars.size(); ++i) {
            auto const &racer = *m_racerManager.racers[i];
            auto &moment = cars[i];
            auto const pose = racer.vehicle->ShownPose();
            for (std::size_t part = 0; part < pose.size(); ++part) {
                moment.position[part] = Utils::bulletToGlm(pose[part].getOrigin());
                moment.rotation[part] = Utils::bulletToGlm(pose[part].getRotation());
            }
            m_audio->Describe(*racer.vehicle, moment);
            auto const &state = racer.vehicle->vehicleState;
            moment.gear = std::int8_t(std::clamp(ReadRaceTelemetry(*racer.vehicle).gear, -1, 20));
            moment.brakeLights = state.taillightsActive;
            moment.headlights = state.headlightsActive;
            moment.emergency = state.emergencyLights;
            moment.horn = i == 0 && !m_duty && m_inputManager.horn;
        }
        m_recording.Take(std::move(cars));

        double const now = m_recording.Now();
        if (!m_results.racers.empty() && !m_duty) m_recordedStandings.Set(now, m_results.racers.front().standing);
        for (auto &prop : m_props) {
            PropPose const pose{prop.entity->Model().position, prop.entity->Model().orientation};
            if (!prop.poses.Empty()) {
                auto const &last = prop.poses.Last();
                if (glm::distance(last.position, pose.position) < .02f && std::abs(glm::dot(last.rotation, pose.rotation)) > .9999f) continue;
            }
            prop.poses.Set(now, pose);
        }
        bool const same = m_recordedStrips.Empty() ? !m_strip :
            m_recordedStrips.Last().has_value() == m_strip.has_value() && (!m_strip || (m_recordedStrips.Last()->row == m_strip->row &&
                m_recordedStrips.Last()->from == m_strip->from));
        if (!same) m_recordedStrips.Set(now, m_strip);
    }

    float RaceSession::_Sight(glm::vec3 from, glm::vec3 to) const {
        btVector3 const a(from.x, from.y, from.z), b(to.x, to.y, to.z);
        btCollisionWorld::ClosestRayResultCallback ray(a, b);
        ray.m_collisionFilterGroup = COL_RAY;
        ray.m_collisionFilterMask = COL_TRACK;
        m_physicsManager.GetDynamicsWorld()->rayTest(a, b, ray);
        return ray.hasHit() ? float(ray.m_closestHitFraction) : 1.f;
    }

    bool RaceSession::StartReplay() {
        if (m_show || m_recording.Empty()) return false;
        auto const &assets = m_track->Assets();
        std::vector<Replay::Director::RoadPoint> road;
        for (auto const &row : assets.virtualRoad) {
            auto const edge = [](glm::vec3 wall) { // offsets from the middle; wide verges are not wanted
                float const length = glm::length(wall);
                return length > 11.f ? wall * (11.f / length) : length > 3.f ? wall : glm::vec3(0);
            };
            road.push_back({row.position, row.position - edge(row.leftWall), row.position + edge(row.rightWall)});
        }
        auto const originals = Replay::LoadTrackCameras(assets.nfsVersion == NFSVersion::NFS_3_PS1
            ? std::filesystem::path(RESOURCE_PATH) / "NFS_3_PS1" / assets.name : std::filesystem::path(assets.basePath));
        auto const sight = [this](glm::vec3 a, glm::vec3 b) { return _Sight(a, b); };
        m_show = std::make_unique<Show>(Show{Replay::Playhead(m_recording.Begin(), m_recording.End()),
            Replay::Director(road, originals, sight), ReplayCamera(m_inputManager), {}, {}, VehicleParticles(m_particles.Assets())});
        for (auto const &racer : m_racerManager.racers) {
            auto const &state = racer->vehicle->vehicleState;
            m_show->cars.push_back({racer->vehicle->ShownPose(), state.taillightsActive, state.headlightsActive, state.emergencyLights});
        }
        m_show->drawnSeconds = m_totalTime;
        m_inputManager.Attach();
        m_inputManager.SetDrivingCapture(false);
        m_escapeHeld = true;
        m_audio->ApplyVolumes();
        m_audio->SetMusicPaused(false);
        m_audio->SetRecording(nullptr); // sounds played again are not new ones
        if (m_siren) {
            m_siren->radio.Heard([](auto const &, unsigned) {});
            m_siren->radio.Again({}, 0);
        }
        LOG(INFO) << "Replay: " << m_recording.End() - m_recording.Begin() << " s, " << originals.size() << " original camera places of "
                  << m_show->director.Spots().size() << ", " << m_recordedMarks.size() << " marks, " << m_recordedPuffs.size() << " puffs";
        return true;
    }

    void RaceSession::_EndReplay() {
        for (std::size_t i = 0; i < m_show->cars.size(); ++i) {
            auto const &kept = m_show->cars[i];
            auto &car = *m_racerManager.racers[i]->vehicle;
            car.vehicleState.taillightsActive = kept.brakes;
            car.vehicleState.headlightsActive = kept.headlights;
            car.vehicleState.emergencyLights = kept.emergency;
            car.ShowPose(kept.pose);
        }
        for (auto &prop : m_props) {
            prop.entity->Update(0);
            m_track->cullTree.updateObject(prop.entity);
        }
        m_show.reset();
        m_audio->SetRecording(&m_recording);
        m_audio->SetHorn(false);
        // Back to the pause menu, where the race was left.
        AudioOutput::SetEffectsPaused(true);
        if (m_siren) {
            m_siren->Set(0, 0);
            m_siren->radio.Again({}, 0);
            m_siren->radio.Heard([](auto const &, unsigned) {});
        }
        m_escapeHeld = true;
    }

    void RaceSession::PutAside() {
        if (m_show) _EndReplay();
        m_audio->SetMusicPaused(true);
        AudioOutput::SetEffectsPaused(true);
    }

    void RaceSession::_UpdateReplay(float deltaTime) {
        auto &show = *m_show;
        auto &racers = m_racerManager.racers;
        m_inputManager.Scan(false);
        bool const escape = m_inputManager.escape && !m_escapeHeld;
        m_escapeHeld = m_inputManager.escape;

        double const before = show.tape.Step(deltaTime), now = show.tape.Time(), pace = show.tape.Pace();
        double const moved = now - before;
        bool const running = moved != 0;
        float const wall = running ? deltaTime : 0.f;
        show.drawnSeconds += std::abs(moved);
        m_physicsManager.UpdateTrackPresentation(float(std::abs(moved)));

        auto *loaded = show.loaded.get();
        auto &recording = loaded ? loaded->recording : m_recording;
        auto &savedMarks = loaded ? loaded->marks : m_recordedMarks;
        auto &savedPuffs = loaded ? loaded->puffs : m_recordedPuffs;
        auto &savedStrips = loaded ? loaded->strips : m_recordedStrips;
        auto &props = loaded ? loaded->props : m_props;
        auto &savedStandings = loaded ? loaded->standings : m_recordedStandings;
        // The cars.
        auto const cars = recording.At(now);
        std::vector<glm::vec3> velocities(cars.size());
        double const span = .06;
        auto const earlier = recording.At(std::max(show.tape.Begin(), now - span)), later = recording.At(std::min(show.tape.End(), now + span));
        for (std::size_t i = 0; i < cars.size() && i < racers.size(); ++i) {
            auto &car = *racers[i]->vehicle;
            car.vehicleState.taillightsActive = cars[i].brakeLights;
            car.vehicleState.headlightsActive = cars[i].headlights;
            car.vehicleState.emergencyLights = cars[i].emergency;
            car.ShowPose(PoseOf(cars[i]));
            auto const step = later[i].position[0] - earlier[i].position[0];
            if (glm::length(step) < 16.f) velocities[i] = step * float((pace < 0 ? -1. : 1.) / (2 * span));
        }
        show.shown.resize(props.size());
        for (std::size_t i = 0; i < props.size(); ++i) {
            auto &prop = props[i];
            if (auto const *pose = prop.poses.At(now); pose && pose != show.shown[i]) {
                show.shown[i] = pose;
                prop.entity->ShowPose(pose->position, pose->rotation);
                m_track->cullTree.updateObject(prop.entity);
            }
        }

        FrameTrace::Get().Mark("replay poses");
        // Marks lie there from the moment they were made. Smoke cannot be unblown: none while rewinding or after a jump.
        auto const madeBy = [&](auto const &list, double time) {
            return std::size_t(std::upper_bound(list.begin(), list.end(), time, [](double t, auto const &x) { return t < x.time; }) - list.begin());
        };
        std::size_t const marks = madeBy(savedMarks, now);
        if (marks != show.marksShown) {
            show.marks.Show({savedMarks.data(), marks}, m_track->Assets().trackBlocks.size(), show.marksShown);
            show.marksShown = marks;
        }
        if (moved > 0 && moved < 1.) {
            for (std::size_t i = madeBy(savedPuffs, before), end = madeBy(savedPuffs, now); i < end; ++i) show.puffs.Again(savedPuffs[i]);
            auto const tick = std::uint64_t(show.puffTicks);
            show.puffTicks += moved * 64.;
            for (auto next = tick; next < std::uint64_t(show.puffTicks); ++next) show.puffs.Advance(next);
        } else if (moved < 0) show.puffs.Clear();

        FrameTrace::Get().Mark("replay effects");
        // The picture.
        show.car = std::min(show.car, cars.size() - 1);
        auto const &star = cars[show.car];
        auto const shot = show.director.Film({star.position[0], star.rotation[0], velocities[show.car]}, wall,
                                             [this](glm::vec3 a, glm::vec3 b) { return _Sight(a, b); });
        if (shot.cut) LOG(DEBUG) << "Replay shot at " << now << " s from " << glm::distance(shot.eye, star.position[0]) << " m" << (shot.onCar ? ", on the car" : "");
        show.camera.Aim(shot.eye, shot.target, shot.onCar ? star.rotation[0] * glm::vec3(0, 1, 0) : glm::vec3(0, 1, 0), shot.lens);
        show.camera.UpdateFrustum();
        m_orbitalManager.Update(show.camera);

        FrameTrace::Get().Mark("replay camera");
        // The sound. Loops follow the moment in both directions; single sounds and speech only make sense forwards, and
        // speech not when everything runs away under it.
        AudioOutput::SetEffectsPaused(!running);
        if (running) {
            m_audio->PlayMoment(cars, velocities, show.camera, shot.onCar ? velocities[show.car] : glm::vec3(0), std::uint64_t(show.drawnSeconds * 64.), deltaTime);
            bool const speech = pace > 0 && pace <= 2.;
            recording.Sounds(before, now, [&](Replay::Sound const &sound) {
                using Kind = Replay::Sound::Kind;
                if (sound.kind == Kind::Radio || sound.kind == Kind::RadioCut) {
                    if (m_siren && speech) m_siren->radio.Again(sound.words, sound.kind == Kind::Radio ? sound.wordCount : 0);
                } else if (sound.kind == Kind::Radar) {
                    if (m_radarSound) (void)m_radarSound->Play(sound.slot, sound.strength);
                } else if (sound.kind != Kind::Countdown || speech) m_audio->PlaySound(sound, cars, show.camera);
            });
            if (m_siren) {
                if (!speech) m_siren->radio.Again({}, 0);
                float volume = 0, pan = 0;
                glm::vec3 const right{show.camera.viewMatrix[0][0], show.camera.viewMatrix[1][0], show.camera.viewMatrix[2][0]};
                for (auto const &car : cars) {
                    if (!car.emergency) continue;
                    auto const offset = car.position[0] - show.camera.position;
                    float const distance = glm::length(offset), level = std::clamp(1.f - distance / 250.f, 0.f, 1.f);
                    if (level > volume) { volume = level; pan = distance > .001f ? glm::dot(offset, right) / distance : 0.f; }
                }
                m_siren->Set(volume, pan);
            }
        }

        auto const *strip = savedStrips.At(now);
        m_renderer.SetSpikeStrip(strip ? *strip : std::nullopt);
        ParamData params = m_userParams;
        params.drawMirror = false;
        // The gauges as they stood.
        RaceTelemetry gauges = ReadRaceTelemetry(*racers.front()->vehicle);
        gauges.speedMetresPerSecond = std::abs(cars[0].kmh) / 3.6f;
        gauges.rpm = cars[0].rpm;
        gauges.gear = cars[0].gear;
        gauges.throttle = cars[0].throttle;
        auto const *standing = savedStandings.At(now);
        // Debug tools can still pick another car or track, as in the race.
        FrameTrace::Get().Mark("replay sound");
        m_assetChanged = m_renderer.Render(float(show.drawnSeconds), float(std::abs(moved)), show.camera, m_cameras.Spline(),
                                           m_orbitalManager.GetActiveGlobalLight(), params, m_loadedAssets, racers, m_targetedEntity,
                                           &show.marks, standing ? std::optional{*standing} : std::nullopt, nullptr, {}, {}, &show.puffs, &gauges);
        FrameTrace::Get().Mark("replay draw");
        if (running) m_audio->UpdateWeather(m_renderer.RainIntensity(), m_renderer.WeatherSounds());

        // File operations happen only while paused. Keep the live race intact when browsing other takes.
        if (!show.files && ImGui::IsKeyPressed(ImGuiKey_F6, false)) {
            while (!show.tape.Paused()) show.tape.TogglePlay();
            show.files = true;
            show.message.clear();
            show.names.clear();
            try {
                if (std::filesystem::exists("Replays"))
                    for (auto const &entry : std::filesystem::directory_iterator("Replays")) {
                        auto name = entry.path().filename().string();
                        if (Replay::Archive::Valid(name) && std::filesystem::is_regular_file(entry.path() / "race.rpl"))
                            show.names.push_back(name);
                    }
                std::sort(show.names.begin(), show.names.end());
            } catch (std::exception const &e) { show.message = e.what(); }
        }
        if (show.files) {
            namespace fs = std::filesystem;
            ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x*.5f,ImGui::GetIO().DisplaySize.y*.5f), ImGuiCond_Appearing, ImVec2(.5f,.5f));
            ImGui::SetNextWindowSize(ImVec2(520,360), ImGuiCond_Appearing);
            if (ImGui::Begin("Race replays", &show.files, ImGuiWindowFlags_NoCollapse)) {
                ImGui::TextUnformatted("Load with the same track, mode and car lineup.");
                ImGui::InputText("Name",show.title,sizeof show.title);
                bool const save = ImGui::Button("Save replay");
                ImGui::SameLine();
                if (ImGui::Button("Close") || escape) show.files = false;
                std::string name = show.title;
                bool load = false;
                if (ImGui::BeginListBox("##saved", ImVec2(-1,155))) {
                    for (auto const &item : show.names)
                        if (ImGui::Selectable(item.c_str())) { name = item; load = true; }
                    ImGui::EndListBox();
                }
                if (save || load) try {
                    if (!Replay::Archive::Valid(name))
                        throw std::runtime_error("Use letters, digits, internal spaces, - or _");
                    auto const dir = fs::path("Replays") / name;
                    auto const &assets = m_track->Assets();
                    auto setup = std::to_string(int(assets.nfsVersion)) + "/" + assets.name + "/" +
                        std::to_string(m_props.size()) + (m_duty ? "/police" : m_siren ? "/pursuit" : "/race");
                    for (auto const &r : racers)
                        setup += "/" + std::to_string(int(r->vehicle->assetData.tag)) + "/" + r->vehicle->assetPath;
                    if (load) {
                        auto next = std::make_unique<Show::Take>();
                        for (auto const &prop : m_props) next->props.push_back({prop.entity,{}});
                        Replay::Archive input(dir / "race.rpl",true,setup);
                        input.Tape(next->recording,racers.size());
                        input.Scene(next->marks,next->puffs,next->strips,next->props,next->standings);
                        input.Finish();
                        show.tape = Replay::Playhead(next->recording.Begin(),next->recording.End());
                        show.loaded = std::move(next);
                        show.shown.clear();
                        show.marks.Show({},assets.trackBlocks.size());
                        show.marksShown = 0;
                        show.puffs.Clear();
                        show.puffTicks = 0;
                        show.director.Cut();
                        if (m_siren) m_siren->radio.Again({},0);
                        show.files = false;
                    } else {
                        fs::create_directories("Replays");
                        if (!fs::create_directory(dir)) throw std::runtime_error("Name already used. Choose another.");
                        try {
                            Replay::Archive output(dir / "saving.tmp",false,setup);
                            output.Tape(recording,racers.size());
                            output.Scene(savedMarks,savedPuffs,savedStrips,props,savedStandings);
                            output.Finish();
                            fs::rename(dir / "saving.tmp",dir / "race.rpl");
                        } catch (...) {
                            std::error_code ec;
                            fs::remove(dir / "saving.tmp",ec);
                            fs::remove(dir,ec);
                            throw;
                        }
                        show.names.push_back(name);
                        show.message = "Saved " + fs::absolute(dir).string();
                    }
                } catch (std::exception const &e) { show.message = e.what(); }
                ImGui::TextWrapped("%s",show.message.c_str());
            }
            ImGui::End();
            return;
        }
        auto const orders = show.bar.Draw(show.tape, show.car ? racers[show.car]->name : "You", Replay::Director::Name(show.director.Selected()),
            int(show.director.Selected()) + 1,
            {m_inputManager.menuActions, m_inputManager.cycleCamera, int(m_inputManager.shiftUp) - int(m_inputManager.shiftDown)}, deltaTime);
        if (orders.play) show.tape.TogglePlay();
        if (orders.forward) show.tape.Run(Replay::Playhead::Motion::Forward);
        if (orders.rewind) show.tape.Run(Replay::Playhead::Motion::Rewind);
        if (orders.speed) show.tape.Faster(orders.speed);
        if (orders.camera) show.director.Next();
        if (orders.car) {
            // Ordinary traffic is no star.
            int const stars = int(std::min(m_racerManager.PoliceEnd(), cars.size()));
            show.car = std::size_t((int(show.car) + orders.car + stars) % stars);
            show.director.Cut();
        }
        if (orders.seek) {
            if (std::abs(*orders.seek - now) > .5) {
                show.director.Cut();
                show.puffs.Clear();
                if (m_siren) m_siren->radio.Again({}, 0);
            }
            show.tape.Seek(*orders.seek);
        }
        if (escape || orders.leave) _EndReplay();
    }
}
