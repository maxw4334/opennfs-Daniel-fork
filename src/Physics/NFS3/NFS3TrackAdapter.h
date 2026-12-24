#pragma once

#include "NFS3RoadGeometry.h"
#include <NFS3/CollisionData.h>
#include <bit>
#include <unordered_map>

namespace OpenNFS::NFS3 {
    inline std::vector<RoadRow> RoadsFromTrack(LibOpenNFS::NFS3::CollisionData const &data) {
        std::vector<RoadRow> rows(data.virtualRoad.size());
        for (std::size_t i = 0; i < rows.size(); ++i) {
            auto const &source = data.virtualRoad[i];
            auto &row = rows[i];
            row.center = {source.refPt.x, source.refPt.y, source.refPt.z};
            row.wallFlags = static_cast<std::uint8_t>(source.unknown >> 16);
            row.leftLimit = source.leftWall / 65536.0f;
            row.rightLimit = source.rightWall / 65536.0f;
            if (i < data.ceilingHeights.size())
                row.ceilingHeight = data.ceilingHeights[i];
            for (unsigned axis = 0; axis < 3; ++axis) {
                row.frame[axis] = source.right[axis] / 128.0f;
                row.frame[3 + axis] = source.normal[axis] / 128.0f;
                row.frame[6 + axis] = source.forward[axis] / 128.0f;
            }
        }
        std::unordered_map<std::uint16_t, std::shared_ptr<bool>> brokenObjects;
        for (auto const &block : data.blocks) {
            auto obstacles = std::make_shared<std::vector<TrackObstacle>>();
            for (auto const &object : block.objectReferences) {
                int radius = std::bit_cast<std::int16_t>(object.unknown1);
                auto const type = static_cast<std::uint8_t>(object.unknown3);
                if ((type & 15) == 1)
                    radius >>= 1;
                if ((type & 15) == 2)
                    radius = std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(radius * 2));
                auto &broken = brokenObjects[object.globalno];
                if (!broken)
                    broken = std::make_shared<bool>(false);
                obstacles->push_back(
                    {{object.pt.x / 65536.0f, object.pt.y / 65536.0f, object.pt.z / 65536.0f}, radius / 256.0f, type, broken});
            }
            for (std::size_t index = 0; index < block.positions.size(); ++index) {
                auto &row = rows.at(block.firstPosition + index);
                row.obstacles = obstacles;
                auto const &position = block.positions[index];
                row.extraNeighbours = {position.extraNeighbor1, position.extraNeighbor2};
                for (unsigned j = 0; j < position.nPolygons; ++j) {
                    auto const polygonIndex = position.polygon + j;
                    auto const &polygon = block.polygons[4].at(polygonIndex);
                    auto const &metadata = block.polygonRoad.at(polygonIndex);
                    auto const &raw = block.roadFrames.at(metadata.vroadEntry);
                    RoadPolygon road;
                    road.flags = metadata.flags;
                    constexpr unsigned collisionOrder[4]{1, 0, 3, 2}; // 0x0041e6a0
                    for (unsigned v = 0; v < 4; ++v) {
                        auto const &source = block.vertices.at(polygon.vertex[collisionOrder[v]]);
                        road.vertices[v] = {source.x, source.y, source.z};
                    }
                    // Disk member names predate recovery of 0x00420230. The
                    // original consumes the six signed words in stored order.
                    auto fixed = [](std::uint16_t v) { return static_cast<std::int32_t>(std::bit_cast<std::int16_t>(v)) * 2; };
                    FixedVector3 const normal{fixed(raw.xNorm), fixed(raw.zNorm), fixed(raw.yNorm)};
                    FixedVector3 const forward{fixed(raw.xForw), fixed(raw.zForw), fixed(raw.yForw)};
                    FixedVector3 const right{FixedMultiply(normal[1], forward[2]) - FixedMultiply(normal[2], forward[1]),
                                             FixedMultiply(normal[2], forward[0]) - FixedMultiply(normal[0], forward[2]),
                                             FixedMultiply(normal[0], forward[1]) - FixedMultiply(normal[1], forward[0])};
                    for (unsigned axis = 0; axis < 3; ++axis) {
                        road.frame[axis] = right[axis] / 65536.0f;
                        road.frame[3 + axis] = normal[axis] / 65536.0f;
                        road.frame[6 + axis] = forward[axis] / 65536.0f;
                    }
                    row.polygons.push_back(road);
                }
            }
        }
        return rows;
    }
} // namespace OpenNFS::NFS3

