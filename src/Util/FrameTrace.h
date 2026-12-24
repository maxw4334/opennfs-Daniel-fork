#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>

namespace OpenNFS {
    // Splits each frame of the main loop into named parts, so a stutter in play can be traced from the log.
    class FrameTrace {
      public:
        static FrameTrace &Get() { static FrameTrace trace; return trace; }
        // The time since the previous mark belongs to this part.
        void Mark(char const *part) {
            double const now = Now();
            if (m_count < m_parts.size()) m_parts[m_count++] = {part, now - m_last};
            m_last = now;
        }
        // Ends the frame. Text when it was a hitch: over 25 ms and well above the usual frame, or a smaller spike (a
        // 12 ms frame among 4 ms ones is felt too), of those one a second at most.
        std::optional<std::string> Finish(double least = 25.) {
            double total = 0;
            m_working = 0;
            for (std::size_t i = 0; i < m_count; ++i) {
                total += m_parts[i].second;
                std::string_view const part = m_parts[i].first;
                if (part != "frame limit" && part != "showing the frame") m_working += m_parts[i].second;
            }
            std::optional<std::string> report;
            bool const large = total > std::max(least, 2.5 * m_usual), spike = total > std::max(7., 1.7 * m_usual);
            if (m_usual > 0 && (large || spike)) {
                auto const worst = std::max_element(m_parts.begin(), m_parts.begin() + std::ptrdiff_t(m_count), [](auto const &a, auto const &b) { return a.second < b.second; });
                char line[96];
                std::snprintf(line, sizeof line, "Spike %.0f ms: %s %.1f", total, m_count ? worst->first : "", m_count ? worst->second : 0.);
                m_spike = line;
            }
            if (m_usual > 0 && (large || (spike && m_last - m_reported > 1000.))) {
                m_reported = m_last;
                char text[64];
                std::snprintf(text, sizeof text, "Hitch: %.0f ms (usually %.1f):", total, m_usual);
                report = text;
                auto parts = m_parts;
                std::sort(parts.begin(), parts.begin() + std::ptrdiff_t(m_count), [](auto const &a, auto const &b) { return a.second > b.second; });
                for (std::size_t i = 0; i < std::min<std::size_t>(m_count, 4); ++i) {
                    std::snprintf(text, sizeof text, "%s %s %.1f", i ? "," : "", parts[i].first, parts[i].second);
                    *report += text;
                }
            }
            m_usual = m_usual > 0 ? m_usual + (std::min(total, 4. * m_usual) - m_usual) * .02 : total;
            m_count = 0;
            return report;
        }

        // The game's own work in the last frame, without waiting for the display or the frame cap, in ms.
        [[nodiscard]] float Working() const { return float(m_working); }

        // The last frame that stood out, and the part of it that took longest.
        [[nodiscard]] std::string const &Spike() const { return m_spike; }

      private:
        static double Now() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
        std::array<std::pair<char const *, double>, 16> m_parts{};
        std::size_t m_count{};
        double m_last{Now()}, m_usual{}, m_working{}, m_reported{-1e9};
        std::string m_spike;
    };
}
