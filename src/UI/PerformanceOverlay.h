#pragma once
#include "../Physics/PhysicsCompatibility.h"
#include "../Util/FrameTrace.h"
#include <GL/glew.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <imgui.h>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef near
#undef far
#endif

namespace OpenNFS {
    // Load, temperature and clocks, read once a second on a thread of its own: a driver query can take milliseconds.
    // NVIDIA cards only, through the driver's own nvml.dll; elsewhere the lines are left out.
    class HardwareStats {
      public:
        struct Reading { int cpu{-1}, gpu{-1}, temperature{-1}, clock{-1}, watts{-1}, memoryUsed{-1}, memoryTotal{-1}; };
        ~HardwareStats() {
            m_stop = true;
            if (m_worker.joinable()) m_worker.join();
        }
        Reading Latest() {
#ifdef _WIN32
            if (!m_worker.joinable()) m_worker = std::thread([this] { Run(); });
#endif
            return {m_values[0], m_values[1], m_values[2], m_values[3], m_values[4], m_values[5], m_values[6]};
        }

      private:
#ifdef _WIN32
        void Run() {
            HMODULE const library = LoadLibraryExA("nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            auto find = [&]<class F>(F &function, char const *name) {
                function = library ? reinterpret_cast<F>(reinterpret_cast<void *>(GetProcAddress(library, name))) : nullptr;
            };
            struct Use { unsigned gpu, memory; };
            struct Memory { unsigned long long total, free, used; };
            int (*start)(){}, (*stop)(){}, (*open)(unsigned, void **){}, (*use)(void *, Use *){}, (*heat)(void *, int, unsigned *){},
                (*clock)(void *, int, unsigned *){}, (*power)(void *, unsigned *){}, (*memory)(void *, Memory *){};
            find(start, "nvmlInit_v2");
            find(stop, "nvmlShutdown");
            find(open, "nvmlDeviceGetHandleByIndex_v2");
            find(use, "nvmlDeviceGetUtilizationRates");
            find(heat, "nvmlDeviceGetTemperature");
            find(clock, "nvmlDeviceGetClockInfo");
            find(power, "nvmlDeviceGetPowerUsage");
            find(memory, "nvmlDeviceGetMemoryInfo");
            void *card{};
            bool const started = start && start() == 0;
            if (!started || !open || open(0, &card) != 0) card = nullptr;
            auto number = [](FILETIME t) { return (unsigned long long)t.dwHighDateTime << 32 | t.dwLowDateTime; };
            unsigned long long idleBefore{}, totalBefore{};
            while (!m_stop) {
                FILETIME idle, kernel, user;
                if (GetSystemTimes(&idle, &kernel, &user)) {
                    auto const total = number(kernel) + number(user), rested = number(idle); // kernel time includes idle
                    if (totalBefore && total > totalBefore) m_values[0] = int(100 - 100 * (rested - idleBefore) / (total - totalBefore));
                    totalBefore = total;
                    idleBefore = rested;
                }
                if (card) {
                    Use load{};
                    Memory bytes{};
                    unsigned value{};
                    m_values[1] = use && use(card, &load) == 0 ? int(load.gpu) : -1;
                    m_values[2] = heat && heat(card, 0, &value) == 0 ? int(value) : -1;
                    m_values[3] = clock && clock(card, 0, &value) == 0 ? int(value) : -1;
                    m_values[4] = power && power(card, &value) == 0 ? int(value / 1000) : -1;
                    bool const known = memory && memory(card, &bytes) == 0;
                    m_values[5] = known ? int(bytes.used >> 20) : -1;
                    m_values[6] = known ? int(bytes.total >> 20) : -1;
                }
                for (int i = 0; i < 10 && !m_stop; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            if (started && stop) stop();
            if (library) FreeLibrary(library);
        }
#endif
        std::array<std::atomic<int>, 7> m_values{-1, -1, -1, -1, -1, -1, -1};
        std::atomic<bool> m_stop{};
        std::thread m_worker;
    };

    // The numbers behind the overlay, kept apart from drawing so they can be tested.
    class FrameTimes {
      public:
        static constexpr std::size_t Shown = 240, Kept = 2000;
        void Add(float ms) {
            if (m_times.size() < Kept) m_times.push_back(ms);
            else m_times[m_next] = ms;
            m_next = (m_next + 1) % Kept;
        }
        [[nodiscard]] std::size_t Count() const { return m_times.size(); }
        // 0 is the newest.
        [[nodiscard]] float Back(std::size_t age) const { return age < m_times.size() ? m_times[(m_next + Kept - 1 - age) % Kept] : 0.f; }
        // Frames per second over about the last half second.
        [[nodiscard]] float Fps() const {
            float total = 0;
            std::size_t n = 0;
            while (n < m_times.size() && (total < 500.f || n < 2)) total += Back(n++);
            return total > 0 ? 1000.f * float(n) / total : 0.f;
        }
        // The slowest one in a hundred of the frames kept, as frames per second.
        [[nodiscard]] float Low() const {
            if (m_times.size() < 100) return 0.f;
            auto sorted = m_times;
            std::size_t const n = sorted.size() / 100;
            std::partial_sort(sorted.begin(), sorted.begin() + std::ptrdiff_t(n), sorted.end(), std::greater<>());
            float total = 0;
            for (std::size_t i = 0; i < n; ++i) total += sorted[i];
            return 1000.f * float(n) / total;
        }

      private:
        std::vector<float> m_times;
        std::size_t m_next{};
    };

    // Frame rate, frame times and hardware load, drawn by the game itself: with HDR on, outside overlays do not show.
    class PerformanceOverlay {
      public:
        enum Mode { Off, Simple, Full };

        // Around everything the graphics card draws in a frame.
        void BeginGpu(int mode) {
            m_timing = mode == Full && (GLEW_VERSION_3_3 || GLEW_ARB_timer_query);
            if (!m_timing) return;
            if (!m_queries[0]) glGenQueries(GLsizei(m_queries.size()), m_queries.data());
            auto const oldest = m_queries[m_query];
            if (m_asked[m_query]) {
                GLint ready{};
                glGetQueryObjectiv(oldest, GL_QUERY_RESULT_AVAILABLE, &ready);
                if (!ready) { m_timing = false; return; } // never wait for it
                GLuint64 time{};
                glGetQueryObjectui64v(oldest, GL_QUERY_RESULT, &time);
                m_gpu += (float(time) / 1e6f - m_gpu) * .1f;
            }
            glBeginQuery(GL_TIME_ELAPSED, oldest);
        }
        void EndGpu() {
            if (!m_timing) return;
            glEndQuery(GL_TIME_ELAPSED);
            m_asked[m_query] = true;
            m_query = (m_query + 1) % m_queries.size();
        }

        void Draw(int mode, float frameMs) {
            m_frames.Add(frameMs);
            m_cpu += (FrameTrace::Get().Working() - m_cpu) * .1f;
            if (mode == Off) return;
            // Numbers that change every frame cannot be read.
            if ((m_sinceText += frameMs) >= 250.f || m_first.empty()) {
                m_sinceText = 0;
                char line[128];
                std::snprintf(line, sizeof line, "%.0f FPS", m_frames.Fps());
                m_first = line;
                m_lines.clear();
                float const fps = m_frames.Fps();
                std::snprintf(line, sizeof line, "%.1f ms", fps > 0 ? 1000.f / fps : 0.f);
                m_lines.push_back(line);
                if (mode == Full) {
                    std::snprintf(line, sizeof line, "1%% low %.0f FPS", m_frames.Low());
                    m_lines.push_back(line);
                    std::snprintf(line, sizeof line, "CPU %.1f ms   GPU %.1f ms", m_cpu, m_gpu);
                    m_lines.push_back(line);
                    auto const now = m_hardware.Latest();
                    std::string text;
                    auto add = [&](char const *format, auto... values) {
                        std::snprintf(line, sizeof line, format, values...);
                        text += (text.empty() ? "" : "  ") + std::string(line);
                    };
                    if (now.gpu >= 0) add("GPU %d%%", now.gpu);
                    if (now.temperature >= 0) add("%d C", now.temperature);
                    if (now.clock >= 0) add("%d MHz", now.clock);
                    if (now.watts >= 0) add("%d W", now.watts);
                    if (!text.empty()) m_lines.push_back(text);
                    text.clear();
                    if (now.memoryUsed >= 0) add("VRAM %.1f / %.0f GB", double(now.memoryUsed) / 1024, double(now.memoryTotal) / 1024);
                    if (now.cpu >= 0) add("CPU %d%%", now.cpu);
                    if (!text.empty()) m_lines.push_back(text);
                    if (!RacePhysics().empty()) m_lines.push_back("Physics: " + RacePhysics());
                    if (auto const &spike = FrameTrace::Get().Spike(); !spike.empty()) m_lines.push_back(spike);
                }
            }
            auto &draw = *ImGui::GetForegroundDrawList();
            auto *font = ImGui::GetFont();
            auto const size = ImGui::GetIO().DisplaySize;
            float const scale = size.y / 1080.f, big = 34 * scale, small = 22 * scale, pad = 10 * scale;
            float const width = (mode == Full ? 440.f : 150.f) * scale, graph = mode == Full ? 70 * scale : 0.f;
            ImVec2 const at{12 * scale, 200 * scale}; // under the original gauges
            float const height = pad * 2 + big + float(m_lines.size()) * small * 1.15f + (graph > 0 ? graph + pad : 0);
            draw.AddRectFilled(at, {at.x + width, at.y + height}, IM_COL32(0, 0, 0, 170), 6 * scale);
            float y = at.y + pad;
            draw.AddText(font, big, {at.x + pad, y}, IM_COL32(120, 255, 140, 255), m_first.c_str());
            y += big;
            for (auto const &line : m_lines) {
                draw.AddText(font, small, {at.x + pad, y}, IM_COL32(240, 240, 240, 255), line.c_str());
                y += small * 1.15f;
            }
            if (graph <= 0) return;
            // Newest on the right. The height is three usual frames, so a doubled frame stands out at any rate.
            float const usual = std::clamp(m_frames.Fps() > 0 ? 1000.f / m_frames.Fps() : 16.f, 2.f, 50.f), top = usual * 3;
            float const left = at.x + pad, right = at.x + width - pad, bottom = y + pad * .5f + graph;
            draw.AddRectFilled({left, bottom - graph}, {right, bottom}, IM_COL32(255, 255, 255, 18));
            draw.AddLine({left, bottom - graph / 3}, {right, bottom - graph / 3}, IM_COL32(255, 255, 255, 60));
            float const step = (right - left) / float(FrameTimes::Shown);
            std::size_t const n = std::min(m_frames.Count(), FrameTimes::Shown);
            for (std::size_t i = 0; i < n; ++i) {
                float const ms = m_frames.Back(i), x = right - float(i) * step;
                ImU32 const colour = ms > usual * 2 ? IM_COL32(255, 80, 70, 255) : ms > usual * 1.4f ? IM_COL32(255, 200, 60, 255) : IM_COL32(120, 255, 140, 255);
                draw.AddRectFilled({x - step, bottom - graph * std::min(ms / top, 1.f)}, {x, bottom}, colour);
            }
        }

      private:
        FrameTimes m_frames;
        HardwareStats m_hardware;
        std::string m_first;
        std::vector<std::string> m_lines;
        float m_sinceText{}, m_cpu{}, m_gpu{};
        std::array<GLuint, 6> m_queries{};
        std::array<bool, 6> m_asked{};
        std::size_t m_query{};
        bool m_timing{};
    };
}
