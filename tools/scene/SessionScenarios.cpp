#include "../../src/Race/Replay/Scenery.h"
#include <glm/gtx/quaternion.hpp>
#include "../../src/Preferences.h"
#include "../../src/GameState/RaceState.h"
#include "../../src/GameState/RaceLoadState.h"
#include "../../src/GameState/MainMenuState.h"
#include <sstream>
#include "../../src/Loaders/CarLoader.h"
#include <map>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include "../../src/Util/Watchdog.h"
#include "../../src/Loaders/TrackLoader.h"
#include "../../src/Physics/NFS3/NFS3Simulation.h"
#include "../../src/Race/RaceSession.h"
#include "../../src/Renderer/Renderer.h"
#include "Scenarios.h"
#include "../../src/Util/FrameTrace.h"
#include <algorithm>
#include <glm/gtx/quaternion.hpp>
#include <backends/imgui_impl_opengl3.h>
#include <chrono>
#include <fstream>
#include <iostream>
#include <set>
#ifdef _WIN32
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

namespace OpenNFS::Tools {
    // Seconds police spend doing nothing about a racer within 120 m, and standing still with their racer further off.
    struct IdlePolice {
        float idle{}, stuck{}, chasing{}, longest{};
        std::vector<float> still, since;
        float watched{}, chased{};
        unsigned escapes{};
        bool chasedBefore{};
        std::vector<char> waited;
        std::vector<float> sprung, pace;
        void Watch(RaceSession const &session) {
            auto const &targets = session.PoliceTargets();
            std::size_t const first = session.Competitors();
            auto const *duty = session.Duty();
            still.resize(targets.size());
            bool playerChased{};
            since.resize(targets.size());
            for (std::size_t c = 0; c < targets.size() && first + c < session.Racers().size(); ++c) {
                auto const &cop = *session.Racers()[first + c]->vehicle;
                // Cops driving into walls and pillars: a sudden loss of 30 km/h with no other car near.
                pace.resize(targets.size());
                float const now = std::abs(cop.GetSpeedKmHour());
                if (pace[c] - now > 30.f && !session.OnRoadblock(first + c)) {
                    bool alone = true;
                    for (std::size_t r = 0; r < session.Racers().size(); ++r) alone &= r == first + c || glm::distance(session.Racers()[r]->vehicle->carBodyModel.position, cop.carBodyModel.position) > 7.f;
                    if (alone) std::printf("\nWall: car %zu row %u, %.0f to %.0f km/h, %s\n", first + c, session.Racers()[first + c]->RoadRow(), pace[c], now, targets[c] >= 0 ? "chasing" : "patrol");
                }
                pace[c] = now;
                // A speed trap that springs must be moving and after somebody a few seconds later.
                waited.resize(targets.size());
                sprung.resize(targets.size(), -1.f);
                if (waited[c] && !session.Racers()[first + c]->trap) sprung[c] = 0.f;
                waited[c] = session.Racers()[first + c]->trap;
                if (sprung[c] >= 0.f && (sprung[c] += 1.f / 60) >= 5.f) {
                    std::printf("\nTrap: car %zu 5 s after springing: target %d, %.0f km/h, row %u\n", first + c, targets[c], std::abs(cop.GetSpeedKmHour()), session.Racers()[first + c]->RoadRow());
                    sprung[c] = -1.f;
                }
                auto gap = [&](std::size_t r) { return glm::distance(session.Racers()[r]->vehicle->carBodyModel.position, cop.carBodyModel.position); };
                float nearest = 1e9f;
                for (std::size_t r = duty ? 1 : 0; r < first; ++r)
                    if (duty ? duty->Wanted(int(r) - 1) && !duty->LetGo(r - 1) : !session.Spared(r)) nearest = std::min(nearest, gap(r));
                if (targets[c] >= 0) {
                    if (targets[c] == 0) playerChased = true;
                    chasing += 1.f / 60;
                    bool const slow = std::abs(cop.GetSpeedKmHour()) < 5.f;
                    still[c] = slow && gap(std::size_t(targets[c]) + (duty ? 1 : 0)) > 30.f ? still[c] + 1.f / 60 : 0.f;
                    if (still[c] > 3.f) stuck += 1.f / 60;
                } else still[c] = 0.f;
                bool const nothing = targets[c] < 0 && !session.Racers()[first + c]->trap && !session.OnRoadblock(first + c) && nearest < 120.f;
                since[c] = nothing ? since[c] + 1.f / 60 : 0.f;
                longest = std::max(longest, since[c]);
                idle += nothing / 60.f;
            }
            watched += 1.f / 60;
            chased += playerChased / 60.f;
            if (chasedBefore && !playerChased && !session.Spared(0)) ++escapes;
            chasedBefore = playerChased;
        }
        // Cars that end up past 80 degrees, and where.
        std::vector<char> over;
        std::array<float, 4> driven{}; // metres, player and rivals
        void Rolls(RaceSession const &session, float seconds) {
            for (std::size_t i = 0; i < driven.size() && i < session.Racers().size(); ++i)
                driven[i] += glm::length(session.Racers()[i]->vehicle->GetWorldVelocity()) / 60.f;
            // ONFS_FOLLOW=index: how one car gets into trouble.
            if (static auto const *who = std::getenv("ONFS_FOLLOW"); who && std::size_t(std::atoi(who)) < session.Racers().size()) {
                auto const &racer = *session.Racers()[std::size_t(std::atoi(who))];
                auto const &point = session.TrackAssets().virtualRoad[racer.RoadRow()];
                auto const &basis = racer.vehicle->GetVehicleRigidBody()->getWorldTransform().getBasis();
                auto const v = racer.vehicle->GetWorldVelocity();
                auto const *stakes = racer.vehicle->GetNFS4Simulation();
                if (int(seconds * 60 + .5f) % 6 == 0) {
                    float nearest = 1e9f; std::size_t other = 0;
                    for (std::size_t i = 0; i < session.Racers().size(); ++i)
                        if (auto const &car = session.Racers()[i]; car.get() != &racer)
                            if (float const d = glm::distance(car->vehicle->carBodyModel.position, racer.vehicle->carBodyModel.position); d < nearest) nearest = d, other = i;
                    std::printf("near car %zu %.1f m ", other, nearest);
                }
                if (int(seconds * 60 + .5f) % 6 == 0)
                    std::printf("car %.1f s row %u across %.1f up %.2f roof %.2f nose up %.2f %.0f km/h rising %.1f steer %.2f gas %.2f brake %.2f air %d surface %u clear %.2f\n", seconds, racer.RoadRow(),
                        glm::dot(racer.vehicle->carBodyModel.position - glm::vec3(point.position), glm::vec3(point.right)), racer.vehicle->carBodyModel.position.y - point.position.y, basis.getColumn(1).y(), basis.getColumn(2).y(),
                        glm::length(v) * 3.6f, v.y, racer.vehicle->vehicleState.steeringInput.value_or(0), racer.vehicle->vehicleState.throttlePedal, racer.vehicle->vehicleState.brakePedal,
                        stakes ? stakes->state.road.landing.airborneTicks : -1, stakes ? stakes->state.preparedRoad.surface : 0, stakes ? stakes->state.collision.body.clearance : 0.f);
            }
            over.resize(session.Racers().size());
            for (std::size_t i = 0; i < over.size(); ++i) {
                auto const &racer = *session.Racers()[i];
                float const up = racer.vehicle->GetVehicleRigidBody()->getWorldTransform().getBasis().getColumn(1).y();
                if (up < .17f && !over[i])
                    std::printf("\nRolled: car %zu %s at %.1f s, row %u, %.0f km/h\n", i, racer.vehicle->assetPath.c_str(), seconds, racer.RoadRow(), racer.vehicle->GetSpeedKmHour());
                if (up < .17f || up > .7f) over[i] = up < .17f;
            }
        }
        // Ordinary traffic: how much of its time it drives, and how often racers and police run into it.
        float driving{}, halted{};
        int hits{}, alone{};
        std::map<std::size_t, glm::vec3> before;
        int frames{};
        void Traffic(RaceSession const &session) {
            ++frames;
            for (std::size_t i = 0; i < session.Racers().size(); ++i) {
                auto const &racer = *session.Racers()[i];
                if (!racer.civilian) continue;
                float const kmh = std::abs(racer.vehicle->GetSpeedKmHour());
                (kmh > 8.f ? driving : halted) += 1.f / 60;
                auto const now = racer.vehicle->GetWorldVelocity();
                // Moments worth a picture (duty-session, ONFS_NO_DRAW=frame).
                auto const &me = *session.Racers().front()->vehicle;
                auto const to = racer.vehicle->carBodyModel.position - me.carBodyModel.position;
                if (std::getenv("ONFS_TRAFFIC_MOMENTS") && glm::length(to) < 28.f && glm::length(to) > 12.f)
                    std::printf("moment %d car %zu %s %.0f m\n", frames, i, racer.vehicle->assetData.id.c_str(), glm::dot(to, glm::normalize(me.GetWorldVelocity() + glm::vec3(1e-4f))));
                if (static auto const *who = std::getenv("ONFS_TRAFFIC_FOLLOW"); who && std::size_t(std::atoi(who)) == i && frames % 10 == 0) {
                    auto const &point = session.TrackAssets().virtualRoad[racer.RoadRow()];
                    auto const &body = racer.vehicle->GetVehicleRigidBody()->getWorldTransform();
                    auto const nose = racer.vehicle->GetVehicle()->getForwardVector();
                    auto const &state = racer.vehicle->vehicleState;
                    std::printf("follow %.1f s row %u across %.1f up %.1f heading %.2f (sideways %.2f) %.0f km/h steer %.2f gas %.2f brake %.2f gear %d\n", frames / 60.f, racer.RoadRow(),
                        glm::dot(racer.vehicle->carBodyModel.position - glm::vec3(point.position), glm::vec3(point.right)), racer.vehicle->carBodyModel.position.y - point.position.y,
                        glm::dot(glm::vec3(nose.x(), nose.y(), nose.z()), glm::vec3(point.forward)), glm::dot(glm::vec3(nose.x(), nose.y(), nose.z()), glm::vec3(point.right)),
                        glm::length(now) * 3.6f, state.steeringInput.value_or(state.gVehicleSteering), state.throttlePedal, state.brakePedal, int(state.requestedGear));
                }
                if (before.contains(i) && glm::distance(glm::vec2(now.x, now.z), glm::vec2(before[i].x, before[i].z)) > 2.5f) {
                    ++hits;
                    // Alone, or with another car?
                    float near = 1e9f;
                    for (std::size_t o = 0; o < session.Racers().size(); ++o)
                        if (o != i) near = std::min(near, glm::distance(session.Racers()[o]->vehicle->carBodyModel.position, racer.vehicle->carBodyModel.position));
                    alone += near > 7.f;
                    if (std::getenv("ONFS_TRAFFIC_KNOCKS")) {
                        auto const &point = session.TrackAssets().virtualRoad[racer.RoadRow()];
                        auto const off = racer.vehicle->carBodyModel.position - glm::vec3(point.position);
                        std::printf("\nknock %s car %zu %s row %u %s %.0f km/h, %.1f m across (walls %.1f %.1f), nearest car %.0f m\n", near > 7.f ? "wall" : "car", i, racer.vehicle->assetData.id.c_str(), racer.RoadRow(),
                            glm::dot(before[i], glm::vec3(point.forward)) < 0 ? "against" : "along", glm::length(before[i]) * 3.6f, glm::dot(off, glm::vec3(point.right)), -glm::length(point.leftWall), glm::length(point.rightWall), near);
                    }
                }
                before[i] = now;
            }
        }
        void Print() const {
            if (driving + halted > 0) std::printf("\nTraffic: driving %.0f%% of %.0f s, hard knocks %d, %d of them without another car near\n", 100 * driving / (driving + halted), driving + halted, hits, alone);
            std::printf("\nPlayer: chased %.0f of %.0f s, got away %u times\n", chased, watched, escapes);
            std::printf("\nPolice: chasing %.0f s, idle near a racer %.1f s (longest %.1f), stuck %.1f s\n", chasing, idle, longest, stuck);
            std::fflush(stdout);
        }
    };

