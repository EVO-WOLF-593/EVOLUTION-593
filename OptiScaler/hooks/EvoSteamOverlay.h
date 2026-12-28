#pragma once

// EVOLUTION-593: the Steam overlay can hook a DXGI function twice: the second time it saves its own jump as if it were
// the original code, and that copy calls itself until the stack is gone. A DirectX 11 game never calls
// CreateSwapChainForHwnd, so nobody sees it, but the DirectX 12 swapchain of the frame generator does: Watch Dogs closed
// on start. What belongs in the copy is the start of the function, as it is in dxgi.dll on disk, and a jump to its rest

#include <cstring>
#include <fstream>
#include <windows.h>
#include <detours/detours.h>

namespace EvoSteamOverlay
{
inline bool Read(const uint8_t* at, void* into, size_t size)
{
    SIZE_T done = 0;
    return ReadProcessMemory(GetCurrentProcess(), at, into, size, &done) && done == size;
}

// Where a chain of plain jumps ends
inline const uint8_t* Follow(const uint8_t* code)
{
    for (int i = 0; i < 16; i++)
    {
        uint8_t b[6] {};
        int32_t offset = 0;
        if (!Read(code, b, sizeof(b)))
            return nullptr;
        if (b[0] == 0xE9)
        {
            memcpy(&offset, b + 1, 4);
            code += 5 + offset;
        }
        else if (b[0] == 0xFF && b[1] == 0x25)
        {
            memcpy(&offset, b + 2, 4);
            const uint8_t* next = nullptr;
            if (!Read(code + 6 + offset, &next, sizeof(next)))
                return nullptr;
            code = next;
        }
        else
            return code;
    }
    return nullptr;
}

// The first bytes of a function as they are in the file of its module
inline bool OnDisk(const uint8_t* function, uint8_t (&bytes)[16])
{
    HMODULE module = nullptr;
    wchar_t path[MAX_PATH] {};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR) function, &module) ||
        GetModuleFileNameW(module, path, MAX_PATH) == 0)
        return false;

    const auto base = (const uint8_t*) module;
    const auto nt = (const IMAGE_NT_HEADERS*) (base + ((const IMAGE_DOS_HEADER*) base)->e_lfanew);
    const auto rva = (DWORD) (function - base);
    const auto section = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++)
    {
        if (rva < section[i].VirtualAddress || rva + 16 > section[i].VirtualAddress + section[i].SizeOfRawData)
            continue;
        std::ifstream file(path, std::ios::binary);
        file.seekg((std::streamoff) section[i].PointerToRawData + (rva - section[i].VirtualAddress));
        return (bool) file.read((char*) bytes, sizeof(bytes));
    }
    return false;
}

// entry: the function in dxgi.dll. below: what our hook calls next. True when a broken copy was put right
inline bool Repair(void* entry, void* below)
{
    const HMODULE steam = GetModuleHandleW(L"gameoverlayrenderer64.dll");
    if (steam == nullptr || entry == nullptr || below == nullptr)
        return false;

    const uint8_t* hook = Follow((const uint8_t*) below);
    HMODULE owner = nullptr;
    if (hook == nullptr ||
        !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR) hook, &owner) ||
        owner != steam)
        return false;

    // Steam's function loads the pointer to its copy of the original relative to the code: mov r64, [rip + x]
    uint8_t code[0x100] {};
    if (!Read(hook, code, sizeof(code)))
        return false;
    for (size_t i = 0; i + 7 <= sizeof(code); i++)
    {
        if ((code[i] != 0x48 && code[i] != 0x4C) || code[i + 1] != 0x8B || (code[i + 2] & 0xC7) != 0x05)
            continue;

        int32_t offset = 0;
        memcpy(&offset, code + i + 3, 4);
        const uint8_t* copy = nullptr;
        uint8_t now[10] {};
        if (!Read(hook + i + 7 + offset, &copy, sizeof(copy)) || !Read(copy, now, sizeof(now)))
            continue;

        // Broken: it starts jumping to Steam's function. Steam's copies are five bytes and a jump back
        if (now[0] != 0xE9 || now[5] != 0xE9 || Follow(copy) != hook)
            continue;

        // The five bytes have to be whole instructions that work anywhere
        uint8_t original[16] {};
        uint8_t moved[64] {};
        if (!OnDisk((const uint8_t*) entry, original))
            return false;
        uint8_t* next = original;
        while (next < original + 5)
        {
            void* target = nullptr;
            next = (uint8_t*) DetourCopyInstruction(moved, nullptr, next, &target, nullptr);
            if (next == nullptr || target != nullptr)
                return false;
        }
        const int64_t back = ((const uint8_t*) entry + 5) - (copy + 10);
        if (next != original + 5 || back != (int32_t) back)
            return false;

        uint8_t fixed[10] {};
        const auto back32 = (int32_t) back;
        memcpy(fixed, original, 5);
        fixed[5] = 0xE9;
        memcpy(fixed + 6, &back32, 4);

        DWORD old = 0;
        if (!VirtualProtect((void*) copy, sizeof(fixed), PAGE_EXECUTE_READWRITE, &old))
            return false;
        memcpy((void*) copy, fixed, sizeof(fixed));
        VirtualProtect((void*) copy, sizeof(fixed), old, &old);
        FlushInstructionCache(GetCurrentProcess(), copy, sizeof(fixed));
        return true;
    }
    return false;
}
} // namespace EvoSteamOverlay
