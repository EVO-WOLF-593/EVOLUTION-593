#pragma once
#include <Windows.h>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <cwctype>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// EVOLUTION-593: MFG Unlocker looks at its settings file, RTX40MFG-UI.ini, from the thread that presents: whether it was
// written, once a second, and its values now and then. With a slow disk busy loading the game each question took up
// to 1.5 seconds, and the game stopped for as long. Its questions about that file are answered from memory, and a
// thread of its own reads and writes the disk. Any other file goes to Windows as before
namespace RenAjustesAparte
{
struct State
{
    decltype(&GetFileAttributesExW) attributes = nullptr;
    decltype(&GetPrivateProfileStringW) text = nullptr;
    decltype(&GetPrivateProfileIntW) number = nullptr;
    decltype(&WritePrivateProfileStringW) write = nullptr;

    struct Pending
    {
        std::wstring section, key, value;
    };

    std::mutex lock;
    std::wstring path; // the settings file, once asked for
    WIN32_FILE_ATTRIBUTE_DATA data {};
    bool there = false;
    std::map<std::wstring, std::wstring> values; // "section\nkey" in lower case
    std::vector<Pending> pending;                // to be written
};
inline State& Get()
{
    static State& state = *new State; // lives as long as the game
    return state;
}

inline std::wstring Name(std::wstring section, const std::wstring& key)
{
    section += L'\n';
    section += key;
    std::transform(section.begin(), section.end(), section.begin(), [](wchar_t c) { return (wchar_t) std::towlower(c); });
    return section;
}

inline std::map<std::wstring, std::wstring> ReadAll(const std::wstring& path)
{
    std::map<std::wstring, std::wstring> all;
    std::vector<wchar_t> sections(32768), lines(32768);
    if (GetPrivateProfileSectionNamesW(sections.data(), (DWORD) sections.size(), path.c_str()) == 0)
        return all;

    for (const wchar_t* section = sections.data(); *section != 0; section += wcslen(section) + 1)
    {
        if (GetPrivateProfileSectionW(section, lines.data(), (DWORD) lines.size(), path.c_str()) == 0)
            continue;
        for (const wchar_t* line = lines.data(); *line != 0; line += wcslen(line) + 1)
        {
            const std::wstring whole = line;
            const size_t equals = whole.find(L'=');
            if (equals == std::wstring::npos || whole[0] == L';')
                continue;
            const auto trim = [](std::wstring t)
            {
                const size_t first = t.find_first_not_of(L" \t");
                return first == std::wstring::npos ? std::wstring {} : t.substr(first, t.find_last_not_of(L" \t") - first + 1);
            };
            std::wstring value = trim(whole.substr(equals + 1));
            if (value.size() >= 2 && (value.front() == L'"' || value.front() == L'\'') && value.back() == value.front())
                value = value.substr(1, value.size() - 2);
            all.emplace(Name(section, trim(whole.substr(0, equals))), value); // the first one counts, as in Windows
        }
    }
    return all;
}

inline void Watch()
{
    auto& state = Get();
    for (;;)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));

        std::vector<State::Pending> pending;
        WIN32_FILE_ATTRIBUTE_DATA before {};
        {
            std::lock_guard<std::mutex> guard(state.lock);
            pending.swap(state.pending);
            before = state.data;
        }
        for (const auto& p : pending)
            state.write(p.section.c_str(), p.key.c_str(), p.value.c_str(), state.path.c_str());

        WIN32_FILE_ATTRIBUTE_DATA data {};
        const bool there = state.attributes(state.path.c_str(), GetFileExInfoStandard, &data) != FALSE;
        const bool changed = CompareFileTime(&data.ftLastWriteTime, &before.ftLastWriteTime) != 0;
        auto values = changed && there ? ReadAll(state.path) : std::map<std::wstring, std::wstring> {};

        std::lock_guard<std::mutex> guard(state.lock);
        if (!state.pending.empty())
            continue; // something else was written meanwhile, the next round takes it in
        state.there = there;
        if (changed)
        {
            state.data = data;
            state.values = std::move(values);
        }
    }
}

// Whether it's the settings file. The first time it is read here, the game is still starting
inline bool Ours(LPCWSTR path)
{
    constexpr const wchar_t* kFile = L"RTX40MFG-UI.ini";
    const size_t size = path != nullptr ? wcslen(path) : 0;
    const size_t end = wcslen(kFile);
    if (size < end || _wcsicmp(path + size - end, kFile) != 0)
        return false;

    auto& state = Get();
    std::lock_guard<std::mutex> guard(state.lock);
    if (state.path.empty())
    {
        state.there = state.attributes(path, GetFileExInfoStandard, &state.data) != FALSE;
        state.values = ReadAll(path);
        state.path = path;
        std::thread(Watch).detach();
    }
    return _wcsicmp(state.path.c_str(), path) == 0;
}

