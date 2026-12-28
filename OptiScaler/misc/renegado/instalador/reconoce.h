#pragma once
// EVOLUTION-593: what kind of game is in a folder, only by looking at its files (nothing is run and nothing is written).
// Our frame generator needs DirectX 12 or 11. The motion and the depth come from what the game gives its upscaler (DLSS, FSR
// or XeSS); in a game with none, MFG Unlocker looks for them. That the game has a frame generation of its own is not needed
#include <algorithm>
#include <array>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace Ren
{
namespace fs = std::filesystem;

enum class Verdict
{
    Ready,       // DirectX 12 and an upscaler
    ReadyDx11,   // DirectX 11 and an upscaler: its picture goes through DirectX 12
    NoUpscaler,  // DirectX 12, no upscaler found
    Doubtful,    // there is an upscaler's file, but nothing of the game asks for it: may have been left by a mod
    OnlyDx11,    // DirectX 11, no upscaler that the game asks for
    ReadyVulkan, // Vulkan and an upscaler: its picture goes through DirectX 12
    OnlyVulkan,  // Vulkan, no upscaler that the game asks for: there is nowhere to get depth and motion from
    Unknown,     // no graphics API found (a protected program, or a launcher)
    AntiCheat,
    Bits32,
    NoProgram
};

struct Game
{
    Verdict verdict = Verdict::NoProgram;
    fs::path root, program; // the game's whole folder, and its real program (the mod goes next to it)
    bool dx12 = false, dx11 = false, vulkan = false;
    bool dlss = false, fsr = false, xess = false; // their files, or the game's program asking for them
    bool asked = false;                           // the game's own program or engine names an upscaler
    bool ownFrames = false;                       // has a frame generation of its own
    bool nvidiaFrames = false;                    // NVIDIA's through Streamline: hands over its picture without the HUD
    std::string antiCheat;
};

inline std::wstring Lower(std::wstring s)
{
    std::transform(s.begin(), s.end(), s.begin(), ::towlower);
    return s;
}
inline bool Has(const std::wstring& s, const wchar_t* what) { return s.find(what) != std::wstring::npos; }

// Folders of mods: what is in them is not the game's
inline bool IsModFolder(const std::wstring& name)
{
    for (const wchar_t* mod : { L"optiscaler", L"d3d12_optiscaler", L"ilion", L"licenses", L"reshade-shaders" })
        if (name == mod)
            return true;
    return name.rfind(L"evolution-593", 0) == 0 || name.rfind(L"renegado", 0) == 0 || Has(name, L"mod antiguo");
}

// Folders that hold many games: the search never goes up to them
inline bool IsLibrary(const std::wstring& name)
{
    for (const wchar_t* library : { L"common", L"steamapps", L"games", L"juegos", L"gog games", L"juegos gog", L"epic games", L"xboxgames",
                                    L"program files", L"program files (x86)", L"desktop", L"escritorio", L"downloads", L"descargas" })
        if (name == library)
            return true;
    return false;
}

// Up from bin\x64, Binaries\Win64... to the game's folder: Unreal keeps DLSS far from the program
inline fs::path RootOf(const fs::path& folder)
{
    fs::path root = folder;
    std::error_code ec;
    for (int up = 0; up < 4; up++)
    {
        const std::wstring name = Lower(root.filename().wstring());
        const fs::path parent = root.parent_path();
        if (parent == root || parent == parent.root_path() || IsLibrary(Lower(parent.filename().wstring())))
            break;
        const bool inner = name.rfind(L"bin", 0) == 0 || name.rfind(L"x64", 0) == 0 || name.rfind(L"win64", 0) == 0 || name == L"wingdk" ||
                           name == L"retail" || fs::is_directory(parent / "Engine", ec);
        if (!inner)
            break;
        root = parent;
    }
    return root;
}

// The libraries a program asks Windows for when it starts, in lower case
inline std::vector<std::string> Imports(const fs::path& program)
{
    std::vector<std::string> names;
    std::ifstream in(program, std::ios::binary);
    const auto read = [&](uint64_t at, auto& value) { in.clear(), in.seekg((std::streamoff) at), in.read((char*) &value, sizeof(value)); return in.good(); };
    uint32_t pe = 0, table = 0;
    uint16_t sections = 0, optional = 0, magic = 0;
    if (!read(0x3C, pe) || !read(pe + 6, sections) || !read(pe + 20, optional) || !read(pe + 24, magic) || magic != 0x20B || !read(pe + 24 + 120, table) || table == 0)
        return names;
    const auto offset = [&](uint32_t address) -> uint64_t
    {
        for (uint32_t i = 0; i < sections; i++)
        {
            uint32_t s[4] {}; // virtual size, virtual address, size in the file, place in the file
            if (read(pe + 24ull + optional + 40ull * i + 8, s) && address >= s[1] && address < s[1] + std::max(s[0], s[2]))
                return uint64_t(address) - s[1] + s[3];
        }
        return 0;
    };
    const uint64_t first = offset(table);
    for (uint32_t i = 0; first != 0 && i < 512; i++)
    {
        uint32_t entry[5] {};
        if (!read(first + 20ull * i, entry) || entry[3] == 0)
            break;
        char name[64] {};
        const uint64_t at = offset(entry[3]);
        in.clear(), in.seekg((std::streamoff) at), in.read(name, sizeof(name) - 1);
        if (at == 0 || in.gcount() == 0)
            break;
        std::string text(name);
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return (char) ::tolower(c); });
        names.push_back(text);
    }
    return names;
}

