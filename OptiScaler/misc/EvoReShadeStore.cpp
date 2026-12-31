#include "pch.h"
#include "EvoReShadeStore.h"
#include "renegado/ReShadeZip.h"

#include <Util.h>

#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <thread>

// EVOLUTION-593: the effect store. See EvoReShadeStore.h
namespace EvoReShadeStore
{
namespace
{
namespace fs = std::filesystem;

constexpr size_t kMaxDownload = 256u << 20;
constexpr size_t kMaxEntry = 64u << 20;
constexpr const char* kListUrl = "https://raw.githubusercontent.com/crosire/reshade-shaders/list/EffectPackages.ini";
constexpr const char* kRoot = "reshade-shaders";
constexpr const char* kRecordName = "evolution-593.txt";

struct Failure
{
    Error error = Error::None;
    std::string detail;
};

// Thrown inside the background thread to end an install with a reason
struct Problem
{
    Error error;
    std::string detail;
};

std::mutex mutex;
std::atomic<uint64_t> revision { 0 };
List listState = List::None;
std::vector<Package> packages;
bool busy = false;
std::string installing; // lower case
std::map<std::string, Failure> failures;
std::vector<std::string> finished;
std::set<std::string> present; // file names under reshade-shaders, lower case
std::chrono::steady_clock::time_point scanned;
bool stale = true;

// ---- text and paths

std::string Lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c = (char) (c + 32);
    return s;
}

std::string Trim(const std::string& s)
{
    const size_t first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return {};
    return s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
}

bool EndsWith(const std::string& s, const char* end)
{
    return Lower(s).ends_with(end);
}

fs::path FromUtf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string ToUtf8(const fs::path& p)
{
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

// A file or folder name Windows takes as it is written
bool SafePart(const std::string& part)
{
    if (part.empty() || part.back() == '.' || part.back() == ' ')
        return false;

    for (unsigned char c : part)
        if (c < 32 || std::strchr("<>:\"/\\|?*", c))
            return false;

    const std::string stem = Lower(Trim(part.substr(0, part.find('.'))));
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul")
        return false;

    return !(stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) && stem[3] >= '0' &&
             stem[3] <= '9');
}

// Splits a relative path; false when it is absolute, goes up or has a strange name
bool SplitPath(const std::string& text, std::vector<std::string>& parts)
{
    parts.clear();
    if (text.empty() || text[0] == '/' || text[0] == '\\')
        return false;

    std::string part;
    for (size_t i = 0; i <= text.size(); ++i)
    {
        if (i < text.size() && text[i] != '/' && text[i] != '\\')
        {
            part += text[i];
            continue;
        }

        if (!part.empty() && part != ".")
        {
            if (!SafePart(part))
                return false;
            parts.push_back(part);
        }

        part.clear();
    }

    return !parts.empty();
}

std::string Join(const std::vector<std::string>& parts, size_t from = 0)
{
    std::string out;
    for (size_t i = from; i < parts.size(); ++i)
        out += (out.empty() ? "" : "/") + parts[i];
    return out;
}

std::string FileName(const std::string& path)
{
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string Folder(const std::string& path) // with its final slash
{
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash + 1);
}

fs::path Game() { return Util::ExePath().parent_path(); }

// The form two paths of the record are compared in
std::string Key(const fs::path& relative) { return Lower(ToUtf8(relative.lexically_normal())); }

bool Inside(const fs::path& relative)
{
    if (relative.has_root_path())
        return false;

    std::vector<std::string> parts;
    return SplitPath(ToUtf8(relative), parts) && parts.size() > 1 && Lower(parts[0]) == kRoot;
}

bool ReadFileBytes(const fs::path& path, std::string& out)
{
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    if (ec || size > kMaxDownload)
        return false;

    std::ifstream in(path, std::ios::binary);
    out.assign((size_t) size, '\0');
    return in && (size == 0 || in.read(out.data(), (std::streamsize) size).good());
}

bool WriteWhole(const fs::path& path, const std::string& data)
{
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);

