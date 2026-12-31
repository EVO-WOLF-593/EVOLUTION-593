#pragma once
// EVOLUTION-593: what the installer does once the game is known: which mode, which settings, and what to tell the user.
// No window here: instalador.cpp shows it, and also runs it without one
#include <functional>
#include "nucleo.h"
#include "reconoce.h"
#include "nr_amd.h"
#include "buscador.h"

namespace Obra
{
namespace fs = std::filesystem;
using Ren::T;

inline std::wstring Wide(const std::string& s)
{
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1)
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

// From the file's version information
inline Ren::Kind Identify(const fs::path& file)
{
    DWORD unused = 0;
    const DWORD size = GetFileVersionInfoSizeW(file.c_str(), &unused);
    if (size == 0)
        return Ren::Kind::Other;
    std::vector<BYTE> data(size);
    if (!GetFileVersionInfoW(file.c_str(), 0, size, data.data()))
        return Ren::Kind::Other;

    struct Translation
    {
        WORD language, page;
    }* translations = nullptr;
    UINT bytes = 0;
    if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", (void**) &translations, &bytes))
        return Ren::Kind::Other;

    bool opti = false;
    for (UINT i = 0; i < bytes / sizeof(Translation); ++i)
        for (const wchar_t* key : { L"FileDescription", L"ProductName", L"OriginalFilename" })
        {
            wchar_t query[128];
            swprintf(query, 128, L"\\StringFileInfo\\%04x%04x\\%ls", translations[i].language, translations[i].page, key);
            wchar_t* value = nullptr;
            UINT length = 0;
            if (!VerQueryValueW(data.data(), query, (void**) &value, &length) || length == 0)
                continue;
            const std::wstring text = Ren::Lower(value);
            if (Ren::Has(text, L"evolution-593") || Ren::Has(text, L"renegado"))
                return Ren::Kind::Ours;
            opti = opti || Ren::Has(text, L"optiscaler");
        }
    return opti ? Ren::Kind::OptiScaler : Ren::Kind::Other;
}

// The card that draws: only NVIDIA's RTX run DLSS
inline bool HasRtx()
{
    DISPLAY_DEVICEW device { sizeof(device) };
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &device, 0); i++)
        if ((device.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) && wcsstr(device.DeviceString, L"RTX"))
            return true;
    return false;
}
inline int ScreenHertz()
{
    DEVMODEW mode {};
    mode.dmSize = sizeof(mode);
    return EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode) ? (int) mode.dmDisplayFrequency : 60;
}

enum class Mode
{
    None,     // not chosen yet
    Upscaler, // the game's own DLSS, FSR or XeSS
    Finder,   // no upscaler: MFG Unlocker looks for the depth and the motion
    Smooth    // only the smoothing, no generated frames
};

struct Plan
{
    Ren::Game game;
    fs::path folder;
    bool possible = false;
    bool sure = false;    // compatible beyond doubt
    bool ask = false;     // the user has to say whether the game lets them choose an upscaler
    bool canSmooth = false;
    bool installed = false, wasFinder = false, wasSmooth = false;
    int neural = 0;       // the Radeon generation that can have Neural Rendering from this package, 0 none
    Mode mode = Mode::None;
    std::wstring headline, detail;
};

inline std::wstring Api(const Ren::Game& g)
{
    if (g.dx12 && g.dx11)
        return T(L"DirectX 12 (y también DirectX 11)", L"DirectX 12 (and DirectX 11 too)");
    return g.dx12 ? L"DirectX 12" : g.vulkan ? L"Vulkan" : g.dx11 ? L"DirectX 11" : T(L"no lo pude averiguar", L"could not find out");
}
inline std::wstring Scalers(const Ren::Game& g)
{
    std::wstring out;
    for (const auto& [has, name] : { std::pair(g.dlss, L"DLSS"), std::pair(g.fsr, L"FSR"), std::pair(g.xess, L"XeSS") })
        if (has)
            out += (out.empty() ? L"" : L", ") + std::wstring(name);
    return out.empty() ? T(L"no encontré ninguno", L"none found") : out;
}

