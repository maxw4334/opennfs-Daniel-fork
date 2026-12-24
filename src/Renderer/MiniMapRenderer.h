#pragma once

#include <algorithm>
#include <glm/glm.hpp>
#include <vector>

#include <optional>

#include "../Race/RaceStanding.h"
#include "../Scene/Track.h"
#include "MapDirection.h"
#include "Shaders/MiniMapShader.h"

namespace OpenNFS {
    class CarAgent;
    class MiniMapRenderer {
      public:
        explicit MiniMapRenderer() = default;
        ~MiniMapRenderer();
        void CycleMode() {
            m_mode = (m_mode + 1) % 4;
        }
        void Zoom(int direction) {
            m_zoom = std::clamp(m_zoom + direction, 1, 4);
        }
        void Render(std::shared_ptr<Track> const &track, std::vector<std::shared_ptr<CarAgent>> const &racers, int windowWidth,
                    int windowHeight, std::optional<RaceStanding> const &standing = {});

      private:
        void _Rescale();
        void DrawClassic(Track const &track, std::vector<std::shared_ptr<CarAgent>> const &racers, std::optional<RaceStanding> const &standing);
        OriginalMap m_original;
        unsigned m_mode{}; // Around the driver, whole corner, whole centre, hidden.
        int m_zoom{int(OriginalMap::DefaultZoom)};
        Track const *m_cachedTrack{};
        std::vector<glm::vec2> m_outline;
        glm::vec2 m_mapMinimum{}, m_mapMaximum{};

        static constexpr float kVehicleScale{40.f};
        static constexpr float kMinimapFraction{0.25f}; // 25% of smaller window dimension
        static constexpr int kMinimapPadding{100};      // Pixels from screen edge

        glm::mat4 projectionMatrix{};
        MiniMapShader m_miniMapShader;
        float left{0.f};
        float right{0.f};
        float bottom{0.f};
        float top{0.f};
    };
} // namespace OpenNFS
