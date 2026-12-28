#pragma once

#include <SysUtils.h>
#include <misc/EvoPaths.h>
#include <Util.h>

#include <TlHelp32.h>
#include <winioctl.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <string>
#include <thread>
#include <vector>

// EVOLUTION-593: when the game stops for a moment, what was it waiting for? One line for each stop in
// EVOLUTION-593\Analisis\parones.txt: what was read and how busy the game's disk was, how much the processor worked and in
// which threads, and whose code the thread that presents was in, looked at every few milliseconds. A thread of its own does
// it; the game only leaves the time of each frame
class EvoParones
{
  public:
    // Once per real frame, from the thread that presents
    void Frame()
    {
        if (_thread == nullptr)
        {
            if (_failed)
                return;
            HANDLE self = nullptr;
            _failed = !DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &self,
                                       THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0);
            if (_failed)
                return;
            _thread = self;
            _threadId = GetCurrentThreadId();
            _last = Util::MillisecondsNow();
            std::thread([this] { Watch(); }).detach(); // lives as long as the game
            return;
        }
        if (GetCurrentThreadId() == _threadId)
            _last = Util::MillisecondsNow();
    }

  private:
    static constexpr double kStop = 60.0; // from this many milliseconds without a frame
    static constexpr size_t kStack = 32 * 1024;

    struct Numbers
    {
        double at = 0;
        ULONGLONG read = 0;               // by the game, bytes
        LONGLONG diskRead = 0, idle = 0;  // the whole disk: bytes, 100 ns
        DWORD queue = 0;
        ULONGLONG cpu = 0, own = 0;       // 100 ns: the game, the thread that presents
    };

    HANDLE _thread = nullptr;
    DWORD _threadId = 0;
    std::atomic<double> _last { 0.0 };
    HANDLE _disk = INVALID_HANDLE_VALUE;
    bool _failed = false;
    std::ofstream _file;
    alignas(16) uint8_t _stack[kStack] {};

    static ULONGLONG Ticks(const FILETIME& a, const FILETIME& b)
    {
        return ((ULONGLONG) a.dwHighDateTime << 32 | a.dwLowDateTime) + ((ULONGLONG) b.dwHighDateTime << 32 | b.dwLowDateTime);
    }

    Numbers Read()
    {
        Numbers n;
        n.at = Util::MillisecondsNow();
        IO_COUNTERS io {};
        if (GetProcessIoCounters(GetCurrentProcess(), &io))
            n.read = io.ReadTransferCount;
        FILETIME made, gone, kernel, user;
        if (GetProcessTimes(GetCurrentProcess(), &made, &gone, &kernel, &user))
            n.cpu = Ticks(kernel, user);
        if (GetThreadTimes(_thread, &made, &gone, &kernel, &user))
            n.own = Ticks(kernel, user);
        DISK_PERFORMANCE d {};
        DWORD size = 0;
        if (_disk != INVALID_HANDLE_VALUE &&
            DeviceIoControl(_disk, IOCTL_DISK_PERFORMANCE, nullptr, 0, &d, sizeof(d), &size, nullptr))
            n.diskRead = d.BytesRead.QuadPart, n.idle = d.IdleTime.QuadPart, n.queue = d.QueueDepth;
        return n;
    }

    // CPU time of each of the game's threads
    static std::map<DWORD, ULONGLONG> Threads()
    {
        std::map<DWORD, ULONGLONG> all;
        const HANDLE shot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (shot == INVALID_HANDLE_VALUE)
            return all;
        THREADENTRY32 entry { sizeof(entry) };
        for (BOOL more = Thread32First(shot, &entry); more; more = Thread32Next(shot, &entry))
        {
            if (entry.th32OwnerProcessID != GetCurrentProcessId())
                continue;
            if (const HANDLE t = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ThreadID); t != nullptr)
            {
                FILETIME made, gone, kernel, user;
                if (GetThreadTimes(t, &made, &gone, &kernel, &user))
                    all[entry.th32ThreadID] = Ticks(kernel, user);
                CloseHandle(t);
            }
        }
        CloseHandle(shot);
        return all;
    }

    static std::string ThreadName(DWORD id)
    {
        std::string name = std::to_string(id);
        if (const HANDLE t = OpenThread(THREAD_QUERY_INFORMATION, FALSE, id); t != nullptr)
        {
            PWSTR text = nullptr;
            if (SUCCEEDED(GetThreadDescription(t, &text)) && text != nullptr && *text != 0)
                name = wstring_to_string(text);
            else // no name: the program it started in, and where
            {
                using Query = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
                static const auto query = (Query) GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread");
                uintptr_t begin = 0;
                HMODULE module = nullptr;
                if (query != nullptr && query(t, 9 /* ThreadQuerySetWin32StartAddress */, &begin, sizeof(begin), nullptr) == 0 &&
                    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR) begin, &module))
                    name += std::format(" [{}+{:X}]", ModuleOf(begin, false), begin - (uintptr_t) module);
            }
            LocalFree(text);
            CloseHandle(t);
        }
        return name;
    }

    // The module an address belongs to, when it is code
    static std::string ModuleOf(uintptr_t address, bool returnAddress)
    {
        MEMORY_BASIC_INFORMATION m {};
        if (address < 0x10000 || VirtualQuery((void*) address, &m, sizeof(m)) == 0 || m.State != MEM_COMMIT || m.Type != MEM_IMAGE ||
            (m.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) == 0)
            return {};
        if (returnAddress) // only what a call left there
        {
            if (address - (uintptr_t) m.BaseAddress < 8)
                return {};
            const auto c = (const uint8_t*) address;
            const bool call = c[-5] == 0xE8 || (c[-6] == 0xFF && c[-5] == 0x15) || (c[-2] == 0xFF && (c[-1] & 0x38) == 0x10) ||
                              (c[-3] == 0xFF && (c[-2] & 0x38) == 0x10) || (c[-6] == 0xFF && (c[-5] & 0x38) == 0x10) ||
                              (c[-4] == 0xFF && (c[-3] & 0x38) == 0x10);
            if (!call)
                return {};
        }
        wchar_t path[MAX_PATH] {};
        if (GetModuleFileNameW((HMODULE) m.AllocationBase, path, MAX_PATH) == 0)
            return {};
        std::string name = std::filesystem::path(path).filename().string();
        return (HMODULE) m.AllocationBase == dllModule ? std::format("EVOLUTION-593+{:X}", address - (uintptr_t) dllModule) : name;
    }

    // Whose code the thread is in, the innermost first. It is held only while its stack is copied
    std::string Where(HANDLE thread)
    {
        CONTEXT c {};
        c.ContextFlags = CONTEXT_CONTROL;
        size_t size = 0;
        if (SuspendThread(thread) == (DWORD) -1)
            return {};
        if (GetThreadContext(thread, &c)) // nothing here may take a lock: the thread could be holding it
        {
            MEMORY_BASIC_INFORMATION m {};
            if (VirtualQuery((void*) c.Rsp, &m, sizeof(m)) != 0)
            {
                size = std::min<size_t>(kStack, (uintptr_t) m.BaseAddress + m.RegionSize - c.Rsp);
                memcpy(_stack, (void*) c.Rsp, size);
            }
        }
        ResumeThread(thread);
        if (size == 0)
            return {};

        std::string chain = ModuleOf(c.Rip, false), last = chain;
        int links = 1;
        for (size_t at = 0; at + 8 <= size && links < 5; at += 8)
        {
            const auto name = ModuleOf(*(const uintptr_t*) (_stack + at), true);
            if (name.empty() || name == last)
                continue;
            chain += " < " + name;
            last = name;
            links++;
        }
        return chain;
    }

    // The places seen most
    static std::string Main(const std::map<std::string, int>& places, int looks)
    {
        std::vector<std::pair<int, std::string>> order;
        for (const auto& [where, count] : places)
            order.push_back({ count, where });
        std::sort(order.rbegin(), order.rend());
        std::string text;
        for (size_t i = 0; i < std::min<size_t>(order.size(), 3); i++)
            text += std::format("{}{:.0f}% {}", i ? " ; " : "", 100.0 * order[i].first / std::max(looks, 1), order[i].second);
        return text;
    }

    void Watch()
    {
        SetThreadDescription(GetCurrentThread(), L"EVOLUTION-593 parones");
        const auto exe = Util::ExePath();
        const auto volume = L"\\\\.\\" + exe.root_name().wstring();
        _disk = CreateFileW(volume.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);

        const double start = Util::MillisecondsNow();
        Numbers before = Read();
        double seen = _last;
        double written = -1.0; // the stop already written: the game can stay without frames for minutes (closing, minimised)
        for (int lines = 0; lines < 2000;)
        {
            Sleep(10);
            const double last = _last;
            if (last == written)
                continue;
            if (last != seen || Util::MillisecondsNow() - last < kStop)
            {
                if (last != seen) // a new frame: from here on its numbers count
                    before = Read(), seen = last;
                continue;
            }

            // It has stopped
            const auto threads = Threads();
            std::map<std::string, int> places, busyPlaces;
            int looks = 0, busyLooks = 0;
            HANDLE busy = nullptr; // the thread that works the most meanwhile: what is it doing?
            DWORD busyId = 0;
            DWORD queue = 0;
            while (_last == last && Util::MillisecondsNow() - last < 10000.0)
            {
                if (looks < 200)
                    places[Where(_thread)]++, looks++;
                if (busy == nullptr && looks == 5)
                {
                    ULONGLONG most = 0;
                    for (const auto& [id, ticks] : Threads())
                        if (const auto it = threads.find(id); it != threads.end() && ticks - it->second > most && id != _threadId &&
                                                              id != GetCurrentThreadId())
                            most = ticks - it->second, busyId = id;
                    if (busyId != 0)
                        busy = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, busyId);
                }
                if (busy != nullptr && busyLooks < 200)
                    busyPlaces[Where(busy)]++, busyLooks++;
                queue = std::max(queue, Read().queue);
                Sleep(looks < 6 ? 10 : 40); // the looks cost processor time just when the game lacks it
            }
            const auto after = Read();
            auto later = Threads();
            std::string places2 = busy != nullptr ? ThreadName(busyId) + ": " + Main(busyPlaces, busyLooks) : "-";
            if (busy != nullptr)
                CloseHandle(busy);
            Write(lines++, start, last, before, after, threads, later, Main(places, looks) + " | " + places2, queue);
            written = last;
            seen = _last;
            before = Read();
        }
    }

    void Write(int line, double start, double last, const Numbers& a, const Numbers& b, const std::map<DWORD, ULONGLONG>& threads,
               std::map<DWORD, ULONGLONG>& later, const std::string& waits, DWORD queue)
    {
        if (line == 0)
        {
            std::error_code ec;
            const auto folder = Evo::DataRoot(Util::ExePath().parent_path()) / L"Analisis";
            std::filesystem::create_directories(folder, ec);
            std::filesystem::rename(folder / L"parones.txt", folder / L"parones_anterior.txt", ec);
            _file.open(folder / L"parones.txt", std::ios::trunc);
            _file << "segundo | paron ms | disco ocupado % | leido del disco MB (por el juego) | cola del disco | nucleos trabajando | "
                     "hilo que presenta trabajando % | hilos que mas trabajan | donde espera | que hace el hilo mas ocupado\n";
        }
        const double ms = std::max(b.at - a.at, 1.0);
        std::vector<std::pair<ULONGLONG, DWORD>> top;
        for (const auto& [id, ticks] : later)
        {
            const auto it = threads.find(id);
            const ULONGLONG used = ticks - (it != threads.end() ? it->second : 0);
            if (used > 0)
                top.push_back({ used, id });
        }
        std::sort(top.rbegin(), top.rend());
        std::string busiest;
        for (size_t i = 0; i < std::min<size_t>(top.size(), 4); i++)
            busiest += std::format("{}{} {:.0f}", i ? ", " : "", ThreadName(top[i].second), top[i].first / 1e4);
        const double busy = b.idle > 0 ? 100.0 * (1.0 - (b.idle - a.idle) / 1e4 / ms) : -1.0;
        _file << std::format("{:.0f} | {:.0f} | {:.0f} | {:.1f} ({:.1f}) | {} | {:.1f} | {:.0f} | {} | {}\n", (last - start) / 1000.0, b.at - last,
                             std::clamp(busy, -1.0, 100.0), (b.diskRead - a.diskRead) / 1e6, (b.read - a.read) / 1e6, queue,
                             (b.cpu - a.cpu) / 1e4 / ms, 100.0 * (b.own - a.own) / 1e4 / ms, busiest, waits)
              << std::flush;
    }
};
