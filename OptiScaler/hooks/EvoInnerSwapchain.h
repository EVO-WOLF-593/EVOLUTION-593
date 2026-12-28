#pragma once

// EVOLUTION-593: Ubisoft's overlay keeps one "original Present" for every swapchain it sees made. With frame generation
// in a DirectX 11 game it saw two of different kinds, the one the game gets and the generator's own DirectX 12 one, and
// sent the second to the code of the first: Watch Dogs closed on its first frame. The overlay needs the game's only.
// While the generator makes its swapchain, its factory calls us directly and not through the function the overlay hooks

#include <cstring>
#include <dxgi1_6.h>
#include <windows.h>

class EvoInnerSwapchain
{
    static constexpr size_t kSlots = 40; // IDXGIFactory7 has 32
    static constexpr size_t kCreateSwapChainForHwnd = 15;

    void* _table[kSlots + 1] {}; // the first is the type information, before the functions
    void** _was = nullptr;
    IDXGIFactory2* _factory = nullptr;

  public:
    EvoInnerSwapchain(IDXGIFactory* factory, void* direct)
    {
        if (factory == nullptr || GetModuleHandleW(L"overlay64.dll") == nullptr ||
            FAILED(factory->QueryInterface(IID_PPV_ARGS(&_factory))))
            return;

        auto& table = *reinterpret_cast<void***>(_factory);
        SIZE_T read = 0;
        if (!ReadProcessMemory(GetCurrentProcess(), table - 1, _table, sizeof(_table), &read) || read != sizeof(_table))
            return;

        _table[1 + kCreateSwapChainForHwnd] = direct;
        _was = table;
        table = _table + 1;
        LOG_INFO("EVOLUTION-593: Ubisoft's overlay is here, the generator's swapchain is made without it");
    }

    ~EvoInnerSwapchain()
    {
        if (_was != nullptr)
            *reinterpret_cast<void***>(_factory) = _was;
        if (_factory != nullptr)
            _factory->Release();
    }

    EvoInnerSwapchain(const EvoInnerSwapchain&) = delete;
    EvoInnerSwapchain& operator=(const EvoInnerSwapchain&) = delete;
};
