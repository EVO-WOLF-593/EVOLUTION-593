#pragma once
// EVOLUTION-593: the games installed on this PC, to choose one by its name. Only reads what the stores leave written:
// Steam, Epic, GOG, Ubisoft and Windows' list of programs. Then, folders of loose games (Juegos, Games, XboxGames...)
#include <windows.h>
#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <vector>
#include "reconoce.h"

namespace Juegos
{
namespace fs = std::filesystem;
using Ren::Has;
using Ren::Lower;

struct Game
{
    std::wstring name;
    fs::path folder;
    const wchar_t* store; // empty: loose
    std::wstring key, initials; // to search
};

inline std::wstring Utf8(const std::string& s)
{
    std::wstring out(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int) s.size(), nullptr, 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int) s.size(), out.data(), (int) out.size());
    return out;
}
inline std::string Text(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return { std::istreambuf_iterator<char>(in), {} };
}
// "key" "value" in Steam's files, "key": "value" in Epic's. From at, which moves on
inline std::wstring Value(const std::string& text, const char* key, size_t& at)
{
    const std::string quoted = std::string("\"") + key + "\"";
    at = text.find(quoted, at);
    if (at == std::string::npos)
        return {};
    at += quoted.size();
    size_t p = text.find_first_not_of(" \t:", at);
    if (p == std::string::npos || text[p] != '"')
        return {};
    std::string out;
    for (p++; p < text.size() && text[p] != '"'; p++)
    {
        if (text[p] == '\\' && p + 1 < text.size())
            p++;
        out += text[p];
    }
    at = p;
    return Utf8(out);
}
inline std::wstring Value(const std::string& text, const char* key)
{
    size_t at = 0;
    return Value(text, key, at);
}

inline std::wstring Registry(HKEY key, const wchar_t* inside, const wchar_t* name)
{
    wchar_t text[2048] {};
    DWORD bytes = sizeof text;
    return RegGetValueW(key, inside, name, RRF_RT_REG_SZ, nullptr, text, &bytes) == ERROR_SUCCESS ? text : L"";
}
inline void EachKey(HKEY root, const wchar_t* path, REGSAM view, const std::function<void(HKEY, const std::wstring&)>& use)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, path, 0, KEY_READ | view, &key) != ERROR_SUCCESS)
        return;
    wchar_t name[256];
    DWORD length = 256;
    for (DWORD i = 0; RegEnumKeyExW(key, i, name, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_NO_MORE_ITEMS; i++, length = 256)
        use(key, name);
    RegCloseKey(key);
}

inline std::vector<fs::path> Drives()
{
    std::vector<fs::path> drives;
    const DWORD there = GetLogicalDrives();
    for (wchar_t letter = L'C'; letter <= L'Z'; letter++)
        if (const std::wstring root = std::wstring(1, letter) + L":\\"; (there & (1u << (letter - L'A'))) && GetDriveTypeW(root.c_str()) == DRIVE_FIXED)
            drives.emplace_back(root);
    return drives;
}
// A disk can have changed its letter since the store wrote it down: the same folder in another disk
inline fs::path Existing(std::wstring written)
{
    std::erase(written, L'"');
    std::replace(written.begin(), written.end(), L'/', L'\\');
    while (written.size() > 3 && written.back() == L'\\')
        written.pop_back();
    if (written.size() < 4 || written[1] != L':')
        return {};
    std::error_code ec;
    const auto good = [&](const fs::path& p) { return fs::is_directory(p, ec) && !fs::is_empty(p, ec); };
    if (good(written))
        return written;
    for (const auto& drive : Drives())
        if (const fs::path other = drive / written.substr(3); good(other))
            return other;
    return {};
}

// "Marvel's Spider-Man" is found by "spiderman" and "Pokémon" by "pokemon": only letters without accents and numbers
inline std::wstring Fold(const std::wstring& text)
{
    std::wstring apart(text.size() * 4 + 8, L'\0');
    const int n = NormalizeString(NormalizationKD, text.c_str(), (int) text.size(), apart.data(), (int) apart.size());
    apart.resize(std::max(n, 0));
    std::wstring out;
    for (const wchar_t c : apart)
        if (iswalnum(c) && (c < 0x300 || c > 0x36F))
            out += (wchar_t) towlower(c);
    return out;
}
inline std::vector<std::wstring> Words(const std::wstring& text)
{
    std::vector<std::wstring> words(1);
    for (const wchar_t c : text)
        if (iswspace(c) || c == L'-' || c == L'_' || c == L':')
            words.emplace_back();
        else
            words.back() += c;
    for (auto& w : words)
        w = Fold(w);
    std::erase(words, L"");
    return words;
}
// Every word written is in the name, in any order. Or its initials: rdr2, gta
inline bool Matches(const Game& game, const std::wstring& written)
{
    const auto whole = Fold(written);
    if (whole.size() > 1 && game.initials.rfind(whole, 0) == 0)
        return true;
    for (const auto& word : Words(written))
        if (!Has(game.key, word.c_str()))
            return false;
    return true;
}

