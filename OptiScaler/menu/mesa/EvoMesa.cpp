#include "pch.h"
#include "EvoMesa.h"
#include "MesaPiezas.h"

#include <Config.h>
#include <State.h>
#include <dlssnr/amd/EvoNrAmd.h>
#include <dlssnr/nvidia/NrNvidiaBridge.h>
#include <framegen/evoswapchain/EvoSwapchain.h>
#include <fsr4/FSR4Models.h>
#include <menu/EvoPanel.h>
#include <misc/IdentifyGpu.h>
#include <misc/renegado/ReShadeZip.h>
#include <misc/renegado/SafeStart.h>
#include <misc/renegado/Solutions.h>
#include <shaders/evo_fg/EvoFg_Dx12.h>
#include <shaders/evo_smooth/EvoSmooth_Dx11.h>
#include <upscalers/IFeature.h>

#include <imgui/imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <proxies/FfxApi_Proxy.h>
#include <resource.h>
#include <string>

// Everything is placed in the units of the approved design (desarrollo/diseno/mesa.html): 1920 wide, whatever the screen
namespace EvoMesa
{
namespace
{
constexpr float kWidth = 1920.f, kHeight = 452.f, kBar = 40.f;

// ---- letters and picture ----
struct Letters
{
    ImFont* font = nullptr;
    float em = 1.2f; // ImGui measures a font from its highest to its lowest point, the design by its em
};
Letters bold, plain, typed, marker;
ImTextureData* picture = nullptr;
ImGuiContext* madeFor = nullptr;

struct Bytes
{
    const uint8_t* data = nullptr;
    size_t size = 0;
};

Bytes Resource(const wchar_t* name)
{
    const HRSRC found = FindResourceW(dllModule, name, RT_RCDATA);
    const HGLOBAL loaded = found != nullptr ? LoadResource(dllModule, found) : nullptr;
    if (loaded == nullptr)
        return {};
    return { (const uint8_t*) LockResource(loaded), SizeofResource(dllModule, found) };
}

float EmOf(Bytes font)
{
    const auto word = [&](size_t at) { return at + 2 <= font.size ? font.data[at] << 8 | font.data[at + 1] : 0; };
    const auto table = [&](const char* tag) -> size_t
    {
        for (int i = 0; i < word(4); i++)
        {
            const size_t at = 12 + i * 16;
            if (at + 16 <= font.size && memcmp(font.data + at, tag, 4) == 0)
                return (size_t) word(at + 8) << 16 | word(at + 10);
        }
        return 0;
    };
    const size_t head = table("head"), hhea = table("hhea");
    const float units = head != 0 ? (float) word(head + 18) : 0.f;
    return units > 0.f && hhea != 0 ? ((int16_t) word(hhea + 4) - (int16_t) word(hhea + 6)) / units : 1.2f;
}

Letters FromWindows(const wchar_t* file, const Letters& otherwise)
{
    wchar_t windows[MAX_PATH] {};
    GetWindowsDirectoryW(windows, MAX_PATH);
    std::ifstream in(std::filesystem::path(windows) / L"Fonts" / file, std::ios::binary);
    const std::string all { std::istreambuf_iterator<char>(in), {} };
    if (all.size() < 1000)
        return otherwise;

    void* copy = IM_ALLOC(all.size()); // the atlas frees it
    memcpy(copy, all.data(), all.size());
    Letters made;
    made.em = EmOf({ (const uint8_t*) copy, all.size() });
    made.font = ImGui::GetIO().Fonts->AddFontFromMemoryTTF(copy, (int) all.size(), 16.f);
    return made.font != nullptr ? made : otherwise;
}

// ---- drawing ----
Frame now;
ImDrawList* d = nullptr;
ImVec2 origin;
float S = 1.f;
float fade = 1.f; // of all that is drawn
bool dirty = false;

ImVec2 P(float x, float y) { return { origin.x + x * S, origin.y + y * S }; }

ImU32 C(uint32_t rgb, float alpha = 1.f)
{
    ImVec4 colour { (rgb >> 16 & 255) / 255.f, (rgb >> 8 & 255) / 255.f, (rgb & 255) / 255.f, alpha * fade };
    return ImGui::ColorConvertFloat4ToU32(now.tone != nullptr ? now.tone(colour) : colour);
}

struct Turn // around a point, for what is stuck on a bit crooked
{
    float x = 0, y = 0, sine = 0, cosine = 1;
    ImVec2 operator()(float px, float py) const { return P(x + px * cosine - py * sine, y + px * sine + py * cosine); }
};
Turn At(float x, float y, float degrees = 0.f)
{
    const float a = degrees * IM_PI / 180.f;
    return { x, y, std::sin(a), std::cos(a) };
}

// A part of a piece, in pixels of the picture, on a rectangle in units
void Part(const Piece& p, float u0, float v0, float u1, float v1, const Turn& at, float x0, float y0, float x1, float y1, float alpha = 1.f)
{
    if (picture == nullptr)
        return;
    const float w = 1.f / picture->Width, h = 1.f / picture->Height;
    u0 = (p.x + u0) * w, u1 = (p.x + u1) * w, v0 = (p.y + v0) * h, v1 = (p.y + v1) * h;
    d->AddImageQuad(picture->GetTexRef(), at(x0, y0), at(x1, y0), at(x1, y1), at(x0, y1), { u0, v0 }, { u1, v0 }, { u1, v1 }, { u0, v1 },
                    C(0xFFFFFF, alpha));
}

void Put(const Piece& p, float x, float y, float scale = 1.f, float degrees = 0.f, float alpha = 1.f)
{
    Part(p, 0, 0, p.w, p.h, At(x, y, degrees), -p.ax * scale, -p.ay * scale, (p.w / p.k - p.ax) * scale, (p.h / p.k - p.ay) * scale, alpha);
}

// Stretched to another size; the border, in units, keeps its own
void Stretch(const Piece& p, const Turn& at, float w, float h, float border, float alpha = 1.f)
{
    const float ownW = p.w / p.k - 2 * p.ax, ownH = p.h / p.k - 2 * p.ay;
    const float u[4] = { 0, (p.ax + border) * p.k, (p.ax + ownW - border) * p.k, p.w }, v[4] = { 0, (p.ay + border) * p.k, (p.ay + ownH - border) * p.k, p.h };
    const float x[4] = { -p.ax, border, w - border, w + p.ax }, y[4] = { -p.ay, border, h - border, h + p.ay };
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 3; i++)
            Part(p, u[i], v[j], u[i + 1], v[j + 1], at, x[i], y[j], x[i + 1], y[j + 1], alpha);
}

float WidthOf(const Letters& l, float size, const char* text)
{
    return l.font == nullptr ? 0.f : l.font->CalcTextSizeA(size * l.em * S, FLT_MAX, 0.f, text).x / S;
}

// y is the line the letters stand on; align 0 left, 0.5 centre, 1 right; made smaller to fit in room
void Write(const Letters& l, float size, float x, float y, const char* text, uint32_t colour, float align = 0.f, float room = 0.f, const Turn* turn = nullptr)
{
    if (l.font == nullptr)
        return;
    float width = WidthOf(l, size, text);
    if (room > 0.f && width > room)
    {
        size *= room / width;
        width = room;
    }
    const float pixels = size * l.em * S;
    const float above = l.font->GetFontBaked(pixels)->Ascent;
    const ImVec2 at = P(x - width * align, y);
    const int first = d->VtxBuffer.Size;
    d->AddText(l.font, pixels, { at.x, at.y - above }, C(colour), text);
    if (turn != nullptr)
        for (int i = first; i < d->VtxBuffer.Size; i++)
        {
            auto& p = d->VtxBuffer[i].pos;
            p = (*turn)((p.x - origin.x) / S, (p.y - origin.y) / S);
        }
}

constexpr uint32_t kCream = 0xD9D6C8, kDim = 0xA9A89D, kBright = 0xEEF6F8, kInk = 0x22211C, kAmber = 0xFFC24A, kGreen = 0x86E07A;

void Say(float x, float y, const char* text, uint32_t colour = kCream, float align = 0.f, float room = 0.f, float size = 16.f)
{
    Write(colour == kDim ? plain : bold, size, x, y, text, colour, align, room);
}

// Hand written on a strip of tape
void Tape(float x, float y, float w, float h, const char* text, float size, float degrees, int which = 0)
{
    static const Piece* const strips[] = { &Pieces::Tape0, &Pieces::Tape1, &Pieces::Tape2 };
    const Piece& p = *strips[which % 3];
    const Turn at = At(x, y, degrees);
    // Its height is squeezed whole, so the torn ends are always there; its middle is what gets longer
    const float end = 14.f, y0 = -p.ay * h / 48.f, y1 = (p.h / p.k - p.ay) * h / 48.f;
    const float u[4] = { 0, (p.ax + end) * p.k, p.w - (p.ax + end) * p.k, p.w }, at_x[4] = { -p.ax, end, w - end, w + p.ax };
    for (int i = 0; i < 3; i++)
        Part(p, u[i], 0, u[i + 1], p.h, at, at_x[i], y0, at_x[i + 1], y1);
    Write(marker, size, w / 2, h / 2 + size * 0.36f, text, kInk, 0.5f, w - 26.f, &at);
}

// Typed on a small strip of paper. Returns its width
float Label(float x, float y, const char* text, float w = 0.f, bool centred = false)
{
    const float need = WidthOf(typed, 16.f, text) + 18.f;
    if (w <= 0.f)
        w = need;
    if (centred)
        x -= w / 2;
    Stretch(Pieces::Paper, At(x, y), w, 25.f, 3.f);
    Write(typed, 16.f, x + w / 2, y + 18.f, text, 0x26251F, 0.5f, w - 8.f);
    return w;
}

void Screws(float x, float y, float w, float h, float inside, float r)
{
    const float places[4][2] = { { inside, inside }, { w - inside, inside }, { inside, h - inside }, { w - inside, h - inside } };
    for (int i = 0; i < 4; i++)
        Put(Pieces::Screw, x + places[i][0], y + places[i][1], r / 9.f, (float) ((int) (x * 7 + i * 53) % 90));
}

void Shade(float x, float y, float w, float h, ImU32 above, ImU32 below) { d->AddRectFilledMultiColor(P(x, y), P(x + w, y + h), above, above, below, below); }

void Sheet(float x, float y, float w, float h, bool khaki = false, float screw = 7.f, float inside = 14.f)
{
    const Piece& p = khaki ? Pieces::Caqui : Pieces::Acero;
    // Each one is cut from another place of the sheet
    const float uw = std::min(w, p.w), uh = std::min(h, p.h), u = khaki ? 0.f : std::fmod(x * 0.61f + y, p.w - uw + 1.f), v = khaki ? 0.f : std::fmod(x * 0.37f, p.h - uh + 1.f);
    Part(p, u, v, u + uw, v + uh, At(x, y), 0, 0, w, h);
    Shade(x, y, w, h * 0.3f, C(0xFFFFFF, 0.1f), C(0xFFFFFF, 0.f));
    Shade(x, y + h * 0.3f, w, h * 0.7f, C(0, 0.f), C(0, 0.42f));
    d->AddLine(P(x + 1.5f, y + h - 3), P(x + 1.5f, y + 1.5f), C(0xFFFFFF, 0.28f), 2 * S);
    d->AddLine(P(x + 1.5f, y + 1.5f), P(x + w - 2, y + 1.5f), C(0xFFFFFF, 0.28f), 2 * S);
    d->AddLine(P(x + 2, y + h - 1.5f), P(x + w - 1.5f, y + h - 1.5f), C(0, 0.65f), 3 * S);
    d->AddLine(P(x + w - 1.5f, y + h - 1.5f), P(x + w - 1.5f, y + 2), C(0, 0.65f), 3 * S);
    Screws(x, y, w, h, inside, screw);
}

void Jewel(float x, float y, bool on, float r = 15.f) { Put(on ? Pieces::JewelOn : Pieces::JewelOff, x, y, r / 15.f); }

// ---- what can be touched ----
bool Touch(const char* id, float x, float y, float w, float h, const char* tip = nullptr)
{
    ImGui::SetCursorScreenPos(P(x, y));
    const bool pressed = ImGui::InvisibleButton(id, { w * S, h * S });
    if (ImGui::IsItemHovered())
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (tip != nullptr)
        Tip(tip);
    if (pressed)
        dirty = true;
    return pressed;
}

bool Button(const char* id, float x, float y, float w, const char* text, bool on = false, bool dead = false, const char* tip = nullptr)
{
    const bool pressed = Touch(id, x, y, w, 42, tip) && !dead;
    const bool over = ImGui::IsItemHovered() && !dead && !on;
    Stretch(on ? Pieces::ButtonOn : dead ? Pieces::ButtonDead : Pieces::Button, At(x, y), w, 42, 8);
    if (over)
        d->AddRectFilled(P(x, y), P(x + w, y + 42), C(0xFFFFFF, 0.08f), 3 * S);
    Write(bold, 17.f, x + w / 2, y + 27, text, on ? 0x052531 : dead ? 0x85878A : 0xECE9DC, 0.5f, w - 12);
    return pressed;
}

bool Switch(const char* id, float x, float y, bool on, const char* tip = nullptr)
{
    const bool pressed = Touch(id, x - 24, y - 34, 48, 64, tip);
    Put(on ? Pieces::SwitchOn : Pieces::SwitchOff, x, y);
    return pressed;
}

// -1 and 1: its arrows, 2: its middle
int Selector(const char* id, float x, float y, float w, const char* text, const char* tip = nullptr)
{
    ImGui::PushID(id);
    int chosen = 0;
    if (Touch("menos", x, y, 34, 38))
        chosen = -1;
    if (Touch("medio", x + 36, y, w - 72, 38, tip))
        chosen = 2;
    if (Touch("mas", x + w - 34, y, 34, 38))
        chosen = 1;
    ImGui::PopID();
    d->AddRectFilled(P(x - 2, y - 2), P(x + w + 2, y + 40), C(0), 6 * S);
    d->AddRectFilled(P(x, y), P(x + w, y + 38), C(0x0D0F10), 5 * S);
    d->AddRect(P(x, y), P(x + w, y + 38), C(0x8B8D8C), 5 * S, 0, S);
    d->AddLine(P(x + 34, y), P(x + 34, y + 38), C(0x8B8D8C), S);
    d->AddLine(P(x + w - 34, y), P(x + w - 34, y + 38), C(0x8B8D8C), S);
    const ImVec2 left[] = { P(x + 21, y + 11), P(x + 13, y + 19), P(x + 21, y + 27) }, right[] = { P(x + w - 21, y + 11), P(x + w - 13, y + 19), P(x + w - 21, y + 27) };
    d->AddPolyline(left, 3, C(0xEEEEEE), 0, 2.5f * S);
    d->AddPolyline(right, 3, C(0xEEEEEE), 0, 2.5f * S);
    Write(bold, 18.f, x + w / 2, y + 25, text, kBright, 0.5f, w - 84);
    return chosen;
}

// value goes from 0 to 1. Dragged up or right, or with the wheel; a double click brings the factory's back
bool Turned(const char* id, float x, float y, float r, float& value, float factory, const char* tip)
{
    ImGui::SetCursorScreenPos(P(x - r, y - r));
    ImGui::InvisibleButton(id, { 2 * r * S, 2 * r * S });
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    const float before = value;
    if (ImGui::IsItemHovered())
    {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        value += ImGui::GetIO().MouseWheel * 0.025f;
        if (ImGui::IsMouseDoubleClicked(0))
            value = factory;
    }
    else if (tip != nullptr && !ImGui::IsItemActive())
        tip = nullptr;
    if (ImGui::IsItemActive() && !ImGui::IsMouseDoubleClicked(0))
    {
        const auto moved = ImGui::GetIO().MouseDelta;
        value += (moved.x - moved.y) / (260.f * S);
    }
    if (tip != nullptr && !ImGui::IsItemActive())
        Tip(tip);
    value = std::clamp(value, 0.f, 1.f);
    if (value == before)
        return false;
    return dirty = true;
}

void KnobPicture(float x, float y, float r, float degrees)
{
    Put(Pieces::Knob, x, y, r / 52.f);
    const float a = degrees * IM_PI / 180.f;
    d->AddCircleFilled(P(x + std::sin(a) * r * 0.8f, y - std::cos(a) * r * 0.8f), std::max(3.f, r * 0.085f) * S, C(0xFFFFFF));
}

void Lights(float x, float y, float r, float value, bool on)
{
    d->AddCircleFilled(P(x, y), (r + 22) * S, C(0x101113), 64);
    d->AddCircle(P(x, y), (r + 22) * S, C(0), 64, 2 * S);
    for (int i = 0; i < 16; i++)
    {
        const float degrees = -135.f + i * 18.f, a = degrees * IM_PI / 180.f, reachOut = r + 11.5f;
        Put(on && i / 15.f <= value + 0.001f ? Pieces::LedOn : Pieces::LedOff, x + std::sin(a) * reachOut, y - std::cos(a) * reachOut, 1.f, degrees);
    }
}

// ---- the drawer over the desk ----
enum class Drawer
{
    None,
    Neural,
    NeuralAll,
    Presets,
    Effects,
    Effect,
    Settings,
};
Drawer drawer = Drawer::None;
std::string effect; // whose settings are open
bool classic = false;

void Open(Drawer which) { drawer = drawer == which ? Drawer::None : which; }

bool RunsOurs() { return RenSolutions::Running() == RenSolutions::Generator::Evo; }

// ---- the plates ----
void GeneratorPlate(Config* config)
{
    const float x = 8;
    const bool ours = RunsOurs(), blocked = RenSafeStart::Blocked();
    const bool chosen = RenSolutions::Chosen() == RenSolutions::Generator::Evo;
    const bool on = ours && !blocked && config->FGEnabled.value_or_default();
    bool network = config->FGEvoNetwork.value_or_default();
    const int multiplier = std::clamp(config->FGEvoMultiplier.value_or_default(), 2, 4), target = std::max(config->FGEvoTarget.value_or_default(), 0);

    Tape(x + 34, 56, 206, 48, L("Generador", "Generator"), 31, -1.5f);
    Jewel(x + 276, 84, on);
    if (Switch("gen", x + 326, 88, ours ? on : chosen, L("Crea fotogramas nuevos entre los del juego", "Makes new frames between the game's own")))
    {
        if (ours)
            config->FGEnabled = !config->FGEnabled.value_or_default();
        else
            RenSolutions::Choose(chosen ? RenSolutions::Generator::Game : RenSolutions::Generator::Evo);
    }

    Label(x + 20, 122, L("MODELO", "MODEL"));
    if (Button("a", x + 110, 114, 60, "A", !network, false, L("Rápido. Sirve en todas las gráficas", "Fast. Works on every card")))
        config->FGEvoNetwork = network = false;
    if (Button("b", x + 180, 114, 172, L("B  red neuronal", "B  neural"), network, false, L("Más calidad en movimiento, pide más gráfica. Solo X2", "Better in motion, asks more of the card. X2 only")))
    {
        config->FGEvoNetwork = network = true;
        if (multiplier != 2)
        {
            config->FGEvoMultiplier = 2;
            config->SaveEvoMultiplier();
        }
    }

    Label(x + 20, 188, L("MULTIPLICA", "MULTIPLY"));
    const char* const names[] = { "X2", "X3", "X4" };
    for (int times = 2; times <= 4; times++)
        if (Button(names[times - 2], x + 146 + (times - 2) * 72.f, 180, 62, names[times - 2], multiplier == times && target == 0, network && times > 2) && multiplier != times)
        {
            config->FGEvoMultiplier = times;
            config->SaveEvoMultiplier();
        }

    // One line for what has to be known now, the most urgent first
    const int ready = EvoSwapchain::MultiplierReady.load(), state = EvoFg_Dx12::NetworkState.load();
    const char* warning = nullptr;
    if (blocked)
        warning = L("Apagado: el juego se cerró mal la última vez", "Off: the game ended badly last time");
    else if (RenSolutions::Chosen() != RenSolutions::Running() || (ours && (multiplier > ready || (target > 0 && ready <= 2))))
        warning = L("Reinicia el juego para aplicarlo", "Restart the game to apply it");
    else if (!ours)
        warning = L("Fotogramas del propio juego", "The game's own frame generation");
    else if (on && network && state == 2)
        warning = L("Esta gráfica no puede con B: sigue el A", "This card can't run B: A goes on");
    else if (on && network && state != 1)
        warning = L("B espera: necesita X2 y la profundidad del juego", "B waits: it needs X2 and the game's depth");
    if (warning != nullptr)
        Say(x + 20, 248, warning, kAmber, 0.f, 334, 15);
    else if (const double ms = EvoFg_Dx12::GpuMs.load(); on && ms > 0.0)
        Say(x + 146, 246, std::format("{:.1f} ms {}", ms, L("por fotograma", "per frame")).c_str(), kDim, 0.f, 206);
    else
        Say(x + 146, 246, L("X3 y X4: con el modelo A", "X3 and X4: with model A"), kDim, 0.f, 206);

    Label(x + 20, 272, L("GENERAR SOLO HASTA", "GENERATE ONLY UP TO"));
    static const int rates[] = { 0, 60, 72, 75, 90, 100, 120, 144, 165, 180, 200, 240 };
    const auto text = target > 0 ? std::format("{} FPS", target) : std::string(L("Apagado", "Off"));
    const int step = Selector("hasta", x + 20, 306, 332, text.c_str(), L("Crea solo los fotogramas que faltan para llegar a esa cifra", "Makes only the frames missing to reach that number"));
    int at = 0;
    for (int i = 0; i < IM_ARRAYSIZE(rates); i++)
        if (rates[i] <= target)
            at = i;
    int next = -1;
    if (step == 1 || step == -1)
        next = rates[(at + step + IM_ARRAYSIZE(rates)) % IM_ARRAYSIZE(rates)];
    else if (step == 2)
        ImGui::OpenPopup("cifras");
    if (ImGui::BeginPopup("cifras"))
    {
        for (int fps : rates)
            if (ImGui::Selectable(fps > 0 ? std::to_string(fps).c_str() : L("Apagado", "Off"), fps == target))
                next = fps;
        ImGui::EndPopup();
    }
    if (next >= 0 && next != target)
    {
        config->FGEvoTarget = next;
        config->SaveEvoTarget();
    }

    const bool guard = config->FGEvoGuard.value_or_default();
    if (Switch("agujeros", x + 50, 398, guard, L("Evita que se vea el fondo a través de quien se mueve", "Keeps the background from showing through who moves")))
        config->FGEvoGuard = !guard;
    Say(x + 82, 398, L("Menos agujeros", "Fewer holes"));
    Say(x + 82, 418, L("en personajes", "in characters"), kDim);
}

int FamilyOf(Upscaler upscaler)
{
    switch (upscaler)
    {
    case Upscaler::DLSS:
    case Upscaler::DLSS_on12:
    case Upscaler::DLSSD:
        return 0;
    case Upscaler::XeSS:
    case Upscaler::XeSS_on12:
        return 2;
    default:
        return 1;
    }
}

// Which FSR runs in truth, on a strip of paper: "FSR 4.1.1 · INT8". Pressed, it lets choose FSR 4's model where there are several
void FsrStrip(Config* config, IFeature* feature, float x, float y)
{
    auto& state = State::Instance();
    const auto kind = feature->GetUpscalerType();
    const auto version = feature->Version();
    std::string text = std::format("FSR {}.{}.{}", version.major, version.minor, version.patch);
    std::vector<FSR4Model> models;
    const char* tip = nullptr;

    if ((kind == Upscaler::FFX || kind == Upscaler::FFX_on12) && version.major >= 4 && feature->CustomName().empty())
    {
        const bool vulkan = kind == Upscaler::FFX && state.api == Vulkan;
        const auto& ids = vulkan ? state.ffxUpscalerVersionsVk.ids : state.ffxUpscalerVersionsDx12.ids;
        const int index = config->FfxUpscalerIndex.value_or_default();
        const uint64_t id = index >= 0 && index < (int) ids.size() ? ids[index] : 0;
        const HMODULE module = vulkan ? FfxApiProxy::UpscalerModuleVk(id) : FfxApiProxy::UpscalerModule(id);
        models = FSR4Models::SelectableModels(module);
        // Only those for this card: another one's can freeze the game. OptiScaler's own window has them all
        const auto support = IdentifyGpu::getPrimaryGpu().fsr4Support;
        std::erase_if(models, [support](FSR4Model model)
                      { return (model == FSR4Model::INT8 && support != FSR4Support::INT8 && support != FSR4Support::FP8) || (model == FSR4Model::INT8_2 && support != FSR4Support::INT8_2); });
        if (models.size() < 2)
            models.clear();
        if (const auto active = FSR4Models::ActiveModel(module))
        {
            const char* const brief[] = { "FP8", "INT8", "INT8 RX 6000", "INT8 LITE" };
            text += std::string(" · ") + brief[std::clamp((int) *active, 0, 3)];
        }
        else // AMD's library may be running its FSR 3 instead, without saying it
        {
            text += L(" · SIN CONFIRMAR", " · NOT CONFIRMED");
            tip = L("No se sabe qué modelo usa: puede estar funcionando FSR 3", "The model in use is unknown: FSR 3 may be running instead");
        }
        if (tip == nullptr && !models.empty())
            tip = L("Elige el modelo de FSR 4", "Choose FSR 4's model");
    }

    const bool several = !models.empty();
    const float letters = std::min(WidthOf(typed, 16.f, text.c_str()), 200.f), w = letters + (several ? 38.f : 18.f);
    x -= w / 2;
    if (tip != nullptr && Touch("fsr", x, y, w, 25, tip) && several)
        ImGui::OpenPopup("modelos");
    Stretch(Pieces::Paper, At(x, y), w, 25.f, 3.f);
    Write(typed, 16.f, x + 9, y + 18, text.c_str(), 0x26251F, 0.f, letters);
    if (several)
        d->AddTriangleFilled(P(x + w - 21, y + 10), P(x + w - 9, y + 10), P(x + w - 15, y + 17), C(0x26251F));

    if (ImGui::BeginPopup("modelos"))
    {
        const auto chosen = config->Fsr4Model.has_value() ? std::optional<FSR4Model>(config->Fsr4Model.value()) : std::nullopt;
        auto next = chosen;
        if (ImGui::Selectable(L("Automático: el de tu gráfica", "Automatic: the one for your card"), !chosen.has_value()))
            next.reset();
        const char* const names[] = { L("FP8, para RX 9000", "FP8, for RX 9000"), L("INT8, para RX 7000", "INT8, for RX 7000"), L("INT8, para RX 6000", "INT8, for RX 6000"),
                                      L("INT8 Lite, el más ligero", "INT8 Lite, the lightest") };
        for (const auto model : models)
            if (ImGui::Selectable(names[std::clamp((int) model, 0, 3)], chosen == model))
                next = model;
        if (next != chosen)
        {
            if (next.has_value())
                config->Fsr4Model = *next;
            else
                config->Fsr4Model.reset();
            dirty = true;
            state.newBackend = kind;
            for (auto& [id, changed] : state.changeBackend)
                changed = true;
        }
        ImGui::EndPopup();
    }
}

void ScalerPlate(Config* config)
{
    const float x = 386;
    auto& state = State::Instance();
    IFeature* const feature = now.feature != nullptr && !now.feature->IsFrozen() ? now.feature : nullptr;
    const bool rebuilding = feature != nullptr && feature->GetUpscalerType() == Upscaler::DLSSD;
    const int family = feature != nullptr ? FamilyOf(feature->GetUpscalerType()) : -1;

    Tape(x + 26, 56, 160, 48, L("Escalado", "Upscaling"), 29, 1.f, 1);
    Jewel(x + 212, 84, feature != nullptr, 12);
    bool own = config->UpscaleRatioOverrideEnabled.value_or_default();
    if (Switch("calidad", x + 250, 88, own, L("Arriba: la calidad la decide esta rueda. Abajo: la decide el juego", "Up: this knob sets the quality. Down: the game does")))
    {
        config->UpscaleRatioOverrideEnabled = own = !own;
        if (own)
            config->QualityRatioOverrideEnabled = false;
    }

    // FSR 2, where some games start: pressing FSR brings the new one
    const bool old = family == 1 && feature->GetUpscalerType() != Upscaler::FFX && feature->GetUpscalerType() != Upscaler::FFX_on12;
    const char* const names[] = { "DLSS", "FSR", "XeSS" };
    for (int i = 0; i < 3; i++)
    {
        const bool can = feature != nullptr && !rebuilding && (i != 0 || now.dlss);
        if (Button(names[i], x + 18 + i * 87.f, 116, 80, names[i], i == family, !can && i != family,
                   i == 0 && !now.dlss ? L("DLSS pide una gráfica NVIDIA RTX", "DLSS needs an NVIDIA RTX card")
                   : i == 1 && old      ? L("Púlsalo para pasar al FSR más nuevo", "Press it to change to the newest FSR")
                                        : nullptr) &&
            (i != family || old) && can)
        {
            const Upscaler made[3][3] = { { Upscaler::DLSS, Upscaler::FFX_on12, now.intel ? Upscaler::XeSS : Upscaler::XeSS_on12 },
                                          { Upscaler::DLSS, Upscaler::FFX, Upscaler::XeSS },
                                          { Upscaler::DLSS, Upscaler::FFX, Upscaler::XeSS } };
            state.newBackend = made[state.api == DX11 ? 0 : state.api == DX12 ? 1 : 2][i];
            if (i == 2)
            {
                config->DisableReactiveMask.reset();
                config->DlssReactiveMaskBias.reset();
            }
            for (auto& [id, changed] : state.changeBackend)
                changed = true;
        }
    }

    if (family == 1)
        FsrStrip(config, feature, x + 145, 164);

    struct Step
    {
        const char *spanish, *english;
        float ratio, degrees, x, y;
    };
    static const Step steps[] = { { "Rendimiento", "Performance", 2.f, -125, 60, 372 }, { "Equilibrado", "Balanced", 1.7f, -45, 65, 208 },
                                  { "Calidad", "Quality", 1.5f, 45, 217, 208 }, { "Nativo", "Native", 1.f, 125, 237, 372 } };
    const float actual = feature != nullptr && feature->RenderWidth() > 0 ? (float) feature->TargetWidth() / feature->RenderWidth() : 0.f;
    const float ratio = own ? config->UpscaleRatioOverrideValue.value_or_default() : actual;
    int nearest = -1;
    for (int i = 0; i < 4; i++)
        if (ratio > 0.f && (nearest < 0 || std::fabs(steps[i].ratio - ratio) < std::fabs(steps[nearest].ratio - ratio)))
            nearest = i;

    const auto choose = [&](int i)
    {
        config->UpscaleRatioOverrideEnabled = own = true;
        config->QualityRatioOverrideEnabled = false;
        config->UpscaleRatioOverrideValue = steps[i].ratio;
        dirty = true;
    };
    Put(Pieces::Plate74, x + 145, 284);
    static float turned = 0.f;
    float moved = 0.5f;
    if (Turned("rueda", x + 145, 284, 52, moved, 0.5f, L("Gira la rueda o pulsa un nombre", "Turn the knob or press a name")))
        turned += moved - 0.5f;
    if (std::fabs(turned) > 0.024f)
    {
        choose(std::clamp((nearest < 0 ? 2 : nearest) + (turned > 0 ? 1 : -1), 0, 3));
        turned = ImGui::IsMouseDown(0) ? -std::copysign(0.12f, turned) : 0.f; // a hand's width to the next one
    }
    else if (!ImGui::IsMouseDown(0))
        turned = 0.f;
    KnobPicture(x + 145, 284, 52, nearest < 0 ? -125.f : steps[nearest].degrees);
    for (int i = 0; i < 4; i++)
    {
        const char* const name = L(steps[i].spanish, steps[i].english);
        if (Touch(steps[i].english, x + steps[i].x - 48, steps[i].y - 18, 96, 26))
            choose(i);
        const bool lit = i == nearest;
        Write(lit ? bold : plain, lit ? 18.f : 16.f, x + steps[i].x, steps[i].y, name, lit ? kBright : kDim, 0.5f, 100);
    }

    if (feature == nullptr)
        Label(x + 145, 396, L("SIN ESCALADOR", "NO UPSCALER"), 0, true);
    else
    {
        Label(x + 145, 392, std::format("{}×{} {} {}×{}", feature->RenderWidth(), feature->RenderHeight(), L("A", "TO"), feature->TargetWidth(), feature->TargetHeight()).c_str(), 226, true);
        if (own && std::fabs(actual - ratio) > 0.08f)
            Say(x + 145, 435, L("Se aplica al cambiar la calidad en el juego", "Applied when the game's quality changes"), kAmber, 0.5f, 226, 13);
    }
}

// The lower half of the fader is 0 to 100 %, where the fine work is
float ToFader(float strength) { return strength <= 1.f ? strength * 0.6f : 0.6f + (strength - 1.f) * 0.2f; }
float FromFader(float value) { return value <= 0.6f ? value / 0.6f : 1.f + (value - 0.6f) / 0.2f; }

void SmootherPlate(Config* config)
{
    const float x = 682, top = 180, h = 196;
    const bool on = config->EvoSmoothEnabled.value_or_default(), wrong = on && *EvoSmooth::state != 0;
    Tape(x + 26, 56, 174, 46, L("Suavizador", "Smoother"), 27, -2.f, 2);
    Jewel(x + 64, 130, on && !wrong, 13);
    if (Switch("suave", x + 150, 132, on, L("Limpia la imagen, suaviza los bordes y da nitidez", "Cleans the picture, smooths the edges and sharpens")))
        config->EvoSmoothEnabled = !on;

    const float strength = config->EvoSmoothStrength.value_or_default();
    ImGui::SetCursorScreenPos(P(x + 34, top - 22));
    ImGui::InvisibleButton("nitidez", { 72 * S, (h + 44) * S });
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    float value = ToFader(strength), before = value;
    if (ImGui::IsItemHovered())
    {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        value += ImGui::GetIO().MouseWheel * 0.03f;
    }
    if (ImGui::IsItemActive() && ImGui::IsMouseDown(0))
        value = 1.f - ((ImGui::GetIO().MousePos.y - origin.y) / S - top) / h;
    value = std::clamp(value, 0.f, 1.f);
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0))
        value = ToFader(0.25f);
    if (std::fabs(value - before) > 0.0005f)
    {
        config->EvoSmoothStrength = std::clamp(std::round(FromFader(value) * 100.f) / 100.f, 0.f, 3.f);
        dirty = true;
    }

    const float shown = config->EvoSmoothStrength.value_or_default(), cap = top + h * (1.f - ToFader(shown));
    d->AddRectFilled(P(x + 65, top), P(x + 75, top + h), C(0x050505), 5 * S);
    d->AddRect(P(x + 65, top), P(x + 75, top + h), C(0x6B6D6E), 5 * S, 0, S);
    for (const int mark : { 300, 200, 100, 75, 50, 25, 0 })
    {
        const float y = top + h * (1.f - ToFader(mark / 100.f));
        d->AddLine(P(x + 90, y), P(x + 106, y), C(kCream), 1.5f * S);
        d->AddLine(P(x + 50, y), P(x + 34, y), C(kCream), 1.5f * S);
        if (std::fabs(y - cap) > 15.f)
            Say(x + 116, y + 6, std::to_string(mark).c_str(), kDim);
    }
    Write(bold, 18.f, x + 116, cap + 6, std::format("{:.0f} %", shown * 100.f).c_str(), kBright);
    Put(Pieces::Fader, x + 70, cap);

    if (wrong)
        Say(x + 110, 437, std::format("{}: {}", L("No funciona aquí", "Doesn't work here"), EvoSmooth::state).c_str(), kAmber, 0.5f, 190, 13);
    Label(x + 110, wrong ? 394.f : 404.f, L("NITIDEZ", "SHARPNESS"), 130, true);
}

