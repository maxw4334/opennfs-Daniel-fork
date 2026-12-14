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
#include <algorithm>
#include <cmath>
#include <optional>
#include <glm/geometric.hpp>

namespace OpenNFS::NFS3 {
    // Builds NFS3 physics road rows from a PS1 track's COL virtual road (XBID 15), which
    // holds the same per-row reference point, basis and wall limits as the PC COL file but
    // no per-polygon road mesh. Each row gets one surface quad spanning its walls to the
    // next row's, following the road's banking; walls are always active, as in the PS1 game.
    inline Vector3 FromFixedVector(FixedVector3 const &v) { return {v[0] / 65536.0f, v[1] / 65536.0f, v[2] / 65536.0f}; }

    inline std::vector<RoadRow> RoadsFromVirtualRoad(std::vector<LibOpenNFS::TrackVRoad> const &road, float heightOffset) {
        std::vector<RoadRow> rows(road.size());
        if (rows.empty()) return rows;
        // OpenNFS stores the road reflected on X (and the PS1 loader lifts it by heightOffset).
        auto original = [](glm::vec3 v) { return Vector3{-v.x, v.y, v.z}; };
        std::vector<Vector3> left(rows.size()), right(rows.size());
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
            row.wallFlags = 0xff;
            float const rightLength = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z);
            Vector3 const unit = rightLength > 0 ? Vector3{r.x / rightLength, r.y / rightLength, r.z / rightLength} : Vector3{1, 0, 0};
            left[i] = {center.x - unit.x * row.leftLimit, center.y - unit.y * row.leftLimit, center.z - unit.z * row.leftLimit};
            right[i] = {center.x + unit.x * row.rightLimit, center.y + unit.y * row.rightLimit, center.z + unit.z * row.rightLimit};
        }
        // PS1 walls can step inward by ~10 m in one row (e.g. Hometown's covered bridge), which
        // a fast car meets mid-air. PC NFS3 tapers the same spot over several rows; do likewise,
        // closing walls no faster than kTaper metres per row ahead of a narrowing.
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