inline void JudgeGame(Plan& p)
{
    using V = Ren::Verdict;
    const auto& g = p.game;
    const auto say = [&](bool possible, bool sure, bool ask, const wchar_t* headline, const std::wstring& detail)
    {
        p.possible = possible;
        p.sure = sure;
        p.ask = ask;
        p.headline = headline;
        p.detail = detail;
    };
    const wchar_t* const fits = T(L"Compatible", L"Compatible");
    switch (g.verdict)
    {
    case V::Ready:
        return say(true, true, false, fits, g.ownFrames ? T(L"Puede usar el generador de fotogramas de EVOLUTION-593.", L"It can use EVOLUTION-593's frame generator.")
                                                        : T(L"El juego no crea fotogramas por su cuenta: los pondrá EVOLUTION-593.", L"The game makes no extra frames of its own: EVOLUTION-593 will."));
    case V::ReadyDx11:
        return say(true, true, false, fits, T(L"DirectX 11 todavía está en pruebas: si algo falla, cuéntalo.", L"DirectX 11 is still being tested: if something fails, tell us."));
    case V::ReadyVulkan:
        return say(true, true, false, fits, T(L"Vulkan todavía está en pruebas: si algo falla, cuéntalo.", L"Vulkan is still being tested: if something fails, tell us."));
    case V::Doubtful:
        return say(true, false, true, T(L"Dudoso", L"Not sure"), T(L"Hay un archivo de escalador, pero no veo que el juego lo use. Puede ser resto de otro mod.",
                                                                    L"There is an upscaler's file, but the game doesn't seem to use it. It may be left from another mod."));
    case V::NoUpscaler:
    case V::OnlyDx11:
        return say(true, false, true, T(L"Sin escalador", L"No upscaler"), T(L"No encuentro DLSS, FSR ni XeSS en este juego.", L"I can't find DLSS, FSR or XeSS in this game."));
    case V::Unknown:
        return say(true, false, true, T(L"No lo sé", L"I can't tell"), T(L"No pude averiguar qué usa. Solo funcionará con DirectX 12 u 11, o con Vulkan y un escalador.",
                                                                       L"I couldn't find out what it uses. It only works with DirectX 12 or 11, or Vulkan with an upscaler."));
    case V::OnlyVulkan:
        return say(false, false, false, T(L"No compatible", L"Not compatible"), T(L"El juego usa Vulkan y no veo que tenga DLSS, FSR ni XeSS. En Vulkan hace falta uno de los tres.",
                                                                                 L"The game uses Vulkan and doesn't seem to have DLSS, FSR or XeSS. Vulkan needs one of the three."));
    case V::AntiCheat:
        return say(false, false, false, T(L"No se instala", L"Not installed"),
                   std::wstring(T(L"El juego lleva un sistema antitrampas (", L"The game has an anti-cheat system (")) + Wide(g.antiCheat) +
                       T(L"). Podría tomar el mod por una trampa y bloquear tu cuenta.", L"). It could take the mod for a cheat and ban your account."));
    case V::Bits32:
        return say(false, false, false, T(L"No compatible", L"Not compatible"), T(L"Es un juego de 32 bits.", L"It is a 32-bit game."));
    default:
        return say(false, false, false, T(L"No hay juego", L"No game"), T(L"No encontré el programa del juego en esa carpeta. Elige la carpeta del juego.",
                                                                       L"I couldn't find the game's program in that folder. Choose the game's folder."));
    }
}

// Again after changing the language: its words are in one
inline void Judge(Plan& p)
{
    JudgeGame(p);
    if (p.possible && p.installed)
    {
        p.sure = true;
        p.headline = T(L"Ya está instalado: se actualiza", L"Already installed: it will be updated");
        if (p.ask)
            p.detail = T(L"Tus ajustes se conservan.", L"Your settings stay.");
    }
    if (p.wasFinder) // answered in an earlier install
        p.ask = false;
}