    fs::path temporary = path;
    temporary += L".evo-tmp";

    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.write(data.data(), (std::streamsize) data.size());
        out.close();
        if (!out.good())
        {
            fs::remove(temporary, ec);
            return false;
        }
    }

    fs::rename(temporary, path, ec);
    if (!ec)
        return true;

    fs::remove(temporary, ec);
    return false;
}

// Every file under reshade-shaders, by lower case name
std::multimap<std::string, fs::path> ScanGame()
{
    std::multimap<std::string, fs::path> files;
    const fs::path game = Game();
    std::error_code ec;
    fs::recursive_directory_iterator it(game / kRoot, fs::directory_options::skip_permission_denied, ec), last;

    for (; !ec && it != last; it.increment(ec))
    {
        std::error_code typeError;
        if (!it->is_regular_file(typeError))
            continue;

        try
        {
            files.emplace(Lower(ToUtf8(it->path().filename())), it->path().lexically_relative(game));
        }
        catch (const std::exception&)
        {
            // a name that isn't valid Unicode can't be one of ours
        }
    }

    return files;
}

// ---- the record of what was installed

struct Line
{
    std::string effect, path;
};

std::vector<Line> ReadRecord()
{
    std::vector<Line> lines;
    std::string text;
    if (!ReadFileBytes(Game() / kRoot / kRecordName, text))
        return lines;

    for (size_t at = 0; at < text.size();)
    {
        size_t end = text.find('\n', at);
        if (end == std::string::npos)
            end = text.size();

        const std::string line = Trim(text.substr(at, end - at));
        const size_t bar = line.find('|');
        if (bar != std::string::npos && bar > 0 && bar + 1 < line.size())
            lines.push_back({ line.substr(0, bar), line.substr(bar + 1) });

        at = end + 1;
    }

    return lines;
}

bool WriteRecord(const std::vector<Line>& lines)
{
    const fs::path path = Game() / kRoot / kRecordName;
    std::error_code ec;

    if (lines.empty())
    {
        fs::remove(path, ec);
        return !ec;
    }

    std::string text;
    for (const auto& line : lines)
        text += line.effect + "|" + line.path + "\r\n";

    return WriteWhole(path, text);
}

// ---- the list

bool GithubRepo(const std::string& url, std::string& owner, std::string& repo)
{
    const std::string prefix = "https://github.com/";
    if (!url.starts_with(prefix))
        return false;

    const size_t slash = url.find('/', prefix.size());
    if (slash == std::string::npos)
        return false;

    const size_t next = url.find('/', slash + 1);
    if (next == std::string::npos)
        return false;

    owner = url.substr(prefix.size(), slash - prefix.size());
    repo = url.substr(slash + 1, next - slash - 1);
    return SafePart(owner) && SafePart(repo);
}

bool InstallPath(const std::string& text, fs::path& out)
{
    std::vector<std::string> parts;
    if (!SplitPath(text, parts) || Lower(parts[0]) != kRoot)
        return false;

    out = FromUtf8(Join(parts)).make_preferred();
    return true;
}

std::vector<std::string> Names(const std::string& text)
{
    std::vector<std::string> names;
    for (size_t at = 0; at <= text.size();)
    {
        size_t end = text.find(',', at);
        if (end == std::string::npos)
            end = text.size();

        const std::string name = Trim(text.substr(at, end - at));
        if (!name.empty())
            names.push_back(name);

        at = end + 1;
    }

    return names;
}

void AddPackage(std::map<std::string, std::string>& keys, std::vector<Package>& out)
{
    Package package;
    package.name = keys["packagename"];
    package.description = keys["packagedescription"];
    package.url = keys["downloadurl"];
    package.page = keys["repositoryurl"];
    package.required = keys["required"] == "1";

    std::string owner, repo;
    const std::string textures = keys["textureinstallpath"];

    if (package.name.empty() || !GithubRepo(package.url, owner, repo) ||
        !InstallPath(keys["installpath"], package.shaders) ||
        !InstallPath(textures.empty() ? "reshade-shaders\\Textures" : textures, package.textures))
        return;

    std::set<std::string> skip;
    for (const auto& name : Names(keys["denyeffectfiles"]))
        skip.insert(Lower(name));

    for (const auto& name : Names(keys["effectfiles"]))
        if (SafePart(name) && EndsWith(name, ".fx") && skip.insert(Lower(name)).second)
            package.effects.push_back(name);

    if (!package.effects.empty())
        out.push_back(std::move(package));
}

