#include "../../src/Camera/RoadCamera.h"
#include <cstdio>
#include <cstdlib>
#include "../../src/Loaders/CarLoader.h"
#include "../../src/Physics/NFS3/NFS3Simulation.h"
#include "../../src/Race/Agents/RacerAgent.h"
#include "Scenarios.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <set>
#include <glm/gtx/quaternion.hpp>
#include "../../src/Util/Utils.h"

namespace OpenNFS::Tools {
    void ValidateFallbackAI(std::shared_ptr<OpenNFS::Track> const &track, NFSVersion carVersion, char const *carName) {
        Config::get().race.automaticTransmission = true;
        Config::get().race.physicsModel = PhysicsModel::BULLET;
        auto car = CarLoader::LoadCar(carVersion, carName);
        auto racer = std::make_shared<RacerAgent>(RacerData{"Probe", carName}, car, track, 1);
        PhysicsManager physics(track);
        physics.RegisterVehicle(racer->vehicle);
        racer->ResetToVroad(0, 0);
        unsigned resets = 0, reverses = 0;
        int progress = 0;
        unsigned previousRow = 0;
        float maximumSpeed = 0;
        for (unsigned tick = 0; tick < 64 * 600; ++tick) {
            auto const before = racer->State();
            racer->Simulate(1.f / 64);
            resets += before != RacerState::RESETTING && racer->State() == RacerState::RESETTING;
            reverses += before != RacerState::STUCK_REVERSING && racer->State() == RacerState::STUCK_REVERSING;
            int delta = int(racer->RoadRow()) - int(previousRow), count = int(track->Assets().virtualRoad.size());
            if (delta > count / 2)
                delta -= count;
            if (delta < -count / 2)
                delta += count;
            progress += delta;
            previousRow = racer->RoadRow();
            physics.StepSimulation(1.f / 64, {racer->m_nearestTrackblockID});
            maximumSpeed = std::max(maximumSpeed, racer->vehicle->GetSpeedKmHour());
            if (tick % 640 == 639)
                std::cout << "AI second=" << (tick + 1) / 64 << " row=" << previousRow << " progress=" << progress
                          << " speed=" << racer->vehicle->GetSpeedKmHour() << " resets=" << resets << " reverses=" << reverses << '\n';
        }
        std::cout << "Fallback AI: progress=" << progress << "/" << track->Assets().virtualRoad.size() << " maximumSpeed=" << maximumSpeed
                  << '\n';
        if (progress < int(track->Assets().virtualRoad.size()) || resets > 6)
            throw std::runtime_error("Fallback AI failed sustained driving");
    }

