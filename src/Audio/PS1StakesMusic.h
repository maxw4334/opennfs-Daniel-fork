#pragma once
#include "StreamingMusic.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace OpenNFS::PS1Stakes {
    struct Song {
        std::string name; // as on the disc: "game05-war-junkie xl"
        std::uint64_t offset{};
    };

    // The songs of a music archive (zzzzymus.viv for races, zzzzamus.viv for menus). Only the list is read: the songs are
    // about 90 MB and play straight from the archive.
    inline std::vector<Song> Songs(std::filesystem::path const &archive) {
        std::ifstream file(archive, std::ios::binary);
        auto const number = [&] {
            std::array<unsigned char, 4> bytes{};
            if (!file.read(reinterpret_cast<char *>(bytes.data()), 4)) throw std::runtime_error("Damaged music archive: " + archive.string());
            return std::uint32_t(bytes[0]) << 24 | std::uint32_t(bytes[1]) << 16 | std::uint32_t(bytes[2]) << 8 | bytes[3];
        };
        if (number() != 0x42494746) throw std::runtime_error("No music archive at " + archive.string()); // BIGF
        number();
        auto const count = number();
        number();
        if (count > 256) throw std::runtime_error("Damaged music archive: " + archive.string());
        std::error_code error;
        auto const length = std::filesystem::file_size(archive, error);
        std::vector<Song> songs;
        for (std::uint32_t i = 0; i < count; ++i) {
            std::uint64_t const offset = number(), size = number();
            Song song{.name = {}, .offset = offset};
            if (!std::getline(file, song.name, '\0') || error || offset + size > length) throw std::runtime_error("Damaged music archive: " + archive.string());
            songs.push_back(std::move(song));
        }
        return songs;
    }

    // Race songs in a new order for each race, none twice before all have played.
    inline StreamingMusic::SegmentSelection RaceSongs(std::filesystem::path const &archive, std::uint32_t seed) {
        auto songs = Songs(archive);
        std::erase_if(songs, [](Song const &song) { return !song.name.starts_with("game"); });
        if (songs.empty()) throw std::runtime_error("No race songs in " + archive.string());
        for (std::size_t i = songs.size() - 1; i > 0; --i) {
            seed = seed * 1664525u + 1013904223u;
            std::swap(songs[i], songs[(seed >> 16) % (i + 1)]);
        }
        return [archive, songs = std::move(songs), at = std::size_t{}]() mutable {
            auto const &song = songs[at];
            at = (at + 1) % songs.size();
            return StreamingMusic::Segment{archive, song.offset, false};
        };
    }
}