std::vector<Package> ParseList(const std::string& text)
{
    std::vector<Package> out;
    std::map<std::string, std::string> keys;

    for (size_t at = text.starts_with("\xEF\xBB\xBF") ? 3 : 0; at < text.size();)
    {
        size_t end = text.find('\n', at);
        if (end == std::string::npos)
            end = text.size();

        const std::string line = Trim(text.substr(at, end - at));
        at = end + 1;

        if (line.starts_with("["))
        {
            AddPackage(keys, out);
            keys.clear();
            continue;
        }

        const size_t equals = line.find('=');
        if (equals != std::string::npos)
            keys[Lower(Trim(line.substr(0, equals)))] = Trim(line.substr(equals + 1));
    }

    AddPackage(keys, out);
    return out;
}

// ---- downloads

struct Handle
{
    HINTERNET h = nullptr;
    ~Handle()
    {
        if (h)
            WinHttpCloseHandle(h);
    }
};

bool HttpsGet(const std::string& url, std::string& body)
{
    body.clear();
    const std::wstring wide = FromUtf8(url).wstring();

    URL_COMPONENTS parts {};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = (DWORD) -1;
    if (!WinHttpCrackUrl(wide.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS)
        return false;

    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
    path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);

    Handle session { WinHttpOpen(L"EVOLUTION-593", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                                 WINHTTP_NO_PROXY_BYPASS, 0) };
    Handle connection { session.h ? WinHttpConnect(session.h, host.c_str(), parts.nPort, 0) : nullptr };
    Handle request { connection.h
                         ? WinHttpOpenRequest(connection.h, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                              WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                         : nullptr };
    if (!request.h)
        return false;

    DWORD redirects = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    DWORD logon = WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH; // never send the user's Windows login
    DWORD disable = WINHTTP_DISABLE_COOKIES;
    WinHttpSetOption(request.h, WINHTTP_OPTION_REDIRECT_POLICY, &redirects, sizeof(redirects));
    WinHttpSetOption(request.h, WINHTTP_OPTION_AUTOLOGON_POLICY, &logon, sizeof(logon));
    WinHttpSetOption(request.h, WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof(disable));
    WinHttpSetTimeouts(request.h, 8000, 8000, 15000, 30000);

    if (!WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.h, nullptr))
        return false;

    DWORD code = 0, size = sizeof(code);
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &code, &size, WINHTTP_NO_HEADER_INDEX);
    if (code != 200)
        return false;

    DWORD expected = 0;
    size = sizeof(expected);
    const bool known = WinHttpQueryHeaders(request.h, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                                           WINHTTP_HEADER_NAME_BY_INDEX, &expected, &size, WINHTTP_NO_HEADER_INDEX);

    // A server that only trickles must not keep the store busy for ever
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(10);

    while (body.size() <= kMaxDownload && std::chrono::steady_clock::now() < deadline)
    {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.h, &available))
            return false;
        if (available == 0)
            return !known || body.size() == expected;

        const size_t old = body.size();
        body.resize(old + available);
        DWORD read = 0;
        if (!WinHttpReadData(request.h, body.data() + old, available, &read))
            return false;
        body.resize(old + read);
    }

    return false;
}

// The list or a package's zip; from the folder EVO_TIENDA instead of the internet when that is set (tests)
bool Fetch(const std::string& url, std::string& body)
{
    wchar_t folder[MAX_PATH] {};
    const DWORD length = GetEnvironmentVariableW(L"EVO_TIENDA", folder, MAX_PATH);
    bool ok = false;

    if (length > 0 && length < MAX_PATH)
    {
        std::string owner, repo;
        if (url == kListUrl)
            ok = ReadFileBytes(fs::path(folder) / L"EffectPackages.ini", body);
        else if (GithubRepo(url, owner, repo))
            ok = ReadFileBytes(fs::path(folder) / FromUtf8(owner + "-" + repo + ".zip"), body);
    }
    else
        ok = HttpsGet(url, body);

    if (ok)
        LOG_INFO("{}: {} bytes", url, body.size());
    else
        LOG_ERROR("{}: download failed", url);

    return ok;
}

