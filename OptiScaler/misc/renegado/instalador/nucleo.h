#pragma once
// EVOLUTION-593: what installing and uninstalling do with the files.
// It also understands an install of the earlier name, renegado: its list, its backups and its notes
#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "idioma.h"

namespace Ren
{
namespace fs = std::filesystem;

enum class Kind
{
    Other,     // the game's own, or something unrelated
    OptiScaler,
    Ours // EVOLUTION-593, or renegado before it
};
using Identify = std::function<Kind(const fs::path&)>;

inline const char* kManifest = "evolution-593-instalado.txt";
inline const char* kBackup = ".antes-evolution-593";
// The same, as renegado wrote them
inline const char* kOldManifest = "renegado-instalado.txt";
inline const char* kReShadeRemover = "DESINSTALAR-RESHADE.exe";
inline const char* kOldBackup = ".antes-renegado";
// The settings of MFG Unlocker, which finds depth and motion in the games without an upscaler. It leaves its notes beside
inline const fs::path kFinderSettings = fs::path("MFG-Unlocker") / "RTX40MFG-UI.ini";
// Names a loader like this one may have been installed under
inline const char* kProxies[] = { "dxgi.dll",    "winmm.dll",   "version.dll", "dbghelp.dll",
                                  "d3d12.dll",   "wininet.dll", "winhttp.dll", "OptiScaler.asi" };

// 'N': the file is new in the game folder. 'R': it replaced one, kept aside. 'M': one moved aside, nothing put there
using Manifest = std::map<std::string, char>;

inline std::string Key(const fs::path& relative)
{
    const auto text = relative.generic_u8string();
    return std::string(text.begin(), text.end());
}
inline fs::path FromKey(const std::string& key) { return fs::path(std::u8string(key.begin(), key.end())); }

// The list of what was installed; renegado's when there is no newer one
inline Manifest ReadManifest(const fs::path& game)
{
    Manifest manifest;
    std::error_code ec;
    std::ifstream in(game / (fs::exists(game / kManifest, ec) ? kManifest : kOldManifest), std::ios::binary);
    for (std::string line; std::getline(in, line);)
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.size() > 2 && line[1] == '|')
            manifest[line.substr(2)] = line[0];
    }
    return manifest;
}

inline bool WriteManifest(const fs::path& game, const Manifest& manifest)
{
    std::ofstream out(game / kManifest, std::ios::binary | std::ios::trunc);
    for (const auto& [key, what] : manifest)
        out << what << '|' << key << '\n';
    out.flush();
    return out.good();
}

inline bool Same(const fs::path& a, const fs::path& b)
{
    std::error_code ec;
    if (fs::file_size(a, ec) != fs::file_size(b, ec) || ec)
        return false;
    std::ifstream x(a, std::ios::binary), y(b, std::ios::binary);
    std::vector<char> p(1 << 16), q(1 << 16);
    while (x && y)
    {
        x.read(p.data(), p.size());
        y.read(q.data(), q.size());
        if (x.gcount() != y.gcount() || !std::equal(p.begin(), p.begin() + x.gcount(), q.begin()))
            return false;
    }
    return true;
}

// A name that doesn't overwrite an earlier backup
inline fs::path BackupOf(const fs::path& file)
{
    fs::path backup = file;
    backup += kBackup;
    return backup;
}

// The backup of a file that exists: ours, else the one renegado left; empty when there is none
inline fs::path ExistingBackupOf(const fs::path& file)
{
    std::error_code ec;
    fs::path backup = BackupOf(file), old = file;
    old += kOldBackup;
    return fs::exists(backup, ec) ? backup : fs::exists(old, ec) ? old : fs::path();
}

// The uninstaller and the installer themselves are not the game's program
inline bool IsOurProgram(const std::wstring& name) { return name.rfind(L"renegado-", 0) == 0 || name.rfind(L"evolution-593-", 0) == 0; }

inline bool HasProgram(const fs::path& folder)
{
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(folder, ec))
    {
        auto extension = entry.path().extension().wstring();
        std::transform(extension.begin(), extension.end(), extension.begin(), ::towlower);
        if (entry.is_regular_file(ec) && extension == L".exe" && !IsOurProgram(entry.path().filename().wstring()))
            return true;
    }
    return false;
}

struct Report
{
    bool ok = false;
    bool updated = false;    // EVOLUTION-593 (or renegado) was already there
    bool keptSettings = false;
    std::vector<std::string> movedAside;
    std::string error;
};

