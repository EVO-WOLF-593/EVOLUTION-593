// EVOLUTION-593: installer, with a window that looks like the mod's own menu. Named evolution-593-desinstalar.exe (inside
// a game's folder) it uninstalls instead. The files it installs are in the folder EVOLUTION-593-archivos next to it.
//   INSTALAR-EVOLUTION-593.exe [folder or .exe]
// Without a window, for the tests. They print what they did:
//   INSTALAR-EVOLUTION-593.exe --revisar <folder> [...]                      only looks, touches nothing
//   INSTALAR-EVOLUTION-593.exe --juegos [name] [folder of Epic manifests]     the games it finds
//   INSTALAR-EVOLUTION-593.exe --sin-ventana <folder> [escalador|sin-escalador|suavizador] [radeon3|radeon4]
//   evolution-593-desinstalar.exe --sin-ventana [conservar]
#define NOMINMAX
#include "estilo.h"
#include <windowsx.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <atomic>
#include <cstdio>
#include <thread>
#include "../../../resource.h"
#include "obra.h"

namespace fs = std::filesystem;
using namespace Estilo;
using Obra::Mode;
using Ren::T;

static constexpr float kWide = 1000.f, kHigh = 680.f;
static constexpr UINT kFinished = WM_APP + 1, kPickDll = WM_APP + 2, kGames = WM_APP + 3;

enum class Screen
{
    Pick,    // which game
    Busy,    // looking, installing or uninstalling
    Found,   // what game it is and how to install
    Done,
    Failed,
    Leave,   // uninstall?
    Left     // uninstalled
};

static HWND window;
static HINSTANCE module;
static Screen screen = Screen::Pick;
static Obra::Plan plan;
static Obra::Outcome outcome;
static bool neural = false, keepData = false, hasReShade = false, hasData = false, gone = false; // gone: it is uninstalled
static std::wstring problem;
static std::atomic<const wchar_t*> phase { L"" };
static fs::path self, leaving; // leaving: the game to uninstall from
static fs::path fromDll;
static std::thread worker;
static int tick = 0;

// ---- what can be pressed: noted while drawing ----
struct Spot
{
    RectF box;
    std::function<void()> act;
    bool primary;
};
static std::vector<Spot> spots;
static PointF mouse { -1, -1 };

static float Scale() { RECT r; GetClientRect(window, &r); return r.right / kWide; }
static void Show(Screen s) { screen = s; InvalidateRect(window, nullptr, FALSE); }

static bool Over(const RectF& box) { return box.Contains(mouse) != 0; }
static void Press(const RectF& box, std::function<void()> act, bool primary = false) { spots.push_back({ box, std::move(act), primary }); }

static void Button(const Brushes& b, float x, float y, float w, const std::wstring& text, std::function<void()> act, bool on = false, bool dead = false, bool primary = false)
{
    const RectF box(x, y, w, 42);
    b.Button(x, y, w, text, on, dead, Over(box));
    if (!dead)
        Press(box, std::move(act), primary);
}

// ---- the work, on its own thread ----
static void Work(const wchar_t* first, std::function<Screen()> job)
{
    if (worker.joinable())
        worker.join();
    phase = first;
    Show(Screen::Busy);
    worker = std::thread(
        [job = std::move(job)]
        {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            const Screen next = job();
            CoUninitialize();
            PostMessageW(window, kFinished, (WPARAM) next, 0);
        });
}

static fs::path Source() { return self.parent_path() / L"EVOLUTION-593-archivos"; }

static void LookAt(const fs::path& picked)
{
    Work(T(L"Mirando el juego. Puede tardar un poco...", L"Looking at the game. It can take a moment..."),
         [picked]
         {
             plan = Obra::Look(picked, Source());
             neural = false;
             return Screen::Found;
         });
}

static bool CanWrite(const fs::path& folder)
{
    const HANDLE file = CreateFileW((folder / L"evolution-593-prueba.tmp").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_EXISTS;
    CloseHandle(file);
    return true;
}
// Some folders (Program Files) only let an administrator write: it opens again as one, at the same place
static bool AsAdministrator(const fs::path& folder)
{
    if (CanWrite(folder) || IsUserAnAdmin())
        return false;
    const std::wstring arguments = L"\"" + folder.wstring() + L"\"";
    SHELLEXECUTEINFOW run { sizeof(run) };
    run.lpVerb = L"runas";
    run.lpFile = self.c_str();
    run.lpParameters = arguments.c_str();
    run.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&run))
        return false;
    DestroyWindow(window);
    return true;
}

static void StartInstall()
{
    if (AsAdministrator(plan.folder))
        return;
    Work(T(L"Preparando...", L"Getting ready..."),
         []
         {
             outcome = Obra::Install(plan, neural, self, [](const wchar_t* what) { phase = what; },
                                     []
                                     {
                                         SendMessageW(window, kPickDll, 0, 0);
                                         return fromDll;
                                     });
             problem = outcome.error;
             return outcome.ok ? Screen::Done : Screen::Failed;
         });
}
static void StartLeaving()
{
    if (AsAdministrator(leaving))
        return;
    Work(T(L"Devolviendo el juego a como estaba...", L"Putting the game back as it was..."),
         []
         {
             problem = Obra::Uninstall(leaving, keepData);
             gone = Ren::ReadManifest(leaving).empty();
             return problem.empty() ? Screen::Left : Screen::Failed;
         });
}

