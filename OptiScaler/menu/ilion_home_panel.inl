// ILION AL DÍA + ILION TERMINAL: the box of Home that ILION Advisor used (Full: the centre of the header; Compact: the
// second cell of its header). Advisor's suggestion was replaced by PERFILES; its facts are still gathered as before.
// Only this box changes: nothing here touches the game, a profile, the upscaler or FG. Its preferences live in
// %LOCALAPPDATA%\ILION\inicio.json, never in OptiScaler.ini.

#include <shellapi.h>

#include <climits>
#include <cmath>


#include <misc/IlionTerminal.h>

#pragma execution_character_set(push, "utf-8")

namespace IlionShell
{
namespace HomePanel
{
// ---- Preferences --------------------------------------------------------------------------------------------------
struct Prefs
{
    int mode = 0;       // 0 AL DÍA (default), 1 TERMINAL
    bool rotate = true; // AL DÍA: the blocks change every 15 s
    bool animate = true; // TERMINAL: the typewriter start
    int view = 0;       // TERMINAL: 0 GPU, 1 CPU, 2 MEM, 3 SYS
};

static Prefs prefs;
static bool prefsLoaded = false;

// %LOCALAPPDATA%: the same for every game
static std::filesystem::path PrefsPath()
{
    PWSTR base = nullptr;
    std::filesystem::path p;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &base)) && base != nullptr)
        p = Evo::DataRoot(std::filesystem::path(base)) / L"Community" / L"inicio.json";
    if (base != nullptr)
        CoTaskMemFree(base);
    return p;
}

static void LoadPrefs()
{
    prefsLoaded = true;
    std::ifstream f(PrefsPath(), std::ios::binary);
    if (!f)
        return;
    const auto j = nlohmann::json::parse(f, nullptr, false);
    if (!j.is_object())
        return;
    prefs.mode = std::clamp(j.value("modo", 0), 0, 1);
    prefs.rotate = j.value("rotacion", true);
    prefs.animate = j.value("animacion", true);
    prefs.view = std::clamp(j.value("vista", 0), 0, 3);
}

static void SavePrefs()
{
    const nlohmann::json j { { "modo", prefs.mode }, { "rotacion", prefs.rotate }, { "animacion", prefs.animate }, { "vista", prefs.view } };
    const auto path = PrefsPath();
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    // A temporary file and a rename: a cut leaves the previous one whole
    auto tmp = path;
    tmp += L".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f << j.dump(1);
        if (!f.flush())
            return;
    }
    std::filesystem::rename(tmp, path, ec);
}

// ---- Drawing helpers (screen coordinates) ----------------------------------------------------------------------------
static float TextW(ImFont* f, float size, const std::string& s) { return f->CalcTextSizeA(size, FLT_MAX, 0.0f, s.c_str()).x; }

// The text cut to a width, with an ellipsis
static std::string Fit(ImFont* f, float size, const std::string& s, float width)
{
    if (TextW(f, size, s) <= width)
        return s;
    std::string cut = s;
    while (!cut.empty() && TextW(f, size, cut + "…") > width)
    {
        // One whole UTF-8 character at a time: continuation bytes, then the byte that starts it
        unsigned char last = 0;
        do
        {
            last = (unsigned char) cut.back();
            cut.pop_back();
        } while (!cut.empty() && (last & 0xC0) == 0x80);
    }
    return cut + "…";
}

// A small clickable text: true when pressed
static bool Link(const char* id, ImVec2 pos, ImFont* f, float size, const std::string& text, ImU32 colour, ImU32 hover, ImDrawList* dl)
{
    const ImVec2 sz(TextW(f, size, text), size);
    ImGui::SetCursorScreenPos(pos);
    const bool pressed = ImGui::InvisibleButton(id, ImVec2((std::max)(sz.x, 1.0f), sz.y));
    dl->AddText(f, size, pos, ImGui::IsItemHovered() ? hover : colour, text.c_str());
    return pressed;
}

