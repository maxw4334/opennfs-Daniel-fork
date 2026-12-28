#pragma once
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <glm/vec4.hpp>
#include <map>
#include <string>

#include "../Entities/TrackLight.h"

namespace LibOpenNFS::Shared {
    struct TrackGlow {
        glm::vec4 colour{};
        float size{}; // Metres; zero switches the lamp off.
    };
    // [track glows] in a High Stakes tr.ini: every track has its own lamps for each time of day and weather,
    // glowN=[alpha,red,green,blue], blinking, period, phase, size
    inline std::map<unsigned, TrackGlow> ReadTrackGlows(std::istream &input) {
        std::map<unsigned, TrackGlow> glows;
        std::string line;
        bool section = false;
        while (std::getline(input, line)) {
            if (auto const start = line.find_first_not_of(" \t"); start != std::string::npos && line[start] == '[')
                section = line.find("[track glows]") != std::string::npos;
            if (!section) continue;
            unsigned index, blinking, period, phase;
            float a, r, g, b, size;
            if (std::sscanf(line.c_str(), " glow%u=[%f,%f,%f,%f], %u, %u, %u, %f", &index, &a, &r, &g, &b, &blinking, &period, &phase, &size) == 9)
                glows[index] = {glm::vec4(r, g, b, a) / 255.f, size};
        }
        return glows;
    }
    // Lamps without an entry keep their usual look; those of size zero go.
    template<class Blocks> void ApplyTrackGlows(Blocks &blocks, std::map<unsigned, TrackGlow> const &glows) {
        for (auto &block : blocks) {
            std::erase_if(block.lights, [&](TrackLight const &light) {
                auto const glow = glows.find(light.nfsType);
                return glow != glows.end() && (glow->second.size <= 0.f || glow->second.colour.a <= 0.f);
            });
            for (auto &light : block.lights)
                if (auto const glow = glows.find(light.nfsType); glow != glows.end()) {
                    light.colour = glow->second.colour;
                    light.unknown4 = glow->second.size;
                }
        }
    }
}
