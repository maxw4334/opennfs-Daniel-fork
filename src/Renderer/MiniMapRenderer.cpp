#include "MiniMapRenderer.h"
#include "MapDirection.h"

#include "../Config.h"
#include <GL/glew.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <imgui.h>
#include <limits>
#include <string>

#include "../Physics/Car.h"
#include "../Race/Agents/CarAgent.h"

namespace OpenNFS {
    void MiniMapRenderer::_Rescale() {
        // TODO: Need to calculate this from world-space track bounds
        left = -1000.f;
        right = 1000.f;
        bottom = -1000.f;
        top = 1000.f;
        projectionMatrix = glm::ortho(left, right, bottom, top, -1.0f, 1.0f);
    }

    MiniMapRenderer::~MiniMapRenderer() {
        m_miniMapShader.cleanup();
    }

    void MiniMapRenderer::Render(std::shared_ptr<Track> const &track, std::vector<std::shared_ptr<CarAgent>> const &racers,
                                 int windowWidth, int windowHeight, std::optional<RaceStanding> const &standing) {
        if (!Config::get().display.legacyMinimap) {
            DrawClassic(*track, racers, standing);
            return;
        }
        // Save current viewport
        GLint viewport[4];
        glGetIntegerv(GL_VIEWPORT, viewport);
        int const minimapSize = static_cast<int>(std::min(windowWidth, windowHeight) * kMinimapFraction);
        glViewport(kMinimapPadding, kMinimapPadding, minimapSize, minimapSize);

        this->_Rescale();

        m_miniMapShader.use();
        m_miniMapShader.loadProjectionMatrix(projectionMatrix);
        m_miniMapShader.loadColour(glm::vec3(1.f, 1.f, 1.f));

        glm::mat4 const rotationMat{glm::rotate(glm::mat4(1.f), glm::radians(270.f), glm::vec3(-1.0, 0.0, 0.0))};

        for (auto const &trackBlockEntities : track->perTrackblockEntities) {
            for (auto const &entity : trackBlockEntities) {
                if (entity->Type() != LibOpenNFS::EntityType::ROAD) {
                    continue;
                }
                m_miniMapShader.loadTransformationMatrix(rotationMat * entity->Model().ModelMatrix);
                m_miniMapShader.loadLayer(1);
                entity->Model().Render();
            }
        }

        for (auto &racer : racers) {
            if (racer->civilian) continue;
            m_miniMapShader.loadColour(racer->vehicle->vehicleState.colour);
            auto racerMatrix{
                glm::scale(rotationMat * racer->vehicle->carBodyModel.ModelMatrix, glm::vec3(kVehicleScale, kVehicleScale, kVehicleScale))};
            m_miniMapShader.loadTransformationMatrix(racerMatrix);
            m_miniMapShader.loadLayer(0);
            racer->vehicle->carBodyModel.Render();
        }

        m_miniMapShader.unbind();
        m_miniMapShader.HotReload();

        glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    }

