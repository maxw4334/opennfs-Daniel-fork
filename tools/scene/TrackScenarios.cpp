#include "../../src/Menu/MenuCatalog.h"
#include "../../src/Loaders/CarLoader.h"
#include "../../src/Physics/NFS3/NFS3Simulation.h"
#include "Scenarios.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <set>

namespace OpenNFS::Tools {
    bool RunTrackScenario(SceneContext const &context, std::shared_ptr<Track> const &track) {
        auto const &options = context.options;
        auto const &window = context.window;
        auto const &logger = context.logger;
        auto const version = options.version, carVersion = options.carVersion;

        if (!options.mode.empty() && options.mode == "props") {
            PhysicsManager physics(track);
            unsigned solid{}, dynamic{};
            std::vector<std::pair<Entity *, btVector3>> solidPositions;
            for (auto const &block : track->perTrackblockEntities)
                for (auto const &entity : block) {
                    if (!entity->Collidable() || entity->Type() == LibOpenNFS::EntityType::ROAD)
                        continue;
                    if (!entity->RigidBody()->isInWorld())
                        throw std::runtime_error("Collidable prop missing from physics world");
                    if (entity->Dynamic())
                        ++dynamic;
                    else {
                        ++solid;
                        if (entity->RigidBody()->getInvMass() != 0)
                            throw std::runtime_error("Solid prop has mass");
                        solidPositions.emplace_back(entity.get(), entity->RigidBody()->getWorldTransform().getOrigin());
                    }
                }
            if (!solid || !dynamic)
                throw std::runtime_error("Probe track needs both solid and knockable props");
            ValidateTrackEffects(*track, physics);
            for (auto const &[entity, position] : solidPositions)
                if (entity->RigidBody()->getWorldTransform().getOrigin() != position)
                    throw std::runtime_error("Solid prop moved during contact simulation");
            std::cout << "Registered " << solid << " solid and " << dynamic << " knockable props\n";
            return true;
        }

        if (options.mode == "mesh-dump") {
            // For looking at a track's geometry outside the game: road rows, collision rows and every drawn triangle.
            std::ofstream out(options.output);
            PhysicsManager physics(track);
            Config::get().race.physicsModel = PhysicsModel::NFS3_PC;
            auto car = CarLoader::LoadCar(carVersion, options.carName);
            car->physicsModel = PhysicsModel::NFS3_PC;
            physics.RegisterVehicle(car);
            for (std::size_t i = 0; i < track->Assets().virtualRoad.size(); ++i) {
                auto const &r = track->Assets().virtualRoad[i];
                out << "R " << r.position.x << ' ' << r.position.y << ' ' << r.position.z << ' ' << r.right.x << ' ' << r.right.y << ' ' << r.right.z << ' '
                    << r.forward.x << ' ' << r.forward.y << ' ' << r.forward.z << ' ' << glm::length(r.leftWall) << ' ' << glm::length(r.rightWall) << ' ' << r.unknown << '\n';
            }
            if (auto const *simulation = car->GetNFS3Simulation())
                for (auto const &row : simulation->Roads()) {
                    out << "C " << -row.center[0] / 65536.f << ' ' << row.center[1] / 65536.f << ' ' << row.center[2] / 65536.f << ' ' << row.leftLimit << ' ' << row.rightLimit << ' '
                        << row.polygons.size() << ' ' << row.ceilingHeight.value_or(0) << ' ' << int(row.wallFlags) << '\n';
                    if (row.obstacles && (&row == simulation->Roads().data() || (&row)[-1].obstacles != row.obstacles))
                        for (auto const &post : *row.obstacles)
                            out << "S " << -post.position.x << ' ' << post.position.y << ' ' << post.position.z << ' ' << post.radius << ' ' << (&row - simulation->Roads().data()) << '\n';
                    for (auto const &polygon : row.polygons) {
                        out << "P";
                        for (auto const &v : polygon.vertices) out << ' ' << -v.x << ' ' << v.y << ' ' << v.z;
                        out << ' ' << int(polygon.flags) << ' ' << (&row - simulation->Roads().data()) << '\n';
                    }
                }
            if (std::getenv("ONFS_DUMP_TEXTURES"))
                for (auto const &[id, texture] : track->Assets().trackTextureAssets) {
                    std::ofstream image(options.output + "-tex" + std::to_string(id) + ".pam", std::ios::binary);
                    image << "P7\nWIDTH " << texture.width << "\nHEIGHT " << texture.height << "\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n";
                    image.write(reinterpret_cast<char const *>(texture.data.data()), std::streamsize(texture.data.size()));
                }
            for (auto const &block : track->Assets().trackBlocks) {
                out << "B " << block.id << ' ' << block.virtualRoadStartIndex << ' ' << block.nVirtualRoadPositions << " n";
                for (auto n : block.neighbourIds) out << ' ' << n;
                out << '\n';
                auto dump = [&](char kind, auto const &entity) {
                    auto const &g = entity.geometry;
                    for (std::size_t i = 0; i + 2 < g.m_vertices.size(); i += 3) {
                        out << kind;
                        for (int k = 0; k < 3; ++k) { auto const v = g.m_vertices[i + k] + (kind == 'T' ? glm::vec3(0) : g.position); out << ' ' << v.x << ' ' << v.y << ' ' << v.z; }
                        out << ' ' << (i < g.m_textureIndices.size() ? g.m_textureIndices[i] : 0) << ' ' << block.id << '\n';
                    }
                };
                for (auto const &entity : block.track) dump('T', entity);
                for (auto const &entity : block.objects) dump('O', entity);
            }
            for (auto const &entity : track->Assets().globalObjects) { // what a loader added or placed for the whole track
                auto const &g = entity.geometry;
                for (std::size_t i = 0; i + 2 < g.m_vertices.size(); i += 3) {
                    out << 'G';
                    for (int k = 0; k < 3; ++k) { auto const v = g.m_vertices[i + k] + g.position; out << ' ' << v.x << ' ' << v.y << ' ' << v.z; }
                    out << ' ' << (i < g.m_textureIndices.size() ? g.m_textureIndices[i] : 0) << ' ' << entity.entityID << '\n';
                }
            }
            return true;
        }
        if (!options.mode.empty() && options.mode == "finish-session") {
            ValidateRaceFinish(window, logger, track, carVersion, options.carName.c_str(), options.output.c_str());
            return true;
        }
        if (!options.mode.empty() && options.mode == "skid-cache") {
            ValidateSkidCache(version == NFSVersion::NFS_4
                                  ? std::filesystem::path(track->Assets().basePath).parent_path().parent_path() / "gameart/sfx.fsh"
                                  : std::filesystem::path(RESOURCE_PATH) / "NFS_3/gamedata/render/pc/sfx.fsh",
                              version == NFSVersion::NFS_4);
            return true;
        }
        if (!options.mode.empty() && (options.mode == "fallback-ai" || options.mode == "fallback-ai3")) {
            ValidateFallbackAI(track,
                               options.explicitCarVersion       ? carVersion
                               : options.mode == "fallback-ai3" ? NFSVersion::NFS_3
                                                                : NFSVersion::NFS_4,
                               options.carName.c_str());
            return true;
        }
        if (version == NFSVersion::NFS_3_PS1)
            std::cout << "Track selector label: " << TrackMenuValue(version, options.trackName.c_str(), "name", options.trackName.c_str())
                      << '\n';
        unsigned textureClips = 0;
        auto reportTextures = [&](auto const &objects, unsigned block) {
            for (auto const &object : objects)
                for (auto const &clip : object.geometry.textureAnimations) {
                    if (textureClips++ < 12)
                        std::cout << "Texture animation block=" << block << " frames=" << clip.frames.size()
                                  << " first=" << clip.frames.front().texture << " seconds=" << clip.frameSeconds << '\n';
                }
        };
        for (auto const &block : track->Assets().trackBlocks) {
            reportTextures(block.track, block.id);
            reportTextures(block.objects, block.id);
        }
        reportTextures(track->Assets().globalObjects, 9999);
        std::cout << "Texture clips=" << textureClips << '\n';
        if (options.mode == "jumps") {
            ReportJumps(track, options.carName.c_str());
            return true;
        }
        if (options.mode == "resets") {
            ReportResets(track, options.carName.c_str());
            return true;
        }
        if (options.mode == "pillars") {
            ReportPillars(track, options.carName.c_str());
            return true;
        }
        if (options.mode == "climbs") {
            ReportClimbs(track, options.carName.c_str());
            return true;
        }
        if (options.mode == "chase-camera") {
            ReportChaseCamera(track, options.carName.c_str());
            return true;
        }
        if (options.mode == "roadblocks") {
            ValidateRoadblocks(track, options.carName.c_str());
            return true;
        }
        if (options.mode == "flat-tyres") {
            ReportFlatTyres(track, options.carName.c_str());
            return true;
        }
        if (options.mode == "police-pace") {
            ReportPolicePace(track, options.carName.c_str());
            return true;
        }
        if (options.mode == "police-pit") {
            ReportPolicePit(track, options.carName.c_str());
            return true;
        }
        if (options.mode == "police-turn") {
            ValidatePoliceTurns(track, options.carName.c_str());
            return true;
        }
        if (!options.mode.empty() && options.mode == "ai") {
            ValidateAIProgress(track, options.carName.c_str());
            return true;
        }

        return false;
    }
} // namespace OpenNFS::Tools