    bool RunSessionScenario(SceneContext const &context, std::shared_ptr<Track> const &track) {
        // ONFS_TRAFFIC: 1 light, 2 heavy; none by default, so sessions compare with earlier ones.
        Config::get().race.traffic = std::getenv("ONFS_TRAFFIC") ? std::atoi(std::getenv("ONFS_TRAFFIC")) : 0;
        auto const &options = context.options;
        auto const &window = context.window;
        auto const &logger = context.logger;
        auto const version = options.version, carVersion = options.carVersion;
        auto &config = Config::get();
        constexpr int width = SceneContext::Width, height = SceneContext::Height;

        bool const drivingProbe = !options.mode.empty() && options.mode == "sustained-driving";
        if (!options.mode.empty() && (options.mode == "sustained-session" || drivingProbe)) {
#ifndef _WIN32
            if (drivingProbe)
                throw std::runtime_error("Scripted key input requires Windows");
#endif
            config.race.nRacers = 7;
            config.race.automaticTransmission = true;
            auto car = CarLoader::LoadCar(carVersion, options.carName.c_str());
            AssetData assets{carVersion, options.carName.c_str(), version, options.trackName.c_str()};
            RaceSession session(window, logger, {}, track, car, assets);
            constexpr unsigned framesPerSecond = 240, duration = 60;
            std::vector<double> samples;
            for (unsigned frame = 0; frame < framesPerSecond * duration; ++frame) {
#ifdef _WIN32
                // Feed only this probe window; never send input to the user's game.
                if (drivingProbe)
                    PostMessage(glfwGetWin32Window(window.get()), WM_KEYDOWN, 'W', 0);
#endif
                glfwPollEvents();
                auto const start = std::chrono::steady_clock::now();
                Renderer::NewFrame();
                session.Update(1.f / framesPerSecond);
                Renderer::EndFrame();
                glFinish();
                if (glGetError() != GL_NO_ERROR)
                    throw std::runtime_error("Sustained race GL error");
                samples.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
                if ((frame + 1) % (framesPerSecond * 5) == 0) {
                    std::sort(samples.begin(), samples.end());
                    std::cout << "Race second=" << (frame + 1) / framesPerSecond << " medianMs=" << samples[samples.size() / 2]
                              << " p95Ms=" << samples[samples.size() * 95 / 100] << " particles=" << session.ActiveParticleCount()
                              << " playerKmh=" << car->GetSpeedKmHour() << std::endl;
                    samples.clear();
                }
            }
            return true;
        }
        if (!options.mode.empty() && options.mode == "start-session") {
            config.race.nRacers = 7;
            config.race.automaticTransmission = true;
            auto car = CarLoader::LoadCar(carVersion, options.carName.c_str());
            AssetData assets{version, options.carName.c_str(), version, options.trackName.c_str()};
            RaceSession session(window, logger, {}, track, car, assets);
            auto const initial = car->GetVehicleRigidBody()->getWorldTransform().getOrigin();
            auto frame = [&] {
                glfwPollEvents();
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
                ImGui_ImplOpenGL3_NewFrame();
                ImGui_ImplGlfw_NewFrame();
                ImGui::NewFrame();
                session.Update(1.f / 64);
                Renderer::EndFrame();
                glFinish();
                if (glGetError() != GL_NO_ERROR)
                    throw std::runtime_error("Start scene GL error");
            };
            unsigned maximumParticles = 0;
            for (int tick = 1; tick <= 640; ++tick) {
                if (auto const *row = std::getenv("ONFS_LOOK_FROM"); row && tick == 40) {
                    session.Player().ResetToVroad(std::atoi(row), 0); // one picture from elsewhere
                    car->GetVehicleRigidBody()->activate(true);
                } else if (row && tick == 65) return true;
                frame();
                maximumParticles = std::max(maximumParticles, session.ActiveParticleCount());
                auto const position = car->GetVehicleRigidBody()->getWorldTransform().getOrigin();
                if (tick < 512 && !std::getenv("ONFS_LOOK_FROM") && (position - initial).length() > .1f)
                    throw std::runtime_error("Player moved away from grid before green");
                if (tick == 128 || tick == 600) {
                    session.SetPaused(true);
                    auto const particleCount = session.ActiveParticleCount();
                    for (int paused = 0; paused < 16; ++paused)
                        frame();
                    if (car->GetVehicleRigidBody()->getWorldTransform().getOrigin() != position)
                        throw std::runtime_error("Pre-start simulation advanced while paused");
                    if (session.ActiveParticleCount() != particleCount)
                        throw std::runtime_error("Particles advanced while paused");
                    session.SetPaused(false);
                }
                if (tick == 64 || tick == 256 || tick == 320 || tick == 384 || tick == 448 || tick == 512 || tick == 544 || tick == 600) {
                    std::vector<unsigned char> pixels(width * height * 3);
                    glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
                    std::ofstream output(options.output + "-" + std::to_string(tick) + ".ppm", std::ios::binary);
                    output << "P6\n" << width << ' ' << height << "\n255\n";
                    for (int y = height - 1; y >= 0; --y)
                        output.write(reinterpret_cast<char *>(pixels.data() + y * width * 3), width * 3);
                }
            }
            std::cout << "Production race start: CAN, pause, stationary grid, lights and GO completed\n";
            std::cout << "Maximum live vehicle particles: " << maximumParticles << '\n';
            return true;
        }
        if (!options.mode.empty() && options.mode == "pursuit-session") {
            // Hot Pursuit loop: park the player just past the first patrol after the countdown; the
            // cop must wake, close in and bust the stationary player (a ticket), twice, then arrest.
            config.race.hotPursuit = true;
            config.race.nRacers = 1;
            auto car = CarLoader::LoadCar(carVersion, options.carName.c_str());
            AssetData assets{carVersion, options.carName.c_str(), version, options.trackName.c_str()};
            RaceSession session(window, logger, {}, track, car, assets);
            auto const &road = track->Assets().virtualRoad;
            unsigned const copRow = unsigned((road.size() * 1) / 6 + road.size() / 12) % road.size();
            unsigned const playerRow = (copRow + 8) % road.size(); // just past the patrol, as after overtaking it
            auto place = [&] {
                auto const &point = road[playerRow];
                glm::vec3 const position = point.position + point.respawn;
                glm::quat const orientation{glm::conjugate(glm::toQuat(glm::lookAt(position, position - point.forward, point.normal)))};
                car->SetPositionOnRoad(position, orientation);
            };
            for (int frame = 0; frame < 60 * 70; ++frame) {
                glfwPollEvents();
                Renderer::NewFrame();
                if (frame == 60 * 10) place();   // after the countdown
                session.Update(1.f / 60);
                Renderer::EndFrame();
                if (session.Arrested()) {
                    std::cout << "Pursuit: arrested after " << frame / 60.f << " s\n";
                    return true;
                }
                if (frame % (60 * 5) == 0)
                    std::cout << "t=" << frame / 60 << " tickets=" << session.PursuitTickets() << '\n';
            }
            throw std::runtime_error("Pursuit session did not reach an arrest");
        }
        if (!options.mode.empty() && options.mode == "duty-session") {
            // A shift in a police car: a police driver in the player's seat, siren on, radioing for help in turn.
            config.race.hotPursuit = config.race.policePlayer = true;
            config.race.nRacers = 3;
            config.race.automaticTransmission = true;
            auto car = CarLoader::LoadCar(carVersion, options.carName.c_str());
            AssetData assets{carVersion, options.carName.c_str(), version, options.trackName.c_str()};
            RaceSession session(window, logger, {}, track, car, assets);
            RacerAgent driver(RacerData{"Officer", options.carName}, car, track, 9);
            driver.vehicle = car;
            car->ownDriver = true;
            driver.MakePolice();
            float close = 0, chasing = 0;
            session.Player().autopilot = [&] {
                int const suspect = session.Duty() ? session.Duty()->Suspect() : -1;
                if (suspect >= 0) {
                    auto const &chased = *session.Racers()[std::size_t(suspect) + 1]->vehicle;
                    driver.SetChase(chased.carBodyModel.position, chased.GetWorldVelocity(), 0);
                    chasing += 1.f / 60;
                    close += glm::distance(chased.carBodyModel.position, car->carBodyModel.position) < 40.f ? 1.f / 60 : 0.f;
                } else driver.SetChase(std::nullopt);
                driver.Simulate(1.f / 60);
            };
            int const seconds = std::getenv("ONFS_SESSION_SECONDS") ? std::atoi(std::getenv("ONFS_SESSION_SECONDS")) : 240;
            IdlePolice police;
            bool const alone = std::getenv("ONFS_DUTY_ALONE") != nullptr;
            int frame = 0;
            for (; frame < 60 * seconds && !(session.Duty() && session.Duty()->Over()); ++frame) {
                glfwPollEvents();
                Renderer::NewFrame();
                session.Update(1.f / 60);
                police.Watch(session);
                police.Traffic(session);
                police.Rolls(session, frame / 60.f);
                Renderer::EndFrame();
                if (auto const *skipped = std::getenv("ONFS_NO_DRAW"); skipped && std::atoi(skipped) > 1 && frame == std::atoi(skipped) + 4) {
                    std::vector<unsigned char> pixels(width * height * 3);
                    glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
                    std::ofstream out(options.output, std::ios::binary);
                    out << "P6\n" << width << ' ' << height << "\n255\n";
                    for (int y = height - 1; y >= 0; --y) out.write(reinterpret_cast<char const *>(pixels.data() + y * width * 3), width * 3);
                    return true;
                }
                if (frame == 60 * 14) session.PressDuty(true);
                if (!alone && frame > 60 * 15 && frame % (60 * 12) == 0) session.PressDuty(false, frame / (60 * 12) % 3);
                if (frame % (60 * 20) == 0) {
                    std::cout << "t=" << frame / 60 << " row=" << session.Player().RoadRow() << " km/h=" << int(car->GetSpeedKmHour());
                    if (auto const *duty = session.Duty())
                        for (std::size_t r = 0; r < 3; ++r)
                            std::cout << " | " << duty->TicketsOf(r) << (duty->Arrested(r) ? "A " : " ") << int(session.Racers()[r + 1]->vehicle->GetSpeedKmHour()) << " km/h "
                                      << int(glm::distance(session.Racers()[r + 1]->vehicle->carBodyModel.position, car->carBodyModel.position)) << " m";
                    std::cout << std::endl;
                }
            }
            auto const *duty = session.Duty();
            int arrested = 0, tickets = 0;
            for (std::size_t r = 0; duty && r < 3; ++r) { arrested += duty->Arrested(r); tickets += duty->TicketsOf(r); }
            police.Print();
            std::cout << "Duty: " << frame / 60 << " s, arrested " << arrested << " of 3, tickets " << tickets << ", by the player " << (duty ? duty->PlayerArrests() : 0)
                      << " + " << (duty ? duty->PlayerTickets() : 0) << ", within 40 m " << (chasing > 0 ? int(100 * close / chasing) : 0) << "% of " << int(chasing) << " s chasing" << std::endl;
            return true;
        }
        if (!options.mode.empty() && options.mode == "reload-session") {
            // Race after race, as from the menu: memory must not keep growing.
            config.race.hotPursuit = true;
            config.race.nRacers = 3;
            // ONFS_RELOAD: "track", "car" or "session" (all three, the default) loaded each round.
            std::string const what = std::getenv("ONFS_RELOAD") ? std::getenv("ONFS_RELOAD") : "session";
            for (int round = 0; round < 6; ++round) {
                std::weak_ptr<Track> oldTrack;
                std::weak_ptr<Car> oldCar;
                {
                    auto again = what == "car" ? track : TrackLoader::Load(version, options.trackName);
                    auto car = what == "track" ? nullptr : CarLoader::LoadCar(carVersion, options.carName.c_str());
                    if (what != "car") oldTrack = again;
                    oldCar = car;
                    if (what == "session") {
                        AssetData assets{carVersion, options.carName.c_str(), version, options.trackName.c_str()};
                        RaceSession session(window, logger, {}, again, car, assets);
                        for (int frame = 0; frame < 20; ++frame) {
                            glfwPollEvents();
                            Renderer::NewFrame();
                            session.Update(1.f / 60);
                            Renderer::EndFrame();
                            glfwSwapBuffers(window.get());
                        }
                    }
                }
                glFinish();
                std::cout << "Race " << round + 1 << ": " << (Watchdog::Memory() >> 20) << " MB, track still held " << oldTrack.use_count()
                          << ", car still held " << oldCar.use_count() << std::endl;
                // Graphics objects never given back, with the size of the textures among them.
                int buffers = 0, arrays = 0, frames = 0, renders = 0, programs = 0;
                std::map<std::string, int> textures;
                for (GLuint name = 1; name < 20000; ++name) {
                    buffers += glIsBuffer(name);
                    arrays += glIsVertexArray(name);
                    frames += glIsFramebuffer(name);
                    renders += glIsRenderbuffer(name);
                    programs += glIsProgram(name);
                    if (!glIsTexture(name)) continue;
                    while (glGetError()) {}
                    GLenum kind = GL_TEXTURE_2D;
                    glBindTexture(kind, name);
                    if (glGetError()) glBindTexture(kind = GL_TEXTURE_2D_ARRAY, name);
                    GLint w{}, h{}, d{}, f{};
                    glGetTexLevelParameteriv(kind, 0, GL_TEXTURE_WIDTH, &w);
                    glGetTexLevelParameteriv(kind, 0, GL_TEXTURE_HEIGHT, &h);
                    glGetTexLevelParameteriv(kind, 0, GL_TEXTURE_DEPTH, &d);
                    glGetTexLevelParameteriv(kind, 0, GL_TEXTURE_INTERNAL_FORMAT, &f);
                    glBindTexture(kind, 0);
                    ++textures[std::to_string(w) + "x" + std::to_string(h) + "x" + std::to_string(d) + " format " + std::to_string(f)];
                }
                std::cout << "  left: " << buffers << " buffers, " << arrays << " vertex arrays, " << frames << " framebuffers, " << renders << " renderbuffers, " << programs << " programs";
                for (auto const &[size, count] : textures) std::cout << "; " << count << " of " << size;
#ifdef __GLIBC__
                std::cout << "; heap in use " << (mallinfo2().uordblks >> 20) << " MB";
#endif
                std::cout << std::endl;
            }
            return true;
        }
        if (!options.mode.empty() && options.mode == "stop-session") {
            // The police pull somebody over: officer, camera, back on the road, head start. ONFS_STOP_WHO: 0 the player,
            // 1 a rival, 2 a rival stopped by the player in a police car. ONFS_STOP_TIMES: how often (3 is an arrest).
            // Pictures of the last stop, and one of the same moment in the replay. 
            int const who = std::getenv("ONFS_STOP_WHO") ? std::atoi(std::getenv("ONFS_STOP_WHO")) : 0;
            int const times = std::getenv("ONFS_STOP_TIMES") ? std::atoi(std::getenv("ONFS_STOP_TIMES")) : 1;
            bool const duty = who == 2;
            std::size_t const racer = who ? 1 : 0;
            config.race.hotPursuit = true;
            config.race.policePlayer = duty;
            config.race.nRacers = 3;
            config.race.automaticTransmission = true;
            auto car = CarLoader::LoadCar(carVersion, options.carName.c_str());
            AssetData assets{carVersion, options.carName.c_str(), version, options.trackName.c_str()};
            RaceSession session(window, logger, {}, track, car, assets);
            int pictures = 0;
            auto const picture = [&] {
                std::vector<unsigned char> pixels(width * height * 3);
                glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
                std::ofstream out(options.output + "-" + std::to_string(pictures++) + ".ppm", std::ios::binary);
                out << "P6\n" << width << ' ' << height << "\n255\n";
                for (int y = height - 1; y >= 0; --y) out.write(reinterpret_cast<char const *>(pixels.data() + y * width * 3), width * 3);
            };
            RacerAgent driver(RacerData{"Driver", options.carName}, car, track, 6);
            driver.vehicle = car;
            car->ownDriver = true;
            bool waiting = false, placed = false; // the driver stops for the police
            session.Player().autopilot = [&] {
                if (!waiting && !duty) { driver.Simulate(1.f / 60); return; }
                VehicleControls stop;
                if (std::abs(car->GetSpeedKmHour()) > 12.f) stop.brakeAxis = 1.f; else stop.handbrake = true;
                car->ApplyControls(stop);
            };
            auto const stopped = [&] {
                if (duty) return session.Duty() && (session.Duty()->Stopped(0) || session.Duty()->Arrested(0));
                return racer < 8 && session.StoppedOrArrested(racer);
            };
            auto const &suspect = *session.Racers().at(racer);
            glm::vec3 pinned{};
            glm::quat facing{1, 0, 0, 0};
            unsigned pinnedRow = 0;
            int stops = 0, sirenAt = -1;
            float scene = -1.f, since = -1.f, seconds = 0.f, next = .5f;
            double replayAt = 0;
            bool was = false, released = false;
            for (int frame = 0; seconds < 170.f; ++frame) {
                bool const watching = stops >= times, now0 = was;
                float const dt = 1.f / 60;
                // Only what a picture is taken of gets drawn.
                bool const wanted = watching && (now0 ? scene + 2 * dt >= next || scene > 14.f - 3 * dt : released && since > 1.f - 3 * dt && since <= 1.f);
                Renderer::Undrawn = !wanted;
                seconds += dt;
                bool const now = stopped();
                if (now && !was) {
                    ++stops;
                    scene = 0.f;
                    released = false;
                    waiting = placed = false;
                    if (stops == times) replayAt = session.RecordedSeconds();
                    std::printf("\nStop %d of racer %zu at %.1f s, row %u\n", stops, racer, seconds, suspect.RoadRow());
                }
                if (!now && was) {
                    released = true;
                    since = 0.f;
                    auto const &point = track->Assets().virtualRoad[suspect.RoadRow()];
                    auto const nose = suspect.vehicle->GetVehicle()->getForwardVector();
                    std::printf("\nLet go after %.1f s at row %u, %.1f m from the middle, heading along the road %.2f\n", scene, suspect.RoadRow(),
                        glm::dot(suspect.vehicle->carBodyModel.position - glm::vec3(point.position), glm::vec3(point.right)),
                        glm::dot(glm::vec3(nose.x(), nose.y(), nose.z()), glm::normalize(glm::vec3(point.forward))));
                }
                was = now;
                // Bring them together: the suspect stands, with a police car close behind.
                bool const due = seconds > 14.f && !now && stops < times && (stops == 0 || (since > 20.f));
                if (due && !waiting) {
                    waiting = true;
                }
                // On duty it is the player who has to be there.
                if (duty && placed && glm::distance(car->carBodyModel.position, suspect.vehicle->carBodyModel.position) > 10.f) placed = false;
                if (waiting && !placed && std::abs(suspect.vehicle->GetSpeedKmHour()) < 4.f) {
                    placed = true;
                    pinned = suspect.vehicle->carBodyModel.position;
                    facing = suspect.vehicle->carBodyModel.orientation;
                    pinnedRow = suspect.RoadRow();
                    auto &unit = duty ? static_cast<CarAgent &>(session.Player()) : *session.Racers().at(session.Competitors());
                    auto const &road = track->Assets().virtualRoad;
                    unsigned row = pinnedRow;
                    for (float back = 0; back < (duty ? 5.5f : 9.f); row = (row + unsigned(road.size()) - 1) % unsigned(road.size()))
                        back += glm::distance(road[row].position, road[(row + unsigned(road.size()) - 1) % road.size()].position);
                    unit.trap = false;
                    unit.ResetToVroad(int(row), 0.f);
                    if (duty && sirenAt < 0) { session.PressDuty(true); sirenAt = frame; }
                }
                if (waiting && racer) static_cast<RacerAgent &>(*session.Racers()[racer]).HoldStop(true);
                glfwPollEvents();
                Renderer::NewFrame();
                session.Update(dt);
                Renderer::EndFrame();
                if (now) {
                    scene += dt;
                    if (watching && scene >= next) { picture(); next += 1.4f; }
                    if (watching && scene > 14.f) { picture(); break; } // arrested: by now at the side of the road
                }
                if (released) {
                    since += dt;
                    if (watching && since > 1.f && since - dt <= 1.f) picture();
                    if (watching && since > 12.f) {
                        float nearest = 1e9f;
                        for (std::size_t i = session.Competitors(); i < session.Racers().size(); ++i)
                            if (!session.Racers()[i]->civilian) nearest = std::min(nearest, glm::distance(session.Racers()[i]->vehicle->carBodyModel.position, suspect.vehicle->carBodyModel.position));
                        std::printf("\n12 s later: row %u, %.0f km/h, nearest police %.0f m\n", suspect.RoadRow(), std::abs(suspect.vehicle->GetSpeedKmHour()), nearest);
                        break;
                    }
                }
            }
            if (stops < times) { std::cerr << "No stop" << std::endl; return false; }
            Renderer::Undrawn = 0;
            session.SetPaused(true);
            if (!session.StartReplay()) return false;
            session.ReplayTape()->Seek(replayAt + 3.);
            for (int i = 0; i < 4; ++i) { glfwPollEvents(); Renderer::NewFrame(); session.Update(1.f / 30); Renderer::EndFrame(); }
            picture();
            return true;
        }
        if (!options.mode.empty() && options.mode == "replay-session") {
            // Drive for a while, then watch it. ONFS_SHOTS="seconds:view,...": a picture of each (with ONFS_NO_DRAW set
            // to 60 times the seconds driven, so that only the replay is drawn). Without it: everything but the drawing.
            bool const plain = std::getenv("ONFS_RACE") != nullptr;
            config.race.hotPursuit = !plain;
            config.race.nRacers = 3;
            config.race.automaticTransmission = true;
            auto car = CarLoader::LoadCar(carVersion, options.carName.c_str());
            AssetData assets{carVersion, options.carName.c_str(), version, options.trackName.c_str()};
            RaceSession session(window, logger, {}, track, car, assets);
            RacerAgent driver(RacerData{"Driver", options.carName}, car, track, 6);
            driver.vehicle = car;
            car->ownDriver = true;
            session.Player().autopilot = [&] { driver.Simulate(1.f / 60); };
            int const seconds = std::getenv("ONFS_SESSION_SECONDS") ? std::atoi(std::getenv("ONFS_SESSION_SECONDS")) : 40;
            auto frame = [&](float dt) {
                glfwPollEvents();
                Renderer::NewFrame();
                session.Update(dt);
                Renderer::EndFrame();
            };
            std::vector<glm::vec3> path;
            for (int i = 0; i < 60 * seconds; ++i) {
                frame(1.f / 60);
                path.push_back(car->carBodyModel.position);
            }
            session.SetPaused(true);
            auto const left = car->carBodyModel.position;
            if (!session.StartReplay()) throw std::runtime_error("Nothing recorded");
            auto &tape = *session.ReplayTape();
            auto &director = *session.ReplayDirector();
            std::cout << "Replay of " << tape.End() - tape.Begin() << " s, " << director.Spots().size() << " places" << std::endl;
            if (std::getenv("ONFS_PLACES")) { // how much of the picture something close by fills, for every place and nearby car
                Replay::Scenery const scenery(track->Assets());
                auto const &rows = track->Assets().virtualRoad;
                for (std::size_t n = 0; n < director.Spots().size(); ++n) {
                    auto const eye = director.Spots()[n].position;
                    float worst = 0; std::size_t row = 0;
                    for (std::size_t i = 0; i < rows.size(); ++i) {
                        auto const heart = rows[i].position + glm::vec3(0, .8f, 0);
                        float const distance = glm::distance(eye, heart);
                        if (distance < 5 || distance > 60 || session._Sight(eye, heart) < .97f) continue;
                        auto const way = (heart - eye) / distance, side = glm::normalize(glm::cross(way, glm::vec3(0, 1, 0))), up = glm::cross(side, way);
                        float const high = std::min(5.f / distance, .52f);
                        int shut = 0;
                        for (int x = -4; x <= 4; ++x)
                            for (int y = -2; y <= 2; ++y) shut += scenery.Free(eye, eye + (way + side * (x * .44f * high) + up * (y * .45f * high)) * 6.f) < 1.f;
                        if (shut / 45.f > worst) { worst = shut / 45.f; row = i; }
                    }
                    if (worst > .3f) std::cout << "Place " << n << (director.Spots()[n].original ? " original" : "") << " at " << eye.x << ' ' << eye.y << ' ' << eye.z << ": " << worst << " filled at row " << row << std::endl;
                }
            }
            // A drive round the lap at 45 m/s, filmed: how often something drawn hides the car from a trackside place.
            for (bool const looking : {false, true}) {
                Replay::Scenery const scenery(track->Assets());
                Replay::Director filming = director;
                if (!looking) filming.LookPast({});
                filming.Cut();
                auto const &rows = track->Assets().virtualRoad;
                float trackside = 0, hidden = 0, total = 0, slowest = 0;
                for (std::size_t i = 0; i + 1 < rows.size(); ++i) {
                    auto const step = rows[i + 1].position - rows[i].position;
                    float const seconds = glm::length(step) / 45.f;
                    if (seconds <= 0 || seconds > 1) continue;
                    for (int k = 0; k < 4; ++k) {
                        auto const at = rows[i].position + step * (k / 4.f) + glm::vec3(0, .5f, 0);
                        auto const nose = glm::normalize(step);
                        auto const began = std::chrono::steady_clock::now();
                        auto const shot = filming.Film({at, glm::rotation(glm::vec3(0, 0, 1), nose), nose * 45.f}, seconds / 4,
                                                       [&](glm::vec3 a, glm::vec3 b) { return session._Sight(a, b); });
                        slowest = std::max(slowest, std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - began).count());
                        total += seconds / 4;
                        if (!filming.Trackside()) continue;
                        trackside += seconds / 4;
                        if (scenery.Free(shot.eye, shot.target) < .97f) hidden += seconds / 4;
                    }
                }
                // And a fresh trackside choice at every row, as when the viewer picks another car: how many films start in a tree.
                int choices = 0, buried = 0;
                float worst = 0;
                filming.Select(Replay::Director::View::Trackside);
                for (std::size_t i = 0; i + 1 < rows.size(); i += 3) {
                    filming.Cut();
                    float unseen = 0, seconds = 0;
                    bool shut = false;
                    for (std::size_t k = i; k + 1 < rows.size() && seconds < 4; ++k) {
                        auto const step = rows[k + 1].position - rows[k].position;
                        float const dt = glm::length(step) / 45.f;
                        if (dt <= 0 || dt > 1) break;
                        auto const nose = glm::normalize(step);
                        auto const shot = filming.Film({rows[k].position + glm::vec3(0, .5f, 0), glm::rotation(glm::vec3(0, 0, 1), nose), nose * 45.f}, dt,
                                                       [&](glm::vec3 a, glm::vec3 b) { return session._Sight(a, b); });
                        if (!filming.Trackside() || (k > i && shot.cut)) break;
                        if (k == i) {
                            ++choices;
                            int blocked = 0;
                            for (int n = 0; n < 8; ++n) blocked += scenery.Free(shot.eye, shot.eye + glm::vec3(std::cos(n * .785f), 0, std::sin(n * .785f)) * 2.5f) < 1.f;
                            shut = blocked >= 5;
                        }
                        seconds += dt;
                        if (scenery.Free(shot.eye, shot.target) < .97f) unseen += dt;
                    }
                    buried += shut;
                    worst = std::max(worst, unseen);
                }
                std::cout << "Replay places " << (looking ? "looking past scenery" : "as before") << ": " << choices << " choices, " << buried << " inside scenery, longest hidden " << worst << " s" << std::endl;
                std::cout << "Replay cameras " << (looking ? "looking past scenery" : "as before") << ": " << total << " s, trackside " << trackside << " s, hidden "
                          << hidden << " s, slowest choice " << slowest << " ms, " << scenery.Size() << " triangles" << std::endl;
            }
            auto const *shots = std::getenv("ONFS_SHOTS");
            if (shots) {
                if (std::getenv("ONFS_SOLID_ONLY")) director.LookPast({}); // as in build 57
                std::istringstream list(shots);
                int number = 0;
                for (std::string shot; std::getline(list, shot, ','); ++number) {
                    double const at = std::stod(shot);
                    int const view = std::stoi(shot.substr(shot.find(':') + 1));
                    director.Select(Replay::Director::View(view));
                    tape.Seek(tape.Begin() + at);
                    for (int i = 0; i < 4; ++i) frame(i == 1 && number % 2 ? 4.f / 30 : 1.f / 30);
                    if (std::getenv("ONFS_QUIET")) for (int i = 0; i < 5; ++i) frame(1.f);
                    std::vector<unsigned char> pixels(width * height * 3);
                    glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
                    std::ofstream out(options.output + "-" + std::to_string(number) + ".ppm", std::ios::binary);
                    out << "P6\n" << width << ' ' << height << "\n255\n";
                    for (int y = height - 1; y >= 0; --y) out.write(reinterpret_cast<char const *>(pixels.data() + y * width * 3), width * 3);
                }
                return true;
            }
            // The tape ends with the last moment driven; the car has to be shown where it was, both ways and at any speed.
            auto const check = [&](float allowed, char const *what) {
                double const ago = tape.End() - tape.Time();
                int const index = int(path.size()) - 1 - int(std::lround(ago * 60));
                if (index < 0) return;
                float nearest = 1e9f;
                for (int k = std::max(0, index - 3); k <= std::min(int(path.size()) - 1, index + 3); ++k)
                    nearest = std::min(nearest, glm::distance(path[std::size_t(k)], car->carBodyModel.position));
                if (nearest > allowed) throw std::runtime_error(std::string("Shown away from where it was driven, ") + what + ": " + std::to_string(nearest) + " m at " + std::to_string(tape.Time()));
            };
            int frames = 0;
            // What a display at 240 Hz would get: every frame's own time, and how evenly the car moves.
            std::vector<float> took;
            auto timed = [&](float dt) {
                Renderer::NewFrame();
                auto const began = std::chrono::steady_clock::now();
                session.Update(dt);
                took.push_back(std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - began).count());
                Renderer::EndFrame();
            };
            auto report = [&](char const *what) {
                std::ranges::sort(took);
                std::cout << "Replay frames " << what << ": median " << took[took.size() / 2] << " ms, 1% worst " << took[took.size() * 99 / 100] << ", worst " << took.back() << std::endl;
                took.clear();
            };
            tape.Seek(std::max(tape.Begin(), tape.End() - 20.));
            for (int i = 0; !tape.Paused() && i < 240 * 20; ++i) timed(1.f / 240);
            report("playing");
            tape.Run(Replay::Playhead::Motion::Rewind);
            for (int i = 0; !tape.Paused() && i < 240 * 4; ++i) timed(1.f / 240);
            report("rewinding");
            tape.Seek(std::max(tape.Begin(), tape.End() - 40.));
            if (tape.Paused()) tape.TogglePlay();
            if (tape.Moving() != Replay::Playhead::Motion::Play) tape.TogglePlay();
            for (; !tape.Paused() && frames < 60 * 400; ++frames) { frame(1.f / 60); check(1.2f, "playing"); }
            tape.Run(Replay::Playhead::Motion::Rewind);
            for (; !tape.Paused() && frames < 60 * 800; ++frames) { frame(1.f / 60); check(1.2f, "rewinding"); }
            tape.Faster(1);
            tape.TogglePlay();
            for (int i = 0; i < 300; ++i, ++frames) { frame(1.f / 60); check(1.2f, "at double speed"); }
            session.PutAside();
            if (glm::distance(left, car->carBodyModel.position) > .01f) throw std::runtime_error("The race did not go back to where it was paused, off by " + std::to_string(glm::distance(left, car->carBodyModel.position)) + " m");
            session.SetPaused(false);
            for (int i = 0; i < 120; ++i) frame(1.f / 60);
            float const jumped = glm::distance(left, car->carBodyModel.position);
            std::cout << "In the last 2 s before the replay it had moved " << glm::distance(path.back(), path[path.size() - 120]) << " m, over the drive "
                      << glm::distance(path.back(), path.front()) << " m" << std::endl;
            std::cout << "Replay checked over " << frames << " frames; the race went on for " << jumped << " m in 2 s" << std::endl;
            return true;
        }
        if (!options.mode.empty() && options.mode == "saved-replay") {
            // Drive, save the replay, open it from its file as the menu does, and compare the two. Files go wherever
            // XDG_CONFIG_HOME says.
            config.race.hotPursuit = std::getenv("ONFS_RACE") == nullptr;
            config.race.nRacers = 3;
            config.race.automaticTransmission = true;
            auto shoot = [&](std::string const &suffix) {
                std::vector<unsigned char> pixels(width * height * 3);
                glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
                std::ofstream out(options.output + suffix + ".ppm", std::ios::binary);
                out << "P6\n" << width << ' ' << height << "\n255\n";
                for (int y = height - 1; y >= 0; --y) out.write(reinterpret_cast<char const *>(pixels.data() + y * width * 3), width * 3);
            };
            auto const seconds = std::getenv("ONFS_SESSION_SECONDS") ? std::atoi(std::getenv("ONFS_SESSION_SECONDS")) : 20;
            struct Seen { std::vector<glm::vec3> places; std::vector<glm::vec4> paints; std::vector<std::string> cars; std::size_t marks{}; double length{}; };
            // Every third of a second of a replay, all the cars.
            auto look = [&](RaceSession &session, auto &&step, std::string const &suffix) {
                Seen seen;
                auto &tape = *session.ReplayTape();
                tape.Pause();
                seen.length = tape.End() - tape.Begin();
                for (auto const &racer : session.Racers()) {
                    seen.paints.push_back(racer->vehicle->vehicleState.colour);
                    seen.cars.push_back(racer->vehicle->assetData.id + " " + racer->name + (racer->civilian ? " civilian" : ""));
                }
                for (double at = 0; at < seen.length; at += .33) {
                    tape.Seek(tape.Begin() + at);
                    step();
                    for (auto const &racer : session.Racers()) seen.places.push_back(racer->vehicle->carBodyModel.position);
                }
                session.ReplayDirector()->Select(Replay::Director::View::Quarter);
                tape.Seek(tape.Begin() + seen.length * .8);
                for (int i = 0; i < 3; ++i) step();
                shoot(suffix);
                return seen;
            };
            Seen live;
            AssetData assets{carVersion, options.carName.c_str(), version, options.trackName.c_str()};
            {
                auto car = CarLoader::LoadCar(carVersion, options.carName.c_str());
                RaceSession session(window, logger, {}, track, car, assets);
                RacerAgent driver(RacerData{"Driver", options.carName}, car, track, 6);
                driver.vehicle = car;
                session.Player().autopilot = [&] { driver.Simulate(1.f / 60); };
                auto step = [&](float dt) { glfwPollEvents(); Renderer::NewFrame(); session.Update(dt); Renderer::EndFrame(); };
                for (int i = 0; i < 60 * seconds; ++i) step(1.f / 60);
                session.SetPaused(true);
                if (!session.StartReplay()) throw std::runtime_error("Nothing recorded");
                live = look(session, [&] { step(1.f / 60); }, "-live");
                // Through the bar: S, the offered name, Enter.
                auto press = [&](ImGuiKey key) {
                    ImGui::GetIO().AddFocusEvent(true);
                    ImGui::GetIO().AddKeyEvent(key, true);
                    step(1.f / 60);
                    ImGui::GetIO().AddKeyEvent(key, false);
                    step(1.f / 60);
                };
                press(ImGuiKey_S);
                step(1.f / 60);
                shoot("-name");
                for (char const c : std::string("Test run 1")) { ImGui::GetIO().AddInputCharacter(unsigned(c)); step(1.f / 60); }
                if (!session.Replaying()) throw std::runtime_error("Typing a name left the replay");
                press(ImGuiKey_Enter);
                step(1.f / 60);
                shoot("-saved");
            }
            Replay::Library const library(Preferences::Replays());
            auto const list = library.List();
            if (list.empty() || list.front().header.name != "Test run 1") throw std::runtime_error("The replay was not saved under its name");
            std::cout << "Saved " << std::filesystem::file_size(list.front().path) / 1024 << " KB for " << list.front().header.seconds << " s, " << list.front().header.cast.size() << " cars" << std::endl;
            auto const settings = config.race;
            GameContext context{.window = window, .logger = logger, .loadedAssets = assets};
            auto open = [&](std::filesystem::path const &path, auto &&then) {
                context.savedReplay = path;
                RaceLoadState load(context);
                load.OnEnter();
                for (int i = 0; i < 8 && load.GetNextState() == GameState::RaceLoad; ++i) {
                    Renderer::NewFrame();
                    load.OnUpdate(1.f / 60);
                    Renderer::EndFrame();
                    if (config.race.hotPursuit != settings.hotPursuit || config.race.traffic != settings.traffic) throw std::runtime_error("The player's settings were changed");
                }
                load.OnExit();
                then(load.GetNextState());
            };
            open(list.front().path, [&](GameState next) {
                if (next != GameState::Race) throw std::runtime_error("The replay did not open: " + context.replayNotice);
                RaceState race(context);
                race.OnEnter();
                auto step = [&] { glfwPollEvents(); Renderer::NewFrame(); race.OnUpdate(1.f / 60); Renderer::EndFrame(); };
                if (!race.Session() || !race.Session()->Replaying()) throw std::runtime_error("The saved replay does not play");
                auto const again = look(*race.Session(), step, "-file");
                if (again.cars != live.cars) throw std::runtime_error("Other cars than in the race");
                if (again.places.size() != live.places.size()) throw std::runtime_error("Another length than the race");
                float worst = 0, paint = 0;
                for (std::size_t i = 0; i < live.places.size(); ++i) worst = std::max(worst, glm::distance(live.places[i], again.places[i]));
                for (std::size_t i = 0; i < live.paints.size(); ++i) paint = std::max(paint, glm::distance(live.paints[i], again.paints[i]));
                std::cout << "Saved replay: " << live.places.size() << " places compared, worst " << worst * 1000 << " mm apart, paint " << paint << std::endl;
                if (worst > .01f || paint > .001f) throw std::runtime_error("The saved replay shows something else");
                race.Session()->PutAside();
                step();
                race.OnExit();
                if (race.GetNextState() != GameState::MainMenu || !context.replayList || context.finishedRace) throw std::runtime_error("The saved replay did not lead back to the list");
            });
            // Half a file is refused with a reason, and the game goes on.
            {
                auto bytes = Replay::Library::Read(list.front().path);
                bytes.resize(bytes.size() / 2);
                auto const broken = library.Folder() / "broken.onfsreplay";
                std::ofstream(broken, std::ios::binary).write(reinterpret_cast<char const *>(bytes.data()), std::streamsize(bytes.size()));
                open(broken, [&](GameState next) { if (next != GameState::MainMenu || context.replayNotice.empty()) throw std::runtime_error("A damaged replay was accepted"); });
                std::cout << "Damaged file: " << context.replayNotice << std::endl;
                std::filesystem::remove(broken);
            }
            for (bool classic : {false, true}) {
                context.classicMenu = classic;
                context.menuPage = std::getenv("ONFS_MENU_PAGE") ? std::getenv("ONFS_MENU_PAGE") : "mainMenu";
                context.replayList = false;
                MainMenuState menu(context);
                menu.OnEnter();
                auto step = [&] { glfwPollEvents(); Renderer::NewFrame(); menu.OnUpdate(1.f / 60); Renderer::EndFrame(); };
                step(); step();
                shoot(classic ? "-menu-classic" : "-menu");
                menu.OnExit();
                if (classic) continue;
                context.replayList = true;
                MainMenuState page(context);
                page.OnEnter();
                for (int i = 0; i < 3; ++i) { Renderer::NewFrame(); page.OnUpdate(1.f / 60); Renderer::EndFrame(); }
                shoot("-list");
                page.OnExit();
            }
            std::cout << "Saved replays checked" << std::endl;
            return true;
        }
        if (!options.mode.empty() && options.mode == "chase-session") {
            // A whole Hot Pursuit with a good driver in the player's car who sees other cars and goes round them.
            // ONFS_RACE=1: an ordinary race with five rivals instead.
            bool const plain = std::getenv("ONFS_RACE") != nullptr;
            config.race.hotPursuit = !plain;
            config.race.nRacers = plain ? 5 : 3;
            std::vector<double> run(8);
            int crashes = 0;
            std::vector<float> was(8);
            config.race.automaticTransmission = true;
            auto car = CarLoader::LoadCar(carVersion, options.carName.c_str());
            AssetData assets{carVersion, options.carName.c_str(), version, options.trackName.c_str()};
            RaceSession session(window, logger, {}, track, car, assets);
            RacerAgent driver(RacerData{"Driver", options.carName}, car, track, 6);
            driver.vehicle = car;
            car->ownDriver = true;
            session.Player().autopilot = [&] {
                driver.traffic.clear();
                for (std::size_t i = 1; i < session.Racers().size(); ++i) {
                    auto const &other = *session.Racers()[i]->vehicle;
                    if (glm::distance(other.carBodyModel.position, car->carBodyModel.position) < 120.f)
                        driver.traffic.push_back({other.carBodyModel.position, std::abs(other.GetSpeedKmHour()) / 3.6f});
                }
                driver.Hunted(config.race.hotPursuit && !session.Spared(0) && std::ranges::find(session.PoliceTargets(), 0) != session.PoliceTargets().end());
                driver.Simulate(1.f / 60);
            };
            int const seconds = std::getenv("ONFS_SESSION_SECONDS") ? std::atoi(std::getenv("ONFS_SESSION_SECONDS")) : 180;
            IdlePolice police;
            float crawling = 0, longest = 0, moved = 0;
            int jams = 0, frame = 0;
            std::vector<std::pair<float, int>> times; // rules, AI and physics without drawing
            for (; frame < 60 * seconds && !session.Arrested(); ++frame) {
                glfwPollEvents();
                Renderer::NewFrame();
                glFinish(); // nothing is presented here: without this the driver's backlog lands in some later frame
                FrameTrace::Get().Mark("window and driver");
                auto const began = std::chrono::steady_clock::now();
                session.Update(1.f / 60);
                for (std::size_t r = 1; r < session.Racers().size() && !session.Racers()[r]->civilian && !config.race.hotPursuit; ++r) {
                    float const kmh = std::abs(session.Racers()[r]->vehicle->GetSpeedKmHour());
                    run[r] += kmh / 3.6 / 60;
                    crashes += was[r] - kmh > 12.f; // faster than brakes manage in a frame
                    if (was[r] - kmh > 12.f) {
                        float near = 1e9f, side = 0, going = 0;
                        auto const &me = session.Racers()[r]->vehicle->carBodyModel.position;
                        auto const v = session.Racers()[r]->vehicle->GetWorldVelocity();
                        for (std::size_t o = 0; o < session.Racers().size(); ++o)
                            if (auto const &other = *session.Racers()[o]; o != r && glm::distance(other.vehicle->carBodyModel.position, me) < near) {
                                near = glm::distance(other.vehicle->carBodyModel.position, me);
                                side = other.civilian;
                                going = glm::dot(other.vehicle->GetWorldVelocity(), glm::normalize(v + glm::vec3(1e-4f)));
                            }
                        std::printf("\ncrash: rival %zu row %u %.0f -> %.0f km/h, nearest %s %.1f m going %.0f, %.1f m across\n", r, session.Racers()[r]->RoadRow(), was[r], kmh, side ? "civilian" : "racer", near, going * 3.6f, glm::dot(session.Racers()[r]->vehicle->carBodyModel.position - glm::vec3(track->Assets().virtualRoad[session.Racers()[r]->RoadRow()].position), glm::normalize(glm::vec3(track->Assets().virtualRoad[session.Racers()[r]->RoadRow()].right))));
                    }
                    was[r] = kmh;
                }
                // ONFS_BOX=1: how the rivals sit when the police slow them down.
                for (std::size_t r = 1; std::getenv("ONFS_BOX") && frame % 20 == 0 && frame > 60 * 15 && r < session.Competitors(); ++r) {
                    auto const &me = *session.Racers()[r];
                    auto const &body = *me.vehicle;
                    float const kmh = std::abs(body.GetSpeedKmHour());
                    auto const &targets = session.PoliceTargets();
                    if (kmh > 45.f || session.Spared(r) || std::ranges::find(targets, int(r)) == targets.end()) continue;
                    auto const nose = body.GetVehicle()->getForwardVector();
                    glm::vec3 const ahead(nose.x(), nose.y(), nose.z()), right(-ahead.z, 0, ahead.x);
                    std::printf("\nbox %.1f s rival %zu row %u %.0f km/h gas %.1f brake %.1f steer %.2f gear %d state %d along %.2f:", frame / 60.f, r, me.RoadRow(), body.GetSpeedKmHour(),
                        body.vehicleState.throttlePedal, body.vehicleState.brakePedal, body.vehicleState.steeringInput.value_or(body.vehicleState.gVehicleSteering), int(body.vehicleState.requestedGear),
                        int(static_cast<RacerAgent const &>(me).State()), glm::dot(ahead, glm::vec3(session.TrackAssets().virtualRoad[me.RoadRow()].forward)));
                    for (std::size_t o = 0; o < session.Racers().size(); ++o) {
                        auto const &other = *session.Racers()[o];
                        auto const d = other.vehicle->carBodyModel.position - body.carBodyModel.position;
                        if (o != r && glm::length(d) < 12.f) std::printf(" [%s %.1f ahead %.1f right %.0f km/h]", o >= session.Competitors() ? "cop" : "car", glm::dot(d, ahead), glm::dot(d, right), other.vehicle->GetSpeedKmHour());
                    }
                }
                police.Watch(session);
                police.Traffic(session);
                police.Rolls(session, frame / 60.f);
                times.push_back({std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - began).count(), frame});
                FrameTrace::Get().Mark("hud and rest");
                if (auto const slow = FrameTrace::Get().Finish(4.); slow && frame > 60) std::cout << "SLOW " << frame / 60.f << " s " << *slow << std::endl;
                Renderer::EndFrame();
                float const kmh = std::abs(car->GetSpeedKmHour());
                { // What brought each stop about: how the car lost its speed, and who was there.
                    static float before = 0;
                    static int at = 0, had = 0;
                    static std::string how;
                    int near10 = 0, near40 = 0;
                    for (std::size_t i = 1; i < session.Racers().size(); ++i)
                        if (auto const &other = *session.Racers()[i]; other.vehicle->vehicleState.emergencyLights) {
                            float const d = glm::distance(other.vehicle->carBodyModel.position, car->carBodyModel.position);
                            near10 += d < 10.f; near40 += d < 40.f;
                        }
                    if (kmh > 45.f) { at = frame; how = std::to_string(near10) + " touching, " + std::to_string(near40) + " close"; }
                    if (before - kmh > 14.f) std::cout << "HIT at " << frame / 60.f << " s " << int(before) << " -> " << int(kmh) << " km/h, " << near10 << " police touching" << std::endl;
                    before = kmh;
                    int const has = session.PursuitTickets() + session.Arrested();
                    if (has > had) std::cout << "STOP " << has << " at " << frame / 60.f << " s, last quick " << (frame - at) / 60.f << " s before (" << how << "), now " << near10 << " touching, " << near40 << " close" << std::endl;
                    had = has;
                }
                moved += kmh / 3.6f / 60.f;
                crawling = frame > 60 * 12 && kmh < 8.f ? crawling + 1.f / 60 : 0.f;
                if (crawling > 6.f && crawling <= 6.f + 1.f / 60) { ++jams; std::cout << "JAM at row " << session.Player().RoadRow() << std::endl; }
                if (crawling > 6.f && frame % 60 == 0) {
                    auto const &point = track->Assets().virtualRoad[session.Player().RoadRow()];
                    std::cout << "  jam kmh=" << int(car->GetSpeedKmHour()) << " state=" << int(driver.State()) << " side=" << glm::dot(car->carBodyModel.position - point.position, glm::vec3(point.right))
                              << " walls=" << -glm::length(point.leftWall) << ".." << glm::length(point.rightWall) << " near:";
                    for (std::size_t i = 1; i < session.Racers().size(); ++i) {
                        auto const d = session.Racers()[i]->vehicle->carBodyModel.position - car->carBodyModel.position;
                        if (glm::length(d) < 12.f) std::cout << " [" << i << " ahead " << glm::dot(d, glm::normalize(glm::vec3(point.forward))) << " side " << glm::dot(d, glm::normalize(glm::vec3(point.right))) << "]";
                    }
                    std::cout << std::endl;
                }
                longest = std::max(longest, crawling);
                if (frame % (60 * 10) == 0)
                    std::cout << "t=" << frame / 60 << " row=" << session.Player().RoadRow() << " km/h=" << int(kmh) << " tickets=" << session.PursuitTickets() << std::endl;
            }
            std::ranges::sort(times, std::greater{});
            std::cout << "Frame ms: median " << times[times.size() / 2].first << ", 1% worst " << times[times.size() / 100].first << ", worst";
            for (std::size_t i = 0; i < std::min<std::size_t>(12, times.size()); ++i) std::cout << "  " << times[i].first << " at " << times[i].second / 60.f << " s";
            std::cout << std::endl;
            police.Print();
            if (plain) std::cout << "Race: rivals " << int((run[1] + run[2] + run[3] + run[4] + run[5]) / 5) << " m each, slowest " << int(*std::min_element(run.begin() + 1, run.begin() + 6))
                                 << " m, crashes " << crashes << std::endl;
            float around = 0.f;
            auto const &road = track->Assets().virtualRoad;
            for (std::size_t i = 0; i < road.size(); ++i) around += glm::distance(road[i].position, road[(i + 1) % road.size()].position);
            for (std::size_t r = 0; r < session.Competitors() && r < 4; ++r)
                std::printf("Racer %zu: %.2f laps%s\n", r, police.driven[r] / around, session.IsArrested(r) ? ", arrested" : "");
            std::printf("Driven: player %.0f m, rivals %.0f %.0f %.0f\n", police.driven[0], police.driven[1], police.driven[2], police.driven[3]);
            std::cout << "Chase: " << frame / 60 << " s, " << int(moved) << " m, tickets " << session.PursuitTickets() << (session.Arrested() ? " arrested" : "")
                      << ", jams " << jams << ", longest standstill " << longest << " s" << std::endl;
            return true;
        }
        if (!options.mode.empty() && options.mode == "roadblock-session") {
            // Hot Pursuit roadblock: carry the player down the road at ~33 m/s from just behind the first patrol,
            // so it wakes and chases; after 15 s of chase dispatch must place a roadblock across the road, and
            // running it must turn every unit into a chaser.
            config.race.hotPursuit = true;
            config.race.nRacers = 1;
            auto car = CarLoader::LoadCar(carVersion, options.carName.c_str());
            AssetData assets{carVersion, options.carName.c_str(), version, options.trackName.c_str()};
            RaceSession session(window, logger, {}, track, car, assets);
            auto const &road = track->Assets().virtualRoad;
            unsigned row = unsigned((road.size() * 1) / 6 + road.size() / 12 - 30) % road.size();
            float along = 0.f;
            int const seconds = std::getenv("ONFS_SESSION_SECONDS") ? std::atoi(std::getenv("ONFS_SESSION_SECONDS")) : 90;
            for (int frame = 0; frame < 60 * seconds; ++frame) {
                glfwPollEvents();
                Renderer::NewFrame();
                if (frame >= 60 * 10) {
                    along += 33.f / 60.f;
                    for (;;) {
                        unsigned const next = (row + 1) % unsigned(road.size());
                        float const step = glm::distance(road[row].position, road[next].position);
                        if (along < step) break;
                        along -= step;
                        row = next;
                    }
                    auto const &point = road[row];
                    glm::vec3 const position = point.position + point.drivingLineOffset + glm::vec3(0, .3f, 0);
                    glm::quat const orientation{glm::conjugate(glm::toQuat(glm::lookAt(position, position - point.forward, point.normal)))};
                    car->SetPositionOnRoad(position, orientation);
                }
                session.Update(1.f / 60);
                Renderer::EndFrame();
                if (frame % (60 * 5) == 0) std::cout << "t=" << frame / 60 << " row=" << row << std::endl;
            }
            std::cout << "Roadblock session finished\n";
            return true;
        }
        if (!options.mode.empty() && options.mode == "pause-session") {
            auto car = CarLoader::LoadCar(carVersion, options.carName.c_str());
            AssetData assets{version, options.carName.c_str(), version, options.trackName.c_str()};
            RaceSession session(window, logger, {}, track, car, assets);
            auto frame = [&](float mouseX = -1.f, float mouseY = -1.f, bool pressed = false) {
                glfwPollEvents();
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
                ImGui_ImplOpenGL3_NewFrame();
                ImGui_ImplGlfw_NewFrame();
                if (mouseX >= 0) {
                    ImGui::GetIO().AddFocusEvent(true);
                    ImGui::GetIO().AddMousePosEvent(mouseX, mouseY);
                    ImGui::GetIO().AddMouseButtonEvent(0, pressed);
                }
                ImGui::NewFrame();
                session.Update(1.f / 60);
                Renderer::EndFrame();
                glFinish();
                if (glGetError() != GL_NO_ERROR)
                    throw std::runtime_error("Pause scene GL error");
            };
            frame();
            auto simulation = car->GetNFS3Simulation();
            if (!simulation)
                throw std::runtime_error("Pause probe expects NFS3 physics");
            auto const ticks = simulation->TickCount();
            auto const position = car->GetVehicleRigidBody()->getWorldTransform().getOrigin();
            session.SetPaused(true);
            for (int i = 0; i < 60; ++i)
                frame();
            if (simulation->TickCount() != ticks || car->GetVehicleRigidBody()->getWorldTransform().getOrigin() != position)
                throw std::runtime_error("Simulation advanced while paused");
            std::vector<unsigned char> pixels(width * height * 3);
            glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
            std::ofstream output(options.output + "-pause.ppm", std::ios::binary);
            output << "P6\n" << width << ' ' << height << "\n255\n";
            for (int y = height - 1; y >= 0; --y)
                output.write(reinterpret_cast<char const *>(pixels.data() + y * width * 3), width * 3);
            session.SetPaused(false);
            for (int i = 0; i < 10; ++i)
                frame();
            if (simulation->TickCount() <= ticks)
                throw std::runtime_error("Simulation did not resume");
            auto click = [&](float x, float y) {
                // Authored 640x480 pause canvas centred in the 1280x720 probe.
                x = (width - 640.f * height / 480.f) * .5f + x * height / 480.f;
                y *= height / 480.f;
                frame(x, y, false);
                frame(x, y, true);
                frame(x, y, false);
            };
            session.SetPaused(true);
            frame();
            click(320, 150); // Audio page, then Done.
            click(320, 450);
            click(82, 450);
            if (session.IsPaused())
                throw std::runtime_error("Continue button did not resume");
            session.SetPaused(true);
            frame();
            click(320, 450);
            click(230, 410);
            if (!session.AssetChanged())
                throw std::runtime_error("Restart did not request a fresh race");
            session.SetPaused(true);
            frame();
            click(558, 450);
            click(230, 410);
            if (!session.IsFinished())
                throw std::runtime_error("Quit did not request main menu");
            std::cout << "Pause: 60 frozen frames; physics resumed; Audio/Done/Continue/Restart/Quit clicks passed\n";
            return true;
        }

        return false;
    }
} // namespace OpenNFS::Tools