// source: the folder with OptiScaler.dll, OptiScaler.ini, OptiScaler\ and Licenses\ .
// skip: files of the package that this game has no use for. loader: the name OptiScaler.dll goes in under
inline Report Install(const fs::path& source, const fs::path& game, const Identify& identify,
                      const std::function<bool(const fs::path&)>& skip = {}, const std::string& loader = "dxgi.dll")
{
    Report report;
    std::error_code ec;
    if (!fs::exists(source / "OptiScaler.dll", ec) || !fs::exists(source / "OptiScaler.ini", ec))
    {
        report.error = T("Falta la carpeta EVOLUTION-593-archivos junto al instalador. Descomprime el paquete completo.",
                         "The folder EVOLUTION-593-archivos is missing next to the installer. Extract the whole package.");
        return report;
    }
    if (!HasProgram(game))
    {
        report.error = T("En esa carpeta no hay ningún .exe. Elige la carpeta donde está el programa del juego.",
                         "There is no .exe in that folder. Choose the one with the game's program.");
        return report;
    }

    Manifest manifest = ReadManifest(game);
    // The builds of before 0.2.0 went by OptiScaler's name alone: the list says they are ours
    const auto isOurs = [&](const fs::path& name)
    {
        std::error_code error;
        if (!fs::exists(game / name, error))
            return false;
        const Kind kind = identify(game / name);
        return kind == Kind::Ours || (kind == Kind::OptiScaler && manifest.count(Key(name)) != 0);
    };
    report.updated = isOurs(loader);
    for (const char* name : kProxies)
        report.updated = report.updated || isOurs(name);

    // What the manifest says is written before each step, so a copy that stops half way can still be undone
    const auto note = [&](const fs::path& relative, char what)
    {
        manifest.emplace(Key(relative), what); // an earlier answer for this file stays
        return WriteManifest(game, manifest);
    };
    const auto fail = [&](const std::string& what)
    {
        report.error = T("No se pudo escribir ", "Could not write ") + what + T(". Cierra el juego y vuelve a intentarlo.", ". Close the game and try again.");
        return report;
    };
    const auto moveAside = [&](const fs::path& relative)
    {
        const fs::path file = game / relative, backup = BackupOf(file);
        std::error_code error;
        if (!ExistingBackupOf(file).empty()) // the first backup is the original; this one is not needed to go back
            fs::remove(file, error);
        else
            fs::rename(file, backup, error);
        return !error;
    };

    // Another copy of the loader under a different name would be loaded twice
    for (const char* name : kProxies)
    {
        if (name == loader || !fs::exists(game / name, ec) || identify(game / name) == Kind::Other)
            continue;
        const bool ours = manifest.count(name) != 0;
        if (!ours && !note(name, 'M'))
            return fail(kManifest);
        if (!moveAside(name))
            return fail(name);
        report.movedAside.push_back(name);
    }

    const auto put = [&](const fs::path& from, const fs::path& relative)
    {
        const fs::path to = game / relative;
        std::error_code error;
        fs::create_directories(to.parent_path(), error);
        // an earlier EVOLUTION-593 or renegado put there by hand: ours, there is nothing of the game's to keep
        if (fs::exists(to, error) && relative == fs::path(loader) && !manifest.count(Key(relative)) &&
            isOurs(relative))
        {
            if (!note(relative, 'N'))
                return false;
        }
        else if (fs::exists(to, error))
        {
            if (Same(from, to))
                return true; // already there: if it isn't ours it stays when uninstalling
            if (!manifest.count(Key(relative)))
            {
                if (!note(relative, 'R') || !moveAside(relative))
                    return false;
                report.movedAside.push_back(Key(relative));
            }
        }
        else if (!note(relative, 'N'))
            return false;
        fs::copy_file(from, to, fs::copy_options::overwrite_existing, error);
        return !error;
    };

    // Settings: those of an earlier EVOLUTION-593 or renegado are the user's and stay; anyone else's are put aside
    const fs::path ini = "OptiScaler.ini";
    report.keptSettings = report.updated && fs::exists(game / ini, ec);
    if (report.keptSettings ? !note(ini, 'N') : !put(source / ini, ini)) // on the list in both cases: uninstalling takes it away
        return fail("OptiScaler.ini");

    for (const char* folder : { "OptiScaler", "Licenses", "MFG-Unlocker" })
    {
        if (!fs::is_directory(source / folder, ec))
            continue;
        for (const auto& entry : fs::recursive_directory_iterator(source / folder, ec))
        {
            if (!entry.is_regular_file())
                continue;
            const fs::path relative = fs::relative(entry.path(), source);
            if (skip && skip(relative))
                continue;
            if (report.keptSettings && relative == kFinderSettings && fs::exists(game / relative, ec))
                continue; // the same as OptiScaler.ini: the user's stay
            if (!put(entry.path(), relative))
                return fail(Key(relative));
        }
    }

    // Always ours, also when it was put there by hand: uninstalling takes it away
    if (fs::exists(source / kReShadeRemover, ec))
    {
        manifest[kReShadeRemover] = 'N';
        if (!WriteManifest(game, manifest))
            return fail(kManifest);
        fs::copy_file(source / kReShadeRemover, game / kReShadeRemover, fs::copy_options::overwrite_existing, ec);
        if (ec)
            return fail(kReShadeRemover);
    }

    // The loader goes last: the game only finds EVOLUTION-593 once the rest is in place
    if (!put(source / "OptiScaler.dll", loader))
        return fail(loader);

    // From here on the list has the new name; renegado's list and uninstaller go only once it is written
    if (!WriteManifest(game, manifest))
        return fail(kManifest);
    fs::remove(game / kOldManifest, ec);
    fs::remove(game / "renegado-desinstalar.exe", ec);

    report.ok = true;
    return report;
}

