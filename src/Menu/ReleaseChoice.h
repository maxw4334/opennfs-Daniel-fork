#pragma once
#include <algorithm>
#include <string>
#include <vector>

namespace OpenNFS {
    struct ReleaseChoice {
        std::string car, track;
        bool Available() const { return !car.empty() && !track.empty(); }
    };

    // Retain valid choices from the same release. Never mix two installations implicitly.
    template<class ValidCar>
    ReleaseChoice ChooseRelease(std::vector<std::string> cars, std::vector<std::string> tracks,
                                std::string const &car, std::string const &track, ValidCar valid) {
        auto hidden = [](auto const &id) { return id.empty() || id.front() == '.'; };
        std::erase_if(tracks, hidden);
        std::erase_if(cars, [&](auto const &id) {
            return hidden(id) || id.starts_with("traffic") || id == "knoc";
        });
        if (tracks.empty() || cars.empty()) return {};
        auto prefer = [](auto &items, auto const &preferred) {
            std::sort(items.begin(), items.end());
            auto pos = std::find(items.begin(), items.end(), preferred);
            if (pos != items.end()) std::rotate(items.begin(), pos, pos + 1);
        };
        prefer(cars, car);
        prefer(tracks, track);
        auto found = std::find_if(cars.begin(), cars.end(), valid);
        if (found == cars.end()) return {};
        return {*found, tracks.front()};
    }
}