inline Plan Look(const fs::path& picked, const fs::path& source)
{
    Plan p;
    p.game = Ren::Recognise(picked);
    Judge(p);
    if (p.game.program.empty())
        return p;
    p.folder = p.game.program.parent_path();
    const fs::path ini = p.folder / L"OptiScaler.ini";
    p.canSmooth = p.game.dx11;
    p.installed = !Ren::ReadManifest(p.folder).empty();
    p.wasFinder = Ren::GetIni(ini, "FrameGen", "FGInput") == "plugin";
    p.wasSmooth = !p.wasFinder && Ren::GetIni(ini, "FrameGen", "FGInput") == "nofg" && !Ren::GetIni(ini, "EvoSmooth", "Enabled").empty();
    Judge(p);
    const bool wasUpscaler = p.installed && Ren::GetIni(ini, "FrameGen", "FGInput") == "upscaler";
    p.mode = p.wasFinder ? Mode::Finder : p.wasSmooth ? Mode::Smooth : p.ask && !wasUpscaler ? Mode::None : Mode::Upscaler;
    std::error_code ec;
    if (fs::is_directory(source / L"NR-AMD", ec))
        p.neural = NrAmd::Generation(source / L"NR-AMD");
    return p;
}

struct Outcome
{
    bool ok = false, updated = false, keptSettings = false;
    std::wstring error;
    std::vector<std::wstring> notes, warnings, steps;
};