// ---- ILION TERMINAL ----------------------------------------------------------------------------------------------------
static double typeStart = -10.0;
static int typedView = -1;

namespace crt
{
static const ImVec4 Bg(0.010f, 0.022f, 0.013f, 1.0f);
static const ImVec4 Green(0.36f, 1.00f, 0.46f, 1.0f);
static const ImVec4 Dim(0.16f, 0.52f, 0.24f, 1.0f);
static const ImVec4 Amber(1.00f, 0.72f, 0.20f, 1.0f);
static const ImVec4 Red(1.00f, 0.28f, 0.20f, 1.0f);
} // namespace crt

// A reading: its label and its value in one or more coloured parts (VRAM: used in amber, total in green)
struct Cell
{
    std::string label;
    std::vector<std::pair<std::string, ImVec4>> parts;
};

static std::string Num(const IlionTerminal::Reading& r, const char* fmt, double scale = 1.0)
{
    return r.valid ? StrFmt(fmt, r.value * scale) : std::string("N/A");
}

// base: the colour of a normal reading (green; the hotspot is amber); warn / crit: amber / red thresholds
static Cell C1(const char* label, const IlionTerminal::Reading& r, const char* fmt, double scale = 1.0, double warn = 1e9, double crit = 1e9,
               const ImVec4& base = crt::Green)
{
    const ImVec4 colour = !r.valid ? crt::Dim : r.value >= crit ? crt::Red : r.value >= warn ? crt::Amber : base;
    return { label, { { Num(r, fmt, scale), colour } } };
}

