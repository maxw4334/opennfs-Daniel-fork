#include "../../src/Menu/MenuCatalog.h"
#include "../../src/Loaders/CarLoader.h"
#include "../../src/Physics/NFS3/NFS3Simulation.h"
#include "../../src/Physics/NFS3/NFS3HighStakesRoads.h"
#include "../../src/Physics/NFS4/NFS4TrackAdapter.h"
#include "../../src/Physics/NFS4/NFS4PlayStationTrack.h"
#include "Scenarios.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <map>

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

        if (options.mode == "hs-roads" && track->Assets().ps1HighStakesRoad) {
            // The PlayStation High Stakes road: how it hangs together, and what lies across some of its rows.
            auto const &data = *track->Assets().ps1HighStakesRoad;
            auto const rows = NFS3::RoadsFromPS1HighStakes(data);
            std::size_t polygons = 0, empty = 0, ahead = 0, beside = 0, off = 0;
            std::map<int, std::size_t> surfaces;
            float length = 0;
            std::vector<std::size_t> gaps;
            for (std::size_t i = 0; i < rows.size(); ++i) {
                auto const &slice = data.slices[i];
                length += glm::distance(slice.centre, data.slices[(i + 1) % rows.size()].centre);
                polygons += rows[i].polygons.size();
                empty += rows[i].polygons.empty();
                bool open = false;
                for (int p = 0; p < int(rows[i].polygons.size()); ++p) {
                    NFS3::RoadContact c; c.row = i; c.polygon = p; c.onPolygon = true;
                    ++surfaces[rows[i].polygons[p].flags];
                    if (!NFS3::RoadNeighbour(c, 4, rows)) { ++ahead; open = true; }
                    beside += p && !NFS3::RoadNeighbour(c, 1, rows) && !NFS3::RoadNeighbour(c, 2, rows);
                }
                if (open) gaps.push_back(i);
                NFS3::RoadContact c; c.row = i;
                auto const at = slice.centre + slice.forward * .5f;
                c = NFS3::QueryRoad({at.x, at.y, at.z}, rows, c);
                off += !c.onPolygon || c.outsideEdges;
            }
            std::cout << "PS1 roads " << track->Assets().name << ": " << rows.size() << " rows, " << length << " m, " << polygons << " polygons, " << empty << " rows empty, centre line off the ground in "
                      << off << ", nothing ahead of " << ahead << ", nothing beside " << beside << "\n  surfaces:";
            for (auto const &[flags, count] : surfaces) std::cout << ' ' << std::hex << flags << std::dec << 'x' << count;
            std::cout << "\n  open rows (" << gaps.size() << "):";
            for (std::size_t k = 0; k < std::min<std::size_t>(gaps.size(), 30); ++k) std::cout << ' ' << gaps[k];
            std::cout << std::endl;
            {
                // The same road for High Stakes' physics.
                auto const scene = NFS4::RoadsFromPS1(data, rows);
                std::size_t walls = 0, ends = 0, lost = 0, lineOff = 0, lineBarred = 0, masked = 0;
                for (auto const &block : scene.blocks)
                    for (auto const &polygon : block.polygons) {
                        walls += polygon.wallEdges[1] + polygon.wallEdges[3];
                        ends += polygon.wallEdges[0] + polygon.wallEdges[2];
                    }
                for (std::size_t i = 0; i < scene.rows.size(); ++i) {
                    auto const &r = scene.rows[i];
                    auto const drives = [&](float x) {
                        NFS4::RoadContact c; c.row = unsigned(i);
                        if (!NFS4::QueryRoad(scene, {r.position.x + r.basis[0] * x + r.basis[6] * .5f, 0, r.position.z + r.basis[2] * x + r.basis[8] * .5f}, c)) return false;
                        auto const surface = scene.blocks[c.block].polygons[c.polygon].flags & 31;
                        return surface != 0 && surface != 14;
                    };
                    lost += !drives(0);
                    float const line = r.forwardRecoveryOffset;
                    lineOff += !drives(line);
                    lineBarred += line < 2 - r.leftWall || line > r.rightWall - 2;
                    masked += !NFS4::RoadLaneAvailable(r, NFS4::RoadLane(r, line));
                }
                std::cout << "\n  High Stakes scene: " << scene.blocks.size() << " blocks, " << walls << " side walls, " << ends << " across the road; no ground under the centre in " << lost
                          << " rows, under the racing line in " << lineOff << ", line at a wall " << lineBarred << ", in a closed lane " << masked << std::endl;
            }
            if (auto const *wanted = std::getenv("ONFS_ROWS")) {
                std::istringstream list(wanted);
                for (std::string item; std::getline(list, item, ',');) {
                    std::size_t const i = std::stoul(item) % rows.size();
                    auto const &slice = data.slices[i];
                    std::cout << "Row " << i << " limits " << -slice.leftLimit << ' ' << slice.rightLimit << " used " << -rows[i].leftLimit << ' ' << rows[i].rightLimit << " lanes " << slice.leftLanes << '+' << slice.rightLanes
                              << " step " << glm::distance(slice.centre, data.slices[(i + 1) % rows.size()].centre) << " quads";
                    for (auto const &quad : slice.quads) {
                        std::cout << " [" << std::hex << int(quad.surface) << std::dec;
                        for (auto const &corner : quad.corners) std::cout << ' ' << std::round(glm::dot(corner - slice.centre, slice.right) * 10) / 10 << '/' << std::round(glm::dot(corner - slice.centre, slice.forward) * 10) / 10;
                        std::cout << ']';
                    }
                    std::cout << std::endl;
                }
            }
            return true;
        }

        if (options.mode == "hs-roads") {
            // The road High Stakes tracks have for NFS III physics against the one High Stakes itself drives on.
            auto const &data = *track->Assets().nfs4Collision;
            auto const rows = NFS3::RoadsFromHighStakes(data);
            auto const scene = NFS4::RoadsFromTrack(data);
            if (std::getenv("ONFS_LANES")) {
                for (std::size_t i = 0; i < data.virtualRoad.size(); i += 10) {
                    auto const &v = data.virtualRoad[i];
                    auto const &r = scene.rows[i];
                    std::printf("lanes %zu walls %.1f %.1f, left %d x %.2f right %d x %.2f mask %x;", i, -v.leftWall, v.rightWall, r.leftLaneCount, r.leftLaneWidth, r.rightLaneCount, r.rightLaneWidth, r.laneMask);
                    for (float x = -v.leftWall; x <= v.rightWall; x += 1.f) {
                        auto const at = v.refPt + v.right * x + v.forward * .9f;
                        NFS3::RoadContact c; c.row = i;
                        c = NFS3::QueryRoad({at.x, at.y, at.z}, rows, c);
                        std::printf("%c", !c.onPolygon || c.outsideEdges ? '.' : "0123456789abcdef"[c.surface & 15]);
                    }
                    std::puts("");
                }
                return true;
            }
            std::size_t empty = 0, polygons = 0, fewest = 99, most = 0;
            for (auto const &row : rows) { empty += row.polygons.empty(); polygons += row.polygons.size(); fewest = std::min(fewest, row.polygons.size()); most = std::max(most, row.polygons.size()); }
            std::size_t asked = 0, both = 0, neither = 0, lost = 0, extra = 0, high = 0, surface = 0, sideways = 0, across = 0, along = 0, joints = 0;
            float worst = 0;
            NFS3::RoadContact last;
            for (std::size_t i = 0; i < rows.size(); ++i) {
                auto const &v = data.virtualRoad[i];
                last = {}; last.row = i;
                for (float x = -v.leftWall * 1.1f; x <= v.rightWall * 1.1f; x += .7f) {
                    auto const at = v.refPt + v.right * x + v.forward * .9f;
                    NFS4::RoadContact original; original.row = unsigned(i);
                    bool const was = NFS4::QueryRoad(scene, {at.x, at.y, at.z}, original);
                    last = NFS3::QueryRoad({at.x, at.y, at.z}, rows, last);
                    bool const now = last.onPolygon && !last.outsideEdges;
                    ++asked;
                    if (was && now) {
                        ++both;
                        auto const a = NFS4::ContactFrame(scene, original);
                        auto height = [&](auto const &basis, auto const &p) { return p.y - (basis[3] * (at.x - p.x) + basis[5] * (at.z - p.z)) / basis[4]; };
                        float const d = std::abs(height(a.basis, a.point) - height(last.frame, last.point));
                        worst = std::max(worst, d); high += d > .05f;
                        surface += (scene.blocks[original.block].polygons[original.polygon].flags & 15) != (last.surface & 15);
                    } else if (was) ++lost;
                    else if (now) ++extra;
                    else ++neither;
                }
                for (int p = 0; p < int(rows[i].polygons.size()); ++p) {
                    NFS3::RoadContact c; c.row = i; c.polygon = p; c.onPolygon = true;
                    joints += 2; sideways += !NFS3::RoadNeighbour(c, 1, rows); sideways += !NFS3::RoadNeighbour(c, 2, rows);
                    ++along; across += !NFS3::RoadNeighbour(c, 4, rows);
                }
            }
            std::cout << "Roads " << track->Assets().name << ": " << rows.size() << " rows, " << polygons << " polygons (" << fewest << " to " << most << " a row, " << empty << " rows empty), " << asked
                      << " points: " << both << " on both, " << neither << " on neither, " << lost << " lost, " << extra << " extra; height off " << high << " (worst " << worst << " m), surface off " << surface
                      << "; joints open " << sideways << "/" << joints << ", no polygon ahead " << across << "/" << along << std::endl;
            // Inside the road an edge with nothing beyond it is an invisible wall.
            std::map<std::string, std::vector<std::size_t>> walls;
            for (std::size_t i = 0; i < rows.size(); ++i)
                for (int p = 0; p < int(rows[i].polygons.size()); ++p)
                    for (int const edge : {1, 2, 4, 8}) {
                        if ((rows[i].polygons[p].flags & 0xf) == 0xe) continue;
                        NFS3::RoadContact c; c.row = i; c.polygon = p; c.onPolygon = true;
                        if (NFS3::RoadNeighbour(c, edge, rows)) continue;
                        auto const &v = rows[i].polygons[p].vertices;
                        glm::vec3 centre(0), middle(0);
                        for (auto const &corner : v) centre += glm::vec3(corner.x, corner.y, corner.z) * .25f;
                        // just past the edge: is there road all the same?
                        int const k = edge == 1 ? 1 : edge == 2 ? 3 : edge == 4 ? 0 : 2;
                        auto const &m = v[k], &n = v[(k + 1) % 4];
                        middle = glm::vec3(m.x + n.x, m.y + n.y, m.z + n.z) * .5f;
                        glm::vec3 const at = middle + (middle - centre) * .15f;
                        NFS4::RoadContact other; other.row = unsigned(i);
                        if (!NFS4::QueryRoad(scene, {at.x, at.y, at.z}, other)) continue;
                        auto const there = NFS4::ContactFrame(scene, other);
                        float const height = there.point.y - (there.basis[3] * (at.x - there.point.x) + there.basis[5] * (at.z - there.point.z)) / there.basis[4];
                        if (std::abs(height - at.y) < .3f) walls["edge " + std::to_string(edge)].push_back(i);
                    }
            for (auto const &[kind, list] : walls) {
                std::cout << "Invisible walls, " << kind << " (" << list.size() << "):";
                for (std::size_t k = 0; k < std::min<std::size_t>(list.size(), 40); ++k) std::cout << ' ' << list[k];
                std::cout << std::endl;
            }
            if (auto const *wanted = std::getenv("ONFS_ROWS")) { // what lies across the road there
                std::istringstream list(wanted);
                for (std::string item; std::getline(list, item, ',');) {
                    std::size_t const i = std::stoul(item) % rows.size();
                    auto const &v = data.virtualRoad[i];
                    std::cout << "Row " << i << " walls " << v.leftWall << ' ' << v.rightWall << " type " << std::hex << int(rows[i].wallFlags) << std::dec << " roof " << rows[i].ceilingHeight.value_or(-1) << " slope " << v.forward.y << ' ' << v.normal.y << " surface:";
                    for (float x = -v.leftWall - 1; x <= v.rightWall + 1; x += 1.f) {
                        auto const at = v.refPt + v.right * x + v.forward * .9f;
                        NFS3::RoadContact c; c.row = i;
                        c = NFS3::QueryRoad({at.x, at.y, at.z}, rows, c);
                        if (!c.onPolygon || c.outsideEdges) std::cout << " ."; else {
                            auto const &p = rows[c.row].polygons[c.polygon].vertices[0];
                            std::cout << ' ' << std::hex << int(rows[c.row].polygons[c.polygon].flags) << std::dec << '/' << std::round((p.y - (c.frame[3] * (at.x - p.x) + c.frame[5] * (at.z - p.z)) / c.frame[4] - at.y) * 10) / 10;
                        }
                    }
                    std::cout << " objects:";
                    for (auto const &o : *rows[i].obstacles) {
                        glm::vec3 const d = glm::vec3(o.position.x, o.position.y, o.position.z) - v.refPt;
                        if (std::abs(glm::dot(d, v.forward)) < 12) std::cout << " [across " << glm::dot(d, v.right) << " along " << glm::dot(d, v.forward) << " up " << d.y << " r " << o.radius << " type " << int(o.type) << ']';
                    }
                    std::cout << std::endl;
                }
            }
            // Drivable ground beyond the limits the car is held to: a shortcut nobody gets into.
            {
                std::map<std::size_t, std::string> held;
                std::size_t outside = 0, kept = 0;
                for (std::size_t i = 0; i < rows.size(); ++i)
                    for (std::size_t p = 0; p < rows[i].polygons.size(); ++p) {
                        auto const &polygon = rows[i].polygons[p];
                        if ((polygon.flags & 15) == 0 || (polygon.flags & 15) == 14 || polygon.frame[4] == 0) continue;
                        NFS3::Vector3 middle{};
                        for (auto const &v : polygon.vertices) { middle.x += v.x * .25f; middle.y += v.y * .25f; middle.z += v.z * .25f; }
                        auto moved = middle;
                        NFS3::ConstrainRoadBounds(moved, {1, 0, 0, 0, 1, 0, 0, 0, 1}, {.1f, .1f, .1f}, rows[i]);
                        float const push = std::hypot(moved.x - middle.x, moved.z - middle.z);
                        outside += push > .5f;
                        if (push > 2.f) { ++kept; held[i] = std::to_string(int(push)); }
                    }
                std::cout << "  ground beyond the limits: " << outside << " polygons, " << kept << " by over 2 m; rows";
                std::size_t from = ~0u, last = ~0u;
                for (auto const &[row, push] : held) { if (from == ~0u) from = row; else if (row > last + 2) { std::cout << ' ' << from << '-' << last; from = row; } last = row; }
                if (from != ~0u) std::cout << ' ' << from << '-' << last;
                std::cout << std::endl;
            }
            // Drive over every joint: from one polygon onto whatever High Stakes finds a little past each of its edges.
            {
                std::size_t tried = 0, stopped = 0, shoved = 0;
                std::map<std::size_t, char> bad;
                for (std::size_t i = 0; i < rows.size(); ++i)
                    for (int p = 0; p < int(rows[i].polygons.size()); ++p) {
                        auto const &v = rows[i].polygons[p].vertices;
                        auto const surface = rows[i].polygons[p].flags & 15;
                        if (surface == 0 || surface == 14) continue;
                        glm::vec3 centre(0);
                        for (auto const &c : v) centre += glm::vec3(c.x, c.y, c.z) * .25f;
                        NFS4::RoadContact from; from.row = unsigned(i);
                        if (!NFS4::QueryRoad(scene, {centre.x, centre.y, centre.z}, from)) continue;
                        for (int k = 0; k < 4; ++k) {
                            glm::vec3 const middle = (glm::vec3(v[k].x, v[k].y, v[k].z) + glm::vec3(v[(k + 1) % 4].x, v[(k + 1) % 4].y, v[(k + 1) % 4].z)) * .5f;
                            if (glm::length(middle - centre) < .05f) continue;
                            glm::vec3 const at = middle + glm::normalize(middle - centre) * .4f;
                            auto there = from;
                            if (!NFS4::QueryRoad(scene, {at.x, at.y, at.z}, there) || there.outsideSide) continue;
                            auto const kind = scene.blocks[there.block].polygons[there.polygon].flags & 31;
                            if (kind == 0 || kind == 14) continue;
                            auto const frame = NFS4::ContactFrame(scene, there);
                            float const height = frame.point.y - (frame.basis[3] * (at.x - frame.point.x) + frame.basis[5] * (at.z - frame.point.z)) / frame.basis[4];
                            if (std::abs(height - at.y) > .5f) continue;
                            ++tried;
                            NFS3::RoadContact own; own.row = i; own.polygon = p; own.onPolygon = true;
                            auto const now = NFS3::QueryRoad({at.x, at.y, at.z}, rows, own);
                            if (NFS3::IsRoadObstacle(now, at.y + .3f, false, rows)) {
                                ++stopped; bad[i] = 'x';
                                if (std::getenv("ONFS_ROWS")) std::cout << "stopped: row " << i << " polygon " << p << " edge " << k << " ours row " << now.row << " polygon " << now.polygon << " on " << now.onPolygon << " outside " << now.outsideEdges << " surface " << now.surface
                                    << " at " << at.x << ' ' << at.z  << " row centre off " << glm::length(at - data.virtualRoad[i].refPt) << "; theirs block " << there.block << " (rows from " << there.block * 8 << ") height " << height - at.y << " surface " << int(kind) << std::endl;
                                continue;
                            }
                            NFS3::Vector3 moved{at.x, at.y, at.z};
                            NFS3::KeepOnTrack(moved, {1, 0, 0, 0, 1, 0, 0, 0, 1}, {.1f, .1f, .1f}, now, rows);
                            if (std::hypot(moved.x - at.x, moved.z - at.z) > .3f) { ++shoved; bad.emplace(i, 's'); }
                        }
                    }
                std::cout << "  joints driven: " << tried << ", stopped " << stopped << ", shoved back " << shoved << "; rows";
                for (auto const &[row, kind] : bad) std::cout << ' ' << row << kind;
                std::cout << std::endl;
            }
            std::map<int, int> kinds;
            for (auto const &block : scene.blocks) for (auto const &p : block.polygons) ++kinds[p.flags];
            std::cout << "  flags"; for (auto [k, n] : kinds) std::cout << ' ' << std::hex << k << std::dec << 'x' << n; std::cout << std::endl;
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
        if (options.mode == "edges") {
            ReportEdges(track, options.carName.c_str());
            return true;
        }
        if (options.mode == "shortcuts") {
            ReportShortcuts(track, options.carName.c_str());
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
