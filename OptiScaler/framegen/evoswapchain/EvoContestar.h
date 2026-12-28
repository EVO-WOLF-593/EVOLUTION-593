#pragma once
// EVOLUTION-593: a thread that owns a window and waits for the presents answers its window meanwhile.
// In exclusive fullscreen DXGI's Present sends messages to the window when it changes (closing, Alt+Tab). If the window's own
// thread is the one waiting for that present, neither goes on: Metro Exodus stayed open for good when it was closed.
#include <Windows.h>
#include <cstdint>

namespace EvoContestar
{
// Only once a wait is already long, so that a normal frame never gets the window's messages in the middle of a present
inline constexpr ULONGLONG kLong = 100;

// Called again and again during a wait, every millisecond or so
inline void Answer()
{
    thread_local ULONGLONG first = 0, last = 0;
    const ULONGLONG now = GetTickCount64();
    if (now - last > 60) // another wait
        first = now;
    last = now;
    if (now - first < kLong)
        return;
    if (IsGUIThread(FALSE))
    {
        MSG message;
        PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE | (QS_SENDMESSAGE << 16)); // answers what was sent, takes nothing
    }
    Sleep(1);
    last = GetTickCount64();
}

// FfxWaitCallbackFunc, for AMD's swapchain and for ours
inline int32_t WaitCallback(wchar_t*, uint64_t)
{
    Answer();
    return 0;
}

inline void Wait(HANDLE handle)
{
    if (!IsGUIThread(FALSE))
    {
        WaitForSingleObject(handle, INFINITE);
        return;
    }
    while (WaitForSingleObject(handle, 10) == WAIT_TIMEOUT)
        Answer();
}

// The section can be held by a thread that waits for the present which waits for this window
inline void Enter(CRITICAL_SECTION* section)
{
    if (TryEnterCriticalSection(section))
        return;
    if (!IsGUIThread(FALSE))
    {
        EnterCriticalSection(section);
        return;
    }
    for (int tries = 0; !TryEnterCriticalSection(section); tries++)
    {
        if (tries < 2000)
            YieldProcessor();
        else
        {
            Sleep(tries < 2050 ? 0 : 1);
            Answer();
        }
    }
}
} // namespace EvoContestar
