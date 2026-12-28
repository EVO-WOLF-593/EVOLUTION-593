// ILION dev.57: the new interface of the menu, the approved prototype (ILION-V1.2-dev-trabajo/prototipo-ui) drawn
// inside the game. Included by menu_common.cpp only, it uses its helpers and the tabs it already has: every control
// shown is the real one of ILION, every state is read from what runs. Nothing here is sample data.
//
// Geometry: the prototype's own numbers, a window of 1600 x 1000 units, scaled to the screen. P() turns a point of the
// prototype into a point of the screen, U() a length; Q() is the way back.

#pragma execution_character_set(push, "utf-8")

namespace IlionShell
{
constexpr float W = 1600.0f;
constexpr float H = 1000.0f;
constexpr float kSputnikW = 1120.0f; // ILION v1.4.1.1: SPUTNIK, one screen
constexpr float kSputnikH = 760.0f;
static float sputnikH = kSputnikH;             // the window's height, from the blocks measured last frame
static float sputnikContent[3] = { 96.f, 180.f, 90.f }; // each block's controls, measured (units)
static bool sputnikDrawing = false; // the Home controls drawn for SPUTNIK: no Dynamic MFG, latency essentials only

static float S = 1.0f;
static ImVec2 O;
static ImFont* fUi = nullptr;    // Bahnschrift, as the theme loads it
static ImFont* fBrand = nullptr; // Russo One, in the dll

inline float U(float v) { return v * S; }
inline ImVec2 P(float x, float y) { return ImVec2(O.x + x * S, O.y + y * S); }
inline ImVec2 P(const ImVec2& v) { return P(v.x, v.y); }
inline ImVec2 Q(const ImVec2& px) { return ImVec2((px.x - O.x) / S, (px.y - O.y) / S); }
inline ImVec2 Sz(float w, float h) { return ImVec2(U(w), U(h)); }
inline void At(float x, float y) { ImGui::SetCursorScreenPos(P(x, y)); }

// Text of the new interface in the two languages of the menu (the rest of the menu keeps Tr)
static const char* Lx(const char* en, const char* es)
{
    return Ilion::CurrentLang() == Ilion::Lang::ES ? es : en;
}

// ILION dev.70: the palette of the theme in use (IlionTheme::SetShellTheme), with the same names as before
namespace pal
{
inline const ImVec4& Bg = IlionTheme::ShellPal::Bg;
inline const ImVec4& Panel = IlionTheme::ShellPal::Panel;
inline const ImVec4& PanelHi = IlionTheme::ShellPal::PanelHi;
inline const ImVec4& Line = IlionTheme::ShellPal::Line;
inline const ImVec4& Text = IlionTheme::ShellPal::Text;
inline const ImVec4& Text2 = IlionTheme::ShellPal::Text2;
inline const ImVec4& Dim = IlionTheme::ShellPal::Dim;
inline const ImVec4& Green = IlionTheme::ShellPal::Green;
inline const ImVec4& Orange = IlionTheme::ShellPal::Orange;
inline const ImVec4& Yellow = IlionTheme::ShellPal::Yellow;
inline const ImVec4& Red = IlionTheme::ShellPal::Red;
} // namespace pal

static ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t)
{
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}

static ImVec4 Tone(const ImVec4& c, float a = 1.f) { return toneMapColor(ImVec4(c.x, c.y, c.z, c.w * a)); }
static ImU32 Col(const ImVec4& c, float a = 1.f) { return ImGui::GetColorU32(Tone(c, a)); }

enum class Led
{
    Off,
    Green,
    Yellow,
    Orange,
    Red
};

enum class Apply
{
    Hot,
    Reinit,
    Restart
};

static Apply lastApply = Apply::Hot;
static double lastApplyAt = -10.0;

static void SetApplied(Apply a)
{
    lastApply = a;
    lastApplyAt = ImGui::GetTime();
}

// ---------------------------------------------------------------------------------------------------------------------
// Components, as in the prototype
// ---------------------------------------------------------------------------------------------------------------------
static ImVec4 LedColor(Led l)
{
    switch (l)
    {
    case Led::Green:
        return IlionTheme::ShellPilot(pal::Green); // ILION dev.72: lemon in Clean Olive
    case Led::Yellow:
        return IlionTheme::ShellPilot(pal::Yellow); // ILION dev.72: golden amber in Clean Olive
    case Led::Orange:
        return pal::Orange;
    case Led::Red:
        return pal::Red;
    default:
        return pal::Dim;
    }
}

// A pilot lamp that looks lit: halo, core and highlight
static void LedAt(ImDrawList* dl, ImVec2 c, float r, Led l)
{
    const ImVec4 col = LedColor(l);
    const ImVec2 pc = P(c);

    if (l != Led::Off && IlionTheme::shellLemonPilots)
    {
        // ILION dev.73: Clean Olive: a short halo close to the lens, a thin dark rim against the olive, a brighter core
        for (int i = 3; i >= 1; i--)
            dl->AddCircleFilled(pc, U(r + i * r * 0.35f), Col(col, 0.10f * (4 - i)));
        dl->AddCircle(pc, U(r) + 1.0f, Col(ImVec4(0, 0, 0, 0.55f)), 0, 1.5f);
        dl->AddCircleFilled(pc, U(r), Col(col));
        dl->AddCircleFilled(pc, U(r * 0.5f), Col(Mix(col, ImVec4(1, 1, 1, 1), 0.55f)));
        dl->AddCircleFilled(P(c.x - r * 0.3f, c.y - r * 0.3f), U(r * 0.3f), Col(ImVec4(1, 1, 1, 0.65f)));
    }
    else if (l != Led::Off)
    {
        for (int i = 4; i >= 1; i--)
            dl->AddCircleFilled(pc, U(r + i * r * 0.55f), Col(col, 0.05f * (5 - i) * IlionTheme::shellGlow));
        dl->AddCircleFilled(pc, U(r), Col(col));
        dl->AddCircleFilled(P(c.x - r * 0.3f, c.y - r * 0.3f), U(r * 0.38f), Col(ImVec4(1, 1, 1, 0.55f)));
    }
    else
    {
        dl->AddCircleFilled(pc, U(r), Col(ImVec4(0.12f, 0.14f, 0.13f, 1.f)));
        dl->AddCircle(pc, U(r), Col(pal::Line), 0, 1.f);
    }
}

static void Text(ImFont* f, float size, ImVec2 p, const ImVec4& c, const char* t)
{
    ImGui::GetWindowDrawList()->AddText(f, U(size), P(p), Col(c), t);
}

// Size in units of the prototype
static ImVec2 Measure(ImFont* f, float size, const char* t)
{
    const ImVec2 px = f->CalcTextSizeA(U(size), FLT_MAX, 0.f, t);
    return ImVec2(px.x / S, px.y / S);
}

// ILION v1.4.1: the driver of the primary GPU as its maker numbers it, read once from its display class key (read only):
// AMD's Adrenalin version (RadeonSoftwareVersion), NVIDIA's from DriverVersion (32.0.15.8157 -> 581.57), Intel's
// DriverVersion as it is. Empty when it can't be read
static std::string ReadDriverVersion(const GpuInformation& gpu)
{
    std::string result;
    HKEY classKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}", 0,
                      KEY_READ, &classKey) != ERROR_SUCCESS)
        return result;

    wchar_t wanted[32] {};
    swprintf_s(wanted, L"ven_%04x&dev_%04x", (unsigned) gpu.vendorId, (unsigned) gpu.deviceId);

    const auto readText = [](HKEY key, const wchar_t* name) -> std::wstring
    {
        wchar_t value[256] {};
        DWORD size = sizeof(value);
        if (RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, value, &size) != ERROR_SUCCESS)
            return {};
        return value;
    };

    for (DWORD i = 0; result.empty() && i < 64; i++)
    {
        wchar_t sub[16] {};
        DWORD subLength = ARRAYSIZE(sub);
        if (RegEnumKeyExW(classKey, i, sub, &subLength, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
            break;

        HKEY device = nullptr;
        if (RegOpenKeyExW(classKey, sub, 0, KEY_READ, &device) != ERROR_SUCCESS)
            continue;

        std::wstring match = readText(device, L"MatchingDeviceId");
        std::transform(match.begin(), match.end(), match.begin(), ::towlower);
        if (match.find(wanted) != std::wstring::npos)
        {
            const std::wstring radeon = gpu.vendorId == VendorId::AMD ? readText(device, L"RadeonSoftwareVersion") : std::wstring();
            const std::wstring version = readText(device, L"DriverVersion");
            if (!radeon.empty())
                result = wstring_to_string(radeon);
            else if (gpu.vendorId == VendorId::Nvidia && !version.empty())
            {
                std::wstring digits;
                for (const wchar_t c : version)
                {
                    if (iswdigit(c))
                        digits += c;
                }
                if (digits.size() >= 5)
                {
                    const std::wstring last = digits.substr(digits.size() - 5);
                    result = wstring_to_string(last.substr(0, 3) + L"." + last.substr(3));
                }
            }
            else
                result = wstring_to_string(version);
        }
        RegCloseKey(device);
    }

    RegCloseKey(classKey);
    return result;
}

// The GPU as the headers show it: its short name ("RX 7900 XTX"), its maker's colour and its driver. Read once
struct HeaderGpuInfo
{
    std::string name;
    ImVec4 colour;
    std::string driver;
};

static const HeaderGpuInfo& HeaderGpu()
{
    static HeaderGpuInfo info;
    static bool read = false;
    if (read)
        return info;
    read = true;

    const auto& gpu = IdentifyGpu::getPrimaryGpu();
    info.name = gpu.name;
    for (const char* prefix : { "AMD ", "Radeon ", "NVIDIA ", "GeForce ", "Intel(R) ", "Intel " })
    {
        if (info.name.rfind(prefix, 0) == 0)
            info.name.erase(0, strlen(prefix));
    }
    info.colour = gpu.vendorId == VendorId::AMD      ? IlionTheme::ShellPal::Red
                  : gpu.vendorId == VendorId::Nvidia ? ImVec4(0.46f, 0.73f, 0.0f, 1.f)
                  : gpu.vendorId == VendorId::Intel  ? IlionTheme::InfoBlue
                                                     : IlionTheme::ShellPal::Text;
    info.driver = ReadDriverVersion(gpu);
    return info;
}

// A run of header facts against rightX: groups of coloured pieces, a thin separator between groups. Returns the left
// edge it starts at; nothing is drawn when draw is false (to measure first)
using HeaderPiece = std::pair<std::string, ImVec4>;
static float HeaderFacts(ImFont* f, float size, float rightX, float y, float sepTop, float sepBottom,
                         const std::vector<std::vector<HeaderPiece>>& groups, bool draw)
{
    constexpr float gap = 22.f;
    float width = 0.f;
    int shown = 0;
    for (const auto& group : groups)
    {
        if (group.empty())
            continue;
        width += shown++ > 0 ? gap : 0.f;
        for (const auto& piece : group)
            width += Measure(f, size, piece.first.c_str()).x;
    }

    const float left = rightX - width;
    if (!draw)
        return left;

    float x = left;
    shown = 0;
    for (const auto& group : groups)
    {
        if (group.empty())
            continue;
        if (shown++ > 0)
        {
            ImGui::GetWindowDrawList()->AddLine(P(x + gap * 0.5f, sepTop), P(x + gap * 0.5f, sepBottom), Col(pal::Line), 1.f);
            x += gap;
        }
        for (const auto& piece : group)
        {
            Text(f, size, ImVec2(x, y), piece.second, piece.first.c_str());
            x += Measure(f, size, piece.first.c_str()).x;
        }
    }
    return left;
}

static void PanelRect(ImVec2 a, ImVec2 b, bool hi = false, const ImVec4* accent = nullptr)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (IlionTheme::shellEvo) // EVOLUTION-593: a dark panel recessed into the metal, screwed at its corners
    {
        EvoSkin::Inset(dl, P(a), P(b), hi ? pal::PanelHi : pal::Panel, S, (int) (a.x * 7 + a.y * 13), accent);
        return;
    }
    dl->AddRectFilled(P(a), P(b), Col(hi ? pal::PanelHi : pal::Panel), U(4.f));
    dl->AddRect(P(a), P(b), Col(accent ? *accent : pal::Line, accent ? 0.9f : 1.f), U(4.f), 0, accent ? U(1.5f) : 1.f);
}

// A key with a little relief and a lit edge; on = selected
static bool Button(const char* id, const char* label, ImVec2 size, bool on = false, const ImVec4& accent = pal::Green,
                   float fsize = 17.f)
{
    const ImVec2 p = Q(ImGui::GetCursorScreenPos());
    const bool pressed = ImGui::InvisibleButton(id, Sz(size.x, size.y));
    const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 q(p.x + size.x, p.y + size.y);
    const ImVec4 top = on ? Mix(pal::Panel, accent, 0.22f) : (hov ? pal::PanelHi : ImVec4(0.07f, 0.082f, 0.075f, 1.f));
    const ImVec4 bot = Mix(top, ImVec4(0, 0, 0, 1), held ? 0.1f : 0.35f);
    dl->AddRectFilledMultiColor(P(p), P(q), Col(top), Col(top), Col(bot), Col(bot));
    if (on)
        for (int i = 3; i >= 1; i--)
            dl->AddRect(P(p.x - i, p.y - i), P(q.x + i, q.y + i), Col(accent, 0.06f * (4 - i) * IlionTheme::shellGlow), U(5.f), 0, 1.f);
    dl->AddRect(P(p), P(q), Col(on ? accent : (hov ? Mix(pal::Line, accent, 0.4f) : pal::Line)), U(4.f), 0,
                on ? U(1.6f) : 1.f);
    dl->AddLine(P(p.x + 2, p.y + 1), P(q.x - 2, p.y + 1), Col(ImVec4(1, 1, 1, on ? 0.10f : 0.05f)));
    const ImVec2 ts = Measure(fUi, fsize, label);
    dl->AddText(fUi, U(fsize), P(p.x + (size.x - ts.x) * 0.5f, p.y + (size.y - ts.y) * 0.5f), Col(on ? pal::Text : pal::Text2),
                label);
    return pressed;
}

// ILION 1.5: Save Settings with a short confirmation. The button just drawn gets its border lit for half a second:
// green when SaveIni wrote the file, red when it couldn't. Nothing moves, it only fades
static double saveFlashAt = -10.0;
static bool saveFlashOk = true;

static void SaveSettingsNow()
{
    saveFlashOk = Config::Instance()->SaveIni();
    saveFlashAt = ImGui::GetTime();
}

static void DrawSaveFlash()
{
    const double t = ImGui::GetTime() - saveFlashAt;
    if (t < 0.0 || t > 0.6)
        return;
    const float fade = 1.0f - (float) (t / 0.6);
    const ImVec4 colour = saveFlashOk ? pal::Green : ImVec4(0.90f, 0.25f, 0.20f, 1.0f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    dl->AddRectFilled(a, b, Col(colour, 0.12f * fade), U(4.f));
    dl->AddRect(a, b, Col(colour, 0.9f * fade), U(4.f), 0, U(2.f));
}

// Style of the drop-down lists of the system, around BeginCombo
static void PushComboStyle()
{
    ImGui::PushFont(fUi, U(18.f));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, Tone(pal::Panel));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, Tone(pal::PanelHi));
    ImGui::PushStyleColor(ImGuiCol_Border, Tone(pal::Line));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, Tone(ImVec4(0.05f, 0.06f, 0.055f, 0.98f)));
    ImGui::PushStyleColor(ImGuiCol_Header, Tone(Mix(pal::Panel, pal::Green, 0.25f)));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, Tone(Mix(pal::Panel, pal::Green, 0.15f)));
    ImGui::PushStyleColor(ImGuiCol_Button, Tone(Mix(pal::Panel, pal::Green, 0.10f)));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Tone(Mix(pal::Panel, pal::Green, 0.22f)));
    ImGui::PushStyleColor(ImGuiCol_Text, Tone(pal::Text));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, Sz(14.f, 12.f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, U(4.f));
}

static void PopComboStyle()
{
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(9);
    ImGui::PopFont();
}

static void Label(const char* t, const ImVec4& c = pal::Text2, float size = 17.f)
{
    ImGui::PushFont(sputnikDrawing ? fBrand : fUi, U(size));
    ImGui::TextColored(Tone(c), "%s", t);
    ImGui::PopFont();
}

// ILION: one line of parts, each in its own colour (a reading's values apart from its words), as Label: no wrapping
static void LabelParts(std::initializer_list<std::pair<std::string, ImVec4>> parts, float size = 17.f)
{
    ImGui::PushFont(sputnikDrawing ? fBrand : fUi, U(size));
    bool first = true;
    for (const auto& [text, colour] : parts)
    {
        if (text.empty())
            continue;
        if (!first)
            ImGui::SameLine(0.0f, 0.0f);
        first = false;
        ImGui::TextColored(Tone(colour), "%s", text.c_str());
    }
    ImGui::PopFont();
}

// The provider's own badge (a monogram or a sign, no brand logos)
static void Badge(ImVec2 p, float s, const char* mono, const ImVec4& tint)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(P(p), P(p.x + s, p.y + s), Col(Mix(ImVec4(0.03f, 0.035f, 0.033f, 1), tint, 0.10f)), U(4.f));
    dl->AddRect(P(p), P(p.x + s, p.y + s), Col(tint, 0.55f), U(4.f), 0, U(1.2f));
    const ImVec2 c(p.x + s * 0.5f, p.y + s * 0.5f);
    const float th = U((std::max)(1.5f, s * 0.045f));
    const auto centred = [&](const char* t, float fs, float dy = 0.f)
    {
        const ImVec2 ts = Measure(fBrand, fs, t);
        dl->AddText(fBrand, U(fs), P(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f + dy), Col(tint), t);
    };

    if (strcmp(mono, "F3") == 0) // FSR 3.1: a hexagon with "3.1"
    {
        ImVec2 h[6];
        for (int i = 0; i < 6; i++)
            h[i] = P(c.x + cosf(i * 1.0472f + 0.5236f) * s * 0.36f, c.y + sinf(i * 1.0472f + 0.5236f) * s * 0.36f);
        dl->AddPolyline(h, 6, Col(tint), ImDrawFlags_Closed, th);
        centred("3.1", s * 0.27f);
    }
    else if (strcmp(mono, "F2") == 0) // FSR 2: two rings with "2"
    {
        dl->AddCircle(P(c), U(s * 0.34f), Col(tint), 0, th);
        dl->AddCircle(P(c), U(s * 0.25f), Col(tint, 0.5f), 0, th * 0.7f);
        centred("2", s * 0.32f);
    }
    else if (strcmp(mono, "HX") == 0) // HelixSR: a double helix
    {
        for (int k = 0; k < 2; k++)
        {
            ImVec2 pts[24];
            for (int i = 0; i < 24; i++)
            {
                const float u = i / 23.f;
                pts[i] = P(c.x + sinf(u * 6.2832f * 1.25f + k * 3.1416f) * s * 0.22f, p.y + s * 0.16f + u * s * 0.68f);
            }
            dl->AddPolyline(pts, 24, Col(tint, k ? 0.6f : 1.f), 0, th);
        }
        for (int i = 1; i < 5; i++) // rungs
        {
            const float u = i / 5.f, y = p.y + s * 0.16f + u * s * 0.68f, x = sinf(u * 6.2832f * 1.25f) * s * 0.22f;
            dl->AddLine(P(c.x - x, y), P(c.x + x, y), Col(tint, 0.45f), th * 0.6f);
        }
    }
    else if (strcmp(mono, "XS") == 0) // XeSS: a cross with corner marks
    {
        const float r = s * 0.24f;
        dl->AddLine(P(c.x - r, c.y - r), P(c.x + r, c.y + r), Col(tint), th * 2.2f);
        dl->AddLine(P(c.x + r, c.y - r), P(c.x - r, c.y + r), Col(tint), th * 2.2f);
        const float m = s * 0.16f, l = s * 0.12f;
        dl->AddLine(P(p.x + m, p.y + m), P(p.x + m + l, p.y + m), Col(tint, 0.6f), th);
        dl->AddLine(P(p.x + m, p.y + m), P(p.x + m, p.y + m + l), Col(tint, 0.6f), th);
        dl->AddLine(P(p.x + s - m, p.y + s - m), P(p.x + s - m - l, p.y + s - m), Col(tint, 0.6f), th);
        dl->AddLine(P(p.x + s - m, p.y + s - m), P(p.x + s - m, p.y + s - m - l), Col(tint, 0.6f), th);
    }
    else
        centred(mono, s * 0.42f);
}

