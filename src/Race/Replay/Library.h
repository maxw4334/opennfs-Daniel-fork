#pragma once
#include "Archive.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>

namespace OpenNFS::Replay {
    // Who was in the race, to put the same cars back.
    struct CastMember {
        int game{}; // NFSVersion
        std::string car, name;
        std::array<float, 4> colour{}, secondary{};
    };
    // The start of a replay file: all the list needs, and all it takes to load the track and the cars.
    struct Header {
        static constexpr std::uint32_t Magic = 0x4c50524f, Version = 1; // "ORPL"
        std::string name, saved;
        float seconds{};
        int trackGame{};
        std::string track;
        bool night{}, weather{}, pursuit{}, duty{};
        int physics{};
        std::vector<CastMember> cast; // the player first
        std::uint32_t competitors{}, traffic{};

        void Exchange(Archive &file) {
            auto magic = Magic, version = Version;
            file(magic, version);
            if (magic != Magic) throw std::runtime_error("Not a replay");
            if (version != Version) throw std::runtime_error("Saved by a different version of the game");
            file(name, saved, seconds, trackGame, track, night, weather, pursuit, duty, physics);
            file.Items(cast, 40, [&](CastMember &member) {
                file(member.game, member.car, member.name);
                for (auto &c : member.colour) file(c);
                for (auto &c : member.secondary) file(c);
            });
            file(competitors, traffic);
            if (cast.empty() || !competitors || std::size_t(competitors) + traffic > cast.size()) throw std::runtime_error("The replay file is damaged");
        }
    };

    // The folder of saved replays. Outside the game's own folder, so a new build finds them again.
    class Library {
      public:
        struct Entry { std::filesystem::path path; Header header; };
        static constexpr std::size_t LongestName = 40;

        explicit Library(std::filesystem::path folder) : m_folder(std::move(folder)) {}
        [[nodiscard]] std::filesystem::path const &Folder() const { return m_folder; }

        // Newest first. Files that cannot be read are left out.
        [[nodiscard]] std::vector<Entry> List() const {
            std::vector<Entry> entries;
            std::error_code ec;
            for (std::filesystem::directory_iterator at(m_folder, ec), end; !ec && at != end; at.increment(ec)) {
                if (at->path().extension() != Extension) continue;
                try {
                    Archive file(Read(at->path(), 64 << 10));
                    Entry entry{at->path(), {}};
                    entry.header.Exchange(file);
                    entries.push_back(std::move(entry));
                } catch (std::exception const &) {}
            }
            std::ranges::sort(entries, [](auto const &a, auto const &b) {
                return a.header.saved != b.header.saved ? a.header.saved > b.header.saved : a.header.name < b.header.name;
            });
            return entries;
        }
        // Writes beside the final name first: a full disk never leaves half a replay behind. A name in use gets a number.
        std::string Save(Header header, std::vector<std::uint8_t> const &rest) const {
            std::filesystem::create_directories(m_folder);
            header.name = Free(header.name.empty() ? "Replay" : header.name);
            Archive file;
            header.Exchange(file);
            auto const path = m_folder / (FileName(header.name) + Extension);
            Write(path, file.Bytes(), rest);
            return header.name;
        }
        std::string Rename(Entry const &entry, std::string name) const {
            if (name.empty() || name == entry.header.name) return entry.header.name;
            auto const bytes = Read(entry.path);
            Archive file(bytes);
            Header header;
            header.Exchange(file);
            auto const saved = Save([&] { header.name = name; return header; }(), {bytes.end() - std::ptrdiff_t(file.Left()), bytes.end()});
            std::filesystem::remove(entry.path);
            return saved;
        }
        void Remove(Entry const &entry) const { std::filesystem::remove(entry.path); }

        static std::vector<std::uint8_t> Read(std::filesystem::path const &path, std::size_t most = SIZE_MAX) {
            std::ifstream in(path, std::ios::binary);
            if (!in) throw std::runtime_error("The replay cannot be opened");
            std::vector<std::uint8_t> bytes(std::min<std::size_t>(most, std::size_t(std::filesystem::file_size(path))));
            in.read(reinterpret_cast<char *>(bytes.data()), std::streamsize(bytes.size()));
            if (!in) throw std::runtime_error("The replay cannot be read");
            return bytes;
        }
        static std::string Now() {
            auto const time = std::time(nullptr);
            char text[32];
            std::strftime(text, sizeof text, "%Y-%m-%d %H:%M", std::localtime(&time));
            return text;
        }

      private:
        static constexpr char const *Extension = ".onfsreplay";
        // Any name can be shown; only plain characters go into the file's name.
        static std::string FileName(std::string const &name) {
            std::string out;
            for (char const c : name) out += std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '-' || c == '(' || c == ')' ? c : '_';
            while (!out.empty() && out.back() == ' ') out.pop_back();
            // Windows keeps a few names for itself (CON, NUL, COM1...).
            return "Replay " + out;
        }
        std::string Free(std::string const &name) const {
            auto const taken = [&](std::string const &n) { std::error_code ec; return std::filesystem::exists(m_folder / (FileName(n) + Extension), ec); };
            if (!taken(name)) return name;
            for (int i = 2;; ++i)
                if (auto const next = name + " (" + std::to_string(i) + ")"; !taken(next)) return next;
        }
        static void Write(std::filesystem::path const &path, std::vector<std::uint8_t> const &head, std::vector<std::uint8_t> const &rest) {
            auto part = path;
            part += ".part";
            {
                std::ofstream out(part, std::ios::binary | std::ios::trunc);
                out.write(reinterpret_cast<char const *>(head.data()), std::streamsize(head.size()));
                out.write(reinterpret_cast<char const *>(rest.data()), std::streamsize(rest.size()));
                out.flush();
                if (!out) {
                    out.close();
                    std::error_code ec;
                    std::filesystem::remove(part, ec);
                    throw std::runtime_error("The replay could not be written: is the disk full?");
                }
            }
            std::filesystem::rename(part, path);
        }
        std::filesystem::path m_folder;
    };
}