// ---- zip

struct Entry
{
    std::string name; // with forward slashes
    uint32_t method = 0, crc = 0;
    size_t packed = 0, size = 0, local = 0;
};

struct Zip
{
    std::string data;
    std::vector<Entry> entries; // files with safe names only
};

bool ListZip(Zip& zip)
{
    using RenReShadeZip::Read;
    const std::string& d = zip.data;
    if (d.size() < 22)
        return false;

    const size_t lowest = d.size() > 22 + 0xFFFF ? d.size() - 22 - 0xFFFF : 0;

    for (size_t end = d.size() - 22 + 1; end-- > lowest;)
    {
        if (Read(d, end, 4) != 0x06054b50)
            continue;

        const size_t count = Read(d, end + 10, 2);
        const size_t dirSize = Read(d, end + 12, 4);
        const size_t dirOffset = Read(d, end + 16, 4);
        if (dirSize > end || dirOffset > end - dirSize)
            continue;

        const size_t base = end - dirSize - dirOffset;
        size_t at = base + dirOffset;
        zip.entries.clear();

        for (size_t i = 0; i < count; ++i)
        {
            if (at > end || end - at < 46 || Read(d, at, 4) != 0x02014b50)
                return false;

            const size_t nameLength = Read(d, at + 28, 2);
            const size_t skip = nameLength + Read(d, at + 30, 2) + Read(d, at + 32, 2);
            if (skip > end - at - 46)
                return false;

            Entry entry;
            entry.method = Read(d, at + 10, 2);
            entry.crc = Read(d, at + 16, 4);
            entry.packed = Read(d, at + 20, 4);
            entry.size = Read(d, at + 24, 4);
            entry.local = base + Read(d, at + 42, 4);

            const std::string name = d.substr(at + 46, nameLength);
            std::vector<std::string> parts;
            if (!name.empty() && name.back() != '/' && name.back() != '\\' && SplitPath(name, parts))
            {
                entry.name = Join(parts);
                zip.entries.push_back(std::move(entry));
            }

            at += 46 + skip;
        }

        return true;
    }

    return false;
}

std::string Unpack(const Zip& zip, const Entry& entry)
{
    using RenReShadeZip::Read;
    const std::string& d = zip.data;
    const Problem bad { Error::BadFile, "damaged zip entry " + entry.name };

    if (entry.size > kMaxEntry || entry.local > d.size() || d.size() - entry.local < 30 ||
        Read(d, entry.local, 4) != 0x04034b50)
        throw bad;

    const size_t data = entry.local + 30 + Read(d, entry.local + 26, 2) + Read(d, entry.local + 28, 2);
    if (data > d.size() || entry.packed > d.size() - data || entry.packed > (size_t) INT_MAX)
        throw bad;

    std::string out;
    if (entry.method == 0 && entry.packed == entry.size)
        out.assign(d, data, entry.size);
    else if (entry.method == 8)
    {
        out.assign(entry.size, '\0');
        if (stbi_zlib_decode_noheader_buffer(out.data(), (int) entry.size, d.data() + data, (int) entry.packed) !=
            (int) entry.size)
            throw bad;
    }
    else
        throw bad;

    if (RenReShadeZip::Crc32(out) != entry.crc)
        throw bad;

    return out;
}

void Open(const Package& package, Zip& zip)
{
    if (!Fetch(package.url, zip.data))
        throw Problem { Error::Network, "couldn't download " + package.url };
    if (!ListZip(zip))
        throw Problem { Error::BadFile, "not a whole zip: " + package.url };
}

// ---- what a shader mentions

