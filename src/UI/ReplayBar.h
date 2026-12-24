#pragma once
#include "../Input/MenuPad.h"
#include "../Race/Replay/Recording.h"
#include "NameBox.h"
#include <cstdio>
#include <imgui.h>
#include <optional>
#include <string>

namespace OpenNFS {
    // The replay's controls: mouse, keyboard and pad. After a few quiet seconds only the original's little strip stays
    // (eject, pause, speed, and a yellow camera with its number).
    class ReplayBar {
      public:
        struct Orders {
            bool play{}, forward{}, rewind{}, camera{}, leave{};
            int speed{}, car{};
            std::optional<double> seek;
            std::optional<std::string> save; // under this name
            bool pause{}, typing{};
        };
        struct Pad { MenuActions menu; bool camera{}; int car{}; bool escape{}; };

        Orders Draw(Replay::Playhead const &tape, std::string const &car, char const *view, int viewNumber, std::string const &nameToOffer,
                    Pad const &pad, float seconds) {
            Orders orders;
            auto &io = ImGui::GetIO();
            float const scale = std::min(io.DisplaySize.x / 1280.f, io.DisplaySize.y / 720.f);
            if (scale <= 0) return orders;
            m_said = std::max(0.f, m_said - seconds);
            if (m_said > 0) Message(scale);
            if (m_name.IsOpen()) { // typing: no other key means anything
                orders.typing = true;
                orders.save = m_name.Draw("Save replay", "Save", pad.menu, pad.escape);
                return orders;
            }
            auto const key = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, false); };
            orders.play = key(ImGuiKey_Space) || key(ImGuiKey_Enter) || pad.menu.accept;
            orders.rewind = key(ImGuiKey_LeftArrow) || pad.menu.left;
            orders.forward = key(ImGuiKey_RightArrow) || pad.menu.right;
            orders.speed = int(key(ImGuiKey_UpArrow) || pad.menu.up) - int(key(ImGuiKey_DownArrow) || pad.menu.down);
            orders.camera = key(ImGuiKey_C) || pad.camera;
            orders.car = pad.car;
            orders.leave = pad.menu.back;
            bool const offers = !nameToOffer.empty();
            bool save = offers && key(ImGuiKey_S);
            bool const touched = orders.play || orders.rewind || orders.forward || orders.speed || orders.camera || orders.car ||
                                 io.MouseDelta.x != 0 || io.MouseDelta.y != 0 || ImGui::IsMouseDown(ImGuiMouseButton_Left);
            m_quiet = touched || tape.Paused() ? 0.f : m_quiet + seconds;
            float const shown = m_dragging ? 1.f : std::clamp((3.5f - m_quiet) * 2.f, 0.f, 1.f);
            if (shown < 1.f) Strip(tape, viewNumber, scale, 1.f - shown);
            if (save) Ask(orders, nameToOffer);
            if (shown <= 0 || save) return orders;

            auto &draw = *ImGui::GetForegroundDrawList();
            auto *font = ImGui::GetFont();
            auto const ink = [&](int r, int g, int b, float a = 1.f) { return IM_COL32(r, g, b, int(255 * a * shown)); };
            // Clear of the map on the right.
            float const width = 850.f, left = std::min((io.DisplaySize.x / scale - width) * .5f, io.DisplaySize.x / scale - 212.f - width), top = io.DisplaySize.y / scale - 210.f;
            auto const pt = [&](float x, float y) { return ImVec2((left + x) * scale, (top + y) * scale); };
            auto const text = [&](float x, float y, float size, ImU32 colour, std::string const &line, float align = 0.f) {
                auto at = pt(x, y);
                at.x -= font->CalcTextSizeA(size * scale, 1e6f, 0, line.c_str()).x * align;
                draw.AddText(font, size * scale, at, colour, line.c_str());
            };
            draw.AddRectFilled(pt(0, 0), pt(width, 100), ink(6, 6, 10, .8f), 8 * scale);
            auto const gold = ink(226, 216, 16), pale = ink(205, 205, 205);