// The name EVOLUTION-593 goes in under. DirectX games always load dxgi.dll; a Vulkan one may not (Indiana Jones), and then one it does
inline std::string ProxyFor(const Game& game)
{
    if (!game.vulkan || game.dx12 || game.dx11)
        return "dxgi.dll";
    const auto imports = Imports(game.program);
    for (const char* name : { "dxgi.dll", "winmm.dll", "version.dll", "dbghelp.dll", "wininet.dll", "winhttp.dll" })
        if (std::find(imports.begin(), imports.end(), name) != imports.end())
            return name;
    return "winmm.dll";
}

// Which of these texts are in the file, as plain or wide letters, in any case
inline std::vector<bool> FindTexts(const fs::path& file, const std::vector<std::string>& texts)
{
    std::vector<bool> found(texts.size(), false);
    std::ifstream in(file, std::ios::binary);
    constexpr size_t kChunk = 8 << 20, kKeep = 128;
    std::vector<char> data(kChunk + kKeep);
    using Searcher = std::boyer_moore_horspool_searcher<std::string::const_iterator>;
    std::vector<std::string> doubled;
    for (const auto& t : texts)
    {
        std::string w;
        for (char c : t)
            w += c, w += '\0';
        doubled.push_back(w);
    }
    size_t kept = 0;
    while (in)
    {
        in.read(data.data() + kept, kChunk);
        const size_t size = kept + (size_t) in.gcount();
        if (in.gcount() == 0)
            break;
        for (size_t i = kept; i < size; i++)
            if (data[i] >= 'A' && data[i] <= 'Z')
                data[i] += 32;
        bool all = true;
        for (size_t t = 0; t < texts.size(); t++)
        {
            for (const std::string* what : { &texts[t], (const std::string*) &doubled[t] })
                if (!found[t])
                    found[t] = std::search(data.begin(), data.begin() + size, Searcher(what->begin(), what->end())) != data.begin() + size;
            all = all && found[t];
        }
        if (all)
            break;
        kept = std::min(size, kKeep);
        std::memmove(data.data(), data.data() + size - kept, kept);
    }
    return found;
}

// 32 or 64 bits, 0 when it is not a program
inline int BitsOf(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    char head[64] {};
    if (!in.read(head, 64) || head[0] != 'M' || head[1] != 'Z')
        return 0;
    uint32_t at = 0;
    std::memcpy(&at, head + 60, 4);
    char pe[6] {};
    if (!in.seekg(at) || !in.read(pe, 6) || pe[0] != 'P' || pe[1] != 'E')
        return 0;
    uint16_t machine = 0;
    std::memcpy(&machine, pe + 4, 2);
    return machine == 0x8664 ? 64 : machine == 0x014c ? 32 : 0;
}

inline bool IsHelperProgram(const std::wstring& name)
{
    for (const wchar_t* helper : { L"unins", L"setup", L"install", L"crash", L"redist", L"vc_", L"dxwebsetup", L"anticheat", L"start_protected", L"report",
                                   L"server", L"cefprocess", L"cef_", L"webhelper", L"subprocess", L"launcher", L"evolution-593", L"renegado", L"ffmpeg",
                                   L"dotnet", L"touchup", L"cleanup", L"bench", L"config", L"beservice", L"modkit", L"editor", L"creationkit" })
        if (Has(name, helper))
            return true;
    return false;
}