    void MiniMapRenderer::DrawClassic(Track const &track, std::vector<std::shared_ptr<CarAgent>> const &racers,
                                      std::optional<RaceStanding> const &standing) {
        if (m_mode == 3 || track.Assets().virtualRoad.empty() || racers.empty())
            return;
        if (m_cachedTrack != &track) {
            m_outline.clear();
            for (auto const &row : track.Assets().virtualRoad)
                m_outline.emplace_back(row.position.x, row.position.z);
            m_mapMinimum = m_mapMaximum = m_outline.front();
            for (auto point : m_outline) {
                m_mapMinimum = glm::min(m_mapMinimum, point);
                m_mapMaximum = glm::max(m_mapMaximum, point);
            }
            m_original = OriginalMap(m_outline);
            m_cachedTrack = &track;
        }
        auto const display = ImGui::GetIO().DisplaySize;
        float const uiScale = std::min(display.x / 640.f, display.y / 480.f);
        bool const local = m_mode == 0, centred = m_mode == 2;
        // RacerRacerMap rectangle from the PC HUD layout. The full-track
        // overlay keeps the same aspect ratio, enlarged around screen centre.
        ImVec2 size = centred ? ImVec2(360.f * uiScale, 330.f * uiScale) : ImVec2(display.x * .15f, display.y * .275f);
        ImVec2 origin =
            centred ? ImVec2((display.x - size.x) * .5f, (display.y - size.y) * .5f) : ImVec2(display.x * .846875f, display.y * .608f);
        // The PlayStation game puts its map in a dark see-through box, measured from the owner's footage of it.
        bool const boxed = local && track.Assets().nfsVersion == NFSVersion::NFS_3_PS1;
        if (boxed) {
            size = {110.f * uiScale, 121.f * uiScale};
            origin = {display.x - 136.f * uiScale, display.y - 174.f * uiScale};
        }
        auto const &player = *racers.front()->vehicle;
        // From where the car is drawn, not from the race: a replay shows it elsewhere.
        auto const rowOf = [&](Car const &car) {
            auto const &rows = track.Assets().virtualRoad;
            std::size_t best = 0;
            float nearest = std::numeric_limits<float>::max();
            for (std::size_t i = 0; i < rows.size(); ++i) {
                auto const offset = rows[i].position - car.carBodyModel.position;
                if (float const away = glm::dot(offset, offset); away < nearest) { nearest = away; best = i; }
            }
            return best;
        };
        std::size_t const row = rowOf(player);
        glm::vec2 const centre =
            local ? glm::vec2(player.carBodyModel.position.x, player.carBodyModel.position.z) : (m_mapMinimum + m_mapMaximum) * .5f;
        glm::vec2 const up = OriginalMap::Up(m_outline, row);
        float const mapScale = local ? std::min(size.x, size.y) * .5f / m_original.radius * float(m_zoom)
                                     : std::min((size.x - 18 * uiScale) / std::max(1.f, m_mapMaximum.x - m_mapMinimum.x),
                                                (size.y - 18 * uiScale) / std::max(1.f, m_mapMaximum.y - m_mapMinimum.y));
        glm::vec2 const middle(origin.x + size.x * .5f, origin.y + size.y * (boxed ? .55f : .5f));
        auto project = [&](glm::vec2 point) {
            point = local ? OnMap(point - centre, up) : OnMap(point - centre);
            return ImVec2(middle.x + point.x * mapScale, middle.y - point.y * mapScale);
        };
        auto &draw = *ImGui::GetBackgroundDrawList();
        float const edge = 4.f * uiScale;
        if (boxed) {
            ImVec2 const end{origin.x + size.x, origin.y + size.y};
            draw.AddRectFilled(origin, end, IM_COL32(0, 0, 0, 120), 7 * uiScale);
            draw.AddRect({origin.x - edge * .5f, origin.y - edge * .5f}, {end.x + edge * .5f, end.y + edge * .5f}, IM_COL32(0, 0, 8, 255), 8 * uiScale, 0, edge);
        }
        draw.PushClipRect(origin, {origin.x + size.x, origin.y + size.y}, true);
        // The original's one-pixel white line at 640x480, with only a hair of shadow so that it can be seen over snow.
        float const pen = std::max(1.f, (boxed ? 1.8f : 1.1f) * uiScale);
        auto const stroke = [&](ImVec2 a, ImVec2 b) {
            if (boxed) { draw.AddLine(a, b, IM_COL32(255, 255, 255, 165), pen); return; }
            draw.AddLine({a.x + pen * .6f, a.y + pen * .6f}, {b.x + pen * .6f, b.y + pen * .6f}, IM_COL32(0, 0, 0, 110), pen);
            draw.AddLine(a, b, IM_COL32_WHITE, pen);
        };
        for (std::size_t i = 0; i < m_original.line.size(); ++i)
            stroke(project(m_original.line[i]), project(m_original.line[(i + 1) % m_original.line.size()]));
        // The start line, ten pixels to either side.
        if (!boxed) {
            auto const at = project(m_outline.front());
            auto const way = project(m_outline.front() + OriginalMap::Up(m_outline, 0) * 100.f);
            glm::vec2 across(at.y - way.y, way.x - at.x);
            if (float const length = glm::length(across); length > .001f) {
                across *= 10.f * uiScale / length;
                stroke({at.x - across.x, at.y - across.y}, {at.x + across.x, at.y + across.y});
            }
        }
        // Balls, like the original's: 14 pixels for the driver, on top, and 10 for the rest.
        auto const ball = [&](ImVec2 at, float across, glm::vec3 colour, float alpha = 1.f) {
            float const r = across * .5f * uiScale;
            auto const shade = [&](float k, float white) {
                glm::vec3 const c = glm::mix(colour * k, glm::vec3(1.f), white);
                return ImGui::ColorConvertFloat4ToU32({c.r, c.g, c.b, alpha});
            };
            draw.AddCircleFilled(at, r, shade(.35f, 0.f));
            draw.AddCircleFilled({at.x - r * .06f, at.y - r * .06f}, r * .86f, shade(.75f, 0.f));
            draw.AddCircleFilled({at.x - r * .16f, at.y - r * .16f}, r * .62f, shade(1.f, 0.f));
            draw.AddCircleFilled({at.x - r * .3f, at.y - r * .3f}, r * .24f, shade(1.f, .6f));
        };
        auto const place = [&](CarAgent const &racer) {
            auto const &at = racer.vehicle->carBodyModel.position;
            return project({at.x, at.z});
        };
        // Police with their lights on flash red and blue, larger and see-through, neighbours in turn.
        int const beat = int(ImGui::GetTime() * 2.);
        for (std::size_t i = racers.size(); i-- > 0;) {
            auto const &racer = *racers[i];
            if (racer.civilian) continue;
            auto const &state = racer.vehicle->vehicleState;
            glm::vec3 const paint = OriginalMap::Dot({state.colour.r, state.colour.g, state.colour.b});
            if (boxed) { // everyone but the driver is a square; all have a black edge
                auto const at = place(racer);
                if (!i) {
                    draw.AddCircleFilled(at, 8.f * uiScale, IM_COL32(0, 0, 8, 255));
                    ball(at, 12.5f, paint);
                    continue;
                }
                glm::vec3 const ink = !state.emergencyLights ? paint : (beat + int(i)) % 2 ? glm::vec3(0, 0, 1) : glm::vec3(1, 0, 0);
                auto const square = [&](float half, ImU32 colour) {
                    draw.AddRectFilled({at.x - half * uiScale, at.y - half * uiScale}, {at.x + half * uiScale, at.y + half * uiScale}, colour);
                };
                square(6.5f, IM_COL32(0, 0, 8, 255));
                square(4.5f, ImGui::ColorConvertFloat4ToU32({ink.r, ink.g, ink.b, 1.f}));
                continue;
            }
            if (i && state.emergencyLights)
                ball(place(racer), 22.f, (beat + int(i)) % 2 ? glm::vec3(0, 0, .97f) : glm::vec3(.97f, 0, 0), .5f);
            else ball(place(racer), i ? 10.f : 14.f, paint);
        }
        draw.PopClipRect();
        if (!boxed || !standing || standing->position < 1) return;
        auto *font = ImGui::GetFont();
        // The position on the lower edge, black round the letters like the original's.
        auto const print = [&](std::string const &line, float x, float y, float height, ImU32 colour, bool outlined) {
            float const wide = font->CalcTextSizeA(height * uiScale, FLT_MAX, 0, line.c_str()).x;
            ImVec2 const at(x - wide, y);
            if (outlined)
                for (int k = 0; k < 8; ++k)
                    draw.AddText(font, height * uiScale, {at.x + std::cos(float(k) * .785f) * 2 * uiScale, at.y + std::sin(float(k) * .785f) * 2 * uiScale}, IM_COL32(0, 0, 0, 255), line.c_str());
            draw.AddText(font, height * uiScale, at, colour, line.c_str());
        };
        print(std::to_string(standing->position) + "/" + std::to_string(standing->fieldSize), origin.x + size.x - 6 * uiScale,
              origin.y + size.y - 14 * uiScale, 26.f, IM_COL32(235, 235, 235, 255), true);
        // The header names who is next ahead; in the lead, in red, whoever is right behind.
        int const count = int(m_outline.size());
        std::string name;
        int closest = count;
        bool const leading = standing->position == 1;
        for (std::size_t i = 1; i < racers.size() && i < std::size_t(standing->fieldSize); ++i) {
            int ahead = (int(rowOf(*racers[i]->vehicle)) - int(row) + count) % count;
            if (ahead > count / 2) ahead -= count;
            int const away = leading ? -ahead : ahead;
            if (away >= 0 && away < (leading ? 12 : closest)) { closest = away; name = racers[i]->name; }
        }
        if (name.empty()) return;
        while (name.size() > 3 && font->CalcTextSizeA(14 * uiScale, FLT_MAX, 0, name.c_str()).x > size.x - 12 * uiScale) name.pop_back();
        draw.AddRectFilled(origin, {origin.x + size.x, origin.y + 16 * uiScale}, IM_COL32(0, 0, 8, 255));
        print(name, origin.x + (size.x + font->CalcTextSizeA(14 * uiScale, FLT_MAX, 0, name.c_str()).x) * .5f, origin.y + .5f * uiScale, 14.f, leading ? IM_COL32(255, 30, 20, 255) : IM_COL32(230, 230, 230, 255), false);
    }
} // namespace OpenNFS