#include <Entities/TrackVRoad.h>
#include <Entities/TrackBlock.h>
#include <unordered_map>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <glm/geometric.hpp>

namespace OpenNFS::NFS3 {
    // Builds NFS3 physics road rows from a PS1 track's COL virtual road (XBID 15), which
    // holds the same per-row reference point, basis and wall limits as the PC COL file but
    // no per-polygon road mesh. Each row gets one surface quad spanning its walls to the
    // next row's, following the road's banking; walls are always active, as in the PS1 game.
    inline Vector3 FromFixedVector(FixedVector3 const &v) { return {v[0] / 65536.0f, v[1] / 65536.0f, v[2] / 65536.0f}; }

    // How far the drawn, drivable track surface extends either side of each virtual-road row.
    // PS1 wall offsets can sit well inside the visible road (Hometown's town square: 11 m vs
    // a 30 m plaza), leaving invisible walls. Sample the rendered track mesh outward from the
    // row: flat, upward-facing surface near road height counts; facades and drops end it.
    inline std::vector<std::array<float, 2>> DrivableExtents(std::vector<LibOpenNFS::TrackVRoad> const &road,
                                                             std::vector<LibOpenNFS::TrackBlock> const &blocks, float heightOffset,
                                                             float heightTolerance = 1.5f) {
        struct Tri { glm::vec3 a, b, c; };
        std::vector<Tri> tris;
        for (auto const &block : blocks)
            for (auto const &entity : block.track) {
                auto const &g = entity.geometry;
                auto const &v = g.m_vertices;
                auto add = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c) {
                    glm::vec3 n = glm::cross(b - a, c - a);
                    float const l = glm::length(n);
                    if (l < 1e-6f || std::abs(n.y / l) < .8f) return; // walls, facades, steep banks
                    tris.push_back({a, b, c});
                };
                // Track geometry is stored de-indexed (one vertex per triangle corner); its index
                // list keeps the original per-block numbering, so read vertices in triples then.
                if (!g.m_vertexIndices.empty() && g.m_vertexIndices.size() != v.size()) {
                    for (std::size_t i = 0; i + 2 < g.m_vertexIndices.size(); i += 3)
                        if (g.m_vertexIndices[i + 2] < v.size())
                            add(v[g.m_vertexIndices[i]], v[g.m_vertexIndices[i + 1]], v[g.m_vertexIndices[i + 2]]);
                } else {
                    for (std::size_t i = 0; i + 2 < v.size(); i += 3) add(v[i], v[i + 1], v[i + 2]);
                }
            }
        constexpr float kCell = 8.f;
        auto key = [](int x, int z) { return (static_cast<long long>(x) << 32) ^ static_cast<unsigned>(z); };
        std::unordered_map<long long, std::vector<std::uint32_t>> grid;
        for (std::uint32_t t = 0; t < tris.size(); ++t) {
            auto const &tri = tris[t];
            int const x0 = int(std::floor(std::min({tri.a.x, tri.b.x, tri.c.x}) / kCell)), x1 = int(std::floor(std::max({tri.a.x, tri.b.x, tri.c.x}) / kCell));
            int const z0 = int(std::floor(std::min({tri.a.z, tri.b.z, tri.c.z}) / kCell)), z1 = int(std::floor(std::max({tri.a.z, tri.b.z, tri.c.z}) / kCell));
            if ((x1 - x0) > 16 || (z1 - z0) > 16) continue;
            for (int x = x0; x <= x1; ++x)
                for (int z = z0; z <= z1; ++z) grid[key(x, z)].push_back(t);
        }
        // Height of the drawn surface at p (xz), nearest to the expected height.
        auto surfaceHeight = [&](glm::vec3 p) -> std::optional<float> {
            auto const it = grid.find(key(int(std::floor(p.x / kCell)), int(std::floor(p.z / kCell))));
            if (it == grid.end()) return std::nullopt;
            std::optional<float> best;
            for (auto t : it->second) {
                auto const &tri = tris[t];
                float const d = (tri.b.z - tri.c.z) * (tri.a.x - tri.c.x) + (tri.c.x - tri.b.x) * (tri.a.z - tri.c.z);
                if (std::abs(d) < 1e-6f) continue;
                float const w0 = ((tri.b.z - tri.c.z) * (p.x - tri.c.x) + (tri.c.x - tri.b.x) * (p.z - tri.c.z)) / d;
                float const w1 = ((tri.c.z - tri.a.z) * (p.x - tri.c.x) + (tri.a.x - tri.c.x) * (p.z - tri.c.z)) / d;
                float const w2 = 1 - w0 - w1;
                if (w0 < -1e-3f || w1 < -1e-3f || w2 < -1e-3f) continue;
                float const h = w0 * tri.a.y + w1 * tri.b.y + w2 * tri.c.y;
                if (!best || std::abs(h - p.y) < std::abs(*best - p.y)) best = h;
            }
            return best;
        };
        constexpr float kStep = .5f, kMax = 60.f, kMaxGap = 1.f;
        std::vector<std::array<float, 2>> extents(road.size(), {0.f, 0.f});
        for (std::size_t i = 0; i < road.size(); ++i) {
            glm::vec3 const center = road[i].position - glm::vec3(0, heightOffset, 0);
            float const rl = glm::length(road[i].right);
            if (rl < 1e-4f) continue;
            glm::vec3 const right = road[i].right / rl;
            for (int side = 0; side < 2; ++side) {
                float const sign = side == 0 ? -1.f : 1.f; // 0 = left, 1 = right
                float reach = 0, gap = 0;
                for (float s = kStep; s <= kMax; s += kStep) {
                    glm::vec3 const p = center + right * (sign * s);
                    auto const h = surfaceHeight(p);
                    if (h && std::abs(*h - p.y) < heightTolerance) {
                        reach = s;
                        gap = 0;
                    } else if ((gap += kStep) > kMaxGap) {
                        break;
                    }
                }
                extents[i][side] = reach;
            }
        }
        // Per-row samples are noisy (kerbs, seams, props); a 5-row median keeps one odd row from
        // reading as a sudden wall step for the taper below.
        auto raw = extents;
        for (std::size_t i = 0; i < raw.size(); ++i)
            for (int side = 0; side < 2; ++side) {
                std::array<float, 5> window{};
                for (int d = -2; d <= 2; ++d) window[d + 2] = raw[(i + raw.size() + d) % raw.size()][side];
                std::nth_element(window.begin(), window.begin() + 2, window.end());
                extents[i][side] = window[2];
            }
        return extents;
    }

    // Height of a roof above each row (covered bridges, tunnels), from roughly horizontal track and
    // object geometry 2.5..12 m above the road. PC NFS3 stores these as simhts.dat ceilings so a car
    // cresting into a covered bridge is stopped by the roof; PS1 has no such file.
    inline std::vector<std::optional<float>> RoofHeights(std::vector<LibOpenNFS::TrackVRoad> const &road,
                                                         std::vector<LibOpenNFS::TrackBlock> const &blocks, float heightOffset) {
        struct Tri { glm::vec3 a, b, c; };
        std::vector<Tri> tris;
        auto collect = [&](LibOpenNFS::TrackEntity const &entity) {
            auto const &g = entity.geometry;
            auto const &v = g.m_vertices;
            glm::vec3 const offset = g.position; // object meshes are local to their placement
            for (std::size_t i = 0; i + 2 < v.size(); i += 3) {
                glm::vec3 const a = v[i] + offset, b = v[i + 1] + offset, c = v[i + 2] + offset;
                glm::vec3 const n = glm::cross(b - a, c - a);
                float const l = glm::length(n);
                if (l > 1e-6f && std::abs(n.y / l) > .5f) tris.push_back({a, b, c});
            }
        };
        for (auto const &block : blocks) {
            for (auto const &entity : block.track) collect(entity);
            for (auto const &entity : block.objects) collect(entity);
        }
        constexpr float kCell = 8.f;
        auto key = [](int x, int z) { return (static_cast<long long>(x) << 32) ^ static_cast<unsigned>(z); };
        std::unordered_map<long long, std::vector<std::uint32_t>> grid;
        for (std::uint32_t t = 0; t < tris.size(); ++t) {
            auto const &tri = tris[t];
            int const x0 = int(std::floor(std::min({tri.a.x, tri.b.x, tri.c.x}) / kCell)), x1 = int(std::floor(std::max({tri.a.x, tri.b.x, tri.c.x}) / kCell));
            int const z0 = int(std::floor(std::min({tri.a.z, tri.b.z, tri.c.z}) / kCell)), z1 = int(std::floor(std::max({tri.a.z, tri.b.z, tri.c.z}) / kCell));
            if ((x1 - x0) > 16 || (z1 - z0) > 16) continue;
            for (int x = x0; x <= x1; ++x)
                for (int z = z0; z <= z1; ++z) grid[key(x, z)].push_back(t);
        }
        std::vector<std::optional<float>> roofs(road.size());
        for (std::size_t i = 0; i < road.size(); ++i) {
            glm::vec3 const center = road[i].position - glm::vec3(0, heightOffset, 0);
            float const rl = glm::length(road[i].right);
            glm::vec3 const right = rl > 1e-4f ? road[i].right / rl : glm::vec3(1, 0, 0);
            std::optional<float> lowest;
            int hits = 0;
            for (float lateral : {-2.f, 0.f, 2.f}) {
                glm::vec3 const p = center + right * lateral;
                auto const it = grid.find(key(int(std::floor(p.x / kCell)), int(std::floor(p.z / kCell))));
                if (it == grid.end()) continue;
                std::optional<float> here;
                for (auto t : it->second) {
                    auto const &tri = tris[t];
                    float const d = (tri.b.z - tri.c.z) * (tri.a.x - tri.c.x) + (tri.c.x - tri.b.x) * (tri.a.z - tri.c.z);
                    if (std::abs(d) < 1e-6f) continue;
                    float const w0 = ((tri.b.z - tri.c.z) * (p.x - tri.c.x) + (tri.c.x - tri.b.x) * (p.z - tri.c.z)) / d;
                    float const w1 = ((tri.c.z - tri.a.z) * (p.x - tri.c.x) + (tri.a.x - tri.c.x) * (p.z - tri.c.z)) / d;
                    float const w2 = 1 - w0 - w1;
                    if (w0 < -1e-3f || w1 < -1e-3f || w2 < -1e-3f) continue;
                    float const above = w0 * tri.a.y + w1 * tri.b.y + w2 * tri.c.y - p.y;
                    if (above > 2.5f && above < 12.f && (!here || above < *here)) here = above;
                }
                if (here) {
                    ++hits;
                    lowest = lowest ? std::min(*lowest, *here) : *here;
                }
            }
            if (hits >= 2) roofs[i] = lowest; // a single hit is usually a sign or wire, not a roof
        }
        return roofs;
    }

    inline std::vector<RoadRow> RoadsFromVirtualRoad(std::vector<LibOpenNFS::TrackVRoad> const &road, float heightOffset,
                                                     std::vector<LibOpenNFS::TrackBlock> const *blocks = nullptr, float heightTolerance = 1.5f) {
        std::vector<RoadRow> rows(road.size());
        if (rows.empty()) return rows;
        // OpenNFS stores the road reflected on X (and the PS1 loader lifts it by heightOffset).
        auto original = [](glm::vec3 v) { return Vector3{-v.x, v.y, v.z}; };
        std::vector<Vector3> left(rows.size()), right(rows.size());
        auto const extents = blocks ? DrivableExtents(road, *blocks, heightOffset, heightTolerance) : std::vector<std::array<float, 2>>{};

        for (std::size_t i = 0; i < rows.size(); ++i) {
            auto const &source = road[i];
            auto &row = rows[i];
            Vector3 const center = original(source.position - glm::vec3(0, heightOffset, 0));
            // PS1 basis vectors are signed bytes (|v| ~ 0.98); the physics expects unit vectors.
            auto unitOf = [](Vector3 v) {
                float const l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
                return l > 0 ? Vector3{v.x / l, v.y / l, v.z / l} : v;
            };
            Vector3 const r = unitOf(original(source.right)), n = unitOf(original(source.normal)), f = unitOf(original(source.forward));
            row.center = ToFixed(center);
            row.frame = {r.x, r.y, r.z, n.x, n.y, n.z, f.x, f.y, f.z};
            row.leftLimit = glm::length(source.leftWall);
            row.rightLimit = glm::length(source.rightWall);
            if (!extents.empty()) {
                // Never narrower than the PS1 wall data; widen to the drawn surface (minus a kerb margin).
                row.leftLimit = std::max(row.leftLimit, extents[i][0] - .3f);
                row.rightLimit = std::max(row.rightLimit, extents[i][1] - .3f);
            }
            row.wallFlags = 0x44; // walls on both sides, as most PC NFS3 rows; covered rows become 0x22 below
            float const rightLength = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z);
            Vector3 const unit = rightLength > 0 ? Vector3{r.x / rightLength, r.y / rightLength, r.z / rightLength} : Vector3{1, 0, 0};
            left[i] = {center.x - unit.x * row.leftLimit, center.y - unit.y * row.leftLimit, center.z - unit.z * row.leftLimit};
            right[i] = {center.x + unit.x * row.rightLimit, center.y + unit.y * row.rightLimit, center.z + unit.z * row.rightLimit};
        }
        // PS1 walls can step inward by ~10 m in one row (e.g. Hometown's covered bridge), which
        // a fast car meets mid-air. PC NFS3 tapers the same spot over several rows; do likewise,
        // closing walls no faster than kTaper metres per row ahead of a narrowing.
        if (blocks) {
            // Covered rows get a ceiling (wall type 2 makes HasRoadCeiling apply it). Detected roofs are
            // the pitched roof's peak; cap at 5.5 m like PC NFS3's bridge ceilings (5.25 m), and close the
            // portal rows (4 before, 1 after) to ~4 m (Hometown's bridges are signed 11'8") so a car cresting
            // the approach is held under the entrance instead of flying over or through the structure.
            auto const roofs = RoofHeights(road, *blocks, heightOffset);
            std::size_t const n = rows.size();
            for (std::size_t i = 0; i < n; ++i) {
                if (!roofs[i]) continue;
                rows[i].ceilingHeight = std::min(*roofs[i], 5.5f);
                rows[i].wallFlags = 0x22;
            }
            for (std::size_t i = 0; i < n; ++i) {
                if (!roofs[i]) continue;
                bool const startsRun = !roofs[(i + n - 1) % n], endsRun = !roofs[(i + 1) % n];
                auto cover = [&](std::size_t r) {
                    if (roofs[r]) return;
                    rows[r].ceilingHeight = rows[r].ceilingHeight ? std::min(*rows[r].ceilingHeight, 4.f) : 4.f;
                    rows[r].wallFlags = 0x22;
                };
                if (startsRun) for (std::size_t d = 1; d <= 4; ++d) cover((i + n - d) % n);
                if (endsRun) cover((i + 1) % n);
            }
        }
        // Only real steps (> kStep metres between consecutive rows) are eased, over the two rows
        // before them. A wider look-ahead pulled walls in far from the visible kerbs (owner
        // report: invisible walls in Hometown's town section and along the canyon).
        constexpr float kStep = 5.f, kTaper = 3.f;
        std::vector<float> taperedLeft(rows.size()), taperedRight(rows.size());
        for (std::size_t i = 0; i < rows.size(); ++i) {
            taperedLeft[i] = rows[i].leftLimit;
            taperedRight[i] = rows[i].rightLimit;
        }
        for (std::size_t j = 0; j < rows.size(); ++j) {
            auto const &prior = rows[(j + rows.size() - 1) % rows.size()];
            bool const leftStep = prior.leftLimit - rows[j].leftLimit > kStep;
            bool const rightStep = prior.rightLimit - rows[j].rightLimit > kStep;
            for (int d = 1; d <= 2; ++d) {
                std::size_t const i = (j + rows.size() - d) % rows.size();
                if (leftStep) taperedLeft[i] = std::min(taperedLeft[i], rows[j].leftLimit + d * kTaper);
                if (rightStep) taperedRight[i] = std::min(taperedRight[i], rows[j].rightLimit + d * kTaper);
            }
        }
        // On a tight bend a wide road's inner edge can reach past the bend's centre: consecutive
        // rows' cross-lines then intersect inside the road and the strips fold over, which shoved
        // cars sideways (Rocky Pass). Keep each side short of where it meets a neighbour row.
        auto crossing = [&](std::size_t a, std::size_t b) -> std::optional<float> {
            // Signed distance along row a's right vector where its cross-line meets row b's (xz plane).
            Vector3 const ca = FromFixedVector(rows[a].center), cb = FromFixedVector(rows[b].center);
            float const rax = rows[a].frame[0], raz = rows[a].frame[2], rbx = rows[b].frame[0], rbz = rows[b].frame[2];
            float const det = rax * (-rbz) - raz * (-rbx);
            if (std::abs(det) < 1e-4f) return std::nullopt; // parallel: straight road
            float const dx = cb.x - ca.x, dz = cb.z - ca.z;
            return (dx * (-rbz) - dz * (-rbx)) / det;
        };
        for (std::size_t i = 0; i < rows.size(); ++i) {
            for (std::size_t b : {(i + 1) % rows.size(), (i + rows.size() - 1) % rows.size()}) {
                if (auto t = crossing(i, b)) {
                    float const margin = 0.85f;
                    if (*t > 0) taperedRight[i] = std::min(taperedRight[i], std::max(*t * margin, 2.f));
                    else taperedLeft[i] = std::min(taperedLeft[i], std::max(-*t * margin, 2.f));
                }
            }
        }
        for (std::size_t i = 0; i < rows.size(); ++i) {
            Vector3 const center = FromFixedVector(rows[i].center);
            Vector3 const unit{rows[i].frame[0], rows[i].frame[1], rows[i].frame[2]};
            rows[i].leftLimit = taperedLeft[i];
            rows[i].rightLimit = taperedRight[i];
            left[i] = {center.x - unit.x * rows[i].leftLimit, center.y - unit.y * rows[i].leftLimit, center.z - unit.z * rows[i].leftLimit};
            right[i] = {center.x + unit.x * rows[i].rightLimit, center.y + unit.y * rows[i].rightLimit, center.z + unit.z * rows[i].rightLimit};
            // PS1 right vectors are skewed up to ~24 degrees from forward where the road's cross-section
            // is (Rocky Pass hairpins). The edges above keep that skew, but the physics converts velocity
            // into and out of this frame and assumes it is orthonormal: a skewed frame added ~25% speed at
            // each polygon crossing (Rocky Pass row 846: 70 -> 450 km/h with no input). Square it up,
            // keeping normal and forward, and measure the limits along the squared right vector.
            auto &F = rows[i].frame;
            Vector3 const nrm{F[3], F[4], F[5]};
            Vector3 fwd{F[6], F[7], F[8]};
            float const fn = fwd.x * nrm.x + fwd.y * nrm.y + fwd.z * nrm.z;
            fwd = {fwd.x - nrm.x * fn, fwd.y - nrm.y * fn, fwd.z - nrm.z * fn};
            float const fl = std::sqrt(fwd.x * fwd.x + fwd.y * fwd.y + fwd.z * fwd.z);
            if (fl < 1e-4f) continue;
            fwd = {fwd.x / fl, fwd.y / fl, fwd.z / fl};
            Vector3 sq{nrm.y * fwd.z - nrm.z * fwd.y, nrm.z * fwd.x - nrm.x * fwd.z, nrm.x * fwd.y - nrm.y * fwd.x};
            float const along = sq.x * unit.x + sq.y * unit.y + sq.z * unit.z;
            if (along < 0) sq = {-sq.x, -sq.y, -sq.z};
            F = {sq.x, sq.y, sq.z, nrm.x, nrm.y, nrm.z, fwd.x, fwd.y, fwd.z};
            rows[i].leftLimit *= std::abs(along);
            rows[i].rightLimit *= std::abs(along);
        }
        // Same containment test the road search uses (0x0041e990), to pick a winding it accepts.
        auto contains = [](Vector3 const &p, std::array<Vector3, 4> const &v) {
            constexpr unsigned edges[4][2]{{1, 2}, {0, 1}, {2, 3}, {3, 0}};
            for (auto const &edge : edges) {
                auto const &a = v[edge[0]], &b = v[edge[1]];
                if ((p.z - b.z) * (a.x - b.x) > (p.x - b.x) * (a.z - b.z)) return false;
            }
            return true;
        };
        for (std::size_t i = 0; i < rows.size(); ++i) {
            std::size_t const j = (i + 1) % rows.size();
            auto const metres = [](std::int32_t a, std::int32_t b) { return (static_cast<std::int64_t>(a) - b) / 65536.0f; };
            float const dx = metres(rows[j].center[0], rows[i].center[0]), dz = metres(rows[j].center[2], rows[i].center[2]);
            // A point-to-point track's last row must not join back to the start.
            std::size_t const next = (j == 0 && dx * dx + dz * dz > 50.f * 50.f) ? i : j;
            RoadPolygon polygon;
            polygon.frame = rows[i].frame;
            // Surface 1 (asphalt) plus 0x80: the original only runs its wall response (bounce and
            // speed loss) on polygons with this bit; without it cars were merely clamped and flung.
            polygon.flags = 0x01;
            polygon.vertices = {left[i], right[i], right[next], left[next]};
            if (next == i) {
                // Extend the final row forward by its own length so it still has a surface.
                Vector3 const f{rows[i].frame[6], rows[i].frame[7], rows[i].frame[8]};
                polygon.vertices[2] = {right[i].x + f.x * 4, right[i].y + f.y * 4, right[i].z + f.z * 4};
                polygon.vertices[3] = {left[i].x + f.x * 4, left[i].y + f.y * 4, left[i].z + f.z * 4};
            }
            // Split across the road into ~4 m strips, as PC FRD rows are, so contact queries
            // work on lane-sized polygons rather than one wall-to-wall quad.
            auto lerp = [](Vector3 const &a, Vector3 const &b, float t) {
                return Vector3{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
            };
            auto const quad = polygon.vertices; // left[i], right[i], right[next], left[next]
            // A fixed count (PC rows average ~12) keeps strip corners shared exactly between
            // consecutive rows; RoadNeighbour finds the next row's polygon by shared vertices,
            // and per-row counts broke that where the road narrows, injecting speed.
            constexpr int strips = 12;
            // Vertex roles the NFS3 road code relies on (RoadEdgeNormal, CrossedRoadEdges,
            // RoadNeighbour): v0-v1 is the edge toward the next row, v2-v3 toward this row's
            // start, v1-v2 the side shared with polygon index-1, v3-v0 with index+1. Build strips
            // in that order, choosing the across-road direction that also satisfies the
            // engine's containment winding.
            auto build = [&](bool leftToRight) {
                std::vector<RoadPolygon> out;
                for (int k = 0; k < strips; ++k) {
                    int const slot = leftToRight ? k : strips - 1 - k;
                    float const lo = float(slot) / strips, hi = float(slot + 1) / strips;
                    float const toLower = leftToRight ? lo : hi, toUpper = leftToRight ? hi : lo;
                    RoadPolygon strip = polygon;
                    // index-1 lies on the "lower" side, index+1 on the "upper" side.
                    strip.vertices = {lerp(quad[3], quad[2], toUpper), lerp(quad[3], quad[2], toLower),
                                      lerp(quad[0], quad[1], toLower), lerp(quad[0], quad[1], toUpper)};
                    if (k == 0 || k == strips - 1) strip.flags |= 0x80; // walls: outermost strips, like PC rows
                    out.push_back(strip);
                }
                return out;
            };
            auto candidate = build(true);
            Vector3 middle{};
            for (auto const &v : candidate.front().vertices) middle = {middle.x + v.x / 4, middle.y + v.y / 4, middle.z + v.z / 4};
            if (!contains(middle, candidate.front().vertices)) candidate = build(false);
            for (auto &strip : candidate) rows[i].polygons.push_back(strip);
        }
        return rows;
    }
} // namespace OpenNFS::NFS3