std::vector<std::string> Includes(const std::string& text)
{
    std::vector<std::string> out;
    for (size_t at = 0; at < text.size();)
    {
        size_t end = text.find('\n', at);
        if (end == std::string::npos)
            end = text.size();

        std::string line = Trim(text.substr(at, end - at));
        at = end + 1;

        if (line.starts_with("\xEF\xBB\xBF"))
            line = Trim(line.substr(3));
        if (!line.starts_with("#"))
            continue;

        line = Trim(line.substr(1));
        if (!line.starts_with("include"))
            continue;

        line = Trim(line.substr(7));
        if (line.empty() || (line[0] != '"' && line[0] != '<'))
            continue;

        const size_t close = line.find(line[0] == '"' ? '"' : '>', 1);
        if (close != std::string::npos && close > 1)
            out.push_back(line.substr(1, close - 1));
    }

    return out;
}

void Images(const std::string& text, std::set<std::string>& out)
{
    for (size_t open = text.find('"'); open != std::string::npos; open = text.find('"', open + 1))
    {
        const size_t close = text.find_first_of("\"\n", open + 1);
        if (close == std::string::npos || text[close] != '"' || close - open > 261)
            continue;

        const std::string name = text.substr(open + 1, close - open - 1);
        for (const char* end : { ".png", ".jpg", ".jpeg", ".bmp", ".tga", ".dds" })
            if (EndsWith(name, end) && name.size() > std::strlen(end))
                out.insert(name);
    }
}

// The entry an include or texture means: beside the file that names it, then under the root, then by file name
const Entry* Find(const Zip& zip, const std::string& wanted, const std::string& beside, const std::string& root,
                  const char* preferred)
{
    std::string name = wanted;
    std::replace(name.begin(), name.end(), '\\', '/');

    for (const std::string& full : { Lower(beside + name), Lower(root + name) })
        for (const auto& entry : zip.entries)
            if (Lower(entry.name) == full)
                return &entry;

    const std::string file = Lower(FileName(name));
    const Entry* best = nullptr;
    int bestScore = -1;

    for (const auto& entry : zip.entries)
    {
        if (Lower(FileName(entry.name)) != file)
            continue;

        const std::string path = "/" + Lower(entry.name);
        const int score =
            (path.ends_with("/" + Lower(name)) ? 2 : 0) + (path.find(preferred) != std::string::npos ? 1 : 0);
        if (score > bestScore)
        {
            best = &entry;
            bestScore = score;
        }
    }

    return best;
}

// The effect's entry and the folder its sub-folders are counted from
const Entry* FindShader(const Zip& zip, const std::string& file, std::string& root)
{
    const std::string wanted = Lower(file);
    const Entry* best = nullptr;
    bool bestInShaders = false;

    for (const auto& entry : zip.entries)
    {
        if (Lower(FileName(entry.name)) != wanted)
            continue;

        const size_t found = ("/" + Lower(entry.name)).find("/shaders/");
        const bool inShaders = found != std::string::npos;

        if (!best || (inShaders && !bestInShaders) ||
            (inShaders == bestInShaders && entry.name.size() < best->name.size()))
        {
            best = &entry;
            bestInShaders = inShaders;
            root = inShaders ? entry.name.substr(0, found + 8) : Folder(entry.name);
        }
    }

    return best;
}

// ---- installing

struct Planned
{
    fs::path path; // relative to the game's folder
    std::string data;
};

struct Plan
{
    std::map<std::string, Planned> files; // by Key()
    std::set<std::string> shared;         // already on disk and needed: claimed if they are ours

    void Add(const fs::path& folder, const std::string& relative, std::string data)
    {
        std::vector<std::string> parts;
        if (!SplitPath(relative, parts))
            return;

        const fs::path path = (folder / FromUtf8(Join(parts))).make_preferred();
        if (!Inside(path))
            throw Problem { Error::Write, "outside reshade-shaders: " + ToUtf8(path) };

        files.try_emplace(Key(path), Planned { path, std::move(data) });
    }
};

void AddHeaders(Plan& plan, const Zip& zip, const std::string& root, const fs::path& folder)
{
    const std::string prefix = Lower(root);
    for (const auto& entry : zip.entries)
        if (EndsWith(entry.name, ".fxh") && Lower(entry.name).starts_with(prefix))
            plan.Add(folder, entry.name.substr(root.size()), Unpack(zip, entry));
}

