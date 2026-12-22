#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#undef near
#undef far
#else
#include <unistd.h>
#endif

namespace OpenNFS {
    // Ends the game before a runaway can take the whole PC with it. The owner had a session that froze, grew past 13 GB
    // and could not be killed: once a process is stuck inside a driver call nothing but a restart removes it, so it has
    // to be stopped early. A thread of its own looks twice a second. It writes to a plain file: the log's own thread may
    // be what is stuck.
    class Watchdog {
      public:
        struct Limits {
            std::uint64_t memory = 6ull << 30;  // a race needs well under 2 GB
            std::uint64_t growth = 1ull << 30;  // while no frame is finished
            double frozen = 20;                 // seconds without a frame: noted, and the end if memory grows too
            double closing = 10;                // seconds the way out may take
        };
        enum class Verdict { Fine, Note, TooMuchMemory, GrowingWhileFrozen, StuckClosing };
        // idle: seconds since the last frame. grown: bytes gained since then.
        static Verdict Judge(Limits const &limits, std::uint64_t memory, std::uint64_t grown, double idle, bool closing) {
            if (closing) return idle > limits.closing ? Verdict::StuckClosing : Verdict::Fine;
            if (memory > limits.memory) return Verdict::TooMuchMemory;
            if (idle > 3 && grown > limits.growth) return Verdict::GrowingWhileFrozen;
            return idle > limits.frozen ? Verdict::Note : Verdict::Fine;
        }

        Watchdog() : Watchdog(Limits{}, "freeze-report.txt") {}
        Watchdog(Limits limits, char const *file) : m_limits(limits), m_file(file) {
#ifdef _WIN32
            DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &m_main, 0, FALSE, DUPLICATE_SAME_ACCESS);
#endif
            Beat("starting");
            m_thread = std::thread([this] { Run(); });
        }
        ~Watchdog() {
            m_stop = true;
            m_thread.join();
#ifdef _WIN32
            if (m_main) CloseHandle(m_main);
#endif
        }
        Watchdog(Watchdog const &) = delete;
        Watchdog &operator=(Watchdog const &) = delete;

        // A frame was finished. doing: what comes next, a literal.
        void Beat(char const *doing) {
            m_doing = doing;
            ++m_beats;
        }
        void Closing() {
            Beat("closing");
            m_closing = true;
        }
        // Bytes this process alone has claimed.
        static std::uint64_t Memory() {
#ifdef _WIN32
            PROCESS_MEMORY_COUNTERS_EX use{};
            use.cb = sizeof use;
            if (!K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&use), sizeof use)) return 0;
            return std::max<std::uint64_t>(use.PrivateUsage, use.WorkingSetSize);
#else
            unsigned long long total{}, resident{};
            if (auto *file = std::fopen("/proc/self/statm", "r")) {
                if (std::fscanf(file, "%llu %llu", &total, &resident) != 2) resident = 0;
                std::fclose(file);
            }
            return resident * std::uint64_t(sysconf(_SC_PAGESIZE));
#endif
        }
        // Without the clean-up of every loaded driver, which is where a finished game can hang for good.
        [[noreturn]] static void EndNow(int code) {
#ifdef _WIN32
            TerminateProcess(GetCurrentProcess(), UINT(code));
#endif
            std::_Exit(code);
        }

      private:
        using Clock = std::chrono::steady_clock;
        void Run() {
            auto last = Clock::now();
            std::uint64_t beats = m_beats, before = Memory();
            bool noted = false;
            while (!m_stop) {
                std::this_thread::sleep_for(std::chrono::milliseconds(m_closing ? 50 : 500));
                auto const memory = Memory();
                if (beats != m_beats) {
                    beats = m_beats;
                    last = Clock::now();
                    before = memory;
                    noted = false;
                }
                double const idle = std::chrono::duration<double>(Clock::now() - last).count();
                auto const verdict = Judge(m_limits, memory, memory > before ? memory - before : 0, idle, m_closing);
                if (verdict == Verdict::Fine || (verdict == Verdict::Note && noted)) continue;
                noted = true;
                Report(verdict, memory, idle);
                if (verdict != Verdict::Note) EndNow(verdict == Verdict::StuckClosing ? 0 : 3);
            }
        }
        void Report(Verdict verdict, std::uint64_t memory, double idle) {
            // Collected with the main thread held, so nothing here may allocate until it runs again.
            std::array<std::uintptr_t, 48> calls{};
            std::size_t count = 0;
#if defined(_WIN32) && defined(_M_X64) || defined(_WIN32) && defined(__x86_64__)
            if (m_main && SuspendThread(m_main) != DWORD(-1)) {
                alignas(16) CONTEXT at{};
                at.ContextFlags = CONTEXT_FULL;
                if (GetThreadContext(m_main, &at))
                    while (count < calls.size() && at.Rip) {
                        calls[count++] = at.Rip;
                        DWORD64 base{}, establisher{};
                        PVOID handler{};
                        if (auto *function = RtlLookupFunctionEntry(at.Rip, &base, nullptr))
                            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, at.Rip, function, &at, &handler, &establisher, nullptr);
                        else if (count == 1) { // a leaf: the return address is on top of the stack
                            at.Rip = *reinterpret_cast<DWORD64 const *>(at.Rsp);
                            at.Rsp += 8;
                        } else break;
                    }
                ResumeThread(m_main);
            }
#endif
            auto *file = std::fopen(m_file, "a");
            if (!file) return;
            char const *const why[]{"", "no frame for a while", "too much memory: game ended", "frozen and still taking memory: game ended",
                                    "stuck while closing: game ended"};
            std::fprintf(file, "OpenNFS built " __DATE__ " " __TIME__ "\n%s\nmemory %llu MB, %.1f s since the last frame, %llu frames, doing: %s\n",
                         why[int(verdict)], static_cast<unsigned long long>(memory >> 20), idle, static_cast<unsigned long long>(m_beats.load()), m_doing.load());
#ifdef _WIN32
            for (std::size_t i = 0; i < count; ++i) {
                HMODULE module{};
                char name[MAX_PATH]{"?"};
                if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                       reinterpret_cast<char const *>(calls[i]), &module))
                    GetModuleFileNameA(module, name, MAX_PATH);
                std::string const path = name; // the file name alone: the folders name the player
                std::fprintf(file, "  %s+0x%llx\n", path.substr(path.find_last_of("\\/") + 1).c_str(),
                             static_cast<unsigned long long>(calls[i] - reinterpret_cast<std::uintptr_t>(module)));
            }
#endif
            std::fprintf(file, "\n");
            std::fclose(file);
            (void)count;
        }

        Limits m_limits;
        char const *m_file;
        std::atomic<char const *> m_doing{""};
        std::atomic<std::uint64_t> m_beats{};
        std::atomic<bool> m_closing{}, m_stop{};
#ifdef _WIN32
        HANDLE m_main{};
#endif
        std::thread m_thread;
    };
}