void NeuralPlate(Config* config)
{
    const float x = 910;
    const bool amd = EvoNrAmd::Here(), can = amd || NrNvBridge::Supported(), on = can && config->NvNrEnabled.value_or_default();
    Tape(x + 22, 54, 232, 48, "Neural Rendering", 23, 1.f, 1);
    if (Switch("nr", x + 280, 90, on, L("Una red de NVIDIA rehace la luz y el detalle. Pide mucha gráfica", "An NVIDIA network redoes light and detail. Asks a lot of the card")) && can)
        config->NvNrEnabled = !on;

    const auto status = NrNvBridge::GetStatus();
    const bool running = on && (amd || status.state == NrNv::State::Running);
    Jewel(x + 38, 150, running);
    Put(Pieces::Plate104, x + 161, 248);
    float value = std::clamp(config->NvNrIntensity.value_or_default() / 2.f, 0.f, 1.f);
    if (Turned("fuerza", x + 161, 248, 68, value, 0.5f, L("Doble clic: 100 %", "Double click: 100 %")))
        config->NvNrIntensity = std::round(value * 200.f) / 100.f;
    Lights(x + 161, 248, 46, value, on);
    KnobPicture(x + 161, 248, 46, -135 + 270 * value);

    const char* note = nullptr;
    if (!can)
        note = L("Pide NVIDIA RTX, o el paquete para Radeon", "Needs NVIDIA RTX, or the Radeon package");
    else if (amd)
        note = EvoNrAmd::Fresh() ? L("La primera vez tarda un minuto", "The first time takes a minute") : nullptr;
    else if (on && !running)
        note = status.state == NrNv::State::Starting ? L("Cargando el modelo...", "Loading the model...")
               : status.state == NrNv::State::Off    ? L("Esperando la imagen del juego", "Waiting for the game's image")
                                                     : L("No arranca: mira en Más", "It doesn't start: see More");
    if (note != nullptr)
        Say(x + 161, 372, note, kAmber, 0.5f, 290, 15);
    const float w = Label(x + 30, 390, L("FUERZA", "STRENGTH"));
    Write(bold, 18.f, x + 40 + w, 408, std::format("{:.0f} %", value * 200.f).c_str(), kBright);
    const bool open = drawer == Drawer::Neural || drawer == Drawer::NeuralAll;
    if (Button("mas", x + 200, 382, 96, open ? L("Cerrar", "Close") : L("Más", "More"), open, !can))
        drawer = open ? Drawer::None : Drawer::Neural;
}