// Icons drawn by hand
static void Icon(int kind, ImVec2 c, float s, ImU32 col)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float t = U(2.2f), h = s * 0.5f;
    const auto p = [&](float x, float y) { return P(c.x + x, c.y + y); };

    switch (kind)
    {
    case 0: // home: a house
        dl->AddLine(p(-h, -h * 0.05f), p(0, -h), col, t);
        dl->AddLine(p(0, -h), p(h, -h * 0.05f), col, t);
        dl->AddRect(p(-h * 0.72f, -h * 0.2f), p(h * 0.72f, h), col, U(2.f), 0, t);
        dl->AddRect(p(-h * 0.22f, h * 0.3f), p(h * 0.22f, h), col, U(1.f), 0, t);
        break;
    case 1: // upscaling: layers
        for (int i = 0; i < 3; i++)
        {
            const float y = -h * 0.55f + i * h * 0.5f;
            dl->AddQuad(p(0, y - h * 0.38f), p(h, y), p(0, y + h * 0.38f), p(-h, y), col, t);
        }
        break;
    case 2: // frame generation: frames
        dl->AddRect(p(-h, -h * 0.62f), p(h, h * 0.62f), col, U(3.f), 0, t);
        dl->AddRect(p(-h * 0.42f, -h * 0.28f), p(h * 0.42f, h * 0.28f), col, U(2.f), 0, t);
        for (int i = -1; i <= 1; i += 2)
            for (int j = -1; j <= 1; j += 2)
                dl->AddCircleFilled(p(i * h * 0.75f, j * h * 0.42f), U(1.6f), col);
        break;
    case 3: // latency: a pulse
    {
        ImVec2 pts[] = { p(-h, 0), p(-h * 0.45f, 0), p(-h * 0.2f, -h * 0.75f), p(h * 0.15f, h * 0.75f), p(h * 0.4f, -h * 0.2f),
                         p(h * 0.55f, 0), p(h, 0) };
        dl->AddPolyline(pts, 7, col, 0, t);
        break;
    }
    case 4: // enhancements: an eye
        dl->AddBezierQuadratic(p(-h, 0), p(0, -h * 1.15f), p(h, 0), col, t);
        dl->AddBezierQuadratic(p(-h, 0), p(0, h * 1.15f), p(h, 0), col, t);
        dl->AddCircle(p(0, 0), U(h * 0.3f), col, 0, t);
        break;
    case 5: // overlay: a monitor
        dl->AddRect(p(-h, -h * 0.75f), p(h, h * 0.4f), col, U(2.f), 0, t);
        dl->AddLine(p(0, h * 0.4f), p(0, h * 0.75f), col, t);
        dl->AddLine(p(-h * 0.45f, h * 0.78f), p(h * 0.45f, h * 0.78f), col, t);
        break;
    case 6: // personal: sliders
        for (int i = 0; i < 3; i++)
        {
            const float y = -h * 0.6f + i * h * 0.6f, k = (i == 1 ? h * 0.3f : -h * 0.35f);
            dl->AddLine(p(-h, y), p(h, y), col, t);
            dl->AddCircleFilled(p(k, y), U(3.6f), Col(pal::Bg));
            dl->AddCircle(p(k, y), U(3.6f), col, 0, t);
        }
        break;
    case 7: // help: a question mark
        dl->AddCircle(p(0, 0), U(h), col, 0, t);
        dl->AddBezierCubic(p(-h * 0.35f, -h * 0.25f), p(-h * 0.35f, -h * 0.75f), p(h * 0.4f, -h * 0.75f), p(h * 0.25f, -h * 0.15f),
                           col, t);
        dl->AddLine(p(h * 0.25f, -h * 0.15f), p(0, h * 0.15f), col, t);
        dl->AddCircleFilled(p(0, h * 0.5f), U(2.f), col);
        break;
    case 8: // info
        dl->AddCircle(p(0, 0), U(h), col, 0, t);
        dl->AddLine(p(0, -h * 0.05f), p(0, h * 0.5f), col, t);
        dl->AddCircleFilled(p(0, -h * 0.42f), U(2.f), col);
        break;
    case 9: // chevron
        dl->AddLine(p(-h * 0.25f, -h * 0.5f), p(h * 0.25f, 0), col, t);
        dl->AddLine(p(h * 0.25f, 0), p(-h * 0.25f, h * 0.5f), col, t);
        break;
    case 10: // gear
        dl->AddCircle(p(0, 0), U(h * 0.55f), col, 0, t);
        for (int i = 0; i < 8; i++)
        {
            const float a = i * 3.14159f / 4.f;
            dl->AddLine(p(cosf(a) * h * 0.6f, sinf(a) * h * 0.6f), p(cosf(a) * h, sinf(a) * h), col, t + U(1.f));
        }
        dl->AddCircle(p(0, 0), U(h * 0.22f), col, 0, t);
        break;
    }
}

// Status pill ("Loaded and active"...)
static void Pill(const char* text, Led l)
{
    const ImVec2 p = Q(ImGui::GetCursorScreenPos());
    const ImVec2 ts = Measure(fUi, 18.f, text);
    const ImVec2 q(p.x + ts.x + 46.f, p.y + 32.f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec4 c = LedColor(l);
    dl->AddRectFilled(P(p), P(q), Col(Mix(pal::Bg, c, 0.08f)), U(4.f));
    dl->AddRect(P(p), P(q), Col(c, 0.45f), U(4.f));
    LedAt(dl, ImVec2(p.x + 17.f, p.y + 16.f), 6.f, l);
    dl->AddText(fUi, U(18.f), P(p.x + 32.f, p.y + 6.f), Col(c), text);
    ImGui::Dummy(Sz(q.x - p.x, q.y - p.y));
}

// A section that folds (advanced options, diagnostics)
static bool Fold(const char* id, const char* title, bool* open, int icon, float w)
{
    const ImVec2 p = Q(ImGui::GetCursorScreenPos());
    if (ImGui::InvisibleButton(id, Sz(w, 50.f)))
        *open = !*open;
    PanelRect(p, ImVec2(p.x + w, p.y + 50.f), ImGui::IsItemHovered());
    Icon(icon, ImVec2(p.x + 30.f, p.y + 25.f), 22.f, Col(pal::Text2));
    Text(fUi, 20.f, ImVec2(p.x + 60.f, p.y + 13.f), pal::Text, title);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 c(p.x + w - 28.f, p.y + 25.f);
    if (*open)
    {
        dl->AddLine(P(c.x - 6, c.y - 3), P(c.x, c.y + 3), Col(pal::Text2), U(2.f));
        dl->AddLine(P(c.x, c.y + 3), P(c.x + 6, c.y - 3), Col(pal::Text2), U(2.f));
    }
    else
        Icon(9, c, 22.f, Col(pal::Text2));
    return *open;
}

// The palette over the controls ILION already has, drawn inside the panels of the new interface
static void PushContentStyle()
{
    const ImVec4 frame(0.07f, 0.082f, 0.075f, 1.f);
    const std::pair<ImGuiCol, ImVec4> colors[] = {
        { ImGuiCol_Text, pal::Text },
        { ImGuiCol_TextDisabled, pal::Text2 },
        { ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0) },
        { ImGuiCol_FrameBg, frame },
        { ImGuiCol_FrameBgHovered, pal::PanelHi },
        { ImGuiCol_FrameBgActive, Mix(pal::Panel, pal::Green, 0.15f) },
        { ImGuiCol_Border, pal::Line },
        { ImGuiCol_Button, frame },
        { ImGuiCol_ButtonHovered, pal::PanelHi },
        { ImGuiCol_ButtonActive, Mix(pal::Panel, pal::Green, 0.22f) },
        { ImGuiCol_Header, Mix(pal::Panel, pal::Green, 0.18f) },
        { ImGuiCol_HeaderHovered, Mix(pal::Panel, pal::Green, 0.12f) },
        { ImGuiCol_HeaderActive, Mix(pal::Panel, pal::Green, 0.25f) },
        { ImGuiCol_CheckMark, pal::Green },
        { ImGuiCol_SliderGrab, pal::Green },
        { ImGuiCol_SliderGrabActive, Mix(pal::Green, ImVec4(1, 1, 1, 1), 0.3f) },
        { ImGuiCol_Separator, pal::Line },
        { ImGuiCol_PopupBg, ImVec4(0.05f, 0.06f, 0.055f, 0.98f) },
        { ImGuiCol_ScrollbarBg, ImVec4(0, 0, 0, 0) },
        { ImGuiCol_ScrollbarGrab, pal::Line },
        { ImGuiCol_ScrollbarGrabHovered, Mix(pal::Line, pal::Green, 0.3f) },
        { ImGuiCol_PlotLines, pal::Green },
        { ImGuiCol_PlotHistogram, pal::Green },
        { ImGuiCol_TextSelectedBg, Mix(pal::Panel, pal::Green, 0.35f) },
    };

    for (const auto& [id, color] : colors)
        ImGui::PushStyleColor(id, Tone(color));

    // Sizes of the new interface: no small keys or cramped rows
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, Sz(10.f, 7.f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, Sz(10.f, 7.f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, Sz(8.f, 6.f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, Sz(14.f, 11.f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, U(4.f));
    ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, U(4.f));
    ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, U(14.f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, U(4.f));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, U(4.f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, U(10.f));
    ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, U(18.f));
}

static void PopContentStyle()
{
    ImGui::PopStyleVar(12);
    ImGui::PopStyleColor(24);
}

// Area that scrolls inside a panel, without its own background
static bool BeginArea(const char* id, ImVec2 a, ImVec2 b)
{
    ImGui::SetCursorScreenPos(P(a));
    return ImGui::BeginChild(id, Sz(b.x - a.x, b.y - a.y), ImGuiChildFlags_NavFlattened);
}

// The state of the last change, for a few seconds: applied, the upscaler created again, or waiting for a restart
static void ApplyState(ImVec2 p, float wrapWidth = 0.0f)
{
    if (ImGui::GetTime() - lastApplyAt > 6.0)
        return;

    const char* t = lastApply == Apply::Hot      ? Lx("Applied while playing", "Aplicado en caliente")
                    : lastApply == Apply::Reinit ? Lx("Applied: the upscaler is created again",
                                                      "Aplicado: reinicializando el escalador")
                                                 : Lx("Saved: needs a restart of the game", "Pendiente: requiere reiniciar el juego");
    const Led l = lastApply == Apply::Hot ? Led::Green : lastApply == Apply::Reinit ? Led::Yellow : Led::Orange;
    ImGui::SetCursorScreenPos(P(p));
    if (wrapWidth > 0.0f)
    {
        ImGui::PushFont(fUi, U(15.f));
        ImGui::PushStyleColor(ImGuiCol_Text, Col(lastApply == Apply::Hot ? pal::Green : pal::Yellow));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + U(wrapWidth));
        ImGui::TextWrapped("%s", t);
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::PopFont();
    }
    else
        Pill(t, l);
}

// ---------------------------------------------------------------------------------------------------------------------
// Sections
// ---------------------------------------------------------------------------------------------------------------------
struct Section
{
    const char* caps[2]; // EN ES
    const char* name[2];
    const char* sub[2];
    const char* tabs[3]; // tabs of the menu shown in it, by their label
};

// clang-format off
static const Section kSections[] = {
    { { "HOME", "INICIO" }, { "Home", "Inicio" },
      { "Summary of the game and of EVOLUTION-593's modules", "Resumen del juego y de los módulos de EVOLUTION-593" }, {} },
    { { "UPSCALING", "ESCALADO" }, { "Upscaling", "Escalado" },
      { "Choose the upscaling technology and set its options", "Selecciona la tecnología de escalado y configura sus opciones" },
      { "Upscaling" } },
    { { "FRAME GEN", "FRAME GEN" },
      { "Frame Generation", "Frame Generation" },
      { "Frame generation: EVOLUTION-593 or the game's own", "Generación de fotogramas: EVOLUTION-593 o la del juego" },
      { "Frame Gen" } },
    { { "LATENCY", "LATENCIA" }, { "Latency & FPS", "Latencia y FPS" },
      { "Limiter, low latency, regulator and V-Sync", "Limitador, baja latencia, regulador y V-Sync" },
      { "Latency & FPS" } },
    { { "IMAGE", "MEJORAS" },
      { "Graphics enhancements", "Mejoras gráficas" },
      { "Neural Rendering, ReShade and image adjustments", "Neural Rendering, ReShade y ajustes de imagen" },
      { "Neural Rendering", "Graphics" } },
    { { "OVERLAY", "OVERLAY" }, { "Overlay", "Overlay" },
      { "Performance overlay, sensors and benchmark", "Overlay de rendimiento, sensores y benchmark" },
      { "Overlay", "Benchmark" } },
    { { "PERSONAL", "PERSONAL" }, { "Personal", "Personal" },
      { "Interface scale, menu and keys", "Escala de la interfaz, menú y teclas" },
      { "Menu" } },
    { { "STATUS", "ESTADO" },
      { "Status & compatibility", "Estado y compatibilidad" },
      { "Read-only status, compatibility settings of the game and the log", "Estado de solo lectura, ajustes de compatibilidad del juego y registro" },
      { "Help / Status", "Compatibility" } },
};
// clang-format on

constexpr int kSectionCount = (int) std::size(kSections);
static int LangIndex()
{
    return Ilion::CurrentLang() == Ilion::Lang::ES ? 1 : 0;
}

static int section = 0;
static bool fgQuickHome = false; // ILION dev.67: RenderFgQuickControls drawn for the Home card
static int fgHomePart = 0;            // ILION dev.70: Home FG card, 0 everything, 1 the left zone's controls, 2 the states
static float fgHomeStatesWidth = 0.0f; // ILION dev.70: width of the states' block, measured when drawn
static int subTab[kSectionCount] = {};
static int upFamily = -1;      // family shown in the upscaling panel

// The family shown is the one that runs: it follows it when it changes (the menu can be opened before the game starts its
// upscaler). In between, the one picked in the list stays
static void FollowFamily(const UpscalerCatalog& catalog)
{
    static int followed = -1;
    if (catalog.current >= 0 && catalog.current != followed)
        upFamily = followed = catalog.current;
    if (upFamily < 0 || upFamily >= FamCount || !catalog.present[upFamily])
        upFamily = catalog.current >= 0 ? catalog.current : FamFsr4;
}

static int upFilter = 0;       // filter of the catalogue
static bool upAdvanced = false; // folds of the upscaling panel

// Family of the selector: badge, colour, where it comes from, filter of the catalogue (1 AMD, 2 NVIDIA, 3 Intel, 4 community)
struct FamilyLook
{
    const char* badge;
    ImVec4 tint;
    const char* subtitle;
    int filter;
};

static FamilyLook LookOf(int family)
{
    switch (family)
    {
    case FamFsr4:
        return { "F4", pal::Red, "AMD FidelityFX", 1 };
    case FamFsr31:
        return { "F3", pal::Orange, "AMD FidelityFX 3", 1 };
    case FamFsr2:
        return { "F2", ImVec4(0.80f, 0.30f, 0.42f, 1.f), "AMD FidelityFX 2", 1 };
    case FamXess:
        return { "XS", ImVec4(0.30f, 0.55f, 1.f, 1.f), "Intel Xe Super Sampling", 3 };
    case FamDlss4:
        return { "DL", ImVec4(0.46f, 0.80f, 0.20f, 1.f), "NVIDIA Deep Learning", 2 };
    case FamHelix:
        return { "HX", ImVec4(0.20f, 0.92f, 0.78f, 1.f), "lonewolf0622", 4 };
    default:
        return { "FX", pal::Text2, "FidelityFX API", 1 };
    }
}

// Best state of the upscalers of one family: 3 runs, 2 loaded, 1 chosen, 0 none
static int FamilyRank(const UpscalerCatalog& catalog, int family, const UpscalerVariant** best = nullptr)
{
    int rank = 0;
    for (const auto& v : catalog.variants)
    {
        if (v.family != family)
            continue;
        const int value = v.status.active ? 3 : v.status.loaded ? 2 : v.status.selected ? 1 : 0;
        if (best != nullptr && (*best == nullptr || value > rank))
            *best = &v;
        rank = (std::max)(rank, value);
    }

    // EVOLUTION-593: Ray Reconstruction is DLSS too, it said "chosen, not running yet" with it at work
    if (auto feature = State::Instance().currentFeature;
        family == FamDlss4 && feature != nullptr && feature->GetUpscalerType() == Upscaler::DLSSD && feature->FrameCount() > 0)
        rank = 3;

    return rank;
}

static void ShellLedAt(ImDrawList* dl, ImVec2 c, float r, Led l)
{
    IlionTheme::ShellLed(dl, c, r, Tone(LedColor(l)), l != Led::Off);
}

static Led LedOfRank(int rank) { return rank == 3 ? Led::Green : rank == 2 ? Led::Yellow : rank == 1 ? Led::Orange : Led::Off; }

// Scale of the window: the approved size (1600 x 1000) on a 1440p screen, larger in proportion above it, a larger share of
// a smaller screen; Menu Scale of the ini, when set, changes it in the same proportion as the classic menu
// optiscaler-renegado: the window can be resized from its lower right corner. Its own factor, so the overlay and the
// classic menu keep their size. Base and limit are those of the last ScaleFor
static float shellBaseScale = 1.0f;
static float shellMaxScale = 1.0f;

static float ScaleFor(const ImGuiIO& io, decltype(Config::Instance()) config)
{
    const float h = io.DisplaySize.y > 0 ? io.DisplaySize.y : 1080.0f;
    const float w = io.DisplaySize.x > 0 ? io.DisplaySize.x : 1920.0f;
    const float share = std::clamp(0.85f - (h - 1080.0f) / 360.0f * 0.15f, 0.70f, 0.85f);
    float s = (std::min)(h * share / H, w * 0.92f / W);

    if (config->MenuScale.has_value())
    {
        const float automatic = std::clamp(std::round((float) ((int) (h / 108.0f)) / 10.0f * 10.0f) / 10.0f, 0.5f, 2.0f);
        s *= config->MenuScale.value() / automatic;
    }

    shellMaxScale = std::clamp((std::min)(h * 0.97f / H, w * 0.98f / W), 0.4f, 3.0f);
    shellBaseScale = std::clamp(s, 0.4f, shellMaxScale);
    return std::clamp(shellBaseScale * config->MenuShellSize.value_or_default(), 0.4f, shellMaxScale);
}

// The grip in the lower right corner: drag to resize, double click for the normal size. Call just before End()
static void ResizeGrip(const ImGuiIO& io, decltype(Config::Instance()) config)
{
    const ImVec2 pos = ImGui::GetWindowPos();
    const ImVec2 size = ImGui::GetWindowSize();
    const float side = U(26.f);
    const ImVec2 corner(pos.x + size.x, pos.y + size.y);
    const ImVec2 cursor = ImGui::GetCursorScreenPos();

    ImGui::SetCursorScreenPos(ImVec2(corner.x - side, corner.y - side));
    ImGui::InvisibleButton("##ShellResize", ImVec2(side, side));
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();

    static ImVec2 startMouse, startSize;
    static float startScale = 1.0f;
    static bool changed = false;

    if (ImGui::IsItemActivated())
    {
        startMouse = io.MousePos;
        startSize = size;
        startScale = S;
    }

    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
    {
        config->MenuShellSize = 1.0f;
        changed = false;
        config->SaveMenuPreferences();
    }
    else if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f))
    {
        // How far the mouse went along the window's diagonal
        const float along = ((io.MousePos.x - startMouse.x) * startSize.x + (io.MousePos.y - startMouse.y) * startSize.y) /
                            (startSize.x * startSize.x + startSize.y * startSize.y);
        const float wanted = std::clamp(startScale * (1.0f + along), (std::min)(shellBaseScale * 0.5f, shellMaxScale),
                                        shellMaxScale);
        config->MenuShellSize = std::round(wanted / shellBaseScale * 100.0f) / 100.0f;
        changed = true;
    }

    if (ImGui::IsItemDeactivated() && changed)
    {
        changed = false;
        config->SaveMenuPreferences();
    }

    if (hovered || active)
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNWSE);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 colour = ImGui::GetColorU32(hovered || active ? ImVec4(0.72f, 1.0f, 0.1f, 1.0f)
                                                              : ImVec4(0.6f, 0.6f, 0.6f, 0.8f));

    for (int i = 1; i <= 3; ++i)
    {
        const float step = U(6.f) * i;
        dl->AddLine(ImVec2(corner.x - step, corner.y - U(3.f)), ImVec2(corner.x - U(3.f), corner.y - step), colour,
                    (std::max)(1.0f, U(2.f)));
    }

    ImGui::SetCursorScreenPos(cursor);
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
}
} // namespace IlionShell

// ---------------------------------------------------------------------------------------------------------------------
// ILION Advisor (misc/IlionAdvisor.h): its texts, its hold and the facts it is given
// ---------------------------------------------------------------------------------------------------------------------
namespace IlionShell
{
using IlionAdvisor::Note;

static const char* NoteText(Note n)
{
    switch (n)
    {
    case Note::NativeMeetsTarget:
        return Lx("Measured at native resolution: the FPS reach the target of your screen.", "Medido en resolución nativa: los FPS alcanzan el objetivo de tu pantalla.");
    case Note::NativeBelowTarget:
        return Lx("Measured at native resolution: the FPS stay below the target of your screen.", "Medido en resolución nativa: los FPS quedan por debajo del objetivo de tu pantalla.");
    case Note::NativeUnknownScaled:
        return Lx("An upscaler runs: these FPS are those of this setting, native performance is unknown.", "Hay un escalador activo: estos FPS son de esta configuración, el rendimiento nativo es desconocido.");
    case Note::NoStableSamples:
        return Lx("No stable FPS yet (loading, pause or the menu just opened).", "Aún no hay FPS estables (carga, pausa o menú recién abierto).");
    case Note::PrudentByResolution:
        return Lx("Prudent start chosen by the output resolution.", "Inicio prudente elegido por la resolución de salida.");
    case Note::ObservedHigh:
        return Lx("The FPS are well above the target: a higher quality mode has room.", "Los FPS superan bastante el objetivo: hay margen para un modo de más calidad.");
    case Note::ObservedLow:
        return Lx("The FPS stay below the target: a faster mode would help.", "Los FPS quedan por debajo del objetivo: ayudaría un modo más rápido.");
    case Note::PreferredForArch:
        return Lx("Usable here and the first choice for this GPU's architecture (rule, not a measurement).", "Utilizable aquí y primera opción para la arquitectura de esta GPU (regla, no medición).");
    case Note::OnlyUsableFamily:
        return Lx("The only upscaler usable here.", "El único escalador utilizable aquí.");
    case Note::NoUsableUpscaler:
        return Lx("No upscaler of EVOLUTION-593 is usable in this game.", "Ningún escalador de EVOLUTION-593 es utilizable en este juego.");
    case Note::Fsr4Int8Cost:
        return Lx("RDNA 3 runs FSR 4 through INT8 builds: better image, higher cost than FSR 3.1.", "RDNA 3 ejecuta FSR 4 con versiones INT8: mejor imagen, más coste que FSR 3.1.");
    case Note::FgNotEvaluated:
        return Lx("FG options not worked out yet in this session (open Frame Generation once).", "Opciones de FG aún no evaluadas en esta sesión (abre Frame Generation una vez).");
    case Note::FgNoOutput:
        return Lx("No FG output of OptiScaler is usable here.", "Ninguna salida de FG de OptiScaler es utilizable aquí.");
    case Note::FgNoBase:
        return Lx("The real (base) FPS are unknown: FG can't be judged yet.", "Los FPS reales (base) son desconocidos: aún no se puede valorar la FG.");
    case Note::FgBaseTooLow:
        return Lx("Base under 45 FPS: generated frames would add too much latency.", "Base por debajo de 45 FPS: los fotogramas generados añadirían demasiada latencia.");
    case Note::FgBaseBelow60:
        return Lx("Base between 45 and 60 FPS: FG off as a prudent start (latency).", "Base entre 45 y 60 FPS: FG desactivada como inicio prudente (latencia).");
    case Note::FgBaseOk:
        return Lx("Base of 60 FPS or more: FG can add smoothness with acceptable latency.", "Base de 60 FPS o más: la FG puede añadir fluidez con una latencia aceptable.");
    case Note::FgCappedByOutput:
        return Lx("Multiplier limited to what this FG output can generate.", "Multiplicador limitado a lo que esta salida de FG puede generar.");
    case Note::FgCappedByRefresh:
        return Lx("Multiplier lowered: more frames would pass the refresh rate of the screen (reference only).", "Multiplicador reducido: más fotogramas superarían la frecuencia de la pantalla (solo referencia).");
    case Note::FgCappedEstimatedBase:
        return Lx("Base FPS estimated (presented / multiplier): no more than x2 is suggested.", "FPS base estimados (presentados / multiplicador): no se sugiere más de x2.");
    case Note::FgUnstable:
        return Lx("Unsteady frame times: a higher multiplier would show it more.", "Tiempos de fotograma irregulares: un multiplicador mayor lo haría más visible.");
    case Note::FgMaxUnknown:
        return Lx("The output's maximum is known once it is loaded: x2 until then.", "El máximo de la salida se conoce al cargarla: x2 hasta entonces.");
    case Note::FgRefreshUnknown:
        return Lx("Refresh rate of the screen unknown.", "Frecuencia de la pantalla desconocida.");
    case Note::NrNotSupported:
        return Lx("Neural Rendering can't run on this GPU.", "Neural Rendering no puede ejecutarse en esta GPU.");
    case Note::NrNotReady:
        return Lx("No NR runtime ready, or a restart is pending.", "Ningún motor NR listo, o hay un reinicio pendiente.");
    case Note::NrNoBase:
        return Lx("Base FPS unknown: NR can't be judged yet.", "FPS base desconocidos: aún no se puede valorar NR.");
    case Note::NrHeadroom:
        return Lx("Base of 75 FPS or more: there is room for the model's cost.", "Base de 75 FPS o más: hay margen para el coste del modelo.");
    case Note::NrNoHeadroom:
        return Lx("Base under 75 FPS: the model's cost would be felt.", "Base por debajo de 75 FPS: el coste del modelo se notaría.");
    case Note::LatencyAutomatic:
        return Lx("Intelligent activation picks the compatible technology (Reflex, Anti-Lag 2, XeLL, LatencyFleX).",
                  "La activación inteligente elige la tecnología compatible (Reflex, Anti-Lag 2, XeLL, LatencyFleX).");
    case Note::LatencyXeFgUsesXeLL:
        return Lx("With XeFG, XeLL owns latency (Reflex is not used).", "Con XeFG, la latencia la lleva XeLL (Reflex no se usa).");
    }
    return "";
}

static bool NoteIsWarning(Note n)
{
    return n == Note::Fsr4Int8Cost || n == Note::FgUnstable || n == Note::FgCappedEstimatedBase || n == Note::FgMaxUnknown ||
           n == Note::FgRefreshUnknown || n == Note::NoStableSamples || n == Note::FgNotEvaluated || n == Note::NativeUnknownScaled;
}

static const char* QualityText(IlionAdvisor::Quality q)
{
    switch (q)
    {
    case IlionAdvisor::Quality::NativeAA:
        return Lx("Native AA", "AA nativo");
    case IlionAdvisor::Quality::Quality:
        return Lx("Quality", "Calidad");
    case IlionAdvisor::Quality::Balanced:
        return Lx("Balanced", "Equilibrado");
    default:
        return Lx("Performance", "Rendimiento");
    }
}

static const char* LevelText(IlionAdvisor::Level l)
{
    return l == IlionAdvisor::Level::Verified ? Lx("verified", "verificado")
           : l == IlionAdvisor::Level::Estimate ? Lx("estimate", "estimación")
                                                : Lx("insufficient data", "datos insuficientes");
}

static ImVec4 LevelColour(IlionAdvisor::Level l)
{
    return l == IlionAdvisor::Level::Verified ? pal::Green : l == IlionAdvisor::Level::Estimate ? pal::Yellow : pal::Orange;
}

static const char* FgOutName(int o)
{
    return o == IlionAdvisor::XeFG ? "XeFG" : o == IlionAdvisor::FsrFG ? "EVOLUTION-593" : o == IlionAdvisor::Dlssg ? "DLSSG" : "-";
}

// Refresh rate of the monitor that shows the game, read again only when the window moves to another monitor
static double RefreshHz(HWND window)
{
    static HMONITOR lastMonitor = nullptr;
    static double lastHz = 0.0;
    HMONITOR monitor = window != nullptr ? MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST) : nullptr;
    if (monitor == nullptr)
        return 0.0;
    if (monitor != lastMonitor)
    {
        lastMonitor = monitor;
        lastHz = 0.0;
        MONITORINFOEXW info {};
        info.cbSize = sizeof(info);
        if (GetMonitorInfoW(monitor, &info))
        {
            DEVMODEW mode {};
            mode.dmSize = sizeof(mode);
            if (EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1)
                lastHz = (double) mode.dmDisplayFrequency;
        }
    }
    return lastHz;
}

