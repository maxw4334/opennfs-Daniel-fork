#pragma once
#include "NFS4BodyCollision.h"
#include "NFS4Recovery.h"
#include "NFS4RoadGeometry.h"
#include "../NFS3/NFS3HighStakesRoads.h"
#include "../../Race/NFS4/AIRaceSimulation.h"
#include <NFS4/PC/SpeedFile.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// The PlayStation High Stakes tracks for the PC game's physics and racing AI. They are the same places row for row, but
// 1.3 times as large, and keep their polygons by row where the PC keeps them in blocks of eight rows.
namespace OpenNFS::NFS4 {
    constexpr unsigned RowsPerBlock = 8;

    // rows: the same track as NFS III's physics has it, its polygons already turned the way both PC games have them.
    inline RoadScene RoadsFromPS1(LibOpenNFS::NFS4::PS1::RoadData const &data, std::vector<NFS3::RoadRow> const &rows) {
        RoadScene scene;
        auto const solid = [](RoadPolygon const &polygon) { return (polygon.flags & 31) == 0 || (polygon.flags & 31) == 14; };
        for (std::size_t i = 0; i < rows.size(); ++i) {
            auto const &slice = data.slices[i];
            RoadRow row;
            row.position = {slice.centre.x, slice.centre.y, slice.centre.z};
            row.basis = rows[i].frame;
            constexpr std::uint8_t Barrier = 4, Tunnel = 2;
            row.leftType = row.rightType = slice.covered ? Tunnel : Barrier;
            row.leftLaneWidth = slice.leftLaneWidth;
            row.rightLaneWidth = slice.rightLaneWidth;
            row.leftLaneCount = std::int32_t(slice.leftLanes);
            row.rightLaneCount = std::int32_t(slice.rightLanes);
            row.laneMask = slice.laneMask;
            row.leftWall = slice.leftLimit;
            row.rightWall = slice.rightLimit;
            if (i < data.lineOffset.size()) {
                constexpr float EdgeMargin = 2; // the original's, for lanes
                float const offset = std::max(std::min(data.lineOffset[i], row.rightWall - EdgeMargin), EdgeMargin - row.leftWall);
                row.forwardRecoveryOffset = row.reverseRecoveryOffset = offset;
            }
            scene.rows.push_back(row);
        }
        auto const total = unsigned((rows.size() + RowsPerBlock - 1) / RowsPerBlock);
        for (unsigned b = 0; b < total; ++b) {
            RoadBlock block;
            std::size_t const first = std::size_t(b) * RowsPerBlock, end = std::min(first + RowsPerBlock, rows.size());
            block.rowCount = unsigned(end - first);
            block.neighbors[0] = (b + 1) % total;
            block.neighbors[1] = (b + total - 1) % total;
            block.minimum = block.maximum = scene.rows[first].position;
            for (std::size_t i = first; i < end; ++i)
                for (auto const &source : rows[i].polygons) {
                    RoadPolygon polygon;
                    for (unsigned v = 0; v < 4; ++v) {
                        auto const &p = source.vertices[v];
                        polygon.vertices[v] = {p.x, p.y, p.z};
                        block.minimum = {std::min(block.minimum.x, p.x), std::min(block.minimum.y, p.y), std::min(block.minimum.z, p.z)};
                        block.maximum = {std::max(block.maximum.x, p.x), std::max(block.maximum.y, p.y), std::max(block.maximum.z, p.z)};
                    }
                    auto const &frame = source.frame;
                    polygon.normal = {frame[3], frame[4], frame[5]};
                    polygon.forward = {frame[6], frame[7], frame[8]};
                    polygon.flags = std::uint8_t(source.flags | (data.slices[i].covered ? 0x20 : 0));
                    block.polygons.push_back(polygon);
                }
            // The search ignores height and takes the first it finds: a bridge has to come before the river under it.
            std::ranges::stable_partition(block.polygons, [&](auto const &polygon) { return !solid(polygon); });
            // Where each lies in the block, in 255ths: the search looks there first.
            for (auto &polygon : block.polygons) {
                auto const place = [](float value, float low, float high) { return high > low ? std::uint8_t((value - low) * 255.f / (high - low)) : std::uint8_t(0); };
                auto const [west, east] = std::ranges::minmax(polygon.vertices, {}, &Vector3::x);
                auto const [south, north] = std::ranges::minmax(polygon.vertices, {}, &Vector3::z);
                polygon.minX = place(west.x, block.minimum.x, block.maximum.x);
                polygon.maxX = place(east.x, block.minimum.x, block.maximum.x);
                polygon.minZ = place(south.z, block.minimum.z, block.maximum.z);
                polygon.maxZ = place(north.z, block.minimum.z, block.maximum.z);
            }
            scene.blocks.push_back(std::move(block));
        }
        // A side of drivable ground is a wall when no drivable ground follows it. The PC files store just that.
        for (unsigned b = 0; b < total; ++b)
            for (auto &polygon : scene.blocks[b].polygons) {
                if (solid(polygon)) continue;
                Vector3 centre{};
                for (auto const &v : polygon.vertices) { centre.x += v.x * .25f; centre.y += v.y * .25f; centre.z += v.z * .25f; }
                for (unsigned edge = 0; edge < 4; ++edge) {
                    auto const &from = polygon.vertices[edge], &to = polygon.vertices[(edge + 1) % 4];
                    constexpr float Beyond = 1.1f; // of the way from the centre to the middle of the side
                    Vector3 const point{centre.x + ((from.x + to.x) * .5f - centre.x) * Beyond, centre.y, centre.z + ((from.z + to.z) * .5f - centre.z) * Beyond};
                    RoadContact next;
                    next.row = b * RowsPerBlock;
                    bool const open = QueryRoad(scene, point, next) && BlocksConnected(scene, b, next.block) &&
                                      !solid(scene.blocks[next.block].polygons[std::size_t(next.polygon)]);
                    polygon.wallEdges[edge] = !open;
                    constexpr std::uint8_t Wall = 0x80;
                    if (!open) polygon.flags |= Wall;
                }
            }
        return scene;
    }