// phase: what it is doing now. pickDll: asks the user for nvngx_dlssnr.dll, empty when they don't have it
inline Outcome Install(const Plan& p, bool neural, const fs::path& self, const std::function<void(const wchar_t*)>& phase, const std::function<fs::path()>& pickDll)
{
    Outcome out;
    std::error_code ec;
    const auto& g = p.game;
    const fs::path beside = self.parent_path(), source = beside / L"EVOLUTION-593-archivos", ini = p.folder / L"OptiScaler.ini";
    const bool finder = p.mode == Mode::Finder, smooth = p.mode == Mode::Smooth;

    if (finder && !Buscador::FromHere(source, p.folder, beside))
    {
        phase(T(L"Descargando MFG Unlocker de la página de su autor...", L"Downloading MFG Unlocker from its author's page..."));
        if (!Buscador::Download(source))
        {
            out.error = std::wstring(T(L"No se pudo descargar MFG Unlocker. También puedes bajarlo tú: guarda ", L"MFG Unlocker could not be downloaded. You can also get it yourself: save ")) +
                        Buscador::kZipName + T(L" junto a este instalador, sin descomprimirlo, y ábrelo otra vez. Está en ", L" next to this installer, without extracting it, and open it again. It is at ") +
                        Buscador::kPage + T(L". En el juego no se cambió nada.", L". Nothing was changed in the game.");
            return out;
        }
    }

    phase(T(L"Copiando los archivos...", L"Copying the files..."));
    // Only what this game can use
    const auto skip = [&](const fs::path& relative)
    {
        const auto name = Ren::Lower(relative.filename().wstring());
        const auto starts = [&](const wchar_t* what) { return name.rfind(what, 0) == 0; };
        if (!finder && (name == L"mfgunlocker.asi" || relative == Ren::kFinderSettings || Ren::Has(name, L"mfg-unlocker")))
            return true;
        if (!starts(L"amd_fidelityfx_") && !starts(L"libxe"))
            return false;
        if (smooth) // our own shaders do it all
            return true;
        if (finder && (starts(L"libxe") || Ren::Has(name, L"_upscaler_"))) // there is nothing to upscale
            return true;
        const bool unknown = g.verdict == Ren::Verdict::Unknown;
        return (Ren::Has(name, L"_vk.dll") && !unknown && (!g.vulkan || g.dx12 || g.dx11)) || (name == L"libxess_dx11.dll" && !unknown && !g.dx11);
    };
    const auto report = Ren::Install(source, p.folder, Identify, skip, Ren::ProxyFor(g));
    if (!report.ok)
    {
        out.error = Wide(report.error);
        return out;
    }
    out.ok = true;
    out.updated = report.updated;
    out.keptSettings = report.keptSettings;

    const int times = ScreenHertz() >= 160 && !finder ? 3 : 2;
    const auto set = [&](const char* section, const char* key, const char* value) { return Ren::SetIni(ini, section, key, value); };
    bool written = true;
    if (finder)
    {
        written = set("FrameGen", "FGInput", "plugin") && set("FrameGen", "FGOutput", "fsrfg") && set("FrameGen", "EvoGenerator", "true") &&
                  set("FrameGen", "Enabled", "true") && set("Plugins", "LoadAsiPlugins", "true") &&
                  // the game's own V-Sync holds it to a fraction of the screen's rate (47 in Odyssey and Valheim); a choice already made stays
                  (Ren::GetIni(ini, "V-Sync", "ForceVsync") == "true" || set("V-Sync", "ForceVsync", "false")) &&
                  (report.keptSettings || set("FrameGen", "EvoMultiplier", std::to_string(times).c_str()));
        // The finder takes the game's motion blur out and puts the picture that pass reads in its place: in Watch Dogs that is a
        // mask, red and black. An update keeps the settings file of before, without this; a choice already made stays
        if (const auto feed = p.folder / Ren::kFinderSettings; Ren::GetIni(feed, "SceneFeed", "GameMotionBlur").empty())
            written = Ren::SetIni(feed, "SceneFeed", "GameMotionBlur", "1") && written;
        if (g.dx11 && !report.keptSettings)
            written = set("EvoSmooth", "Enabled", "true") && written;
    }
    else if (smooth)
        written = set("FrameGen", "FGInput", "nofg") && set("FrameGen", "FGOutput", "nofg") &&
                  ((report.keptSettings && p.wasSmooth) || set("EvoSmooth", "Enabled", "true"));
    // From only the smoothing to generating with the game's upscaler: the kept settings said not to generate
    else if (!report.keptSettings || p.wasSmooth)
    {
        written = set("FrameGen", "EvoMultiplier", std::to_string(times).c_str()) && set("FrameGen", "EvoGenerator", "true") &&
                  set("FrameGen", "FGOutput", "fsrfg") && set("FrameGen", "FGInput", "upscaler") && set("FrameGen", "Enabled", "true");
        if (g.dlss && HasRtx())
            written = written && set("Upscalers", "Dx12Upscaler", "dlss") && set("Upscalers", "Dx11Upscaler", "dlss") && set("Upscalers", "VulkanUpscaler", "dlss");
    }
    if (!written)
        out.warnings.push_back(T(L"No pude escribir los ajustes. Actívalo tú en el juego, con Insert.", L"I couldn't write the settings. Turn it on yourself in the game, with Insert."));

    // This same program takes it out, under its other name
    fs::copy_file(self, p.folder / L"evolution-593-desinstalar.exe", fs::copy_options::overwrite_existing, ec);
    if (ec)
        out.warnings.push_back(T(L"No pude copiar el desinstalador al juego.", L"I couldn't copy the uninstaller to the game."));

    bool neuralOn = false;
    if (neural && p.neural)
    {
        fs::path dll;
        if (!NrAmd::HasBase(p.folder) || !NrAmd::HasFast(p.folder))
        {
            phase(T(L"Buscando nvngx_dlssnr.dll en tus juegos...", L"Looking for nvngx_dlssnr.dll in your games..."));
            dll = NrAmd::FindDll(p.folder, beside);
            if (dll.empty() && !NrAmd::HasBase(p.folder))
                dll = pickDll();
        }
        if (dll.empty() && !NrAmd::HasBase(p.folder))
            out.warnings.push_back(T(L"Neural Rendering no se puso: falta nvngx_dlssnr.dll, que es de NVIDIA. Cuando lo tengas, ponlo junto al instalador y ábrelo otra vez.",
                                     L"Neural Rendering wasn't installed: nvngx_dlssnr.dll, which is NVIDIA's, is missing. When you have it, put it next to the installer and open it again."));
        else
        {
            phase(T(L"Preparando Neural Rendering. Tarda alrededor de un minuto...", L"Preparing Neural Rendering. It takes about a minute..."));
            if (const auto problem = NrAmd::Install(source / L"NR-AMD", p.folder, dll, p.neural); !problem.empty())
                out.warnings.push_back(std::wstring(T(L"Neural Rendering no se pudo poner: ", L"Neural Rendering could not be installed: ")) + problem + L".");
            else
            {
                neuralOn = true;
                if (!report.keptSettings) // the network works on fewer points: these cards need it
                    set("NrNvidia", "BeforeUpscale", "true");
                if (!set("Plugins", "LoadAsiPlugins", "true"))
                    out.warnings.push_back(T(L"No pude escribir el ajuste que carga Neural Rendering.", L"I couldn't write the setting that loads Neural Rendering."));
                if (!NrAmd::HasFast(p.folder))
                    out.notes.push_back(T(L"Con esa versión de nvngx_dlssnr.dll solo va la red lenta. Con la 310.9.16 habrá también una más rápida.",
                                          L"That version of nvngx_dlssnr.dll only has the slow network. With 310.9.16 there is a faster one too."));
            }
        }
    }

    if (report.keptSettings)
        out.notes.push_back(T(L"Tus ajustes se conservaron.", L"Your settings were kept."));
    if (!report.movedAside.empty())
    {
        std::wstring names;
        for (const auto& name : report.movedAside)
            names += (names.empty() ? L"" : L", ") + Wide(name);
        out.notes.push_back(T(L"Se guardó lo que había antes: ", L"What was there before was put aside: ") + names + L".");
    }

    const auto next = [&](const wchar_t* es, const wchar_t* en) { out.steps.push_back(T(es, en)); };
    if (g.dx12 && g.dx11)
        next(L"Si el juego deja elegir, ábrelo con DirectX 12.", L"If the game lets you choose, open it with DirectX 12.");
    if (smooth)
    {
        next(L"En las opciones gráficas del juego apaga el suavizado (FXAA, TXAA...): emborrona la imagen.", L"In the game's graphics options turn off its anti-aliasing (FXAA, TXAA...): it blurs the picture.");
        next(L"La tecla Supr pone y quita el suavizador. La nitidez se ajusta con Insert.", L"The Delete key turns the smoother on and off. Set the sharpness with Insert.");
    }
    else if (finder)
        next(L"Entra en una partida: el generador empieza cuando hay una escena en 3D, no en todos los menús.", L"Get into the game: the generator starts when there is a 3D scene, not in every menu.");
    else if (g.dlss && HasRtx())
        next(L"En las opciones gráficas del juego enciende DLSS.", L"Turn on DLSS in the game's graphics options.");
    else
        next(L"En las opciones gráficas del juego enciende el escalador: DLSS, FSR o XeSS.", L"Turn on the upscaler in the game's graphics options: DLSS, FSR or XeSS.");
    if (!finder && !smooth && g.nvidiaFrames)
        next(L"Enciende también la generación de fotogramas de NVIDIA del juego: los textos salen más limpios.", L"Turn on the game's NVIDIA frame generation too: the texts come out cleaner.");
    else if (!finder && !smooth && g.ownFrames)
        next(L"Apaga la generación de fotogramas del juego: la hace EVOLUTION-593.", L"Turn off the game's own frame generation: EVOLUTION-593 does it.");
    if (!smooth)
        next(L"Pulsa Insert para abrir el menú. En la placa Generador eliges el modelo y X2, X3 o X4.", L"Press Insert to open the menu. The Generator plate has the model and X2, X3 or X4.");
    if (finder)
        next(L"Este modo está en pruebas: si ves manchas o la imagen rara, cuéntalo.", L"This mode is being tested: if you see stains or a strange picture, tell us.");
    if (neuralOn)
        next(L"Neural Rendering viene apagado: se enciende en su placa del menú, o con la tecla F6.", L"Neural Rendering comes turned off: turn it on in its plate of the menu, or with F6.");
    return out;
}

