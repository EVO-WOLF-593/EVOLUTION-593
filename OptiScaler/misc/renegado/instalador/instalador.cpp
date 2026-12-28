// EVOLUTION-593: installer. Named evolution-593-desinstalar.exe (inside a game folder) it uninstalls instead.
// The files it installs are in the folder EVOLUTION-593-archivos next to it.
//   INSTALAR-EVOLUTION-593.exe [folder or .exe]             installs
//   INSTALAR-EVOLUTION-593.exe --revisar <folder> [...]     only says what kind of game it is, touches nothing
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include "nucleo.h"
#include "reconoce.h"
#include "nr_amd.h"
#include "buscador.h"

namespace fs = std::filesystem;

static const std::string kVersion = "0.1.0";

static void Say(const std::wstring& text)
{
    DWORD written = 0;
    const std::wstring line = text + L"\r\n";
    if (!WriteConsoleW(GetStdHandle(STD_OUTPUT_HANDLE), line.c_str(), (DWORD) line.size(), &written, nullptr))
    {
        // sent to a file or to another program
        const int n = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int) line.size(), nullptr, 0, nullptr, nullptr);
        std::string bytes(n, '\0');
        WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int) line.size(), bytes.data(), n, nullptr, nullptr);
        fwrite(bytes.data(), 1, bytes.size(), stdout);
        fflush(stdout);
    }
}
static std::wstring Wide(const std::string& s)
{
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1)
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}
static void Wait()
{
    Say(L"\nPulsa Enter para cerrar.");
    std::wstring line;
    std::getline(std::wcin, line);
}

// From the file's version information
static Ren::Kind Identify(const fs::path& file)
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
            std::wstring text(value);
            for (auto& c : text)
                c = towlower(c);
            if (text.find(L"evolution-593") != std::wstring::npos || text.find(L"renegado") != std::wstring::npos)
                return Ren::Kind::Ours;
            opti = opti || text.find(L"optiscaler") != std::wstring::npos;
        }
    return opti ? Ren::Kind::OptiScaler : Ren::Kind::Other;
}

static fs::path Self()
{
    wchar_t path[32768] {};
    GetModuleFileNameW(nullptr, path, 32768);
    return path;
}

static fs::path PickFolder()
{
    fs::path result;
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        return result;
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    dialog->SetTitle(L"Elige la carpeta del juego");
    IShellItem* item = nullptr;
    if (SUCCEEDED(dialog->Show(nullptr)) && SUCCEEDED(dialog->GetResult(&item)))
    {
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
        {
            result = path;
            CoTaskMemFree(path);
        }
        item->Release();
    }
    dialog->Release();
    return result;
}

static wchar_t Answer()
{
    std::wstring answer;
    std::getline(std::wcin, answer);
    return answer.size() == 1 ? (wchar_t) towlower(answer[0]) : L' ';
}
static bool Yes() { return Answer() == L's'; }

// The card that draws: only NVIDIA's RTX run DLSS
static bool HasRtx()
{
    DISPLAY_DEVICEW device { sizeof(device) };
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &device, 0); i++)
        if ((device.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) && wcsstr(device.DeviceString, L"RTX"))
            return true;
    return false;
}
static int ScreenHertz()
{
    DEVMODEW mode {};
    mode.dmSize = sizeof(mode);
    return EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode) ? (int) mode.dmDisplayFrequency : 60;
}

static void Describe(const Ren::Game& g)
{
    Say(L"Juego:       " + g.program.filename().wstring());
    Say(L"Carpeta:     " + g.program.parent_path().wstring());
    std::wstring api = g.dx12 ? L"DirectX 12" : g.vulkan ? L"Vulkan" : g.dx11 ? L"DirectX 11" : L"no lo pude averiguar";
    if (g.dx12 && g.dx11)
        api += L" (y también DirectX 11)";
    Say(L"Gráficos:    " + api);
    std::wstring scalers;
    for (const auto& [has, name] : { std::pair(g.dlss, L"DLSS"), std::pair(g.fsr, L"FSR"), std::pair(g.xess, L"XeSS") })
        if (has)
            scalers += (scalers.empty() ? L"" : L", ") + std::wstring(name);
    Say(L"Escalador:   " + (scalers.empty() ? L"no encontré ninguno" : scalers));
    Say(std::wstring(L"Fotogramas:  ") + (g.ownFrames ? L"el juego trae su propia generación" : L"el juego no trae generación propia"));
}