static void PickFolder()
{
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        return;
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    dialog->SetTitle(T(L"Elige la carpeta del juego", L"Choose the game's folder"));
    fs::path picked;
    IShellItem* item = nullptr;
    if (SUCCEEDED(dialog->Show(window)) && SUCCEEDED(dialog->GetResult(&item)))
    {
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
        {
            picked = path;
            CoTaskMemFree(path);
        }
        item->Release();
    }
    dialog->Release();
    if (!picked.empty())
        LookAt(picked);
}
static void OpenFolder(const fs::path& folder) { ShellExecuteW(window, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }
static void Close() { PostMessageW(window, WM_CLOSE, 0, 0); }

// ---- the screens. The dark part goes from 40,130 to 960,580 ----
static constexpr float kLeft = 72.f, kTextWide = 856.f;

// The games of this PC: written by the user, those that match, the one marked and the first one shown
static constexpr int kRows = 5;
static constexpr float kRowHigh = 42.f, kListTop = 262.f;
static std::vector<Juegos::Game> games;
static bool searched = false; // the search has finished
static std::wstring typing;
static std::vector<const Juegos::Game*> matching;
static int marked = 0, firstRow = 0;

static void Filter()
{
    matching.clear();
    for (const auto& g : games)
        if (Juegos::Matches(g, typing))
            matching.push_back(&g);
    std::stable_partition(matching.begin(), matching.end(), [](const auto* g) { return Juegos::Begins(*g, typing); });
    InvalidateRect(window, nullptr, FALSE);
}
static void Typed(const std::wstring& text)
{
    typing = text.substr(0, 60);
    marked = firstRow = 0;
    Filter();
}
static void Scroll(int rows)
{
    firstRow = std::clamp(firstRow + rows, 0, max(0, (int) matching.size() - kRows));
    InvalidateRect(window, nullptr, FALSE);
}
static void Mark(int by)
{
    if (matching.empty())
        return;
    marked = std::clamp(marked + by, 0, (int) matching.size() - 1);
    firstRow = std::clamp(firstRow, marked - kRows + 1, marked);
    Scroll(0);
}
static void SearchGames()
{
    std::thread(
        []
        {
            Juegos::Find([](const std::vector<Juegos::Game>& found, bool done)
                         { PostMessageW(window, kGames, done, (LPARAM) new std::vector<Juegos::Game>(found)); });
        })
        .detach();
}

static void DrawPick(const Brushes& b)
{
    b.Tape(kLeft, 146, 300, 50, T(L"¿Qué juego?", L"Which game?"), 30, -1.2f, 1);
    b.Lines(*plain, 17, kLeft + 326, 148, kTextWide - 326, T(L"Cierra el juego. Después escribe su nombre, o elígelo en la lista.", L"Close the game. Then type its name, or choose it from the list."), kCream);

    const RectF box(kLeft, 208, kTextWide, 42);
    SolidBrush inside(C(0, 0.55f));
    b.g.FillRectangle(&inside, box);
    Pen edge(C(kBlue, 0.75f), 2);
    b.g.DrawRectangle(&edge, box);
    if (typing.empty())
        b.Write(*plain, 19, kLeft + 20, 229, T(L"Escribe aquí el nombre de tu juego", L"Type your game's name here"), kDim);
    else
    {
        b.Write(*bold, 19, kLeft + 14, 229, typing, kBright, 0, kTextWide - 80);
        b.Write(*bold, 20, kLeft + kTextWide - 24, 228, L"\x2715", Over(RectF(kLeft + kTextWide - 48, 208, 48, 42)) ? kBright : kDim, 0.5f);
        Press(RectF(kLeft + kTextWide - 48, 208, 48, 42), [] { Typed(L""); });
    }
    const float caret = kLeft + 14 + (typing.empty() ? 0 : min(b.WidthOf(*bold, 19, typing), kTextWide - 80) + 2);
    SolidBrush blue(C(kBlue));
    b.g.FillRectangle(&blue, caret, 217.f, 2.f, 24.f);

    const int all = (int) matching.size();
    const float wide = all > kRows ? kTextWide - 18 : kTextWide;
    for (int i = 0; i < kRows && firstRow + i < all; i++)
    {
        const auto& g = *matching[firstRow + i];
        const RectF row(kLeft, kListTop + i * kRowHigh, wide, kRowHigh - 4);
        const bool on = firstRow + i == marked;
        SolidBrush fill(on ? C(kBlue, 0.22f) : C(0xFFFFFF, Over(row) ? 0.13f : 0.05f));
        b.g.FillRectangle(&fill, row);
        if (on)
            b.g.FillRectangle(&blue, row.X, row.Y, 4.f, row.Height);
        const float middle = row.Y + row.Height / 2;
        b.Write(*bold, 18, row.X + 16, middle, g.name, kBright, 0, wide - 250);
        b.Write(*plain, 15, row.X + wide - 14, middle, std::wstring(T(L"disco ", L"disk ")) + (wchar_t) towupper(g.folder.wstring()[0]) + L":", kDim, 1);
        if (*g.store)
            b.Label(row.X + wide - 200, middle - 12.5f, g.store);
        Press(row, [folder = g.folder] { LookAt(folder); }, on);
    }
    if (all > kRows) // where the list is, and the wheel or a click to move it
    {
        const RectF track(kLeft + kTextWide - 10, kListTop, 10, kRows * kRowHigh - 4);
        SolidBrush dark(C(0xFFFFFF, 0.08f)), light(C(0xD9D6C8, 0.6f));
        b.g.FillRectangle(&dark, track);
        b.g.FillRectangle(&light, track.X, track.Y + track.Height * firstRow / all, track.Width, track.Height * kRows / all);
        Press(RectF(track.X - 6, track.Y, 16, track.Height / 2), [] { Scroll(-kRows); });
        Press(RectF(track.X - 6, track.Y + track.Height / 2, 16, track.Height / 2), [] { Scroll(kRows); });
    }
    if (all == 0)
        b.Lines(*plain, 19, kLeft + 16, kListTop + 24, kTextWide - 32,
                !searched ? T(L"Buscando tus juegos...", L"Looking for your games...")
                : typing.empty() ? T(L"No encontré juegos en este PC. Ponlo a mano, aquí abajo.", L"I found no games on this PC. Choose it by hand, below.")
                                 : T(L"No encuentro ese juego. Prueba con una sola palabra de su nombre, o ponlo a mano, aquí abajo.", L"I can't find that game. Try a single word of its name, or choose it by hand, below."),
                kAmber);

    const RectF drop(kLeft, 484, kTextWide, 78);
    Pen dash(C(0x8B8D8C, 0.8f), 2);
    dash.SetDashStyle(DashStyleDash);
    b.g.DrawRectangle(&dash, drop);
    b.Write(*marker, 23, kLeft + 20, 508, T(L"¿No sale en la lista?", L"Not in the list?"), kCream);
    b.Write(*plain, 17, kLeft + 20, 539, T(L"Arrastra aquí su programa (el .exe), o elige su carpeta.", L"Drag its program (the .exe) here, or choose its folder."), kCream, 0, 560);
    Button(b, kLeft + kTextWide - 236, 502, 216, T(L"Elegir la carpeta", L"Choose the folder"), PickFolder, false, false, all == 0);
    b.Lines(*plain, 16, 44, 596, 912,
            T(L"Solo para juegos de un jugador y de 64 bits. No lo uses en juegos en línea ni con antitrampas.\nSi el mod ya está puesto, se actualiza y tus ajustes se conservan.",
              L"Only for single player, 64-bit games. Never use it in online games or with anti-cheat.\nIf the mod is already there it is updated, and your settings stay."),
            kCream);
}

static void DrawBusy(const Brushes& b)
{
    b.Tape(kWide / 2 - 190, 240, 380, 64, T(L"Un momento...", L"One moment..."), 38, -1.5f, 2);
    for (int i = 0; i < 7; i++)
        b.Jewel(kWide / 2 - 120 + i * 40.f, 368, i == tick % 7, 12);
    b.Write(*plain, 19, kWide / 2, 424, phase.load(), kCream, 0.5f, kTextWide);
}

static void DrawFound(const Brushes& b)
{
    const auto& g = plan.game;
    b.Tape(kLeft, 152, 400, 50, g.program.empty() ? T(L"Mmm...", L"Hmm...") : g.program.stem().wstring(), 28, -1.f, 1);
    float y = 218;
    if (!g.program.empty())
    {
        const std::pair<const wchar_t*, std::wstring> rows[] = {
            { T(L"CARPETA", L"FOLDER"), plan.folder.wstring() },
            { T(L"GRÁFICOS", L"GRAPHICS"), Obra::Api(g) },
            { T(L"ESCALADOR", L"UPSCALER"), Obra::Scalers(g) },
        };
        for (const auto& [name, value] : rows)
        {
            b.Label(kLeft, y, name);
            b.Write(*plain, 17, kLeft + 120, y + 12, value, kBright, 0, kTextWide - 120);
            y += 34;
        }
        y += 14;
    }
    b.Jewel(kLeft + 16, y + 17, plan.possible, 15);
    b.Write(*bold, 24, kLeft + 46, y + 14, plan.headline, plan.sure ? kBlue : plan.possible ? kAmber : kRed, 0, kTextWide - 46);
    y += 36 + b.Lines(*plain, 17, kLeft + 46, y + 34, kTextWide - 46, plan.detail, kCream) + 14;

    if (plan.possible && plan.ask)
    {
        b.Write(*bold, 18, kLeft, y + 10, T(L"¿Las opciones gráficas del juego dejan elegir DLSS, FSR o XeSS?", L"Do the game's graphics options let you choose DLSS, FSR or XeSS?"), kBright, 0, kTextWide);
        y += 30;
        struct Choice
        {
            Mode mode;
            const wchar_t* text;
        };
        const Choice choices[] = { { Mode::Upscaler, T(L"Sí, puedo elegir uno", L"Yes, I can choose one") },
                                   { Mode::Finder, T(L"No trae ninguno", L"It has none") },
                                   { Mode::Smooth, T(L"Solo quiero el suavizador", L"I only want the smoother") } };
        float x = kLeft;
        for (const auto& c : choices)
        {
            if (c.mode == Mode::Smooth && !plan.canSmooth)
                continue;
            Button(b, x, y, 270, c.text, [mode = c.mode] { plan.mode = mode; Show(Screen::Found); }, plan.mode == c.mode);
            x += 290;
        }
        y += 54;
    }
    const wchar_t* about = nullptr;
    if (plan.possible && plan.mode == Mode::Finder)
        about = plan.wasFinder ? T(L"El modo sin escalador ya está puesto en este juego. Si falta MFG Unlocker, se descarga de la página de su autor.",
                                   L"The mode without an upscaler is already in this game. If MFG Unlocker is missing, it is downloaded from its author's page.")
                               : T(L"Modo sin escalador, en pruebas. Usa MFG Unlocker 1.8.1, gratuito, de dashdogy (licencia MIT). Si no lo tienes, al instalar se descarga de su página de GitHub.",
                                   L"Mode without an upscaler, being tested. It uses MFG Unlocker 1.8.1, free, by dashdogy (MIT licence). If you don't have it, installing downloads it from its GitHub page.");
    else if (plan.possible && plan.mode == Mode::Smooth)
        about = T(L"Bordes limpios y nitidez, sin crear fotogramas.", L"Clean edges and sharpness, without extra frames.");
    if (about != nullptr)
        y += b.Lines(*plain, 16, kLeft, y, kTextWide, about, kDim) + 10;
    if (plan.possible && plan.neural)
    {
        b.Put(neural ? Pieces::SwitchOn : Pieces::SwitchOff, kLeft + 20, y + 24, 0.8f);
        b.Write(*bold, 17, kLeft + 54, y + 14, T(L"Poner también Neural Rendering (en pruebas en Radeon)", L"Neural Rendering too (being tested on Radeon)"), kBright);
        b.Write(*plain, 15, kLeft + 54, y + 34, T(L"Ocupa cerca de 1 GB y baja los fotogramas. Necesita nvngx_dlssnr.dll, de un juego con DLSS 5.", L"It takes about 1 GB and lowers the frame rate. It needs nvngx_dlssnr.dll, from a game with DLSS 5."), kDim, 0, kTextWide - 54);
        Press(RectF(kLeft, y, kTextWide, 48), [] { neural = !neural; Show(Screen::Found); });
    }

    Button(b, 40, 606, 220, T(L"Elegir otro juego", L"Choose another game"), [] { Show(Screen::Pick); }, !plan.possible, false, !plan.possible);
    if (plan.possible)
        Button(b, 700, 606, 260, plan.installed ? T(L"Actualizar", L"Update") : T(L"Instalar", L"Install"), StartInstall, true, plan.mode == Mode::None, true);
}

static void DrawDone(const Brushes& b)
{
    b.Tape(kLeft, 152, 380, 54, outcome.updated ? T(L"¡Actualizado!", L"Updated!") : T(L"¡Instalado!", L"Installed!"), 34, -1.2f, 1);
    float y = 226;
    b.Write(*bold, 19, kLeft, y + 8, T(L"Qué hacer ahora", L"What to do now"), kBlue);
    y += 32;
    int n = 1;
    for (const auto& step : outcome.steps)
    {
        b.Write(*marker, 21, kLeft + 6, y + 12, std::to_wstring(n++), kCream);
        y += max(26.f, b.Lines(*plain, 17, kLeft + 36, y, kTextWide - 36, step, kBright)) + 7;
    }
    y += 8;
    for (const auto& warning : outcome.warnings)
        y += b.Lines(*plain, 16, kLeft, y, kTextWide, warning, kAmber) + 5;
    for (const auto& note : outcome.notes)
        y += b.Lines(*plain, 15, kLeft, y, kTextWide, note, kDim) + 4;
    b.Lines(*plain, 15, kLeft, y, kTextWide, T(L"Para quitarlo: evolution-593-desinstalar.exe, en la carpeta del juego.", L"To remove it: evolution-593-desinstalar.exe, in the game's folder."), kDim);
    Button(b, 40, 606, 220, T(L"Abrir la carpeta", L"Open the folder"), [] { OpenFolder(plan.folder); });
    Button(b, 280, 606, 220, T(L"Otro juego", L"Another game"), [] { Show(Screen::Pick); });
    Button(b, 700, 606, 260, T(L"Cerrar", L"Close"), Close, true, false, true);
}

static void DrawFailed(const Brushes& b)
{
    b.Tape(kLeft, 158, 330, 54, T(L"No salió", L"It didn't work"), 32, -1.2f, 2);
    b.Lines(*plain, 19, kLeft, 240, kTextWide, problem, kAmber);
    Button(b, 40, 606, 220, T(L"Volver", L"Back"), [] { Show(leaving.empty() ? Screen::Found : Screen::Leave); }, true, gone, true);
    Button(b, 700, 606, 260, T(L"Cerrar", L"Close"), Close);
}

static void DrawLeave(const Brushes& b)
{
    b.Tape(kLeft, 158, 460, 54, T(L"¿Quitar el mod?", L"Remove the mod?"), 32, -1.2f, 1);
    b.Label(kLeft, 236, T(L"CARPETA", L"FOLDER"));
    b.Write(*plain, 17, kLeft + 120, 248, leaving.wstring(), kBright, 0, kTextWide - 120);
    b.Lines(*plain, 18, kLeft, 286, kTextWide,
            std::wstring(T(L"Se quita todo lo del mod y el juego queda como antes, sin restos. Cierra el juego primero.", L"All of the mod goes away and the game is left as it was. Close the game first.")) +
                (hasReShade ? T(L"\nReShade también se quita, con sus efectos y sus presets. Va a la Papelera, por si lo quieres recuperar.", L"\nReShade goes too, with its effects and presets, to the recycle bin in case you want it back.") : L""),
            kCream);
    if (hasData)
    {
        b.Put(keepData ? Pieces::SwitchOn : Pieces::SwitchOff, kLeft + 24, 414);
        b.Write(*bold, 18, kLeft + 66, 402, T(L"Conservar la carpeta EVOLUTION-593", L"Keep the folder EVOLUTION-593"), kBright);
        b.Write(*plain, 16, kLeft + 66, 426, keepData ? T(L"Se queda, con tus grabaciones y medidas.", L"It stays, with your recordings and measurements.")
                         : T(L"Se borra: va a la Papelera. Enciéndelo si quieres guardar tus grabaciones y medidas.", L"It is deleted, to the recycle bin. Turn this on to keep your recordings and measurements."), kDim, 0, kTextWide - 66);
        Press(RectF(kLeft, 380, kTextWide, 64), [] { keepData = !keepData; Show(Screen::Leave); });
    }
    Button(b, 40, 606, 220, T(L"Dejarlo", L"Keep it"), Close, false, false, true);
    Button(b, 700, 606, 260, T(L"Quitar", L"Remove"), StartLeaving, true);
}

static void DrawLeft(const Brushes& b)
{
    b.Tape(kLeft, 158, 330, 54, T(L"Quitado", L"Removed"), 32, -1.2f, 1);
    b.Lines(*plain, 19, kLeft, 240, kTextWide, T(L"El juego está como antes. Este programa se borra solo al cerrar esta ventana.", L"The game is as it was. This program deletes itself when you close this window."), kCream);
    Button(b, 40, 606, 220, T(L"Abrir la carpeta", L"Open the folder"), [] { OpenFolder(leaving); });
    Button(b, 700, 606, 260, T(L"Cerrar", L"Close"), Close, true, false, true);
}

static void Draw(Graphics& g, float scale)
{
    g.SetInterpolationMode(InterpolationModeHighQualityBilinear);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.ScaleTransform(scale, scale);
    const Brushes b { g };
    spots.clear();

    b.Sheet(0, 0, kWide, kHigh);
    b.Put(Pieces::Drip, 962, 60, 0.9f);
    b.Tape(44, 34, 400, 66, L"EVOLUTION-593", 42, -2.f);
    b.Label(464, 62, std::wstring(leaving.empty() ? T(L"INSTALADOR ", L"INSTALLER ") : T(L"DESINSTALADOR ", L"UNINSTALLER ")) + Obra::Wide(EVO_VERSION_STR));
    const auto language = [&](const wchar_t* name, float x, bool spanish)
    {
        const RectF box(x, 54, 78, 36);
        b.Write(*bold, 17, x + 39, 72, name, Ren::spanish == spanish ? kBright : Over(box) ? kCream : 0x8B8D8C, 0.5f);
        Press(box, [spanish]
              {
                  Ren::spanish = spanish;
                  if (screen == Screen::Found)
                      Obra::Judge(plan);
                  InvalidateRect(window, nullptr, FALSE);
              });
    };
    // What the finished work says is already written in one language
    if (screen != Screen::Busy && screen != Screen::Done && screen != Screen::Failed)
    {
        language(L"Español", 774, true);
        b.Write(*plain, 17, 859, 72, L"/", kDim, 0.5f);
        language(L"English", 866, false);
    }
    b.Well(40, 130, 920, 450);

    switch (screen)
    {
    case Screen::Pick: DrawPick(b); break;
    case Screen::Busy: DrawBusy(b); break;
    case Screen::Found: DrawFound(b); break;
    case Screen::Done: DrawDone(b); break;
    case Screen::Failed: DrawFailed(b); break;
    case Screen::Leave: DrawLeave(b); break;
    case Screen::Left: DrawLeft(b); break;
    }
}

static void Paint()
{
    PAINTSTRUCT paint;
    const HDC to = BeginPaint(window, &paint);
    RECT r;
    GetClientRect(window, &r);
    if (r.right > 0 && r.bottom > 0)
    {
        Bitmap page(r.right, r.bottom, PixelFormat32bppPARGB);
        {
            Graphics g(&page);
            Draw(g, r.right / kWide);
        }
        Graphics out(to);
        out.DrawImage(&page, 0, 0, r.right, r.bottom);
    }
    EndPaint(window, &paint);
}

static Spot* SpotAt(const PointF& at)
{
    for (auto& s : spots)
        if (s.box.Contains(at))
            return &s;
    return nullptr;
}

static LRESULT CALLBACK Handle(HWND hwnd, UINT message, WPARAM w, LPARAM l)
{
    switch (message)
    {
    case WM_PAINT: Paint(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_TIMER:
        if (screen == Screen::Busy)
        {
            tick++;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_MOUSEMOVE:
    {
        const Spot* before = SpotAt(mouse);
        const float s = Scale();
        mouse = PointF(GET_X_LPARAM(l) / s, GET_Y_LPARAM(l) / s);
        if (SpotAt(mouse) != before)
            InvalidateRect(hwnd, nullptr, FALSE);
        TRACKMOUSEEVENT leave { sizeof(leave), TME_LEAVE, hwnd, 0 };
        TrackMouseEvent(&leave);
        return 0;
    }
    case WM_MOUSELEAVE:
        mouse = PointF(-1, -1);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT)
        {
            SetCursor(LoadCursorW(nullptr, SpotAt(mouse) ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_LBUTTONUP:
    {
        const float s = Scale();
        if (const Spot* spot = SpotAt(PointF(GET_X_LPARAM(l) / s, GET_Y_LPARAM(l) / s)))
        {
            const auto act = spot->act; // drawing again clears the list
            act();
        }
        return 0;
    }
    case WM_MOUSEWHEEL:
        if (screen == Screen::Pick)
            Scroll(GET_WHEEL_DELTA_WPARAM(w) > 0 ? -1 : 1);
        return 0;
    case WM_CHAR:
        if (screen != Screen::Pick)
            return 0;
        if (w == VK_BACK && !typing.empty())
            Typed(typing.substr(0, typing.size() - 1));
        else if (w == 22 && OpenClipboard(hwnd)) // Ctrl+V
        {
            std::wstring pasted;
            if (const HANDLE data = GetClipboardData(CF_UNICODETEXT))
                if (const auto* text = (const wchar_t*) GlobalLock(data))
                {
                    pasted = std::wstring(text).substr(0, 60);
                    GlobalUnlock(data);
                }
            CloseClipboard();
            std::erase_if(pasted, [](wchar_t c) { return c < 32; });
            Typed(typing + pasted);
        }
        else if (w >= 32 && w != 127)
            Typed(typing + (wchar_t) w);
        return 0;
    case kGames:
    {
        const std::unique_ptr<std::vector<Juegos::Game>> found((std::vector<Juegos::Game>*) l);
        const fs::path was = marked < (int) matching.size() ? matching[marked]->folder : fs::path();
        matching.clear();
        games = std::move(*found);
        searched = w != 0;
        Filter();
        // More games have come in between: the mark stays on the same one, unless it was on the first, untouched
        if (marked > 0)
            for (int i = 0; i < (int) matching.size(); i++)
                if (matching[i]->folder == was)
                    marked = i;
        Mark(0);
        return 0;
    }
    case WM_KEYDOWN:
        if (screen == Screen::Pick && (w == VK_UP || w == VK_DOWN || w == VK_PRIOR || w == VK_NEXT))
            Mark(w == VK_UP ? -1 : w == VK_DOWN ? 1 : w == VK_PRIOR ? -kRows : kRows);
        else if (w == VK_ESCAPE && screen == Screen::Pick && !typing.empty())
            Typed(L"");
        else if (w == VK_ESCAPE && screen != Screen::Busy)
            Close();
        else if (w == VK_RETURN)
            for (const auto& s : spots)
                if (s.primary)
                {
                    const auto act = s.act;
                    act();
                    break;
                }
        return 0;
    case WM_DROPFILES:
    {
        wchar_t path[32768] {};
        const bool good = DragQueryFileW((HDROP) w, 0, path, 32768) > 0;
        DragFinish((HDROP) w);
        if (good && leaving.empty() && screen != Screen::Busy)
            LookAt(path);
        return 0;
    }
    case kFinished:
        if (worker.joinable())
            worker.join();
        Show((Screen) w);
        return 0;
    case kPickDll: fromDll = NrAmd::PickDll(); return 0;
    case WM_DPICHANGED:
    {
        const RECT* r = (const RECT*) l;
        SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_CLOSE:
        if (screen != Screen::Busy) // half way through the copy is no moment to leave
            DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, message, w, l);
}

static void Print(const std::wstring& text)
{
    const std::wstring line = text + L"\r\n";
    const int n = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int) line.size(), nullptr, 0, nullptr, nullptr);
    std::string bytes(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int) line.size(), bytes.data(), n, nullptr, nullptr);
    DWORD written = 0;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), bytes.data(), n, &written, nullptr);
}
static void Print(const Obra::Plan& p)
{
    Print(p.game.program.wstring() + L" | " + Obra::Api(p.game) + L" | " + Obra::Scalers(p.game) + L" | " + p.headline + L": " + p.detail);
}

// The last thing left in the game's folder. A program can't delete its own file while it runs: the system's command line
// does, a moment after this one closes
static void DeleteMyself()
{
    if (!gone || leaving.empty())
        return;
    wchar_t system[MAX_PATH] {};
    GetSystemDirectoryW(system, MAX_PATH);
    std::wstring line = L"\"" + std::wstring(system) + L"\\cmd.exe\" /d /v:off /c \"ping -n 3 127.0.0.1 >nul & del /f /q \"%EVO_QUITAR%\"\"";
    SetEnvironmentVariableW(L"EVO_QUITAR", self.c_str()); // the path goes apart: it can have any character in it
    STARTUPINFOW start { sizeof(start) };
    PROCESS_INFORMATION process {};
    if (CreateProcessW((fs::path(system) / L"cmd.exe").c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, system, &start, &process))
    {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
}

static int WithoutWindow(int argc, wchar_t** argv, bool uninstall)
{
    if (uninstall)
    {
        const auto wrong = Obra::Uninstall(leaving, argc > 2 && std::wstring(argv[2]) == L"conservar");
        Print(wrong.empty() ? T(L"QUITADO", L"REMOVED") : wrong);
        gone = Ren::ReadManifest(leaving).empty();
        DeleteMyself();
        return wrong.empty() ? 0 : 1;
    }
    auto p = Obra::Look(argc > 2 ? argv[2] : L"", Source());
    Print(p);
    const std::wstring mode = argc > 3 ? argv[3] : L"";
    if (!mode.empty())
        p.mode = mode == L"sin-escalador" ? Mode::Finder : mode == L"suavizador" ? Mode::Smooth : Mode::Upscaler;
    if (!p.possible || p.mode == Mode::None)
        return 1;
    // radeon3 or radeon4: with Neural Rendering, for that generation even when this PC has another card
    const std::wstring radeon = argc > 4 ? argv[4] : L"";
    if (radeon == L"radeon3" || radeon == L"radeon4")
        p.neural = radeon.back() - L'0';
    const auto o = Obra::Install(p, !radeon.empty(), self, [](const wchar_t* what) { Print(what); }, [] { return fs::path(); });
    Print(o.ok ? o.updated ? L"ACTUALIZADO" : L"INSTALADO" : L"ERROR: " + o.error);
    for (const auto& list : { o.steps, o.warnings, o.notes })
        for (const auto& line : list)
            Print(L"  " + line);
    return o.ok ? 0 : 1;
}

#ifdef EVO_FOTOS
// Pictures of every screen without opening a window, to check how it looks: <this> --fotos <folder> [game...]
static int Photos(int argc, wchar_t** argv)
{
    const fs::path to = argv[2];
    CLSID png {};
    CLSIDFromString(L"{557CF406-1A04-11D3-9A73-0000F81EF32E}", &png);
    const auto shoot = [&](const std::wstring& name, Screen s)
    {
        screen = s;
        Bitmap page((INT) kWide, (INT) kHigh, PixelFormat32bppPARGB);
        {
            Graphics g(&page);
            Draw(g, 1.f);
        }
        page.Save((to / (name + L".png")).c_str(), &png, nullptr);
    };
    {
        Bitmap page(256, 256, PixelFormat32bppARGB);
        {
            Graphics g(&page);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetInterpolationMode(InterpolationModeHighQualityBilinear);
            const Brushes b { g };
            b.Sheet(8, 8, 240, 240, true);
            b.Tape(22, 84, 212, 104, L"593", 104, -4.f);
        }
        page.Save((to / L"icono.png").c_str(), &png, nullptr); // instalador.ico is made from it
    }
    for (const bool es : { true, false })
    {
        Ren::spanish = es;
        const std::wstring end = es ? L"-es" : L"-en";
        leaving.clear();
        if (games.empty())
            Juegos::Find([](const auto& all, bool) { games = all; });
        Typed(L"");
        shoot(L"1-elegir" + end, Screen::Pick);
        Typed(L"re");
        shoot(L"1-elegir-letras" + end, Screen::Pick);
        Typed(L"zelda");
        searched = true;
        shoot(L"1-elegir-nada" + end, Screen::Pick);
        phase = T(L"Copiando los archivos...", L"Copying the files...");
        tick = 2;
        shoot(L"2-espera" + end, Screen::Busy);
        for (int i = 3; i < argc; i++)
        {
            plan = Obra::Look(argv[i], Source());
            shoot(L"3-juego" + std::to_wstring(i - 2) + end, Screen::Found);
        }
        outcome = {};
        outcome.warnings = { T(L"No pude copiar el desinstalador al juego.", L"I couldn't copy the uninstaller to the game.") };
        outcome.notes = { T(L"Tus ajustes se conservaron.", L"Your settings were kept.") };
        outcome.steps = { T(L"En las opciones gráficas del juego enciende DLSS.", L"Turn on DLSS in the game's graphics options."),
                          T(L"Apaga la generación de fotogramas del juego: la hace EVOLUTION-593.", L"Turn off the game's own frame generation: EVOLUTION-593 does it."),
                          T(L"Pulsa Insert para abrir el menú. En la placa Generador eliges el modelo y X2, X3 o X4.", L"Press Insert to open the menu. The Generator plate has the model and X2, X3 or X4.") };
        shoot(L"4-listo" + end, Screen::Done);
        problem = T(L"No se pudo escribir dxgi.dll. Cierra el juego y vuelve a intentarlo.", L"Could not write dxgi.dll. Close the game and try again.");
        shoot(L"5-fallo" + end, Screen::Failed);
        leaving = L"C:\\Juegos\\Mi juego";
        hasReShade = hasData = true;
        shoot(L"6-quitar" + end, Screen::Leave);
        shoot(L"7-quitado" + end, Screen::Left);
    }
    return 0;
}
#endif

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    module = instance;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t name[32768] {};
    GetModuleFileNameW(nullptr, name, 32768);
    self = name;
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    const std::wstring first = argc > 1 ? argv[1] : L"";

    const bool uninstall = Ren::Has(Ren::Lower(self.filename().wstring()), L"desinstalar");
    if (uninstall)
    {
        leaving = self.parent_path();
        hasReShade = Obra::HasReShade(leaving);
        hasData = Obra::HasData(leaving);
        keepData = Obra::HasRecordings(leaving); // made on purpose: not deleted unless asked
        screen = Screen::Leave;
    }
    if (first == L"--revisar")
    {
        for (int i = 2; i < argc; i++)
            Print(Obra::Look(argv[i], Source()));
        return 0;
    }
    if (first == L"--juegos")
    {
        const auto show = [&](const std::vector<Juegos::Game>& all)
        {
            for (const auto& g : all)
                if (Juegos::Matches(g, argc > 2 ? argv[2] : L""))
                    Print(g.name + L" | " + g.store + L" | " + g.folder.wstring());
        };
        if (argc > 3)
        {
            Juegos::List list;
            list.Epic(argv[3]);
            show(list.games);
        }
        else
            Juegos::Find([&](const auto& all, bool done) { done ? show(all) : Print(std::to_wstring(all.size()) + L" en las tiendas"); });
        return 0;
    }
    if (first == L"--sin-ventana")
        return WithoutWindow(argc, argv, uninstall);

    ULONG_PTR token = 0;
    const GdiplusStartupInput input;
    if (GdiplusStartup(&token, &input, nullptr) != Ok || !Load(instance))
        return 1;
#ifdef EVO_FOTOS
    if (first == L"--fotos" && argc > 2)
        return Photos(argc, argv);
#endif

    WNDCLASSEXW kind { sizeof(kind) };
    kind.lpfnWndProc = Handle;
    kind.hInstance = instance;
    kind.hIcon = LoadIconW(instance, L"EVO_ICONO");
    kind.lpszClassName = L"EVOLUTION-593-instalador";
    RegisterClassExW(&kind);

    // As big as the design at this screen's scale, or what fits
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT area {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    const UINT dpi = GetDpiForSystem();
    const float s = min(dpi / 96.f, min((area.right - area.left) * 0.95f / kWide, (area.bottom - area.top) * 0.9f / kHigh));
    RECT r { 0, 0, (LONG) (kWide * s), (LONG) (kHigh * s) };
    AdjustWindowRectExForDpi(&r, style, FALSE, 0, dpi);
    const int w = r.right - r.left, h = r.bottom - r.top;
    window = CreateWindowExW(0, kind.lpszClassName, uninstall ? T(L"Quitar EVOLUTION-593", L"Remove EVOLUTION-593") : T(L"Instalar EVOLUTION-593", L"Install EVOLUTION-593"), style,
                             area.left + (area.right - area.left - w) / 2, area.top + (area.bottom - area.top - h) / 2, w, h, nullptr, nullptr, instance, nullptr);
    if (!window)
        return 1;
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(window, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    DragAcceptFiles(window, TRUE);
    SetTimer(window, 1, 140, nullptr);
    ShowWindow(window, SW_SHOW);
    if (!uninstall)
        SearchGames();
    if (!uninstall && !first.empty())
        LookAt(first);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (worker.joinable())
        worker.join();
    DeleteMyself();
    // The brushes and pictures have to go before GDI+ does
    marker.reset(), bold.reset(), plain.reset(), typed.reset(), fonts.reset(), sheet.reset();
    GdiplusShutdown(token);
    return 0;
}
