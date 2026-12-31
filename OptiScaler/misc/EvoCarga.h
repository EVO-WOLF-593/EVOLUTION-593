#pragma once

#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "pdh.lib")

// EVOLUTION-593: how busy the computer is, once a second, for the smoothness notes. From Windows' own performance counters, the
// ones the Task Manager shows, so it is the same for NVIDIA, AMD and Intel. Read on a thread of its own: the first reading of
// the counters takes long, and the game must not wait for it. -1: not known (yet)
class EvoCarga
{
  public:
    static inline std::atomic<float> Gpu { -1.f };    // %, the busiest graphics card's 3D engine
    static inline std::atomic<float> Cpu { -1.f };    // %, all cores
    static inline std::atomic<float> VramMb { -1.f }; // what this game holds in the card

    static void Start()
    {
        static std::atomic<bool> started { false };
        if (!started.exchange(true))
            std::thread(Run).detach();
    }

  private:
    using Values = std::vector<PDH_FMT_COUNTERVALUE_ITEM_W>;

    static Values Read(PDH_HCOUNTER counter, std::vector<BYTE>& memory)
    {
        DWORD size = 0, count = 0;
        if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &size, &count, nullptr) != PDH_MORE_DATA)
            return {};
        memory.resize(size);
        auto items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(memory.data());
        if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &size, &count, items) != ERROR_SUCCESS)
            return {};
        return Values(items, items + count);
    }

    static void Run()
    {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);

        PDH_HQUERY query = nullptr;
        PDH_HCOUNTER engines = nullptr, memoryUsed = nullptr;
        if (PdhOpenQueryW(nullptr, 0, &query) == ERROR_SUCCESS)
        {
            const std::wstring mine = L"\\GPU Process Memory(pid_" + std::to_wstring(GetCurrentProcessId()) + L"_*)\\Dedicated Usage";
            PdhAddEnglishCounterW(query, L"\\GPU Engine(*engtype_3D)\\Utilization Percentage", 0, &engines);
            PdhAddEnglishCounterW(query, mine.c_str(), 0, &memoryUsed);
            PdhCollectQueryData(query);
        }

        ULONGLONG idleBefore = 0, totalBefore = 0;
        std::vector<BYTE> memory;
        for (;;)
        {
            std::this_thread::sleep_for(std::chrono::seconds(1));

            FILETIME idle, kernel, user;
            if (GetSystemTimes(&idle, &kernel, &user))
            {
                const auto number = [](const FILETIME& t) { return ((ULONGLONG) t.dwHighDateTime << 32) | t.dwLowDateTime; };
                const ULONGLONG idleNow = number(idle), totalNow = number(kernel) + number(user); // the kernel's includes the idle
                if (totalBefore != 0 && totalNow > totalBefore)
                    Cpu = 100.f * (1.f - float(idleNow - idleBefore) / float(totalNow - totalBefore));
                idleBefore = idleNow, totalBefore = totalNow;
            }

            if (query == nullptr || PdhCollectQueryData(query) != ERROR_SUCCESS)
                continue;

            // One instance per process, card and engine: "pid_1_luid_0x0_0xABCD_phys_0_eng_0_engtype_3D"
            std::map<std::wstring, double> cards;
            for (const auto& item : engines != nullptr ? Read(engines, memory) : Values {})
            {
                const std::wstring name = item.szName;
                const auto from = name.find(L"luid_");
                if (item.FmtValue.CStatus == ERROR_SUCCESS && from != std::wstring::npos)
                    cards[name.substr(from)] += item.FmtValue.doubleValue;
            }
            double busiest = -1.0;
            for (const auto& [card, use] : cards)
                busiest = std::max(busiest, std::min(use, 100.0));
            Gpu = (float) busiest;

            double held = 0.0;
            const auto parts = memoryUsed != nullptr ? Read(memoryUsed, memory) : Values {};
            for (const auto& item : parts)
                held += item.FmtValue.CStatus == ERROR_SUCCESS ? item.FmtValue.doubleValue : 0.0;
            VramMb = parts.empty() ? -1.f : (float) (held / (1024.0 * 1024.0));
        }
    }
};
