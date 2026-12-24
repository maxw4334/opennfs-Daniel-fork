#pragma once
#include "../Input/MenuPad.h"
#include "../Race/Replay/Library.h"
#include <cmath>
#include <imgui.h>
#include <optional>
#include <string>

namespace OpenNFS {
    // Asks for a name. It opens with one already filled in, so a pad player only has to press A; the first key typed
    // replaces it, as with selected text.
    class NameBox {
      public:
        void Open(std::string name) { m_text = std::move(name); m_text.resize(std::min(m_text.size(), Replay::Library::LongestName)); m_open = m_fresh = true; m_first = true; }
        void Close() { m_open = false; }
        [[nodiscard]] bool IsOpen() const { return m_open; }

        // The name, once it is confirmed.
        std::optional<std::string> Draw(char const *title, char const *action, MenuActions const &pad, bool escape) {
            auto &io = ImGui::GetIO();
            float const scale = std::min(io.DisplaySize.x / 1280.f, io.DisplaySize.y / 720.f);
            if (!m_open || scale <= 0) return {};
            // The key or click that opened it is not part of the name.
            if (!m_first) {
                for (ImWchar const c : io.InputQueueCharacters) {
                    if (c < 32 || c > 126) continue; // what the game's font can show
                    if (m_fresh) m_text.clear();
                    m_fresh = false;
                    if (m_text.size() < Replay::Library::LongestName) m_text += char(c);
                }
                if (ImGui::IsKeyPressed(ImGuiKey_Backspace)) {
                    if (m_fresh || io.KeyCtrl) m_text.clear();
                    else if (!m_text.empty()) m_text.pop_back();
                    m_fresh = false;
                }
                if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) || ImGui::IsKeyPressed(ImGuiKey_RightArrow) || ImGui::IsKeyPressed(ImGuiKey_End)) m_fresh = false;
            }
            auto &draw = *ImGui::GetForegroundDrawList();
            auto *font = ImGui::GetFont();
            auto const pt = [&](float x, float y) { return ImVec2(io.DisplaySize.x * .5f + (x - 270) * scale, io.DisplaySize.y * .5f + (y - 90) * scale); };
            auto const text = [&](float x, float y, float size, ImU32 colour, std::string const &line, float align = 0.f) {
                auto at = pt(x, y);
                float const wide = font->CalcTextSizeA(size * scale, 1e6f, 0, line.c_str()).x;
                at.x -= wide * align;
                draw.AddText(font, size * scale, at, colour, line.c_str());
                return wide / scale;
            };
            constexpr auto gold = IM_COL32(226, 216, 16, 255), pale = IM_COL32(205, 205, 205, 255);
            draw.AddRectFilled({0, 0}, io.DisplaySize, IM_COL32(0, 0, 0, 110));
            draw.AddRectFilled(pt(0, 0), pt(540, 180), IM_COL32(12, 13, 18, 245), 8 * scale);
            text(24, 18, 22, gold, title);
            draw.AddRectFilled(pt(24, 58), pt(516, 94), IM_COL32(32, 34, 43, 255), 4 * scale);
            if (m_fresh && !m_text.empty())
                draw.AddRectFilled(pt(32, 63), pt(40 + font->CalcTextSizeA(18 * scale, 1e6f, 0, m_text.c_str()).x / scale, 89), IM_COL32(40, 84, 160, 255));
            float const wide = text(36, 67, 18, IM_COL32_WHITE, m_text);
            if (!m_fresh && std::fmod(ImGui::GetTime(), 1.) < .55) draw.AddRectFilled(pt(37 + wide, 65), pt(39 + wide, 87), IM_COL32_WHITE);
            auto const button = [&](float at, std::string const &label, bool lit) {
                auto const a = pt(at, 112), b = pt(at + 110, 146);
                bool const hover = ImGui::IsMouseHoveringRect(a, b, false);
                draw.AddRectFilled(a, b, lit ? gold : hover ? IM_COL32(58, 62, 74, 255) : IM_COL32(28, 30, 38, 255), 4 * scale);
                text(at + 55, 120, 17, lit ? IM_COL32(8, 8, 8, 255) : pale, label, .5f);
                return hover && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
            };
            auto name = m_text;
            while (!name.empty() && name.back() == ' ') name.pop_back();
            while (!name.empty() && name.front() == ' ') name.erase(name.begin());
            bool yes = button(286, action, !name.empty()), no = button(406, "Cancel", false);
            text(24, 156, 11, pale, std::string("Type a name     Enter/A  ") + action + "     Esc/B  Cancel");
            if (!m_first) {
                yes |= ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) || pad.accept;
                no |= escape || ImGui::IsKeyPressed(ImGuiKey_Escape, false) || pad.back;
            } else yes = no = false;
            m_first = false;
            if (no) { m_open = false; return {}; }
            if (!yes || name.empty()) return {};
            m_open = false;
            return name;
        }

      private:
        std::string m_text;
        bool m_open{}, m_fresh{}, m_first{};
    };
}
