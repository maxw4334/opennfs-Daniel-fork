#pragma once
#include <chrono>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef near
#undef far
#endif

namespace OpenNFS {
    // Windows' ordinary sleep wakes on a 15.6 ms grid unless something else has changed it: a frame limiter built on
    // it drops several frames now and then. Uses a high-resolution timer there.
    inline void PreciseSleep(double seconds) {
        if (seconds <= 0) return;
#ifdef _WIN32
        static HANDLE const timer = CreateWaitableTimerExW(nullptr, nullptr, 0x2 /* high resolution, Windows 10 1803 */, TIMER_ALL_ACCESS);
        if (timer) {
            LARGE_INTEGER due;
            due.QuadPart = -LONGLONG(seconds * 1e7);
            if (due.QuadPart < 0 && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer, INFINITE);
            return;
        }
        if (seconds < .017) return; // the caller spins the rest
        seconds -= .016;
#endif
        std::this_thread::sleep_for(std::chrono::duration<double>(seconds));
    }
}
