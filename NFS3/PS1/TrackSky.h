#pragma once
#include "../../NFS2/TrackSky.h"

namespace LibOpenNFS::NFS3::PS1 {
    inline Shared::TrackSky LoadSky(Track const &track) {
        auto path = std::filesystem::path(track.basePath);
        auto stem = path.filename().string();
        if (stem.starts_with("zzz")) stem.erase(0, 2);
        auto const values = NFS2::HorizonNumbers(path.parent_path() / (stem + ".hrz"));
        if (values.size() < 37) throw std::runtime_error("Truncated NFS3 PS1 horizon settings");
        Shared::TrackSky result;
        auto &h = result.horizon;
        auto colour = [&](unsigned offset) { return glm::vec3(values[offset], values[offset+1], values[offset+2]); };
        h.mirror = values[0] != 0;
        // The textured/gouraud flag describes the sky above the horizon,
        // not whether the eight horizon sectors exist (Aquatica uses zero).
        h.hasImage = true;
        h.rotationRadians = values[3] * std::numbers::pi_v<float> / 180.f;
        h.baseHeight = values[4]; h.gradientHeight = values[5]; h.gradientMiddle = 0;
        h.imageBottom = 0; h.imageTop = values[5];
        h.earthTop = h.earthBottom = colour(6);
        h.skyBottom = colour(9); h.oppositeSkyBottom = colour(12); h.skyTop = colour(15);
        if (h.gradientHeight <= 0) throw std::runtime_error("Invalid NFS3 PS1 horizon height");
        // PS1 horizon sectors are cropped to different heights. Align their
        // bottom edges, preserving transparent space above the skyline.
        unsigned const width = track.trackTextureAssets.at(0).width;
        unsigned height = 0;
        for (unsigned i = 0; i < 8; ++i) height = std::max(height, track.trackTextureAssets.at(i).height);
        auto &image = result.panorama;
        unsigned const panels = h.mirror ? 16 : 8;
        image.width = panels * width; image.height = height;
        image.rgba.resize(size_t(image.width) * height * 4);
        for (unsigned panel = 0; panel < panels; ++panel) {
            auto const &source = track.trackTextureAssets.at(panel < 8 ? panel : 15-panel);
            if (source.width != width) throw std::runtime_error("Inconsistent NFS3 PS1 horizon widths");
            for (unsigned y = 0; y < source.height; ++y)
                for (unsigned x = 0; x < width; ++x) {
                    auto const sourceX = panel < 8 ? x : width-1-x;
                    std::copy_n(source.data.data() + (size_t(y)*width+sourceX)*4, 4,
                        image.rgba.data() + ((size_t(y+height-source.height)*image.width)+panel*width+x)*4);
                }
        }
        // Textured sky (flag 1): the PS1 game tiles cloud textures over the sky dome.
        // They follow the eight horizon sectors in the track's texture bank.
        if (values[2] != 0 && track.trackTextureAssets.size() > 8) {
            auto const &tile = track.trackTextureAssets.at(8);
            if (tile.width > 0 && tile.height > 0 && tile.data.size() >= size_t(tile.width) * tile.height * 4) {
                result.clouds.width = tile.width;
                result.clouds.height = tile.height;
                result.clouds.rgba.assign(tile.data.begin(), tile.data.begin() + size_t(tile.width) * tile.height * 4);
                result.cloudSettings.format = Shared::CloudFormat::NFS3;
                result.cloudSettings.type = 1;
                // Behind and between the clouds, use the tile's own average colour, not the grey gouraud fallback.
                glm::vec3 sum{};
                for (size_t i = 0; i + 3 < result.clouds.rgba.size(); i += 4)
                    sum += glm::vec3(result.clouds.rgba[i], result.clouds.rgba[i + 1], result.clouds.rgba[i + 2]);
                glm::vec3 const average = sum / float(size_t(tile.width) * tile.height);
                h.skyTop = average;
                h.skyBottom = h.oppositeSkyBottom = glm::mix(average, glm::vec3(255.f), .25f);
            }
        }
        return result;
    }
}
