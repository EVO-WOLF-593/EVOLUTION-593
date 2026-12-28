#pragma once
#include "PausasPaso.h"
#include <dxgi1_4.h>
#include <string>

// EVOLUTION-593: notes in the log every pause of the game (a frame of more than 100 ms), how much of it was inside the
// mod's present and what the game read from disk meanwhile. It tells a slow disk from a fault of ours
namespace RenPausas
{
// Of the graphics card: used by the game and what Windows lets it use, in MB
inline std::pair<UINT64, UINT64> VideoMemory()
{
    static IDXGIAdapter3* adapter = []() -> IDXGIAdapter3*
    {
        IDXGIFactory4* factory = nullptr;
        IDXGIAdapter1* first = nullptr;
        IDXGIAdapter3* result = nullptr;
        if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) && SUCCEEDED(factory->EnumAdapters1(0, &first)))
            first->QueryInterface(IID_PPV_ARGS(&result));
        if (first != nullptr)
            first->Release();
        if (factory != nullptr)
            factory->Release();
        return result;
    }();

    DXGI_QUERY_VIDEO_MEMORY_INFO info {};
    if (adapter == nullptr || FAILED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)))
        return {};
    return { info.CurrentUsage >> 20, info.Budget >> 20 };
}

inline double CpuMs()
{
    FILETIME c, e, k {}, u {};
    GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
    return ((UINT64(k.dwHighDateTime) << 32 | k.dwLowDateTime) + (UINT64(u.dwHighDateTime) << 32 | u.dwLowDateTime)) / 1e4;
}

class Scope
{
    inline static thread_local int depth = 0;
    inline static Clock::time_point lastEnd {};
    inline static ULONGLONG lastRead = 0, lastOps = 0;
    inline static double lastCpu = 0;
    Clock::time_point start = Clock::now();

    static double Ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }

  public:
    Scope()
    {
        if (depth++ == 0)
        {
            stepStart = start;
            slowSteps.clear();
        }
    }
    Scope(const Scope&) = delete;

    ~Scope()
    {
        if (--depth != 0)
            return;

        IO_COUNTERS io {};
        GetProcessIoCounters(GetCurrentProcess(), &io);
        Step("end");
        const double cpu = CpuMs();
        const auto end = Clock::now();

        if (lastEnd != Clock::time_point {})
        {
            const double inside = Ms(end - start), outside = Ms(start - lastEnd);
            if (inside + outside > 100.0 && inside + outside < 20000.0)
            {
                const auto [used, budget] = VideoMemory();
                LOG_INFO("PAUSA: {:.0f} ms, {:.0f} in the game and {:.0f} in the mod's present; the game read {:.1f} MB in {} reads; "
                         "steps:{} processor {:.1f} cores, graphics memory {} of {} MB",
                         inside + outside, outside, inside, (io.ReadTransferCount - lastRead) / 1048576.0,
                         io.ReadOperationCount - lastOps, slowSteps, (cpu - lastCpu) / (inside + outside), used, budget);
            }
        }

        lastEnd = end;
        lastCpu = cpu;
        lastRead = io.ReadTransferCount;
        lastOps = io.ReadOperationCount;
    }
};
} // namespace RenPausas
