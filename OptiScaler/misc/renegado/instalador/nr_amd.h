#pragma once
// EVOLUTION-593: Neural Rendering on Radeon. Puts DLSSNR-AMD (mochizuki0323, MIT) in the game where its author does:
// OptiScaler\plugins\dlssnr-amd.asi, dlssnr-amd\ and dlssnr-amd.ini. The networks' weights are NVIDIA's: never in the
// package, made here from the user's own nvngx_dlssnr.dll. The same steps as its install.ps1, every result checked by SHA-256
#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "idioma.h"
#include "juegos.h"
#include "nucleo.h"
#include "reconoce.h"

namespace NrAmd
{
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

inline const char* kSilver = "CC_SILVER_AARDWOLD";
inline const char* kSmall = "CC_SMALL_FP8";
inline const char* kSilverSha = "2b41c888cf4155b8958c665ba64018ab0bd25c85fc71a2b6db86d0d04d1f7fbd";
inline const char* kSmallSha = "7e966e2639dbec6596aa0bac3b8761137d2c40ca8cb4aca30df7ca10043c6e33";

inline fs::path Data(const fs::path& game) { return game / L"dlssnr-amd"; }
inline fs::path Plugin(const fs::path& game) { return game / L"OptiScaler" / L"plugins" / L"dlssnr-amd.asi"; }
inline fs::path Aside(const fs::path& file) { return fs::path(file.wstring() + L".antes-evolution-593"); }
// In Data, only when we made it. Someone who put DLSSNR-AMD there themselves gets theirs back on uninstall
inline const wchar_t* kMark = L"evolution-593.txt";
// Where version 0.1.0 of the mod had it, with a link in the game's folder
inline fs::path Old(const fs::path& game) { return game / L"EVOLUTION-593" / L"NR"; }
inline bool IsLink(const fs::path& folder)
{
    const DWORD a = GetFileAttributesW(folder.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT);
}

inline Bytes Load(const fs::path& file)
{
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    if (ec)
        return {};
    Bytes data((size_t) size);
    std::ifstream in(file, std::ios::binary);
    in.read((char*) data.data(), (std::streamsize) data.size());
    return in ? data : Bytes {};
}
inline bool Save(const fs::path& file, const Bytes& data)
{
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write((const char*) data.data(), (std::streamsize) data.size());
    out.close();
    return (bool) out;
}
inline std::string Sha256(const Bytes& data)
{
    UCHAR hash[32] {};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, (PUCHAR) data.data(), (ULONG) data.size(), hash, sizeof hash) != 0)
        return {};
    std::string text;
    char two[3];
    for (const auto b : hash)
    {
        snprintf(two, sizeof two, "%02x", b);
        text += two;
    }
    return text;
}

// 4 = RDNA 4, 3 = RDNA 3 or 3.5, 0 = no card that can. An NVIDIA card in the PC, or two generations: 0, not guessed
inline int Generation(const fs::path& source)
{
    std::map<unsigned, int> known;
    std::ifstream ids(source / L"gpu-ids.txt");
    for (std::string line; std::getline(ids, line);)
        if (unsigned id = 0, gen = 0; sscanf_s(line.c_str(), "%x rdna%u", &id, &gen) == 2)
            known[id] = (int) gen;
    int found = 0;
    DISPLAY_DEVICEW device { sizeof(device) };
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &device, 0); i++)
    {
        const auto id = Ren::Lower(device.DeviceID);
        if (Ren::Has(id, L"ven_10de"))
            return 0;
        const auto at = id.find(L"dev_");
        if (!Ren::Has(id, L"ven_1002") || at == std::wstring::npos)
            continue;
        const auto it = known.find((unsigned) wcstoul(id.c_str() + at + 4, nullptr, 16));
        if (it == known.end() || it->second < 3)
            continue;
        if (found && found != it->second)
            return 0;
        found = it->second;
    }
    return found;
}

