#pragma once

// EVOLUTION-593: where the app keeps its data folder (next to the game, or in %LOCALAPPDATA%).
//
// The folder used to be called ILION. The first time a folder is asked for, an ILION folder that is still there is
// renamed to EVOLUTION-593, so profiles, FSR versions, captures and benchmarks the user saved keep working. When the
// rename can't be done (no write access, or a file inside is in use), the old ILION folder keeps being used, so
// nothing is lost; the rename is tried again on the next start.

#include <filesystem>
#include <map>
#include <mutex>
#include <system_error>

namespace Evo
{
inline constexpr const wchar_t* kDataFolder = L"EVOLUTION-593";
inline constexpr const wchar_t* kOldDataFolder = L"ILION";

inline std::filesystem::path DataRoot(const std::filesystem::path& base)
{
    namespace fs = std::filesystem;

    static std::mutex lock;
    static std::map<std::wstring, fs::path> decided; // one decision per base folder and run: no disk access per frame

    std::lock_guard<std::mutex> guard(lock);
    if (const auto it = decided.find(base.wstring()); it != decided.end())
        return it->second;

    std::error_code ec;
    const fs::path current = base / kDataFolder;
    const fs::path old = base / kOldDataFolder;
    fs::path chosen = current;

    if (!fs::exists(current, ec) && fs::is_directory(old, ec))
    {
        fs::rename(old, current, ec);
        if (ec)
            chosen = old;
    }

    decided.emplace(base.wstring(), chosen);
    return chosen;
}
} // namespace Evo
