#pragma once
#include "../UI/NameBox.h"
#include <algorithm>
#include <string>
#include <vector>

namespace OpenNFS {
    // What was found in "discs" at this start, over the menu until dismissed.
    class ImportNotice {
      public:
        void Draw(std::vector<std::string> &lines, MenuActions const &pad) {
            auto &io = ImGui::GetIO();
            float const scale = std::min(io.DisplaySize.x / 1280.f, io.DisplaySize.y / 720.f);
            if (scale <= 0) return;
            auto &draw = *ImGui::GetForegroundDrawList();
            auto *font = ImGui::GetFont();
            constexpr float Wide = 760.f, Text = 17.f, Gap = 12.f;
            float height = 118.f;
            for (auto const &line : lines) height += font->CalcTextSizeA(Text * scale, 1e6f, (Wide - 48) * scale, line.c_str()).y / scale + Gap;
            auto const pt = [&](float x, float y) { return ImVec2(io.DisplaySize.x * .5f + (x - Wide * .5f) * scale, io.DisplaySize.y * .5f + (y - height * .5f) * scale); };
            draw.AddRectFilled({0, 0}, io.DisplaySize, IM_COL32(0, 0, 0, 170));
            draw.AddRectFilled(pt(0, 0), pt(Wide, height), IM_COL32(20, 22, 28, 255), 8 * scale);
            draw.AddText(font, 22 * scale, pt(24, 18), IM_COL32(226, 216, 16, 255), "Game files");
            float y = 56;
            for (auto const &line : lines) {
                draw.AddText(font, Text * scale, pt(24, y), IM_COL32(240, 240, 236, 255), line.c_str(), nullptr, (Wide - 48) * scale);
                y += font->CalcTextSizeA(Text * scale, 1e6f, (Wide - 48) * scale, line.c_str()).y / scale + Gap;
            }
            auto const a = pt(Wide - 134, height - 52), b = pt(Wide - 24, height - 16);
            draw.AddRectFilled(a, b, IM_COL32(226, 216, 16, 255), 4 * scale);
            draw.AddText(font, 17 * scale, {a.x + 43 * scale, a.y + 9 * scale}, IM_COL32(8, 8, 8, 255), "OK");
            bool const click = ImGui::IsMouseHoveringRect(a, b, false) && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
            if (m_shown && (click || pad.accept || pad.back || ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) ||
                            ImGui::IsKeyPressed(ImGuiKey_Space, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)))
                lines.clear();
            m_shown = true;
        }

      private:
        bool m_shown{};
    };
}