    void ValidateAIProgress(std::shared_ptr<OpenNFS::Track> const &track, char const *carName) {
        Config::get().race.automaticTransmission = true;
        auto car = CarLoader::LoadCar(NFSVersion::NFS_3, carName);
        auto racer = std::make_shared<RacerAgent>(RacerData{"Probe", carName}, car, track, 1);
        PhysicsManager physics(track);
        physics.RegisterVehicle(racer->vehicle);
        racer->ResetToIndexInTrackblock(0, 1, 0);
        unsigned resets = 0, furthestBlock = 0;
        physics.SetNFS3ControlTick([&] {
            auto const before = racer->State();
            racer->Simulate();
            resets += before != RacerState::RESETTING && racer->State() == RacerState::RESETTING;
            furthestBlock = std::max(furthestBlock, racer->m_nearestTrackblockID);
        });
        // ONFS_AI_SECONDS lengthens the run to measure pace (rows covered, peak speed).
        unsigned const seconds = std::getenv("ONFS_AI_SECONDS") ? std::stoul(std::getenv("ONFS_AI_SECONDS")) : 60u;
        int progress = 0;
        unsigned previousRow = racer->RoadRow();
        float peak = 0, lastSpeed = 0;
        unsigned impacts = 0;
        int const rowsPerLap = int(track->Assets().virtualRoad.size());
        for (unsigned tick = 0; tick < 64 * seconds; ++tick) {
            physics.StepSimulation(1.f / 64, {racer->m_nearestTrackblockID});
            int delta = int(racer->RoadRow()) - int(previousRow);
            if (delta > rowsPerLap / 2) delta -= rowsPerLap;
            if (delta < -rowsPerLap / 2) delta += rowsPerLap;
            progress += delta;
            previousRow = racer->RoadRow();
            peak = std::max(peak, racer->vehicle->GetSpeedKmHour());
            // Impacts: losing more than 12 km/h in 1/16 s (hard braking is ~3 km/h).
            if (tick % 4 == 0) {
                float const now = racer->vehicle->GetSpeedKmHour();
                if (lastSpeed - now > 12.f) {
                    ++impacts;
                    if (std::getenv("ONFS_AI_IMPACTS")) std::cout << "impact row " << racer->RoadRow() << ' ' << lastSpeed << " -> " << now << " km/h\n";
                }
                lastSpeed = now;
            }
            // ONFS_AI_TRACE=from-to prints the car every 1/16 s while between those road rows.
            if (auto const *trace = std::getenv("ONFS_AI_TRACE"); trace && tick % 4 == 0) {
                unsigned from = 0, to = 0;
                std::sscanf(trace, "%u-%u", &from, &to);
                unsigned const r = racer->RoadRow();
                if (r >= from && r <= to) {
                    auto const &road = track->Assets().virtualRoad[r];
                    auto const pos = racer->vehicle->carBodyModel.position;
                    float const lateral = glm::dot(pos - road.position, glm::normalize(road.right));
                    std::cout << "trace t=" << tick / 64.f << " row=" << r << " kmh=" << racer->vehicle->GetSpeedKmHour()
                              << " lateral=" << lateral << " height=" << pos.y - road.position.y << " walls=-"
                              << glm::length(road.leftWall) << "/+" << glm::length(road.rightWall);
                    if (auto const *sim = racer->vehicle->GetNFS3Simulation())
                        std::cout << " gear=" << sim->State().powertrain.gear << " rpm=" << sim->State().powertrain.rpm;
                    std::cout << '\n';
                }
            }
        }
        physics.SetNFS3ControlTick({});
        std::cout << "AI opening-minute run: furthest block " << furthestBlock << ", resets " << resets << '\n';
        std::cout << "AI pace: " << seconds << " s, rows " << progress << " of " << rowsPerLap << " per lap ("
                  << float(progress) / rowsPerLap << " laps), average " << progress * 6.f / seconds * 3.6f << " km/h, peak " << peak
                  << " km/h, resets " << resets << ", impacts " << impacts << '\n';
        if (resets || furthestBlock < 10)
            throw std::runtime_error("AI failed to advance cleanly beyond the opening section");
    }