// The weights of an _OPTIMIZED network: the difference file holds each changed entry XOR the model's own. An entry the
// model does not have ("performance/<name>") is added after them, XOR the one named after the slash
inline Bytes ApplyDelta(const Bytes& base, const Bytes& delta)
{
    struct Entry
    {
        uint64_t offset, size;
    };
    const auto u32 = [](const Bytes& b, size_t at) { uint32_t v; memcpy(&v, b.data() + at, 4); return v; };
    const auto u64 = [](const Bytes& b, size_t at) { uint64_t v; memcpy(&v, b.data() + at, 8); return v; };
    const auto fits = [](const Bytes& b, uint64_t at, uint64_t n) { return at <= b.size() && n <= b.size() - at; };
    if (!fits(base, 0, 16) || !fits(delta, 0, 12) || memcmp(base.data(), "NRMODEL1", 8) || memcmp(delta.data(), "NRXDIFF1", 8))
        return {};
    std::map<std::string, Entry> index;
    const uint32_t count = u32(base, 8);
    size_t at = 16;
    for (uint32_t k = 0; k < count; k++)
    {
        if (!fits(base, at, 4) || !fits(base, at + 4, (uint64_t) u32(base, at) + 16))
            return {};
        const uint32_t n = u32(base, at);
        const Entry e { u64(base, at + 4 + n), u64(base, at + 12 + n) };
        if (!fits(base, e.offset, e.size))
            return {};
        index[std::string((const char*) base.data() + at + 4, n)] = e;
        at += 4 + (size_t) n + 16;
    }
    const size_t indexEnd = at;

    Bytes pack = base;
    std::vector<std::pair<std::string, Bytes>> added;
    at = 12;
    for (uint32_t k = 0, changes = u32(delta, 8); k < changes; k++)
    {
        if (!fits(delta, at, 4) || !fits(delta, at + 4, (uint64_t) u32(delta, at) + 8))
            return {};
        const uint32_t n = u32(delta, at);
        const std::string name((const char*) delta.data() + at + 4, n);
        const uint64_t size = u64(delta, at + 4 + n);
        at += 4 + (size_t) n + 8;
        if (!fits(delta, at, size))
            return {};
        const uint8_t* change = delta.data() + at;
        at += (size_t) size;
        auto it = index.find(name);
        const bool isNew = it == index.end();
        if (isNew)
            it = index.find(name.substr(name.find('/') + 1)); // no slash: the same name, not found again
        if (it == index.end() || it->second.size != size)
            return {};
        const size_t from = (size_t) it->second.offset;
        if (isNew)
        {
            Bytes bytes(base.begin() + from, base.begin() + from + (size_t) size);
            for (size_t i = 0; i < size; i++)
                bytes[i] ^= change[i];
            added.emplace_back(name, std::move(bytes));
        }
        else
            for (size_t i = 0; i < size; i++)
                pack[from + i] ^= change[i];
    }
    if (at != delta.size())
        return {};
    if (added.empty())
        return pack;

    uint64_t grow = 0;
    for (const auto& [name, bytes] : added)
        grow += 4 + name.size() + 16;
    Bytes out;
    const auto put = [&](const void* p, size_t n) { out.insert(out.end(), (const uint8_t*) p, (const uint8_t*) p + n); };
    const uint32_t total = count + (uint32_t) added.size();
    put(pack.data(), 8);
    put(&total, 4);
    put(pack.data() + 12, 4);
    for (size_t p = 16; p < indexEnd;)
    {
        const uint32_t n = u32(pack, p);
        const uint64_t moved = u64(pack, p + 4 + n) + grow;
        put(pack.data() + p, 4 + (size_t) n);
        put(&moved, 8);
        put(pack.data() + p + 12 + n, 8);
        p += 4 + (size_t) n + 16;
    }
    uint64_t end = pack.size() + grow;
    for (const auto& [name, bytes] : added)
    {
        const uint32_t n = (uint32_t) name.size();
        const uint64_t size = bytes.size();
        put(&n, 4);
        put(name.data(), n);
        put(&end, 8);
        put(&size, 8);
        end += size;
    }
    put(pack.data() + indexEnd, pack.size() - indexEnd);
    for (const auto& [name, bytes] : added)
        put(bytes.data(), bytes.size());
    return out;
}

