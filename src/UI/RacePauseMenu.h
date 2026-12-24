#pragma once
#include "../Camera/DrivingView.h"
#include "../Config.h"
#include "../Input/MenuPad.h"
#include "HdrCalibration.h"
#include <imgui.h>

namespace OpenNFS {
    class RacePauseMenu {
        enum class Page { Main, Graphics, Audio, Controls, Cameras, Hud, Restart, Quit };
        Page page{Page::Main};
        int selected{};
        int dragging{-1};
        bool offersReplay{};
        HdrCalibration calibration;
        void Open(Page next) {
            dragging = -1;
            page = next;
            selected = 0;
        }
      public:
        enum class Action { None, Continue, Restart, Quit, Replay };
        void Reset() { calibration.Close(); Open(Page::Main); }
        bool Back() {
            if (calibration.IsOpen()) { calibration.Close(); return false; }
            if (page == Page::Main) return true;
            dragging = -1;
            selected = static_cast<int>(page) + int(offersReplay);
            page = Page::Main;
            return false;
        }

        Action Draw(ParamData &params, DrivingView &view, MenuActions pad, bool replay = false) {
            offersReplay = replay;
            auto &io = ImGui::GetIO();
            float const scale = std::min(io.DisplaySize.x / 640.f, io.DisplaySize.y / 480.f);
            if (scale <= 0) return Action::None;
            if (calibration.IsOpen()) { calibration.Draw(pad); return Action::None; }
            if (pad.back && Back()) return Action::Continue;
            auto &cfg = Config::get();
            auto &hud = cfg.display;
            auto &gfx = cfg.graphics;
            constexpr char const *titles[]{"Paused", "Graphics", "Audio", "Controls", "Camera", "Heads Up Display",
                                           "Restart this race?", "Leave this race?"};
            constexpr char const *views[]{"Cockpit", "Near", "Far", "Orbit"};
            constexpr char const *styles[]{"Automatic", "NFS III", "High Stakes", "Off"};
            bool const confirm = page == Page::Restart || page == Page::Quit;
            int const counts[]{8 + int(replay), 9, 3, 1, 2, 7, 2, 2};
            int const count = counts[static_cast<int>(page)];
            auto key = [](ImGuiKey k) { return ImGui::IsKeyPressed(k); };
            if (pad.up || key(ImGuiKey_UpArrow)) selected = (selected + count - 1) % count;
            if (pad.down || key(ImGuiKey_DownArrow)) selected = (selected + 1) % count;
            bool const accept = pad.accept || ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                                ImGui::IsKeyPressed(ImGuiKey_Space, false);
            int const step = int(pad.right || key(ImGuiKey_RightArrow)) - int(pad.left || key(ImGuiKey_LeftArrow));

            // The dashboard font may be absent on PS1-only installs. Use one
            // ImGui draw list for both the panel and the scalable text.
            auto &draw = *ImGui::GetForegroundDrawList();
            auto pt = [&](float x, float y) {
                return ImVec2{io.DisplaySize.x * .5f + x * scale, io.DisplaySize.y * .5f + (y - 240) * scale};
            };
            auto text = [&](float x, float y, float size, ImU32 ink, std::string const &s, bool right = false) {
                auto *font = ImGui::GetFont();
                auto pos = pt(x, y);
                if (right) pos.x -= font->CalcTextSizeA(size * scale, io.DisplaySize.x, 0, s.c_str()).x;
                draw.AddText(font, size * scale, pos, ink, s.c_str());
            };
            constexpr auto gold = IM_COL32(255, 209, 81, 255);
            constexpr auto pale = IM_COL32(192, 215, 245, 255);
            draw.AddRectFilled({0,0}, io.DisplaySize, IM_COL32(0, 5, 18, 100));
            draw.AddRectFilled(pt(-180, 45), pt(180, 435), IM_COL32(8, 17, 38, 242), 8 * scale);
            text(-160, 60, 24, gold, titles[static_cast<int>(page)]);
            text(-160, 405, 11, pale, "Up/Down  Move     Left/Right  Adjust     Enter/A  Select");
            int index = 0;
            auto row = [&](char const *label, std::string value = {}) {
                int const id = index++;
                float const pitch = count == 9 ? 33.5f : 37.f; // nine rows have to fit
                float const y = 99.f + pitch * (id + (page == Page::Controls ? 7 : 0));
                auto const a = pt(-163, y), b = pt(163, y + pitch - 5);
                bool const hover = ImGui::IsMouseHoveringRect(a, b, false);
                bool const click = hover && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
                if (click || (hover && (io.MouseDelta.x || io.MouseDelta.y))) selected = id;
                bool const active = id == selected;
                draw.AddRectFilled(a, b, active ? gold : IM_COL32(30, 48, 81, 255), 3 * scale);
                auto const ink = active ? IM_COL32(9, 20, 41, 255) : IM_COL32_WHITE;
                float const inset = (pitch - 21) * .5f;
                text(-152, y + inset, 16, ink, label);
                text(152, y + inset, 16, active ? ink : pale, value, true);
                return click || (active && accept);
            };
            auto adjust = [&](char const *label, std::string const &value) {
                bool const clicked = row(label, value);
                return selected == index - 1 && step ? step : int(clicked);
            };
            auto toggle = [&](char const *name, bool &value) {
                if (adjust(name, value ? "On" : "Off")) value = !value;
            };
            if (page == Page::Main) {
                if (row("Continue")) return Action::Continue;
                if (replay && row("Instant replay")) return Action::Replay;
                for (int i = 1; i <= 7; ++i)
                    if (row(i == 6 ? "Restart" : i == 7 ? "Quit race" : titles[i], ">")) {
                        Open(static_cast<Page>(i));
                        return Action::None;
                    }
                return Action::None;
            }
            if (confirm) {
                if (row("No")) Back();
                else if (row("Yes")) return page == Page::Restart ? Action::Restart : Action::Quit;
                return Action::None;
            }
            switch (page) {
            case Page::Graphics: {
                toggle("VSync", gfx.vsync);
                auto const &caps = GraphicsOptions::caps;
                int const n = static_cast<int>(caps.size());
                int const delta = adjust("Frame cap", gfx.fps ? std::to_string(gfx.fps) + " FPS" : "Unlimited");
                if (delta) gfx.fps = caps[(GraphicsOptions::Index(caps, gfx.fps) + delta + n) % n];
                toggle("HDR", gfx.hdr);
                if (row("HDR calibration", HdrOutput::Active() ? ">" : HdrOutput::Status())) calibration.Open();
                constexpr char const *nights[]{"Original", "Dark", "Darkest"};
                if (int const change = adjust("Night", nights[gfx.night])) gfx.night = (gfx.night + change + 3) % 3;
                toggle("Classic lighting", params.useClassicGraphics);
                toggle("Sky", params.drawSkydome);
                toggle("Skid marks", params.drawSkidMarks);
                break;
            }
            case Page::Audio: {
                auto volume = [&](char const *name, auto &v) {
                    int const percent = int(std::lround(v * 100));
                    int const id = index;
                    float const y = 99.f + 37 * id;
                    bool const clicked = row(name, std::to_string(percent) + "%");
                    auto const start = pt(-35, y + 14);
                    auto const end = pt(89, y + 18);
                    draw.AddRectFilled(start, end, IM_COL32(8, 14, 32, 255));
                    float const fraction = static_cast<float>(v);
                    draw.AddRectFilled(start, pt(-35 + 124 * fraction, y + 18), IM_COL32(70, 160, 255, 255));
                    draw.AddCircleFilled(pt(-35 + 124 * fraction, y + 16), 5 * scale, IM_COL32_WHITE);
                    if (clicked && io.MousePos.x >= start.x - 5 * scale) dragging = id;
                    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) dragging = -1;
                    if (dragging == id)
                        v = std::clamp((io.MousePos.x - start.x) / (end.x - start.x), 0.f, 1.f);
                    else if (selected == id && step)
                        v = std::clamp(percent + 5 * step, 0, 100) / 100.f;
                };
                volume("Music", cfg.audio.musicVolume);
                volume("Effects", cfg.audio.effectsVolume);
                break;
            }
            case Page::Controls:
                text(-155, 104, 13, pale,
                     "W / S   Accelerate / brake\nA / D   Steer     R   Reverse\nSpace   Handbrake\n[ / ]   Shift down / up\nBackspace / Select   Reset car\n"
                     "H / L3   Horn     L / R3   Lights\nC / Y   Camera\nV / D-pad Left   Hold to look behind\nTab   Map     Keypad +/-   Zoom\n"
                     "Esc / Start   Pause or back\nF1   Debug controls     F3   Frame rate");
                break;
            case Page::Cameras: {
                int const delta = adjust("View", views[static_cast<int>(view)]);
                if (delta) view = DrivingView((static_cast<int>(view) + delta + 4) % 4);
                break;
            }
            case Page::Hud: {
                int const choice = hud.HudChoice();
                if (int delta = adjust("Style", styles[choice])) hud.SetHudChoice((choice + delta + 4) % 4);
                toggle("Analog gauges", hud.analogHud);
                toggle("Rear view mirror", hud.rearViewMirror);
                toggle("Metric", hud.metricHud);
                toggle("Map", params.drawMinimap);
                toggle("Legacy map", hud.legacyMinimap);
                constexpr char const *overlays[]{"Off", "FPS", "Full"};
                if (int const change = adjust("Frame rate (F3)", overlays[hud.performance])) hud.performance = (hud.performance + change + 3) % 3;
                break;
            }
            default: break;
            }
            if (row("Back")) Back();
            return Action::None;
        }
    };
}