Plan Gather(const Package& package, const Package* standard, const std::string& effect, fs::path& effectPath,
            std::string& effectData)
{
    Zip zip, base;
    Open(package, zip);

    std::string root, baseRoot;
    const Entry* main = FindShader(zip, effect, root);
    if (!main)
        throw Problem { Error::BadFile, effect + " isn't in the zip" };

    Plan plan;
    effectData = Unpack(zip, *main);
    effectPath = (package.shaders / FromUtf8(main->name.substr(root.size()))).make_preferred();
    if (!Inside(effectPath))
        throw Problem { Error::Write, "outside reshade-shaders: " + ToUtf8(effectPath) };

    AddHeaders(plan, zip, root, package.shaders);

    struct Source
    {
        std::string text, folder; // folder inside its zip
    };

    const auto disk = ScanGame();
    std::deque<Source> pending { { effectData, Folder(main->name) } };
    std::set<std::string> seen, images;
    bool baseLoaded = false;

    while (!pending.empty())
    {
        const Source source = std::move(pending.front());
        pending.pop_front();
        Images(source.text, images);

        for (const auto& include : Includes(source.text))
        {
            const std::string file = Lower(FileName(include));
            const bool isStandard = file == "reshade.fxh" || file == "reshadeui.fxh";

            if (const Entry* entry = Find(zip, include, source.folder, root, "/shaders/"))
            {
                if (!seen.insert("z" + Lower(entry->name)).second)
                    continue;

                std::string text = Unpack(zip, *entry);
                if (!Lower(entry->name).starts_with(Lower(root)) && EndsWith(entry->name, ".fxh"))
                {
                    std::vector<std::string> parts;
                    plan.Add(package.shaders, SplitPath(include, parts) ? include : FileName(entry->name), text);
                }

                pending.push_back({ std::move(text), Folder(entry->name) });
                continue;
            }

            if (!seen.insert("n" + file).second)
                continue;

            const Entry* entry = baseLoaded ? Find(base, include, source.folder, baseRoot, "/shaders/") : nullptr;

            if (!entry)
            {
                const auto [first, last] = disk.equal_range(file);
                if (first != last)
                {
                    for (auto it = first; it != last; ++it)
                        plan.shared.insert(Key(it->second));

                    std::string text;
                    if (ReadFileBytes(Game() / first->second, text))
                        pending.push_back({ std::move(text), {} });
                    continue;
                }

                if (isStandard && !baseLoaded && standard)
                {
                    Open(*standard, base);
                    baseLoaded = true;

                    if (!FindShader(base, "ReShade.fxh", baseRoot))
                        throw Problem { Error::BadFile, "no ReShade.fxh in the standard package" };

                    AddHeaders(plan, base, baseRoot, standard->shaders);
                    entry = Find(base, include, {}, baseRoot, "/shaders/");
                }
            }

            if (entry)
                pending.push_back({ Unpack(base, *entry), Folder(entry->name) });
            else if (isStandard)
                throw Problem { Error::BadFile, include + " can't be found" };
        }
    }

    for (const auto& image : images)
    {
        std::vector<std::string> parts;
        const std::string relative = SplitPath(image, parts) ? Join(parts) : FileName(image);

        const Zip* from = &zip;
        const Entry* entry = Find(zip, relative, {}, {}, "/textures/");
        if (!entry && baseLoaded)
        {
            from = &base;
            entry = Find(base, relative, {}, {}, "/textures/");
        }

        if (entry)
            plan.Add(package.textures, relative, Unpack(*from, *entry));
        else
        {
            const auto [first, last] = disk.equal_range(Lower(FileName(relative)));
            for (auto it = first; it != last; ++it)
                plan.shared.insert(Key(it->second));
        }
    }

    return plan;
}

