#include "pch.h"
#include "SafeStart.h"
#include "SafeStartLogic.h"

#include <Util.h>

#include <atomic>
#include <chrono>
#include <fstream>
#include <mutex>

namespace
{
std::mutex mutex;
RenSafeStart::Watch watch;
std::filesystem::path marker;
std::atomic<bool> armed { false };
std::atomic<bool> blocked { false };
std::atomic<bool> wanted { false }; // to be armed when frame generation starts
std::atomic<bool> quiet { false };  // the game draws, the note comes back when it generates
std::chrono::steady_clock::time_point started;

double Seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count(); }

void Remove()
{
    std::error_code ec;
    if (!marker.empty())
        std::filesystem::remove(marker, ec);
    armed = false;
}

// The process that wrote the marker is still running: a second copy of the game, not a failed start
bool StillRunning(DWORD pid)
{
    if (pid == 0 || pid == GetCurrentProcessId())
        return false;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process == nullptr)
        return false;
    DWORD code = 0;
    wchar_t other[MAX_PATH] {};
    DWORD length = MAX_PATH;
    const bool running = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE &&
                         QueryFullProcessImageNameW(process, 0, other, &length) &&
                         _wcsicmp(std::filesystem::path(other).filename().c_str(),
                                  Util::ExePath().filename().c_str()) == 0;
    CloseHandle(process);
    return running;
}
} // namespace

namespace RenSafeStart
{
bool Check(bool fgConfigured)
{
    std::scoped_lock lock(mutex);
    started = std::chrono::steady_clock::now();

    const auto exe = Util::ExePath();
    marker = exe.parent_path() / (L"evolution-593-arranque-" + exe.stem().wstring() + L".txt");

    std::error_code ec;
    // The note of a start under the earlier name (renegado) still counts: it takes the new name
    const auto oldMarker = exe.parent_path() / (L"renegado-arranque-" + exe.stem().wstring() + L".txt");
    if (!std::filesystem::exists(marker, ec) && std::filesystem::exists(oldMarker, ec))
        std::filesystem::rename(oldMarker, marker, ec);
    if (!fgConfigured)
    {
        std::filesystem::remove(marker, ec);
        return false;
    }

    if (std::filesystem::exists(marker, ec))
    {
        DWORD pid = 0;
        std::ifstream(marker) >> pid;
        if (!StillRunning(pid))
        {
            LOG_WARN("EVOLUTION-593: the last start with frame generation didn't finish, generation stays off");
            blocked = true;
        }
        return blocked;
    }

    wanted = true;
    return false;
}

bool Blocked() { return blocked; }

void Arm()
{
    if (!wanted.exchange(false))
        return;
    std::scoped_lock lock(mutex);
    std::ofstream file(marker, std::ios::trunc);
    file << GetCurrentProcessId() << "\n"
         << "EVOLUTION-593: si este archivo sigue aqui, el juego no termino de arrancar con la\n"
         << "generacion de fotogramas y se apagara en el siguiente intento. Puedes borrarlo sin problema.\n";
    armed = file.good();
}

void OnFrame(bool fgActive)
{
    if (quiet && fgActive)
    {
        quiet = false;
        wanted = true;
    }
    Arm(); // the ways of generating frames without a swapchain of ours
    if (!armed)
        return;
    std::scoped_lock lock(mutex);
    if (!armed)
        return;
    const Step step = watch.Frame(Seconds(), fgActive);
    if (step == Step::Watching)
        return;
    if (step == Step::Good)
        LOG_INFO("EVOLUTION-593: frame generation started fine");
    else
        LOG_INFO("EVOLUTION-593: the game started fine, not generating yet");
    quiet = step == Step::Quiet;
    Remove();
}

void OnExit()
{
    if (armed && GoodOnExit(watch, Seconds()))
        Remove();
}

void Clear()
{
    std::scoped_lock lock(mutex);
    wanted = false;
    quiet = false;
    Remove();
    blocked = false;
}
} // namespace RenSafeStart