// The rows of each view (two cells each), its title and its footer
static void BuildView(int view, const IlionTerminal::Sensors& s, double frameMs, std::string& title, std::vector<std::pair<Cell, Cell>>& rows, std::string& foot)
{
    rows.clear();
    if (view == 0)
    {
        title = "GPU " + (s.gpuName.empty() ? std::string("N/A") : s.gpuName);
        rows.push_back({ C1("TEMP", s.gpuTemp, "%.0f°C", 1.0, 85, 95), C1("LOAD", s.gpuUsage, "%.0f%%") });
        rows.push_back({ C1("HOTSPOT", s.gpuHotspot, "%.0f°C", 1.0, 1e9, 108, crt::Amber), C1("CLOCK", s.gpuClock, "%.0fMHz") });
        rows.push_back({ C1("INTAKE", s.gpuIntake, "%.0f°C"), C1("MEM CLK", s.gpuMemClock, "%.0fMHz") });
        rows.push_back({ C1("PWR CHIP", s.gpuChipPower, "%.0fW"), C1("VOLTAGE", s.gpuVoltage, "%.0fmV") });
        rows.push_back({ C1("PWR BOARD", s.gpuBoardPower, "%.0fW"), C1("FAN", s.fanRpm, "%.0fRPM") });
        // VRAM: the used part in amber, the card's total in green (red when it is almost full)
        Cell vram { "VRAM", {} };
        if (s.vramUsed.valid && s.vramTotal.valid)
        {
            const bool full = s.vramUsed.value >= s.vramTotal.value * 0.95;
            vram.parts = { { StrFmt("%.1f", s.vramUsed.value / 1024.0), full ? crt::Red : crt::Amber }, { "/", crt::Dim },
                           { StrFmt("%.1fG", s.vramTotal.value / 1024.0), crt::Green } };
        }
        else
            vram.parts = { { "N/A", crt::Dim } };
        rows.push_back({ vram, C1("FAN %", s.fanPercent, "%.0f%%") });
        foot = StrFmt("VRAM FREE %s · SRC %s", Num(s.vramFree, "%.1fG", 1.0 / 1024.0).c_str(), s.gpuSource.c_str());
    }
    else if (view == 1)
    {
        title = "CPU " + (s.cpuName.empty() ? std::string("N/A") : s.cpuName);
        rows.push_back({ C1("LOAD", s.cpuUsage, "%.0f%%"), C1("TEMP", s.cpuTemp, "%.0f°C", 1.0, 90, 98) });
        rows.push_back({ C1("CLOCK", s.cpuClock, "%.2fGHz", 0.001), C1("POWER", s.cpuPower, "%.0fW") });
        rows.push_back({ C1("BASE", s.cpuBase, "%.2fGHz", 0.001),
                         { "CORES", { { s.cores > 0 ? StrFmt("%d/%dT", s.cores, s.threads) : std::string("N/A"), s.cores > 0 ? crt::Green : crt::Dim } } } });
        foot = s.cpuTemp.valid ? StrFmt("TEMP/PWR SRC %s · LOAD/CLOCK SRC WINDOWS", s.cpuTemp.source) : "TEMP/PWR: N/A SIN HWINFO (OPCIONAL)";
    }
    else if (view == 2)
    {
        title = "MEMORIA FISICA";
        rows.push_back({ C1("TOTAL", s.ramTotal, "%.1fG", 1.0 / 1024.0), C1("LOAD", s.ramLoad, "%.0f%%", 1.0, 90, 97) });
        rows.push_back({ C1("USED", s.ramUsed, "%.1fG", 1.0 / 1024.0), C1("FREE", s.ramFree, "%.1fG", 1.0 / 1024.0) });
        rows.push_back({ C1("HW RSVD", s.ramReserved, "%.2fG", 1.0 / 1024.0), C1("CACHE", s.cache, "%.1fG", 1.0 / 1024.0) });
        rows.push_back({ C1("COMMIT", s.commitUsed, "%.1fG", 1.0 / 1024.0), C1("LIMIT", s.commitLimit, "%.1fG", 1.0 / 1024.0) });
        foot = "SRC WINDOWS · RSVD = INSTALADA - UTILIZABLE";
    }
    else
    {
        title = "SISTEMA";
        IlionTerminal::Reading fps, ft;
        if (frameMs > 0.0 && std::isfinite(frameMs))
            IlionTerminal::detail::Set(fps, 1000.0 / frameMs, "EVOLUTION-593"), IlionTerminal::detail::Set(ft, frameMs, "EVOLUTION-593");
        rows.push_back({ C1("GAME FPS", fps, "%.0f"), C1("FRAME", ft, "%.1fms") });
        rows.push_back({ { "UPTIME",
                           { { s.uptimeS.valid ? StrFmt("%lldh%02lldm", (long long) s.uptimeS.value / 3600, ((long long) s.uptimeS.value / 60) % 60) : std::string("N/A"),
                               s.uptimeS.valid ? crt::Green : crt::Dim } } },
                         C1("PROCS", s.processes, "%.0f") });
        rows.push_back({ C1("THREADS", s.threadsAll, "%.0f"), C1("HANDLES", s.handles, "%.0f") });
        foot = StrFmt("ADLX:%s NVML:%s PDH:%s HWINFO:%s AB:%s", s.adlx ? "OK" : "--", s.nvml ? "OK" : "--", s.pdh ? "OK" : "--", s.hwinfo ? "OK" : "--",
                      s.afterburner ? "OK" : "--");
    }
}

// A piece of text at a fixed place, for the typewriter (revealed in order, each at its final position)
struct Piece
{
    float x;
    std::string text;
    ImVec4 colour;
};