// ReShade that the mod loads: the menu installs it under this name. One under another name is not ours to touch
inline bool HasReShade(const fs::path& game)
{
    std::error_code ec;
    return fs::exists(game / L"ReShade64.dll", ec);
}
inline fs::path DataFolder(const fs::path& game) { return game / L"EVOLUTION-593"; }
inline bool HasData(const fs::path& game)
{
    std::error_code ec;
    return fs::is_directory(DataFolder(game), ec);
}
// Recordings somebody made on purpose, not what the mod writes by itself
inline bool HasRecordings(const fs::path& game)
{
    std::error_code ec;
    const auto folder = DataFolder(game) / L"Banco";
    return fs::is_directory(folder, ec) && !fs::is_empty(folder, ec);
}

inline bool Recycle(const std::vector<fs::path>& files)
{
    std::wstring list;
    for (const auto& file : files)
        list += file.wstring() + L'\0';
    list += L'\0';
    SHFILEOPSTRUCTW what {};
    what.wFunc = FO_DELETE;
    what.pFrom = list.c_str();
    // Without a bin on that disk, or too big for it, Windows asks before deleting for good
    what.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING | FOF_NOERRORUI | FOF_SILENT;
    return files.empty() || (SHFileOperationW(&what) == 0 && !what.fAnyOperationsAborted);
}