    // Head-on pursuit starts all round the lap, with no rendering: a patrol cruising against the race is
    // passed by a car at 45 m/s. Reports how long each takes to turn round and what it hits on the way.
    void ValidatePoliceTurns(std::shared_ptr<OpenNFS::Track> const &track, char const *carName) {
        Config::get().race.automaticTransmission = true;
        Config::get().race.physicsModel = PhysicsModel::NFS3_PC;
        auto const &road = track->Assets().virtualRoad;
        int const n = int(road.size());
        constexpr int Units = 16, Lead = 512 + 64 * 5, Total = Lead + 64 * 16;
        constexpr float TargetSpeed = 45.f;
        PhysicsManager physics(track);
        struct Encounter {
            std::shared_ptr<RacerAgent> cop;
            float at{}, last{}, passed{-1}, turned{-1}, end{};
            int row{}, impacts{}, wallTicks{};
        };
        std::vector<Encounter> all(Units);
        std::vector<float> along(road.size() + 1);
        for (int i = 0; i < n; ++i) along[i + 1] = along[i] + glm::distance(road[i].position, road[(i + 1) % n].position);
        auto car = CarLoader::LoadCar(NFSVersion::NFS_3, carName);
        auto pointAt = [&](float metres, glm::vec3 &direction) {
            metres = std::fmod(metres + along[n], along[n]);
            int const i = std::clamp(int(std::upper_bound(along.begin(), along.end(), metres) - along.begin()) - 1, 0, n - 1);
            glm::vec3 const from = road[i].position, to = road[(i + 1) % n].position;
            direction = glm::normalize(to - from + glm::vec3(0, 0, 1e-5f));
            return glm::mix(from, to, (metres - along[i]) / std::max(along[i + 1] - along[i], .01f));
        };
        for (int k = 0; k < Units; ++k) {
            auto &e = all[k];
            e.row = (n * k / Units + n / 32) % n;
            e.cop = std::make_shared<RacerAgent>(RacerData{"Cop", carName}, car, track, k + 1);
            physics.RegisterVehicle(e.cop->vehicle);
            auto const &p = road[e.row];
            glm::vec3 const right = glm::normalize(glm::vec3(p.right));
            float const lane = std::min(3.5f, std::max(0.f, glm::length(p.leftWall) - 2.5f));
            glm::vec3 const at = glm::vec3(p.position) + glm::vec3(p.drivingLineOffset) - right * lane + glm::vec3(0, .3f, 0);
            e.cop->PlaceOnRoad(at, glm::conjugate(glm::toQuat(glm::lookAt(at, at + glm::vec3(p.forward), glm::vec3(p.normal)))), unsigned(e.row));
            e.cop->MakePolice(true);
        }
        int tick = 0;
        physics.SetNFS3ControlTick([&] {
            for (auto &e : all) e.cop->Simulate();
        });
        std::vector<uint32_t> blocks;
        for (; tick < Total; ++tick) {
            blocks.clear();
            for (auto &e : all) {
                auto const position = e.cop->vehicle->carBodyModel.position;
                if (tick == Lead) e.at = along[e.cop->RoadRow()] - 130.f;
                if (tick >= Lead) {
                    e.at += TargetSpeed / 64.f;
                    glm::vec3 direction;
                    glm::vec3 const target = pointAt(e.at, direction);
                    e.cop->SetChase(target, direction * TargetSpeed, 0);
                    auto const forward = Utils::bulletToGlm(e.cop->vehicle->GetVehicle()->getForwardVector());
                    auto const &here = road[e.cop->RoadRow()];
                    float const gap = std::remainder(e.at - along[e.cop->RoadRow()], along[n]);
                    float const seconds = (tick - Lead) / 64.f;
                    if (e.passed < 0 && gap > 0) e.passed = seconds;
                    if (e.passed >= 0 && e.turned < 0 && glm::dot(forward, glm::normalize(glm::vec3(here.forward))) > .8f &&
                        e.cop->vehicle->GetSpeedKmHour() > 30.f)
                        e.turned = seconds - e.passed;
                    if (tick % 4 == 0) {
                        float const speed = std::abs(e.cop->vehicle->GetSpeedKmHour());
                        if (e.last - speed > 12.f) {
                            ++e.impacts;
                            if (std::getenv("ONFS_AI_IMPACTS"))
                                std::printf("impact cop %d t=%.2f (pass %.2f, turned %.2f) row %u %.0f -> %.0f facing %.2f lateral %.1f of -%.1f/+%.1f\n", e.row, seconds,
                                            e.passed, e.turned, e.cop->RoadRow(), e.last, speed, glm::dot(forward, glm::normalize(glm::vec3(here.forward))),
                                            glm::dot(position - glm::vec3(here.position), glm::normalize(glm::vec3(here.right))),
                                            glm::length(here.leftWall), glm::length(here.rightWall));
                        }
                        e.last = speed;
                    }
                    float const lateral = glm::dot(position - glm::vec3(here.position), glm::normalize(glm::vec3(here.right)));
                    if (lateral > glm::length(here.rightWall) - 1.3f || lateral < 1.3f - glm::length(here.leftWall)) ++e.wallTicks;
                    e.end = gap;
                    static char const *trace = std::getenv("ONFS_TURN_TRACE");
                    if (trace && tick % 16 == 0 && std::atoi(trace) == e.row)
                        std::printf("t=%.2f row %u gap %.0f v %.0f facing %.2f lateral %.1f of -%.1f/+%.1f\n", seconds, e.cop->RoadRow(), gap,
                                    e.cop->vehicle->GetSpeedKmHour(), glm::dot(forward, glm::normalize(glm::vec3(here.forward))), lateral,
                                    glm::length(here.leftWall), glm::length(here.rightWall));
                }
                blocks.push_back(e.cop->m_nearestTrackblockID);
            }
            physics.StepSimulation(1.f / 64, blocks);
        }
        physics.SetNFS3ControlTick({});
        float sum = 0, worst = 0;
        int failed = 0, impacts = 0;
        for (auto const &e : all) {
            std::printf("row %d passed %.1f turned %.2f s, impacts %d, at wall %.1f s, gap at end %.0f m\n", e.row, e.passed, e.turned,
                        e.impacts, e.wallTicks / 64.f, e.end);
            if (e.turned < 0) ++failed;
            else { sum += e.turned; worst = std::max(worst, e.turned); }
            impacts += e.impacts;
        }
        std::printf("Police turns: %d of %d turned, mean %.2f s, worst %.2f s, impacts %d\n", Units - failed, Units,
                    sum / std::max(1, Units - failed), worst, impacts);
    }