// "re": Red Dead and Resident Evil go before Assassin's Creed
inline bool Begins(const Game& game, const std::wstring& written)
{
    const auto whole = Fold(written);
    if (game.initials.rfind(whole, 0) == 0)
        return true;
    for (const auto& word : Words(game.name))
        if (word.rfind(whole, 0) == 0)
            return true;
    return game.key.rfind(whole, 0) == 0;
}

inline std::vector<fs::path> SteamLibraries()
{
    std::vector<fs::path> all;
    const fs::path steam = Registry(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
    if (steam.empty())
        return all;
    all.push_back(steam / L"steamapps");
    const auto list = Text(steam / L"steamapps" / L"libraryfolders.vdf");
    for (size_t at = 0; at != std::string::npos;)
        if (const auto path = Value(list, "path", at); !path.empty())
            all.push_back(fs::path(path) / L"steamapps");
    return all;
}

// Files that only games carry
inline bool LooksLikeGame(const fs::path& folder)
{
    std::error_code ec;
    int seen = 0;
    for (auto it = fs::recursive_directory_iterator(folder, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator() && seen < 6000; it.increment(ec), seen++)
    {
        if (it.depth() >= 5)
            it.disable_recursion_pending();
        const auto name = Lower(it->path().filename().wstring());
        for (const wchar_t* sign : { L"unityplayer.dll", L"gameassembly.dll", L"steam_api64.dll", L"galaxy64.dll", L"bink2w64.dll", L"sl.interposer.dll", L"libxess.dll",
                                     L"uplay_r1_loader64.dll", L"upc_r2_loader64.dll", L"microsoftgame.config" })
            if (name == sign)
                return true;
        if (name.rfind(L"nvngx_dlss", 0) == 0 || name.rfind(L"amd_fidelityfx", 0) == 0 || name.rfind(L"ffx_fsr", 0) == 0 || Has(name, L"-shipping.exe"))
            return true;
    }
    return false;
}

struct List
{
    std::vector<Game> games;

    static std::wstring Place(const fs::path& p) { return Lower(p.lexically_normal().wstring()) + L"\\"; }
    bool Known(const fs::path& folder) const // it, one inside it, or one it is inside of
    {
        const auto a = Place(folder);
        return std::any_of(games.begin(), games.end(), [&](const Game& g) { const auto b = Place(g.folder); return a.rfind(b, 0) == 0 || b.rfind(a, 0) == 0; });
    }
    void Add(std::wstring name, const fs::path& folder, const wchar_t* store)
    {
        if (folder.empty() || name.empty() || Known(folder))
            return;
        std::erase_if(name, [](wchar_t c) { return c == L'\x2122' || c == L'\xAE' || c == L'\xA9'; }); // (tm) and the like
        Game g { name, folder, store, Fold(name), L"" };
        for (const auto& word : Words(name))
            g.initials += iswdigit(word[0]) ? word : word.substr(0, 1);
        games.push_back(std::move(g));
    }
    void Sort()
    {
        std::sort(games.begin(), games.end(), [](const Game& a, const Game& b)
                  { return CompareStringEx(LOCALE_NAME_USER_DEFAULT, NORM_IGNORECASE | SORT_DIGITSASNUMBERS, a.name.c_str(), -1, b.name.c_str(), -1, nullptr, nullptr, 0) == CSTR_LESS_THAN; });
    }

    void Steam()
    {
        for (const auto& library : SteamLibraries())
        {
            std::error_code ec;
            for (const auto& entry : fs::directory_iterator(library, ec))
            {
                if (entry.path().extension() != L".acf")
                    continue;
                const auto text = Text(entry.path());
                const auto id = Value(text, "appid"), name = Value(text, "name"), folder = Value(text, "installdir");
                bool tool = folder.empty() || !(_wtoi(Value(text, "StateFlags").c_str()) & 4) || name.rfind(L"Proton ", 0) == 0;
                // Steam's own pieces, Wallpaper Engine, Lossless Scaling, Borderless Gaming, SteamVR
                for (const wchar_t* no : { L"228980", L"431960", L"993090", L"388080", L"250820" })
                    tool |= id == no;
                for (const wchar_t* no : { L"creation kit", L"soundtrack", L"dedicated server", L"steam linux runtime" })
                    tool |= Has(Lower(name), no);
                if (!tool)
                    Add(name, Existing((library / L"common" / folder).wstring()), L"Steam");
            }
        }
    }
    void Epic(const fs::path& manifests)
    {
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(manifests, ec))
        {
            if (entry.path().extension() != L".item")
                continue;
            const auto text = Text(entry.path());
            if (text.find("\"games\"") != std::string::npos) // not Unreal Engine or its pieces
                Add(Value(text, "DisplayName"), Existing(Value(text, "InstallLocation")), L"Epic");
        }
    }
    void Epic()
    {
        std::wstring data = Registry(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Epic Games\\EpicGamesLauncher", L"AppDataPath");
        if (data.empty())
        {
            wchar_t programs[MAX_PATH] {};
            GetEnvironmentVariableW(L"ProgramData", programs, MAX_PATH);
            data = std::wstring(programs) + L"\\Epic\\EpicGamesLauncher\\Data";
        }
        Epic(fs::path(data) / L"Manifests");
    }
    void Gog()
    {
        EachKey(HKEY_LOCAL_MACHINE, L"SOFTWARE\\GOG.com\\Games", KEY_WOW64_32KEY,
                [&](HKEY key, const std::wstring& id)
                {
                    if (Registry(key, id.c_str(), L"dependsOn").empty()) // an extra of another game has it
                        Add(Registry(key, id.c_str(), L"gameName"), Existing(Registry(key, id.c_str(), L"path")), L"GOG");
                });
    }
    void Windows()
    {
        const auto look = [&](HKEY key, const std::wstring& id)
        {
            const auto name = Registry(key, id.c_str(), L"DisplayName"), maker = Lower(Registry(key, id.c_str(), L"Publisher")), low = Lower(name);
            if (name.empty() || id.rfind(L"Steam App ", 0) == 0 || maker == L"gog.com") // those stores have been asked
                return;
            for (const wchar_t* no : { L"launcher", L"microsoft", L"nvidia", L"driver", L"ubisoft connect", L"online services" })
                if (Has(low, no) || Has(maker, no))
                    return;
            const auto folder = Existing(Registry(key, id.c_str(), L"InstallLocation"));
            if (folder.empty() || Has(Lower(folder.wstring()), L"\\appdata\\") || Has(Lower(folder.wstring()), L"\\common files\\") || Has(Lower(folder.wstring()), L"\\windows\\"))
                return;
            const wchar_t* store = id.rfind(L"Uplay Install", 0) == 0 ? L"Ubisoft" : maker == L"electronic arts" ? L"EA" : Has(maker, L"rockstar") ? L"Rockstar" : L"";
            if (*store || LooksLikeGame(folder))
                Add(name, folder, store);
        };
        const wchar_t* const programs = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
        EachKey(HKEY_LOCAL_MACHINE, programs, KEY_WOW64_32KEY, look);
        EachKey(HKEY_LOCAL_MACHINE, programs, KEY_WOW64_64KEY, look);
        EachKey(HKEY_CURRENT_USER, programs, 0, look);
    }
    // Folders of games, up to the second level of each disk and inside each other: D:\Juegos, H:\Cosas\Juegos\GOG Games...
    void Loose()
    {
        const auto holds = [](const std::wstring& name) { return Has(name, L"juegos") || Has(name, L"games") || name == L"epic"; };
        const std::function<void(const fs::path&, int, bool)> walk = [&](const fs::path& folder, int depth, bool inside)
        {
            std::error_code ec;
            for (const auto& entry : fs::directory_iterator(folder, fs::directory_options::skip_permission_denied, ec))
            {
                std::error_code e;
                const auto name = Lower(entry.path().filename().wstring());
                const DWORD how = GetFileAttributesW(entry.path().c_str());
                if (how == INVALID_FILE_ATTRIBUTES || !(how & FILE_ATTRIBUTE_DIRECTORY) || (how & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_SYSTEM)) || name == L"windows" ||
                    name[0] == L'$' || name == L"steamlibrary" || Has(name, L"launcher") || Has(name, L"online services"))
                    continue;
                if (holds(name) && depth < 5)
                    walk(entry.path(), depth + 1, true);
                else if (!inside && depth < 1)
                    walk(entry.path(), depth + 1, false);
                else if (inside && !Known(entry.path()) && LooksLikeGame(entry.path()))
                    Add(entry.path().filename().wstring(), entry.path(), (Has(Lower(folder.wstring()), L"xboxgames") || Has(Lower(folder.wstring()), L"xbox games")) ? L"Xbox" : L"");
            }
        };
        for (const auto& drive : Drives())
            walk(drive, 0, false);
    }
};

// Twice: what the stores say, at once, and with the loose ones, a little later
inline void Find(const std::function<void(const std::vector<Game>&, bool done)>& tell)
{
    List list;
    list.Steam();
    list.Epic();
    list.Gog();
    list.Sort();
    tell(list.games, false);
    list.Windows();
    list.Loose();
    list.Sort();
    tell(list.games, true);
}
} // namespace Juegos
