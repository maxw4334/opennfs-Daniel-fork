#include "../../src/Camera/RoadCamera.h"
#include <cstdio>
#include <cstdlib>
#include "../../src/Loaders/CarLoader.h"
#include "../../src/Physics/NFS3/NFS3Simulation.h"
#include "../../src/Race/Agents/RacerAgent.h"
#include "../../src/Race/RoadblockPlan.h"
#include "Scenarios.h"
#include "../../src/Race/RespawnSpot.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <map>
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
        physics.SetControlTick([&] {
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
        physics.SetControlTick({});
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
        physics.SetControlTick([&] {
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
        physics.SetControlTick({});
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

    // Roadblocks all round the lap, left standing for four seconds: every car must stay upright, where it was put,
    // and clear of the others.
    void ValidateRoadblocks(std::shared_ptr<OpenNFS::Track> const &track, char const *carName) {
        Config::get().race.automaticTransmission = true;
        Config::get().race.physicsModel = PhysicsModel::NFS3_PC;
        auto const &road = track->Assets().virtualRoad;
        auto const &environment = track->Assets().environmentRoad;
        unsigned const n = unsigned(road.size());
        std::vector<double> distances{0};
        for (unsigned i = 0; i < n; ++i) distances.push_back(distances.back() + glm::distance(road[i].position, road[(i + 1) % n].position));
        PhysicsManager physics(track);
        auto car = CarLoader::LoadCar(NFSVersion::NFS_3, carName);
        auto const half = car->assetData.metadata.nfs3ModelHalfSize;
        std::vector<glm::vec2> const sizes(3, {half.x, half.z});
        struct Standing { std::shared_ptr<RacerAgent> cop; glm::vec3 start; std::size_t block; };
        std::vector<Standing> all;
        std::vector<RoadblockPlan> plans;
        auto usable = [&](unsigned r) {
            for (auto const &plan : plans)
                if (glm::distance(glm::vec3(road[r].position), glm::vec3(road[plan.row].position)) < 40.f) return false;
            for (unsigned k = 0; k < 7; ++k) {
                unsigned const e = (r + n + k - 3) % n;
                if (e < environment.size() && (environment[e].leftCovered || environment[e].rightCovered)) return false;
            }
            return true;
        };
        for (unsigned k = 0; k < 16; ++k) {
            auto plan = PlanRoadblock(road, distances, n * k / 16, 400., sizes, k % 2, usable);
            if (!plan) { std::printf("start row %u: nowhere suitable\n", n * k / 16); continue; }
            for (auto const &spot : plan->cars) {
                auto cop = std::make_shared<RacerAgent>(RacerData{"Cop", carName}, car, track, unsigned(all.size() + 1));
                physics.RegisterVehicle(cop->vehicle);
                cop->MakePolice(false);
                cop->Retire();
                cop->PlaceOnRoad(spot.position, spot.orientation, plan->row);
                all.push_back({cop, cop->vehicle->carBodyModel.position, plans.size()});
            }
            plans.push_back(std::move(*plan));
        }
        physics.SetControlTick([&] { for (auto &e : all) e.cop->Simulate(); });
        std::vector<uint32_t> blocks;
        for (int tick = 0; tick < 64 * 4; ++tick) {
            blocks.clear();
            for (auto &e : all) blocks.push_back(e.cop->m_nearestTrackblockID);
            physics.StepSimulation(1.f / 64, blocks);
        }
        physics.SetControlTick({});
        int bad = 0;
        for (std::size_t b = 0; b < plans.size(); ++b) {
            float moved = 0, upright = 1, apart = 100;
            for (std::size_t i = 0; i < all.size(); ++i) {
                if (all[i].block != b) continue;
                auto const &body = all[i].cop->vehicle->carBodyModel;
                moved = std::max(moved, glm::distance(body.position, all[i].start));
                upright = std::min(upright, glm::dot(body.orientation * glm::vec3(0, 1, 0), glm::normalize(glm::vec3(road[plans[b].row].normal))));
                for (std::size_t j = 0; j < i; ++j)
                    if (all[j].block == b) apart = std::min(apart, glm::distance(body.position, all[j].cop->vehicle->carBodyModel.position) - 2 * half.z);
            }
            bool const wrong = moved > 1.f || upright < .97f || apart < .2f;
            bad += wrong;
            std::printf("row %u width %.1f cars %zu open %.1f moved %.2f upright %.2f apart %.1f%s\n", plans[b].row, plans[b].width,
                        plans[b].cars.size(), plans[b].opening, moved, upright, apart, wrong ? "  WRONG" : "");
        }
        std::printf("Roadblocks: %zu placed, %d wrong\n", plans.size(), bad);
    }

    // Eight drivers run over spikes at speed: how fast do they slow, do they stay on the road, do they recover?
    void ReportFlatTyres(std::shared_ptr<OpenNFS::Track> const &track, char const *carName) {
        Config::get().race.automaticTransmission = true;
        Config::get().race.physicsModel = PhysicsModel::NFS3_PC;
        unsigned const n = unsigned(track->Assets().virtualRoad.size());
        PhysicsManager physics(track);
        auto car = CarLoader::LoadCar(NFSVersion::NFS_3, carName);
        std::vector<std::shared_ptr<RacerAgent>> all;
        for (unsigned k = 0; k < 8; ++k) {
            all.push_back(std::make_shared<RacerAgent>(RacerData{"Rival", carName}, car, track, k + 1));
            physics.RegisterVehicle(all.back()->vehicle);
            all.back()->ResetToVroad(n * k / 8, 0);
        }
        physics.SetControlTick([&] { for (auto &e : all) e->Simulate(); });
        std::vector<uint32_t> blocks;
        constexpr int Burst = 512 + 64 * 12, Fixed = Burst + 64 * 11;
        for (int tick = 0; tick < Fixed + 64 * 10; ++tick) {
            blocks.clear();
            for (auto &e : all) {
                if (tick == Burst || tick == Fixed) e->vehicle->GetNFS3Simulation()->SetFlatTyres(tick == Burst);
                blocks.push_back(e->m_nearestTrackblockID);
            }
            if (tick >= Burst && (tick - Burst) % 128 == 0) {
                std::printf("%+5.1f s:", (tick - Burst) / 64.f);
                for (auto &e : all) std::printf(" %4.0f", e->vehicle->GetSpeedKmHour());
                std::printf(" km/h\n");
            }
            physics.StepSimulation(1.f / 64, blocks);
        }
        physics.SetControlTick({});
    }

    // Can a cop catch someone driving well in a fast car? Sixteen cops each chase a point driven round the lap at
    // the pace of a hard-driven Diablo, starting 150 m behind it.
    void ReportPolicePace(std::shared_ptr<OpenNFS::Track> const &track, char const *carName) {
        Config::get().race.automaticTransmission = true;
        Config::get().race.physicsModel = PhysicsModel::NFS3_PC;
        auto const &road = track->Assets().virtualRoad;
        int const n = int(road.size());
        constexpr int Units = 16, Lead = 512 + 64 * 4, Total = Lead + 64 * 40;
        std::vector<float> along(n + 1), pace(n);
        for (int i = 0; i < n; ++i) along[i + 1] = along[i] + glm::distance(road[i].position, road[(i + 1) % n].position);
        for (int i = 0; i < n; ++i) {
            auto flat = [&](int r) { auto const f = road[(r + n) % n].forward; return glm::normalize(glm::vec3(f.x, 0, f.z)); };
            float const turn = std::acos(std::clamp(glm::dot(flat(i - 3), flat(i + 3)), -1.f, 1.f));
            float const length = std::max(1.f, std::remainder(along[(i + 3) % n] - along[(i - 3 + n) % n], along[n]));
            pace[i] = std::min(88.f, std::sqrt(13.f / std::max(turn / std::abs(length), .0015f)));
        }
        for (int pass = 0; pass < 2; ++pass) {
            for (int i = 0; i < n; ++i) {
                float const v = pace[i], step = along[i + 1] - along[i];
                pace[(i + 1) % n] = std::min(pace[(i + 1) % n], std::sqrt(v * v + 2 * step * std::min(6.f, 260.f / std::max(v, 5.f))));
            }
            for (int i = n - 1; i >= 0; --i) {
                float const v = pace[(i + 1) % n];
                pace[i] = std::min(pace[i], std::sqrt(v * v + 2 * 11.f * (along[i + 1] - along[i])));
            }
        }
        PhysicsManager physics(track);
        auto car = CarLoader::LoadCar(NFSVersion::NFS_3, carName);
        struct Chase { std::shared_ptr<RacerAgent> cop; float at{}, last{}, caught{-1}, gap{}, best{1e9f}; int impacts{}, close{}; };
        std::vector<Chase> all(Units);
        for (int k = 0; k < Units; ++k) {
            auto &e = all[k];
            e.cop = std::make_shared<RacerAgent>(RacerData{"Cop", carName}, car, track, k + 1);
            physics.RegisterVehicle(e.cop->vehicle);
            unsigned const row = unsigned(n * k / Units);
            e.cop->ResetToVroad(row, 0);
            e.cop->MakePolice(false);
        }
        physics.SetControlTick([&] { for (auto &e : all) e.cop->Simulate(); });
        std::vector<uint32_t> blocks;
        for (int tick = 0; tick < Total; ++tick) {
            blocks.clear();
            for (auto &e : all) {
                if (tick == Lead) e.at = along[e.cop->RoadRow()] + 150.f;
                if (tick >= Lead) {
                    e.at = std::fmod(e.at, along[n]);
                    int const i = std::clamp(int(std::upper_bound(along.begin(), along.end(), e.at) - along.begin()) - 1, 0, n - 1);
                    e.at += pace[i] / 64.f;
                    glm::vec3 const from = road[i].position, to = road[(i + 1) % n].position;
                    glm::vec3 const target = glm::mix(from, to, (e.at - along[i]) / std::max(along[i + 1] - along[i], .01f));
                    e.cop->SetChase(target, glm::normalize(to - from) * pace[i], 0);
                    e.gap = std::remainder(e.at - along[e.cop->RoadRow()], along[n]);
                    e.best = std::min(e.best, std::abs(e.gap));
                    if (e.caught < 0 && std::abs(e.gap) < 20.f) e.caught = (tick - Lead) / 64.f;
                    e.close += std::abs(e.gap) < 40.f;
                    if (tick % 4 == 0) {
                        float const speed = std::abs(e.cop->vehicle->GetSpeedKmHour());
                        e.impacts += e.last - speed > 15.f;
                        e.last = speed;
                    }
                }
                blocks.push_back(e.cop->m_nearestTrackblockID);
            }
            physics.StepSimulation(1.f / 64, blocks);
        }
        physics.SetControlTick({});
        int caught = 0, impacts = 0, close = 0;
        float seconds = 0;
        for (auto const &e : all) {
            std::printf("cop caught %.1f s, gap at end %.0f m, close %.0f%%, impacts %d\n", e.caught, e.gap, e.close / 25.6f, e.impacts);
            caught += e.caught >= 0;
            seconds += std::max(e.caught, 0.f);
            impacts += e.impacts;
            close += e.close;
        }
        std::printf("Police pace: %d of %d caught, mean %.1f s, close %.0f%% of the time, impacts %d\n", caught, Units, seconds / std::max(caught, 1),
                    close / 25.6f / Units, impacts);
    }

    // Eight rivals driving normally, each with one cop 30 m behind: how often is the rival spun round, and what does
    // it cost the cop?
    void ReportPolicePit(std::shared_ptr<OpenNFS::Track> const &track, char const *carName) {
        Config::get().race.automaticTransmission = true;
        Config::get().race.physicsModel = PhysicsModel::NFS3_PC;
        auto const &road = track->Assets().virtualRoad;
        unsigned const n = unsigned(road.size());
        constexpr int Pairs = 8, Lead = 512 + 64 * 9, Total = Lead + 64 * 40;
        PhysicsManager physics(track);
        auto car = CarLoader::LoadCar(NFSVersion::NFS_3, carName);
        auto fast = CarLoader::LoadCar(NFSVersion::NFS_3, "diab");
        struct Pair { std::shared_ptr<RacerAgent> cop, rival; bool sideways{}; int spins{}, first{-1}, copSideways{}, contact{}; bool touching{}, copWas{}; };
        std::vector<Pair> all(Pairs);
        for (int k = 0; k < Pairs; ++k) {
            auto &e = all[k];
            unsigned const row = n * k / Pairs;
            e.rival = std::make_shared<RacerAgent>(RacerData{"Rival", "diab"}, fast, track, 2 * k + 1);
            e.cop = std::make_shared<RacerAgent>(RacerData{"Cop", carName}, car, track, 2 * k + 2);
            physics.RegisterVehicle(e.rival->vehicle);
            physics.RegisterVehicle(e.cop->vehicle);
            e.rival->ResetToVroad((row + 6) % n, 0);
            e.cop->ResetToVroad(row, 0);
            e.cop->MakePolice(false);
        }
        physics.SetControlTick([&] { for (auto &e : all) { e.rival->Simulate(); e.cop->Simulate(); } });
        std::vector<uint32_t> blocks;
        static char const *trace = std::getenv("ONFS_PIT_TRACE");
        for (int tick = 0; tick < Total; ++tick) {
            blocks.clear();
            for (std::size_t k = 0; k < all.size(); ++k) {
                auto &e = all[k];
                auto const v = e.rival->vehicle->GetWorldVelocity();
                if (tick >= Lead - 64 * 7) e.cop->SetChase(e.rival->vehicle->carBodyModel.position, v, 0);
                if (tick >= Lead) {
                    auto off = [&](RacerAgent const &who) {
                        auto const forward = Utils::bulletToGlm(who.vehicle->GetVehicle()->getForwardVector());
                        return glm::dot(forward, glm::normalize(glm::vec3(road[who.RoadRow()].forward)));
                    };
                    float const rival = off(*e.rival), cop = off(*e.cop);
                    float const apart = glm::distance(e.rival->vehicle->carBodyModel.position, e.cop->vehicle->carBodyModel.position);
                    if (rival < .6f && !e.sideways && apart < 25.f) { e.sideways = true; ++e.spins; if (e.first < 0) e.first = tick - Lead; }
                    if (rival > .9f) e.sideways = false;
                    if (cop < .5f && !e.copWas) { e.copWas = true; ++e.copSideways; }
                    if (cop > .9f) e.copWas = false;
                    bool const touching = apart < 4.6f;
                    e.contact += touching && !e.touching;
                    e.touching = touching;
                    if (trace && std::atoi(trace) == int(k) && tick % 8 == 0) {
                        auto const forward = Utils::bulletToGlm(e.rival->vehicle->GetVehicle()->getForwardVector());
                        auto const d = e.cop->vehicle->carBodyModel.position - e.rival->vehicle->carBodyModel.position;
                        std::printf("t=%.2f rival v %.0f off %.2f | cop v %.0f off %.2f along %.1f across %.1f\n", (tick - Lead) / 64.f,
                                    e.rival->vehicle->GetSpeedKmHour(), rival, e.cop->vehicle->GetSpeedKmHour(), cop, glm::dot(d, forward),
                                    glm::dot(d, glm::vec3(forward.z, 0, -forward.x)));
                    }
                }
                blocks.push_back(e.cop->m_nearestTrackblockID);
                blocks.push_back(e.rival->m_nearestTrackblockID);
            }
            physics.StepSimulation(1.f / 64, blocks);
        }
        physics.SetControlTick({});
        int spins = 0, done = 0, cops = 0, contacts = 0;
        for (auto const &e : all) {
            std::printf("rival spun %d times (first %.1f s), contacts %d, cop spun %d\n", e.spins, e.first / 64.f, e.contact, e.copSideways);
            spins += e.spins; done += e.spins > 0; cops += e.copSideways; contacts += e.contact;
        }
        std::printf("Police PIT: %d of %d rivals spun, %d spins, %d contacts, cops spun %d\n", done, Pairs, spins, contacts, cops);
    }

    // Two laps by a fast car with the police player's catch-up speed: where it leaves the ground, and whether it lands
    // on its wheels.
    void ReportJumps(std::shared_ptr<OpenNFS::Track> const &track, char const *carName) {
        Config::get().race.automaticTransmission = true;
        Config::get().race.physicsModel = PhysicsModel::NFS3_PC;
        PhysicsManager physics(track);
        RacerAgent agent(RacerData{"Player", carName}, CarLoader::LoadCar(NFSVersion::NFS_3, carName), track, 1);
        auto const car = agent.vehicle;
        physics.RegisterVehicle(car);
        agent.ResetToVroad(0, 0);
        auto &simulation = *car->GetNFS3Simulation();
        physics.SetControlTick([&] {
            agent.Simulate();
            simulation.SetPursuitSpeed(62.f, 4.f);
        });
        int air = 0, jumps = 0, over = 0;
        float worst = 1.f, seconds = 0;
        bool down = false;
        unsigned from = 0;
        for (int t = 0; t < 64 * 240; ++t) {
            physics.StepSimulation(1.f / 64, {agent.m_nearestTrackblockID});
            float const up = simulation.Basis()[4];
            static char const *trace = std::getenv("ONFS_JUMP_TRACE");
            if (trace && std::abs(int(agent.RoadRow()) - std::atoi(trace)) < 8) {
                auto const &m = simulation.State().motion;
                auto const &b = simulation.Basis();
                std::printf("t%d row %u air %d up %.2f nose %.2f v %.1f %.1f %.1f spin %.2f %.2f %.2f h %.2f n %.2f impact %.1f\n", t, agent.RoadRow(), simulation.Airborne(), up, b[7],
                            m.velocity.x, m.velocity.y, m.velocity.z, m.angularVelocity.x, m.angularVelocity.y, m.angularVelocity.z,
                            simulation.Position().y - simulation.Contact().point.y, simulation.Contact().frame[4], simulation.PeakImpact());
            }
            if (simulation.Airborne()) {
                if (!air++) { from = agent.RoadRow(); worst = 1.f; }
                worst = std::min(worst, up);
            } else {
                if (air > 32) { ++jumps; seconds = std::max(seconds, air / 64.f); if (worst < .8f) std::printf("jump at row %u, %.1f s, lowest up %.2f, now %.0f km/h\n", from, air / 64.f, worst, car->GetSpeedKmHour()); }
                air = 0;
            }
            if (up < .17f && !down) { ++over; std::printf("over at row %u\n", agent.RoadRow()); }
            down = up < .17f || (down && up < .7f);
        }
        std::printf("Jumps: %d of half a second or more (longest %.1f s), on its roof or side %d times\n", jumps, seconds, over);
    }

    // Reset button at every eighth row, plus every row whose middle is blocked: put the car back the old way (middle of
    // the same row) and the new one, floor it for three seconds without steering, and see whether it gets away.
    void ReportResets(std::shared_ptr<OpenNFS::Track> const &track, char const *carName) {
        Config::get().race.automaticTransmission = true;
        Config::get().race.physicsModel = PhysicsModel::NFS3_PC;
        auto const &road = track->Assets().virtualRoad;
        PhysicsManager physics(track);
        RacerAgent agent(RacerData{"Player", carName}, CarLoader::LoadCar(NFSVersion::NFS_3, carName), track, 0);
        auto const car = agent.vehicle;
        physics.RegisterVehicle(car);
        auto const &rows = car->GetNFS3Simulation()->Roads();
        VehicleControls go;
        go.throttleAxis = 1.f;
        go.accelerate = true;
        physics.SetControlTick([&] { car->ApplyControls(go); });
        auto run = [&](int ticks) {
            for (int t = 0; t < ticks; ++t) physics.StepSimulation(1.f / 64, {agent.m_nearestTrackblockID});
        };
        agent.ResetToVroad(0, 0);
        run(520);
        int tried = 0, blocked = 0, stuck[2]{}, unclear = 0;
        float shortest = 1e9f, longest = 0;
        for (unsigned r = 0; r < road.size(); ++r) {
            glm::vec3 const middle = glm::vec3(road[r].position) + glm::vec3(road[r].respawn);
            bool const bad = !ClearForCar(rows, r, middle, glm::vec3(road[r].forward), 15.f);
            blocked += bad;
            if (!bad && r % 8) continue;
            ++tried;
            for (int way = 0; way < 2; ++way) {
                agent.ResetToVroad(r, 0);
                if (way) agent.Unstick(20.f);
                glm::vec3 const from = car->carBodyModel.position;
                if (way) {
                    float const moved = glm::distance(from, middle);
                    shortest = std::min(shortest, moved);
                    longest = std::max(longest, moved);
                    unclear += !ClearForCar(rows, agent.RoadRow(), from, glm::vec3(road[agent.RoadRow()].forward), 15.f);
                }
                run(192);
                physics.InterpolateVehicleMeshes();
                if (glm::distance(car->carBodyModel.position, from) < 10.f) {
                    ++stuck[way];
                    if (way) std::printf("stuck: row %u -> %u moved %.1f\n", r, agent.RoadRow(), glm::distance(car->carBodyModel.position, from));
                }
            }
        }
        physics.SetControlTick({});
        std::printf("Resets: %d of %zu rows blocked in the middle; %d tried: stuck %d -> %d, not clear %d, moved %.0f to %.0f m\n",
                    blocked, road.size(), tried, stuck[0], stuck[1], unclear, shortest, longest);
    }

    // Alternate Empire City: a car sent straight at every pillar, on its middle and near both corners, at two speeds.
    // None may get inside. The last two places have no pillar and show that the check notices a car passing through.
    void ReportPillars(std::shared_ptr<OpenNFS::Track> const &track, char const *carName) {
        Config::get().race.automaticTransmission = true;
        Config::get().race.physicsModel = PhysicsModel::NFS3_PC;
        auto const &road = track->Assets().virtualRoad;
        PhysicsManager physics(track);
        RacerAgent agent(RacerData{"Player", carName}, CarLoader::LoadCar(NFSVersion::NFS_3, carName), track, 0);
        auto const car = agent.vehicle;
        physics.RegisterVehicle(car);
        physics.SetControlTick([&] { car->ApplyControls(VehicleControls{}); });
        auto run = [&](int ticks) {
            for (int t = 0; t < ticks; ++t) physics.StepSimulation(1.f / 64, {agent.m_nearestTrackblockID});
        };
        agent.ResetToVroad(0, 0);
        run(520);
        struct Place { unsigned row; float side; };
        std::vector<Place> const places{{408, -1}, {414, 1}, {420, -1}, {426, 1}, {431, -1}, {437, 1}, {445, -1}, {451, 1}, {458, -1}, {465, 1}, {470, -1}, {475, 1}, {481, -1},
                                        {569, -1}, {569, 1}, {642, -1}, {642, 1}, {676, -1}, {676, 1}, {726, -1}, {726, 1}, {760, -1}, {760, 1}, {1139, -1}, {1139, 1}, {500, -1}, {500, 1}};
        // The overpass legs in the middle of the released road, on both versions of the track (rows 281 apart).
        bool const alternate = road.size() == 1511;
        std::vector<Place> all;
        if (alternate) all = places;
        for (unsigned const row : {1267u, 1274u, 1282u, 1290u, 1297u, 1305u, 1313u, 1324u, 1332u, 1341u, 1350u, 1361u, 1368u, 1375u, 1381u, 1389u, 1396u}) all.push_back({alternate ? row : row - 281, 0});
        for (auto const &[row, side] : all) {
            float const half = side == 0 ? 1.5f : 2.4f;
            auto const &r = road.at(row);
            glm::vec3 const right = glm::normalize(glm::vec3(r.right)), forward = glm::normalize(glm::vec3(r.forward)), pillar = glm::vec3(r.position) + right * (side == 0 ? 2.f : side * 10.5f);
            int inside = 0, tries = 0, lost = 0;
            float closest = 99.f;
            for (float const speed : {15.f, 60.f})
                for (float const aim : {-half * .75f, 0.f, half * .75f}) {
                    agent.ResetToVroad(row, 0);
                    glm::vec3 const from = pillar + right * aim - forward * 14.f;
                    unsigned nearest = row;
                    for (unsigned i = row - 6; i <= row; ++i)
                        if (glm::distance(glm::vec3(road[i].position), from) < glm::distance(glm::vec3(road[nearest].position), from)) nearest = i;
                    agent.PlaceOnRoad({from.x, road[nearest].position.y - .1f, from.z}, glm::conjugate(glm::toQuat(glm::lookAt(from, from - forward, glm::vec3(0, 1, 0)))), nearest);
                    auto state = car->NFS3CollisionState();
                    state.motion.velocity = {-forward.x * speed, 0, forward.z * speed};
                    car->ApplyNFS3CollisionState(state);
                    ++tries;
                    bool in = false;
                    for (int t = 0; t < 96; ++t) {
                        run(1);
                        auto const &p = car->GetNFS3Simulation()->Position();
                        glm::vec3 const d = glm::vec3(-p.x, p.y, p.z) - pillar;
                        float const across = std::abs(glm::dot(d, right)), along = std::abs(glm::dot(d, forward));
                        closest = std::min(closest, std::max(across, along));
                        in |= across < half && along < half;
                        if (std::getenv("ONFS_PILLAR_TRACE") && t % 4 == 0) std::printf("\n  row %u speed %.0f aim %.1f t %d: across %.1f along %.1f up %.1f contact %zu\n", row, speed, aim, t, glm::dot(d, right), glm::dot(d, forward), d.y, car->GetNFS3Simulation()->Contact().row);
                        if (!std::isfinite(p.x) || std::abs(d.y) > 15.f) { ++lost; break; }
                    }
                    inside += in;
                }
            std::printf("\npillar row %u %s: %d of %d got inside, closest %.1f m from its middle, lost %d\n", row, side == 0 ? "middle" : side < 0 ? "left" : "right", inside, tries, closest, lost);
        }
        physics.SetControlTick({});
    }

    // High Stakes shortcuts: every stretch of ground outside the main road's limits, driven from one end to the other.
    // Slides a car at a shallow angle onto both edges of every row. A wall scrapes; what takes nearly all the speed is
    // either something to hit head on or a flaw in the ground. ONFS_PROBE_PHYSICS=nfs3 for the other model.
    void ReportEdges(std::shared_ptr<OpenNFS::Track> const &track, char const *carName) {
        Config::get().race.automaticTransmission = true;
        auto const *forced = std::getenv("ONFS_PROBE_PHYSICS");
        bool const third = forced && std::string(forced) == "nfs3";
        Config::get().race.physicsModel = third ? PhysicsModel::NFS3_PC : PhysicsModel::NFS4_PC;
        PhysicsManager physics(track);
        RacerAgent agent(RacerData{"Player", carName}, CarLoader::LoadCar(NFSVersion::NFS_4, carName), track, 0);
        auto const car = agent.vehicle;
        physics.RegisterVehicle(car);
        physics.SetControlTick([&] { car->ApplyControls(VehicleControls{}); });
        auto run = [&](int ticks) { for (int t = 0; t < ticks; ++t) physics.StepSimulation(1.f / 64, {agent.m_nearestTrackblockID}); };
        agent.ResetToVroad(0, 0);
        run(520);
        auto const &road = track->Assets().virtualRoad;
        float const angle = glm::radians(std::getenv("ONFS_EDGE_ANGLE") ? std::stof(std::getenv("ONFS_EDGE_ANGLE")) : 18.f);
        // ONFS_EDGE_FROM: start at most this far from the middle, where the verge is wide.
        float const inside = std::getenv("ONFS_EDGE_FROM") ? std::stof(std::getenv("ONFS_EDGE_FROM")) : 1e9f;
        int driven = 0, stopped = 0;
        for (std::size_t row = 0; row < road.size(); ++row)
            for (int const side : {-1, 1}) {
                auto const &point = road[row];
                float const limit = glm::length(glm::vec3(side < 0 ? point.leftWall : point.rightWall));
                if (limit < 3.f) continue;
                glm::vec3 const forward = glm::normalize(glm::vec3(point.forward)), right = glm::normalize(glm::vec3(point.right));
                glm::vec3 const way = glm::normalize(forward * std::cos(angle) + right * (float(side) * std::sin(angle)));
                glm::vec3 const from = glm::vec3(point.position) + right * (float(side) * std::max(0.f, std::min(limit - 5.f, inside)));
                agent.PlaceOnRoad(from, glm::conjugate(glm::toQuat(glm::lookAt(from, from - way, glm::vec3(0, 1, 0)))), unsigned(row));
                run(2);
                float const before = 43.f;
                glm::vec3 const native{-way.x * before, way.y * before, way.z * before};
                if (third) {
                    auto state = car->NFS3CollisionState();
                    state.motion.velocity = {native.x, native.y, native.z};
                    car->ApplyNFS3CollisionState(state);
                } else car->GetNFS4Simulation()->state.collision.body.velocity = {native.x, native.y, native.z};
                float previous = before, worst = 0;
                glm::vec3 where{};
                for (int t = 0; t < 32; ++t) {
                    run(2);
                    float const now = glm::length(car->GetWorldVelocity());
                    if (previous - now > worst) { worst = previous - now; where = car->carBodyModel.position; }
                    previous = now;
                }
                ++driven;
                if (worst < .5f * before) continue;
                ++stopped;
                std::size_t nearest = row;
                for (std::size_t i = row; i < row + 16; ++i)
                    if (glm::distance(glm::vec3(road[i % road.size()].position), where) < glm::distance(glm::vec3(road[nearest].position), where)) nearest = i % road.size();
                auto const &spot = road[nearest];
                std::printf("\nedge from row %zu %s: loses %.0f of %.0f m/s at row %zu, %.1f m across (walls -%.1f %.1f), at %.1f %.1f %.1f", row, side < 0 ? "left" : "right", worst, before, nearest,
                            glm::dot(where - glm::vec3(spot.position), glm::normalize(glm::vec3(spot.right))), glm::length(glm::vec3(spot.leftWall)), glm::length(glm::vec3(spot.rightWall)), where.x, where.y, where.z);
            }
        std::printf("\nedges driven %d, stopped dead %d\n", driven, stopped);
        physics.SetControlTick({});
    }

    void ReportShortcuts(std::shared_ptr<OpenNFS::Track> const &track, char const *carName) {
        Config::get().race.automaticTransmission = true;
        Config::get().race.physicsModel = PhysicsModel::NFS3_PC;
        PhysicsManager physics(track);
        RacerAgent agent(RacerData{"Player", carName}, CarLoader::LoadCar(NFSVersion::NFS_4, carName), track, 0);
        auto const car = agent.vehicle;
        physics.RegisterVehicle(car);
        physics.SetControlTick([&] { car->ApplyControls(VehicleControls{}); });
        auto run = [&](int ticks) { for (int t = 0; t < ticks; ++t) physics.StepSimulation(1.f / 64, {agent.m_nearestTrackblockID}); };
        agent.ResetToVroad(0, 0);
        run(520);
        auto const rows = car->GetNFS3Simulation()->Roads();
        struct Piece { std::size_t row; int polygon; glm::vec3 middle; bool outside; float room; std::vector<std::size_t> next; int cluster = -1; };
        std::vector<Piece> pieces;
        std::map<std::pair<std::size_t, int>, std::size_t> index;
        for (std::size_t i = 0; i < rows.size(); ++i)
            for (int p = 0; p < int(rows[i].polygons.size()); ++p) {
                auto const &polygon = rows[i].polygons[p];
                auto const surface = polygon.flags & 15;
                if (surface == 0 || surface == 14 || polygon.frame[4] < .3f) continue;
                glm::vec3 m(0);
                for (auto const &v : polygon.vertices) m += glm::vec3(v.x, v.y, v.z) * .25f;
                NFS3::Vector3 held{m.x, m.y, m.z};
                NFS3::ConstrainRoadBounds(held, {1, 0, 0, 0, 1, 0, 0, 0, 1}, {.1f, .1f, .1f}, rows[i]);
                index[{i, p}] = pieces.size();
                pieces.push_back({i, p, m, std::hypot(held.x - m.x, held.z - m.z) > .5f, 9.f, {}});
            }
        for (auto &piece : pieces) {
            NFS3::RoadContact c; c.row = piece.row; c.polygon = piece.polygon; c.onPolygon = true;
            auto const &v = rows[piece.row].polygons[piece.polygon].vertices;
            for (int const edge : {1, 2, 4, 8}) {
                auto const other = NFS3::RoadNeighbour(c, edge, rows);
                auto const found = other ? index.find({other->row, other->polygon}) : index.end();
                if (found != index.end() && std::abs(pieces[found->second].middle.y - piece.middle.y) < 4.f) { piece.next.push_back(found->second); continue; }
                int const a = edge == 1 ? 1 : edge == 2 ? 3 : edge == 4 ? 0 : 2;
                glm::vec2 const from(v[a].x, v[a].z), along = glm::normalize(glm::vec2(v[(a + 1) % 4].x, v[(a + 1) % 4].z) - from), to = glm::vec2(piece.middle.x, piece.middle.z) - from;
                piece.room = std::min(piece.room, std::abs(along.x * to.y - along.y * to.x));
            }
        }
        int clusters = 0;
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            if (!pieces[i].outside || pieces[i].cluster >= 0) continue;
            std::vector<std::size_t> open{i};
            pieces[i].cluster = clusters;
            while (!open.empty()) {
                auto const at = open.back(); open.pop_back();
                for (auto const n : pieces[at].next) if (pieces[n].outside && pieces[n].cluster < 0) { pieces[n].cluster = clusters; open.push_back(n); }
            }
            ++clusters;
        }
        int driven = 0, through = 0;
        for (int c = 0; c < clusters; ++c) {
            // From the road at one end to the road at the other, the middle of the ground preferred.
            std::vector<std::size_t> ends;
            for (std::size_t i = 0; i < pieces.size(); ++i)
                if (!pieces[i].outside && pieces[i].room > 1.3f && std::ranges::any_of(pieces[i].next, [&](auto n) { return pieces[n].cluster == c; })) ends.push_back(i);
            std::size_t a = 0, b = 0;
            float far_ = 0;
            for (auto const i : ends) for (auto const k : ends) if (float const d = glm::distance(pieces[i].middle, pieces[k].middle); d > far_) { far_ = d; a = i; b = k; }
            if (far_ < 8.f) continue;
            std::vector<float> cost(pieces.size(), 1e9f);
            std::vector<std::size_t> back(pieces.size(), a);
            std::set<std::pair<float, std::size_t>> queue{{0.f, a}};
            cost[a] = 0;
            while (!queue.empty()) {
                auto const [d, at] = *queue.begin(); queue.erase(queue.begin());
                if (d > cost[at]) continue;
                for (auto const n : pieces[at].next) {
                    if (n != b && pieces[n].cluster != c) continue;
                    float const step = d + glm::distance(pieces[at].middle, pieces[n].middle) * (pieces[n].room < 1.3f ? 20.f : 1.f);
                    if (step < cost[n]) { cost[n] = step; back[n] = at; queue.insert({step, n}); }
                }
            }
            if (cost[b] > 1e8f) continue;
            std::vector<std::size_t> path{b};
            float tight = pieces[b].room;
            while (path.back() != a) { path.push_back(back[path.back()]); tight = std::min(tight, pieces[path.back()].room); }
            std::ranges::reverse(path);
            for (bool const reverse : {false, true}) {
                if (reverse) std::ranges::reverse(path);
                auto const heading = pieces[path[1]].middle - pieces[path[0]].middle;
                auto world = [](glm::vec3 v) { return glm::vec3(-v.x, v.y, v.z); };
                glm::vec3 const from = world(pieces[path[0]].middle), forward = glm::normalize(world(heading));
                agent.PlaceOnRoad({from.x, from.y - .1f, from.z}, glm::conjugate(glm::toQuat(glm::lookAt(from, from - forward, glm::vec3(0, 1, 0)))), unsigned(pieces[path[0]].row));
                std::size_t goal = 1;
                int stuck = 0;
                for (; goal < path.size() && stuck < 96; ++stuck) {
                    auto const &p = car->GetNFS3Simulation()->Position();
                    glm::vec2 const d(pieces[path[goal]].middle.x - p.x, pieces[path[goal]].middle.z - p.z);
                    if (glm::length(d) < 1.2f) { ++goal; stuck = 0; continue; }
                    auto state = car->NFS3CollisionState();
                    auto const v = glm::normalize(d) * 14.f;
                    state.motion.velocity = {v.x, state.motion.velocity.y, v.y};
                    // Turn the car's nose the way it goes.
                    glm::vec2 const nose(state.basis[6], state.basis[8]);
                    state.motion.angularVelocity.y = std::clamp(std::atan2(nose.y * d.x - nose.x * d.y, glm::dot(nose, d)) * 6.f, -5.f, 5.f);
                    car->ApplyNFS3CollisionState(state);
                    run(1);
                }
                ++driven;
                bool const passed = goal == path.size();
                through += passed;
                std::printf("\nshortcut rows %zu to %zu, %.0f m, narrowest %.1f m each side: %s", pieces[path.front()].row, pieces[path.back()].row, far_, tight, passed ? "through" : "STOPPED");
                if (!passed) std::printf(" at row %zu, piece %zu of %zu", pieces[path[goal]].row, goal, path.size());
                if (!passed) {
                    auto const &p = car->GetNFS3Simulation()->Position();
                    auto const &contact = car->GetNFS3Simulation()->Contact();
                    std::printf("; car %.1f %.1f %.1f on row %zu polygon %d, wants %.1f %.1f %.1f; posts", p.x, p.y, p.z, contact.row, contact.polygon, pieces[path[goal]].middle.x, pieces[path[goal]].middle.y, pieces[path[goal]].middle.z);
                    if (rows[contact.row].obstacles) for (auto const &o : *rows[contact.row].obstacles)
                        if (std::hypot(o.position.x - p.x, o.position.z - p.z) < o.radius + 6.f) std::printf(" [%.1f %.1f %.1f r %.2f type %d]", o.position.x, o.position.y, o.position.z, o.radius, int(o.type));
                }
            }
        }
        std::printf("\nshortcuts driven %d ways, %d through\n", driven, through);
        physics.SetControlTick({});
    }

    // Standing starts at full throttle, uphill and down, both ways round the track: does the car pull away?
    void ReportClimbs(std::shared_ptr<OpenNFS::Track> const &track, char const *carName) {
        Config::get().race.automaticTransmission = true;
        Config::get().race.physicsModel = PhysicsModel::NFS3_PC;
        auto const &road = track->Assets().virtualRoad;
        PhysicsManager physics(track);
        RacerAgent agent(RacerData{"Player", carName}, CarLoader::LoadCar(NFSVersion::NFS_3, carName), track, 0);
        auto const car = agent.vehicle;
        physics.RegisterVehicle(car);
        if (std::string(carName).find("pursuit") != std::string::npos) agent.MakePolice();
        VehicleControls go;
        go.throttleAxis = 1.f;
        go.accelerate = true;
        physics.SetControlTick([&] { car->ApplyControls(go); });
        auto run = [&](int ticks) {
            for (int t = 0; t < ticks; ++t) physics.StepSimulation(1.f / 64, {agent.m_nearestTrackblockID});
        };
        agent.ResetToVroad(0, 0);
        run(520);
        int tried = 0, stuck = 0, steepStuck = 0, steep = 0;
        for (unsigned r = 0; r < road.size(); r += 16)
            for (int way = 0; way < 2; ++way) {
                auto const &a = road[r], &b = road[(r + (way ? road.size() - 2 : 2)) % road.size()];
                glm::vec3 const along = glm::vec3(b.position) - glm::vec3(a.position);
                float const grade = along.y / std::max(glm::length(glm::vec2(along.x, along.z)), .1f);
                agent.ResetToVroad(r, 0);
                if (way) {
                    auto transform = car->GetVehicleRigidBody()->getWorldTransform();
                    transform.setRotation(btQuaternion(btVector3(0, 1, 0), SIMD_PI) * transform.getRotation());
                    if (auto *simulation = car->GetNFS3Simulation()) {
                        auto basis = simulation->Basis();
                        for (int i : {0, 1, 2, 6, 7, 8}) basis[i] = -basis[i];
                        simulation->Reset(simulation->Position(), basis);
                    }
                }
                physics.InterpolateVehicleMeshes();
                glm::vec3 const from = car->carBodyModel.position;
                run(192);
                physics.InterpolateVehicleMeshes();
                float const moved = glm::distance(car->carBodyModel.position, from);
                ++tried;
                steep += grade > .06f;
                if (moved < 8.f) {
                    ++stuck;
                    steepStuck += grade > .06f;
                    std::printf("no start: row %u %s, grade %.0f%%, moved %.1f m\n", r, way ? "back" : "on", grade * 100, moved);
                }
            }
        physics.SetControlTick({});
        std::printf("Climbs: %s, %d starts (%d uphill over 6%%): %d stuck, %d of them uphill\n", carName, tried, steep, stuck, steepStuck);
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
        unsigned views = 0, tunnels = 0, wrong[2][3]{};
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
                    wrong[after][2] += across < -at.leftLimit - .1f || across > at.rightLimit + .1f;
                    wrong[after][1] += NFS3::HasRoadCeiling(p, at) && (across < -at.leftLimit || across > at.rightLimit);
                }
            }
        }
        std::printf("Chase camera: %u views, %u of %zu rows in tunnels; under the road %u -> %u, outside a tunnel %u -> %u, shortest %.1f m; past the road edge %u -> %u\n",
                    views, tunnels, rows.size(), wrong[0][0], wrong[1][0], wrong[0][1], wrong[1][1], shortest, wrong[0][2], wrong[1][2]);
    }
} // namespace OpenNFS::Tools