            // The time line. Click or drag to go anywhere.
            float const from = 70.f, to = width - 70.f, line = 20.f;
            double const length = std::max(.01, tape.End() - tape.Begin());
            float const x = from + float((tape.Time() - tape.Begin()) / length) * (to - from);
            draw.AddRectFilled(pt(from, line - 3), pt(to, line + 3), ink(60, 62, 70), 3 * scale);
            draw.AddRectFilled(pt(from, line - 3), pt(x, line + 3), gold, 3 * scale);
            draw.AddCircleFilled(pt(x, line), 7 * scale, ink(255, 255, 255));
            auto const clock = [](double t) {
                char out[16];
                std::snprintf(out, sizeof out, "%d:%02d", int(t) / 60, int(t) % 60);
                return std::string(out);
            };
            text(from - 12, line - 8, 15, pale, clock(tape.Time() - tape.Begin()), 1.f);
            text(to + 12, line - 8, 15, pale, clock(length));
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsMouseHoveringRect(pt(from - 8, line - 11), pt(to + 8, line + 11), false)) m_dragging = true;
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) m_dragging = false;
            if (m_dragging) orders.seek = tape.Begin() + std::clamp((io.MousePos.x / scale - left - from) / (to - from), 0.f, 1.f) * length;

            auto const button = [&](float at, float wide, bool lit) {
                auto const a = pt(at, 40), b = pt(at + wide, 74);
                bool const hover = ImGui::IsMouseHoveringRect(a, b, false);
                draw.AddRectFilled(a, b, lit ? gold : hover ? ink(58, 62, 74) : ink(28, 30, 38), 4 * scale);
                return hover && !m_dragging && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
            };
            auto const symbol = [&](bool lit) { return lit ? ink(8, 8, 8) : ink(64, 138, 240); };
            auto const arrow = [&](float at, float way, ImU32 colour) {
                draw.AddTriangleFilled(pt(at - 6 * way, 49), pt(at + 6 * way, 57), pt(at - 6 * way, 65), colour);
            };
            using Motion = Replay::Playhead::Motion;
            bool const running = !tape.Paused();
            bool lit = running && tape.Moving() == Motion::Rewind;
            orders.rewind |= button(14, 56, lit);
            arrow(36, -1, symbol(lit)); arrow(48, -1, symbol(lit));
            lit = running && tape.Moving() == Motion::Play;
            orders.play |= button(76, 56, lit);
            if (running) { // it is playing: the button pauses
                draw.AddRectFilled(pt(97, 49), pt(102, 65), symbol(lit));
                draw.AddRectFilled(pt(106, 49), pt(111, 65), symbol(lit));
            } else arrow(105, 1, symbol(lit));
            lit = running && tape.Moving() == Motion::Forward;
            orders.forward |= button(138, 56, lit);
            arrow(160, 1, symbol(lit)); arrow(172, 1, symbol(lit));
            for (int i = 0; i < int(Replay::Playhead::Speeds.size()); ++i) {
                constexpr char const *names[]{".5x", "1x", "2x"};
                bool const chosen = tape.Speed() == Replay::Playhead::Speeds[std::size_t(i)];
                float const at = 214.f + 52.f * i;
                if (button(at, 48, chosen)) orders.speed = i - SpeedIndex(tape);
                text(at + 24, 48, 17, symbol(chosen), names[i], .5f);
            }
            orders.camera |= button(378, 178, false);
            text(467, 49, 15, gold, std::string("Camera: ") + view, .5f);
            if (button(564, 146, false)) orders.car = 1;
            text(637, 49, 15, ink(255, 255, 255), "Car: " + car, .5f);
            if (offers) {
                save = button(718, 56, false);
                text(746, 48, 17, gold, "Save", .5f);
            }
            orders.leave |= button(782, 56, false);
            text(810, 48, 17, ink(255, 255, 255), "Exit", .5f);
            text(width * .5f, 80, 11, pale, !offers ?
                 "Space/A Play, pause   Left/Right Rewind, forward   Up/Down Speed   C/Y Camera   [ ]/bumpers Car   Esc/B Exit" :
                 "Space/A Play, pause   Left/Right Rewind, forward   Up/Down Speed   C/Y Camera   [ ]/bumpers Car   S Save   Esc/B Exit", .5f);
            if (save) Ask(orders, nameToOffer);
            return orders;
        }

        void Tell(std::string message) { m_message = std::move(message); m_said = 4.f; }

      private:
        void Ask(Orders &orders, std::string const &name) {
            orders.pause = orders.typing = true;
            m_dragging = false;
            m_quiet = 0;
            m_name.Open(name);
        }
        void Message(float scale) const {
            auto const &size = ImGui::GetIO().DisplaySize;
            auto &draw = *ImGui::GetForegroundDrawList();
            auto *font = ImGui::GetFont();
            float const alpha = std::min(1.f, m_said * 2.f), wide = font->CalcTextSizeA(20 * scale, 1e6f, 0, m_message.c_str()).x;
            ImVec2 const at((size.x - wide) * .5f, size.y * .22f);
            draw.AddRectFilled({at.x - 16 * scale, at.y - 10 * scale}, {at.x + wide + 16 * scale, at.y + 32 * scale}, IM_COL32(6, 6, 10, int(215 * alpha)), 6 * scale);
            draw.AddText(font, 20 * scale, at, IM_COL32(255, 255, 255, int(255 * alpha)), m_message.c_str());
        }
        static void Strip(Replay::Playhead const &tape, int number, float scale, float alpha) {
            auto const &size = ImGui::GetIO().DisplaySize;
            auto &draw = *ImGui::GetForegroundDrawList();
            auto *font = ImGui::GetFont();
            auto const pt = [&](float x, float y) { return ImVec2(size.x * .5f + (x - 105.f) * scale, size.y - (134.f - y) * scale); };
            auto const ink = [&](int r, int g, int b) { return IM_COL32(r, g, b, int(255 * alpha)); };
            auto const black = ink(0, 0, 0), blue = ink(52, 124, 232), yellow = ink(224, 214, 0);
            auto const box = [&](float x0, float y0, float x1, float y1, ImU32 colour, float round = 0.f) { draw.AddRectFilled(pt(x0, y0), pt(x1, y1), colour, round * scale); };
            box(0, 13, 200, 19, black, 3);
            box(6, 6, 32, 26, black, 2);
            draw.AddTriangleFilled(pt(9, 18), pt(19, 8), pt(29, 18), blue);
            box(9, 20, 29, 23, blue);
            box(40, 6, 62, 26, black, 2);
            using Motion = Replay::Playhead::Motion;
            auto const arrow = [&](float x, float way) { draw.AddTriangleFilled(pt(x - 4 * way, 10), pt(x + 4 * way, 16), pt(x - 4 * way, 22), blue); };
            if (tape.Paused()) { box(44, 10, 49, 22, blue); box(53, 10, 58, 22, blue); }
            else if (tape.Moving() == Motion::Play) arrow(51, 1);
            else { float const way = tape.Moving() == Motion::Forward ? 1.f : -1.f; arrow(47, way); arrow(55, way); }
            auto const speed = tape.Speed() < 1 ? ".5x" : tape.Speed() > 1 ? "2x" : "1x";
            for (float const dx : {-1.5f, 1.5f}) for (float const dy : {-1.5f, 1.5f}) draw.AddText(font, 20 * scale, pt(98 + dx, 6 + dy), black, speed);
            draw.AddText(font, 20 * scale, pt(98, 6), blue, speed);
            // The camera.
            draw.AddCircleFilled(pt(151, 1), 9 * scale, black); draw.AddCircleFilled(pt(171, 1), 9 * scale, black);
            box(140, 7, 184, 28, black, 3);
            draw.AddTriangleFilled(pt(183, 17), pt(197, 8), pt(197, 26), black);
            draw.AddCircleFilled(pt(151, 1), 6.5f * scale, yellow); draw.AddCircleFilled(pt(171, 1), 6.5f * scale, yellow);
            box(143, 10, 181, 25, yellow, 2);
            draw.AddTriangleFilled(pt(186, 17), pt(194, 12), pt(194, 22), yellow);
            auto const digits = std::to_string(number);
            float const wide = font->CalcTextSizeA(17 * scale, 1e6f, 0, digits.c_str()).x / scale;
            draw.AddText(font, 17 * scale, pt(162 - wide * .5f, 9), black, digits.c_str());
        }
        static int SpeedIndex(Replay::Playhead const &tape) {
            for (int i = 0; i < int(Replay::Playhead::Speeds.size()); ++i)
                if (tape.Speed() == Replay::Playhead::Speeds[std::size_t(i)]) return i;
            return 1;
        }
        NameBox m_name;
        std::string m_message;
        float m_said{};
        float m_quiet{};
        bool m_dragging{};
    };
}
