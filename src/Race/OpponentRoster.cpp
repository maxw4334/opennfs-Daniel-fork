#include "OpponentRoster.h"
#include "NFS4/OpponentSelection.h"
#include "../Loaders/CarLoader.h"
#include <algorithm>
#include <random>

namespace OpenNFS {
    OpponentCatalog LoadOpponentCatalog(NFSVersion version) {
        OpponentCatalog result;
        if (version != NFSVersion::NFS_3 && version != NFSVersion::NFS_4) return result;
        auto const path = std::filesystem::path(RESOURCE_PATH) / std::string(magic_enum::enum_name(version)) /
            (version == NFSVersion::NFS_3 ? "gamedata/carmodel" : "data/cars");
        if (!std::filesystem::is_directory(path)) return result;
        for (auto const &entry : std::filesystem::directory_iterator(path)) {
            if (!entry.is_directory() || !std::filesystem::is_regular_file(entry.path()/"car.viv")) continue;
            try {
                if (auto data = CarLoader::LoadCarMenuData(version, entry.path().filename().string())) result.push_back(std::move(data));
            } catch (std::exception const &error) {
                LOG(WARNING) << "Skipping opponent metadata " << entry.path() << ": " << error.what();
            }
        }
        std::ranges::sort(result, {}, [](auto const &car) { return car->id; });
        return result;
    }

    bool IsPoliceCar(NFSVersion version, std::string const &car) {
        if (car.find("pursuit/") != std::string::npos) return true; // traffic/pursuit and traffic/origpursuit
        try {
            auto const data = CarLoader::LoadCarMenuData(version, car);
            return data && data->police;
        } catch (std::exception const &) { return false; }
    }

    std::string DutyCar(NFSVersion version, std::string const &chosen) {
        if (version != NFSVersion::NFS_3 || IsPoliceCar(version, chosen)) return chosen;
        auto const cars = std::filesystem::path(RESOURCE_PATH) / "NFS_3/gamedata/carmodel";
        for (std::string const id : {"traffic/origpursuit/0005", "traffic/origpursuit/0001", "pcms", "pavd", "traffic/pursuit/0000"})
            if (std::error_code error; std::filesystem::is_regular_file(cars / id / "car.viv", error)) return id;
        return chosen;
    }

    std::vector<std::string> SelectOpponentRoster(OpponentCatalog const &catalog, std::string const &player,
                                                 OpponentSettings const &settings, unsigned count) {
        std::vector<std::string> result;
        if (!count) return result;
        auto const selected = std::ranges::find_if(catalog, [&](auto const &car) { return car->id == player; });
        if (selected == catalog.end() || settings.mode == OpponentMode::SameCar) return std::vector<std::string>(count, player);
        auto const playerIndex = static_cast<int>(selected - catalog.begin());
        std::vector<std::string> pool;
        for (std::size_t index = 0; index < catalog.size(); ++index) {
            auto const &car = *catalog[index];
            bool eligible = car.availableToAI && !car.police;
            if (car.nfsVersion == NFSVersion::NFS_4)
                eligible = NFS4::EligibleOpponent({static_cast<int>(index),car.serial,car.vehicleFlags},
                                                  {0,0,playerIndex,-1,-1});
            if (!eligible) continue;
            if (settings.mode == OpponentMode::SameClass && car.vehicleClass != (*selected)->vehicleClass) continue;
            if (settings.mode == OpponentMode::SpecificCar && car.id != settings.car) continue;
            pool.push_back(car.id);
        }
        if (pool.empty()) return std::vector<std::string>(count, player);
        std::vector<std::uint8_t> uses(pool.size());
        // Selection accepts an external random source. A reproducible host
        // seed replaces the original menu's global seed/table ownership.
        std::mt19937 random(settings.seed);
        for (unsigned i = 0; i < count; ++i)
            result.push_back(pool[NFS4::SelectOpponent(uses, static_cast<std::uint8_t>(random()))]);
        return result;
    }

    std::string RadioMake(std::string const &car) {
        std::string const id = std::filesystem::path(car).filename().string();
        if (id == "walm") return "corv"; // both are Corvettes on the radio
        if (id.starts_with("jx")) return "jagu";
        for (auto const *named : {"amd7", "corv", "cout", "diab", "lstm", "scig", "sr42"})
            if (id == named) return id;
        return {};
    }

    std::vector<std::string> SelectPursuitRoster(OpponentCatalog const &catalog, std::string const &player,
                                                OpponentSettings const &settings, unsigned count) {
        auto const self = std::ranges::find_if(catalog, [&](auto const &car) { return car->id == player; });
        if (self == catalog.end() || (*self)->nfsVersion != NFSVersion::NFS_3 ||
            (settings.mode != OpponentMode::SameClass && settings.mode != OpponentMode::Mixed))
            return SelectOpponentRoster(catalog, player, settings, count);
        std::mt19937 random(settings.seed);
        struct Choice { std::string id, make; int order; unsigned draw; };
        std::vector<Choice> choices;
        for (auto const &car : catalog) {
            if (!car->availableToAI || car->police || car->id == player) continue;
            auto const make = RadioMake(car->id);
            int const apart = settings.mode == OpponentMode::Mixed ? 0 : std::abs(int(car->vehicleClass) - int((*self)->vehicleClass));
            // Named classmates, then unnamed classmates (one at most, below), then the nearest class.
            choices.push_back({car->id, make, apart * 2 + int(make.empty()), unsigned(random())});
        }
        std::ranges::sort(choices, {}, [](auto const &c) { return std::pair(c.order, c.draw); });
        std::vector<std::string> result;
        std::vector<std::string> makes{RadioMake(player)};
        // First pass: every make once, "sports car" for one racer only. Second: any car not taken yet.
        for (int pass = 0; pass < 2; ++pass)
            for (auto const &choice : choices) {
                if (result.size() >= count) break;
                if (std::ranges::find(result, choice.id) != result.end()) continue;
                if (pass == 0 && std::ranges::find(makes, choice.make) != makes.end()) continue;
                result.push_back(choice.id);
                makes.push_back(choice.make);
            }
        if (result.empty()) return SelectOpponentRoster(catalog, player, settings, count);
        for (std::size_t i = 0; result.size() < count; ++i) result.push_back(result[i]);
        return result;
    }
}