inline Report Uninstall(const fs::path& game)
{
    Report report;
    const Manifest manifest = ReadManifest(game);
    if (manifest.empty())
    {
        report.error = T("No encuentro la lista de instalación (evolution-593-instalado.txt). No se tocó nada.",
                         "The list of what was installed (evolution-593-instalado.txt) is missing. Nothing was touched.");
        return report;
    }

    std::error_code ec;
    for (const auto& [key, what] : manifest)
    {
        const fs::path relative = FromKey(key), file = game / relative, backup = ExistingBackupOf(file);
        // only files inside the game folder
        if (relative.is_absolute() || std::find(relative.begin(), relative.end(), fs::path("..")) != relative.end())
            continue;
        std::error_code error;
        if (what == 'N')
        {
            if (fs::is_regular_file(file, error))
                fs::remove(file, error);
            else
                error.clear(); // never got there
        }
        else if (!backup.empty())
        {
            fs::remove(file, error);
            fs::rename(backup, file, error);
            report.movedAside.push_back(key);
        }
        if (error)
        {
            report.error = T("No se pudo quitar ", "Could not remove ") + key + T(". Cierra el juego y vuelve a intentarlo.", ". Close the game and try again.");
            return report;
        }
    }

    // What MFG Unlocker wrote in its folder, when the folder was ours
    if (const auto finder = manifest.find(Key(kFinderSettings)); finder != manifest.end() && finder->second == 'N')
    {
        std::vector<fs::path> written;
        for (const auto& entry : fs::directory_iterator(game / kFinderSettings.parent_path(), ec))
        {
            const auto name = entry.path().filename().wstring();
            if (entry.is_regular_file(ec) && (name.rfind(L"RTXMFG-", 0) == 0 || name == L"RTX40MFG-UI-layout.ini"))
                written.push_back(entry.path());
        }
        for (const auto& file : written)
            fs::remove(file, ec);
    }

    // Folders left empty, deepest first; one with anything in it stays
    for (const auto& [key, what] : manifest)
        for (fs::path folder = FromKey(key).parent_path(); !folder.empty(); folder = folder.parent_path())
            if (fs::is_directory(game / folder, ec) && fs::is_empty(game / folder, ec))
                fs::remove(game / folder, ec);

    // Its own notes, under both names
    std::vector<fs::path> notes { game / kManifest, game / kOldManifest, game / "evolution-593-deshacer.ini", game / "renegado-deshacer.ini" };
    for (const auto& entry : fs::directory_iterator(game, ec))
    {
        const auto name = entry.path().filename().wstring();
        if ((name.rfind(L"evolution-593-arranque-", 0) == 0 || name.rfind(L"renegado-arranque-", 0) == 0) &&
            entry.path().extension() == L".txt")
            notes.push_back(entry.path());
    }
    for (const auto& note : notes)
        fs::remove(note, ec);

    report.ok = true;
    return report;
}
} // namespace Ren