static void DrawTerminal(ImDrawList* dl, ImVec2 a, ImVec2 b, double frameMs)
{
    auto& mon = IlionTerminal::Monitor::Instance();
    mon.KeepAlive();
    const auto sens = mon.Get();
    const double now = ImGui::GetTime();
    const float s = U(1.0f);
    ImFont* f = IlionTheme::crtFont != nullptr ? IlionTheme::crtFont : fUi;
    const float fs = std::floor(11.5f * s);
    const float lh = std::floor(fs * 1.12f);
    const float cw = TextW(f, fs, "0");

    // View tabs: GPU CPU MEM SYS
    static const char* views[] = { "GPU", "CPU", "MEM", "SYS" };
    float x = a.x;
    for (int i = 0; i < 4; i++)
    {
        const std::string t = i == prefs.view ? StrFmt("[%s]", views[i]) : StrFmt(" %s ", views[i]);
        if (Link(StrFmt("##TermView%d", i).c_str(), ImVec2(x, a.y), f, fs, t, Col(i == prefs.view ? crt::Green : crt::Dim), Col(crt::Green), dl) && i != prefs.view)
        {
            prefs.view = i;
            SavePrefs();
        }
        x += TextW(f, fs, t) + cw;
    }
    const std::string anim = prefs.animate ? "ANIM ON" : "ANIM OFF";
    if (Link("##TermAnim", ImVec2(b.x - TextW(f, fs, anim), a.y), f, fs, anim, Col(crt::Dim), Col(crt::Green), dl))
    {
        prefs.animate = !prefs.animate;
        SavePrefs();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", "Animación de escritura al entrar en TERMINAL (pulsa para activarla o desactivarla)");

    // The typewriter: on entering TERMINAL or changing the view, lines revealed one after another, left to right
    if (typedView != prefs.view)
        typedView = prefs.view, typeStart = now;
    const double t = prefs.animate ? now - typeStart : 1e9;
    const float flicker = t < 0.18 ? 0.55f + 0.45f * (float) std::fabs(std::sin(t * 90.0)) : 1.0f;

    std::string title, foot;
    std::vector<std::pair<Cell, Cell>> rows;
    BuildView(prefs.view, sens, frameMs, title, rows, foot);
    {
        const float tx = x + cw, tw = b.x - TextW(f, fs, anim) - cw - tx;
        if (tw > cw * 6)
            dl->AddText(f, fs, ImVec2(tx, a.y), Col(crt::Dim), Fit(f, fs, title, tw).c_str());
    }

    // Two columns at fixed places: each label at the start of its column, its value ending at the column's right edge
    const float gap = cw * 2.0f;
    const float colW = std::floor((b.x - a.x - gap) * 0.5f);
    const float colX[2] = { a.x, a.x + colW + gap };
    std::vector<std::vector<Piece>> lines;
    for (const auto& r : rows)
    {
        std::vector<Piece> line;
        for (int c = 0; c < 2; c++)
        {
            const Cell& cell = c == 0 ? r.first : r.second;
            float valueW = 0.0f;
            for (const auto& p : cell.parts)
                valueW += TextW(f, fs, p.first);
            const float right = colX[c] + colW;
            // The label never runs into its value: cut if the column is too narrow
            line.push_back({ colX[c], Fit(f, fs, cell.label, (std::max)(cw, colW - valueW - cw)), crt::Dim });
            float vx = right - valueW;
            for (const auto& p : cell.parts)
            {
                line.push_back({ vx, p.first, p.second });
                vx += TextW(f, fs, p.first);
            }
        }
        lines.push_back(line);
    }
    lines.push_back({ { a.x, Fit(f, fs, StrFmt("%s · UPD 1s", foot.c_str()), b.x - a.x), crt::Dim } });

    // Thin rules under the header and above the footer (lines, not text rows)
    const float ruleY = a.y + lh + 1 * s;
    dl->AddLine(ImVec2(a.x, ruleY), ImVec2(b.x, ruleY), Col(crt::Dim, 0.7f), 1.0f);
    float y = ruleY + 2 * s;
    bool cursorDrawn = false;
    for (size_t i = 0; i < lines.size() && y + lh <= b.y + 1; i++, y += lh)
    {
        // Each line starts 0.11 s after the previous one and types 110 characters a second
        const double startAt = i * 0.11;
        if (i + 1 == lines.size())
            dl->AddLine(ImVec2(a.x, y - 1 * s), ImVec2(b.x, y - 1 * s), Col(crt::Dim, 0.5f), 1.0f);
        int budget = t >= 1e8 ? INT_MAX : (int) ((t - startAt) * 110.0);
        if (budget <= 0)
            break;
        float endX = a.x;
        bool writing = false;
        for (const auto& piece : lines[i])
        {
            std::string shown = piece.text;
            if ((int) shown.size() > budget)
                shown = shown.substr(0, (size_t) (std::max)(0, budget)), writing = true;
            budget -= (int) piece.text.size();
            // A light phosphor glow under the letters, then the letters
            dl->AddText(f, fs, ImVec2(piece.x + 0.6f * s, y), Col(piece.colour, 0.22f * flicker), shown.c_str());
            dl->AddText(f, fs, ImVec2(piece.x, y), Col(piece.colour, flicker), shown.c_str());
            endX = piece.x + TextW(f, fs, shown);
            if (writing)
                break;
        }
        // The cursor follows the text being written; at the end it blinks after the last line
        const bool last = i + 1 == lines.size() || y + 2 * lh > b.y + 1;
        if (!cursorDrawn && (writing || (last && fmod(now, 1.0) < 0.5)))
        {
            dl->AddRectFilled(ImVec2(endX + 1 * s, y + 1 * s), ImVec2(endX + cw, y + lh - 1 * s), Col(crt::Green, writing ? 0.85f : 0.55f));
            cursorDrawn = true;
        }
        if (writing)
            break;
    }
}

// ---- The box -----------------------------------------------------------------------------------------------------------
// a, b: the box in screen coordinates. frameMs: ILION's frame time of the game (SYS view)
static void Draw(ImDrawList* dl, ImVec2 a, ImVec2 b, double frameMs)
{
    if (!prefsLoaded)
        LoadPrefs();
    const float s = U(1.0f);
    const bool terminal = true; // EVOLUTION-593: the news feed is gone; the box always shows the system terminal
    ImGui::PushID("##IlionHomePanel");

    // A screen set into the console (as Advisor's): matte surface, thin frame, 1 px bevel; the terminal is a CRT
    const float r = 4.0f * s;
    dl->AddRectFilled(a, b, terminal ? Col(crt::Bg) : Col(Mix(pal::Bg, ImVec4(0, 0, 0, 1), 0.25f)), r);
    dl->AddRect(a, b, Col(terminal ? crt::Dim : pal::Line, terminal ? 0.7f : 1.0f), r, 0, 1.f);
    dl->AddLine(ImVec2(a.x + r, a.y + 1), ImVec2(b.x - r, a.y + 1), Col(ImVec4(0, 0, 0, 0.55f)), 1.f);
    if (terminal)
        for (float sy = a.y + 2; sy < b.y - 1; sy += 3.0f * s) // faint scan lines
            dl->AddLine(ImVec2(a.x + 2, sy), ImVec2(b.x - 2, sy), Col(ImVec4(0, 0, 0, 1), 0.18f), 1.0f);

    const ImVec2 in0(a.x + 10 * s, a.y + 6 * s), in1(b.x - 10 * s, b.y - 6 * s);
    dl->PushClipRect(a, b, true);

    // Top line: the name of the box
    const float hs = std::floor(12.f * s);
    dl->AddText(IlionTheme::crtFont != nullptr ? IlionTheme::crtFont : fUi, hs, in0, Col(crt::Green), "EVOLUTION-593 // SYSTEM TERMINAL");
    dl->AddLine(ImVec2(in0.x, in0.y + hs + 4 * s), ImVec2(in1.x, in0.y + hs + 4 * s), Col(crt::Dim, 0.6f), 1.0f);

    const ImVec2 c0(in0.x, in0.y + hs + 8 * s);
    DrawTerminal(dl, c0, in1, frameMs);

    dl->PopClipRect();
    ImGui::PopID();
}
} // namespace HomePanel
} // namespace IlionShell

#pragma execution_character_set(pop)