// What to tell about it. False: nothing is installed. ask: only if the user insists
static bool Judge(const Ren::Game& g, bool& ask)
{
    using V = Ren::Verdict;
    ask = false;
    switch (g.verdict)
    {
    case V::Ready:
        Say(L"\nCOMPATIBLE: puede usar el generador de fotogramas de EVOLUTION-593.");
        if (!g.ownFrames)
            Say(L"El juego no crea fotogramas por su cuenta: los pondrá EVOLUTION-593.");
        return true;
    case V::ReadyDx11:
        Say(L"\nCOMPATIBLE (NUEVO): es DirectX 11 y puede usar el generador de fotogramas de EVOLUTION-593.");
        Say(L"DirectX 11 todavía está en pruebas: si algo falla, cuéntalo.");
        return true;
    case V::Doubtful:
        ask = true;
        Say(L"\nDUDOSO: hay un archivo de escalador, pero no veo que el juego lo use. Puede ser resto de otro mod.");
        return true;
    case V::NoUpscaler:
        ask = true;
        Say(L"\nSIN ESCALADOR: es DirectX 12 y no encuentro DLSS, FSR ni XeSS.");
        return true;
    case V::OnlyDx11:
        ask = true;
        Say(L"\nSIN ESCALADOR: es DirectX 11 y no veo que el juego use DLSS, FSR ni XeSS.");
        return true;
    case V::Unknown:
        ask = true;
        Say(L"\nNO LO SÉ: no pude averiguar qué usa este juego (puede tener el programa protegido).");
        Say(L"Solo funcionará si es DirectX 12 u 11, o Vulkan con DLSS, FSR o XeSS.");
        return true;
    case V::ReadyVulkan:
        Say(L"\nCOMPATIBLE (NUEVO): usa Vulkan y puede usar el generador de fotogramas de EVOLUTION-593.");
        Say(L"Vulkan todavía está en pruebas: si algo falla, cuéntalo.");
        return true;
    case V::OnlyVulkan:
        Say(L"\nNO COMPATIBLE: el juego usa Vulkan y no veo que use DLSS, FSR ni XeSS.");
        Say(L"En Vulkan hace falta uno de los tres para generar fotogramas.");
        return false;
    case V::AntiCheat:
        Say(L"\nNO SE INSTALA: el juego lleva un sistema antitrampas (" + Wide(g.antiCheat) + L").");
        Say(L"Lo puede tomar por una trampa y bloquear tu cuenta.");
        return false;
    case V::Bits32:
        Say(L"\nNO COMPATIBLE: es un juego de 32 bits.");
        return false;
    default:
        Say(L"\nNo encontré el programa del juego en esa carpeta. Elige la carpeta del juego.");
        return false;
    }
}

// Neural Rendering on a Radeon RX 7000 or 9000: only in the package that carries it (EVOLUTION-593-archivos\NR-AMD)
static bool OfferNeuralRendering(const fs::path& source, const fs::path& game, const fs::path& beside)
{
    std::error_code ec;
    const int generation = fs::is_directory(source, ec) ? NrAmd::Generation(source) : 0;
    if (!generation)
        return false;
    Say(L"\nNEURAL RENDERING (opcional, en pruebas en tarjetas Radeon)");
    Say(L"Cambia el aspecto de la imagen con una red neuronal. Gasta bastante gráfica: baja los fotogramas.");
    Say(L"Ocupa cerca de 1 GB en la carpeta del juego. Escribe S para ponerlo (cualquier otra cosa lo salta):");
    if (!Yes())
        return false;
    fs::path dll;
    if (!NrAmd::HasBase(game) || !NrAmd::HasFast(game))
    {
        Say(L"\nBuscando en tus juegos el archivo nvngx_dlssnr.dll...");
        dll = NrAmd::FindDll(game, beside);
        if (!dll.empty())
            Say(L"Encontrado: " + dll.wstring());
        else if (!NrAmd::HasBase(game))
        {
            Say(L"No lo encontré. Es de NVIDIA y no puede ir en este paquete: lo traen los juegos con DLSS 5.");
            Say(L"Si lo tienes en otro sitio, elígelo en la ventana que se abre (versión 310.9.16, o la 310.8.0).");
            dll = NrAmd::PickDll();
        }
        if (dll.empty() && !NrAmd::HasBase(game))
        {
            Say(L"Sin ese archivo no se puede poner Neural Rendering. Lo demás del mod sí queda instalado.");
            Say(L"Cuando lo tengas, ponlo junto a este instalador y ábrelo otra vez.");
            return false;
        }
    }
    Say(L"Preparando Neural Rendering, tarda alrededor de un minuto...");
    if (const auto problem = NrAmd::Install(source, game, dll, generation); !problem.empty())
    {
        Say(L"AVISO: Neural Rendering no se pudo poner: " + problem + L".");
        return false;
    }
    if (!NrAmd::HasFast(game))
        Say(L"Con esa versión del archivo solo va la red lenta. Con la 310.9.16 habrá también una más rápida.");
    Say(L"Neural Rendering puesto.");
    return true;
}