inline void RemoveEmptyFolders(const fs::path& folder)
{
    std::error_code ec;
    if (!fs::is_directory(folder, ec))
        return;
    std::vector<fs::path> inside;
    for (const auto& entry : fs::directory_iterator(folder, ec))
        if (entry.is_directory(ec) && !entry.is_symlink(ec))
            inside.push_back(entry.path());
    for (const auto& one : inside)
        RemoveEmptyFolders(one);
    if (fs::is_empty(folder, ec) && !ec)
        fs::remove(folder, ec);
}

// Takes away all of it, also what the mod wrote while playing. keepData: except the folder EVOLUTION-593.
// Returns what went wrong, "" fine
inline std::wstring Uninstall(const fs::path& game, bool keepData)
{
    std::error_code ec;
    if (Ren::ReadManifest(game).empty())
        return Wide(Ren::Uninstall(game).error); // nothing of ours, nothing is touched

    // The game keeps its loader open for as long as it runs: found out before touching anything
    for (const char* name : Ren::kProxies)
        if (fs::exists(game / name, ec))
        {
            const HANDLE file = CreateFileW((game / name).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            const DWORD error = GetLastError();
            if (file != INVALID_HANDLE_VALUE)
                CloseHandle(file);
            else if (error == ERROR_SHARING_VIOLATION || error == ERROR_USER_MAPPED_FILE)
                return T(L"El juego está abierto. Ciérralo y vuelve a intentarlo. No se tocó nada.", L"The game is open. Close it and try again. Nothing was touched.");
        }

    // Its own program knows what is ReShade's. It has to go first: the uninstall takes it away
    const bool reshade = HasReShade(game);
    const fs::path remover = game / Ren::kReShadeRemover;
    if (reshade && fs::exists(remover, ec) && !NrAmd::Run(remover, { L"--al-cerrar", L"0", game }))
        return T(L"No se pudo quitar ReShade. Cierra el juego y vuelve a intentarlo.", L"ReShade could not be removed. Close the game and try again.");

    const auto report = Ren::Uninstall(game);
    if (!report.ok)
        return Wide(report.error);
    NrAmd::Uninstall(game);

    // What it wrote by itself
    fs::remove(game / L"OptiScaler.log", ec);
    fs::remove(fs::temp_directory_path(ec) / L"evolution-593-reshade.ini", ec);
    std::vector<fs::path> rest;
    for (const auto& entry : fs::directory_iterator(game, ec))
    {
        const auto name = Ren::Lower(entry.path().filename().wstring());
        if ((name.rfind(L"optiscaler", 0) == 0 && entry.path().extension() == L".dmp") || (reshade && name == L"reshade-presets"))
            rest.push_back(entry.path());
    }
    if (!keepData && HasData(game))
        rest.push_back(DataFolder(game));
    Recycle(rest);
    for (const wchar_t* folder : { L"OptiScaler", L"MFG-Unlocker", L"Licenses" })
        RemoveEmptyFolders(game / folder);

    std::wstring left;
    for (const auto& one : rest)
        if (fs::exists(one, ec))
            left += L"\n" + one.filename().wstring();
    return left.empty() ? L"" : T(L"El mod ya está quitado, pero esto no se pudo borrar. Puedes borrarlo tú:", L"The mod is gone, but this could not be deleted. You can delete it yourself:") + left;
}
} // namespace Obra
