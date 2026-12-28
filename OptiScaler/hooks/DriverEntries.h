#pragma once

// EVOLUTION-593: once a command list is reset, the runtime can give it a table of its own in which draws, dispatches and
// root arguments go straight to the driver (NVIDIA, D3D12Core 619), past the runtime's functions. Hooks on the runtime
// see nothing then, so those entries are hooked too. The driver is unloaded with the last device and comes back without
// the hooks (The Witcher 3 makes a first device and destroys it): Install is called for every device and puts back what
// is missing.

#include <d3d12.h>
#include <detours/detours.h>

#include <cstring>
#include <initializer_list>

struct DriverEntry
{
    int slot;        // in the command list's table
    PVOID* original; // what the detour calls
    PVOID detour;
    PVOID target = nullptr; // the driver's function that is hooked
    unsigned char patch[5] {}; // its first bytes once hooked

    static HMODULE ModuleOf(PVOID address)
    {
        HMODULE module = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR) address, &module);
        return module;
    }

    bool Alive() const { return target != nullptr && ModuleOf(target) != nullptr && std::memcmp(target, patch, sizeof(patch)) == 0; }

    // How many entries are hooked now, -1 when they couldn't be
    template <size_t N> static int Install(ID3D12Device* device, DriverEntry (&entries)[N])
    {
        ID3D12CommandAllocator* allocator = nullptr;
        ID3D12GraphicsCommandList* list = nullptr;
        if (device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)) != S_OK)
            return -1;

        int hooked = -1;
        if (device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, nullptr, IID_PPV_ARGS(&list)) == S_OK)
        {
            list->Close();
            if (list->Reset(allocator, nullptr) == S_OK)
            {
                hooked = Attach(*(PVOID**) list, entries);
                list->Close();
            }
            list->Release();
        }
        allocator->Release();
        return hooked;
    }

    template <size_t N> static void Remove(DriverEntry (&entries)[N]) // inside a Detours transaction
    {
        for (auto& e : entries)
            if (e.Alive())
                DetourDetach(e.original, e.detour);
    }

    template <size_t N> static void Forget(DriverEntry (&entries)[N])
    {
        for (auto& e : entries)
            *e.original = e.target = nullptr;
    }

  private:
    template <size_t N> static int Attach(PVOID* table, DriverEntry (&entries)[N])
    {
        constexpr int kClose = 9; // always the runtime's
        const auto runtime = ModuleOf(table[kClose]);
        int alive = 0, added = 0;
        bool fresh[N] {};

        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        for (size_t i = 0; i < N; i++)
        {
            auto& e = entries[i];
            const auto now = table[e.slot];
            if (e.Alive() && e.target == now)
            {
                alive++;
                continue;
            }
            const auto module = ModuleOf(now);
            if (module == nullptr || module == runtime)
                continue;
            *e.original = e.target = now;
            fresh[i] = DetourAttach(e.original, e.detour) == NO_ERROR;
            added += fresh[i] ? 1 : 0;
        }
        const bool ok = DetourTransactionCommit() == NO_ERROR;
        for (size_t i = 0; i < N; i++)
            if (fresh[i] && ok)
                std::memcpy(entries[i].patch, entries[i].target, sizeof(entries[i].patch));
            else if (fresh[i])
                *entries[i].original = entries[i].target = nullptr;
        return ok ? alive + added : -1;
    }
};
