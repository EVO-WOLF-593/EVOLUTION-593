// EVOLUTION-593: DESINSTALAR-RESHADE.exe, next to the mod in the game's folder. Takes ReShade out and leaves the mod and the
// game as they are, also when the game doesn't open any more. Everything goes to the recycle bin, not away for good.
//   DESINSTALAR-RESHADE.exe                          asks first, works on its own folder
//   DESINSTALAR-RESHADE.exe --al-cerrar <pid> <folder>  from the mod's menu: when that game closes, without asking
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")

namespace fs = std::filesystem;

static bool Spanish()
{
    static const bool is = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_SPANISH;
    return is;
}
static const wchar_t* T(const wchar_t* es, const wchar_t* en) { return Spanish() ? es : en; }

static int Box(const std::wstring& text, UINT type)
{
    return MessageBoxW(nullptr, text.c_str(), T(L"EVOLUTION-593: desinstalar ReShade", L"EVOLUTION-593: uninstall ReShade"),
                       type | MB_SETFOREGROUND | MB_TOPMOST);
}

static std::wstring Lower(std::wstring s)
{
    CharLowerBuffW(s.data(), (DWORD) s.size());
    return s;
}

// Only what is ReShade's by name, straight in the game's folder. ReShade under another name (dxgi.dll...) could be the mod
static std::vector<fs::path> Files(const fs::path& game)
{
    std::vector<fs::path> out;
    std::error_code ec;
    for (fs::directory_iterator it(game, ec), end; !ec && it != end; it.increment(ec))
    {
        const std::wstring name = Lower(it->path().filename().wstring());
        for (const wchar_t* mine : { L"reshade64.dll", L"d3d12-reshade64.dll", L"reshade64.dll.tmp", L"reshade.ini",
                                     L"reshadepreset.ini", L"reshadegui.ini", L"reshade-shaders" })
            if (name == mine)
                out.push_back(it->path());
        if (name.starts_with(L"reshade.log"))
            out.push_back(it->path());
    }
    return out;
}

static bool IsLoadLine(const std::string& line)
{
    static constexpr char key[] = "loadreshade";
    size_t at = line.find_first_not_of(" \t");
    if (at == std::string::npos || _strnicmp(line.c_str() + at, key, sizeof(key) - 1) != 0)
        return false;
    at = line.find_first_not_of(" \t", at + sizeof(key) - 1);
    return at != std::string::npos && line[at] == '=';
}

// The mod no longer loads it. The rest of its settings stay byte by byte. True when there is nothing to change too
static bool TurnOff(const fs::path& ini)
{
    std::error_code ec;
    if (!fs::exists(ini, ec))
        return true;
    std::string text;
    {
        std::ifstream in(ini, std::ios::binary);
        text.assign(std::istreambuf_iterator<char>(in), {});
        if (!in.good() && !in.eof())
            return false;
    }
    std::string out;
    for (size_t at = 0; at < text.size();)
    {
        size_t end = text.find('\n', at);
        end = end == std::string::npos ? text.size() : end + 1;
        const std::string line = text.substr(at, end - at);
        if (IsLoadLine(line))
        {
            const size_t last = line.find_last_not_of("\r\n");
            out += line.substr(0, line.find('=') + 1) + "false" + line.substr(last + 1);
        }
        else
            out += line;
        at = end;
    }
    if (out == text)
        return true;

    fs::path fresh = ini;
    fresh += L".tmp";
    bool ok = false;
    {
        std::ofstream file(fresh, std::ios::binary | std::ios::trunc);
        file.write(out.data(), (std::streamsize) out.size());
        file.close();
        ok = file.good();
    }
    ok = ok && MoveFileExW(fresh.c_str(), ini.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok)
        fs::remove(fresh, ec);
    return ok;
}

// The game keeps ReShade open for as long as it runs
static bool InUse(const std::vector<fs::path>& files)
{
    for (const auto& file : files)
    {
        if (Lower(file.extension().wstring()) != L".dll")
            continue;
        HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        const DWORD error = GetLastError();
        if (handle != INVALID_HANDLE_VALUE)
            CloseHandle(handle);
        else if (error == ERROR_SHARING_VIOLATION || error == ERROR_USER_MAPPED_FILE)
            return true;
    }
    return false;
}

static bool CanWrite(const fs::path& game)
{
    const fs::path probe = game / L"evolution-593-prueba.tmp";
    HANDLE handle = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_EXISTS;
    CloseHandle(handle);
    return true;
}