    // Far chase camera at every road row with the car pointing eight ways, as when it spins or sits against a
    // wall: how often the view would be under the road or outside a tunnel, before and after correction.
    void ReportChaseCamera(std::shared_ptr<OpenNFS::Track> const &track, char const *carName) {
        Config::get().race.physicsModel = PhysicsModel::NFS3_PC;
        auto car = CarLoader::LoadCar(NFSVersion::NFS_3, carName);
        car->physicsModel = PhysicsModel::NFS3_PC;
        PhysicsManager physics(track);
        physics.RegisterVehicle(car);
        auto const &rows = car->GetNFS3Simulation()->Roads();
        unsigned views = 0, tunnels = 0, wrong[2][2]{};
        float shortest = 100.f;
        for (std::size_t r = 0; r < rows.size(); ++r) {
            auto const &row = rows[r];
            glm::vec3 const centre{-row.center[0] / 65536.f, row.center[1] / 65536.f, row.center[2] / 65536.f};
            glm::vec3 const along = glm::normalize(glm::vec3(-row.frame[6], 0, row.frame[8]));
            tunnels += NFS3::HasRoadCeiling({-centre.x, centre.y, centre.z}, row);
            for (int way = 0; way < 8; ++way) {
                glm::vec3 const heading = glm::angleAxis(glm::radians(45.f * way), glm::vec3(0, 1, 0)) * along;
                glm::vec3 const focus = centre + glm::vec3(0, 1.1f, 0), eye = centre + glm::vec3(0, 2.6f, 0) - heading * 10.1f;
                glm::vec3 const fixed = KeepChaseViewOnRoad(focus, eye, rows, r);
                shortest = std::min(shortest, glm::distance(focus, fixed));
                ++views;
                for (int after = 0; after < 2; ++after) {
                    glm::vec3 const v = after ? fixed : eye;
                    NFS3::Vector3 const p{-v.x, v.y, v.z};
                    NFS3::RoadContact from;
                    from.row = r;
                    auto const contact = NFS3::QueryRoad(p, rows, from);
                    float const floor = contact.point.y - ((p.x - contact.point.x) * contact.frame[3] + (p.z - contact.point.z) * contact.frame[5]) /
                                                              std::max(contact.frame[4], .1f);
                    auto const &at = rows[contact.row];
                    float const across = (p.x - at.center[0] / 65536.f) * at.frame[0] + (p.z - at.center[2] / 65536.f) * at.frame[2];
                    wrong[after][0] += v.y < floor + .2f && floor < focus.y + 12.f;
                    wrong[after][1] += NFS3::HasRoadCeiling(p, at) && (across < -at.leftLimit || across > at.rightLimit);
                }
            }
        }
        std::printf("Chase camera: %u views, %u of %zu rows in tunnels; under the road %u -> %u, outside a tunnel %u -> %u, shortest %.1f m\n",
                    views, tunnels, rows.size(), wrong[0][0], wrong[1][0], wrong[0][1], wrong[1][1], shortest);
    }
} // namespace OpenNFS::Tools