inline BOOL WINAPI Attributes(LPCWSTR path, GET_FILEEX_INFO_LEVELS level, LPVOID output)
{
    auto& state = Get();
    if (output == nullptr || level != GetFileExInfoStandard || !Ours(path))
        return state.attributes(path, level, output);

    std::lock_guard<std::mutex> guard(state.lock);
    if (!state.there)
    {
        SetLastError(ERROR_FILE_NOT_FOUND);
        return FALSE;
    }
    *static_cast<WIN32_FILE_ATTRIBUTE_DATA*>(output) = state.data;
    return TRUE;
}

inline DWORD WINAPI Text(LPCWSTR section, LPCWSTR key, LPCWSTR missing, LPWSTR output, DWORD size, LPCWSTR path)
{
    auto& state = Get();
    if (section == nullptr || key == nullptr || output == nullptr || size == 0 || !Ours(path))
        return state.text(section, key, missing, output, size, path);

    std::lock_guard<std::mutex> guard(state.lock);
    const auto found = state.values.find(Name(section, key));
    const std::wstring value = found != state.values.end() ? found->second : missing != nullptr ? missing : L"";
    const DWORD count = std::min<DWORD>((DWORD) value.size(), size - 1);
    wmemcpy(output, value.data(), count);
    output[count] = 0;
    SetLastError(count < value.size() ? ERROR_MORE_DATA : found != state.values.end() ? ERROR_SUCCESS : ERROR_FILE_NOT_FOUND);
    return count;
}

inline UINT WINAPI Number(LPCWSTR section, LPCWSTR key, INT missing, LPCWSTR path)
{
    auto& state = Get();
    if (section == nullptr || key == nullptr || !Ours(path))
        return state.number(section, key, missing, path);

    std::lock_guard<std::mutex> guard(state.lock);
    const auto found = state.values.find(Name(section, key));
    return found == state.values.end() || found->second.empty() ? (UINT) missing : (UINT) wcstol(found->second.c_str(), nullptr, 10);
}

inline BOOL WINAPI Write(LPCWSTR section, LPCWSTR key, LPCWSTR value, LPCWSTR path)
{
    auto& state = Get();
    if (section == nullptr || key == nullptr || value == nullptr || !Ours(path))
        return state.write(section, key, value, path);

    std::lock_guard<std::mutex> guard(state.lock);
    state.values[Name(section, key)] = value;
    state.pending.push_back({ section, key, value });
    state.there = true;
    return TRUE;
}

// Changes only those four functions in the plugin's own import table. How many it found
inline int Install(HMODULE module)
{
    auto* base = reinterpret_cast<uint8_t*>(module);
    auto& state = Get();
    if (base == nullptr || state.attributes != nullptr)
        return 0;

    state.attributes = &GetFileAttributesExW;
    state.text = &GetPrivateProfileStringW;
    state.number = &GetPrivateProfileIntW;
    state.write = &WritePrivateProfileStringW;

    const std::pair<const char*, void*> ours[] = { { "GetFileAttributesExW", (void*) &Attributes },
                                                   { "GetPrivateProfileStringW", (void*) &Text },
                                                   { "GetPrivateProfileIntW", (void*) &Number },
                                                   { "WritePrivateProfileStringW", (void*) &Write } };

    const auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const auto& imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (imports.VirtualAddress == 0)
        return 0;

    int done = 0;
    for (auto* dll = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + imports.VirtualAddress); dll->Name != 0; dll++)
    {
        if (dll->OriginalFirstThunk == 0)
            continue;
        auto* name = reinterpret_cast<IMAGE_THUNK_DATA*>(base + dll->OriginalFirstThunk);
        auto* slot = reinterpret_cast<IMAGE_THUNK_DATA*>(base + dll->FirstThunk);
        for (; name->u1.AddressOfData != 0; name++, slot++)
        {
            if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal))
                continue;
            const char* wanted = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + name->u1.AddressOfData)->Name;
            for (const auto& [function, answer] : ours)
            {
                DWORD old = 0;
                if (strcmp(wanted, function) != 0 || !VirtualProtect(&slot->u1.Function, sizeof(void*), PAGE_READWRITE, &old))
                    continue;
                slot->u1.Function = reinterpret_cast<ULONGLONG>(answer);
                VirtualProtect(&slot->u1.Function, sizeof(void*), old, &old);
                done++;
            }
        }
    }
    return done;
}
} // namespace RenAjustesAparte
