#include "pch.h"
#include "ReShadeInstall.h"
#include "ReShadeZip.h"

#include <Config.h>
#include <Util.h>

#include <winhttp.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <regex>
#include <thread>

namespace RenReShadeInstall
{
namespace
{
constexpr size_t kMaxDownload = 64u << 20;
constexpr const wchar_t* kHost = L"reshade.me";
constexpr const char* kKnownVersion = "6.8.0"; // used when the page can't be read

std::mutex mutex;
Status status;
std::atomic<bool> savePending { false };

bool HttpsGet(const std::wstring& path, std::string& body)
{
    body.clear();
    HINTERNET session = WinHttpOpen(L"EVOLUTION-593", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET connection = session ? WinHttpConnect(session, kHost, INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr;
    HINTERNET request = connection ? WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                        WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                                   : nullptr;
    bool ok = false;

    if (request)
    {
        WinHttpSetTimeouts(request, 8000, 8000, 15000, 30000);

        if (WinHttpSendRequest(request, L"Referer: https://reshade.me/\r\n", (DWORD) -1, WINHTTP_NO_REQUEST_DATA, 0, 0,
                               0) &&
            WinHttpReceiveResponse(request, nullptr))
        {
            DWORD code = 0, size = sizeof(code);
            WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
            bool complete = false;

            while (body.size() <= kMaxDownload)
            {
                DWORD available = 0;
                if (!WinHttpQueryDataAvailable(request, &available))
                    break;
                if (available == 0)
                {
                    complete = true;
                    break;
                }

                std::string chunk(available, '\0');
                DWORD read = 0;
                if (!WinHttpReadData(request, chunk.data(), available, &read))
                    break;
                body.append(chunk.data(), read);
            }

            ok = code == 200 && complete;
            LOG_INFO("reshade.me answered {} ({} bytes)", code, body.size());
        }
    }

    if (request)
        WinHttpCloseHandle(request);
    if (connection)
        WinHttpCloseHandle(connection);
    if (session)
        WinHttpCloseHandle(session);

    return ok;
}

bool ReadFileBytes(const std::filesystem::path& path, std::string& out)
{
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size == 0 || size > kMaxDownload)
        return false;

    std::ifstream in(path, std::ios::binary);
    out.assign((size_t) size, '\0');
    return in && in.read(out.data(), (std::streamsize) size).good();
}

// A setup file with add-on support the user downloaded: next to the game first, then in Downloads
bool LocalSetup(std::string& out, std::string& version)
{
    std::vector<std::filesystem::path> folders { Util::ExePath().parent_path() };

    wchar_t profile[MAX_PATH] {};
    if (GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH) > 0)
        folders.push_back(std::filesystem::path(profile) / L"Downloads");

    const std::wregex name(LR"(ReShade_Setup_([0-9]+\.[0-9]+\.[0-9]+)_Addon.*\.exe)", std::regex::icase);

    for (const auto& folder : folders)
    {
        std::error_code ec;
        std::filesystem::path best;
        std::filesystem::file_time_type newest {};

        for (std::filesystem::directory_iterator it(folder, ec), last; !ec && it != last; it.increment(ec))
        {
            const std::wstring file = it->path().filename().wstring();
            std::wsmatch match;
            std::error_code timeError;
            const auto time = it->last_write_time(timeError);

            if (!timeError && std::regex_match(file, match, name) && (best.empty() || time > newest))
            {
                best = it->path();
                newest = time;
                const std::wstring found = match[1].str();
                version.assign(found.begin(), found.end());
            }
        }

        if (!best.empty() && ReadFileBytes(best, out))
            return true;
    }

    return false;
}

bool Download(std::string& out, std::string& version)
{
    std::string page;
    std::smatch match;
    version = kKnownVersion;

    if (HttpsGet(L"/", page) &&
        std::regex_search(page, match, std::regex(R"(ReShade_Setup_([0-9]+\.[0-9]+\.[0-9]+)_Addon\.exe)")))
        version = match[1].str();

    const std::string path = "/downloads/ReShade_Setup_" + version + "_Addon.exe";
    return HttpsGet(std::wstring(path.begin(), path.end()), out);
}

bool WriteNewFile(const std::filesystem::path& path, const std::string& data)
{
    std::filesystem::path temporary = path;
    temporary += L".tmp";
    std::error_code ec;

    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out.write(data.data(), (std::streamsize) data.size()).good())
        {
            out.close();
            std::filesystem::remove(temporary, ec);
            return false;
        }
    }

