#pragma once
// EVOLUTION-593 installer: MFG Unlocker (dashdogy), which finds depth and motion in the games without an upscaler. It
// carries programs derived from Intel's, so it does not go in our package: it is taken from its author's own page, the
// one version this was tested with, checked by its SHA-256.

#include <urlmon.h>
#include "nr_amd.h"

namespace Buscador
{
namespace fs = std::filesystem;

inline const wchar_t* kPage = L"https://github.com/dashdogy/MFG-Unlocker/releases/tag/v1.8.1";
inline const wchar_t* kZipUrl = L"https://github.com/dashdogy/MFG-Unlocker/releases/download/v1.8.1/MFGUnlocker-v1.8.1.zip";
inline const wchar_t* kZipName = L"MFGUnlocker-v1.8.1.zip";
inline const char* kZipSha = "76c935760981f9870f63d5d0295ae75d4eeb69c97ccc6bdfc32fcdfab414fd1a";
inline const char* kSha = "9e2173a119684b0352f3390cd762905239ffcc23ad52b1011949700c5d1e8fa7";

inline fs::path Place(const fs::path& root) { return root / L"OptiScaler" / L"plugins" / L"MFGUnlocker.asi"; }
inline bool Ready(const fs::path& source) { return NrAmd::ModelIs(Place(source), kSha); }

inline bool Put(const fs::path& from, const fs::path& source)
{
    if (!NrAmd::ModelIs(from, kSha))
        return false;
    std::error_code ec;
    fs::create_directories(Place(source).parent_path(), ec);
    fs::copy_file(from, Place(source), fs::copy_options::overwrite_existing, ec);
    return !ec && Ready(source);
}

inline bool FromZip(const fs::path& zip, const fs::path& source)
{
    if (!NrAmd::ModelIs(zip, kZipSha))
        return false;
    wchar_t system[MAX_PATH] {};
    GetSystemDirectoryW(system, MAX_PATH);
    std::error_code ec;
    const fs::path folder = fs::temp_directory_path(ec) / (L"evolution-593-" + std::to_wstring(GetCurrentProcessId()));
    fs::create_directories(folder, ec);
    const bool ok = NrAmd::Run(fs::path(system) / L"tar.exe", { L"-xf", zip, L"-C", folder, L"MFGUnlocker.dll" }) &&
                    Put(folder / L"MFGUnlocker.dll", source);
    fs::remove_all(folder, ec);
    return ok;
}

// Without the network: the copy an earlier install left in the game, or what the user put beside the installer
inline bool FromHere(const fs::path& source, const fs::path& game, const fs::path& beside)
{
    return Ready(source) || Put(Place(game), source) || Put(beside / L"MFGUnlocker.dll", source) ||
           Put(beside / L"MFGUnlocker.asi", source) || FromZip(beside / kZipName, source);
}

inline bool Download(const fs::path& source)
{
    std::error_code ec;
    const fs::path zip = fs::temp_directory_path(ec) / (L"evolution-593-" + std::to_wstring(GetCurrentProcessId()) + L".zip");
    const bool ok = SUCCEEDED(URLDownloadToFileW(nullptr, kZipUrl, zip.c_str(), 0, nullptr)) && FromZip(zip, source);
    fs::remove(zip, ec);
    return ok;
}
} // namespace Buscador