    // Posts, signs and trees of each block. entities: the drawn object behind each state index, ~0 without one.
    inline std::vector<std::vector<RoadsideObject>> RoadsideObjectsFromPS1(LibOpenNFS::NFS4::PS1::RoadData const &data, std::vector<std::uint32_t> &entities) {
        std::vector<std::vector<RoadsideObject>> blocks((data.slices.size() + RowsPerBlock - 1) / RowsPerBlock);
        for (std::size_t s = 0; s < data.objects.size(); ++s) {
            std::size_t const first = data.firstSlice[s], end = s + 1 < data.firstSlice.size() ? data.firstSlice[s + 1] : data.slices.size();
            for (auto const &source : data.objects[s]) {
                if (!source.type || end <= first) continue;
                // The PC's records hold twice the radius of fixed objects and half that of the ones that break.
                float const stored = source.radius * 256.f * (source.type == 1 ? 2.f : source.type == 2 ? .5f : 1.f);
                RoadsideObject const object{{std::int32_t(source.position.x * 65536.f), std::int32_t(source.position.y * 65536.f), std::int32_t(source.position.z * 65536.f)},
                                            std::int16_t(std::min(stored, 32767.f)), std::uint16_t(entities.size()), source.type};
                entities.push_back(source.entity);
                for (std::size_t b = first / RowsPerBlock; b <= (end - 1) / RowsPerBlock; ++b) blocks[b].push_back(object);
            }
        }
        return blocks;
    }

    // How fast rivals take each row: the PC game's own speeds for the same place when that track is installed, otherwise what
    // the line's bends allow. speeds: empty without the PC track.
    inline AIRaceProfile RaceProfileFromPS1(LibOpenNFS::NFS4::PS1::RoadData const &data, RoadScene const &road, LibOpenNFS::NFS4::SpeedFile const &speeds, bool reversed) {
        AIRaceProfile profile;
        std::size_t const total = road.rows.size();
        if (data.lineCurvature.size() != total) { profile.disabled = true; return profile; }
        for (auto const &row : road.rows) {
            float const offset = reversed ? row.reverseRecoveryOffset : row.forwardRecoveryOffset;
            profile.offsets.push_back(offset);
            profile.lanes.push_back(std::uint8_t(RoadLane(row, offset) << 4));
        }
        auto const store = [](float speed) { return std::uint8_t(std::clamp(speed, 1.f, 255.f)); };
        if (!speeds.packedSpeeds.empty()) {
            constexpr float LargerBends = 1.1401754f; // sqrt(1.3): the same grip on bends 1.3 times as wide
            for (std::size_t i = 0; i < (total + 1) / 2; ++i) profile.speeds.push_back(store(speeds.packedSpeeds[std::min(i, speeds.packedSpeeds.size() - 1)] * LargerBends));
            return profile;
        }
        // Fitted to the PC game's speeds.
        constexpr float Grip = 36, Braking = 12, Pull = 8, Fastest = 85, RowLength = 6;
        std::vector<float> speed(total);
        for (std::size_t i = 0; i < total; ++i) speed[i] = std::min(Fastest, std::sqrt(Grip / std::max(data.lineCurvature[i], 1e-4f)));
        if (reversed) std::ranges::reverse(speed);
        for (std::size_t k = 2 * total; k--;) speed[k % total] = std::min(speed[k % total], std::hypot(speed[(k + 1) % total], std::sqrt(2 * Braking * RowLength)));
        for (std::size_t k = 1; k < 2 * total; ++k) speed[k % total] = std::min(speed[k % total], std::hypot(speed[(k - 1) % total], std::sqrt(2 * Pull * RowLength)));
        if (reversed) std::ranges::reverse(speed);
        for (std::size_t i = 0; i < total; i += 2) profile.speeds.push_back(store(speed[i]));
        return profile;
    }
}
