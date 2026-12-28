#pragma once
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace OpenNFS {
    // The player's ten best race times and the best lap of each track, in a text file next to the settings.
    // One entry per line: "race" or "lap", ticks (64 a second), car, track (the rest of the line).
    class TrackRecords {
      public:
        static constexpr std::size_t Kept = 10;
        struct Entry { int ticks{}; std::string car; };
        struct Table { std::vector<Entry> races; std::optional<Entry> lap; };
        // rank is 1 to 10, 0 when not among the best ten. The first time on a track beats nobody: it is in the top
        // ten, but neither a best time nor a lap record.
        struct Placed { int rank{}; bool bestTime{}, lapRecord{}; };

        explicit TrackRecords(std::filesystem::path file) : m_file(std::move(file)) {
            std::ifstream in(m_file);
            for (std::string line; std::getline(in, line);) {
                std::istringstream words(line);
                std::string kind, track;
                Entry entry;
                if (!(words >> kind >> entry.ticks >> entry.car >> std::ws) || !std::getline(words, track) || entry.ticks <= 0) continue;
                if (track.back() == '\r') track.pop_back();
                auto &table = m_tables[track];
                if (kind == "race") table.races.push_back(entry);
                else if (kind == "lap" && (!table.lap || entry.ticks < table.lap->ticks)) table.lap = entry;
            }
            for (auto &[track, table] : m_tables) Trim(table);
        }
        [[nodiscard]] Table Of(std::string const &track) const {
            auto const found = m_tables.find(track);
            return found == m_tables.end() ? Table{} : found->second;
        }
        Placed Add(std::string const &track, std::string car, int raceTicks, int bestLapTicks) {
            Placed placed;
            if (raceTicks <= 0 || track.empty()) return placed;
            std::replace_if(car.begin(), car.end(), [](unsigned char c) { return c <= ' '; }, '_');
            if (car.empty()) car = "-";
            auto &table = m_tables[track];
            auto const better = std::size_t(std::ranges::count_if(table.races, [&](Entry const &e) { return e.ticks <= raceTicks; }));
            if (better < Kept) placed.rank = int(better) + 1;
            placed.bestTime = better == 0 && !table.races.empty();
            table.races.push_back({raceTicks, car});
            Trim(table);
            if (bestLapTicks > 0 && (!table.lap || bestLapTicks < table.lap->ticks)) {
                placed.lapRecord = table.lap.has_value();
                table.lap = Entry{bestLapTicks, car};
            }
            return placed;
        }
        // Through a second file, so a crash while writing leaves the old one whole.
        void Save() const {
            if (m_file.has_parent_path()) std::filesystem::create_directories(m_file.parent_path());
            auto part = m_file;
            part += ".part";
            {
                std::ofstream out(part, std::ios::trunc);
                for (auto const &[track, table] : m_tables) {
                    for (auto const &race : table.races) out << "race " << race.ticks << ' ' << race.car << ' ' << track << '\n';
                    if (table.lap) out << "lap " << table.lap->ticks << ' ' << table.lap->car << ' ' << track << '\n';
                }
                if (!out.flush()) throw std::runtime_error("cannot write " + part.string());
            }
            std::filesystem::rename(part, m_file);
        }
      private:
        static void Trim(Table &table) {
            std::ranges::stable_sort(table.races, {}, &Entry::ticks);
            if (table.races.size() > Kept) table.races.resize(Kept);
        }
        std::filesystem::path m_file;
        std::map<std::string, Table> m_tables;
    };
}