EvoPanel::ReShadeView reshade;

void ReShadePlate()
{
    const float x = 1238;
    const auto& rs = reshade.rs;
    Tape(x + 34, 54, 170, 50, "ReShade", 33, -1.f, 2);
    Jewel(x + 246, 84, reshade.ready && rs.on);
    if (Switch("rs", x + 296, 88, reshade.ready && rs.on, L("Enciende o apaga todos los efectos", "Turns all the effects on or off")) && reshade.ready)
        EvoReShade::SetOn(!rs.on);

    if (!reshade.ready)
    {
        ImGui::SetCursorScreenPos(P(x + 24, 136));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 296 * S);
        ImGui::PushStyleColor(ImGuiCol_Text, C(kCream));
        ImGui::TextWrapped("%s", reshade.message.c_str());
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
        if (reshade.button != nullptr && Button("poner", x + 72, 260, 200, reshade.button))
            EvoPanel::PressReShadeButton();
        if (Button("quitar", x + 72, 378, 200, L("Ajustes de ReShade", "ReShade settings"), drawer == Drawer::Presets))
            Open(Drawer::Presets);
        return;
    }

    const auto preset = EvoPanel::PresetName();
    const int step = Selector("preset", x + 20, 120, 304, preset.empty() ? L("Sin preset", "No preset") : preset.c_str(), L("Tus presets", "Your presets"));
    if (step == 2)
        Open(Drawer::Presets);
    else if (step != 0)
        EvoPanel::NextPreset(step);

    constexpr int kRows = 4;
    static int first = 0;
    const int count = (int) rs.techniques.size();
    if (ImGui::IsMouseHoveringRect(P(x + 20, 168), P(x + 324, 342), false) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
        first -= (int) ImGui::GetIO().MouseWheel;
    first = std::clamp(first, 0, std::max(count - kRows, 0));
    if (count == 0)
        Say(x + 172, 250, L("Aún no hay efectos", "No effects yet"), kDim, 0.5f);
    for (int i = 0; i < kRows && first + i < count; i++)
    {
        const auto& t = rs.techniques[first + i];
        const float y = 190 + i * 43.f;
        ImGui::PushID((t.file + "|" + t.name).c_str());
        if (Touch("luz", x + 20, y - 20, 40, 40, L("Encender o apagar", "Turn on or off")))
            EvoReShade::SetTechnique(t.file, t.name, !t.on);
        if (Touch("ajustes", x + 62, y - 20, 250, 40, L("Ajustes de este efecto", "This effect's settings")))
        {
            const bool same = drawer == Drawer::Effect && effect == t.file;
            drawer = same ? Drawer::None : Drawer::Effect;
            effect = t.file;
        }
        const bool over = ImGui::IsItemHovered();
        ImGui::PopID();
        Write(t.on ? bold : plain, t.on ? 18.f : 16.f, x + 66, y + 6, t.label.c_str(), over ? 0xFFFFFF : t.on ? kBright : kDim, 0.f, 240);
        Jewel(x + 38, y, t.on, 9);
        d->AddLine(P(x + 20, y + 23), P(x + 324, y + 23), C(0, 0.5f), S);
        d->AddLine(P(x + 20, y + 24.5f), P(x + 324, y + 24.5f), C(0xFFFFFF, 0.12f), S);
    }
    if (count > kRows)
    {
        const float h = 168.f * kRows / count, y = 172 + (168.f - h) * first / (count - kRows);
        d->AddRectFilled(P(x + 322, 172), P(x + 326, 340), C(0, 0.5f), 2 * S);
        d->AddRectFilled(P(x + 322, y), P(x + 326, y + h), C(0x8B8D8C), 2 * S);
    }

    if (Button("anadir", x + 28, 378, 140, L("Añadir efectos", "Add effects"), drawer == Drawer::Effects))
        Open(Drawer::Effects);
    if (Button("cargar", x + 176, 378, 140, L("Cargar preset", "Load preset"), drawer == Drawer::Presets))
        Open(Drawer::Presets);
}