// The version of nvngx_dlssnr.dll: 2 = 310.9.16 (every network), 1 = 310.8.0 (only the slow ones), 0 = not one that works
inline int DllRank(const fs::path& dll)
{
    DWORD unused = 0;
    const DWORD size = GetFileVersionInfoSizeW(dll.c_str(), &unused);
    std::vector<BYTE> data(size);
    VS_FIXEDFILEINFO* info = nullptr;
    UINT length = 0;
    if (!size || !GetFileVersionInfoW(dll.c_str(), 0, size, data.data()) || !VerQueryValueW(data.data(), L"\\", (void**) &info, &length) || !info)
        return 0;
    const auto a = HIWORD(info->dwFileVersionMS), b = LOWORD(info->dwFileVersionMS), c = HIWORD(info->dwFileVersionLS);
    return a != 310 ? 0 : b == 9 && c == 16 ? 2 : b == 8 && c == 0 ? 1 : 0;
}

// The user's own copy: beside the installer, in the game, or in another game of theirs in Steam. Folders only so deep
inline fs::path FindDll(const fs::path& game, const fs::path& beside)
{
    std::vector<std::pair<fs::path, int>> places { { beside, 1 }, { game, 3 } };
    for (const auto& library : Juegos::SteamLibraries())
        places.emplace_back(library / L"common", 5);
    fs::path best;
    int rank = 0;
    for (const auto& [place, depth] : places)
    {
        std::error_code ec;
        for (auto it = fs::recursive_directory_iterator(place, fs::directory_options::skip_permission_denied, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        {
            if (it.depth() >= depth)
                it.disable_recursion_pending();
            if (_wcsicmp(it->path().filename().c_str(), L"nvngx_dlssnr.dll") != 0)
                continue;
            if (const int r = DllRank(it->path()); r > rank)
            {
                rank = r;
                best = it->path();
            }
        }
        if (rank == 2)
            break;
    }
    return best;
}

inline fs::path PickDll()
{
    wchar_t path[32768] {};
    OPENFILENAMEW open { sizeof(open) };
    open.lpstrFilter = L"nvngx_dlssnr.dll\0nvngx_dlssnr*.dll\0";
    open.lpstrFile = path;
    open.nMaxFile = 32768;
    open.lpstrTitle = Ren::T(L"Elige el archivo nvngx_dlssnr.dll", L"Choose the file nvngx_dlssnr.dll");
    open.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    return GetOpenFileNameW(&open) ? fs::path(path) : fs::path();
}

inline bool Run(const fs::path& program, const std::vector<std::wstring>& arguments)
{
    std::wstring line = L"\"" + program.wstring() + L"\"";
    for (const auto& a : arguments)
        line += L" \"" + a + L"\"";
    STARTUPINFOW start { sizeof(start) };
    PROCESS_INFORMATION process {};
    if (!CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &start, &process))
        return false;
    DWORD code = 1;
    if (WaitForSingleObject(process.hProcess, 300000) == WAIT_OBJECT_0)
        GetExitCodeProcess(process.hProcess, &code);
    else
        TerminateProcess(process.hProcess, 1);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return code == 0;
}

inline bool ModelIs(const fs::path& file, const std::string& sha)
{
    std::error_code ec;
    return fs::exists(file, ec) && Sha256(Load(file)) == sha;
}
// The user may have the weights already, from an earlier install
inline fs::path Weights(const fs::path& game, const char* name, const std::string& sha)
{
    const std::string file = std::string(name) + ".bin";
    for (const auto& place : { Data(game), Old(game) / L"Mochizuki" / L"Modelos" })
        if (ModelIs(place / file, sha))
            return place / file;
    return {};
}
inline bool HasBase(const fs::path& game) { return !Weights(game, kSilver, kSilverSha).empty(); }
inline bool HasFast(const fs::path& game) { return !Weights(game, kSmall, kSmallSha).empty(); }

inline std::string FirstWord(const fs::path& file)
{
    std::string word;
    std::ifstream(file) >> word;
    return word;
}

// Version 0.1.0's: the link first, it only points at the rest
inline void RemoveOld(const fs::path& game)
{
    std::error_code ec;
    if (!fs::is_directory(Old(game), ec))
        return;
    if (IsLink(Data(game)))
    {
        RemoveDirectoryW(Data(game).c_str());
        fs::remove(game / L"dlssnr-amd.ini", ec);
    }
    fs::remove_all(Old(game), ec);
}

// source: the package's NR-AMD folder. dll may be empty when the weights are already made. Returns what went wrong, "" fine
inline std::wstring Install(const fs::path& source, const fs::path& game, const fs::path& dll, int generation)
{
    std::error_code ec;
    if (!fs::exists(source / L"dlssnr-amd.asi", ec) || !fs::is_directory(source / L"dlssnr-amd", ec))
        return Ren::T(L"el paquete está incompleto: descomprímelo entero", L"the package is incomplete: extract all of it");
    if (const auto space = fs::space(game, ec); !ec && space.available < 2000ull << 20)
        return Ren::T(L"hacen falta 2 GB libres en el disco del juego", L"it needs 2 GB free on the game's disk");

    // All of it is made apart; the game's folder only changes when everything is right
    const fs::path fresh = game / L"dlssnr-amd.nuevo";
    struct Cleaner
    {
        fs::path folder;
        ~Cleaner()
        {
            std::error_code gone;
            fs::remove_all(folder, gone);
        }
    } cleaner { fresh };
    fs::remove_all(fresh, ec);
    fs::create_directories(fresh, ec);
    const auto cannotWrite = [] { return std::wstring(Ren::T(L"no se pudo escribir en la carpeta del juego. Cierra el juego y vuelve a intentarlo", L"could not write in the game's folder. Close the game and try again")); };
    const auto wentWrong = [] { return std::wstring(Ren::T(L"no salió bien la preparación de los datos: descomprime el paquete otra vez", L"preparing the data went wrong: extract the package again")); };
    if (!fs::is_directory(fresh, ec))
        return cannotWrite();

    const auto optimized = [](const std::wstring& n) { return n.rfind(L"CC_", 0) == 0 && n.find(L"_OPTIMIZED") != std::wstring::npos; };
    const auto everything = fs::copy_options::recursive | fs::copy_options::overwrite_existing;
    for (const auto& entry : fs::directory_iterator(source / L"dlssnr-amd", ec))
    {
        const auto name = entry.path().filename().wstring();
        // RDNA 3 uses the ones by level (..._OPTIMIZED-ultra), RDNA 4 the one without
        if (optimized(name) && (name.find(L"_OPTIMIZED-") != std::wstring::npos) != (generation == 3))
            continue;
        fs::copy(entry.path(), fresh / name, everything, ec);
        if (ec)
            return cannotWrite();
    }
    if (generation == 4)
    {
        std::vector<fs::path> others;
        for (const auto& entry : fs::directory_iterator(fresh / L"aco" / L"rdna3", ec))
            if (optimized(entry.path().filename().wstring()))
                others.push_back(entry.path());
        for (const auto& one : others)
            fs::remove_all(one, ec);
    }
    fs::copy(source / L"Licencias", fresh / L"Licencias", everything, ec);

    if (!dll.empty())
    {
        const bool ran = Run(source / L"model-tools" / L"dlssnr_extract_model.exe", { dll.wstring(), fresh.wstring() });
        if (!ran || !ModelIs(fresh / L"CC_SILVER_AARDWOLD.bin", kSilverSha) ||
            (fs::exists(fresh / L"CC_SMALL_FP8.bin", ec) && !ModelIs(fresh / L"CC_SMALL_FP8.bin", kSmallSha)))
            return Ren::T(L"ese nvngx_dlssnr.dll no sirve: tiene que ser la versión 310.9.16 o la 310.8.0, sin modificar", L"that nvngx_dlssnr.dll is no good: it has to be version 310.9.16 or 310.8.0, unmodified");
    }
    for (const auto& [name, sha] : { std::pair { kSilver, kSilverSha }, std::pair { kSmall, kSmallSha } })
        if (const auto file = fresh / (std::string(name) + ".bin"); !fs::exists(file, ec))
            if (const auto had = Weights(game, name, sha); !had.empty())
            {
                fs::copy_file(had, file, ec);
                if (ec)
                    return cannotWrite();
            }
    if (!fs::exists(fresh / L"CC_SILVER_AARDWOLD.bin", ec))
        return Ren::T(L"falta el archivo nvngx_dlssnr.dll", L"the file nvngx_dlssnr.dll is missing");

    // The faster networks, for this card's generation
    const bool quick = fs::exists(fresh / L"CC_SMALL_FP8.bin", ec);
    for (const char* name : { kSilver, kSmall })
    {
        if (name == kSmall && !quick)
            continue;
        const std::string fast = std::string(name) + "_OPTIMIZED";
        const fs::path data = generation == 4 ? source / fast : source / fast / "rdna3";
        const auto sha = FirstWord(data / (fast + ".bin.sha256"));
        const auto made = ApplyDelta(Load(fresh / (std::string(name) + ".bin")), Load(data / (fast + ".delta")));
        if (sha.empty() || made.empty() || Sha256(made) != sha)
            return wentWrong();
        const fs::path out = fresh / (fast + (generation == 4 ? "_RDNA4.bin" : ".bin"));
        if (!Save(out, made))
            return cannotWrite();
        if (generation != 3)
            continue;
        // RDNA 3's fastest levels keep part of the network in 4 bits
        const fs::path tools = source / L"model-tools", tables = fresh / (fast + "-ultra");
        const auto four = [&](const std::string& ending, bool sink)
        {
            const fs::path to = fresh / (fast + ending + ".bin");
            std::vector<std::wstring> words { L"--network", fs::path(fast).wstring() };
            if (sink)
                words.push_back(L"--sink");
            words.insert(words.end(), { out.wstring(), tables.wstring(), to.wstring() });
            const auto right = FirstWord(tools / (fast + ending + ".bin.sha256"));
            return !right.empty() && Run(tools / L"dlssnr-int4-weights.exe", words) && ModelIs(to, right);
        };
        if (!four("_INT4", false) || (name == kSmall && !four("_INT4_SINK", true)))
            return wentWrong();
    }

    // Its settings: the ones already there when they are of an install of ours, else its author's with the best network
    const fs::path to = Data(game), settings = game / L"dlssnr-amd.ini";
    const bool ours = !IsLink(to) && fs::exists(to / kMark, ec);
    fs::copy_file(source / L"dlssnr-amd.ini", fresh / L"dlssnr-amd.default.ini", fs::copy_options::overwrite_existing, ec);
    if (ec || !Ren::SetIni(fresh / L"dlssnr-amd.default.ini", "Network", "Model", std::string(quick ? kSmall : kSilver) + "_OPTIMIZED"))
        return cannotWrite();
    std::ofstream(fresh / kMark) << "DLSSNR-AMD (mochizuki0323, MIT), puesto por EVOLUTION-593\n";

    // Now the game's folder
    if (IsLink(to))
        RemoveOld(game);
    if (ours)
        fs::remove_all(to, ec);
    else if (fs::exists(to, ec))
        for (const auto& file : { to, settings, Plugin(game) })
            if (fs::exists(file, ec) && !fs::exists(Aside(file), ec))
                fs::rename(file, Aside(file), ec);
    fs::rename(fresh, to, ec);
    if (ec)
        return cannotWrite();
    if (!ours || !fs::exists(settings, ec))
        fs::copy_file(to / L"dlssnr-amd.default.ini", settings, fs::copy_options::overwrite_existing, ec);
    fs::create_directories(Plugin(game).parent_path(), ec);
    fs::copy_file(source / L"dlssnr-amd.asi", Plugin(game), fs::copy_options::overwrite_existing, ec);
    if (ec)
        return cannotWrite();
    RemoveOld(game);
    return L"";
}

// Everything of it in the game's folder, and back what was there before
inline void Uninstall(const fs::path& game)
{
    std::error_code ec;
    RemoveOld(game);
    const auto data = Data(game);
    if (IsLink(data) || !fs::exists(data / kMark, ec))
        return;
    fs::remove_all(data, ec);
    for (const auto& file : { game / L"dlssnr-amd.ini", game / L"dlssnr-amd.ini.nuevo", game / L"dlssnr-amd.log", game / L"dlssnr-amd-crash.dmp", Plugin(game) })
        fs::remove(file, ec);
    for (const auto& file : { data, game / L"dlssnr-amd.ini", Plugin(game) })
        if (fs::exists(Aside(file), ec))
            fs::rename(Aside(file), file, ec);
}
} // namespace NrAmd
