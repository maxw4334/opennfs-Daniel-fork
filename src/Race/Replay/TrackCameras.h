#pragma once
#include <bit>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <glm/glm.hpp>
#include <iterator>
#include <vector>

namespace OpenNFS::Replay {
    // A place beside the road from where the original games film their replays.
    struct Spot {
        glm::vec3 position{};
        bool original{};
    };

    // NFS III on both machines (trNN.ccm): version 1, count, then 28 bytes each: position in 16.16, a rotation in four
    // 2.14 shorts, lens angle, kind, -1. High Stakes (tr.cam): count, then 68 bytes each: kind, position, a 3x3
    // rotation and lens as floats, and the road rows it covers. Only the places are used: here every camera follows
    // the car, and the lens fits the distance. Both games' x runs the other way than ours.
    inline std::vector<Spot> ParseTrackCameras(std::vector<std::uint8_t> const &data) {
        std::vector<Spot> spots;
        auto word = [&](std::size_t at) {
            return std::uint32_t(data[at]) | std::uint32_t(data[at + 1]) << 8 | std::uint32_t(data[at + 2]) << 16 | std::uint32_t(data[at + 3]) << 24;
        };
        if (data.size() < 8) return spots;
        std::size_t const second = word(4), first = word(0);
        auto add = [&](glm::vec3 at) {
            if (glm::length(at) < 20000.f) spots.push_back({{-at.x, at.y, at.z}, true}); // false for NaN as well
        };
        if (first == 1 && second < 1000 && data.size() == 8 + 28 * second) {
            for (std::size_t i = 0; i < second; ++i) {
                auto fixed = [&](std::size_t axis) { return float(std::int32_t(word(8 + 28 * i + 4 * axis))) / 65536.f; };
                add({fixed(0), fixed(1), fixed(2)});
            }
        } else if (first < 1000 && data.size() == 4 + 68 * first) {
            for (std::size_t i = 0; i < first; ++i) {
                auto number = [&](std::size_t axis) { return std::bit_cast<float>(word(8 + 68 * i + 4 * axis)); };
                add({number(0), number(1), number(2)});
            }
        }
        return spots;
    }

    // The camera file belonging to a track, whichever of the games it is from. Several tracks have none.
    inline std::vector<Spot> LoadTrackCameras(std::filesystem::path const &trackPath) {
        namespace fs = std::filesystem;
        std::error_code error;
        std::vector<fs::path> candidates;
        if (fs::is_directory(trackPath, error)) {
            for (auto const &file : fs::directory_iterator(trackPath, error)) {
                auto name = file.path().filename().string();
                for (auto &c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
                if (name == "tr.cam" || name.ends_with(".ccm")) candidates.push_back(file.path());
            }
        }
        // PS1: everything lies in one folder, zzztr02a's cameras in ztr02a.ccm.
        auto const name = trackPath.stem().string();
        if (name.starts_with("zzztr")) {
            candidates.push_back(trackPath.parent_path() / (name.substr(2) + ".ccm"));
            candidates.push_back(trackPath / (name.substr(2) + ".ccm"));
            candidates.push_back(trackPath.parent_path().parent_path() / (name.substr(2) + ".ccm"));
        }
        for (auto const &path : candidates) {
            std::ifstream in(path, std::ios::binary);
            if (!in) continue;
            std::vector<std::uint8_t> const data{std::istreambuf_iterator<char>(in), {}};
            if (auto spots = ParseTrackCameras(data); !spots.empty()) return spots;
        }
        return {};
    }
}