struct Numbers // evened out, a number that changes every frame can't be read
{
    double shown = 0, real = 0;
    bool two = false; // the real ones apart
} numbers;

void Count()
{
    static double sumShown = 0, sumReal = 0, since = 0;
    static int frames = 0;
    const double t = ImGui::GetTime();
    if (std::isfinite(now.shown) && now.shown > 0)
    {
        sumShown += now.shown, sumReal += now.real > 0 ? now.real : now.shown;
        frames++;
    }
    if ((t - since > 0.35 || t < since) && frames > 0)
    {
        numbers.shown = sumShown / frames, numbers.real = sumReal / frames;
        numbers.two = numbers.shown > numbers.real * 1.08;
        sumShown = sumReal = frames = 0;
        since = t;
    }
}

void MeterPlate()
{
    const float x = 1588 + 162, y = 208, r = 134;
    static float scale = 240, needle = 0, second = 0;
    scale = numbers.shown > 236 ? 480.f : numbers.shown < 200 ? 240.f : scale;
    const float pace = std::min(ImGui::GetIO().DeltaTime * 6.f, 1.f);
    needle += (std::min((float) numbers.shown, scale) - needle) * pace;
    second += (std::min((float) numbers.real, scale) - second) * pace;

    Put(Pieces::Meter, x, y);
    const float centre = y + r * 0.62f, reachOut = r * 1.12f;
    const auto place = [&](float value, float reach)
    {
        const float a = (-39 + 78 * value / scale) * IM_PI / 180.f;
        return ImVec2 { x + std::sin(a) * reach, centre - std::cos(a) * reach };
    };
    for (int i = 0; i <= 24; i++)
    {
        const bool big = i % 4 == 0;
        const float value = scale * i / 24.f;
        const ImVec2 a = place(value, reachOut), b = place(value, reachOut + (big ? 13 : 8)), t = place(value, reachOut + 25);
        d->AddLine(P(a.x, a.y), P(b.x, b.y), C(i > 20 ? 0xA3301C : 0x2A2820), (big ? 3.f : 1.8f) * S);
        if (big)
            Write(bold, 15.f, t.x, t.y + 5, std::format("{:.0f}", value).c_str(), 0x2A2820, 0.5f);
    }
    if (numbers.two)
    {
        const ImVec2 b = place(second, r);
        d->AddLine(P(x, centre), P(b.x, b.y), C(0x1B7FA3, 0.5f), 4 * S);
    }
    const ImVec2 b = place(needle, r * 1.07f);
    d->AddLine(P(x, centre), P(b.x, b.y), C(0x15140F), 3 * S);
    Put(Pieces::MeterCover, x, y);
    Tape(x - 70, 234, 140, 58, std::format("{:.0f}", numbers.shown).c_str(), 45, -2.f);
    Say(x, 316, L("FPS en pantalla", "FPS on screen"), kCream, 0.5f);
    Tape(x - 78, 388, 156, 42, numbers.two ? std::format("{:.0f} {}", numbers.real, L("reales", "real")).c_str() : L("del juego", "the game's"), 25, 1.5f, 1);
}