    std::filesystem::rename(temporary, path, ec);
    if (!ec)
        return true;

    std::filesystem::remove(temporary, ec);
    return false;
}

// Where the panel's effect catalogue installs to. An existing ReShade.ini is left as it is
bool PrepareFolders()
{
    const auto game = Util::ExePath().parent_path();
    std::error_code ec;
    std::filesystem::create_directories(game / L"reshade-shaders" / L"Shaders", ec);
    std::filesystem::create_directories(game / L"reshade-shaders" / L"Textures", ec);

    if (std::filesystem::exists(game / L"ReShade.ini", ec))
        return true;

    return WriteNewFile(game / L"ReShade.ini", "[GENERAL]\r\n"
                                               "EffectSearchPaths=.\\reshade-shaders\\Shaders\\**\r\n"
                                               "TextureSearchPaths=.\\reshade-shaders\\Textures\\**\r\n"
                                               "PresetPath=.\\ReShadePreset.ini\r\n"
                                               "\r\n"
                                               "[OVERLAY]\r\n"
                                               "TutorialProgress=4\r\n");
}

void Finish(State state, Error error, const std::string& version)
{
    std::lock_guard lock(mutex);
    status = { state, error, version };
}

void Run()
{
    std::string setup, dll, version;

    if (!Download(setup, version) || !RenReShadeZip::Extract(setup, "ReShade64.dll", dll))
    {
        const bool downloaded = !setup.empty();

        if (!LocalSetup(setup, version))
            return Finish(State::Failed, downloaded ? Error::BadFile : Error::Download, version);

        if (!RenReShadeZip::Extract(setup, "ReShade64.dll", dll))
            return Finish(State::Failed, Error::BadFile, version);
    }

    if (!RenReShadeZip::IsX64Dll(dll))
        return Finish(State::Failed, Error::BadFile, version);

    // A ReShade64.dll that appeared meanwhile is the user's: never overwritten
    if (!Present() && !WriteNewFile(Util::ExePath().parent_path() / L"ReShade64.dll", dll))
        return Finish(State::Failed, Error::Write, version);

    if (!PrepareFolders())
        return Finish(State::Failed, Error::Write, version);

    LOG_INFO("ReShade {} installed", version);
    savePending = true;
    Finish(State::Installed, Error::None, version);
}
} // namespace

bool Present()
{
    std::error_code ec;
    return std::filesystem::exists(Util::ReShadePath(), ec);
}

void Start()
{
    {
        std::lock_guard lock(mutex);
        if (status.state == State::Working)
            return;
        status = { State::Working, Error::None, {} };
    }

    std::thread(
        []()
        {
            try
            {
                Run();
            }
            catch (const std::exception& e)
            {
                LOG_ERROR("ReShade install: {}", e.what());
                Finish(State::Failed, Error::Write, {});
            }
        })
        .detach();
}

Status Get()
{
    std::lock_guard lock(mutex);
    return status;
}

void Enable()
{
    Config::Instance()->LoadReShade = true;
    Config::Instance()->SaveReShadeLoad();
}

static bool leaving = false; // only from the menu

static std::filesystem::path Uninstaller() { return Util::DllPath().parent_path() / L"DESINSTALAR-RESHADE.exe"; }

bool CanUninstall()
{
    std::error_code ec;
    return std::filesystem::exists(Uninstaller(), ec);
}

bool Leaving() { return leaving; }

bool Uninstall()
{
    if (leaving)
        return true;

    const auto program = Uninstaller();
    std::wstring line = L"\"" + program.wstring() + L"\" --al-cerrar " + std::to_wstring(GetCurrentProcessId()) + L" \"" +
                        Util::ExePath().parent_path().wstring() + L"\"";
    STARTUPINFOW start { sizeof(start) };
    PROCESS_INFORMATION process {};
    // Some launchers close everything the game started along with it
    BOOL ok = CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_BREAKAWAY_FROM_JOB, nullptr,
                             program.parent_path().c_str(), &start, &process);
    if (!ok)
        ok = CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr,
                            program.parent_path().c_str(), &start, &process);
    if (!ok)
    {
        LOG_ERROR("ReShade uninstall: can't start it, {}", GetLastError());
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);

    savePending = false;
    Config::Instance()->LoadReShade = false;
    Config::Instance()->SaveReShadeLoad();
    leaving = true;
    LOG_INFO("ReShade will be uninstalled when the game closes");
    return true;
}

void Tick()
{
    if (savePending.exchange(false))
        Enable();
}
} // namespace RenReShadeInstall
