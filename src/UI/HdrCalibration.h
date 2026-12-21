#pragma once
#include "../Config.h"
#include "../Input/MenuPad.h"
#include "../Renderer/HdrOutput.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <imgui.h>
#include <string>

namespace OpenNFS {
    // Full-screen page with a slider and a test pattern for each HDR level. Covers whatever is behind it with black,
    // since the black-level pattern needs a dark screen.
    class HdrCalibration {
        bool m_open{}, m_dragging{};
        int m_selected{};
      public:
        void Open() { m_open = true; m_dragging = false; m_selected = 0; }
        void Close() { m_open = false; }
        [[nodiscard]] bool IsOpen() const { return m_open; }

        void Select(int row) { m_selected = row; }
        void Draw(MenuActions pad) {
            if (!m_open) return;
            auto &io = ImGui::GetIO();
            float const scale = std::min(io.DisplaySize.x / 640.f, io.DisplaySize.y / 480.f);
            if (scale <= 0) return;
            auto &gfx = Config::get().graphics;
            auto &draw = *ImGui::GetForegroundDrawList();
            auto pt = [&](float x, float y) { return ImVec2{io.DisplaySize.x * .5f + x * scale, io.DisplaySize.y * .5f + (y - 240) * scale}; };
            auto text = [&](float x, float y, float size, ImU32 ink, std::string const &s, bool right = false) {
                auto *font = ImGui::GetFont();
                auto at = pt(x, y);
                if (right) at.x -= font->CalcTextSizeA(size * scale, io.DisplaySize.x, 0, s.c_str()).x;
                draw.AddText(font, size * scale, at, ink, s.c_str());
            };
            // Dim ink: bright text beside the black pattern would spoil the eye's view of it.
            constexpr auto gold = IM_COL32(214, 172, 66, 255), pale = IM_COL32(158, 172, 192, 255), blue = IM_COL32(48, 108, 172, 255);
            draw.AddRectFilled({0, 0}, io.DisplaySize, IM_COL32(0, 0, 0, 255));
            text(-280, 24, 22, gold, "HDR calibration");
            bool const active = HdrOutput::Active();
            text(280, 30, 13, pale, active ? "HDR on" : gfx.hdr ? "Windows HDR is off" : "HDR is off in the game", true);

            constexpr int Rows = 5;
            auto key = [](ImGuiKey k) { return ImGui::IsKeyPressed(k); };
            if (pad.up || key(ImGuiKey_UpArrow)) m_selected = (m_selected + Rows - 1) % Rows;
            if (pad.down || key(ImGuiKey_DownArrow)) m_selected = (m_selected + 1) % Rows;
            int const step = int(pad.right || key(ImGuiKey_RightArrow)) - int(pad.left || key(ImGuiKey_LeftArrow));
            bool const accept = pad.accept || ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_Space, false);
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) m_dragging = false;

            auto const now = HdrOutput::Current(), reported = HdrOutput::Reported();
            auto over = [&](int id, float y) {
                auto const a = pt(-280, y), b = pt(280, y + 34);
                bool const hover = !m_dragging && ImGui::IsMouseHoveringRect(a, b, false);
                if (hover && (io.MouseDelta.x || io.MouseDelta.y || ImGui::IsMouseClicked(ImGuiMouseButton_Left))) m_selected = id;
                draw.AddRectFilled(a, b, m_selected == id ? IM_COL32(34, 40, 52, 255) : IM_COL32(14, 17, 23, 255), 3 * scale);
                return hover && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
            };
            // value: the stored setting. shown: what is in use, which differs while the setting follows Windows.
            auto slider = [&](int id, char const *name, int &value, int shown, int low, int high, int grain, std::string const &label) {
                float const y = 268.f + 38 * id;
                bool const click = over(id, y);
                text(-268, y + 9, 15, m_selected == id ? gold : pale, name);
                text(268, y + 9, 15, pale, label, true);
                float const from = pt(-130, 0).x, to = pt(105, 0).x, middle = pt(0, y + 17).y;
                float const at = from + (to - from) * std::clamp(float(shown - low) / float(high - low), 0.f, 1.f);
                draw.AddRectFilled({from, middle - 2 * scale}, {to, middle + 2 * scale}, IM_COL32(52, 58, 70, 255));
                draw.AddRectFilled({from, middle - 2 * scale}, {at, middle + 2 * scale}, blue);
                draw.AddCircleFilled({at, middle}, 6 * scale, pale);
                if (click && io.MousePos.x >= from - 8 * scale && io.MousePos.x <= to + 8 * scale) m_dragging = true;
                if (m_selected != id) return;
                if (m_dragging) {
                    float const share = std::clamp((io.MousePos.x - from) / (to - from), 0.f, 1.f);
                    value = low + int(std::lround(share * float(high - low) / float(grain))) * grain;
                } else if (step) value = std::clamp((shown + step * grain) / grain * grain, low, high);
            };
            auto nits = [](float level, bool followed) { return std::to_string(int(std::lround(level))) + " nits" + (followed ? " (Windows)" : ""); };
            int const selected = m_selected;
            slider(0, "Peak brightness", gfx.hdrPeak, int(now.peak), 250, 4000, 25, nits(now.peak, !gfx.hdrPeak));
            slider(1, "Paper white", gfx.hdrPaperWhite, int(now.paperWhite), 80, 500, 5, nits(now.paperWhite, !gfx.hdrPaperWhite));
            slider(2, "Black level", gfx.hdrBlack, gfx.hdrBlack, -10, 10, 1, (gfx.hdrBlack > 0 ? "+" : "") + std::to_string(gfx.hdrBlack));
            bool reset = over(3, 268 + 38 * 3), done = over(4, 268 + 38 * 4);
            text(-268, 268 + 38 * 3 + 9, 15, m_selected == 3 ? gold : pale, "Reset to what Windows reports");
            text(268, 268 + 38 * 3 + 9, 13, pale, nits(reported.peak, false) + " / " + nits(reported.paperWhite, false), true);
            text(-268, 268 + 38 * 4 + 9, 15, m_selected == 4 ? gold : pale, "Done");
            if (accept) (m_selected == 3 ? reset : done) |= m_selected >= 3;
            if (reset) gfx.hdrPeak = gfx.hdrPaperWhite = gfx.hdrBlack = 0;

            constexpr std::array<char const *, 3> hints{
                "Raise it until the square just disappears into the white around it.",
                "The page should look like paper in a lit room: white, never glaring.",
                "Lower it until the first bar just disappears and the second barely shows."};
            int const shown = std::min(selected, 2);
            if (active) {
                text(-280, 54, 13, pale, hints[shown]);
                // Peak: about a tenth of the screen, since OLED screens dim larger white areas.
                float const half = shown == 0 ? 90.f : 210.f;
                auto const a = pt(-half, 76), b = pt(half, 256);
                HdrOutput::ShowPattern(HdrOutput::Pattern(shown + 1), a.x / io.DisplaySize.x, a.y / io.DisplaySize.y,
                                       b.x / io.DisplaySize.x, b.y / io.DisplaySize.y);
            } else text(-280, 120, 15, pale, "The test patterns need HDR: switch it on in Windows' display settings\n(Windows key + Alt + B) and in the game's Graphics page.");
            if (done || pad.back || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) Close();
        }
    };
}