// ---- drawers ----
void NeuralDrawer(Config* config, float x, float w)
{
    struct Dial
    {
        const char *id, *spanish, *english;
        CustomOptional<float>* option;
        float low, high, factory;
    };
    const Dial dials[] = { { "est", "ESTRUCTURA", "STRUCTURE", &config->NvNrStructure, 0, 2, 1 },
                           { "ton", "TONO", "TONE", &config->NvNrTone, 0, 2, 0 },
                           { "pie", "PIEL", "SKIN", &config->NvNrSkin, -1, 2, -1 } };
    for (int i = 0; i < 3; i++)
    {
        const auto& dial = dials[i];
        const float X = x + 100 + i * 142;
        float value = (dial.option->value_or_default() - dial.low) / (dial.high - dial.low);
        if (Turned(dial.id, X, 88, 40, value, (dial.factory - dial.low) / (dial.high - dial.low), L("Doble clic: el de fábrica", "Double click: the factory's")))
            *dial.option = std::round((dial.low + value * (dial.high - dial.low)) * 100.f) / 100.f;
        const float shown = dial.option->value_or_default();
        Lights(X, 88, 36, value, true);
        KnobPicture(X, 88, 36, -135 + 270 * value);
        Label(X, 162, L(dial.spanish, dial.english), 0, true);
        Write(bold, 18.f, X, 210, i == 2 && shown < 0 ? L("Automático", "Automatic") : std::format("{:.0f} %", shown * 100.f).c_str(), kBright, 0.5f);
    }

    Label(x + 480, 26, L("PASADAS", "PASSES"));
    const uint32_t passes = std::clamp(config->NvNrPasses.value_or_default(), 1u, 3u);
    for (uint32_t i = 1; i <= 3; i++)
        if (Button(std::to_string(i).c_str(), x + 504 + i * 86.f, 18, 76, std::to_string(i).c_str(), passes == i, false, L("Cada pasada cuesta tanto como la primera", "Each pass costs as much as the first")))
            config->NvNrPasses = i;
    Label(x + 480, 90, L("ACTÚA", "APPLY"));
    const bool before = config->NvNrBeforeUpscale.value_or_default();
    if (Button("tras", x + 590, 82, 119, L("Tras escalar", "After"), !before, false, L("Después del escalado: más calidad", "After the upscaling: quality")))
        config->NvNrBeforeUpscale = false;
    if (Button("antes", x + 719, 82, 119, L("Antes", "Before"), before, false, L("Antes del escalado: más rápido", "Before the upscaling: faster")))
        config->NvNrBeforeUpscale = true;

    const auto flip = [&](const char* id, int i, const char* name, CustomOptional<bool>& option, const char* tip)
    {
        const float X = x + 528 + i * 126;
        if (Switch(id, X, 164, option.value_or_default(), tip))
            option = !option.value_or_default();
        Label(X, 198, name, 0, true);
    };
    flip("estable", 0, L("ESTABLE", "STEADY"), config->NvNrStabilize, L("Calma el temblor del detalle. Cuesta algo de FPS", "Calms the flicker of the detail. Costs a few FPS"));
    if (!EvoNrAmd::Here()) // DLSSNR-AMD has it only in its other way of handing over the picture
        flip("piel", 1, L("CUIDA PIEL", "KEEP SKIN"), config->NvNrSkinProtection, L("Las caras cambian menos", "Faces change less"));
    flip("comparar", 2, L("COMPARAR", "COMPARE"), config->NvNrCompare, L("Media pantalla sin cambios", "Half the screen unchanged"));

    if (Button("todo", x + w - 150, 82, 126, L("Todo", "All"), false, false, L("Todos los ajustes", "Every setting")))
        drawer = Drawer::NeuralAll;
    const auto status = NrNvBridge::GetStatus();
    if (status.width != 0)
        Say(x + w - 87, 150, std::format("{}×{}", status.modelWidth, status.modelHeight).c_str(), kDim, 0.5f);
}

