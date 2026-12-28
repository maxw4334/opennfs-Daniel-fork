#pragma once
#include "../Preferences.h"
#include "../UI/NameBox.h"
#include "../Util/Logger.h"
#include "MenuCatalog.h"
#include <cstdio>

namespace OpenNFS {
    // The saved replays, over the menu: watch, rename, delete.
    class ReplayLibraryPage {
      public:
        void Open(std::string const &notice = {}) {
            m_open = m_first = true;
            m_confirm = false;
            m_notice = notice;
            m_name.Close();
            Load();
        }
        [[nodiscard]] bool IsOpen() const { return m_open; }
        [[nodiscard]] std::size_t Count() const { return m_entries.size(); }

        // The replay to watch, once one is chosen.
        std::optional<std::filesystem::path> Draw(MenuActions pad) {
            if (!m_open) return {};
            auto &io = ImGui::GetIO();
            float const scale = std::min(io.DisplaySize.x / 1280.f, io.DisplaySize.y / 720.f);
            if (scale <= 0) return {};
            auto &draw = *ImGui::GetForegroundDrawList();
            auto *font = ImGui::GetFont();
            auto const pt = [&](float x, float y) { return ImVec2(io.DisplaySize.x * .5f + (x - 500) * scale, io.DisplaySize.y * .5f + (y - 330) * scale); };
            auto const text = [&](float x, float y, float size, ImU32 colour, std::string const &line, float widest = 1e6f, float align = 0.f) {
                auto at = pt(x, y);
                at.x -= font->CalcTextSizeA(size * scale, 1e6f, 0, line.c_str()).x * align;
                ImVec4 const clip(at.x, at.y, at.x + widest * scale, at.y + 2 * size * scale);
                draw.AddText(font, size * scale, at, colour, line.c_str(), nullptr, 0.f, widest < 1e5f ? &clip : nullptr);
            };
            constexpr auto gold = IM_COL32(226, 216, 16, 255), pale = IM_COL32(178, 184, 194, 255), white = IM_COL32(240, 240, 236, 255);
            draw.AddRectFilled({0, 0}, io.DisplaySize, IM_COL32(12, 13, 17, 255));
            text(20, 14, 28, white, "Replays");
            text(980, 26, 12, pale, m_library ? m_library->Folder().string() : "", 1e6f, 1.f);

            constexpr int Rows = 11;
            int const count = int(m_entries.size());
            bool const asking = m_confirm || m_name.IsOpen();
            auto const key = [&](ImGuiKey k, bool repeat = true) { return !asking && !m_first && ImGui::IsKeyPressed(k, repeat); };
            if (count && !asking) {
                if (pad.up || key(ImGuiKey_UpArrow)) m_selected = (m_selected + count - 1) % count;
                if (pad.down || key(ImGuiKey_DownArrow)) m_selected = (m_selected + 1) % count;
                if (key(ImGuiKey_PageUp)) m_selected -= Rows;
                if (key(ImGuiKey_PageDown)) m_selected += Rows;
                if (io.MouseWheel != 0) m_top -= int(io.MouseWheel * 3);
                // Left and right walk along the buttons below.
                if (pad.left || key(ImGuiKey_LeftArrow)) m_button = (m_button + 3) % 4;
                if (pad.right || key(ImGuiKey_RightArrow)) m_button = (m_button + 1) % 4;
            }
            m_selected = std::clamp(m_selected, 0, std::max(0, count - 1));
            if (io.MouseWheel == 0 && m_selected != m_wasSelected) m_top = std::clamp(m_top, m_selected - Rows + 1, m_selected);
            m_wasSelected = m_selected;
            m_top = std::clamp(m_top, 0, std::max(0, count - Rows));
            bool watch = false;
            text(36, 62, 12, pale, "NAME"); text(420, 62, 12, pale, "TRACK"); text(640, 62, 12, pale, "RACE"); text(790, 62, 12, pale, "LENGTH"); text(964, 62, 12, pale, "SAVED", 1e6f, 1.f);
            for (int row = 0; row < Rows && m_top + row < count; ++row) {
                int const index = m_top + row;
                auto const &h = m_entries[std::size_t(index)].header;
                float const y = 82.f + 44.f * float(row);
                auto const a = pt(20, y), b = pt(980, y + 40);
                bool const hover = !asking && ImGui::IsMouseHoveringRect(a, b, false);
                if (hover && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) m_selected = m_wasSelected = index;
                if (hover && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) watch = true;
                bool const on = index == m_selected;
                draw.AddRectFilled(a, b, on ? IM_COL32(52, 58, 72, 255) : hover ? IM_COL32(34, 37, 45, 255) : IM_COL32(23, 25, 31, 255), 4 * scale);
                if (on) draw.AddRectFilled(a, pt(24, y + 40), gold, 2 * scale);
                text(36, y + 11, 17, white, h.name, 372);
                text(420, y + 12, 15, pale, TrackMenuValue(NFSVersion(h.trackGame), h.track, "name", h.track) + (NFSVersion(h.trackGame) == NFSVersion::NFS_3_PS1 || NFSVersion(h.trackGame) == NFSVersion::NFS_4_PS1 ? " (PS1)" : ""), 210);
                text(640, y + 12, 15, pale, h.duty ? "Police" : h.pursuit ? "Hot Pursuit" : "Race", 140);
                char length[16];
                std::snprintf(length, sizeof length, "%d:%02d", int(h.seconds) / 60, int(h.seconds) % 60);
                text(790, y + 12, 15, pale, length);
                text(964, y + 12, 15, pale, h.saved, 1e6f, 1.f);
            }
            if (!count) text(500, 280, 18, pale, "No replays saved yet. Watch one after a race or from the pause menu, then press S or click Save.", 1e6f, .5f);
            if (count > Rows) text(500, 570, 12, pale, std::to_string(m_selected + 1) + " of " + std::to_string(count), 1e6f, .5f);
            if (!m_notice.empty()) text(500, 40, 15, IM_COL32(255, 128, 96, 255), m_notice, 1e6f, .5f);

            auto const press = [&](float x, char const *label, int id, bool usable, bool live) {
                auto const a = pt(x, 588), b = pt(x + 140, 626);
                bool const lit = usable && m_button == id;
                bool const hover = live && usable && ImGui::IsMouseHoveringRect(a, b, false);
                draw.AddRectFilled(a, b, lit ? gold : hover ? IM_COL32(58, 62, 74, 255) : IM_COL32(28, 30, 38, 255), 4 * scale);
                text(x + 70, 598, 17, lit ? IM_COL32(8, 8, 8, 255) : usable ? white : IM_COL32(90, 94, 102, 255), label, 1e6f, .5f);
                return hover && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
            };
            if (!count) m_button = 3;
            int act = -1;
            char const *const labels[]{"Watch", "Rename", "Delete", "Back"};
            for (int i = 0; i < 4; ++i)
                if (press(20.f + 156.f * float(i) + (i == 3 ? 352.f : 0.f), labels[i], i, i == 3 || count, !asking && !m_first)) act = i;
            text(500, 638, 12, pale, "Up/Down  Choose     Left/Right  Action     Enter/A  Do it     F2  Rename     Del  Delete     Esc/B  Back", 1e6f, .5f);
            if (!asking && !m_first) {
                if (pad.accept || key(ImGuiKey_Enter, false) || key(ImGuiKey_KeypadEnter, false) || key(ImGuiKey_Space, false)) act = m_button;
                if (count && key(ImGuiKey_F2, false)) act = 1;
                if (count && key(ImGuiKey_Delete, false)) act = 2;
                if (pad.back || key(ImGuiKey_Escape, false)) act = 3;
                if (watch) act = 0;
            }
            // Questions first: a key that opens one must not answer it as well.
            if (m_name.IsOpen()) {
                if (auto const name = m_name.Draw("Rename replay", "Rename", pad, false)) Do([&] { Reload(m_library->Rename(m_entries.at(std::size_t(m_selected)), *name)); });
            } else if (m_confirm) Confirm(pad, scale);
            m_first = false;
            if (act == 3) m_open = false;
            if (act == 1) m_name.Open(m_entries[std::size_t(m_selected)].header.name);
            if (act == 2) { m_confirm = true; m_yes = false; }
            if (act != 0) return {};
            m_open = false;
            return m_entries[std::size_t(m_selected)].path;
        }