// The suggestion shown and the one waiting to hold for kHoldSeconds
static IlionAdvisor::Advice advShown;
static bool advHasShown = false;
static int advPending = -1;
static double advPendingSince = 0.0;
static double advLastRun = -10.0;
static IlionAdvisor::Facts advFacts;
} // namespace IlionShell

// ILION AL DÍA + ILION TERMINAL: the box of Home that ILION Advisor used
#include "ilion_home_panel.inl"

// ILION dev.60: FG on/off, the multiplier of the loaded output and what is chosen, loaded and active. The same in Home
// and next to the selection of the Frame Gen module; on/off is the FG key's own function
void MenuCommon::RenderFgQuickControls(RenderMenuContext& ctx)
{
    using namespace IlionShell;
    auto& state = ctx.state;
    auto config = ctx.config;
    auto fg = state.CurrentFG();
    const bool running = fg != nullptr && fg->IsActive() && !fg->IsPaused();
    const bool homeLayout = fgQuickHome; // ILION dev.67: the Home card's own arrangement (Generation keeps its own)

    // ILION: who generates and how sure it is (IlionDynamicMfg): ILION's own output, or the game's DLSSG through a
    // replacement such as DLSS Enabler (NvngxFG: no output of ILION, so currentFG stays empty)
    const auto fgStatus = IlionDynamicMfg::Get();
    const bool externalFg = fgStatus.provider == IlionDynamicMfg::Provider::DlssgGame && state.activeFgOutput == FGOutput::NoFG;

    // On / off, the FG key's own function. For the game's DLSSG (external) it turns that DLSSG off / back to the
    // game's own choice through Streamline, as "Override DLSSG Ratio" does
    const auto drawSwitch = [&](const char* label)
    {
        if (externalFg)
        {
            bool on = fgStatus.gen == IlionDynamicMfg::Gen::Detected || fgStatus.gen == IlionDynamicMfg::Gen::Confirmed;
            ImGui::BeginDisabled(!StreamlineHooks::isDlssgHooked());
            if (IlionTheme::Checkbox(label, &on))
            {
                if (on)
                    config->FGDLSSGOverrideInterpolationCount.reset(); // the game's own choice again
                else
                    config->FGDLSSGOverrideInterpolationCount = 0;     // DLSSG off through Streamline
                StreamlineHooks::requestDlssgOptionsUpdate(on ? "FG on (game's choice)" : "FG off");
            }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                WrappedTooltip("%s", Lx("The game's DLSSG generates (external FG): off asks Streamline for no frame generation, on gives the game's choice back.",
                                        "La FG la genera el DLSSG del juego (FG externa): apagar pide a Streamline que no genere; encender devuelve la elección del juego."));
            return;
        }

        bool on = config->IsFGEnabled();
        ImGui::BeginDisabled(!CanToggleFrameGeneration(state));
        if (IlionTheme::Checkbox(label, &on))
            ToggleFrameGeneration(state, config);
        ImGui::EndDisabled();
    };

    // Multiplier: only with an output loaded, up to what it can generate
    const bool ours = fg != nullptr && state.activeFgOutput == FGOutput::FSRFG;
    const auto drawMultiplier = [&](float width, const char* label, bool shortNote)
    {
        if (ours) // X2, X3 or X4 is chosen above, with the generator, and "Generating" says what it makes now
            return;
        if (fg != nullptr && (state.activeFgOutput == FGOutput::XeFG || state.activeFgOutput == FGOutput::DLSSG))
        {
            ImGui::SetNextItemWidth(width);
            if (state.activeFgOutput == FGOutput::XeFG)
                RenderFGModeCombo(ctx, label, fg->GetMaxInterpolationCount(), &config->FGXeFGInterpolationCount);
            else if (state.activeFgOutput == FGOutput::DLSSG)
                RenderFGModeCombo(ctx, label, fg->GetMaxInterpolationCount(), &config->FGDLSSGInterpolationCount);
        }
        else if (externalFg)
        {
            // The game's DLSSG (DLSS Enabler...): its multiplier is the "Override DLSSG Ratio" setting (Game = the
            // game's own choice); the preview shows what it generates now
            const int limit = IlionDynamicMfg::MaxCountLimit();
            const bool overridden = config->FGDLSSGOverrideInterpolationCount.has_value() &&
                                    config->FGDLSSGOverrideInterpolationCount.value() > 0;
            // ILION 1.5.0: with ILION's dynamic MFG the list sets the maximum and the controller picks the count under
            // it, so the closed combo shows that maximum (the count applied is in the states below); it showed the
            // applied count before, and choosing 4X while it kept showing 2X looked like the choice didn't work
            const bool ilionDynamic = IlionDynamicMfg::ExternalDynamicMode() == IlionDynamicMfg::ExternalMode::Ilion;
            const std::string preview = ilionDynamic ? StrFmt(Lx("Max %dX", "Máx. %dX"), IlionDynamicMfg::MaxCount() + 1)
                                        : FrameLimit::fillingFrames() ? FgTimes(nullptr) : fgStatus.multiplier > 0 ? StrFmt("%dX", fgStatus.multiplier)
                                        : overridden ? StrFmt("%dX", config->FGDLSSGOverrideInterpolationCount.value() + 1)
                                                     : std::string(Lx("Game", "Juego"));
            ImGui::SetNextItemWidth(width);
            ImGui::BeginDisabled(limit < 1);
            if (IlionTheme::BeginCombo(label, preview.c_str()))
            {
                if (ImGui::Selectable(Lx("Game", "Juego"), !overridden))
                {
                    config->FGDLSSGOverrideInterpolationCount.reset();
                    StreamlineHooks::requestDlssgOptionsUpdate("multiplier: game's choice");
                }
                // ILION v1.3.1 RC3: whether each count is the one set, read from the setting itself for every item.
                // "Game" above may have just emptied it in this same frame: the "overridden" taken before the list
                // was stale, and value() of the empty optional threw std::bad_optional_access on the present thread
                // of sl.dlss_g, which ended the game (abort, "2X" -> "Game" with DLSS Enabler)
                const auto& overrideCount = config->FGDLSSGOverrideInterpolationCount;
                for (int count = 1; count <= limit; ++count)
                    if (ImGui::Selectable(StrFmt("%dX", count + 1).c_str(),
                                          overrideCount.has_value() && overrideCount.value() == count))
                        IlionDynamicMfg::SetMaxCount(count);
                ImGui::EndCombo();
            }
            ImGui::EndDisabled();
            if (ilionDynamic && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                WrappedTooltip("%s", (fgStatus.multiplier > 0
                                          ? StrFmt(Lx("EVOLUTION-593's dynamic MFG: this is the most it may use; it applies %dX now to hold the target.",
                                                      "MFG dinámico de EVOLUTION-593: esto es lo máximo que puede usar; ahora aplica %dX para mantener el objetivo."),
                                                   fgStatus.multiplier)
                                          : std::string(Lx("EVOLUTION-593's dynamic MFG: this is the most it may use.",
                                                           "MFG dinámico de EVOLUTION-593: esto es lo máximo que puede usar.")))
                                         .c_str());
        }
        else
        {
            const char* note = Lx("Multiplier: once an FG output is loaded", "Multiplicador: con una salida de FG cargada");
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", shortNote ? Lx("Multiplier: -", "Multiplicador: -") : note);
            if (shortNote && ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", note);
        }
    };

    // Chosen, loaded, generating and Streamline FG: labels in one column, their values starting at the same place
    const char* names[4] = { Lx("Chosen:", "Elegido:"), Lx("Loaded:", "Cargado:"),
                             Lx("Generating:", "Generando:"), "Streamline FG:" };
    float labelWidth = 0.0f;
    // ILION: Home's card measures only the labels it draws («Streamline FG:» only with its row), so the
    // values sit next to «Elegido / Cargado / Generando» instead of far to the right
    const bool tightStates = homeLayout;
    const bool streamlineRow = state.currentFGSwapchain != nullptr && state.activeFgInput == FGInput::DLSSG;
    for (int n = 0; n < 4; n++)
        if (!tightStates || n < 3 || streamlineRow)
            labelWidth = (std::max)(labelWidth, ImGui::CalcTextSize(names[n]).x);

    const auto row = [&](Led led, const char* name, const std::string& value)
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float h = ImGui::GetTextLineHeight();
        ShellLedAt(ImGui::GetWindowDrawList(), ImVec2(p.x + h * 0.5f, p.y + h * 0.5f), h * 0.22f, led);
        ImGui::Dummy(ImVec2(h, h));
        ImGui::SameLine(0, U(6));
        ImGui::TextColored(Tone(pal::Text2), "%s", name);
        // ILION: the values' column in screen coordinates. SameLine(GetCursorPosX() + n) counted the offset of a table
        // column twice (SameLine adds ColumnsOffset to a position that already holds it): in a column away from the
        // window's left edge the values ran off to the right edge and were cut. They wrap inside their column now
        ImGui::SameLine();
        ImGui::SetCursorScreenPos(ImVec2(p.x + h + U(6) + labelWidth + (tightStates ? U(6) : U(10)), ImGui::GetCursorScreenPos().y));
        if (tightStates)
        {
            // Wrapped a little inside the card's edge, never against it
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + (std::max)(ImGui::GetContentRegionAvail().x - U(8), U(40)));
            ImGui::TextWrapped("%s", value.c_str());
            ImGui::PopTextWrapPos();
        }
        else
            ImGui::TextWrapped("%s", value.c_str());
    };

    // EVOLUTION-593: ours or the game's, by name
    const auto generatorName = [&](RenSolutions::Generator generator) -> std::string
    {
        return generator == RenSolutions::Generator::Evo ? "EVOLUTION-593" : Lx("the game's own", "el del juego");
    };
    const std::string chosen = generatorName(RenSolutions::Chosen());
    const std::string loaded = RenSafeStart::Blocked() ? std::string(Tr("Off")) : generatorName(RenSolutions::Running());
    // The game's DLSSG through a replacement: ILION has no output of its own, the input is what must match
    const bool same = externalFg ? config->FGInput.value_or_default() == state.activeFgInput
                                 : config->FGOutput.value_or_default() == state.activeFgOutput && config->FGInput.value_or_default() == state.activeFgInput;

    std::string active = Tr("Off");
    Led activeLed = Led::Off;
    if (running)
    {
        const unsigned multiplier = (unsigned) fg->GetInterpolatedFrameCount() + 1;
        std::string name = fg->Name();
        const std::string suffix = StrFmt(" %ux", multiplier);
        if (name.ends_with(suffix))
            name.erase(name.size() - suffix.size());
        active = StrFmt("%s %s", name.c_str(), FgTimes(fg).c_str());
        activeLed = Led::Green;
    }
    else if (externalFg)
    {
        // The game's DLSSG: confirmed when its backend reports presented frames, detected when it evaluates with
        // frames to generate, unknown while a replacement is loaded and nothing tells
        if (fgStatus.backendError)
        {
            // ILION v1.4.0: the replacement can't generate (XeMFG XMX: its XeFG context failed)
            active = StrFmt("%s: %s", fgStatus.name, Lx("error, not generating", "error, no genera"));
            activeLed = Led::Red;
        }
        else if (fgStatus.gen == IlionDynamicMfg::Gen::Confirmed || fgStatus.gen == IlionDynamicMfg::Gen::Detected)
        {
            const bool confirmed = fgStatus.gen == IlionDynamicMfg::Gen::Confirmed;
            active = StrFmt("%s %dx (%s)", fgStatus.name, fgStatus.multiplier,
                            confirmed ? Lx("confirmed", "confirmado")
                                      : Lx("detected", "detectado"));
            activeLed = confirmed ? Led::Green : Led::Yellow;
        }
        else if (fgStatus.gen == IlionDynamicMfg::Gen::Unknown)
        {
            active = StrFmt("%s ?", fgStatus.name);
        }
    }

    const char* pendingNote = Lx("The choice is not the one loaded yet: it applies when OptiScaler creates the FG again (in some games, after a restart).",
                                 "La elección aún no es la cargada: se aplica cuando OptiScaler vuelve a crear la FG (en algunos juegos, tras reiniciar).");

    const auto drawStates = [&]()
    {
        row(Led::Off, names[0], chosen);
        row(same ? Led::Green : Led::Orange, names[1], loaded);
        if (!same && ImGui::IsItemHovered())
            WrappedTooltip("%s", pendingNote);
        row(activeLed, names[2], active);

        // Streamline FG (DLSSG of the game as input): its state, read the same way as its card of the classic menu
        if (state.currentFGSwapchain != nullptr && state.activeFgInput == FGInput::DLSSG)
        {
            if (!ReflexHooks::isReflexHooked())
                row(Led::Red, names[3], Tr("Reflex not hooked"));
            else if ((state.fgLastFrame - state.dlssgLastFrame) < 3)
                row(fg != nullptr && fg->IsActive() ? Led::Green : Led::Orange, names[3], fg != nullptr && fg->IsActive() ? Tr("ON") : Tr("ACTIVATE FG"));
            else if (homeLayout)
            {
                row(Led::Off, names[3], Tr("OFF"));
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s", Lx("Select DLSS Frame Generation in the game", "Elige DLSS Frame Generation en el juego"));
            }
            else
                row(Led::Off, names[3], std::string(Tr("OFF")) + "  ·  " + Lx("select DLSS Frame Generation in the game", "elige DLSS Frame Generation en el juego"));
        }
    };


    if (homeLayout)
    {
        // Home (ILION dev.70): the card is split by the caller into two table columns that start on the same row.
        // Part 1 draws the left zone's controls, part 2 the states in the right column, part 0 both when the card is
        // too narrow for two zones
        float selectorLabel = 0.0f;
        for (const char* label : { "FG Input", "FG Output", "FG Nvngx", "FG Nvngx Replacement" })
            selectorLabel = (std::max)(selectorLabel, ImGui::CalcTextSize(Tr(label)).x);
        selectorLabel += ImGui::GetStyle().ItemInnerSpacing.x * 2.0f;
        const float width = fgHomeComboWidth > 0.0f ? fgHomeComboWidth : FgSelectorWidth(selectorLabel);

        // The states' block: pilot, label column and the longest value shown now (dev.71: not the longest possible)
        const float h = ImGui::GetTextLineHeight();
        float valueWidth = (std::max)({ ImGui::CalcTextSize(chosen.c_str()).x, ImGui::CalcTextSize(loaded.c_str()).x, ImGui::CalcTextSize(active.c_str()).x });
        if (state.currentFGSwapchain != nullptr && state.activeFgInput == FGInput::DLSSG)
        {
            const char* streamlineNow = !ReflexHooks::isReflexHooked()                     ? Tr("Reflex not hooked")
                                        : (state.fgLastFrame - state.dlssgLastFrame) >= 3 ? Tr("OFF")
                                        : fg != nullptr && fg->IsActive()                  ? Tr("ON")
                                                                                           : Tr("ACTIVATE FG");
            valueWidth = (std::max)(valueWidth, ImGui::CalcTextSize(streamlineNow).x);
        }
        const float blockWidth = std::ceil(h + U(6) + labelWidth + U(10) + valueWidth);
        fgHomeStatesWidth = blockWidth;

        if (fgHomePart == 2 && fgHomeLabelsAbove)
        {
            // ILION 1.5 beta 8: the states under a heading level with the selectors' one, a little air between rows
            ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset = 0.0f;
            ImGui::TextDisabled("%s", Lx("State", "Estado"));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, ImGui::GetStyle().ItemSpacing.y + U(2)));
            drawStates();
            ImGui::PopStyleVar();
            return;
        }

        if (fgHomePart == 1 && fgHomeLabelsAbove)
        {
            // The multiplier (named above, like the selectors) and the switch on one row
            const bool multiplierCombo = externalFg;
            if (multiplierCombo)
                ImGui::TextDisabled("%s", Lx("Multiplier", "Multiplicador"));
            // The switch's real width (the toggle is wider than a frame) and a margin from the right zone
            const char* switchLabel = Lx("On###QuickFg", "Activada###QuickFg");
            const float switchWidth = CheckboxWidth(switchLabel) + U(8);
            drawMultiplier((std::max)(U(70), ImGui::GetContentRegionAvail().x - switchWidth - U(16)), "##HomeMult", true);
            if (!ours)
                ImGui::SameLine(0.0f, U(16));
            drawSwitch(switchLabel);
            // "not loaded yet": the pilot of "Loaded" tells it, its explanation is in that row's tooltip
            return;
        }

        if (fgHomePart == 2)
        {
            // Against the card's right edge: the column can be a frame behind a change of width
            const float indent = (std::max)(0.0f, ImGui::GetContentRegionAvail().x - blockWidth);
            if (indent > 0.0f)
                ImGui::Indent(indent);
            drawStates();
            if (indent > 0.0f)
                ImGui::Unindent(indent);
            return;
        }

        const ImVec2 leftStart = ImGui::GetCursorScreenPos();
        const float contentRight = leftStart.x + ImGui::GetContentRegionAvail().x;

        drawMultiplier(width, "##HomeMult", true);
        drawSwitch(Lx("On###QuickFg", "Activada###QuickFg"));
        if (!same)
        {
            ImGui::TextColored(Tone(pal::Orange), "%s", Lx("Chosen FG not loaded yet", "FG elegida aún sin cargar"));
            if (ImGui::IsItemHovered())
                WrappedTooltip("%s", pendingNote);
        }

        if (fgHomePart == 1)
            return;

        // Narrow card (sidebar expanded, big scale): the states beside the multiplier and "On" when they leave room,
        // else under them. Never over the selectors
        const float leftBottom = ImGui::GetCursorScreenPos().y;
        const float statesX = contentRight - blockWidth - U(8);
        if (statesX >= leftStart.x + width + U(16))
        {
            ImGui::SetCursorScreenPos(ImVec2(statesX, leftStart.y));
            ImGui::BeginGroup();
            drawStates();
            ImGui::EndGroup();
            const float rightBottom = ImGui::GetItemRectMax().y + ImGui::GetStyle().ItemSpacing.y;
            ImGui::SetCursorScreenPos(ImVec2(leftStart.x, (std::max)(leftBottom, rightBottom)));
            ImGui::Dummy(ImVec2(0.0f, 0.0f));
        }
        else
            drawStates();
        return;
    }

    // Frame Gen > Generation: as approved (switch and multiplier on one row, the states under them)
    drawSwitch(Lx("Frame generation on###QuickFg", "Generación activada###QuickFg"));
    if (!ours)
        ImGui::SameLine(0, U(24));
    drawMultiplier(U(130), "Frame Gen##QuickMult", false);

    // Chosen, loaded and active, apart, a little below the switch row
    ImGui::Dummy(Sz(0.f, 5.f));
    drawStates();
    if (!same)
        TextWrappedColored(Tone(pal::Orange), "%s", pendingNote);

    // ILION v1.4.0 R2: Radeon Anti-Lag switched on in Adrenalin was seen to break frame pacing with frame generation.
    // Only a notice: ILION doesn't read or change the driver's setting
    if (IdentifyGpu::getPrimaryGpu().vendorId == VendorId::AMD)
    {
        ImGui::Dummy(Sz(0.f, 4.f));
        TextWrappedColored(Tone(pal::Dim), "%s",
                           Lx("AMD Anti-Lag switched on in Adrenalin can cause stutter and frame pacing problems with Frame Generation. "
                              "Switching it off is recommended.",
                              "AMD Anti-Lag activado desde Adrenalin puede provocar tirones y problemas de frame pacing con Frame "
                              "Generation. Se recomienda desactivarlo."));
    }
}