void SettingsDrawer(Config* config)
{
    if (!ImGui::BeginTable("ajustes", 3, ImGuiTableFlags_SizingStretchSame))
        return;
    ImGui::TableNextColumn();
    Heading(L("GENERADOR", "GENERATOR"));
    {
        namespace Sol = RenSolutions;
        const auto chosen = Sol::Chosen();
        ImGui::TextUnformatted(L("Quién crea los fotogramas", "Who makes the frames"));
        if (ImGui::RadioButton("EVOLUTION-593", chosen == Sol::Generator::Evo) && chosen != Sol::Generator::Evo)
            Sol::Choose(Sol::Generator::Evo);
        ImGui::SameLine();
        if (ImGui::RadioButton(L("El juego", "The game"), chosen == Sol::Generator::Game) && chosen != Sol::Generator::Game)
            Sol::Choose(Sol::Generator::Game);
        if (chosen != Sol::Running())
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(C(kAmber)), "%s", L("Reinicia el juego para aplicarlo", "Restart the game to apply it"));

        ImGui::Spacing();
        ImGui::TextUnformatted(L("Límite de FPS reales (0: sin límite)", "Limit of real FPS (0: none)"));
        static int typedLimit = -1;
        static bool editing = false;
        if (!editing)
            typedLimit = std::max(config->RealFramerateLimit.value_or_default(), 0);
        ImGui::SetNextItemWidth(150 * S);
        ImGui::InputInt("##limite", &typedLimit, 1, 10);
        editing = ImGui::IsItemActive();
        if (ImGui::IsItemDeactivatedAfterEdit())
        {
            config->RealFramerateLimit = typedLimit = std::clamp(typedLimit, 0, 1000);
            config->SaveRealFramerateLimit();
        }
    }
    Heading(L("SUAVIZADOR", "SMOOTHER"));
    {
        bool edges = config->EvoSmoothEdges.value_or_default();
        if (Check(L("Suavizar bordes", "Smooth the edges"), &edges))
            config->EvoSmoothEdges = edges;
        Check(L("Comparar: media pantalla sin tocar", "Compare: half the screen untouched"), &EvoSmooth::compare);
        float clean = config->EvoSmoothClean.value_or_default() * 100.f;
        ImGui::TextUnformatted(L("Limpieza", "Cleaning"));
        ImGui::SetNextItemWidth(-20 * S);
        if (ImGui::SliderFloat("##limpieza", &clean, 0.f, 100.f, "%.0f %%", ImGuiSliderFlags_AlwaysClamp))
            config->EvoSmoothClean = clean / 100.f;
        if (config->EvoSmoothEnabled.value_or_default() && *EvoSmooth::state == 0)
            ImGui::TextDisabled("%.2f ms", EvoSmooth::gpuMs);
    }

    ImGui::TableNextColumn();
    Heading(L("CONTADOR DE FPS", "FPS COUNTER"));
    {
        bool show = config->ShowFps.value_or_default();
        if (Check(L("Mostrarlo durante el juego", "Show it while playing"), &show))
            config->ShowFps = show;
        bool tape = config->EvoCounter.value_or_default();
        if (ImGui::RadioButton(L("De cinta", "Tape"), tape))
            config->EvoCounter = true;
        ImGui::SameLine();
        if (ImGui::RadioButton(L("Con detalles", "Detailed"), !tape))
            config->EvoCounter = false;
        const std::pair<FpsOverlayPos, const char*> corners[] = { { FpsOverlayPos_TopLeft, L("Arriba a la izquierda", "Top left") },
                                                                  { FpsOverlayPos_TopRight, L("Arriba a la derecha", "Top right") },
                                                                  { FpsOverlayPos_BottomLeft, L("Abajo a la izquierda", "Bottom left") },
                                                                  { FpsOverlayPos_BottomRight, L("Abajo a la derecha", "Bottom right") } };
        const auto place = config->FpsOverlayPosition.has_value() ? config->FpsOverlayPosition.value_or_default() : tape ? FpsOverlayPos_TopRight : FpsOverlayPos_TopLeft;
        const char* preview = "";
        for (const auto& [value, name] : corners)
            if (value == place)
                preview = name;
        ImGui::SetNextItemWidth(-20 * S);
        if (ImGui::BeginCombo("##esquina", preview))
        {
            for (const auto& [value, name] : corners)
                if (ImGui::Selectable(name, value == place))
                    config->FpsOverlayPosition = value;
            ImGui::EndCombo();
        }
        if (tape)
        {
            float size = config->EvoCounterSize.value_or_default() * 100.f;
            ImGui::TextUnformatted(L("Tamaño", "Size"));
            ImGui::SetNextItemWidth(-20 * S);
            if (ImGui::SliderFloat("##contador", &size, 50.f, 250.f, "%.0f %%", ImGuiSliderFlags_AlwaysClamp))
                config->EvoCounterSize = size / 100.f;
        }
    }
    Heading("OPTISCALER");
    ImGui::TextWrapped("%s", L("Ajustes avanzados de la base del mod, en inglés. No hacen falta para jugar.",
                               "Advanced settings of what the mod is built on. Not needed to play."));
    if (ImGui::Button(classic ? L("Cerrarlos", "Close them") : L("Abrirlos", "Open them")))
        classic = !classic;

    ImGui::TableNextColumn();
    Heading(L("TECLAS", "KEYS"));
    if (now.keys != nullptr)
        now.keys();
    Heading(L("GRACIAS A", "THANKS TO"));
    ImGui::TextWrapped("OptiScaler · AMD FidelityFX · ReShade (crosire) · dashdogy · mochizuki · wilsjo2 · janblade");
    ImGui::TextDisabled("EVOLUTION-593 %s · GPL-3.0", EVO_VERSION_STR);
    ImGui::EndTable();
}

// Height of the drawer in units
float DrawerHeight(float room)
{
    switch (drawer)
    {
    case Drawer::None:
        return 0;
    case Drawer::Neural:
        return 232;
    default:
        return std::clamp(room, 200.f, 520.f);
    }
}

void DrawDrawer(Config* config, float height)
{
    // Each one opens over its own plate
    float x = 0, w = 0;
    switch (drawer)
    {
    case Drawer::Neural:
        x = 570, w = 1010;
        break;
    case Drawer::NeuralAll:
        x = 640, w = 860;
        break;
    case Drawer::Settings:
        x = 8, w = 1240;
        break;
    default:
        x = 1010, w = 902;
    }
    Sheet(x, 0, w, height, false, 9.f, 18.f);
    ImGui::PushID((int) drawer);
    if (drawer == Drawer::Neural)
        NeuralDrawer(config, x, w);
    else
    {
        const auto opened = drawer;
        const char* const title = drawer == Drawer::NeuralAll  ? "Neural Rendering"
                                  : drawer == Drawer::Presets  ? "Presets"
                                  : drawer == Drawer::Effects  ? L("Efectos", "Effects")
                                  : drawer == Drawer::Settings ? L("Ajustes", "Settings")
                                                               : effect.c_str();
        const float wide = std::clamp(WidthOf(marker, 27, title) + 50.f, 150.f, 460.f);
        Tape(x + 40, 12, wide, 46, title, 27, -1.f, 1);
        if (Button("cerrar", x + w - 150, 12, 110, L("Cerrar", "Close")))
            drawer = opened == Drawer::NeuralAll ? Drawer::Neural : Drawer::None;

        d->AddRectFilled(P(x + 30, 66), P(x + w - 30, height - 14), C(0x08090A, 0.72f), 5 * S);
        ImGui::SetCursorScreenPos(P(x + 44, 74));
        if (ImGui::BeginChild("dentro", { (w - 84) * S, (height - 96) * S }, ImGuiChildFlags_NavFlattened))
        {
            switch (opened)
            {
            case Drawer::NeuralAll:
                EvoPanel::RenderNeuralRendering();
                break;
            case Drawer::Presets:
                if (reshade.ready)
                    EvoPanel::RenderReShadePresets(reshade.rs);
                else
                    ImGui::TextWrapped("%s", reshade.message.c_str());
                EvoPanel::RenderReShadeUninstall();
                break;
            case Drawer::Effects:
                if (reshade.ready)
                    EvoPanel::RenderReShadeCatalogue();
                break;
            case Drawer::Effect:
                if (reshade.ready)
                    EvoPanel::RenderReShadeEffect(reshade.rs, effect);
                break;
            case Drawer::Settings:
                SettingsDrawer(config);
                break;
            default:
                break;
            }
        }
        ImGui::EndChild();
    }
    ImGui::PopID();
}

