#pragma once
#include <NFS4/PS1/RoadData.h>
#include "../../Scene/Track.h"
#include <NFS4/PC/CollisionData.h>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>

// How a car that is not racing uses the road: its lane, and how fast it takes the bends.
namespace OpenNFS {
    // Where the lanes on one side of a High Stakes row end, in metres from the middle (4 m if it does not say).
    inline float LaneEdge(LibOpenNFS::NFS4::VRoadBlock const &row, bool left) {
        float const width = row.unknown1[left ? 0 : 1];
        auto const count = std::bit_cast<std::int32_t>(row.unknown2[left ? 1 : 2]);
        return width > 1.f && width < 20.f && count > 0 && count < 7 ? width * float(count) : 4.f;
    }

    // Metres right of the road's middle for a car keeping right; negative against the race. High Stakes stores the
    // lanes of every row, 4 to 6 m wide and one or two each way. NFS III's are not decoded: 3.5 m suits its roads.
    inline float KeepRight(LibOpenNFS::Track const &track, std::size_t row, bool against) {
        auto const &road = track.virtualRoad;
        auto const n = road.size();
        if (!n) return 0.f;
        row %= n;
        float lane = 3.5f;
        if (track.nfs4Collision && track.nfs4Collision->virtualRoad.size() == n) {
            // Averaged over the next rows: where a road loses a lane its traffic moves over gradually.
            float sum = 0;
            int found = 0;
            for (std::size_t k = 0; k < 5; ++k) {
                auto const &source = track.nfs4Collision->virtualRoad[(row + (against ? n - k : k)) % n];
                float const width = source.unknown1[against ? 0 : 1];
                auto const count = std::bit_cast<std::int32_t>(source.unknown2[against ? 1 : 2]);
                if (!(width > 1.f && width < 20.f) || count < 1 || count > 6) continue;
                sum += (float(count) - .5f) * width;
                ++found;
            }
            if (found) lane = sum / float(found);
        } else if (auto const *disc = track.ps1HighStakesRoad.get(); disc && disc->slices.size() == n) {
            float sum = 0;
            for (std::size_t k = 0; k < 5; ++k) {
                auto const &slice = disc->slices[(row + (against ? n - k : k)) % n];
                sum += (float(against ? slice.leftLanes : slice.rightLanes) - .5f) * std::clamp(against ? slice.leftLaneWidth : slice.rightLaneWidth, 3.f, 8.f);
            }
            lane = sum / 5.f;
        }
        lane = std::min(lane, std::max(0.f, glm::length(against ? road[row].leftWall : road[row].rightWall) - 2.5f));
        return against ? -lane : lane;
    }

    // The most a car may do now (m/s) to take every bend within reach at `grip` m/s2 sideways, slowing gently.
    template<class Road>
    float BendSpeed(Road const &road, std::size_t row, int step, float grip, float braking = 2.5f) {
        int const n = int(road.size());
        if (n < 20) return 100.f;
        auto at = [&](int k) { return std::size_t(((int(row) + step * k) % n + n) % n); };
        auto flat = [&](int k) { auto const &p = road[at(k)].position; return glm::vec2(p.x, p.z); };
        float limit = 100.f, away = 0.f;
        for (int k = -1; k < 40 && away < 120.f; ++k) {
            glm::vec2 const a = flat(k) - flat(k - 3), b = flat(k + 3) - flat(k);
            float const la = glm::length(a), lb = glm::length(b);
            if (la > .1f && lb > .1f) {
                float const turn = std::acos(std::clamp(glm::dot(a, b) / (la * lb), -1.f, 1.f)), curve = turn / (.5f * (la + lb));
                float const there = std::sqrt(grip / std::max(curve, 1e-4f));
                limit = std::min(limit, std::sqrt(there * there + 2.f * braking * away));
            }
            if (k >= 0) away += glm::distance(flat(k), flat(k + 1));
        }
        return std::max(limit, 4.f);
    }
}