int wmain(int argc, wchar_t** argv)
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const fs::path self = Self();
    std::error_code ec;

    if (self.filename().wstring().find(L"desinstalar") != std::wstring::npos)
    {
        const fs::path game = self.parent_path();
        Say(L"EVOLUTION-593 - DESINSTALAR de:\n  " + game.wstring());
        Say(L"\nSe quitan los archivos que puso EVOLUTION-593 y se devuelven los que había antes.");
        Say(L"La carpeta EVOLUTION-593 con tus perfiles, capturas y versiones de FSR se conserva.");
        Say(L"Con el juego cerrado, escribe S y pulsa Enter (cualquier otra cosa cancela):");
        if (!Yes())
            Say(L"Cancelado. No se tocó nada.");
        else
        {
            const auto report = Ren::Uninstall(game);
            if (report.ok)
                NrAmd::Uninstall(game);
            Say(report.ok ? L"LISTO. EVOLUTION-593 se quitó. Puedes borrar este mismo archivo."
                          : L"ERROR: " + Wide(report.error));
        }
        Wait();
        return 0;
    }

    Say(L"EVOLUTION-593 " + Wide(kVersion) + L" - INSTALADOR\n");
    fs::path game = argc > 1 ? fs::path(argv[1]) : fs::path();
    if (game == L"--revisar")
    {
        for (int i = 2; i < argc; i++)
        {
            bool ask = false;
            const auto g = Ren::Recognise(argv[i]);
            if (!g.program.empty())
                Describe(g);
            Judge(g, ask);
            Say(L"----------");
        }
        return 0;
    }
    if (game.empty())
    {
        Say(L"Se abre una ventana: elige la carpeta del juego.");
        game = PickFolder();
    }
    if (game.empty())
    {
        Say(L"No elegiste carpeta. No se cambió nada.");
        Wait();
        return 0;
    }

    Say(L"Mirando el juego, puede tardar un poco...\n");
    const auto g = Ren::Recognise(game);
    if (!g.program.empty())
        Describe(g);
    bool ask = false;
    if (!Judge(g, ask))
    {
        Say(L"\nNo se cambió nada.");
        Wait();
        return 1;
    }
    game = g.program.parent_path();
    const fs::path ini = game / L"OptiScaler.ini";
    // In a game with no upscaler MFG Unlocker looks for the depth and the motion. Already so in an earlier install: not asked again
    bool finder = Ren::GetIni(ini, "FrameGen", "FGInput") == "plugin";
    // Only the smoothing, no generated frames: DirectX 11 games
    bool smooth = !finder && Ren::GetIni(ini, "FrameGen", "FGInput") == "nofg" && !Ren::GetIni(ini, "EvoSmooth", "Enabled").empty();
    const bool wasSmooth = smooth;
    if (finder)
        Say(L"\nYa está puesto el modo SIN ESCALADOR en este juego: se actualiza.");
    else if (smooth && !ask)
        Say(L"\nYa está puesto SOLO EL SUAVIZADOR en este juego: se actualiza.");
    else if (ask)
    {
        if (smooth) // asked again: it is the way to add the generated frames later
            Say(L"\nAhora está puesto SOLO EL SUAVIZADOR. Elige B para dejarlo así, o N para generar fotogramas también.");
        Say(L"\n¿En las opciones gráficas del juego puedes elegir DLSS, FSR o XeSS?");
        Say(L"  S = sí, puedo elegir uno.");
        Say(L"  N = no, el juego no trae ninguno. Se instala el modo SIN ESCALADOR (en pruebas).");
        if (g.dx11)
            Say(L"      Genera fotogramas y también pone el suavizador.");
        if (g.dx11)
            Say(L"  B = solo quiero el SUAVIZADOR (bordes limpios y nitidez), sin generar fotogramas.");
        Say(g.dx11 ? L"Escribe S, N o B y pulsa Enter (cualquier otra cosa cancela):"
                   : L"Escribe S o N y pulsa Enter (cualquier otra cosa cancela):");
        const wchar_t answer = Answer();
        finder = answer == L'n';
        smooth = g.dx11 && answer == L'b';
        if (answer != L's' && !finder && !smooth)
        {
            Say(L"Cancelado. No se cambió nada.");
            Wait();
            return 1;
        }
    }

    if (const fs::path source = self.parent_path() / L"EVOLUTION-593-archivos"; finder && !Buscador::FromHere(source, game, self.parent_path()))
    {
        Say(L"\nEl modo SIN ESCALADOR necesita MFG Unlocker 1.8.1, un programa gratuito de otro autor (dashdogy, licencia MIT).");
        Say(L"No va en este paquete. Se descarga de su página oficial y se comprueba que es la versión que probamos:");
        Say(std::wstring(L"  ") + Buscador::kPage);
        Say(L"Escribe S y pulsa Enter para descargarlo (cualquier otra cosa cancela):");
        const bool yes = Yes();
        if (yes)
            Say(L"Descargando...");
        if (!yes || !Buscador::Download(source))
        {
            if (yes)
            {
                Say(L"\nNo se pudo descargar. También puedes bajarlo tú de esa página: guarda " + std::wstring(Buscador::kZipName));
                Say(L"junto a este instalador, sin descomprimirlo, y ábrelo otra vez.");
            }
            Say(L"Cancelado. No se cambió nada en el juego.");
            Wait();
            return 1;
        }
        Say(L"Descargado y comprobado.");
    }

    // Only what this game can use: the Vulkan and DirectX 11 parts stay out of a DirectX 12 game, and DirectX 11's of a Vulkan one
    const auto skip = [&](const fs::path& relative)
    {
        const auto name = Ren::Lower(relative.filename().wstring());
        if (!finder && (name == L"mfgunlocker.asi" || relative == Ren::kFinderSettings || Ren::Has(name, L"mfg-unlocker")))
            return true;
        return (g.dx12 && name.find(L"_vk.dll") != std::wstring::npos) || ((g.dx12 || g.verdict == Ren::Verdict::ReadyVulkan) && name == L"libxess_dx11.dll");
    };
    const auto report = Ren::Install(self.parent_path() / L"EVOLUTION-593-archivos", game, Identify, skip, Ren::ProxyFor(g));
    const int times = ScreenHertz() >= 160 && !finder ? 3 : 2;
    if (report.ok && finder &&
        !(Ren::SetIni(ini, "FrameGen", "FGInput", "plugin") && Ren::SetIni(ini, "FrameGen", "FGOutput", "fsrfg") &&
          Ren::SetIni(ini, "FrameGen", "EvoGenerator", "true") && Ren::SetIni(ini, "FrameGen", "Enabled", "true") &&
          Ren::SetIni(ini, "Plugins", "LoadAsiPlugins", "true") &&
          // the game's own V-Sync holds it to a fraction of the screen's rate (47 in Odyssey and Valheim); a choice already made stays
          (Ren::GetIni(ini, "V-Sync", "ForceVsync") == "true" || Ren::SetIni(ini, "V-Sync", "ForceVsync", "false")) &&
          (report.keptSettings || Ren::SetIni(ini, "FrameGen", "EvoMultiplier", std::to_string(times)))))
        Say(L"\nAVISO: no pude escribir los ajustes del modo sin escalador.");
    // The finder takes the game's motion blur out and puts the picture that pass reads in its place: in Watch Dogs that is a
    // mask, red and black. An update keeps the settings file of before, without this; a choice already made stays
    if (const auto feed = game / Ren::kFinderSettings; report.ok && finder && Ren::GetIni(feed, "SceneFeed", "GameMotionBlur").empty() &&
                                                       !Ren::SetIni(feed, "SceneFeed", "GameMotionBlur", "1"))
        Say(L"\nAVISO: no pude escribir el ajuste del desenfoque del modo sin escalador.");
    if (report.ok && finder && g.dx11 && !report.keptSettings && !Ren::SetIni(ini, "EvoSmooth", "Enabled", "true"))
        Say(L"\nAVISO: no pude encender el suavizador. Se enciende en el juego con la tecla Supr.");
    if (report.ok && smooth && !(Ren::SetIni(ini, "FrameGen", "FGInput", "nofg") && Ren::SetIni(ini, "FrameGen", "FGOutput", "nofg") &&
                                 ((report.keptSettings && wasSmooth) || Ren::SetIni(ini, "EvoSmooth", "Enabled", "true"))))
        Say(L"\nAVISO: no pude escribir los ajustes del suavizador.");
    // From only the smoothing to generating with the game's upscaler: the kept settings said not to generate
    if (report.ok && (!report.keptSettings || wasSmooth) && !finder && !smooth)
    {
        bool written = true;
        if (g.dx12 || g.dx11 || g.vulkan || g.verdict == Ren::Verdict::Unknown)
        {
            written = Ren::SetIni(ini, "FrameGen", "EvoMultiplier", std::to_string(times)) && Ren::SetIni(ini, "FrameGen", "EvoGenerator", "true") &&
                      Ren::SetIni(ini, "FrameGen", "FGOutput", "fsrfg") && Ren::SetIni(ini, "FrameGen", "FGInput", "upscaler") &&
                      Ren::SetIni(ini, "FrameGen", "Enabled", "true");
            if (g.dlss && HasRtx())
                written = written && Ren::SetIni(ini, "Upscalers", "Dx12Upscaler", "dlss") && Ren::SetIni(ini, "Upscalers", "Dx11Upscaler", "dlss") &&
                          Ren::SetIni(ini, "Upscalers", "VulkanUpscaler", "dlss");
        }
        if (!written)
            Say(L"\nAVISO: no pude escribir los ajustes. Actívalo en el juego: Insert, Frame Gen.");
    }
    if (!report.ok)
        Say(L"\nERROR: " + Wide(report.error));
    else
    {
        fs::copy_file(self, game / L"evolution-593-desinstalar.exe", fs::copy_options::overwrite_existing, ec);
        Say(report.updated ? L"\nLISTO: EVOLUTION-593 actualizado." : L"\nLISTO: EVOLUTION-593 instalado.");
        if (report.keptSettings)
            Say(L"Tus ajustes (OptiScaler.ini) se conservaron.");
        for (const auto& name : report.movedAside)
            Say(L"Se guardó lo que había antes: " + Wide(name) + L".antes-evolution-593");
        const bool neural = OfferNeuralRendering(self.parent_path() / L"EVOLUTION-593-archivos" / L"NR-AMD", game, self.parent_path());
        if (neural && !Ren::SetIni(ini, "Plugins", "LoadAsiPlugins", "true"))
            Say(L"AVISO: no pude escribir el ajuste que lo carga.");
        Say(L"\nQUÉ HACER AHORA");
        int step = 1;
        const auto next = [&](const std::wstring& what) { Say(L" " + std::to_wstring(step++) + L". " + what); };
        if (g.dx12 && g.dx11)
            next(L"Si el juego deja elegir, ábrelo con DirectX 12.");
        if (smooth)
        {
            next(L"En las opciones gráficas del juego apaga el suavizado (FXAA, TXAA...): emborrona la imagen.");
            next(L"La tecla Supr pone y quita el suavizador. La nitidez se ajusta con Insert, en Mejoras.");
            next(L"Así no se generan fotogramas. Si los quieres, abre otra vez este instalador y elige N.");
        }
        else if (finder)
            next(L"Entra en una partida: el generador empieza cuando hay una escena en 3D, no en todos los menús.");
        else
            next(g.dlss && HasRtx() ? L"En las opciones gráficas del juego enciende DLSS." : L"En las opciones gráficas del juego enciende el escalador (DLSS, FSR o XeSS).");
        if (finder || smooth)
            ;
        else if (g.nvidiaFrames)
            next(L"Enciende también la generación de fotogramas de NVIDIA del juego: el HUD sale más limpio.");
        else if (g.ownFrames)
            next(L"Apaga la generación de fotogramas del juego: la hace EVOLUTION-593.");
        if (!report.keptSettings && !smooth)
            next(L"Pulsa Insert para ver el menú. Está puesto en X" + std::to_wstring(times) + L"; en Frame Gen puedes elegir X2, X3 o X4.");
        else if (!smooth)
            next(L"Pulsa Insert para ver el menú.");
        if (finder)
            next(L"Este modo está en pruebas: si ves manchas o la imagen rara, cuéntalo. No lo uses en juegos en línea.");
        else if (!g.nvidiaFrames && !smooth)
            next(L"Si los textos o el mapa dejan rastro: Insert, Frame Gen, Soluciones, HUDFix.");
        if (neural)
            next(L"Neural Rendering viene apagado: Insert, Mejoras, Neural Rendering (o la tecla F6). La primera vez tarda en arrancar.");
        Say(L"\nPara quitarlo: evolution-593-desinstalar.exe en la carpeta del juego.");
    }
    Wait();
    return report.ok ? 0 : 1;
}