void MenuCommon::RenderIlionShell(RenderMenuContext& ctx)
{
    using namespace IlionShell;
    auto& state = ctx.state;
    auto config = ctx.config;
    auto& io = ctx.io;
    IFeature* feature = ctx.currentFeature;

    AdvanceReShadePanel();

    S = ScaleFor(io, config);
    const bool sputnik = UiSputnik(config); // ILION v1.4.1.1: the SPUTNIK presentation
    IlionTheme::SetShellTheme(ShellPaletteIndex(config)); // EVO-593, Industrial or Clean Olive

    // The controls of the menu take the look of the new interface while it draws, in its single mode
    struct ShellScope
    {
        ShellScope()
        {
            IlionTheme::shell = true;
            shellActive = true;
        }
        ~ShellScope()
        {
            IlionTheme::shell = false;
            shellActive = false;
        }
    } shellScope;
    fUi = IlionTheme::modernFont != nullptr ? IlionTheme::modernFont : ImGui::GetFont();
    fBrand = IlionTheme::crtTitleFont != nullptr ? IlionTheme::crtTitleFont : fUi;
    const int li = LangIndex();

    size_t tabCount = 0;
    const MenuTab* tabs = MenuTabs(tabCount);

    const auto tabIndex = [&](const char* label)
    {
        for (int i = 0; i < (int) tabCount; i++)
        {
            if (strcmp(tabs[i].label, label) == 0)
                return i;
        }
        return -1;
    };

    // The same rules as the classic sidebar: some tabs are hidden
    const auto tabVisible = [&](int i)
    {
        if (i < 0)
            return false;
        return tabs[i].visible == nullptr || tabs[i].visible(ctx);
    };

    // Sub-sections of the modules: a tab of the menu and the layout the new interface gives it --------------------
    // clang-format off
    // Streamline FG's state is a line of the FG control card (its own card made the column scroll for one line)
    // ILION: two balanced columns. Left, what is set: the selection with its control, then the Dynamic MFG controls.
    // Right, what it does and the options: the two screens, the Dynamic MFG state with the UI and advanced settings folded
    // in it ("@fg_state", no card of their own any more), then each provider's own settings
    static const ShellLayout lFrameGen { { "fg_selection", "@fg_quick", "fg_dynamic" },
                                         { "@fg_instruments", "@fg_state", "fg_fsrfg", "fg_hudfix", "fg_fsrfg_inputs" } };
    static const ShellLayout lLatency { { "framerate", "vsync", "low_latency" },
                                        { "ilion_latency", "ilion_regulator", "@latency_combined" }, false, true };
    static const ShellLayout lImage { { "evo_smooth", "gfx_color", "gfx_advanced" }, { "sharpness", "mipmap", "anisotropy" } };
    static const ShellLayout lReShade { { "reshade", "@reshade_manage" }, {} };
    static const ShellLayout lCompare { { "@compare_info", "gfx_compare" }, {} };
    static const ShellLayout lOverlay { { "fps_overlay" }, {} };
    static const ShellLayout lBenchmark { { "benchmark" }, {} };
    static const ShellLayout lMenu { { "menu_scale" }, { "keybinds" } };
    static const ShellLayout lStatus { { "status_summary", "@fg_status", "@nr_status", "status_system", "status_init" },
                                       { "@upscaler_diag", "@latency_report", "status_detected", "status_hooks" } };
    static const ShellLayout lCompat { { "init_flags", "fsr_common", "upscaler_inputs", "shaders_limits" },
                                       { "spoofing", "plugins", "barriers", "root_signatures" }, true };
    static const ShellLayout lLog { { "logging" }, {}, true };

    struct Sub
    {
        int section;
        const char* name[2];
        const char* tab;
        const ShellLayout* layout;
        int flow; // 0: the layout; -1: the cards split at half height; n: the right column starts at the card n
    };

    static const Sub subs[] = {
        { 2, { "Generation", "Generación" }, "Frame Gen", &lFrameGen, 0 },
        { 3, { "Latency & FPS", "Latencia y FPS" }, "Latency & FPS", &lLatency, 0 },
        { 4, { "Image", "Imagen" }, "Graphics", &lImage, 0 },
        { 4, { "Neural Rendering", "Neural Rendering" }, "Neural Rendering", nullptr, 2 },
        // ILION 1.5.0: OpenRR, only in Industrial Full (its tab is hidden elsewhere). One card a column, no scrollbar:
        // left the settings and the state, right the guides and the advanced execution
        { 4, { "Ray Reconstruction", "Ray Reconstruction" }, "Ray Reconstruction", nullptr, 1 },
        { 4, { "ReShade", "ReShade" }, "Graphics", &lReShade, 0 },
        { 4, { "Comparison", "Comparación" }, "Graphics", &lCompare, 0 },
        { 5, { "Overlay", "Overlay" }, "Overlay", &lOverlay, 0 },
        { 5, { "Benchmark", "Benchmark" }, "Benchmark", &lBenchmark, 0 },
        { 6, { "Appearance and menu", "Apariencia y menú" }, "Menu", &lMenu, 0 },
        { 7, { "Status", "Estado" }, "Help / Status", &lStatus, 0 },
        { 7, { "Compatibility", "Compatibilidad" }, "Compatibility", &lCompat, 0 },
        { 7, { "Log", "Registro" }, "Help / Status", &lLog, 0 },
    };
    // clang-format on
    constexpr int subCount = (int) std::size(subs);
    constexpr int subReShade = 5, subCompare = 6, subBenchmark = 8; // places in the list above

    // A tab asked for by another part of the menu: the first sub-section that shows it
    if (requestedMenuTab != nullptr)
    {
        if (strcmp(requestedMenuTab, "Upscaling") == 0)
            section = 1;

        for (int k = 0; k < subCount; k++)
        {
            if (strcmp(subs[k].tab, requestedMenuTab) == 0)
            {
                section = subs[k].section;
                subTab[section] = k;
                break;
            }
        }

        requestedMenuTab = nullptr;
    }


    // Window -------------------------------------------------------------------------------------------------------
    // ILION dev.73: EVO MINI has its own size; the window is centred again when the presentation changes
    static int lastPresentation = -1;
    const int presentation = sputnik ? 1 : 0;
    const bool presentationChanged = lastPresentation != -1 && lastPresentation != presentation;
    lastPresentation = presentation;
    const ImVec2 size = sputnik ? Sz(kSputnikW, sputnikH) : Sz(W, H);
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), presentationChanged ? ImGuiCond_Always : ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, U(6.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, Tone(pal::Bg));
    ImGui::PushStyleColor(ImGuiCol_Border, Tone(pal::Line));

    const bool open = ImGui::Begin("EVOLUTION-593###IlionShell", nullptr,
                                   ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                                       ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar(3);

    if (!open)
    {
        ImGui::End();
        ImGui::PopStyleColor(2);
        return;
    }

    // Moved by the user: kept on the screen
    {
        const ImVec2 pos = ImGui::GetWindowPos();
        const ImVec2 fixed(std::clamp(pos.x, 0.0f, (std::max)(0.0f, io.DisplaySize.x - size.x)),
                           std::clamp(pos.y, 0.0f, (std::max)(0.0f, io.DisplaySize.y - size.y)));
        if (fixed.x != pos.x || fixed.y != pos.y)
            ImGui::SetWindowPos(fixed);
    }

    O = ImGui::GetWindowPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // EVOLUTION-593: the whole face of the window is one sheet of worn green metal
    if (IlionTheme::shellEvo)
    {
        const ImVec2 ws = ImGui::GetWindowSize();
        EvoSkin::Metal(dl, O, ImVec2(O.x + ws.x, O.y + ws.y), S, U(6.0f), 0, 1);
    }

    // States read once for the sidebar, the cards and the top strip ------------------------------------------------
    const bool upscalerOn = feature != nullptr && feature->IsInited() && !feature->IsFrozen();
    const bool upscalerIdle = feature != nullptr && feature->IsInited() && feature->IsFrozen();

    std::string fgText = Tr("Off");
    Led fgLed = Led::Off;
    {
        auto fg = state.CurrentFG();
        if (fg != nullptr && fg->IsActive() && !fg->IsPaused())
        {
            const unsigned multiplier = (unsigned) fg->GetInterpolatedFrameCount() + 1;
            std::string fgName = fg->Name();
            const std::string suffix = StrFmt(" %ux", multiplier);
            if (fgName.ends_with(suffix))
                fgName.erase(fgName.size() - suffix.size());
            fgText = StrFmt("%s %s", fgName.c_str(), FgTimes(fg).c_str());
            fgLed = Led::Green;
        }
        else
        {
            const auto external = GetExternalFgStatus(state.DlssgDetectedInterpolationCount(), state.activeFgNvngx,
                                                      state.swapchainApi == DX12);
            if (external.kind == ExternalFgStatus::Kind::Active)
            {
                fgText = external.text;
                fgLed = Led::Green;
            }
            else if (external.kind == ExternalFgStatus::Kind::Unknown)
            {
                fgText = external.text;
                fgLed = Led::Yellow;
            }
        }
    }

    const bool fakenvapiInUse = true; // ILION 1.5: the low latency output runs with or without fakenvapi as main nvapi
    const char* latencyTech = fakenvapiInUse ? IlionLatency::TechName(InputCommon::active_output()) : nullptr;
    const bool latencyOn = latencyTech != nullptr && (InputCommon::active_output() != LowLatencyMode::None);
    const float fpsLimit = config->FramerateLimit.value_or_default();

    const bool nrEnabled = NrSwitchedOn(*config);
    const bool nrRunning = NrSwitchStateNow().active;
    // ILION 1.5.0: OpenRR running lights Mejoras too (Industrial Full only)
    const bool rrRunning = OpenRrUiAllowed(config) && IlionOpenRr::Loaded() && IlionOpenRr::RrRunning(IlionOpenRr::Get().telemetry);

    const Led sectionLed[kSectionCount] = {
        Led::Off,
        upscalerOn ? Led::Green : upscalerIdle ? Led::Yellow : Led::Off,
        fgLed,
        latencyOn || fpsLimit > 0.0f ? Led::Green : Led::Off,
        nrRunning || rrRunning ? Led::Green : nrEnabled ? Led::Yellow : Led::Off,
        config->ShowFps.value_or_default() ? Led::Green : Led::Off,
        Led::Off,
        Led::Off,
    };

    // ILION dev.72: ILION Advisor's parts as functions of the shell, so another presentation can show them. Each one is
    // called where its code was, in the same order: the facts are gathered once a second as before, nothing twice
    // The facts and the held suggestion (advFacts, advShown)
    const auto advisorUpdate = [&]()
    {
        if (ImGui::GetTime() - advLastRun >= 1.0)
        {
            advLastRun = ImGui::GetTime();
            IlionAdvisor::Facts f;
            const auto& gpu = IdentifyGpu::getPrimaryGpu();
            f.vendor = gpu.vendorId == VendorId::AMD ? IlionAdvisor::Vendor::Amd : gpu.vendorId == VendorId::Nvidia ? IlionAdvisor::Vendor::Nvidia
                       : gpu.vendorId == VendorId::Intel ? IlionAdvisor::Vendor::Intel : IlionAdvisor::Vendor::Unknown;
            f.vramGb = gpu.dedicatedVramInBytes / 1073741824.0;
            if (f.vendor == IlionAdvisor::Vendor::Amd)
                f.arch = gpu.amdHwGeneration == device_info::HwGeneration::kGfx12  ? IlionAdvisor::Arch::Rdna4
                         : gpu.amdHwGeneration == device_info::HwGeneration::kGfx11 ? IlionAdvisor::Arch::Rdna3
                         : gpu.amdHwGeneration == device_info::HwGeneration::kGfx10_3 ? IlionAdvisor::Arch::Rdna2
                                                                                     : IlionAdvisor::Arch::AmdOther;
            else if (f.vendor == IlionAdvisor::Vendor::Nvidia)
                f.arch = gpu.dlssCapable ? IlionAdvisor::Arch::NvidiaDlss : IlionAdvisor::Arch::NvidiaOther;
            else if (f.vendor == IlionAdvisor::Vendor::Intel)
                f.arch = f.vramGb >= 2.0 ? IlionAdvisor::Arch::IntelArc : IlionAdvisor::Arch::IntelOther;

            f.upscalerRunning = upscalerOn;
            f.outWidth = upscalerOn ? (int) feature->TargetWidth() : (int) io.DisplaySize.x;
            f.outHeight = upscalerOn ? (int) feature->TargetHeight() : (int) io.DisplaySize.y;
            f.renderRatio = upscalerOn && feature->RenderWidth() > 0 ? (double) feature->TargetWidth() / feature->RenderWidth() : 1.0;
            f.refreshHz = RefreshHz(_handle);

            // The last presented frames: their median and how steady they are
            {
                std::vector<double> recent;
                const auto& times = state.frameTimes;
                for (size_t k = times.size() > 180 ? times.size() - 180 : 0; k < times.size(); k++)
                    if (times[k] > 0.0)
                        recent.push_back(times[k]);
                if (recent.size() >= 90)
                {
                    double mean = 0.0;
                    for (double v : recent)
                        mean += v;
                    mean /= recent.size();
                    double var = 0.0;
                    for (double v : recent)
                        var += (v - mean) * (v - mean);
                    f.frametimeCv = mean > 0.0 ? std::sqrt(var / recent.size()) / mean : 1.0;
                    std::nth_element(recent.begin(), recent.begin() + recent.size() / 2, recent.end());
                    const double median = recent[recent.size() / 2];
                    f.presentedFps = median > 0.0 ? 1000.0 / median : 0.0;
                    f.samplesStable = f.presentedFps > 0.0 && f.frametimeCv < 0.5;
                }
            }

            // Frame generation: what generates now, the real frames MFG cost counts, the copy of the FG options
            auto fg = state.CurrentFG();
            const bool ownFg = fg != nullptr && fg->IsActive() && !fg->IsPaused();
            const bool dynamicMfg = state.dlssgLastSetMode == sl::DLSSGMode::eDynamic;
            if (ownFg)
            {
                f.fgGenerating = true;
                f.fgEffectiveMultiplier = (int) fg->GetInterpolatedFrameCount() + 1;
                f.fgMultiplierReliable = !dynamicMfg && (state.activeFgOutput == FGOutput::XeFG || state.activeFgOutput == FGOutput::FSRFG ||
                                                         state.activeFgOutput == FGOutput::DLSSG);
            }
            else if (state.DlssgDetectedInterpolationCount() > 0)
            {
                f.fgGenerating = true;
                f.fgEffectiveMultiplier = state.DlssgDetectedInterpolationCount() + 1;
                f.fgMultiplierReliable = !dynamicMfg;
            }
            if (mfgCost.generating && !mfgCost.unmeasurable && mfgCost.current > 0.0)
                f.realBaseFps = mfgCost.current;
            for (double r : mfgCost.reference)
                f.referenceBaseFps = (std::max)(f.referenceBaseFps, r > 0.0 ? r : 0.0);
            if (mfgCost.reference[MfgCostState::Presents] > 0.0)
                f.referenceBaseFps = mfgCost.reference[MfgCostState::Presents];

            f.fgLoaded = state.activeFgOutput == FGOutput::XeFG ? IlionAdvisor::XeFG : state.activeFgOutput == FGOutput::FSRFG ? IlionAdvisor::FsrFG
                         : state.activeFgOutput == FGOutput::DLSSG ? IlionAdvisor::Dlssg : IlionAdvisor::NoFg;
            f.fgEvaluated = fgOptionsSnapshot.evaluated;
            f.fgUsable[IlionAdvisor::XeFG] = false; // EVOLUTION-593: only ours and the game's own are offered
            f.fgUsable[IlionAdvisor::FsrFG] = fgOptionsSnapshot.outputUsable[(int) FGOutput::FSRFG];
            f.fgUsable[IlionAdvisor::Dlssg] = false;
            f.fgMaxMultiplier[IlionAdvisor::FsrFG] = state.swapchainApi == API::Vulkan && !VkwDx12SC::Running() ? 2 : 4;
            if (fg != nullptr && f.fgLoaded != IlionAdvisor::NoFg && f.fgLoaded != IlionAdvisor::FsrFG)
                f.fgMaxMultiplier[f.fgLoaded] = fg->GetMaxInterpolationCount() + 1;

            // Upscalers usable here, as the catalogue decides it
            const auto catalog = GatherUpscalers(feature);
            for (const auto& v : catalog.variants)
                if (v.usable && v.family >= 0 && v.family < IlionAdvisor::FamilyCount)
                    f.familyUsable[v.family] = true;

            // Neural Rendering
            const auto nr = NrSwitchStateNow();
            f.nrGpuOk = NrNvBridge::Supported() || !DlssNr::Mochi::Versions().empty() && DlssNr::Mochi::SupportedGpu().ok; // Mochizuki installed, AMD RDNA 3/4
            f.nrReady = nr.ready;
            f.nrRestart = nr.restart;
            f.fgXeFgChosen = config->FGOutput.value_or_default() == FGOutput::XeFG || state.activeFgOutput == FGOutput::XeFG;

            advFacts = f;
            const auto advice = IlionAdvisor::Evaluate(f);
            const int signature = IlionAdvisor::Signature(advice);
            if (!advHasShown || signature == IlionAdvisor::Signature(advShown))
            {
                advShown = advice;
                advHasShown = true;
                advPending = -1;
            }
            else if (signature != advPending)
            {
                advPending = signature;
                advPendingSince = ImGui::GetTime();
            }
            else if (ImGui::GetTime() - advPendingSince >= IlionAdvisor::kHoldSeconds)
            {
                advShown = advice;
                advPending = -1;
            }
        }
    };

    // The confidence of the suggestion: the least sure of scaling, FG and NR (green verified, yellow estimate, amber
    // insufficient), as the lamp shows it
    const auto advisorConfidenceColour = [&]() -> ImVec4
    {
        IlionAdvisor::Level level = IlionAdvisor::Level::Insufficient;
        if (advHasShown)
            level = (std::max)({ advShown.scalingLevel, advShown.fgLevel, advShown.nrLevel });
        return level == IlionAdvisor::Level::Verified   ? IlionTheme::ShellPilot(pal::Green)
               : level == IlionAdvisor::Level::Estimate ? IlionTheme::ShellPilot(pal::Yellow)
                                                        : pal::Orange;
    };

    // The suggestion in words and colours (not what is active now)
    struct AdvisorSuggestion
    {
        bool ready = false;
        std::string up;
        ImVec4 upColour;
        bool fg = false;
        const char* tech = "";
        ImVec4 techColour;
        std::string mult;
        std::string fgText;
        ImVec4 fgColour;
        std::string nrText;
        ImVec4 nrColour;
    };
    const auto advisorSuggestion = [&]() -> AdvisorSuggestion
    {
        AdvisorSuggestion r;
        const auto amber = pal::Orange;
        const auto off = pal::Dim;
        if (!advHasShown)
        {
            r.up = Lx("Working it out...", "Calculando...");
            r.upColour = amber;
            return r;
        }
        r.ready = true;
        const auto& adv = advShown;

        r.upColour = pal::Text;
        if (adv.scaling)
        {
            r.up = (adv.family >= 0 ? std::string(familyNames[adv.family]) + " · " : std::string()) + QualityText(adv.quality);
            r.upColour = pal::Green;
        }
        else
            r.up = std::string(Lx("Native", "Nativo")) +
                   (adv.family >= 0 && adv.quality == IlionAdvisor::Quality::NativeAA ? std::string(" + AA ") + familyNames[adv.family] : std::string());
        if (adv.scalingLevel == IlionAdvisor::Level::Insufficient)
            r.upColour = amber;

        r.fg = adv.fg;
        r.fgColour = off;
        if (adv.fg)
        {
            // Drawn in two parts: the technology in its colour (XeFG in Intel blue, the others green), the multiplier
            r.fgColour = pal::Green;
            r.tech = FgOutName(adv.fgOut);
            r.techColour = adv.fgOut == IlionAdvisor::XeFG ? ImVec4(0.30f, 0.62f, 1.00f, 1.f) : pal::Green;
            r.mult = StrFmt(" x%d", adv.multiplier);
        }
        else if (adv.fgLevel == IlionAdvisor::Level::Insufficient)
        {
            r.fgText = Lx("not determinable yet", "aún no determinable");
            r.fgColour = amber;
        }
        else
            r.fgText = Lx("off", "desactivada");

        r.nrText = adv.nr ? Lx("on", "activado") : Lx("off", "desactivado");
        r.nrColour = adv.nr ? pal::Green : off;
        if (!adv.nr && adv.nrLevel == IlionAdvisor::Level::Insufficient)
        {
            r.nrText = Lx("not determinable yet", "aún no determinable");
            r.nrColour = amber;
        }
        return r;
    };

    // The diagnosis popup (opened with OpenPopup("##IlionAdvisorPopup") from the same ID stack). It changes nothing
    const auto advisorDiagnosis = [&]()
    {
        ImGui::SetNextWindowSize(Sz(700, 0), ImGuiCond_Always);
        PushContentStyle();
        ImGui::PushStyleColor(ImGuiCol_PopupBg, Tone(ImVec4(0.045f, 0.052f, 0.048f, 0.99f)));
        ImGui::PushFont(fUi, U(16.f));
        if (ImGui::BeginPopup("##IlionAdvisorPopup"))
        {
            const auto& adv = advShown;
            const auto& f = advFacts;
            ImGui::PushFont(fBrand, U(22.f));
            ImGui::TextColored(Tone(pal::Green), "EVOLUTION-593 ADVISOR");
            ImGui::PopFont();
            ImGui::TextColored(Tone(pal::Text2), "%s", Lx("A starting suggestion from what EVOLUTION-593 knows here. EVOLUTION-593 changes no setting.",
                                                         "Sugerencia inicial a partir de lo que EVOLUTION-593 sabe aquí. EVOLUTION-593 no cambia ningún ajuste."));
            IlionTheme::SectionPlate(Lx("Hardware and screen", "Hardware y pantalla"));
            const auto& gpu = IdentifyGpu::getPrimaryGpu();
            ImGui::Text("GPU: %s  ·  %.0f GB", gpu.name.c_str(), f.vramGb);
            ImGui::Text("%s: %dx%d  ·  %s", Lx("Output", "Salida"), f.outWidth, f.outHeight,
                        f.refreshHz > 0.0 ? StrFmt("%.0f Hz", f.refreshHz).c_str() : Lx("refresh unknown", "frecuencia desconocida"));
            const char* baseFrom = adv.base == IlionAdvisor::Base::Measured       ? Lx("measured now", "medidos ahora")
                                   : adv.base == IlionAdvisor::Base::MeasuredBefore ? Lx("measured before (MFG cost reference)", "medidos antes (referencia de Coste MFG)")
                                   : adv.base == IlionAdvisor::Base::Estimated      ? Lx("estimated: presented / multiplier", "estimados: presentados / multiplicador")
                                                                                    : Lx("unknown", "desconocidos");
            if (adv.base != IlionAdvisor::Base::None)
                ImGui::Text("%s: %.0f FPS (%s)", Lx("Base FPS", "FPS base"), adv.baseFps, baseFrom);
            else
                ImGui::Text("%s: %s", Lx("Base FPS", "FPS base"), baseFrom);
            ImGui::Text("%s: %.0f FPS", Lx("Target used", "Objetivo usado"), adv.targetFps);

            IlionTheme::SectionPlate(Lx("Suggested setting", "Configuración sugerida"));
            if (ImGui::BeginTable("##AdvRows", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings))
            {
                const auto row = [&](const char* name, const std::string& value, IlionAdvisor::Level level, bool prudent)
                {
                    ImGui::TableNextColumn();
                    ImGui::TextColored(Tone(pal::Text2), "%s", name);
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(value.c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextColored(Tone(LevelColour(level)), "%s%s", LevelText(level),
                                       prudent ? Lx(" · prudent start", " · inicio prudente") : "");
                };
                row(Lx("Upscaling", "Escalado"), adv.scaling ? Lx("on", "activado") : Lx("off (native)", "desactivado (nativo)"),
                    adv.scalingLevel, adv.scalingPrudent);
                row(Lx("Technology / mode", "Tecnología / modo"),
                    (adv.family >= 0 ? std::string(familyNames[adv.family]) : std::string("-")) + "  ·  " + QualityText(adv.quality), adv.techLevel, false);
                row("Frame Generation", adv.fg ? StrFmt("%s (%s)", Lx("on", "activada"), FgOutName(adv.fgOut))
                                               : std::string(Lx("off", "desactivada")), adv.fgLevel, adv.fgPrudent);
                row(Lx("Multiplier", "Multiplicador"), adv.fg ? StrFmt("x%d", adv.multiplier) : std::string("-"), adv.fgLevel, false);
                row("Neural Rendering", adv.nr ? Lx("on", "activado") : Lx("off", "desactivado"), adv.nrLevel, false);
                row(Lx("Latency", "Latencia"), Lx("Intelligent activation: Automatic", "Activación inteligente: Automática"),
                    IlionAdvisor::Level::Verified, false);
                ImGui::EndTable();
            }

            const auto notes = [&](bool warnings)
            {
                for (const auto* list : { &adv.scalingNotes, &adv.techNotes, &adv.fgNotes, &adv.nrNotes, &adv.latencyNotes })
                    for (const Note n : *list)
                        if (NoteIsWarning(n) == warnings)
                        {
                            ImGui::Bullet();
                            if (warnings)
                                ImGui::TextColored(Tone(pal::Yellow), "%s", NoteText(n));
                            else
                                ImGui::TextWrapped("%s", NoteText(n));
                        }
            };
            IlionTheme::SectionPlate(Lx("Why", "Motivos"));
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + U(660));
            notes(false);
            IlionTheme::SectionPlate(Lx("Warnings and limits", "Advertencias y límites"));
            notes(true);
            ImGui::TextColored(Tone(pal::Dim), "%s", Lx("Compatibility comes from EVOLUTION-593's own checks; a technology that runs is not proof that it is the best choice. No FPS are predicted.",
                                                       "La compatibilidad sale de las comprobaciones de EVOLUTION-593; que una tecnología funcione no demuestra que sea la mejor opción. No se predicen FPS."));
            ImGui::PopTextWrapPos();
            ImGui::EndPopup();
        }
        ImGui::PopFont();
        ImGui::PopStyleColor();
        PopContentStyle();
    };

    // ILION dev.72: the contents of Home's cards as functions of the shell (selection and state of upscaling, of frame
    // generation, latency, V-Sync and the FPS limit), so another presentation can draw them in its own frames. They are
    // drawn by the ImGui flow (no fixed coordinates): the Full presentation calls them in its cards, as before
    const auto smallLabel = [&](const char* text)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, Tone(pal::Text2));
        ImGui::TextUnformatted(text);
        ImGui::PopStyleColor();
    };

    const auto homeUpscaling = [&]()
             {
                 static const int order[] = { FamFsr4, FamHelix, FamDlss4, FamXess, FamFsr31, FamFsr2, FamFfx };
                 const auto catalog = GatherUpscalers(feature);
                 FollowFamily(catalog);

                 const float gap = ImGui::GetStyle().ItemSpacing.x;
                 const float w = (ImGui::GetContentRegionAvail().x - gap) * 0.5f;
                 // ILION: the second column in screen coordinates (SameLine(x) counts a table column's offset twice)
                 const float sx0 = ImGui::GetCursorScreenPos().x;
                 const auto secondColumn = [&]()
                 {
                     ImGui::SameLine();
                     ImGui::SetCursorScreenPos(ImVec2(sx0 + w + gap, ImGui::GetCursorScreenPos().y));
                 };

                 smallLabel(Lx("Technology", "Tecnología"));
                 secondColumn();
                 smallLabel(Lx("Implementation", "Implementación"));

                 const bool locked = FfxApiProxy::SrSwitchLocked();
                 ImGui::BeginDisabled(locked);
                 ImGui::SetNextItemWidth(w);
                 if (IlionTheme::BeginCombo("##HomeFamily", familyNames[upFamily]))
                 {
                     for (const int family : order)
                     {
                         if (catalog.present[family] && ImGui::Selectable(familyNames[family], family == upFamily))
                             upFamily = family;
                     }
                     ImGui::EndCombo();
                 }

                 secondColumn();
                 std::string preview = Lx("Choose one", "Elige uno");
                 int previewRank = 0, available = 0;
                 for (const auto& v : catalog.variants)
                 {
                     if (v.family != upFamily)
                         continue;
                     available += v.usable ? 1 : 0;
                     const int value = v.status.active ? 3 : v.status.loaded ? 2 : v.status.selected ? 1 : 0;
                     if (value > previewRank)
                     {
                         previewRank = value;
                         preview = v.shortName.empty() ? v.name : v.shortName;
                     }
                 }

                 ImGui::SetNextItemWidth(w);
                 // ILION: the implementation that runs (loaded and active) named in yellow
                 const ImVec4 activeYellow = Tone(pal::Yellow);
                 if (IlionTheme::BeginCombo("##HomeVariant", preview.c_str(), 0, previewRank == 3 ? &activeYellow : nullptr))
                 {
                     for (const auto& v : catalog.variants)
                     {
                         if (v.family != upFamily)
                             continue;
                         const char* word = StatusWord(v.status);
                         std::string label = v.name;
                         if (*word != 0)
                             label += StrFmt("  [%s]", Tr(word));
                         label += "###" + (v.entry != nullptr ? wstring_to_string(v.entry->key) : v.isDefault ? std::string("default") : v.name);
                         ImGui::BeginDisabled(!v.usable);
                         if (ImGui::Selectable(label.c_str(), v.status.selected || v.status.active) && !(v.status.selected && v.status.loaded))
                         {
                             const bool d4r = v.entry != nullptr && v.entry->kind == IlionUpscalers::Kind::D4r;
                             ChooseUpscalerVariant(v);
                             SetApplied(d4r && !State::Instance().dlssExternalBackend ? Apply::Restart : Apply::Reinit);
                         }
                         ImGui::EndDisabled();
                         if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                             UpscalerVariantTip(v);
                     }
                     ImGui::EndCombo();
                 }
                 ImGui::EndDisabled();
                 DrawD4rWarning();

                 ImGui::Spacing();
                 const int rank = FamilyRank(catalog, upFamily);
                 Pill(rank == 3   ? Lx("Loaded and active", "Cargado y activo")
                      : rank == 2 ? Lx("Loaded", "Cargado")
                      : rank == 1 ? Lx("Chosen, not running yet", "Elegido, aún sin ejecutarse")
                                  : Lx("Not in use", "Sin usar"),
                      LedOfRank(rank));
                 ImGui::SameLine(0, U(16));
                 ImGui::SetCursorPosY(ImGui::GetCursorPosY() + U(6));
                 Label(StrFmt("%d %s", available, Lx("implementations available", "implementaciones disponibles"))
                           .c_str(),
                       pal::Text2, 15.f);

                 // What runs: resolution, factor and the upscaler's own time
                 if (upscalerOn && feature->RenderWidth() > 0)
                 {
                     const float factor = (float) feature->TargetWidth() / feature->RenderWidth();
                     // ILION: the implementation that runs in yellow, the internal resolution plain, the final one cyan
                     LabelParts({ { UpscalerLabel(feature), pal::Yellow },
                                  { "  ·  ", pal::Text2 },
                                  { StrFmt("%ux%u", feature->RenderWidth(), feature->RenderHeight()), pal::Text },
                                  { " -> ", pal::Text2 },
                                  { StrFmt("%ux%u", feature->TargetWidth(), feature->TargetHeight()), IlionTheme::InfoCyan } },
                                17.f);

                     double sum = 0.0;
                     int valid = 0;
                     const auto& times = state.upscaleTimes;
                     for (size_t k = times.size() > 60 ? times.size() - 60 : 0; k < times.size(); k++)
                     {
                         if (times[k] > 0.0)
                         {
                             sum += times[k];
                             valid++;
                         }
                     }
                     // ILION: the figures (factor, share of pixels, the upscaler's time) brighter than their words
                     LabelParts({ { std::string(Lx("Factor", "Factor")) + " ", pal::Text2 },
                                  { StrFmt("%.2fx", factor), pal::Text },
                                  { "  ·  ", pal::Text2 },
                                  { StrFmt("%.0f%%", 100.0f / (factor * factor)), pal::Text },
                                  { std::string(" ") + Lx("of the pixels rendered", "de los píxeles renderizados"),
                                    pal::Text2 },
                                  { valid > 0 ? std::string("  ·  ") + Lx("upscaler", "escalador") + " " : std::string(),
                                    pal::Text2 },
                                  { valid > 0 ? StrFmt("%.2f ms", sum / valid) : std::string(), pal::Text } },
                                15.f);
                 }
                 else
                     Label(Lx("No upscaler is running in this game right now.", "Ningún escalador se está ejecutando ahora en este juego."),
                           pal::Text2, 15.f);
                 if (locked)
                     Label(Tr("It can't be changed while a benchmark is running."), pal::Yellow, 15.f);
                 ApplyState(Q(ImGui::GetCursorScreenPos()));
             };

    const auto homeFrameGen = [&]()
             {
                 // Two zones as two columns of one table row: both start at the same top, the left one (selectors,
                 // multiplier, On) never pushes the right one (the states) down.
                 // dev.71: why dev.69 and dev.70 still put the states low. With their usual width the selectors take
                 // 17 font sizes (289 px at 17 px) plus their label (up to 171 px, "FG Nvngx Replacement" in Spanish,
                 // counted even when not shown), and the states' block was measured with "Reflex not hooked" (169 px)
                 // whenever the game's DLSSG is the input, as in Cyberpunk: ~316 px. 289 + 179 + 316 is more than
                 // the card's 691 px, so dev.70 never split the card and fell back to beside the multiplier.
                 // Now the states' block is measured with what it shows, the labels counted are only the ones shown,
                 // and in the two zones the selectors (and the variant and the multiplier, so their arrows stay in one
                 // line) take the left column's room minus their label: narrower, same font and height
                 // ILION 1.5 beta 7: two zones of the same width. Left, what is chosen: input, output (and the
                 // replacement or the XeMFG variant), then the multiplier with the switch; every name above its combo
                 // and every combo as wide as the zone. Right, what runs: the states, then Dynamic MFG (mode and target).
                 // Too narrow for two zones (sidebar open, big scale): the same blocks one under the other
                 const bool dynamicShown = !sputnikDrawing && IlionDynamicMfg::Current() != IlionDynamicMfg::Provider::None &&
                                           IlionDynamicMfg::Current() != IlionDynamicMfg::Provider::FsrFg; // ours: X2, X3 or X4, fixed
                 const bool zones = ImGui::GetContentRegionAvail().x >= ImGui::GetFontSize() * 26.0f;
                 ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(U(10), 0.0f));
                 const bool table = zones && ImGui::BeginTable("##HomeFgZones", 2, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings);
                 if (table)
                 {
                     ImGui::TableNextRow();
                     ImGui::TableSetColumnIndex(0);
                 }

                 fgHomeLabelsAbove = true;
                 shellFgInstrumentsApart = true;
                 fgSelectorsOnly = true;
                 RenderFrameGenerationSelection(ctx);
                 fgSelectorsOnly = false;
                 shellFgInstrumentsApart = false;

                 fgQuickHome = true;
                 ImGui::Spacing();
                 fgHomePart = 1;
                 RenderFgQuickControls(ctx);

                 if (table)
                     ImGui::TableSetColumnIndex(1);
                 else
                     ImGui::Spacing();

                 fgHomePart = 2;
                 RenderFgQuickControls(ctx);

                 // ILION 1.5 beta 9: Dynamic MFG on a row of its own across both zones: the mode at the left, under
                 // the multiplier, the final FPS target at the right, level with it
                 if (dynamicShown)
                 {
                     ScopedID dynamicId { "home_dmfg" };
                     if (table)
                     {
                         ImGui::TableNextRow();
                         ImGui::TableSetColumnIndex(0);
                         ImGui::Dummy(ImVec2(0.0f, U(4)));
                         dmfgHomePart = 1;
                         RenderDynamicMfgPanel(ctx, true);
                         ImGui::TableSetColumnIndex(1);
                         ImGui::Dummy(ImVec2(0.0f, U(4)));
                         dmfgHomePart = 2;
                         RenderDynamicMfgPanel(ctx, true);
                         dmfgHomePart = 0;
                     }
                     else
                     {
                         ImGui::Spacing();
                         RenderDynamicMfgPanel(ctx, true);
                     }
                 }

                 if (table)
                     ImGui::EndTable();
                 ImGui::PopStyleVar();
                 fgHomePart = 0;
                 fgQuickHome = false;
                 fgHomeLabelsAbove = false;
                 fgHomeComboWidth = 0.0f;
             };

    const auto homeLatency = [&]()
             {
                 // SPUTNIK: the latency reducer only (its selector, on/off and state), as Home's first column draws it
                 if (sputnikDrawing)
                 {
                     RenderLowLatencySettings(ctx, true); // ILION 1.5: selector, lock and note are its own
                     return;
                 }
                 // ILION 1.5 beta 7: two zones of the same width with air between them. Left, the low latency (its
                 // four combos of one size); right, V-Sync and, under it, the FPS limit and the overlay
                 ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(U(14), 0.0f));
                 if (ImGui::BeginTable("##HomeLatCols", 2, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings |
                                                              ImGuiTableFlags_BordersInnerV))
                 {
                     ImGui::TableNextColumn();
                     RenderLowLatencySettings(ctx, true); // ILION 1.5: selector, lock and note are its own

                     ImGui::TableNextColumn();
                     RenderVsyncSettings(ctx);

                     ImGui::Spacing();
                     ImGui::Spacing();
                     // FPS limit: the same value and key as Latency & FPS
                     if (std::isinf(_limitFps))
                         _limitFps = config->FramerateLimit.value_or_default();
                     smallLabel(Lx("FPS limit (0 = none)", "Límite de FPS (0 = sin límite)"));
                     const float apply = ButtonWidth(TrL("Apply Limit"));
                     ImGui::SetNextItemWidth((std::max)(U(80), ImGui::GetContentRegionAvail().x - apply - ImGui::GetStyle().ItemSpacing.x));
                     ImGui::SliderFloat("##HomeFpsLimit", &_limitFps, 0, (std::max)(240.0f, _limitFps), "%.0f");
                     ImGui::SameLine();
                     if (IlionTheme::Button(TrL("Apply Limit")))
                         config->FramerateLimit = _limitFps;

                     ImGui::Spacing();
                     bool shown = config->ShowFps.value_or_default();
                     if (IlionTheme::Checkbox(Lx("Performance overlay###HomeOverlay", "Overlay de rendimiento###HomeOverlay"),
                                              &shown))
                         config->ShowFps = shown;
                     ImGui::EndTable();
                 }
                 ImGui::PopStyleVar();
             };


    // ILION v1.4.1.1 SPUTNIK: one screen with the Home controls of the same engine (the upscaler catalogue, the FG
    // selectors and quick controls, the latency reducer), no tabs, no Dynamic MFG. Nothing here changes a setting by
    // itself; Apply saves through SaveIni, Reset asks first and resets only these settings
    if (sputnik)
    {
        constexpr float SW = kSputnikW;
        const float SH = sputnikH;
        // EVOLUTION-593: with the EVO-593 look the same plates are dark recesses in the green metal, the accents a burnt
        // amber instead of the rust red, and the names on tape
        const bool evo = IlionTheme::shellEvo;
        const ImVec4 rust = evo ? ImVec4(0.58f, 0.32f, 0.09f, 1.f) : ImVec4(0.55f, 0.16f, 0.12f, 1.f),
                     rustLit = evo ? ImVec4(0.80f, 0.48f, 0.14f, 1.f) : ImVec4(0.66f, 0.21f, 0.15f, 1.f), sand(0.92f, 0.87f, 0.74f, 1.f),
                     sandPlate = evo ? EvoSkin::kTape : ImVec4(0.66f, 0.64f, 0.50f, 1.f),
                     olive = evo ? IlionTheme::ShellPal::Panel : ImVec4(0.24f, 0.26f, 0.18f, 1.f),
                     graphite = evo ? IlionTheme::ShellPal::Field : ImVec4(0.07f, 0.075f, 0.07f, 1.f),
                     frame = evo ? IlionTheme::ShellPal::Line : ImVec4(0.30f, 0.31f, 0.26f, 1.f), dark(0.09f, 0.09f, 0.08f, 1.f);

        if (!evo)
            dl->AddRectFilled(P(0, 0), P(SW, SH), Col(graphite), U(6.0f));
        // Title bar: rust, OPTISCALERION, back to the previous presentation and close
        if (evo)
        {
            // The name painted on the metal, EVO MINI on a Dymo strip, a shadowed groove under the bar
            Text(fBrand, 34.f, ImVec2(23, 11), ImVec4(0, 0, 0, 0.45f), "EVOLUTION-593");
            Text(fBrand, 34.f, ImVec2(22, 9), EvoSkin::kCream, "EVOLUTION-593");
            EvoSkin::Dymo(dl, fUi, U(15.f), P(30 + Measure(fBrand, 34.f, "EVOLUTION-593").x, 17), "EVO MINI", -2.f);
            dl->AddLine(P(12, 60), P(SW - 12, 60), IM_COL32(0, 0, 0, 150), U(2.f));
            dl->AddLine(P(12, 62), P(SW - 12, 62), IM_COL32(255, 255, 255, 26), 1.f);
        }
        else
        {
            dl->AddRectFilled(P(0, 0), P(SW, 58), Col(rust), U(6.0f), ImDrawFlags_RoundCornersTop);
            Text(fBrand, 34.f, ImVec2(22, 9), sand, "EVOLUTION-593 - EVO MINI");
        }
        const auto barKey = [&](const char* id, const char* glyph, float x, const char* tip) -> bool
        {
            At(x, 9);
            const bool pressed = ImGui::InvisibleButton(id, Sz(40, 40));
            if (ImGui::IsItemHovered())
            {
                dl->AddRectFilled(P(x, 9), P(x + 40, 49), Col(rustLit), U(2.f));
                ImGui::SetTooltip("%s", tip);
            }
            Text(fBrand, 30.f, ImVec2(x + 20 - Measure(fBrand, 30.f, glyph).x * 0.5f, 10), sand, glyph);
            return pressed;
        };
        if (barKey("##SputnikClose", "X", SW - 56, Tr("Close")))
            CloseMainMenu(io);

        // Performance bar: only what ILION measures; "--" when there is no measurement
        {
            const ImVec2 a(16, 72), b(SW - 16, 152);
            if (evo)
                EvoSkin::Inset(dl, P(a), P(b), olive, S, 11);
            else
                dl->AddRectFilled(P(a), P(b), Col(olive));
            const auto fgNow = IlionDynamicMfg::Get();
            const auto& gpuHeader = HeaderGpu();
            const bool upscaling = feature != nullptr && feature->IsInited() && !feature->IsFrozen() && feature->RenderWidth() > 0;
            const unsigned outW = upscaling ? feature->TargetWidth() : state.currentSwapchainDesc.BufferDesc.Width;
            const unsigned outH = upscaling ? feature->TargetHeight() : state.currentSwapchainDesc.BufferDesc.Height;
            const bool generating = fgNow.multiplier > 1 && (fgNow.gen == IlionDynamicMfg::Gen::Confirmed || fgNow.gen == IlionDynamicMfg::Gen::Detected) &&
                                    !fgNow.backendError;
            const double finalFps = ctx.frameTime > 0.0 ? 1000.0 / ctx.frameTime : 0.0; // presents measured by ILION
            const std::string cells[6][2] = {
                { Lx("Resolution", "Resolución"), outW > 0 ? StrFmt("%ux%u", outW, outH) : std::string("--") },
                { Lx("Internal", "Interna"),
                  upscaling ? StrFmt("%ux%u (%.0f%%)", feature->RenderWidth(), feature->RenderHeight(),
                                     100.0 * feature->RenderWidth() / (std::max)(1u, feature->TargetWidth()))
                            : std::string("--") },
                { "GPU", gpuHeader.name.empty() ? std::string("--") : gpuHeader.name },
                { Lx("FPS base", "FPS base"),
                  generating ? (fgNow.baseMeasured ? StrFmt("%.0f", fgNow.baseFps) : std::string("--"))
                  : finalFps > 0.0 ? StrFmt("%.0f", finalFps) : std::string("--") },
                { Lx("FPS final", "FPS final"), finalFps > 0.0 ? StrFmt("%.0f", finalFps) : std::string("--") },
                { Lx("Multiplier", "Multiplicador"),
                  generating && FrameLimit::fillingFrames() ? FgTimes(nullptr) : generating ? StrFmt("%dx%s", fgNow.multiplier, fgNow.appliedSource == IlionDynamicMfg::AppliedSource::Measured ? "" : "?")
                             : std::string(Lx("Off", "Apagado")) },
            };
            const float widths[6] = { 0.15f, 0.20f, 0.25f, 0.13f, 0.13f, 0.14f };
            float x = a.x;
            for (int i = 0; i < 6; i++)
            {
                const float w = (b.x - a.x) * widths[i];
                if (i > 0)
                    dl->AddLine(P(x, a.y + 12), P(x, b.y - 12), Col(frame), 2.f);
                Text(fUi, 17.f, ImVec2(x + 16, a.y + 10), sand, cells[i][0].c_str());
                dl->PushClipRect(P(x + 8, a.y), P(x + w - 6, b.y), true);
                Text(fBrand, 26.f, ImVec2(x + 16, a.y + 38),
                     i == 2 ? gpuHeader.colour : i == 3 ? ImVec4(1.00f, 0.84f, 0.10f, 1.f) : sand, cells[i][1].c_str());
                dl->PopClipRect();
                x += w;
            }
        }

        // SPUTNIK's controls: ImGui's rectangular widgets (the Industrial skin off), its colours and typeface; restored after
        const ImVec4 sandDim(0.62f, 0.60f, 0.50f, 1.f), well(0.06f, 0.06f, 0.055f, 1.f), wellLit(0.13f, 0.13f, 0.11f, 1.f);
        const std::pair<ImGuiCol, ImVec4> sputnikColours[] = {
            { ImGuiCol_Text, sand },          { ImGuiCol_TextDisabled, sandDim }, { ImGuiCol_FrameBg, well },
            { ImGuiCol_FrameBgHovered, wellLit }, { ImGuiCol_FrameBgActive, wellLit }, { ImGuiCol_Border, sandPlate },
            { ImGuiCol_Button, well },        { ImGuiCol_ButtonHovered, rust },  { ImGuiCol_ButtonActive, rustLit },
            { ImGuiCol_Header, rust },        { ImGuiCol_HeaderHovered, rustLit }, { ImGuiCol_HeaderActive, rust },
            { ImGuiCol_CheckMark, rustLit },  { ImGuiCol_SliderGrab, rust },     { ImGuiCol_SliderGrabActive, rustLit },
            { ImGuiCol_PopupBg, graphite },   { ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0) },
        };
        bool industrialBefore = IlionTheme::industrial;
        const auto pushSputnikStyle = [&](float fontSize)
        {
            industrialBefore = IlionTheme::industrial;
            IlionTheme::industrial = false;
            for (const auto& [slot, colour] : sputnikColours)
                ImGui::PushStyleColor(slot, Tone(colour));
            ImGui::PushFont(fBrand, U(fontSize));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, Sz(10.f, 8.f));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, Sz(10.f, 6.f));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.f);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, U(1.5f));
            ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 0.f);
            ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, U(1.5f));
            ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, 0.f);
        };
        const auto popSputnikStyle = [&]()
        {
            ImGui::PopStyleVar(7);
            ImGui::PopFont();
            ImGui::PopStyleColor((int) std::size(sputnikColours));
            IlionTheme::industrial = industrialBefore;
        };
        // A label centred in its rectangle (the state, INDUSTRIAL, METRICS)
        const auto centredText = [&](ImVec2 a, ImVec2 b, float size, const ImVec4& colour, const char* text)
        {
            const ImVec2 t = Measure(fBrand, size, text);
            Text(fBrand, size, ImVec2((a.x + b.x - t.x) * 0.5f, (a.y + b.y - t.y) * 0.5f), colour, text);
        };

        // The language selector in the title bar, left of the close key (Lx and Tr follow it)
        {
            pushSputnikStyle(15.f);
            ImGui::PushStyleColor(ImGuiCol_FrameBg, Tone(Mix(rust, ImVec4(0, 0, 0, 1), 0.25f)));
            ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, Tone(rustLit));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, Sz(10.f, 5.f));
            ImGui::SetCursorScreenPos(P(SW - 72 - 190, 13));
            if (ImGui::BeginChild("##SputnikLanguage", Sz(190, 36), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
            {
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
                RenderLanguageSelector(config);
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor(2);
            popSputnikStyle();
        }

        // The three blocks: an olive plate with the section's name and its real state, the Home controls beside it
        const auto block = [&](int index, const char* id, const char* title, float y0, float y1, bool active, const auto& content)
        {
            if (evo)
            {
                // The block is one recess; its name, line by line, on pieces of tape
                EvoSkin::Inset(dl, P(16, y0), P(SW - 16, y1), olive, S, 20 + index);
                dl->AddLine(P(250, y0 + 14), P(250, y1 - 14), IM_COL32(0, 0, 0, 140), U(2.f));
            }
            else
            {
                dl->AddRect(P(16, y0), P(SW - 16, y1), Col(frame), 0.f, 0, 1.5f);
                dl->AddRectFilled(P(24, y0 + 8), P(244, y1 - 8), Col(olive));
            }
            float ty = y0 + 16;
            std::string line;
            int piece = 0;
            for (const char* c = title;; c++)
            {
                if (*c == '\n' || *c == 0)
                {
                    if (evo)
                        EvoSkin::Tape(dl, IlionTheme::tapeFont, U(22.f), P(34, ty), line.c_str(), piece % 2 == 0 ? -2.f : 1.5f,
                                      300 + index * 7 + piece);
                    else
                        Text(fBrand, 24.f, ImVec2(36, ty), sand, line.c_str());
                    piece++;
                    ty += evo ? 42 : 30;
                    line.clear();
                    if (*c == 0)
                        break;
                }
                else
                    line += *c;
            }
            // The state: on when it really runs (not only selected)
            const char* stateText = active ? Lx("ACTIVE", "ACTIVO") : Lx("INACTIVE", "INACTIVO");
            const ImVec2 sa(36, y1 - 44), sb(36 + Measure(fBrand, 15.f, stateText).x + 20, y1 - 18);
            if (evo)
            {
                LedAt(dl, ImVec2(sa.x + 6, (sa.y + sb.y) * 0.5f), 5.f, active ? Led::Green : Led::Off);
                EvoSkin::Dymo(dl, fUi, U(13.f), P(sa.x + 20, sa.y + 2), stateText);
            }
            else
            {
                if (active)
                    dl->AddRectFilled(P(sa), P(sb), Col(rust));
                else
                    dl->AddRect(P(sa), P(sb), Col(sandPlate), 0.f, 0, 1.f);
                centredText(sa, sb, 15.f, sand, stateText);
            }

            PushContentStyle();
            pushSputnikStyle(17.f);
            // SPUTNIK's red for the pilots and accents the reused controls draw in green / yellow (restored after)
            const ImVec4 greenBefore = IlionTheme::ShellPal::Green, yellowBefore = IlionTheme::ShellPal::Yellow,
                         lampBefore = IlionTheme::LampGreen;
            IlionTheme::ShellPal::Green = rustLit;
            IlionTheme::LampGreen = rustLit;
            IlionTheme::ShellPal::Yellow = sand;
            ImGui::SetCursorScreenPos(P(262, y0 + 14));
            if (ImGui::BeginChild(id, Sz(SW - 30 - 262, y1 - 10 - (y0 + 14)),
                                  ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
            {
                ImGui::PushItemWidth((std::min)(ImGui::GetContentRegionAvail().x * 0.55f, U(300.f)));
                content();
                ImGui::PopItemWidth();
                sputnikContent[index] = ImGui::GetCursorPosY() / S; // its controls' height, for the next frame
            }
            ImGui::EndChild();
            IlionTheme::ShellPal::Green = greenBefore;
            IlionTheme::ShellPal::Yellow = yellowBefore;
            IlionTheme::LampGreen = lampBefore;
            popSputnikStyle();
            PopContentStyle();
        };

        sputnikDrawing = true;
        const auto fgNow = IlionDynamicMfg::Get();
        const bool upActive = feature != nullptr && feature->IsInited() && !feature->IsFrozen();
        const bool fgActive = !fgNow.backendError && (fgNow.gen == IlionDynamicMfg::Gen::Confirmed || fgNow.gen == IlionDynamicMfg::Gen::Detected);
        const bool latActive = true /* ILION 1.5: with or without fakenvapi */ && (InputCommon::active_output() != LowLatencyMode::None);
        const auto blockHeight = [&](int i) { return (std::max)(evo ? 150.f : 118.f, std::ceil(sputnikContent[i]) + 28.f); };
        float by = 166;
        const auto sputnikUpscaling = [&]()
        {
            homeUpscaling();
            RenderFsr4ModelControls(feature != nullptr ? feature->GetUpscalerType() : Upscaler::Reset, feature, 1.0f);
        };
        block(0, "##SputnikUp", Lx("UPSCALING", "ESCALADO"), by, by + blockHeight(0), upActive, sputnikUpscaling);
        by += blockHeight(0) + 12;
        block(1, "##SputnikFg", "FRAME\nGENERATION", by, by + blockHeight(1), fgActive, homeFrameGen);
        by += blockHeight(1) + 12;
        block(2, "##SputnikLat", Lx("LATENCY", "LATENCIA"), by, by + blockHeight(2), latActive, homeLatency);
        by += blockHeight(2);
        // the window's height for the next frame: blocks, the notice line, the footer
        sputnikH = std::ceil(by + 30 + 16 + 62 + 22);
        sputnikDrawing = false;

        // Apply and Reset: large, as the reference
        const auto bigKey = [&](const char* id, const char* label, ImVec2 a, ImVec2 b, const ImVec4& bg, const ImVec4& fg) -> bool
        {
            At(a.x, a.y);
            const bool pressed = ImGui::InvisibleButton(id, Sz(b.x - a.x, b.y - a.y));
            const bool hov = ImGui::IsItemHovered();
            if (evo)
            {
                const bool held = ImGui::IsItemActive();
                const float press = held ? U(2.f) : 0.f;
                dl->AddRectFilled(P(a.x, a.y + 4), P(b.x, b.y + 4), IM_COL32(6, 7, 5, 255), U(5.f));
                const ImVec4 top = hov ? ImVec4(0.215f, 0.22f, 0.20f, 1) : ImVec4(0.165f, 0.17f, 0.155f, 1);
                const ImVec4 bottom(0.065f, 0.068f, 0.06f, 1);
                const ImVec2 ka(P(a).x, P(a).y + press), kb(P(b).x, P(b).y + press);
                dl->AddRectFilledMultiColor(ka, kb, Col(top), Col(top), Col(bottom), Col(bottom));
                dl->AddRect(ka, kb, IM_COL32(0, 0, 0, 210), U(3.f), 0, 1.f);
                const ImVec2 ts = EvoSkin::TapeSize(IlionTheme::tapeFont, U(26.f), label);
                EvoSkin::Tape(dl, IlionTheme::tapeFont, U(26.f), ImVec2((ka.x + kb.x - ts.x) * 0.5f, (ka.y + kb.y - ts.y) * 0.5f), label, -1.f, 401);
                return pressed;
            }
            const ImVec4 fill = hov ? Mix(bg, ImVec4(1, 1, 1, 1), 0.10f) : bg;
            dl->AddRectFilled(P(a), P(b), Col(fill));
            const ImVec2 t = Measure(fBrand, 30.f, label);
            Text(fBrand, 30.f, ImVec2((a.x + b.x - t.x) * 0.5f, (a.y + b.y - t.y) * 0.5f), fg, label);
            return pressed;
        };
        const float footer = by + 30;
        dl->AddLine(P(0, footer), P(SW, footer), Col(frame), 1.f);
        if (bigKey("##SputnikSave", Lx("SAVE", "GUARDAR"), ImVec2(SW * 0.5f - 260, footer + 16), ImVec2(SW * 0.5f + 260, footer + 78),
                   rust, sand))
            SaveSettingsNow();
        DrawSaveFlash();
        {
            // Back to the full presentation, settings kept: small, in the bottom right corner
            const char* back = Lx("FULL", "COMPLETA");
            const float bw = evo ? EvoSkin::TapeSize(IlionTheme::tapeFont, U(17.f), back).x / S + 4 : Measure(fBrand, 15.f, back).x + 24;
            const float iy = footer + 33;
            At(SW - 24 - bw, iy);
            const bool pressed = ImGui::InvisibleButton("##SputnikIndustrial", Sz(bw, 28));
            if (evo)
            {
                const ImVec2 ts = EvoSkin::TapeSize(IlionTheme::tapeFont, U(17.f), back);
                EvoSkin::Tape(dl, IlionTheme::tapeFont, U(17.f), ImVec2(P(SW - 24, iy).x - ts.x, P(0, iy + 14).y - ts.y * 0.5f), back,
                              ImGui::IsItemHovered() ? 0.f : 2.f, 402);
            }
            else
            {
                dl->AddRectFilled(P(SW - 24 - bw, iy), P(SW - 24, iy + 28), Col(ImGui::IsItemHovered() ? Mix(sandPlate, ImVec4(1, 1, 1, 1), 0.1f) : sandPlate));
                centredText(ImVec2(SW - 24 - bw, iy), ImVec2(SW - 24, iy + 28), 15.f, dark, back);
            }
            if (pressed)
            {
                config->MenuUiPresentation = std::string("full");
                config->SaveMenuPreferences();
            }
        }

        {
            // The performance overlay on / off (the same setting as Home's switch): red when it is on
            const char* metrics = Lx("METRICS", "MÉTRICAS");
            const bool on = config->ShowFps.value_or_default();
            const float mw = Measure(fBrand, 15.f, metrics).x + 24;
            const ImVec2 ma(24, footer + 33), mb(24 + mw, footer + 61);
            At(ma.x, ma.y);
            if (ImGui::InvisibleButton("##SputnikMetrics", Sz(mw, 28)))
                config->ShowFps = !on;
            const bool hov = ImGui::IsItemHovered();
            if (on)
                dl->AddRectFilled(P(ma), P(mb), Col(hov ? rustLit : rust));
            else
                dl->AddRect(P(ma), P(mb), Col(hov ? sand : sandPlate), 0.f, 0, 1.5f);
            centredText(ma, mb, 15.f, sand, metrics);
        }

        // A frame generation change needs a restart: said here, as the Full presentation says it
        if (state.fgSettingsChanged)
            Text(fBrand, 15.f, ImVec2(24, by + 7), rustLit,
                 Lx("Apply and restart the game to use the new frame generation", "Aplica y reinicia el juego para usar la nueva generación de fotogramas"));
        ApplyState(ImVec2(SW - 420, by + 7), 400);


        ResizeGrip(io, config);
        ImGui::End();
        ImGui::PopStyleColor(2);
        return;
    }

    // Sidebar ------------------------------------------------------------------------------------------------------
    constexpr float side = 112.f;
    {
        if (IlionTheme::shellEvo) // EVOLUTION-593: the key strip is the same metal, set back and in shadow
        {
            EvoSkin::Metal(dl, P(0, 0), P(side, H), S, U(6.0f), ImDrawFlags_RoundCornersLeft, 2, 0.42f);
            dl->AddLine(P(side, 0), P(side, H), IM_COL32(0, 0, 0, 170), U(2.f));
            dl->AddLine(P(side + 2, 0), P(side + 2, H), IM_COL32(255, 255, 255, 28), 1.f);
        }
        else
            dl->AddRectFilled(P(0, 0), P(side, H), Col(ImVec4(0.025f, 0.03f, 0.028f, 1)), U(6.0f), ImDrawFlags_RoundCornersLeft);
        float y = 70;
        // The items share the whole strip, down to the lower edge of the panels
        const float step = std::floor((H - 14.f - 70.f + 8.f) / (float) kSectionCount);
        const float itemH = step - 8.f;

        for (int i = 0; i < kSectionCount; i++)
        {

            const ImVec2 p(8, y), q(side - 8, y + itemH);
            At(p.x, p.y);
            ImGui::PushID(i);
            if (ImGui::InvisibleButton("nav", Sz(q.x - p.x, q.y - p.y)))
            {
                section = i;
            }
            const bool hov = ImGui::IsItemHovered();
            if (hov)
            {
                ImGui::PushFont(fUi, U(17.f));
                ImGui::SetTooltip("%s", kSections[i].name[li]);
                ImGui::PopFont();
            }
            ImGui::PopID();

            const bool sel = section == i;
            if (IlionTheme::shellEvo)
            {
                // EVOLUTION-593: a black key with its name on tape; the selected one is pressed in, its lamp amber
                const ImVec2 kp = P(p), kq = P(q);
                const float press = sel ? U(2.f) : 0.f;
                dl->AddRectFilled(ImVec2(kp.x, kp.y + U(3.f)), ImVec2(kq.x, kq.y + U(3.f)), IM_COL32(6, 7, 5, 255), U(5.f));
                const ImVec4 keyTop = hov ? ImVec4(0.215f, 0.22f, 0.20f, 1) : ImVec4(0.165f, 0.17f, 0.155f, 1);
                const ImVec4 keyBottom(0.065f, 0.068f, 0.06f, 1);
                dl->AddRectFilledMultiColor(ImVec2(kp.x, kp.y + press), ImVec2(kq.x, kq.y + press), Col(keyTop), Col(keyTop),
                                            Col(keyBottom), Col(keyBottom));
                dl->AddRect(ImVec2(kp.x, kp.y + press), ImVec2(kq.x, kq.y + press), IM_COL32(0, 0, 0, 210), U(3.f), 0, 1.f);
                dl->AddLine(ImVec2(kp.x + U(3.f), kp.y + press + 1), ImVec2(kq.x - U(3.f), kp.y + press + 1), IM_COL32(255, 255, 255, 34));
                const ImU32 evoIc = Col(sel ? pal::Yellow : pal::Text, sel || hov ? 1.f : 0.8f);
                ImFont* tf = IlionTheme::tapeFont != nullptr ? IlionTheme::tapeFont : fUi;
                const float tilt = (float) ((i * 37) % 5 - 2) * 0.9f;
                const float pressU = press / S;
                // No icon: the key is the tape, as large as it fits, centred
                (void) evoIc;
                (void) pressU;
                const char* label = kSections[i].caps[li];
                const float room = (kq.x - kp.x) - U(10.f);
                float fs = 19.f;
                while (fs > 9.f && EvoSkin::TapeSize(tf, U(fs), label).x > room)
                    fs -= 0.5f;
                const ImVec2 ts = EvoSkin::TapeSize(tf, U(fs), label);
                EvoSkin::Tape(dl, tf, U(fs), ImVec2((kp.x + kq.x) * 0.5f - ts.x * 0.5f, (kp.y + kq.y) * 0.5f - ts.y * 0.5f + press), label,
                              tilt, 100 + i);
                if (sel)
                    LedAt(dl, ImVec2(p.x + 10, p.y + 10), 4.5f, Led::Yellow);
                if (sectionLed[i] != Led::Off)
                    LedAt(dl, ImVec2(q.x - 14, p.y + 14), 5.f, sectionLed[i]);
                y += step;
                continue;
            }
            const ImVec4 top = sel ? ImVec4(0.11f, 0.075f, 0.04f, 1) : (hov ? pal::PanelHi : pal::Panel);
            const ImVec4 bottom = Mix(top, ImVec4(0, 0, 0, 1), 0.4f);
            dl->AddRectFilledMultiColor(P(p), P(q), Col(top), Col(top), Col(bottom), Col(bottom));
            if (sel)
                for (int k = 4; k >= 1; k--)
                    dl->AddRect(P(p.x - k, p.y - k), P(q.x + k, q.y + k), Col(pal::Orange, 0.07f * (5 - k) * IlionTheme::shellGlow), U(7.f), 0, 1.f);
            dl->AddRect(P(p), P(q), Col(sel ? pal::Orange : pal::Line), U(6.f), 0, sel ? U(2.f) : 1.f);
            const ImU32 ic = Col(sel ? pal::Orange : (hov ? pal::Text : pal::Text2));

            {
                Icon(i, ImVec2((p.x + q.x) * 0.5f, p.y + itemH * 0.4f), 34.f, ic);
                const char* caps = kSections[i].caps[li];
                float fs = 16.f;
                while (fs > 11.f && Measure(fUi, fs, caps).x > q.x - p.x - 8)
                    fs -= 1.f;
                const ImVec2 ts = Measure(fUi, fs, caps);
                Text(fUi, fs, ImVec2((p.x + q.x - ts.x) * 0.5f, p.y + itemH * 0.69f), sel ? pal::Orange : pal::Text, caps);
            }

            // Activity pilot, apart from the selection
            if (sectionLed[i] != Led::Off)
                LedAt(dl, ImVec2(q.x - 14, p.y + 14), 5.f, sectionLed[i]);
            y += step;
        }
    }

    const float x0 = side + 16, x1 = W - 18;

    // Top strip: brand, the game and what it runs at ---------------------------------------------------------------
    {
        const float brandW = Measure(fBrand, 46.f, "EVOLUTION-593").x;
        if (IlionTheme::shellEvo)
        {
            // EVOLUTION-593: the name painted on the metal, the version on a Dymo strip
            Text(fBrand, 46.f, ImVec2(21 + side, 6), ImVec4(0, 0, 0, 0.45f), "EVOLUTION-593");
            Text(fBrand, 46.f, ImVec2(20 + side, 4), EvoSkin::kCream, "EVOLUTION-593");
            EvoSkin::Dymo(dl, fUi, U(15.f), P(20 + side + brandW + 20, 16), (std::string("V ") + BuildInfo::IlionVersion()).c_str(), -2.f);
        }
        else
        {
            Text(fBrand, 46.f, ImVec2(20 + side, 4), pal::Green, "EVOLUTION-593");
            for (int i = 1; i <= 3; i++)
                dl->AddText(fBrand, U(46.f), P(20 + side, 4), Col(pal::Green, 0.06f), "EVOLUTION-593");
            Text(fUi, 16.f, ImVec2(20 + side + brandW + 22, 14), pal::Dim, (std::string("v") + BuildInfo::IlionVersion()).c_str());
        }
        {
            // ILION v1.4.1.1: SPUTNIK, a small rust key left of the language selector (16 apart); it changes the
            // presentation only
            const float kw = Measure(fBrand, 13.f, "EVO MINI").x + 18;
            const ImVec2 ka(x1 - 240 - 16 - kw, 20), kb(x1 - 240 - 16, 42);
            // The header's notices area is drawn over this place later: the key reads the mouse over its own rectangle
            const bool hov = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                             ImGui::IsMouseHoveringRect(P(ka), P(kb), false) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
            const bool pressed = hov && ImGui::IsMouseReleased(ImGuiMouseButton_Left);
            dl->AddRectFilled(P(ka), P(kb), Col(hov ? ImVec4(0.66f, 0.21f, 0.15f, 1.f) : ImVec4(0.55f, 0.16f, 0.12f, 1.f)), U(2.f));
            Text(fBrand, 13.f, ImVec2(ka.x + 9, ka.y + 2), ImVec4(0.92f, 0.87f, 0.74f, 1.f), "EVO MINI");
            if (pressed)
            {
                config->MenuUiPresentation = std::string("sputnik");
                config->SaveMenuPreferences();
            }
        }

        // Update and config notices of the classic header, in the free part of the strip
        PushContentStyle();
        ImGui::PushFont(fUi, U(15.f));
        if (BeginArea("##ShellNotices", ImVec2(x0 + 360, 6), ImVec2(x1 - 250, 74)))
            RenderMainMenuHeaderMessages(ctx);
        ImGui::EndChild();

        // Language of the menu, the same list as before
        if (BeginArea("##ShellLanguage", ImVec2(x1 - 240, 14), ImVec2(x1, 70)))
        {
            PushComboStyle();
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, Sz(10.f, 8.f));
            RenderLanguageSelector(config);
            ImGui::PopStyleVar();
            PopComboStyle();
        }
        ImGui::EndChild();
        ImGui::PopFont();
        PopContentStyle();

        const ImVec2 a(x0, 78), b(x1, 238);
        PanelRect(a, b);
        const float fx = (std::max)(a.x + 560, b.x - 600);
        for (float x = a.x + 420; IlionTheme::shellDecor && x < fx - 40; x += 14)
            dl->AddLine(P(x, a.y + 1), P(x - 60, b.y - 1), Col(pal::Line, 0.45f), 1.f);

        // ILION Advisor's module: the centre of the header, between the game and the figures
        const float advX0 = a.x + std::clamp((fx - 40 - a.x) * 0.40f, 300.f, 420.f);
        const float advX1 = fx - 34;

        const char* currentGameLabel = Lx("CURRENT GAME", "JUEGO ACTUAL");
        Text(fUi, 16.f, ImVec2(a.x + 22, a.y + 18), pal::Yellow, currentGameLabel);
        const std::string game = !state.gameName.empty() ? state.gameName : state.gameExe;
        // ILION v1.4.0: where the left column's content really ends (label, game name as drawn, API · ILION ACTIVE)
        float leftEnd = a.x + 22 + Measure(fUi, 16.f, currentGameLabel).x;
        {
            const char* shownGame = game.empty() ? "-" : game.c_str();
            const float room = advX0 - 14 - (a.x + 22);
            float gs = 44.f;
            while (gs > 26.f && Measure(fUi, gs, shownGame).x > room)
                gs -= 2.f;
            dl->PushClipRect(P(a.x, a.y), P(advX0 - 10, b.y), true);
            Text(fUi, gs, ImVec2(a.x + 22, a.y + 40 + (44.f - gs) * 0.5f), pal::Text, shownGame);
            dl->PopClipRect();
            leftEnd = (std::max)(leftEnd, (std::min)(a.x + 22 + Measure(fUi, gs, shownGame).x, advX0 - 10));
        }

        std::string api = ApiName(state.api);
        if (IdentifyGpu::gameUsesDxvk())
            api += " (DXVK)";
        else if (IdentifyGpu::gameUsesVkd3dProton())
            api += " (VKD3D)";
        Text(fUi, 20.f, ImVec2(a.x + 22, a.y + 108), pal::Text2, api.c_str());
        const float sep = a.x + 22 + Measure(fUi, 20.f, api.c_str()).x + 18;
        dl->AddLine(P(sep, a.y + 110), P(sep, a.y + 130), Col(pal::Line), 1.f);
        // The menu is drawn by ILION inside the game: ILION is running
        // ILION Advisor: facts once a second while the menu is open, the suggestion changes only after holding 5 s
        advisorUpdate();

        // ILION AL DÍA / ILION TERMINAL in the box Advisor used (its facts are still gathered above). ILION v1.4.0: the
        // same box (same width and height), centred in the real space between the end of the left column and the FPS
        // figure (drawn from fx - 4). It only moves left, and keeps at least 14 px from the left column's content
        const char* activeLabel = Lx("EVO-593 ACTIVE", "EVO-593 ACTIVO");
        leftEnd = (std::max)(leftEnd, sep + 44 + Measure(fUi, 20.f, activeLabel).x);
        const float boxW = advX1 - advX0;
        const float rightStart = fx - 4;
        const float centred = leftEnd + ((rightStart - leftEnd) - boxW) * 0.5f;
        const float boxX0 = (std::min)(advX0, (std::max)(centred, leftEnd + 14));
        if (boxW > 200)
            HomePanel::Draw(dl, P(boxX0, a.y + 10), P(boxX0 + boxW, b.y - 10), ctx.frameTime);

        // The diagnosis: hardware, the six answers with their level, reasons and warnings. It changes nothing
        advisorDiagnosis();

        // The pilot centred on the line of its text, its glow clear of the letters
        const float activeY = a.y + 108 + Measure(fUi, 20.f, "I").y * 0.5f;
        LedAt(dl, ImVec2(sep + 24, activeY), 6.f, Led::Green);
        Text(fUi, 20.f, ImVec2(sep + 44, a.y + 108), pal::Green, activeLabel);

        // FPS and frame time measured by ILION in this game
        const double ft = ctx.frameTime;
        const bool measured = std::isfinite(ft) && ft > 0.0;
        // The FPS figure in the colour of its band (the same counter, no smoothing added)
        const double fpsNow = measured ? 1000.0 / ft : 0.0;
        const ImVec4 fpsColour = !measured ? pal::Text : IlionTheme::FpsBand(fpsNow); // the shared criterion
        const std::string ftText = measured ? StrFmt("%.1f ms", ft) : std::string("-");
        if (IlionTheme::shellEvo)
        {
            // EVOLUTION-593: a moving-coil meter (0-500, red under 30), the exact figure in an amber window below it
            // and the frame time on tape
            static float needle = 0.f;
            EvoSkin::Meter(dl, P(fx - 8, a.y + 4), P(fx + 156, a.y + 98), (float) fpsNow, 500.f, 30.f, needle, fUi, U(11.f), "FPS");
            const ImVec2 wa = P(fx - 8, a.y + 104), wb = P(fx + 78, a.y + 136);
            dl->AddRectFilled(wa, wb, IM_COL32(16, 12, 5, 255), U(3.f));
            dl->AddRect(wa, wb, IM_COL32(0, 0, 0, 220), U(3.f), 0, 1.f);
            const std::string fpsText = measured ? StrFmt("%.0f", fpsNow) : std::string("-");
            const ImVec2 fs = Measure(fUi, 28.f, fpsText.c_str());
            Text(fUi, 28.f, ImVec2(fx + 35 - fs.x * 0.5f, a.y + 120 - fs.y * 0.5f), fpsColour, fpsText.c_str());
            EvoSkin::Tape(dl, IlionTheme::tapeFont, U(15.f), P(fx + 86, a.y + 107), ftText.c_str(), 2.f, 61);
        }
        else
        {
            Text(fUi, 18.f, ImVec2(fx, a.y + 16), pal::Text2, "FPS");
            Text(fUi, 64.f, ImVec2(fx - 4, a.y + 34), fpsColour, measured ? StrFmt("%.0f", fpsNow).c_str() : "-");
            Text(fUi, 16.f, ImVec2(fx, a.y + 110), pal::Text2, "Frame Time");
            Text(fUi, 16.f, ImVec2(fx + 92, a.y + 110), pal::Green, ftText.c_str());
        }
        const float gauge = measured ? (float) std::clamp(ft / 33.3, 0.0, 1.0) : 0.0f;
        dl->AddRectFilled(P(fx, a.y + 138), P(fx + 130, a.y + 142), Col(pal::Line));
        dl->AddRectFilled(P(fx, a.y + 138), P(fx + 130 * gauge, a.y + 142), Col(pal::Green));
        Text(fUi, 13.f, ImVec2(fx, a.y + 146), pal::Dim, Lx("measured by EVOLUTION-593", "medido por EVOLUTION-593"));

        // Frame time graph: the last 120 frames
        const ImVec2 ga(fx + 190, a.y + 20), gb(b.x - 22, a.y + 108);
        dl->AddRect(P(ga), P(gb), Col(pal::Line));
        const auto& times = state.frameTimes;
        const size_t count = (std::min)(times.size(), (size_t) 120);
        double top = 33.3;
        for (size_t i = times.size() - count; i < times.size(); i++)
            top = (std::max)(top, times[i]);
        top = std::ceil(top);
        Text(fUi, 14.f, ImVec2(ga.x - 26, ga.y - 2), pal::Text2, StrFmt("%.0f", top).c_str());
        Text(fUi, 14.f, ImVec2(ga.x - 26, ga.y + 36), pal::Text2, StrFmt("%.0f", top * 0.5).c_str());
        Text(fUi, 14.f, ImVec2(ga.x - 18, gb.y - 14), pal::Text2, "0");
        Text(fUi, 22.f, ImVec2(gb.x - Measure(fUi, 22.f, ftText.c_str()).x, a.y - 1), pal::Green, ftText.c_str());

        if (count > 1)
        {
            ImVec2 pts[120];
            for (size_t i = 0; i < count; i++)
            {
                const double v = std::clamp(times[times.size() - count + i], 0.0, top);
                pts[i] = P(ga.x + (gb.x - ga.x) * i / (float) (count - 1), gb.y - (gb.y - ga.y) * (float) (v / top));
            }
            dl->AddPolyline(pts, (int) count, Col(pal::Green), 0, U(1.6f));
        }

        // Hardware: what HWiNFO or Afterburner report (the readings of the overlay), RAM from Windows
        const auto snapshot = HwTelemetry::Get();
        const bool stale = snapshot.polledTick == 0 || GetTickCount64() - snapshot.polledTick > 5000;
        const auto reading = [&](HwTelemetry::Metric metric) -> const HwTelemetry::Value*
        {
            const auto& v = snapshot.values[metric];
            return !stale && v.valid ? &v : nullptr;
        };

        static ULONGLONG ramTick = 0;
        static MEMORYSTATUSEX memory {};
        if (GetTickCount64() - ramTick > 1000)
        {
            memory.dwLength = sizeof(memory);
            if (!GlobalMemoryStatusEx(&memory))
                memory.ullTotalPhys = 0;
            ramTick = GetTickCount64();
        }

        const auto* gpu = reading(HwTelemetry::GpuUsage);
        const auto* cpu = reading(HwTelemetry::CpuUsage);
        const auto* vramUsed = reading(HwTelemetry::VramUsed);
        const auto* vramTotal = reading(HwTelemetry::VramTotal);
        const std::string ram = memory.ullTotalPhys == 0 ? std::string("-")
                                                         : StrFmt("%.1f/%.0f GB",
                                                                  (memory.ullTotalPhys - memory.ullAvailPhys) / 1073741824.0,
                                                                  memory.ullTotalPhys / 1073741824.0);
        const std::string head = StrFmt("GPU %s  |  CPU %s  |  VRAM ", gpu != nullptr ? StrFmt("%.0f%%", gpu->value).c_str() : "-",
                                        cpu != nullptr ? StrFmt("%.0f%%", cpu->value).c_str() : "-");
        const std::string usedText = vramUsed == nullptr ? std::string("-") : StrFmt("%.1f", vramUsed->value / 1024.0f);
        const std::string totalText = vramUsed == nullptr ? std::string() : vramTotal != nullptr ? StrFmt("/%.0f GB", vramTotal->value / 1024.0f) : std::string(" GB");
        const std::string tail = StrFmt("  |  RAM %s", ram.c_str());

        // The VRAM in use: white under 8 GB, yellow up to 12, electric blue up to 16, red above
        const float usedGb = vramUsed != nullptr ? vramUsed->value / 1024.0f : 0.0f;
        const ImVec4 vramColour = vramUsed == nullptr ? pal::Text2
                                  : usedGb < 8.0f     ? pal::Text
                                  : usedGb <= 12.0f   ? pal::Yellow
                                  : usedGb <= 16.0f   ? ImVec4(0.25f, 0.70f, 1.00f, 1.f)
                                                      : pal::Red;
        float hx = ga.x;
        Text(fUi, 15.f, ImVec2(hx, a.y + 124), pal::Text2, head.c_str());
        hx += Measure(fUi, 15.f, head.c_str()).x;
        Text(fUi, 15.f, ImVec2(hx, a.y + 124), vramColour, usedText.c_str());
        hx += Measure(fUi, 15.f, usedText.c_str()).x;
        Text(fUi, 15.f, ImVec2(hx, a.y + 124), pal::Text2, (totalText + tail).c_str());
    }

    // Section header with the interface mode -----------------------------------------------------------------------
    const Section& sec = kSections[section];
    {
        // A low band: icon, name and what the section is for on one line
        const ImVec2 a(x0, 252), b(x1, 302);
        PanelRect(a, b);
        Icon(section, ImVec2(a.x + 30, a.y + 25), 28.f, Col(pal::Green));
        float titleW = Measure(fBrand, 26.f, sec.caps[li]).x;
        if (IlionTheme::shellEvo) // EVOLUTION-593: the section's name written on tape
            titleW = EvoSkin::Tape(dl, IlionTheme::tapeFont, U(22.f), P(a.x + 54, a.y + 8), sec.name[li], -1.5f, 50 + section).x / S;
        else
            Text(fBrand, 26.f, ImVec2(a.x + 58, a.y + 9), pal::Green, sec.caps[li]);
        const float subX = a.x + 58 + titleW + 22;
        dl->AddLine(P(subX - 11, a.y + 15), P(subX - 11, a.y + 35), Col(pal::Line), 1.f);

        // ILION v1.4.1: on every tab, against the band's right edge, what doesn't change between tabs: the GPU (in its
        // maker's colour), the resolution (the internal one plain, the final one cyan, as Home shows them) and the
        // driver. The section's subtitle keeps the room left of it; a narrow window shows the subtitle alone
        const auto& gpuHeader = HeaderGpu();
        std::vector<std::vector<HeaderPiece>> facts;
        if (!gpuHeader.name.empty())
            facts.push_back({ { "GPU ", pal::Text2 }, { gpuHeader.name, gpuHeader.colour } });

        if (feature != nullptr && feature->IsInited() && !feature->IsFrozen() && feature->RenderWidth() > 0)
            facts.push_back({ { StrFmt("%ux%u", feature->RenderWidth(), feature->RenderHeight()), pal::Text },
                              { " -> ", pal::Text2 },
                              { StrFmt("%ux%u", feature->TargetWidth(), feature->TargetHeight()), IlionTheme::InfoCyan } });
        else if (state.currentSwapchainDesc.BufferDesc.Width > 0)
            facts.push_back({ { StrFmt("%ux%u", state.currentSwapchainDesc.BufferDesc.Width, state.currentSwapchainDesc.BufferDesc.Height),
                                IlionTheme::InfoCyan } });

        if (!gpuHeader.driver.empty())
            facts.push_back({ { std::string(Lx("Driver ", "Driver ")), pal::Text2 }, { gpuHeader.driver, pal::Text } });

        const float factsRight = b.x - 18;
        const float factsLeft = HeaderFacts(fUi, 17.f, factsRight, a.y + 15, a.y + 15, a.y + 35, facts, false);
        const bool showFacts = !facts.empty() && factsLeft - 22.f > subX + 160.f;

        dl->PushClipRect(P(subX, a.y), P(showFacts ? factsLeft - 22.f : b.x - 12, b.y), true);
        Text(fUi, 17.f, ImVec2(subX, a.y + 15), pal::Text2, sec.sub[li]);
        dl->PopClipRect();

        if (showFacts)
            HeaderFacts(fUi, 17.f, factsRight, a.y + 15, a.y + 15, a.y + 35, facts, true);
    }

    const ImVec2 a(x0, 316), b(x1, H - 16);

    // INFO ILION: the tips of the info line and the two buttons of the classic footer
    const auto infoBar = [&](ImVec2 ia, ImVec2 ib)
    {
        PanelRect(ia, ib);
        const float midY = ia.y + (ib.y - ia.y) * 0.5f;
        const bool on = config->IlionInfoLine.value_or_default();
        Icon(8, ImVec2(ia.x + 34, midY), 26.f, Col(pal::Yellow));

        At(ia.x + 60, ia.y + 6);
        if (ImGui::InvisibleButton("##InfoOnOff", Sz(Measure(fUi, 19.f, "INFO EVOLUTION-593").x + 50, 30)))
        {
            config->IlionInfoLine = !on;
            config->SaveMenuPreferences();
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::PushFont(fUi, U(16.f));
            WrappedTooltip("%s", Tr("INFO EVOLUTION-593: short tips about the technologies EVOLUTION-593 uses.\nOFF stops the line and its animation."));
            ImGui::PopFont();
        }
        Text(fUi, 19.f, ImVec2(ia.x + 66, ia.y + 9), pal::Yellow, on ? "INFO EVOLUTION-593" : "INFO EVOLUTION-593  (OFF)");

        const float buttons = 160 + 12 + 130;
        // The line advances its own animation with every draw: once a frame, so two calls can't mix two messages
        static int infoFrame = -1;
        const bool drawLine = infoFrame != ImGui::GetFrameCount();
        infoFrame = ImGui::GetFrameCount();
        IlionInfo::flatText = true;
        if (drawLine)
            IlionInfo::Draw(dl, P(ia.x + 66, ia.y + 38), P(ib.x - buttons - 40, ia.y + 72), on, fUi, std::floor(U(17.f)), &Ilion::Tr,
                        Tone(pal::Text), Tone(pal::Yellow), Tone(pal::Bg), Tone(pal::Line));

        At(ib.x - 160 - 12 - 130 - 20, midY - 22);
        if (Button("##ShellSave", Tr("Save Settings"), ImVec2(160, 44)))
            SaveSettingsNow();
        DrawSaveFlash();
        At(ib.x - 130 - 20, midY - 22);
        if (Button("##ShellClose", Tr("Close"), ImVec2(130, 44)))
            CloseMainMenu(io);
    };

    // Content of a tab of the classic menu inside a panel, in the palette of the new interface
    const auto tabPanel = [&](int tab, ImVec2 c, ImVec2 d, const char* id, const ShellLayout* layout, int flow)
    {
        PanelRect(c, d);
        PushContentStyle();
        ImGui::PushFont(fUi, U(17.f));
        if (BeginArea(id, ImVec2(c.x + 12, c.y + 12), ImVec2(d.x - 12, d.y - 12)))
        {
            // Controls of a proportionate length where a tab keeps one column
            ImGui::PushItemWidth((std::min)(ImGui::GetContentRegionAvail().x * 0.55f, U(460.f)));
            const bool dense = layout == &lStatus || layout == &lCompat || layout == &lLog;
            if (dense)
            {
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, Sz(10.f, 5.f));
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, Sz(9.f, 5.f));
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, Sz(14.f, 10.f));
            }
            RenderMenuTabBody(ctx, tab, true, layout, flow);
            if (dense)
                ImGui::PopStyleVar(3);
            ImGui::PopItemWidth();
        }
        ImGui::EndChild();
        ImGui::PopFont();
        PopContentStyle();
    };

    // Sections ------------------------------------------------------------------------------------------------------
    // EVOLUTION-593: the AMD-only GPU tuning module is gone; its section index stays reserved and is never shown
    if (section == 0)
    {
        // Home: Upscaling and Frame Generation on top, latency and FPS under them; the same functions as the modules.
        // ILION 1.5: each card measures what its controls need (last frame) and the two rows share the height by it,
        // so no card scrolls while everything fits; the top row keeps at least its former 300
        static float homeNeed[3] = { 0.0f, 0.0f, 0.0f }; // content heights of Upscaling, Frame Generation, Latency
        const float rowBottom = b.y - 100;
        const float chrome = 54.f + 10.f; // title row above the controls and the margin under them
        const float available = rowBottom - a.y - 16.f;
        const float topNeed = (std::max)(homeNeed[0], homeNeed[1]) + chrome;
        const float bottomNeed = homeNeed[2] + chrome;
        // ILION 1.5 beta 8: each row gets what it needs and the room left is split in two, so neither row scrolls nor
        // keeps a band of empty space; short of room the latency row keeps what it needs first
        float topHeight = topNeed + (std::max)(0.f, available - topNeed - bottomNeed) * 0.5f;
        if (topHeight + bottomNeed > available)
            topHeight = (std::max)(200.f, available - bottomNeed);
        topHeight = (std::min)(topHeight, available - 120.f);
        const float rowSplit = a.y + topHeight;
        const float half = a.x + (b.x - a.x) * 0.5f;

        const auto card = [&](const char* id, int icon, const char* title, Led led, ImVec2 p, ImVec2 q, float& need,
                              const auto& controls)
        {
            PanelRect(p, q);
            Icon(icon, ImVec2(p.x + 30, p.y + 26), 26.f, Col(pal::Green));
            Text(fUi, 19.f, ImVec2(p.x + 56, p.y + 14), pal::Text, title);
            LedAt(dl, ImVec2(q.x - 22, p.y + 24), 6.f, led);
            dl->AddLine(P(p.x + 14, p.y + 46), P(q.x - 14, p.y + 46), Col(pal::Line));

            PushContentStyle();
            ImGui::PushFont(fUi, U(17.f));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, Sz(10.f, 6.f));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, Sz(10.f, 5.f));
            if (BeginArea(id, ImVec2(p.x + 16, p.y + 54), ImVec2(q.x - 12, q.y - 6)))
            {
                controls();
                need = ImGui::GetCursorPosY() / IlionShell::U(1.f); // in layout units, as the panel coordinates
            }
            ImGui::PopStyleVar(2);
            ImGui::EndChild();
            ImGui::PopFont();
            PopContentStyle();
        };

        // Upscaling: technology and implementation, the catalogue and selection of the module
        card("##HomeUp", 1, kSections[1].name[li], sectionLed[1], ImVec2(a.x, a.y), ImVec2(half - 8, rowSplit),
             homeNeed[0], homeUpscaling);

        // Frame generation: input, output and variant (the module's selectors and their conditions), then on/off,
        // the multiplier and the states
        card("##HomeFg", 2, kSections[2].name[li], fgLed, ImVec2(half + 8, a.y), ImVec2(b.x, rowSplit),
             homeNeed[1], homeFrameGen);

        // Latency and FPS: the quick switches of fakenvapi (XeLL, LatencyFleX, Reflex), V-Sync, the FPS limit and the overlay
        card("##HomeLat", 3, kSections[3].name[li], sectionLed[3], ImVec2(a.x, rowSplit + 16), ImVec2(b.x, rowBottom),
             homeNeed[2], homeLatency);

        infoBar(ImVec2(a.x, b.y - 84), b);
    }
    else if (section == 1)
    {
        // Upscaling: the catalogue of the families ILION has here, and the panel of the one picked
        const auto catalog = GatherUpscalers(feature);
        static const int order[] = { FamFsr4, FamHelix, FamDlss4, FamXess, FamFsr31, FamFsr2, FamFfx };

        FollowFamily(catalog);

        const float split = a.x + (b.x - a.x) * 0.36f;
        const ImVec2 la = a, lb(split, b.y);
        PanelRect(la, lb);
        Text(fUi, 20.f, ImVec2(la.x + 20, la.y + 18), pal::Text,
             Lx("UPSCALER CATALOGUE", "CATÁLOGO DE ESCALADORES"));

        const char* filters[] = { Lx("All", "Todos"), "AMD", "NVIDIA", "Intel",
                                  Lx("Community", "Comunidad") };
        At(lb.x - 20 - 170, la.y + 10);
        PushComboStyle();
        ImGui::SetNextItemWidth(U(170));
        IlionTheme::ShellComboLimit("##UpFilter");
        if (ImGui::BeginCombo("##UpFilter", filters[upFilter], ImGuiComboFlags_HeightLarge))
        {
            for (int i = 0; i < 5; i++)
                if (ImGui::Selectable(filters[i], i == upFilter))
                    upFilter = i;
            ImGui::EndCombo();
        }
        PopComboStyle();

        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, Tone(pal::Line));
        if (BeginArea("##UpList", ImVec2(la.x + 12, la.y + 66), ImVec2(lb.x - 12, lb.y - 12)))
        {
            for (const int family : order)
            {
                if (!catalog.present[family])
                    continue;
                const FamilyLook look = LookOf(family);
                if (upFilter > 0 && look.filter != upFilter)
                    continue;

                const ImVec2 p = Q(ImGui::GetCursorScreenPos());
                const float w = ImGui::GetContentRegionAvail().x / S - 6;
                ImGui::PushID(family);
                if (ImGui::InvisibleButton("row", Sz(w, 66)))
                    upFamily = family;
                const bool hov = ImGui::IsItemHovered();
                ImGui::PopID();

                const bool on = upFamily == family;
                ImDrawList* ldl = ImGui::GetWindowDrawList();
                const ImVec2 q(p.x + w, p.y + 66);
                ldl->AddRectFilled(P(p), P(q), Col(on ? Mix(pal::Panel, pal::Green, 0.07f) : (hov ? pal::PanelHi : pal::Panel)), U(4.f));
                if (on)
                    for (int k = 3; k >= 1; k--)
                        ldl->AddRect(P(p.x - k + 1, p.y - k + 1), P(q.x + k - 1, q.y + k - 1), Col(pal::Green, 0.08f * (4 - k) * IlionTheme::shellGlow), U(5.f));
                ldl->AddRect(P(p), P(q), Col(on ? pal::Green : pal::Line), U(4.f), 0, on ? U(1.8f) : 1.f);
                Badge(ImVec2(p.x + 12, p.y + 9), 48.f, look.badge, look.tint);
                Text(fUi, 21.f, ImVec2(p.x + 76, p.y + 10), pal::Text, familyNames[family]);
                Text(fUi, 16.f, ImVec2(p.x + 76, p.y + 38), pal::Text2, look.subtitle);
                LedAt(ldl, ImVec2(q.x - 56, p.y + 33), 7.f, LedOfRank(FamilyRank(catalog, family)));
                Icon(9, ImVec2(q.x - 24, p.y + 33), 22.f, Col(pal::Text2));
                ImGui::Dummy(Sz(0, 4));
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor(3);

        // Panel of the family picked: its state and its upscalers; the selection runs through ILION's own selector
        const ImVec2 pa(split + 16, a.y), pb = b;
        const UpscalerVariant* best = nullptr;
        const int rank = FamilyRank(catalog, upFamily, &best);
        const FamilyLook look = LookOf(upFamily);
        bool usable = false;
        std::string reason;
        for (const auto& v : catalog.variants)
        {
            if (v.family != upFamily)
                continue;
            usable = usable || v.usable;
            if (!v.usable && reason.empty())
                reason = v.reason;
        }

        PanelRect(pa, ImVec2(pb.x, pa.y + 104));
        Badge(ImVec2(pa.x + 16, pa.y + 14), 76.f, look.badge, look.tint);
        dl->PushClipRect(P(pa.x, pa.y), P(pb.x - 190, pa.y + 104), true);
        Text(fUi, 32.f, ImVec2(pa.x + 112, pa.y + 14), pal::Text,
             (std::string(familyNames[upFamily]) + " - " + look.subtitle).c_str());
        dl->PopClipRect();

        At(pa.x + 112, pa.y + 58);
        const char* stateText = rank == 3   ? Lx("Loaded and active", "Cargado y activo")
                                : rank == 2 ? Lx("Loaded", "Cargado")
                                : rank == 1 ? Lx("Chosen, not running yet", "Elegido, aún sin ejecutarse")
                                : usable    ? Lx("Available", "Disponible")
                                            : Lx("Not available here", "No disponible aquí");
        Pill(stateText, usable || rank > 0 ? LedOfRank(rank) : Led::Red);
        ImGui::SameLine(0, U(18));
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + U(6));
        const float pillEnd = Q(ImGui::GetCursorScreenPos()).x;
        dl->PushClipRect(P(pillEnd, pa.y + 50), P(pb.x - 190, pa.y + 104), true);
        Label(usable ? Lx("Compatible with this game and GPU", "Compatible con este juego y GPU")
                     : reason.c_str(),
              usable ? pal::Text2 : pal::Red, 16.f);
        dl->PopClipRect();


        const ImVec2 c(pa.x, pa.y + 118), dFull(pb.x, pb.y - 98);
        const float mx = c.x + (dFull.x - c.x) * 0.57f;
        const ImVec2 d(mx - 8, dFull.y);
        PanelRect(c, d);

        // Upscaling monitor: what runs, from the running feature and the dispatch diagnostics
        {
            const ImVec2 m0(mx + 8, c.y), m1(dFull.x, dFull.y);
            PanelRect(m0, m1, false, &pal::Green);
            dl->PushClipRect(P(m0.x + 2, m0.y + 2), P(m1.x - 2, m1.y - 2), true);
            Text(fUi, 15.f, ImVec2(m0.x + 18, m0.y + 14), pal::Text2,
                 Lx("UPSCALING MONITOR", "MONITOR DE ESCALADO"));
            LedAt(dl, ImVec2(m1.x - 40, m0.y + 30), 6.f, upscalerOn ? Led::Green : upscalerIdle ? Led::Yellow : Led::Off);

            // The technology in the radioactive yellow of ILION
            const std::string tech = upscalerOn || upscalerIdle ? UpscalerLabel(feature) : std::string(Tr("None"));
            // "FSR 4.1.2" in yellow, what follows it ("· Driver (via SDK)") in white
            {
                const size_t cut = tech.find(" \xC2\xB7");
                const size_t paren = tech.find(" (");
                const size_t split = cut != std::string::npos ? cut : paren;
                const bool known = upscalerOn || upscalerIdle;
                const std::string first = split != std::string::npos ? tech.substr(0, split) : tech;
                Text(fUi, 28.f, ImVec2(m0.x + 18, m0.y + 38), known ? pal::Yellow : pal::Text2, first.c_str());
                if (split != std::string::npos)
                    Text(fUi, 28.f, ImVec2(m0.x + 18 + Measure(fUi, 28.f, first.c_str()).x, m0.y + 38), pal::Text, tech.substr(split).c_str());
            }

            std::string impl = "-";
            if (upscalerOn && RunsSwitchedFfx(feature->GetUpscalerType()))
                impl = Tr(FfxApiProxy::SrDiagGetSnapshot().activeName.c_str());
            else if (best != nullptr && rank == 3)
                impl = best->name;
            Text(fUi, 16.f, ImVec2(m0.x + 18, m0.y + 76), pal::Text2,
                 (std::string(Lx("Implementation", "Implementación")) + ":  " + impl).c_str());

            const char* runState = upscalerOn     ? Lx("Running", "En ejecución")
                                   : upscalerIdle ? Tr("Idle")
                                                  : Lx("Not running", "Sin ejecutar");
            At(m0.x + 18, m0.y + 102);
            Pill(runState, upscalerOn ? Led::Green : upscalerIdle ? Led::Yellow : Led::Off);

            // The file that runs: its version and its path, as the loader reports them
            std::wstring dllPath;
            std::string fileVersion;
            if (upscalerOn && RunsSwitchedFfx(feature->GetUpscalerType()))
                dllPath = FfxApiProxy::Dx12Module_SR_Path();
            if (best != nullptr && rank == 3 && best->entry != nullptr)
            {
                if (dllPath.empty())
                    dllPath = best->entry->path;
                fileVersion = best->entry->fileVersion;
            }
            // The version at the right of the state when both fit with 14 of room between them, else on its own line
            float ys = 0.f;
            if (!fileVersion.empty())
            {
                const std::string version = std::string(Tr("File version")) + ": " + fileVersion;
                const float versionW = Measure(fUi, 15.f, version.c_str()).x;
                const float stateEnd = m0.x + 18 + Measure(fUi, 18.f, runState).x + 46;
                if (stateEnd + 14 + versionW <= m1.x - 18)
                    Text(fUi, 15.f, ImVec2(m1.x - 18 - versionW, m0.y + 109), pal::Text2, version.c_str());
                else
                {
                    Text(fUi, 15.f, ImVec2(m0.x + 18, m0.y + 140), pal::Text2, version.c_str());
                    ys = 24.f;
                }
            }

            // Resolution: what the game renders in white, what reaches the screen in yellow
            if (upscalerOn && feature->RenderWidth() > 0)
            {
                const std::string in = StrFmt("%ux%u", feature->RenderWidth(), feature->RenderHeight());
                const std::string out = StrFmt("%ux%u", feature->TargetWidth(), feature->TargetHeight());
                float x = m0.x + 18;
                Text(fUi, 22.f, ImVec2(x, m0.y + 146 + ys), pal::Text, in.c_str());
                x += Measure(fUi, 22.f, in.c_str()).x;
                Text(fUi, 22.f, ImVec2(x, m0.y + 146 + ys), pal::Text2, "  ->  ");
                x += Measure(fUi, 22.f, "  ->  ").x;
                Text(fUi, 22.f, ImVec2(x, m0.y + 146 + ys), pal::Yellow, out.c_str());
                const float factor = (float) feature->TargetWidth() / feature->RenderWidth();
                Text(fUi, 15.f, ImVec2(m0.x + 18, m0.y + 176 + ys), pal::Text2,
                     StrFmt("%s %.2fx  ·  %s %.0f%%", Lx("Factor", "Factor"), factor,
                            Lx("rendered pixels", "píxeles renderizados"), 100.0f / (factor * factor))
                         .c_str());
            }

            // Upscaler GPU time: its average and a short graph of the last frames, as measured by OptiScaler
            const auto& times = state.upscaleTimes;
            const size_t count = (std::min)(times.size(), (size_t) 120);
            double sum = 0.0, top = 1.0;
            int valid = 0;
            for (size_t k = times.size() - count; k < times.size(); k++)
            {
                if (times[k] > 0.0)
                {
                    sum += times[k];
                    valid++;
                    top = (std::max)(top, times[k]);
                }
            }

            float y = m0.y + 204 + ys;
            if (upscalerOn && valid > 0)
            {
                Text(fUi, 15.f, ImVec2(m0.x + 18, y), pal::Text2, Lx("Upscaler time", "Tiempo del escalador"));
                const std::string avg = StrFmt("%.2f ms", sum / valid);
                Text(fUi, 18.f, ImVec2(m1.x - 18 - Measure(fUi, 18.f, avg.c_str()).x, y - 2), pal::Green, avg.c_str());
                const ImVec2 ga(m0.x + 18, y + 24), gb(m1.x - 18, y + 60);
                dl->AddRect(P(ga), P(gb), Col(pal::Line));
                if (count > 1)
                {
                    ImVec2 pts[120];
                    for (size_t k = 0; k < count; k++)
                    {
                        const double v = std::clamp(times[times.size() - count + k], 0.0, top);
                        pts[k] = P(ga.x + (gb.x - ga.x) * k / (float) (count - 1), gb.y - (gb.y - ga.y) * (float) (v / top));
                    }
                    dl->AddPolyline(pts, (int) count, Col(pal::Orange), 0, U(1.3f));
                }
                y = gb.y + 8;

                // Its share of the frame time (two measured times, not a loss of FPS) and the shaders OptiScaler times
                const double frame = ctx.frameTime;
                if (std::isfinite(frame) && frame > 0.0)
                {
                    Text(fUi, 14.f, ImVec2(m0.x + 18, y), pal::Text2,
                         StrFmt("%s %.0f%%", Lx("Upscaler time / frame time:", "Tiempo del escalador / frametime:"),
                                std::clamp(sum / valid / frame * 100.0, 0.0, 100.0))
                             .c_str());
                    y += 20;
                }
                int shaders = 0;
                double shaderMs = 0.0;
                for (const auto& [name, time, included] : state.detailedGpuTimes)
                {
                    if (included)
                    {
                        shaders++;
                        shaderMs += time;
                    }
                }
                if (shaders > 0)
                {
                    Text(fUi, 14.f, ImVec2(m0.x + 18, y), pal::Text2,
                         StrFmt("%s: %d  ·  %.2f ms", Lx("Shaders timed on the GPU", "Shaders medidos en GPU"),
                                shaders, shaderMs)
                             .c_str());
                    y += 20;
                }
            }

            // The path of the dll that runs: small, on up to two lines, whole in its tooltip
            if (!dllPath.empty())
            {
                y += 6;
                const std::string path = wstring_to_string(dllPath);
                Text(fUi, 13.f, ImVec2(m0.x + 18, y), pal::Dim, "DLL");
                const ImVec2 t0 = P(m0.x + 18, y + 16), t1 = P(m1.x - 18, m1.y - 34);
                const float lineHeight = U(15.f);
                const float room = t1.x - t0.x;
                float ly = t0.y;
                size_t from = 0;
                bool cut = false;
                while (from < path.size())
                {
                    if (ly + lineHeight > t1.y)
                    {
                        cut = true;
                        break;
                    }
                    size_t to = from + 1;
                    while (to < path.size() && fUi->CalcTextSizeA(U(13.f), FLT_MAX, 0.0f, path.c_str() + from, path.c_str() + to + 1).x <= room)
                        to++;
                    dl->AddText(fUi, U(13.f), ImVec2(t0.x, ly), Col(pal::Text2), path.c_str() + from, path.c_str() + to);
                    from = to;
                    ly += lineHeight;
                }
                if (cut && ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(t0, t1))
                    ImGui::SetTooltip("%s", path.c_str());
            }

            // What the game feeds the upscaler, and its API
            Text(fUi, 15.f, ImVec2(m0.x + 18, m1.y - 28), pal::Dim,
                 StrFmt("%s: %s  ·  %s", Lx("Input", "Entrada"), ApiUpscalerInputName(state.currentInputApiName).c_str(),
                        ApiName(state.api))
                     .c_str());
            dl->PopClipRect();
        }

        // Version / implementation: the upscalers of the family, with their state, chosen as the classic selector does
        At(c.x + 18, c.y + 18);
        Label(Lx("Version / Implementation", "Versión / Implementación"), pal::Text, 18.f);

        const bool locked = FfxApiProxy::SrSwitchLocked();
        std::string preview = "-";
        int previewRank = -1;
        for (const auto& v : catalog.variants)
        {
            if (v.family != upFamily)
                continue;
            const int value = v.status.active ? 3 : v.status.loaded ? 2 : v.status.selected ? 1 : 0;
            if (value > previewRank)
            {
                previewRank = value;
                preview = value > 0 ? (v.shortName.empty() ? v.name : v.shortName) : std::string(Lx("Choose one", "Elige uno"));
            }
        }

        const float rescanW = 150;
        At(c.x + 18, c.y + 46);
        ImGui::BeginDisabled(locked);
        PushComboStyle();
        ImGui::SetNextItemWidth(U(d.x - c.x - 36 - rescanW - 12));
        IlionTheme::ShellComboLimit("##UpVariant");
        if (ImGui::BeginCombo("##UpVariant", preview.c_str(), ImGuiComboFlags_HeightLarge))
        {
            for (const auto& v : catalog.variants)
            {
                if (v.family != upFamily)
                    continue;

                const char* word = StatusWord(v.status);
                std::string label = v.name;
                if (*word != 0)
                    label += StrFmt("  [%s]", Tr(word));
                label += "###" + (v.entry != nullptr ? wstring_to_string(v.entry->key) : v.isDefault ? std::string("default") : v.name);

                ImGui::BeginDisabled(!v.usable);
                if (ImGui::Selectable(label.c_str(), v.status.selected || v.status.active) && !(v.status.selected && v.status.loaded))
                {
                    const bool d4r = v.entry != nullptr && v.entry->kind == IlionUpscalers::Kind::D4r;
                    ChooseUpscalerVariant(v);
                    // d4r is loaded when the game starts; everything else is created again while playing
                    SetApplied(d4r && !State::Instance().dlssExternalBackend ? Apply::Restart : Apply::Reinit);
                }
                ImGui::EndDisabled();

                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                {
                    ImGui::PushFont(fUi, U(16.f));
                    UpscalerVariantTip(v);
                    ImGui::PopFont();
                }
            }
            ImGui::EndCombo();
        }
        PopComboStyle();
        ImGui::EndDisabled();
        DrawD4rWarning();

        At(d.x - 18 - rescanW, c.y + 46);
        if (Button("##UpRescan", Tr("Rescan"), ImVec2(rescanW, 46)))
            RescanSrVariants();

        float y = c.y + 104;
        if (locked)
        {
            At(c.x + 18, y);
            Label(Tr("It can't be changed while a benchmark is running."), pal::Yellow, 16.f);
            y += 26;
        }

        // Its own options (those of the Upscaling tab) and the diagnostics, in an area that scrolls
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, Tone(pal::Line));
        if (BeginArea("##UpFolds", ImVec2(c.x + 18, y), ImVec2(d.x - 6, d.y - 56)))
        {
            const float fw = ImGui::GetContentRegionAvail().x / S - 12;

            // The settings of the upscaler that runs (model, presets, options of each technology); the selector is the
            // one above, the name of the card is the panel's own
            PushContentStyle();
            ImGui::PushFont(fUi, U(17.f));
            shellHidesSelector = true;
            skipSectionTitle = "Upscalers";
            shellHidesUpscalerDiag = true;
            RenderUpscalerStateMessage(ctx);
            if (IsUpscalerActive(feature))
                RenderActiveUpscalerSettings(ctx);
            skipSectionTitle = nullptr;
            shellHidesSelector = false;
            shellHidesUpscalerDiag = false;
            ImGui::PopFont();
            PopContentStyle();

            ImGui::Dummy(Sz(0, 8));

            if (IsUpscalerActive(feature) &&
                Fold("##UpAdv", Lx("Advanced options", "Opciones avanzadas"), &upAdvanced, 10, fw))
            {
                PushContentStyle();
                ImGui::PushFont(fUi, U(17.f));
                ImGui::Indent(U(10));
                RenderUpscaleRatioSettings(ctx);
                ImGui::Spacing();
                RenderOutputScalingSettings(ctx);
                ImGui::Unindent(U(10));
                ImGui::PopFont();
                PopContentStyle();
            }

        }
        ImGui::EndChild();
        ImGui::PopStyleColor(3);

        ApplyState(ImVec2(c.x + 18, d.y - 46));
        infoBar(ImVec2(pa.x, pb.y - 84), pb);
    }
    else
    {
        // The other modules: their sub-sections as the secondary navigation, each tab drawn by its own code in the
        // layout of the new interface
        int shown[8];
        int shownCount = 0;
        for (int k = 0; k < subCount && shownCount < 8; k++)
        {
            if (subs[k].section == section && tabVisible(tabIndex(subs[k].tab)))
                shown[shownCount++] = k;
        }

        if (shownCount > 0)
        {
            if (std::none_of(shown, shown + shownCount, [&](int k) { return k == subTab[section]; }))
                subTab[section] = shown[0];

            const Sub& sub = subs[subTab[section]];

            // The ReShade panel belongs to its sub-section: leaving it closes the panel
            if (subTab[section] != subReShade)
            {
                reshadePanelOpen = false;
                reshadePanelAmount = 0.0f;
            }

            // ILION 1.5.0: the sub-sections as one centred row of equal tabs, as wide as the longest name; the
            // natural widths from the left edge only when equal tabs don't fit
            float x = a.x;
            float tabW = 0.0f;
            if (shownCount > 1)
            {
                for (int n = 0; n < shownCount; n++)
                    tabW = (std::max)(tabW, Measure(fUi, 18.f, subs[shown[n]].name[li]).x + 40);
                const float rowW = tabW * shownCount + 8.0f * (shownCount - 1);
                if (rowW <= b.x - a.x)
                    x = a.x + ((b.x - a.x) - rowW) * 0.5f;
                else
                    tabW = 0.0f;
                for (int n = 0; n < shownCount; n++)
                {
                    const int k = shown[n];
                    const char* label = subs[k].name[li];
                    const float w = tabW > 0.0f ? tabW : Measure(fUi, 18.f, label).x + 40;
                    At(x, a.y);
                    ImGui::PushID(k);
                    if (Button("##sub", label, ImVec2(w, 44), subTab[section] == k, pal::Yellow, 18.f))
                        subTab[section] = k;
                    ImGui::PopID();
                    x += w + 8;
                }
            }

            float top = shownCount > 1 ? a.y + 60 : a.y;

            shellFgInstrumentsApart = sub.layout == &lFrameGen;
            shellFgQuickInline = sub.layout == &lFrameGen;
            tabPanel(tabIndex(sub.tab), ImVec2(a.x, top), ImVec2(b.x, b.y - 98), "##ShellTab", sub.layout, sub.flow);
            shellFgInstrumentsApart = false;
            shellFgQuickInline = false;
        }
        else
        {
            const ImVec2 d(b.x, b.y - 98);
            PanelRect(a, d);
            At(a.x + 18, a.y + 18);
            Label(Lx("Nothing to show in this section for this game.", "Nada que mostrar en esta sección para este juego."),
                  pal::Text2, 18.f);
        }

        infoBar(ImVec2(a.x, b.y - 84), b);
    }

    ResizeGrip(io, config);
    ImGui::End();
    ImGui::PopStyleColor(2);
}

#pragma execution_character_set(pop)