      private:
        void Load() {
            Do([&] {
                if (!m_library) m_library.emplace(Preferences::Replays());
                m_entries = m_library->List();
            });
        }
        void Reload(std::string const &name) {
            Load();
            for (std::size_t i = 0; i < m_entries.size(); ++i) if (m_entries[i].header.name == name) m_selected = int(i);
        }
        template <class Work> void Do(Work &&work) {
            try { work(); }
            catch (std::exception const &error) {
                m_notice = error.what();
                LOG(WARNING) << "Replays: " << error.what();
            }
        }
        void Confirm(MenuActions const &pad, float scale) {
            auto &io = ImGui::GetIO();
            auto &draw = *ImGui::GetForegroundDrawList();
            auto *font = ImGui::GetFont();
            auto const pt = [&](float x, float y) { return ImVec2(io.DisplaySize.x * .5f + (x - 250) * scale, io.DisplaySize.y * .5f + (y - 70) * scale); };
            draw.AddRectFilled({0, 0}, io.DisplaySize, IM_COL32(0, 0, 0, 140));
            draw.AddRectFilled(pt(0, 0), pt(500, 140), IM_COL32(20, 22, 28, 255), 8 * scale);
            draw.AddText(font, 18 * scale, pt(20, 22), IM_COL32_WHITE, ("Delete \"" + m_entries[std::size_t(m_selected)].header.name + "\"?").c_str());
            if (pad.left || pad.right || ImGui::IsKeyPressed(ImGuiKey_LeftArrow) || ImGui::IsKeyPressed(ImGuiKey_RightArrow)) m_yes = !m_yes;
            int answer = -1;
            for (int i = 0; i < 2; ++i) {
                auto const a = pt(250 + 116 * float(i), 84), b = pt(356 + 116 * float(i), 120);
                bool const lit = m_yes == (i == 0);
                draw.AddRectFilled(a, b, lit ? IM_COL32(226, 216, 16, 255) : IM_COL32(40, 43, 52, 255), 4 * scale);
                char const *label = i ? "Keep" : "Delete";
                float const wide = font->CalcTextSizeA(17 * scale, 1e6f, 0, label).x;
                draw.AddText(font, 17 * scale, {(a.x + b.x - wide) * .5f, a.y + 9 * scale}, lit ? IM_COL32(8, 8, 8, 255) : IM_COL32_WHITE, label);
                if (ImGui::IsMouseHoveringRect(a, b, false) && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) answer = i;
            }
            if (pad.accept || ImGui::IsKeyPressed(ImGuiKey_Enter, false)) answer = m_yes ? 0 : 1;
            if (pad.back || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) answer = 1;
            if (answer < 0) return;
            m_confirm = false;
            if (answer == 0) Do([&] { m_library->Remove(m_entries.at(std::size_t(m_selected))); Load(); });
        }

        std::optional<Replay::Library> m_library;
        std::vector<Replay::Library::Entry> m_entries;
        std::string m_notice;
        NameBox m_name;
        int m_selected{}, m_wasSelected{}, m_top{}, m_button{};
        bool m_open{}, m_first{}, m_confirm{}, m_yes{};
    };
}