void Bar(Config* config, float size)
{
    d->AddRectFilled(P(0, 0), P(kWidth, kBar), C(0x0A0B0B));
    d->AddLine(P(0, 0.5f), P(kWidth, 0.5f), C(0x6E7070), S);
    Write(marker, 25, 22, 30, "EVOLUTION-593", 0xE9E4CF);

    const auto word = [&](const char* id, float x, const char* text, bool lit)
    {
        const float w = WidthOf(bold, 16, text);
        const bool pressed = Touch(id, x - 8, 2, w + 16, 36);
        Say(x, 26, text, lit || ImGui::IsItemHovered() ? 0xFFFFFF : kCream);
        return std::pair { pressed, x + w + 34 };
    };
    auto [settings, x] = word("ajustes", 300, L("Ajustes", "Settings"), drawer == Drawer::Settings);
    if (settings)
        Open(Drawer::Settings);
    const bool spanish = *L("s", "e") == 's';
    for (const bool es : { true, false })
    {
        const char* const name = es ? "Español" : "English";
        const float w = WidthOf(bold, 16, name);
        if (Touch(name, x - 4, 2, w + 8, 36))
            config->EvoLanguage = es ? 1 : 2;
        Say(x, 26, name, es == spanish || ImGui::IsItemHovered() ? kCream : 0x77766E);
        x += w + 8;
        if (es)
        {
            Say(x, 26, "/", 0x77766E);
            x += 14;
        }
    }
    char key[64] {};
    if (const int menu = config->ShortcutKey.value_or_default(); menu > 0)
    {
        UINT scan = MapVirtualKeyW(menu, MAPVK_VK_TO_VSC);
        const bool extended = (menu >= VK_PRIOR && menu <= VK_DOWN) || menu == VK_INSERT || menu == VK_DELETE;
        wchar_t name[32] {};
        if (GetKeyNameTextW((LONG) (scan << 16 | (extended ? 1 << 24 : 0)), name, 32) > 0)
            WideCharToMultiByte(CP_UTF8, 0, name, -1, key, sizeof key, nullptr, nullptr);
    }
    if (key[0] != 0)
        Say(x + 28, 26, std::format("{} {}", key, L("para cerrar", "to close")).c_str(), kDim, 0.f, 260);

    // Size
    const auto resize = [&](float wanted)
    {
        wanted = std::clamp(std::round(wanted * 100.f) / 100.f, 0.4f, 1.f);
        // Around the mouse, so that its button stays under it for the next press
        const ImVec2 screen = ImGui::GetIO().DisplaySize, mouse = ImGui::GetIO().MousePos;
        const float ratio = wanted / size, s = S * ratio;
        config->EvoMenuX = std::clamp((mouse.x - (mouse.x - origin.x) * ratio) / std::max(screen.x - kWidth * s, 1.f), 0.f, 1.f);
        config->EvoMenuY = std::clamp((mouse.y - (mouse.y - origin.y) * ratio) / std::max(screen.y - kHeight * s, 1.f), 0.f, 1.f);
        config->EvoMenuSize = wanted;
        dirty = true;
    };
    Say(1557, 26, L("Tamaño", "Size"), kCream, 1.f);
    if (Touch("menor", 1568, 4, 32, 32))
        resize(size - 0.05f);
    if (Touch("mayor", 1694, 4, 32, 32))
        resize(size + 0.05f);
    d->AddRect(P(1568, 4), P(1600, 36), C(0x8B8D8C), 5 * S, 0, S);
    d->AddRect(P(1604, 4), P(1690, 36), C(0x8B8D8C), 3 * S, 0, S);
    d->AddRect(P(1694, 4), P(1726, 36), C(0x8B8D8C), 5 * S, 0, S);
    d->AddLine(P(1577, 20), P(1591, 20), C(0xFFFFFF), 2.5f * S);
    d->AddLine(P(1703, 20), P(1717, 20), C(0xFFFFFF), 2.5f * S);
    d->AddLine(P(1710, 13), P(1710, 27), C(0xFFFFFF), 2.5f * S);
    Write(bold, 18.f, 1647, 26, std::format("{:.0f} %", size * 100.f).c_str(), kBright, 0.5f);
    const char* const fit = L("Ajustar a la pantalla", "Fit the screen");
    if (Touch("encajar", 1738, 2, 170, 36))
        resize(1.f);
    Say(1746, 26, fit, ImGui::IsItemHovered() ? 0xFFFFFF : kCream, 0.f, 160);
}

// How ImGui's own controls look inside the drawers
struct Look
{
    int colours = 0, sizes = 0;
    Look()
    {
        const auto colour = [&](ImGuiCol which, uint32_t rgb, float alpha = 1.f)
        {
            ImGui::PushStyleColor(which, C(rgb, alpha));
            colours++;
        };
        const auto size = [&](ImGuiStyleVar which, auto value)
        {
            ImGui::PushStyleVar(which, value);
            sizes++;
        };
        colour(ImGuiCol_Text, kCream);
        colour(ImGuiCol_TextDisabled, 0x9A998F);
        colour(ImGuiCol_FrameBg, 0x15181A);
        colour(ImGuiCol_FrameBgHovered, 0x23292C);
        colour(ImGuiCol_FrameBgActive, 0x23292C);
        colour(ImGuiCol_SliderGrab, 0x3FBFE8);
        colour(ImGuiCol_SliderGrabActive, 0xC9F4FF);
        colour(ImGuiCol_CheckMark, 0x4CC4FF);
        colour(ImGuiCol_Button, 0x3A3D40);
        colour(ImGuiCol_ButtonHovered, 0x505458);
        colour(ImGuiCol_ButtonActive, 0x2C8FB0);
        colour(ImGuiCol_Header, 0x2C6F88);
        colour(ImGuiCol_HeaderHovered, 0x344952);
        colour(ImGuiCol_HeaderActive, 0x2C8FB0);
        colour(ImGuiCol_PopupBg, 0x121415);
        colour(ImGuiCol_ChildBg, 0, 0.f);
        colour(ImGuiCol_Border, 0x5B5E60);
        colour(ImGuiCol_Separator, 0x5B5E60);
        colour(ImGuiCol_ScrollbarBg, 0, 0.3f);
        colour(ImGuiCol_ScrollbarGrab, 0x5B5E60);
        colour(ImGuiCol_ScrollbarGrabHovered, 0x8B8D8C);
        colour(ImGuiCol_ScrollbarGrabActive, 0x8B8D8C);
        colour(ImGuiCol_NavCursor, 0x4CC4FF);
        size(ImGuiStyleVar_WindowPadding, ImVec2 { 10 * S, 8 * S });
        size(ImGuiStyleVar_FramePadding, ImVec2 { 8 * S, 4 * S });
        size(ImGuiStyleVar_ItemSpacing, ImVec2 { 10 * S, 7 * S });
        size(ImGuiStyleVar_ItemInnerSpacing, ImVec2 { 8 * S, 4 * S });
        size(ImGuiStyleVar_CellPadding, ImVec2 { 12 * S, 2 * S });
        size(ImGuiStyleVar_IndentSpacing, 22 * S);
        size(ImGuiStyleVar_FrameRounding, 4 * S);
        size(ImGuiStyleVar_ChildRounding, 4 * S);
        size(ImGuiStyleVar_PopupRounding, 4 * S);
        size(ImGuiStyleVar_GrabRounding, 3 * S);
        size(ImGuiStyleVar_GrabMinSize, 14 * S);
        size(ImGuiStyleVar_ScrollbarSize, 14 * S);
        size(ImGuiStyleVar_FrameBorderSize, 1.f);
        size(ImGuiStyleVar_Alpha, 1.f);
        ImGui::PushFont(bold.font, 16.f * bold.em * S);
    }
    ~Look()
    {
        ImGui::PopFont();
        ImGui::PopStyleVar(sizes);
        ImGui::PopStyleColor(colours);
    }
};
} // namespace

const char* L(const char* spanish, const char* english)
{
    static const bool system = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_SPANISH;
    const int chosen = Config::Instance()->EvoLanguage.value_or_default();
    return chosen == 1 || (chosen == 0 && system) ? spanish : english;
}

void Prepare()
{
    // A renderer that starts over (the game made another device) destroys every texture. ImGui asks again only for
    // those of its letters, this one is ours to ask for
    if (madeFor == ImGui::GetCurrentContext() && picture != nullptr && picture->Status == ImTextureStatus_Destroyed)
        picture->Status = ImTextureStatus_WantCreate;

    if (madeFor == ImGui::GetCurrentContext() && madeFor != nullptr)
        return;
    madeFor = ImGui::GetCurrentContext();

    auto& io = ImGui::GetIO();
    if (io.FontDefault == nullptr) // the first one added would become the default
        io.FontDefault = io.Fonts->Fonts.empty() ? io.Fonts->AddFontDefault() : io.Fonts->Fonts[0];
    const Letters otherwise { io.FontDefault, 1.2f };
    bold = FromWindows(L"seguisb.ttf", otherwise);
    plain = FromWindows(L"segoeui.ttf", bold);
    typed = FromWindows(L"consolab.ttf", otherwise);

    marker = otherwise;
    if (const Bytes hand = Resource(L"EVO_MARKER"); hand.data != nullptr)
    {
        ImFontConfig own;
        own.FontDataOwnedByAtlas = false;
        if (ImFont* font = io.Fonts->AddFontFromMemoryTTF((void*) hand.data, (int) hand.size, 16.f, &own); font != nullptr)
            marker = { font, EmOf(hand) };
    }

    picture = nullptr; // the one of an earlier context went with it
    const Bytes png = Resource(L"EVO_MESA");
    int w = 0, h = 0, parts = 0;
    if (stbi_uc* pixels = png.data != nullptr ? stbi_load_from_memory(png.data, (int) png.size, &w, &h, &parts, 4) : nullptr; pixels != nullptr)
    {
        picture = IM_NEW(ImTextureData)();
        picture->Create(ImTextureFormat_RGBA32, w, h);
        memcpy(picture->GetPixels(), pixels, (size_t) w * h * 4);
        stbi_image_free(pixels);
        picture->UseColors = true;
        picture->RefCount = 1;
        picture->Status = ImTextureStatus_WantCreate;
        ImGui::RegisterUserTexture(picture);
    }
    LOG_INFO("EVOLUTION-593 menu: picture {}x{}", w, h);
}

void Heading(const char* text)
{
    ImGui::Spacing();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImDrawList* const outer = d;
    d = ImGui::GetWindowDrawList();
    const float w = Label((at.x - origin.x) / S + 2, (at.y - origin.y) / S + 4, text);
    d = outer;
    ImGui::Dummy({ (w + 4) * S, 34 * S });
}