// Everything is already in memory here. The effect is written last; a failure takes back what was new
size_t Commit(Plan& plan, const std::string& effect, const fs::path& effectPath, const std::string& effectData)
{
    const fs::path game = Game();
    const std::vector<Line> before = ReadRecord();

    std::map<std::string, std::string> ours; // key to path as recorded
    std::set<std::string> claimed;
    std::vector<Line> after = before;
    std::vector<fs::path> created;

    for (const auto& line : before)
    {
        ours.emplace(Key(FromUtf8(line.path)), line.path);
        if (Lower(line.effect) == Lower(effect))
            claimed.insert(Key(FromUtf8(line.path)));
    }

    auto claim = [&](const std::string& key, const std::string& path)
    {
        if (claimed.insert(key).second)
            after.push_back({ effect, path });
    };

    // True when the file has to be written
    auto decide = [&](const fs::path& relative, const std::string& data)
    {
        const std::string key = Key(relative);
        std::error_code ec;

        if (!fs::exists(game / relative, ec))
        {
            if (ec)
                throw Problem { Error::Write, "can't look at " + ToUtf8(relative) };
            claim(key, ToUtf8(relative));
            return true;
        }

        std::string current;
        if (!fs::is_regular_file(game / relative, ec) || !ReadFileBytes(game / relative, current))
            throw Problem { Error::Write, "can't read " + ToUtf8(relative) };

        const bool mine = ours.contains(key);
        if (mine)
            claim(key, ToUtf8(relative));
        else if (current != data)
            LOG_INFO("{} is the user's, left as it is", ToUtf8(relative));

        return mine && current != data;
    };

    auto takeBack = [&]()
    {
        std::error_code ec;
        for (const auto& path : created)
            fs::remove(path, ec);
    };

    auto write = [&](const fs::path& relative, const std::string& data)
    {
        std::error_code ec;
        const bool isNew = !fs::exists(game / relative, ec);
        if (!WriteWhole(game / relative, data))
            throw Problem { Error::Write, "can't write " + ToUtf8(relative) };
        if (isNew)
            created.push_back(game / relative);
    };

    size_t written = 0;
    bool recorded = false;

    try
    {
        for (const auto& [key, file] : plan.files)
            if (decide(file.path, file.data))
            {
                write(file.path, file.data);
                ++written;
            }

        for (const auto& key : plan.shared)
            if (const auto found = ours.find(key); found != ours.end())
                claim(key, found->second);

        const bool writeEffect = decide(effectPath, effectData);

        if (after.size() != before.size())
        {
            if (!WriteRecord(after))
                throw Problem { Error::Write, "can't write the record" };
            recorded = true;
        }

        if (writeEffect)
        {
            write(effectPath, effectData);
            ++written;
        }
    }
    catch (...)
    {
        takeBack();
        if (recorded)
            WriteRecord(before);
        throw;
    }

    return written;
}

// ---- the background thread

void RunList()
{
    std::vector<Package> read;

    try
    {
        std::string text;
        if (Fetch(kListUrl, text))
            read = ParseList(text);
    }
    catch (const std::exception& e)
    {
        LOG_ERROR("effect list: {}", e.what());
        read.clear();
    }

    std::lock_guard lock(mutex);
    listState = read.empty() ? List::Failed : List::Ready;
    packages = std::move(read);
    busy = false;
    ++revision;
}

void RunInstall(const Package& package, const Package* standard, const std::string& effect)
{
    Failure failure;

    try
    {
        fs::path effectPath;
        std::string effectData;
        Plan plan = Gather(package, standard, effect, effectPath, effectData);
        const size_t written = Commit(plan, effect, effectPath, effectData);
        LOG_INFO("{} installed ({} files written)", effect, written);
    }
    catch (const Problem& p)
    {
        failure = { p.error, p.detail };
    }
    catch (const std::bad_alloc&)
    {
        failure = { Error::BadFile, "out of memory" };
    }
    catch (const std::exception& e)
    {
        failure = { Error::Write, e.what() };
    }
    catch (...)
    {
        failure = { Error::Write, "unknown error" };
    }

    if (failure.error != Error::None)
        LOG_ERROR("{} not installed: {}", effect, failure.detail);

    std::lock_guard lock(mutex);
    if (failure.error == Error::None)
        finished.push_back(effect);
    else
        failures[Lower(effect)] = failure;

    installing.clear();
    busy = false;
    stale = true;
    ++revision;
}
} // namespace

