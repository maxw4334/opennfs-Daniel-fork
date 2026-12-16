// Optional headless integration runner. Requires the user's local game assets;
// nothing from those assets is included in the repository.
#include "NFS3CarpAdapter.h"
#include "NFS3Simulation.h"
#include "NFS3TrackAdapter.h"
#include "NFS3PS1Collision.h"
#include "../../src/Race/NFS3/SkidMarkSimulation.h"
#include "../../src/Audio/NFS4/MusicSelection.h"
#include <NFS3/NFS3Loader.h>
#include <NFS2/NFS2Loader.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <cstdlib>
#include <iostream>

int main(int argc, char **argv) {
    if (argc != 4 && argc != 5) {
        std::cerr << "Usage: NFS3DriveProbe car-directory extraction-directory track-directory [--skids]\n"
                     "       NFS3DriveProbe car-directory extraction-directory ps1-track-base-path --ps1  (e.g. resources/NFS_3_PS1/zzztr02a)\n";
        return 2;
    }
    try {
        namespace Physics = OpenNFS::NFS3;
        bool const skids = argc == 5 && std::string(argv[4]) == "--skids";
        bool const ps1 = argc == 5 && std::string(argv[4]) == "--ps1";
        if (argc == 5 && !skids && !ps1) throw std::runtime_error("Unknown probe option");
        auto const car = LibOpenNFS::NFS3::Loader::LoadCar(argv[1], argv[2]);
        auto const track = ps1 ? LibOpenNFS::NFS2::Loader<LibOpenNFS::NFS2::PS1>::LoadTrack(NFSVersion::NFS_3_PS1, argv[3])
                               : LibOpenNFS::NFS3::Loader::LoadTrack(argv[3]);
        auto const roads = std::make_shared<std::vector<Physics::RoadRow>>(
            ps1 ? Physics::RoadsFromVirtualRoad(track.virtualRoad, .2f, &track.trackBlocks) : Physics::RoadsFromTrack(*track.nfs3Collision));
        // ONFS_PROBE_PS1_STRIPS keeps the generated strips even where a matching PC track is installed.
        if (ps1 && !std::getenv("ONFS_PROBE_PS1_STRIPS"))
            if (auto pc = Physics::PCRoadsForPS1(std::filesystem::path(argv[3]).filename().string(), *roads)) {
                std::cerr << "using PC collision\n";
                *roads = std::move(*pc);
            }
        auto const &half = car.metadata.nfs3ModelHalfSize;
        auto body = Physics::PrepareBody(car.physicsData.mass, {half.x, half.y, half.z});
        body.suspensionStiffness = car.physicsData.originalSuspensionStiffness;
        Physics::Simulation simulation(Physics::ParametersFromCarp(car.physicsData, std::getenv("ONFS_PROBE_AUTO") ? Physics::Transmission::Automatic : Physics::Transmission::Manual, body.inverseYawInertia),
                                       body, roads, std::getenv("ONFS_PROBE_COUNTDOWN") != nullptr);
        // ONFS_PROBE_LIMITS=from-to prints PS1 raw wall data, drawn extents and final physics limits.
        // ONFS_PROBE_CENTERS=1 prints every row centre (compare PS1 and PC layouts).
        if (std::getenv("ONFS_PROBE_CENTERS")) {
            for (auto const &row : *roads) std::printf("%.2f %.2f %.2f\n", row.center[0] / 65536.f, row.center[1] / 65536.f, row.center[2] / 65536.f);
            return 0;
        }
        if (auto const *lim = std::getenv("ONFS_PROBE_LIMITS"); lim && !ps1) {
            unsigned from = 0, to = 0; std::sscanf(lim, "%u-%u", &from, &to);
            for (unsigned r = from; r <= to && r < roads->size(); ++r) {
                auto const &row = (*roads)[r];
                std::printf("row %u pc center %.1f %.1f final -%.1f/+%.1f walls %02x ceil %.1f\n", r, row.center[0] / 65536.f, row.center[2] / 65536.f,
                            row.leftLimit, row.rightLimit, row.wallFlags, row.ceilingHeight ? *row.ceilingHeight : 0.f);
            }
            return 0;
        }
        if (auto const *lim = std::getenv("ONFS_PROBE_LIMITS"); lim && ps1) {
            unsigned from = 0, to = 0; std::sscanf(lim, "%u-%u", &from, &to);
            auto const extents = Physics::DrivableExtents(track.virtualRoad, track.trackBlocks, .2f);
            for (unsigned r = from; r <= to && r < roads->size(); ++r) {
                auto const &row = (*roads)[r];
                auto const &v = track.virtualRoad[r];
                glm::vec3 const rr = glm::normalize(glm::vec3(v.right.x, 0, v.right.z)), ff = glm::normalize(glm::vec3(v.forward.x, 0, v.forward.z));
                std::printf("skew %.0fdeg ", glm::degrees(std::asin(std::clamp(glm::dot(rr, ff), -1.f, 1.f))));
                std::printf("row %u center %.1f %.1f raw -%.1f/+%.1f drawn -%.1f/+%.1f final -%.1f/+%.1f walls %02x ceil %.1f\n", r, row.center[0] / 65536.f, row.center[2] / 65536.f, glm::length(v.leftWall),
                            glm::length(v.rightWall), extents[r][0], extents[r][1], row.leftLimit, row.rightLimit, row.wallFlags,
                            row.ceilingHeight ? *row.ceilingHeight : 0.f);
            }
            return 0;
        }
        if (auto const *pp = std::getenv("ONFS_PROBE_POLYS")) {
            unsigned from = 0, to = 0; std::sscanf(pp, "%u-%u", &from, &to);
            for (unsigned r = from; r <= to && r < roads->size(); ++r) {
                auto const &row = (*roads)[r];
                float const cx = row.center[0] / 65536.f, cy = row.center[1] / 65536.f, cz = row.center[2] / 65536.f;
                std::cout << "row " << r << ':';
                for (auto const &poly : row.polygons) {
                    float lo = 1e9, hi = -1e9, ymax = -1e9;
                    for (auto const &v : poly.vertices) { float const l = (v.x - cx) * row.frame[0] + (v.z - cz) * row.frame[2]; lo = std::min(lo, l); hi = std::max(hi, l); ymax = std::max(ymax, v.y - cy); }
                    std::printf(" [%.1f..%.1f f%02x ny%.2f h%.2f]", lo, hi, poly.flags, poly.frame[4], ymax);
                }
                std::cout << '\n';
            }
            return 0;
        }
        if (auto const *ob = std::getenv("ONFS_PROBE_OBSTACLES")) {
            unsigned from = 0, to = 0; std::sscanf(ob, "%u-%u", &from, &to);
            for (unsigned r = from; r <= to && r < roads->size(); ++r) {
                auto const &row = (*roads)[r]; if (!row.obstacles) continue;
                float const cx = row.center[0] / 65536.f, cz = row.center[2] / 65536.f;
                for (auto const &o : *row.obstacles) {
                    float const lat = (o.position.x - cx) * row.frame[0] + (o.position.z - cz) * row.frame[2];
                    float const fwd = (o.position.x - cx) * row.frame[6] + (o.position.z - cz) * row.frame[8];
                    if (std::getenv("ONFS_PROBE_AT")) { float ax=0,az=0; std::sscanf(std::getenv("ONFS_PROBE_AT"), "%f:%f", &ax, &az);
                        std::cout << "near row " << r << " d " << std::hypot(o.position.x-ax, o.position.z-az) << " radius " << o.radius << " type " << int(o.type) << " y " << o.position.y << '\n'; continue; }
                    if (std::abs(fwd) < 4) std::cout << "obstacle row " << r << " lateral " << lat << " radius " << o.radius << " type " << int(o.type) << '\n';
                }
            }
            return 0;
        }
        // ONFS_PROBE_START_ROW starts the run further along the road (e.g. just before a bridge).
        std::size_t startRow = 0;
        if (auto const *env = std::getenv("ONFS_PROBE_START_ROW")) startRow = std::stoul(env) % roads->size();
        bool const straight = std::getenv("ONFS_PROBE_STRAIGHT") != nullptr;
        int const throttleTicks = std::getenv("ONFS_PROBE_THROTTLE_TICKS") ? std::stoi(std::getenv("ONFS_PROBE_THROTTLE_TICKS")) : 640;
        auto const &start = roads->at(startRow);
        float const lateralStart = std::getenv("ONFS_PROBE_LATERAL") ? std::stof(std::getenv("ONFS_PROBE_LATERAL")) : 0.f;
        Physics::Vector3 const position{start.center[0] / 65536.0f + start.frame[0] * lateralStart,
                                        start.center[1] / 65536.0f + half.y + start.frame[1] * lateralStart,
                                        start.center[2] / 65536.0f + start.frame[2] * lateralStart};
        simulation.Reset(position, start.frame);
        std::array<OpenNFS::NFS4::WheelMarkTrail, 4> trails;
        std::array<glm::vec3, 4> dimensions;
        std::array<char const *, 4> const names{"High Front Left Wheel Part", "High Front Right Wheel Part",
                                               "High Rear Right Wheel Part", "High Rear Left Wheel Part"};
        for (unsigned wheel = 0; wheel < 4; ++wheel) {
            dimensions[wheel] = {.18f, .19f, .19f};
            for (auto const &mesh : car.metadata.meshes) {
                if (mesh.name.find(names[wheel]) == std::string::npos || mesh.m_vertices.empty()) continue;
                auto minimum = mesh.m_vertices.front(), maximum = minimum;
                for (auto const &vertex : mesh.m_vertices) { minimum = glm::min(minimum, vertex); maximum = glm::max(maximum, vertex); }
                dimensions[wheel] = (maximum - minimum) * .5f;
            }
        }
        std::vector<OpenNFS::NFS4::SkidMarks::BlockMarks> marks(track.trackBlocks.size());
        OpenNFS::NFS4::MusicRandom random;
        std::size_t emitted = 0, stored = 0;
        std::cout << "tick,x,y,z,vx,vy,vz,rpm,gear,row,surface,airborne,lateral,leftLimit,rightLimit,heightAboveRoad\n";
        float worstOutside = 0, worstBelow = 0;
        for (int tick = 0; tick < 1280; ++tick) {
            bool const turning = !straight && (skids || ps1) && tick >= 320 && tick < 640;
            // ONFS_PROBE_STEER=value:fromTick:toTick holds a steering input (-128..127) for a window.
            int steer = turning ? (ps1 ? 127 : 64) : 0;
            // ONFS_PROBE_FOLLOW=lane holds that lateral offset (m, negative = left) at full throttle.
            if (auto const *follow = std::getenv("ONFS_PROBE_FOLLOW")) {
                // Pure pursuit toward the chosen lane a speed-dependent distance ahead.
                float const lane = std::stof(follow);
                auto const &p = simulation.Position();
                auto const &v = simulation.State().motion.velocity;
                float const speed = std::sqrt(v.x * v.x + v.z * v.z);
                std::size_t const ahead = (simulation.Contact().row + 3 + static_cast<std::size_t>(speed / 5.f)) % roads->size();
                auto const &target = roads->at(ahead);
                float const tx = target.center[0] / 65536.0f + target.frame[0] * lane, tz = target.center[2] / 65536.0f + target.frame[2] * lane;
                float const hx = speed > 1 ? v.x / speed : start.frame[6], hz = speed > 1 ? v.z / speed : start.frame[8];
                float const dx = tx - p.x, dz = tz - p.z;
                float const cross = hx * dz - hz * dx, dot = hx * dx + hz * dz;
                float const angle = std::atan2(cross, dot);
                steer = static_cast<int>(std::clamp(-angle * 160.f, -127.f, 127.f));
            }
            if (auto const *env = std::getenv("ONFS_PROBE_STEER")) {
                int value = 0, from = 0, to = 0;
                if (std::sscanf(env, "%d:%d:%d", &value, &from, &to) == 3 && tick >= from && tick < to) steer = value;
            }
            int const throttleFrom = std::getenv("ONFS_PROBE_THROTTLE_FROM") ? std::atoi(std::getenv("ONFS_PROBE_THROTTLE_FROM")) : 0;
            // ONFS_PROBE_SHIFT=1: manual box, shift up 150 rpm short of the redline.
            static int requested = 2, lastShift = -100;
            if (std::getenv("ONFS_PROBE_SHIFT")) {
                auto const &pt = simulation.State().powertrain;
                if (tick - lastShift > 32 && pt.shiftTicks == 0 && pt.rpm > simulation.Parameters().powertrain.redlineRPM - 150 &&
                    requested < simulation.Parameters().powertrain.gearCount - 1 && pt.gear == requested) {
                    ++requested;
                    lastShift = tick;
                }
            }
            simulation.Tick({static_cast<std::uint8_t>(tick < throttleTicks && tick >= throttleFrom ? 255 : 0), static_cast<std::uint8_t>(tick >= throttleTicks ? 255 : 0), steer}, std::getenv("ONFS_PROBE_SHIFT") ? requested : 2,
                            turning);
            if (skids) {
                for (unsigned wheel = 0; wheel < 4; ++wheel) {
                    auto quad = Physics::SampleWheelMark(simulation, wheel, dimensions[wheel], trails[wheel]);
                    if (!quad) continue;
                    ++emitted;
                    auto const row = simulation.WheelContacts()[wheel].row;
                    for (std::size_t block = 0; block < track.trackBlocks.size(); ++block) {
                        auto const &source = track.trackBlocks[block];
                        if (row < source.virtualRoadStartIndex || row >= source.virtualRoadStartIndex + source.nVirtualRoadPositions) continue;
                        auto origin = source.position; origin.x = -origin.x;
                        stored += marks[block].Add(*quad, origin, random);
                        break;
                    }
                }
            }
            auto const &p = simulation.Position();
            auto const &s = simulation.State();
            if (!std::isfinite(p.x + p.y + p.z + s.motion.velocity.x + s.motion.velocity.y + s.motion.velocity.z))
                throw std::runtime_error("Non-finite simulation output");
            auto const &row = roads->at(simulation.Contact().row % roads->size());
            float const cx = row.center[0] / 65536.0f, cy = row.center[1] / 65536.0f, cz = row.center[2] / 65536.0f;
            float const lateral = (p.x - cx) * row.frame[0] + (p.y - cy) * row.frame[1] + (p.z - cz) * row.frame[2];
            float const height = (p.x - cx) * row.frame[3] + (p.y - cy) * row.frame[4] + (p.z - cz) * row.frame[5];
            worstOutside = std::max({worstOutside, lateral - row.rightLimit, -row.leftLimit - lateral});
            worstBelow = std::min(worstBelow, height);
            if ((tick % (std::getenv("ONFS_PROBE_EVERY") ? std::max(1, std::atoi(std::getenv("ONFS_PROBE_EVERY"))) : (straight ? 16 : 64))) == 0)
                std::cout << tick << ',' << p.x << ',' << p.y << ',' << p.z << ',' << s.motion.velocity.x << ',' << s.motion.velocity.y
                          << ',' << s.motion.velocity.z << ',' << s.powertrain.rpm << ',' << s.powertrain.gear << ','
                          << simulation.Contact().row << ',' << simulation.Contact().surface << ',' << simulation.Airborne() << ',' << lateral << ','
                          << row.leftLimit << ',' << row.rightLimit << ',' << height << ',' << simulation.Contact().polygon << ','
                          << simulation.Contact().onPolygon << ',' << simulation.Contact().outsideEdges << ',' << s.tires.rearSkid << ',' << s.powertrain.wheelspin << '\n';
        }
        std::cout << "max_outside_walls_m=" << worstOutside << " lowest_below_road_m=" << worstBelow << '\n';
        if (skids) {
            std::cout << "skids_emitted=" << emitted << " stored=" << stored << '\n';
            if (!stored) throw std::runtime_error("Driving produced no stored marks");
        }
    } catch (std::exception const &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
