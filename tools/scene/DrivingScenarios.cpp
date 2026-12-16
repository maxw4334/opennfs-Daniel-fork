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
} // namespace OpenNFS::Tools