// picked: a folder, or the game's .exe
inline Game Recognise(const fs::path& picked)
{
    Game game;
    std::error_code ec;
    const bool isFile = fs::is_regular_file(picked, ec);
    fs::path folder = isFile ? picked.parent_path() : picked;
    if (!folder.has_filename()) // "K:\Game\"
        folder = folder.parent_path();
    game.root = RootOf(folder);

    // The whole game is looked over once: its programs, the upscalers' files and the anti-cheats
    std::vector<fs::path> programs;
    size_t seen = 0;
    for (auto it = fs::recursive_directory_iterator(game.root, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator() && seen < 150000; it.increment(ec), seen++)
    {
        const std::wstring name = Lower(it->path().filename().wstring());
        std::error_code e;
        const bool isFolder = it->is_directory(e);
        if (isFolder && (IsModFolder(name) || it.depth() >= 9))
        {
            it.disable_recursion_pending();
            continue;
        }
        if (Has(name, L"easyanticheat") || name == L"start_protected_game.exe")
            game.antiCheat = "Easy Anti-Cheat";
        else if (name == L"battleye" || name == L"beservice.exe" || name == L"beservice_x64.exe")
            game.antiCheat = "BattlEye";
        else if (Has(name, L"eaanticheat"))
            game.antiCheat = "EA AntiCheat";
        else if (name == L"gameguard" || name == L"gameguard.des")
            game.antiCheat = "GameGuard";
        else if (Has(name, L"xigncode") || Has(name, L"anticheatexpert"))
            game.antiCheat = "XIGNCODE / ACE";
        if (isFolder)
            continue;
        const std::wstring extension = Lower(it->path().extension().wstring());
        if (extension == L".exe" && !IsHelperProgram(name))
            programs.push_back(it->path());
        if (extension != L".dll")
            continue;
        game.dlss = game.dlss || name == L"nvngx_dlss.dll" || name == L"nvngx_dlssd.dll" || name == L"sl.dlss.dll";
        game.xess = game.xess || name == L"libxess.dll";
        game.fsr = game.fsr || name.rfind(L"ffx_fsr", 0) == 0 || name == L"amd_fidelityfx_dx12.dll" || name == L"amd_fidelityfx_upscaler_dx12.dll";
        game.nvidiaFrames = game.nvidiaFrames || name == L"sl.dlss_g.dll";
        game.ownFrames = game.ownFrames || name == L"nvngx_dlssg.dll" || name == L"sl.dlss_g.dll" || name == L"amd_fidelityfx_framegeneration_dx12.dll" ||
                         name == L"libxess_fg.dll" || Has(name, L"frameinterpolation");
    }

    // The real program: Unreal's "Shipping" one, else the biggest, the DirectX 12 one if there are two. Under what was picked
    double best = -1.0;
    for (const auto& program : programs)
    {
        const std::wstring name = Lower(program.filename().wstring()), in = Lower(program.parent_path().filename().wstring());
        std::error_code e;
        double score = std::min(400.0, fs::file_size(program, e) / 1048576.0);
        if (Has(name, L"-shipping"))
            score += 1000.0;
        if (Has(name, L"dx12") || Has(in, L"dx12") || Has(name, L"d3d12"))
            score += 500.0;
        if (Has(name, L"dx11") || Has(name, L"vulkan"))
            score -= 200.0;
        if (isFile && program == picked)
            score += 450.0; // what the user chose counts, but Unreal's starter in the root is not the game
        else if (program.parent_path() == folder)
            score += 60.0;
        if (score > best)
            best = score, game.program = program;
    }
    if (game.program.empty())
        return game;

    // Which graphics it uses: what the program and the libraries next to it name
    std::vector<fs::path> look { game.program };
    for (const auto& entry : fs::directory_iterator(game.program.parent_path(), ec))
    {
        const std::wstring name = Lower(entry.path().filename().wstring());
        std::error_code e;
        if (Lower(entry.path().extension().wstring()) != L".dll" || entry.file_size(e) > (300ull << 20))
            continue;
        if (name.rfind(L"d3d12", 0) == 0) // Microsoft's own, next to games made for DirectX 12
        {
            game.dx12 = game.dx12 || name == L"d3d12core.dll";
            continue;
        }
        bool runtime = false; // these name every API, whatever the game uses; and the loaders of mods
        for (const wchar_t* other : { L"nvngx", L"sl.", L"amd_", L"ffx_", L"libxe", L"dxgi", L"d3d", L"dxcompiler", L"dxil", L"steam_api", L"galaxy", L"eossdk", L"bink",
                                      L"winmm", L"version", L"dbghelp", L"wininet", L"winhttp", L"reshade", L"openvr", L"openxr", L"nvlowlatency", L"gfsdk",
                                      L"optiscaler", L"vulkan", L"nrc_", L"nvtt", L"tbb", L"libcef", L"igdext", L"nvapi", L"dstorage", L"libegl", L"libglesv2",
                                      L"nvofa", L"nvsdk", L"discord", L"overlay" })
            runtime = runtime || name.rfind(other, 0) == 0;
        if (!runtime)
            look.push_back(entry.path());
    }
    if (fs::exists(game.program.parent_path() / "D3D12" / "D3D12Core.dll", ec))
        game.dx12 = true;
    const std::vector<std::string> texts { "d3d12.dll",  "d3d12createdevice", "d3d11.dll", "vulkan-1.dll", "vkcreateinstance", "nvsdk_ngx", "nvngx_dlss",
                                           "sl.interposer.dll", "ffxfsr", "libxess", "xessd3d12", "amd_fidelityfx" };
    uintmax_t total = 0;
    for (const auto& file : look)
    {
        std::error_code e;
        total += fs::file_size(file, e);
        if (total > (1200ull << 20)) // enough: the program itself was the first
            break;
        const auto f = FindTexts(file, texts);
        game.dx12 = game.dx12 || f[0] || f[1];
        game.dx11 = game.dx11 || f[2];
        game.vulkan = game.vulkan || f[3] || f[4];
        game.asked = game.asked || f[5] || f[6] || f[7] || f[8] || f[9] || f[10] || f[11];
        game.fsr = game.fsr || f[8]; // built into the game, with no file of its own
        if (&file == &look.front() && game.vulkan && !f[0] && !f[1]) // the program's word counts more than that of a library
        {
            game.dx12 = game.dx11 = false;
            break;
        }
    }
    // Unreal's plugins ask for theirs from their own folder: a file deep in the game, away from the program, is the game's
    if (!game.asked && (game.dlss || game.xess || game.fsr))
    {
        bool besideProgram = false;
        for (const char* loose : { "nvngx_dlss.dll", "nvngx_dlssd.dll", "sl.dlss.dll", "libxess.dll", "amd_fidelityfx_dx12.dll", "amd_fidelityfx_upscaler_dx12.dll" })
            besideProgram = besideProgram || fs::exists(game.program.parent_path() / loose, ec);
        game.asked = !besideProgram;
    }

    const bool upscaler = game.dlss || game.fsr || game.xess;
    game.verdict = !game.antiCheat.empty()      ? Verdict::AntiCheat
                   : BitsOf(game.program) == 32 ? Verdict::Bits32
                   : game.dx12                  ? (!upscaler ? Verdict::NoUpscaler : game.asked ? Verdict::Ready : Verdict::Doubtful)
                   : game.vulkan                ? (upscaler && game.asked ? Verdict::ReadyVulkan : Verdict::OnlyVulkan)
                   : game.dx11                  ? (upscaler && game.asked ? Verdict::ReadyDx11 : Verdict::OnlyDx11)
                                                : Verdict::Unknown;
    return game;
}

// The value of a setting in its section, in lower case; empty when it isn't there
inline std::string GetIni(const fs::path& file, const std::string& section, const std::string& key)
{
    std::ifstream in(file, std::ios::binary);
    bool inside = false;
    for (std::string line; std::getline(in, line);)
    {
        if (!line.empty() && line[0] == '[')
            inside = line.rfind("[" + section + "]", 0) == 0;
        else if (inside && line.rfind(key, 0) == 0)
        {
            const size_t equals = line.find_first_not_of(" \t", key.size());
            if (equals == std::string::npos || line[equals] != '=')
                continue;
            const size_t first = line.find_first_not_of(" \t\r", equals + 1);
            if (first == std::string::npos)
                return {};
            std::string value = line.substr(first, line.find_last_not_of(" \t\r") - first + 1);
            std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return (char) ::tolower(c); });
            return value;
        }
    }
    return {};
}

// Writes Key=value in its section of the settings, adding the line when it isn't there
inline bool SetIni(const fs::path& file, const std::string& section, const std::string& key, const std::string& value)
{
    std::ifstream in(file, std::ios::binary);
    if (!in)
        return false;
    std::vector<std::string> lines;
    for (std::string line; std::getline(in, line);)
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        lines.push_back(line);
    }
    in.close();
    size_t header = lines.size();
    bool inside = false, done = false;
    for (size_t i = 0; i < lines.size() && !done; i++)
    {
        if (!lines[i].empty() && lines[i][0] == '[')
        {
            inside = lines[i].rfind("[" + section + "]", 0) == 0;
            if (inside)
                header = i;
        }
        else if (inside && lines[i].rfind(key, 0) == 0)
        {
            const size_t next = lines[i].find_first_not_of(" \t", key.size());
            if (next != std::string::npos && lines[i][next] == '=')
                lines[i] = key + "=" + value, done = true;
        }
    }
    if (!done && header == lines.size())
        lines.push_back("[" + section + "]");
    if (!done)
        lines.insert(lines.begin() + header + 1, key + "=" + value);
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    for (const auto& line : lines)
        out << line << "\r\n";
    out.flush();
    return out.good();
}
} // namespace Ren