bool Check(const char* label, bool* on)
{
    const char* const end = ImGui::FindRenderedTextEnd(label);
    const ImVec2 at = ImGui::GetCursorScreenPos(), text = ImGui::CalcTextSize(label, end);
    const float h = 28 * S;
    const bool pressed = ImGui::InvisibleButton(label, { 34 * S + text.x, h });
    if (pressed)
        *on = !*on;
    const bool dim = (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;
    ImDrawList* const outer = d;
    d = ImGui::GetWindowDrawList();
    Jewel((at.x - origin.x) / S + 14, (at.y - origin.y) / S + 14, *on && !dim, 8);
    d->AddText({ at.x + 34 * S, at.y + (h - text.y) / 2 }, C(dim ? 0x77766E : ImGui::IsItemHovered() ? 0xFFFFFF : kCream), label, end);
    d = outer;
    return pressed;
}

void Tip(const char* text)
{
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay) || !ImGui::BeginTooltip())
        return;
    ImGui::PushTextWrapPos(380 * S);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

void Splash(const char* key, float alpha, ImVec4 (*tone)(const ImVec4&))
{
    if (marker.font == nullptr)
        return;
    now.tone = tone;
    const float wasS = S;
    S = ImGui::GetIO().DisplaySize.y / 1080.f;
    origin = { 26 * S, ImGui::GetIO().DisplaySize.y - 84 * S };
    fade = std::clamp(alpha, 0.f, 1.f);
    d = ImGui::GetForegroundDrawList();
    const std::string text = std::format("EVOLUTION-593  ·  {}: {}", key, L("menú", "menu"));
    Tape(0, 0, WidthOf(marker, 27, text.c_str()) + 60, 50, text.c_str(), 27, -1.2f, 2);
    fade = 1.f;
    S = wasS;
}

bool ClassicOpen() { return classic; }
void CloseClassic() { classic = false; }

void Closed()
{
    drawer = Drawer::None;
    classic = false;
    EvoReShade::Watch({});
    if (dirty)
        Config::Instance()->SaveIni();
    dirty = false;
}

void Render(const Frame& frame)
{
    auto* const config = Config::Instance();
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    if (screen.x < 100 || screen.y < 100 || bold.font == nullptr)
        return;
    now = frame;
    Count();
    reshade = EvoPanel::LookAtReShade();
    EvoReShade::Watch(drawer == Drawer::Effect ? effect : std::string());

    float size = std::clamp(config->EvoMenuSize.value_or_default(), 0.4f, 1.f);
    const float whole = std::min(screen.x / kWidth, screen.y * 0.6f / kHeight);
    S = whole * size;
    const float w = kWidth * S, h = kHeight * S;
    // Whole: along the bottom of the screen. Smaller: wherever it was left
    const ImVec2 free { screen.x - w, screen.y - h };
    ImVec2 desk { free.x * 0.5f, free.y };
    if (size < 0.995f)
        desk = { free.x * config->EvoMenuX.value_or_default(), free.y * config->EvoMenuY.value_or_default() };
    desk = { std::round(desk.x), std::round(desk.y) };

    // The drawer goes over the desk, or under it when there is more room there
    const float above = desk.y / S, below = (free.y - desk.y) / S;
    const bool under = below > above;
    const float tall = std::min(DrawerHeight(std::max(above, below) - 6), std::max(above, below));
    const ImVec2 top { desk.x, desk.y - (under ? 0.f : tall * S) };

    ImGui::SetNextWindowPos(top);
    ImGui::SetNextWindowSize({ w, h + tall * S });
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2 { 1, 1 });
    {
        const Look look;
        const bool open = ImGui::Begin("###EvoMesa", nullptr,
                                       ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
                                           ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus);
        if (open)
        {
            d = ImGui::GetWindowDrawList();
            d->PushClipRect(top, { top.x + w, top.y + h + tall * S });
            origin = desk;

            // Held by the empty part of its bar
            static ImVec2 grip;
            static int holding = 0; // 1: its bar, 2: its corner. Told apart from ImGui's own dragging, which the game's mouse breaks
            if (!ImGui::IsMouseDown(0))
                holding = 0;
            if (size < 0.995f)
            {
                ImGui::SetNextItemAllowOverlap();
                ImGui::SetCursorScreenPos(P(0, 0));
                ImGui::InvisibleButton("mover", { kWidth * S, kBar * S });
                if (ImGui::IsItemActive() && holding == 0)
                    holding = 1, grip = { ImGui::GetIO().MousePos.x - desk.x, ImGui::GetIO().MousePos.y - desk.y };
                if (ImGui::IsItemHovered() || ImGui::IsItemActive())
                    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
                const auto mouse = ImGui::GetIO().MousePos;
                if (holding == 1 && std::fabs(mouse.x - grip.x - desk.x) + std::fabs(mouse.y - grip.y - desk.y) > 1.f)
                {
                    config->EvoMenuX = std::clamp((mouse.x - grip.x) / std::max(free.x, 1.f), 0.f, 1.f);
                    config->EvoMenuY = std::clamp((mouse.y - grip.y) / std::max(free.y, 1.f), 0.f, 1.f);
                    dirty = true;
                }
            }

            Bar(config, size);
            d->AddRectFilled(P(0, kBar), P(kWidth, kHeight), C(0x101111));
            static const float plates[][2] = { { 8, 372 }, { 386, 290 }, { 682, 222 }, { 910, 322 }, { 1238, 344 }, { 1588, 324 } };
            for (int i = 0; i < 6; i++)
                Sheet(plates[i][0], 46, plates[i][1], kHeight - 54, i == 5);
            Put(Pieces::Drip, 670, 68, 0.75f);
            Put(Pieces::Drip, 1254, 70, 0.95f);
            Put(Pieces::Drip, 24, kHeight - 110, 0.45f, 0, 0.6f);
            Put(Pieces::Drip, 1572, 66, 0.5f, 0, 0.6f);

            const auto plate = [](const char* id, auto draw)
            {
                ImGui::PushID(id);
                draw();
                ImGui::PopID();
            };
            plate("generador", [&] { GeneratorPlate(config); });
            plate("escalado", [&] { ScalerPlate(config); });
            plate("suavizador", [&] { SmootherPlate(config); });
            plate("neural", [&] { NeuralPlate(config); });
            plate("reshade", [&] { ReShadePlate(); });
            MeterPlate();

            // Its corner makes it bigger or smaller
            ImGui::SetCursorScreenPos(P(kWidth - 34, kHeight - 34));
            ImGui::InvisibleButton("esquina", { 34 * S, 34 * S });
            const bool corner = ImGui::IsItemHovered() || ImGui::IsItemActive();
            if (corner)
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNWSE);
            static ImVec2 fixed;
            static float over = 0.f; // from the mouse to the edge
            const float mouseX = ImGui::GetIO().MousePos.x;
            if (ImGui::IsItemActive() && holding == 0)
                holding = 2, fixed = desk, over = desk.x + w - mouseX;
            if (holding == 2 && std::fabs(mouseX + over - desk.x - w) > 1.f)
            {
                const float wanted = std::clamp((mouseX + over - fixed.x) / (kWidth * whole), 0.4f, 1.f);
                config->EvoMenuSize = std::round(wanted * 100.f) / 100.f;
                const float s = whole * config->EvoMenuSize.value_or_default();
                config->EvoMenuX = std::clamp(fixed.x / std::max(screen.x - kWidth * s, 1.f), 0.f, 1.f);
                config->EvoMenuY = std::clamp(fixed.y / std::max(screen.y - kHeight * s, 1.f), 0.f, 1.f);
                dirty = true;
            }
            const ImU32 lines = C(0xFFFFFF, corner ? 1.f : size < 0.995f ? 0.85f : 0.35f);
            d->AddLine(P(kWidth - 30, kHeight - 6), P(kWidth - 6, kHeight - 30), lines, 3 * S);
            d->AddLine(P(kWidth - 20, kHeight - 6), P(kWidth - 6, kHeight - 20), lines, 3 * S);

            if (drawer != Drawer::None)
            {
                origin = { desk.x, under ? desk.y + h : top.y };
                DrawDrawer(config, tall);
                if (drawer != Drawer::None && ImGui::IsAnyItemActive())
                    dirty = true;
            }
            d->PopClipRect();
        }
        ImGui::End();
    }
    ImGui::PopStyleVar(2);
}

void Counter(const Frame& frame)
{
    auto* const config = Config::Instance();
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    if (marker.font == nullptr)
        return;
    now = frame;
    Count();

    const float wasS = S;
    S = screen.y / 1080.f * std::clamp(config->EvoCounterSize.value_or_default(), 0.5f, 2.5f);
    const float w = (numbers.two ? 190 : 116) * S, h = 66 * S, side = 24 * S, edge = 20 * S;
    const auto place = config->FpsOverlayPosition.has_value() ? config->FpsOverlayPosition.value_or_default() : FpsOverlayPos_TopRight;
    const bool left = place == FpsOverlayPos_TopLeft || place == FpsOverlayPos_BottomLeft, bottom = place == FpsOverlayPos_BottomLeft || place == FpsOverlayPos_BottomRight || place == FpsOverlayPos_BottomCenter;
    origin = { left ? side : screen.x - side - w, bottom ? screen.y - edge - h : edge };
    if (place == FpsOverlayPos_TopCenter || place == FpsOverlayPos_BottomCenter)
        origin.x = (screen.x - w) / 2;

    d = ImGui::GetBackgroundDrawList();
    d->AddRectFilled(P(0, 0), { origin.x + w, origin.y + h }, C(0x26272A, 0.85f), 4 * S);
    Tape(12, 9, 92, 46, std::format("{:.0f}", numbers.shown).c_str(), 36, -2);
    if (numbers.two)
    {
        Write(bold, 18, 116, 31, std::format("{:.0f}", numbers.real).c_str(), kBright);
        Write(plain, 16, 116, 51, L("reales", "real"), kDim);
    }
    S = wasS;
}
} // namespace EvoMesa
