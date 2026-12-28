#pragma once
#include <chrono>
#include <format>
#include <string>

// EVOLUTION-593: the steps of the present timed for Pausas.h, apart from it as the swapchain has no log
namespace RenPausas
{
using Clock = std::chrono::steady_clock;

// The steps of the present in course that took more than 5 ms
inline thread_local Clock::time_point stepStart {};
inline thread_local std::string slowSteps;

inline void Step(const char* name)
{
    const auto now = Clock::now();
    const double ms = std::chrono::duration<double, std::milli>(now - stepStart).count();
    stepStart = now;

    if (ms > 5.0 && slowSteps.size() < 400)
        slowSteps += std::format(" {} {:.0f},", name, ms);
}
} // namespace RenPausas