void LoadList()
{
    std::lock_guard lock(mutex);
    if (busy || listState == List::Ready)
        return;

    try
    {
        std::thread(
            []()
            {
                try
                {
                    RunList();
                }
                catch (...)
                {
                }
            })
            .detach();

        // the thread needs the mutex to finish, so these are seen first
        busy = true;
        listState = List::Loading;
    }
    catch (const std::exception& e)
    {
        LOG_ERROR("effect list: {}", e.what());
        listState = List::Failed;
    }

    ++revision;
}

uint64_t Revision() { return revision.load(); }

Snapshot Get()
{
    std::lock_guard lock(mutex);
    return { listState, busy, packages };
}

EffectState StateOf(const std::string& effect)
{
    const std::string name = Lower(effect);
    std::lock_guard lock(mutex);

    if (busy && installing == name)
        return { State::Installing, Error::None, {} };

    const auto now = std::chrono::steady_clock::now();
    if (stale || now - scanned >= std::chrono::seconds(1))
    {
        try
        {
            present.clear();
            for (const auto& [file, path] : ScanGame())
                present.insert(file);
        }
        catch (const std::exception& e)
        {
            LOG_ERROR("reshade-shaders: {}", e.what());
        }

        scanned = now;
        stale = false;
    }

    if (present.contains(name))
        return { State::Installed, Error::None, {} };

    if (const auto found = failures.find(name); found != failures.end())
        return { State::Failed, found->second.error, found->second.detail };

    return {};
}

bool Install(size_t package, const std::string& effect)
{
    std::lock_guard lock(mutex);
    if (busy || package >= packages.size())
        return false;

    const std::string name = Lower(effect);
    const Package& chosen = packages[package];
    const auto found = std::find_if(chosen.effects.begin(), chosen.effects.end(),
                                    [&](const std::string& e) { return Lower(e) == name; });
    if (found == chosen.effects.end())
        return false;

    try
    {
        Package standard;
        bool hasStandard = false;
        for (const auto& p : packages)
            if (p.required)
            {
                standard = p;
                hasStandard = true;
                break;
            }

        std::thread(
            [chosen, standard, hasStandard, file = *found]()
            {
                try
                {
                    RunInstall(chosen, hasStandard ? &standard : nullptr, file);
                }
                catch (...)
                {
                }
            })
            .detach();
    }
    catch (const std::exception& e)
    {
        LOG_ERROR("{}: {}", effect, e.what());
        return false;
    }

    busy = true;
    installing = name;
    failures.erase(name);
    ++revision;
    return true;
}

bool Remove(const std::string& effect)
{
    const std::string name = Lower(effect);
    std::lock_guard lock(mutex);
    if (busy)
        return false;

    try
    {
        const std::vector<Line> lines = ReadRecord();
        std::vector<Line> mine, others;
        std::set<std::string> needed;

        for (const auto& line : lines)
        {
            if (Lower(line.effect) == name)
                mine.push_back(line);
            else
            {
                others.push_back(line);
                needed.insert(Key(FromUtf8(line.path)));
            }
        }

        // Without the .fx in the record the effect isn't one installed from here
        if (std::none_of(mine.begin(), mine.end(), [&](const Line& l) { return Lower(FileName(l.path)) == name; }))
            return false;

        // The effect itself first: if it can't go, what it needs stays too
        std::stable_partition(mine.begin(), mine.end(),
                              [&](const Line& l) { return Lower(FileName(l.path)) == name; });

        for (const auto& line : mine)
        {
            const fs::path relative = FromUtf8(line.path);
            if (needed.contains(Key(relative)) || !Inside(relative))
                continue;

            std::error_code ec;
            fs::remove(Game() / relative, ec);
            if (ec)
            {
                LOG_ERROR("can't remove {}", line.path);
                if (Lower(FileName(line.path)) == name)
                    return false;
                others.push_back(line);
            }
        }

        stale = true;
        failures.erase(name);
        ++revision;
        return WriteRecord(others);
    }
    catch (const std::exception& e)
    {
        LOG_ERROR("{}: {}", effect, e.what());
        return false;
    }
}

std::vector<std::string> TakeInstalled()
{
    std::lock_guard lock(mutex);
    return std::exchange(finished, {});
}
} // namespace EvoReShadeStore