static bool Recycle(const std::vector<fs::path>& files)
{
    std::wstring list;
    for (const auto& file : files)
        list += file.wstring() + L'\0';
    list += L'\0';
    SHFILEOPSTRUCTW what {};
    what.wFunc = FO_DELETE;
    what.pFrom = list.c_str();
    // Without a bin on that disk, Windows asks before deleting for good
    what.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING | FOF_NOERRORUI | FOF_SILENT;
    return files.empty() || (SHFileOperationW(&what) == 0 && !what.fAnyOperationsAborted);
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    wchar_t self[32768] {};
    GetModuleFileNameW(nullptr, self, (DWORD) std::size(self));
    fs::path game = fs::path(self).parent_path();
    const fs::path mod = game; // where OptiScaler.ini is

    int count = 0;
    wchar_t** args = CommandLineToArgvW(GetCommandLineW(), &count);
    const bool fromMenu = args != nullptr && count >= 4 && wcscmp(args[1], L"--al-cerrar") == 0;
    const bool elevated = args != nullptr && count >= 2 && wcscmp(args[1], L"--administrador") == 0;

    if (fromMenu)
    {
        if (HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, wcstoul(args[2], nullptr, 10)))
        {
            WaitForSingleObject(process, INFINITE);
            CloseHandle(process);
        }
        game = args[3];
    }

    auto files = Files(game);
    if (!fromMenu && !elevated)
    {
        if (files.empty())
        {
            TurnOff(mod / L"OptiScaler.ini");
            Box(std::wstring(T(L"En esta carpeta no hay ReShade:\n", L"There is no ReShade in this folder:\n")) + game.wstring(),
                MB_ICONINFORMATION);
            return 0;
        }
        std::wstring text = T(L"Se va a quitar ReShade de este juego:\n", L"ReShade will be removed from this game:\n");
        text += game.wstring() + L"\n\n";
        for (const auto& file : files)
            text += L"   " + file.filename().wstring() + L"\n";
        text += T(L"\nIncluye los efectos y sus ajustes. Todo va a la Papelera, por si lo quieres recuperar.\n"
                  L"El juego y EVOLUTION-593 se quedan como están.\n\n¿Quitarlo?",
                  L"\nWith its effects and their settings. All of it goes to the recycle bin, in case you want it back.\n"
                  L"The game and EVOLUTION-593 stay as they are.\n\nRemove it?");
        if (Box(text, MB_YESNO | MB_ICONQUESTION) != IDYES)
            return 1;
    }

    // Right after closing, Windows can take a moment to let go of the files
    for (int i = 0; fromMenu && i < 40 && InUse(files); ++i)
        Sleep(250);
    while (InUse(files))
        if (Box(T(L"El juego está abierto. Ciérralo y pulsa Reintentar.", L"The game is open. Close it and press Retry."),
                MB_RETRYCANCEL | MB_ICONWARNING) != IDRETRY)
            return 1;

    if (!CanWrite(game) && !elevated && !fromMenu)
    {
        SHELLEXECUTEINFOW run { sizeof(run) };
        run.lpVerb = L"runas";
        run.lpFile = self;
        run.lpParameters = L"--administrador";
        run.nShow = SW_SHOWNORMAL;
        if (ShellExecuteExW(&run))
            return 0;
    }

    const bool off = TurnOff(mod / L"OptiScaler.ini");
    files = Files(game); // it writes its log and its settings while closing
    Recycle(files);
    const auto left = Files(game);

    if (off && left.empty())
    {
        if (!fromMenu)
            Box(T(L"ReShade desinstalado.\n\nSi el juego sigue sin abrirse, la causa no es ReShade.",
                  L"ReShade uninstalled.\n\nIf the game still doesn't open, ReShade isn't the reason."), MB_ICONINFORMATION);
        return 0;
    }

    std::wstring text = T(L"No se ha podido quitar todo. Queda en la carpeta del juego:\n\n",
                          L"Not everything could be removed. Still in the game's folder:\n\n");
    for (const auto& file : left)
        text += L"   " + file.filename().wstring() + L"\n";
    if (!off)
        text += T(L"   OptiScaler.ini (no se ha podido cambiar LoadReshade a false)\n",
                  L"   OptiScaler.ini (LoadReshade couldn't be set to false)\n");
    text += T(L"\nCierra el juego y vuelve a abrir DESINSTALAR-RESHADE.exe.",
              L"\nClose the game and open DESINSTALAR-RESHADE.exe again.");
    Box(text, MB_ICONWARNING);
    return 2;
}
