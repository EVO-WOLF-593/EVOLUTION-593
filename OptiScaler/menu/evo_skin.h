#pragma once

// EVOLUTION-593: the look of old analogue gear. Worn green metal with rust, screws, labels written by hand on masking
// tape, Dymo strips and dark recessed panels. Everything is drawn here, in screen coordinates; nothing is read from
// disk: the metal is a texture this file paints once, from noise, when the menu first needs it.

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace EvoSkin
{
// The green of the reference panel and its worn shades
inline const ImVec4 kGreen { 0.251f, 0.604f, 0.302f, 1.f };     // #409A4D
inline const ImVec4 kGreenDark { 0.176f, 0.443f, 0.204f, 1.f }; // #2D7134
inline const ImVec4 kGreenLight { 0.369f, 0.655f, 0.416f, 1.f }; // #5EA76A
inline const ImVec4 kRust { 0.467f, 0.518f, 0.165f, 1.f };      // #77842A
inline const ImVec4 kRustBrown { 0.42f, 0.29f, 0.13f, 1.f };
inline const ImVec4 kTape { 0.925f, 0.894f, 0.776f, 1.f };      // masking tape
inline const ImVec4 kTapeShade { 0.866f, 0.827f, 0.690f, 1.f };
inline const ImVec4 kInk { 0.098f, 0.102f, 0.090f, 1.f };       // marker on the tape
inline const ImVec4 kCream { 0.925f, 0.894f, 0.776f, 1.f };     // painted letters
inline const ImVec4 kDymo { 0.110f, 0.114f, 0.106f, 1.f };

// ---- Small helpers --------------------------------------------------------------------------------------------------
inline ImU32 U32(const ImVec4& c, float a = 1.f) { return ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, c.w * a)); }

inline uint32_t Hash(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

inline float Rand01(uint32_t seed) { return (Hash(seed) & 0xFFFFFF) / float(0xFFFFFF); }

inline float ValueNoise(float x, float y, uint32_t seed)
{
    const int xi = (int) std::floor(x), yi = (int) std::floor(y);
    const float fx = x - xi, fy = y - yi;
    const auto at = [&](int i, int j) { return Rand01(seed ^ Hash((uint32_t) i * 73856093U ^ (uint32_t) j * 19349663U)); };
    const float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
    const float a = at(xi, yi), b = at(xi + 1, yi), c = at(xi, yi + 1), d = at(xi + 1, yi + 1);
    return a + (b - a) * sx + (c - a) * sy + (a - b - c + d) * sx * sy;
}

inline float Fbm(float x, float y, uint32_t seed, int octaves = 5)
{
    float sum = 0, amp = 0.5f, norm = 0;
    for (int i = 0; i < octaves; i++)
    {
        sum += ValueNoise(x, y, seed + i * 1013U) * amp;
        norm += amp;
        x *= 2.03f;
        y *= 2.03f;
        amp *= 0.5f;
    }
    return sum / norm;
}

inline float Smooth(float e0, float e1, float x)
{
    const float t = std::clamp((x - e0) / (e1 - e0), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}

inline ImVec4 Lerp(const ImVec4& a, const ImVec4& b, float t)
{
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}

// ---- The metal texture ----------------------------------------------------------------------------------------------
inline constexpr int kMetalSize = 512;
inline ImTextureData* metal = nullptr;

inline void PaintMetal(ImTextureData* tex)
{
    const int n = kMetalSize;
    std::vector<float> light(n * n, 0.f); // scratches, added at the end

    // Scratches: short, mostly horizontal strokes, lighter (bare metal) or darker (dirt)
    for (uint32_t s = 0; s < 260; s++)
    {
        const float x0 = Rand01(s * 7 + 1) * n, y0 = Rand01(s * 7 + 2) * n;
        const float len = 12 + Rand01(s * 7 + 3) * 110;
        const float ang = (Rand01(s * 7 + 4) - 0.5f) * 0.7f + (Rand01(s * 7 + 5) < 0.15f ? 1.4f : 0.f);
        const float v = Rand01(s * 7 + 6) < 0.7f ? 0.16f : -0.12f;
        for (float t = 0; t < len; t += 0.5f)
        {
            const int x = ((int) (x0 + std::cos(ang) * t) % n + n) % n, y = ((int) (y0 + std::sin(ang) * t) % n + n) % n;
            light[y * n + x] += v * (1.f - t / len * 0.6f);
        }
    }

    for (int y = 0; y < n; y++)
    {
        for (int x = 0; x < n; x++)
        {
            const float fx = (float) x, fy = (float) y;
            const float patches = Fbm(fx / 90.f, fy / 90.f, 11);
            ImVec4 c = Lerp(kGreenDark, kGreenLight, Smooth(0.30f, 0.72f, patches));
            c = Lerp(c, kGreen, 0.45f);

            // Rust: yellowish where the paint is thin, brown where it is eaten through
            const float rust = Fbm(fx / 46.f + 17.f, fy / 46.f, 29);
            c = Lerp(c, kRust, Smooth(0.64f, 0.78f, rust) * 0.85f);
            c = Lerp(c, kRustBrown, Smooth(0.75f, 0.86f, rust) * 0.8f);

            // Brushed grain along x, fine speckle
            const float brushed = (Fbm(fx / 220.f, fy / 1.6f, 47, 3) - 0.5f) * 0.10f;
            const float speckle = (Rand01((uint32_t) (y * n + x) * 2654435761U) - 0.5f) * 0.05f;
            const float l = brushed + speckle + light[y * n + x];

            uint8_t* px = (uint8_t*) tex->GetPixelsAt(x, y);
            px[0] = (uint8_t) std::clamp((c.x + l) * 255.f, 0.f, 255.f);
            px[1] = (uint8_t) std::clamp((c.y + l) * 255.f, 0.f, 255.f);
            px[2] = (uint8_t) std::clamp((c.z + l) * 255.f, 0.f, 255.f);
            px[3] = 255;
        }
    }
}

// Every frame the skin draws: the texture registered, and painted again if the renderer lost it (device reset)
inline void Maintain()
{
    if (metal == nullptr)
    {
        metal = IM_NEW(ImTextureData)();
        metal->Create(ImTextureFormat_RGBA32, kMetalSize, kMetalSize);
        metal->UseColors = true;
        metal->RefCount = 1;
        metal->UsedRect = { 0, 0, (unsigned short) kMetalSize, (unsigned short) kMetalSize };
        PaintMetal(metal);
        metal->SetStatus(ImTextureStatus_WantCreate);
    }

    auto& registered = ImGui::GetCurrentContext()->UserTextures;
    if (!registered.contains(metal))
        ImGui::RegisterUserTexture(metal);
    if (metal->Status == ImTextureStatus_Destroyed)
        metal->SetStatus(ImTextureStatus_WantCreate);
}

// A sheet of the metal over a rectangle. seed picks which part of the texture shows, so neighbours differ; darken
// (0..1) dims it, for a strip set back from the face
inline void Metal(ImDrawList* dl, ImVec2 a, ImVec2 b, float scale, float rounding = 0.f, ImDrawFlags flags = 0, int seed = 0,
                  float darken = 0.f)
{
    Maintain();
    const float texPx = kMetalSize * scale * 1.6f; // one texel covers 1.6 units of the prototype
    float w = (b.x - a.x) / texPx, h = (b.y - a.y) / texPx;
    const float fit = (std::max)({ 1.f, w, h });
    w /= fit, h /= fit; // larger than the texture: stretched, never repeated past its edge
    const float ox = (1.f - w) * Rand01(seed * 3 + 1), oy = (1.f - h) * Rand01(seed * 3 + 2);
    dl->AddImageRounded(metal->GetTexRef(), a, b, ImVec2(ox, oy), ImVec2(ox + w, oy + h), IM_COL32_WHITE, rounding, flags);
    if (darken > 0.f)
        dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, (int) (darken * 255)), rounding, flags);
}

// A slotted screw head, r in pixels
inline void Screw(ImDrawList* dl, ImVec2 c, float r, int seed = 0)
{
    dl->AddCircleFilled(ImVec2(c.x, c.y + r * 0.18f), r * 1.08f, IM_COL32(0, 0, 0, 110));
    dl->AddCircleFilled(c, r, IM_COL32(43, 44, 41, 255));
    dl->AddCircleFilled(ImVec2(c.x - r * 0.25f, c.y - r * 0.3f), r * 0.62f, IM_COL32(125, 127, 120, 120));
    const float ang = 0.6f + Rand01(seed + 77) * 2.4f;
    const ImVec2 d(std::cos(ang) * r * 0.78f, std::sin(ang) * r * 0.78f);
    dl->AddLine(ImVec2(c.x - d.x, c.y - d.y), ImVec2(c.x + d.x, c.y + d.y), IM_COL32(18, 19, 16, 255), (std::max)(1.5f, r * 0.28f));
}

inline void Screws(ImDrawList* dl, ImVec2 a, ImVec2 b, float inset, float r, int seed = 0)
{
    Screw(dl, ImVec2(a.x + inset, a.y + inset), r, seed);
    Screw(dl, ImVec2(b.x - inset, a.y + inset), r, seed + 1);
    Screw(dl, ImVec2(a.x + inset, b.y - inset), r, seed + 2);
    Screw(dl, ImVec2(b.x - inset, b.y - inset), r, seed + 3);
}

// Rotates the vertices added since 'start' around a point
inline void RotateSince(ImDrawList* dl, int start, ImVec2 centre, float degrees)
{
    if (degrees == 0.f)
        return;
    const float rad = degrees * 3.14159265f / 180.f, c = std::cos(rad), s = std::sin(rad);
    for (int i = start; i < dl->VtxBuffer.Size; i++)
    {
        ImVec2& p = dl->VtxBuffer[i].pos;
        const ImVec2 d(p.x - centre.x, p.y - centre.y);
        p = ImVec2(centre.x + d.x * c - d.y * s, centre.y + d.x * s + d.y * c);
    }
}

// The torn outline of a strip of tape: ragged short ends, slightly wavy long edges
inline void TapePath(std::vector<ImVec2>& pts, ImVec2 a, ImVec2 b, uint32_t seed)
{
    pts.clear();
    const float w = b.x - a.x, h = b.y - a.y, j = (std::min)(h * 0.10f, 3.f);
    const int steps = (std::max)(4, (int) (w / 14.f));
    for (int i = 0; i <= steps; i++) // top edge
        pts.push_back(ImVec2(a.x + w * i / steps, a.y + (Rand01(seed + i) - 0.5f) * j));
    for (int i = 1; i < 5; i++) // torn right end
        pts.push_back(ImVec2(b.x + (Rand01(seed + 40 + i) - 0.5f) * h * 0.22f, a.y + h * i / 5));
    for (int i = steps; i >= 0; i--) // bottom edge
        pts.push_back(ImVec2(a.x + w * i / steps, b.y + (Rand01(seed + 90 + i) - 0.5f) * j));
    for (int i = 4; i >= 1; i--) // torn left end
        pts.push_back(ImVec2(a.x + (Rand01(seed + 140 + i) - 0.5f) * h * 0.22f, a.y + h * i / 5));
}

// A piece of masking tape with a word written on it by marker. pos is its top-left corner, in pixels; size is the
// height of the letters. Returns the size of the strip
inline ImVec2 Tape(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, const char* text, float degrees = 0.f,
                   uint32_t seed = 1, float minWidth = 0.f, const ImVec4& ink = kInk)
{
    if (font == nullptr)
        font = ImGui::GetFont();
    const ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0.f, text);
    const float padX = size * 0.55f, padY = size * 0.16f;
    const ImVec2 strip((std::max)(ts.x + padX * 2, minWidth), ts.y + padY * 2);
    const ImVec2 a = pos, b(pos.x + strip.x, pos.y + strip.y);
    const ImVec2 centre((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);

    static std::vector<ImVec2> pts;
    const int start = dl->VtxBuffer.Size;
    TapePath(pts, ImVec2(a.x + 1.5f, a.y + 2.f), ImVec2(b.x + 1.5f, b.y + 2.f), seed);
    dl->AddConcavePolyFilled(pts.data(), (int) pts.size(), IM_COL32(0, 0, 0, 90)); // shadow
    TapePath(pts, a, b, seed);
    dl->AddConcavePolyFilled(pts.data(), (int) pts.size(), U32(kTape));
    // A little dirt along the lower half and a shine along the top
    dl->AddRectFilledMultiColor(ImVec2(a.x + 1, centre.y), ImVec2(b.x - 1, b.y - 1), U32(kTapeShade, 0.f), U32(kTapeShade, 0.f),
                                U32(kTapeShade, 0.9f), U32(kTapeShade, 0.9f));
    dl->AddLine(ImVec2(a.x + 2, a.y + 1.5f), ImVec2(b.x - 2, a.y + 1.5f), IM_COL32(255, 255, 255, 60), 1.f);
    dl->AddText(font, size, ImVec2(a.x + (strip.x - ts.x) * 0.5f, a.y + padY), U32(ink), text);
    RotateSince(dl, start, centre, degrees);
    return strip;
}

// The size Tape will take, without drawing
inline ImVec2 TapeSize(ImFont* font, float size, const char* text)
{
    if (font == nullptr)
        font = ImGui::GetFont();
    const ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0.f, text);
    return ImVec2(ts.x + size * 1.1f, ts.y + size * 0.32f);
}

// A black Dymo strip with raised white letters
inline ImVec2 Dymo(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, const char* text, float degrees = 0.f)
{
    if (font == nullptr)
        font = ImGui::GetFont();
    const ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0.f, text);
    const ImVec2 a = pos, b(pos.x + ts.x + size * 0.9f, pos.y + ts.y + size * 0.36f);
    const int start = dl->VtxBuffer.Size;
    dl->AddRectFilled(ImVec2(a.x + 1, a.y + 2), ImVec2(b.x + 1, b.y + 2), IM_COL32(0, 0, 0, 120), size * 0.12f);
    dl->AddRectFilled(a, b, U32(kDymo), size * 0.12f);
    dl->AddLine(ImVec2(a.x + 2, a.y + 1), ImVec2(b.x - 2, a.y + 1), IM_COL32(255, 255, 255, 40), 1.f);
    const ImVec2 tp(a.x + size * 0.45f, a.y + size * 0.18f);
    dl->AddText(font, size, ImVec2(tp.x, tp.y + 1), IM_COL32(0, 0, 0, 200), text);
    dl->AddText(font, size, tp, IM_COL32(232, 235, 228, 255), text);
    RotateSince(dl, start, ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), degrees);
    return ImVec2(b.x - a.x, b.y - a.y);
}

// A dark recessed panel set into the metal: a bevel that catches the light below, shadow inside above, and a screw in
// each corner when it is large enough
inline void Inset(ImDrawList* dl, ImVec2 a, ImVec2 b, const ImVec4& face, float scale, int seed = 0, const ImVec4* accent = nullptr)
{
    const float r = 4.f * scale;
    dl->AddRect(ImVec2(a.x - 1, a.y - 1), ImVec2(b.x + 1, b.y + 1), IM_COL32(255, 255, 255, 34), r + 1, 0, 1.f); // lit lip
    dl->AddRectFilled(a, b, U32(face), r);
    const float sh = (std::min)(10.f * scale, (b.y - a.y) * 0.25f);
    dl->AddRectFilledMultiColor(ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, a.y + sh), IM_COL32(0, 0, 0, 120), IM_COL32(0, 0, 0, 120),
                                IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0));
    dl->AddRect(a, b, accent ? U32(*accent, 0.9f) : IM_COL32(0, 0, 0, 160), r, 0, accent ? 1.5f * scale : 1.f);
    if (b.x - a.x > 120 * scale && b.y - a.y > 70 * scale)
        Screws(dl, a, b, 7.f * scale, 3.2f * scale, seed);
}
// A toggle switch: a dark bezel, a chrome nut and a bat lever thrown to the side it is set to, with a pilot at the
// "on" end. p..q is the room the old switch track took
inline void Lever(ImDrawList* dl, ImVec2 p, ImVec2 q, bool on, bool lit, bool hovered, const ImVec4& lamp)
{
    const float h = q.y - p.y, r = h * 0.5f;
    const ImVec2 c((p.x + q.x) * 0.5f, (p.y + q.y) * 0.5f);
    dl->AddRectFilled(ImVec2(p.x, p.y + 1), ImVec2(q.x, q.y + 1), IM_COL32(255, 255, 255, 26), r); // lit lip
    dl->AddRectFilled(p, q, hovered ? IM_COL32(34, 36, 32, 255) : IM_COL32(22, 24, 21, 255), r);
    dl->AddRectFilledMultiColor(ImVec2(p.x + r * 0.5f, p.y + 1), ImVec2(q.x - r * 0.5f, c.y), IM_COL32(0, 0, 0, 110), IM_COL32(0, 0, 0, 110),
                                IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0));
    // The pilot at the "on" end
    const ImVec2 lc(q.x - r, c.y);
    if (lit)
    {
        for (int i = 3; i >= 1; i--)
            dl->AddCircleFilled(lc, r * (0.32f + 0.16f * i), U32(lamp, 0.10f * (4 - i)));
        dl->AddCircleFilled(lc, r * 0.32f, U32(lamp));
        dl->AddCircleFilled(ImVec2(lc.x - r * 0.1f, lc.y - r * 0.1f), r * 0.12f, IM_COL32(255, 255, 255, 170));
    }
    else
        dl->AddCircleFilled(lc, r * 0.30f, IM_COL32(52, 52, 42, 255));
    // The nut and the lever, thrown left (off) or right (on), its tip a little larger
    const ImVec2 nut(p.x + r * 1.55f, c.y);
    dl->AddCircleFilled(nut, r * 0.62f, IM_COL32(70, 72, 66, 255));
    dl->AddCircleFilled(nut, r * 0.48f, IM_COL32(150, 152, 144, 255));
    const ImVec2 tip(on ? nut.x + r * 0.95f : nut.x - r * 0.95f, c.y - r * 0.55f);
    dl->AddLine(ImVec2(nut.x + 1, nut.y + 2), ImVec2(tip.x + 1, tip.y + 2), IM_COL32(0, 0, 0, 120), r * 0.42f);
    dl->AddLine(nut, tip, IM_COL32(196, 198, 190, 255), r * 0.36f);
    dl->AddCircleFilled(tip, r * 0.30f, IM_COL32(222, 224, 216, 255));
    dl->AddCircleFilled(ImVec2(tip.x - r * 0.08f, tip.y - r * 0.08f), r * 0.12f, IM_COL32(255, 255, 255, 200));
}

// A black bakelite key; on = latched in, its top edge lit by a thin amber line; red = something that can't be undone
inline void Key(ImDrawList* dl, ImVec2 p, ImVec2 q, bool on, bool hovered, bool down, bool red, const ImVec4& lit)
{
    const float r = 3.f, press = down ? 1.5f : on ? 1.f : 0.f;
    dl->AddRectFilled(ImVec2(p.x, p.y + 2.5f), ImVec2(q.x, q.y + 2.5f), IM_COL32(5, 6, 4, 255), r); // skirt
    const ImU32 top = hovered ? IM_COL32(58, 60, 55, 255) : IM_COL32(43, 45, 41, 255);
    const ImU32 bottom = IM_COL32(17, 18, 16, 255);
    const ImVec2 a(p.x, p.y + press), b(q.x, q.y + press);
    dl->AddRectFilledMultiColor(a, b, top, top, bottom, bottom);
    dl->AddRect(a, b, red ? U32(lit, 0.9f) : IM_COL32(0, 0, 0, 220), r, 0, red ? 1.5f : 1.f);
    dl->AddLine(ImVec2(a.x + 2, a.y + 1), ImVec2(b.x - 2, a.y + 1), IM_COL32(255, 255, 255, 36));
    if (on && !red)
    {
        dl->AddLine(ImVec2(a.x + 3, a.y + 1.5f), ImVec2(b.x - 3, a.y + 1.5f), U32(lit), 2.f);
        dl->AddRectFilled(ImVec2(a.x + 3, a.y + 1), ImVec2(b.x - 3, a.y + 7), U32(lit, 0.12f));
    }
}

// A moving-coil meter: cream face, black bezel, a scale from 0 to 'top' and a needle that eases towards 'value'.
// 'eased' keeps the needle between frames. low: below it the scale is red (too slow)
inline void Meter(ImDrawList* dl, ImVec2 a, ImVec2 b, float value, float top, float low, float& eased, ImFont* font, float fontSize,
                  const char* caption)
{
    const float dt = ImGui::GetIO().DeltaTime;
    eased += (std::clamp(value, 0.f, top * 1.04f) - eased) * (std::min)(1.f, dt * 7.f);

    const float w = b.x - a.x, h = b.y - a.y, bezel = (std::max)(3.f, h * 0.05f);
    dl->AddRectFilled(ImVec2(a.x, a.y + 2), ImVec2(b.x, b.y + 2), IM_COL32(0, 0, 0, 120), bezel * 2);
    dl->AddRectFilled(a, b, IM_COL32(26, 27, 24, 255), bezel * 2);
    const ImVec2 fa(a.x + bezel, a.y + bezel), fb(b.x - bezel, b.y - bezel);
    dl->AddRectFilledMultiColor(fa, fb, IM_COL32(236, 224, 178, 255), IM_COL32(236, 224, 178, 255), IM_COL32(250, 242, 206, 255),
                                IM_COL32(250, 242, 206, 255));
    dl->AddRectFilledMultiColor(fa, ImVec2(fb.x, fa.y + h * 0.18f), IM_COL32(0, 0, 0, 70), IM_COL32(0, 0, 0, 70), IM_COL32(0, 0, 0, 0),
                                IM_COL32(0, 0, 0, 0));

    const ImVec2 pivot((a.x + b.x) * 0.5f, fb.y + h * 0.10f);
    const float R = (std::min)(w * 0.43f, (pivot.y - fa.y) * 0.86f);
    const float a0 = 3.14159265f * (200.f / 180.f), a1 = 3.14159265f * (340.f / 180.f);
    const auto angle = [&](float v) { return a0 + (a1 - a0) * std::clamp(v / top, 0.f, 1.04f); };
    const auto at = [&](float ang, float rad) { return ImVec2(pivot.x + std::cos(ang) * rad, pivot.y + std::sin(ang) * rad); };

    dl->PushClipRect(fa, fb, true);
    dl->PathArcTo(pivot, R, a0, a1, 40);
    dl->PathStroke(IM_COL32(40, 40, 32, 255), 0, 1.3f);
    if (low > 0.f)
    {
        dl->PathArcTo(pivot, R - 3.f, a0, angle(low), 16);
        dl->PathStroke(IM_COL32(178, 38, 30, 255), 0, 4.f);
    }
    const int steps = 10;
    for (int i = 0; i <= steps; i++)
    {
        const float v = top * i / steps, ang = angle(v);
        dl->AddLine(at(ang, R), at(ang, R - (i % 2 == 0 ? 8.f : 5.f)), IM_COL32(40, 40, 32, 255), 1.3f);
        if (i % 2 == 0)
        {
            char buf[16];
            snprintf(buf, sizeof(buf), "%.0f", v);
            const ImVec2 ts = font->CalcTextSizeA(fontSize, FLT_MAX, 0.f, buf);
            const ImVec2 lp = at(ang, R - 8.f - fontSize * 0.9f);
            dl->AddText(font, fontSize, ImVec2(lp.x - ts.x * 0.5f, lp.y - ts.y * 0.5f), IM_COL32(40, 40, 32, 255), buf);
        }
    }
    if (caption != nullptr)
    {
        const ImVec2 ts = font->CalcTextSizeA(fontSize, FLT_MAX, 0.f, caption);
        dl->AddText(font, fontSize, ImVec2(pivot.x - ts.x * 0.5f, pivot.y - R * 0.48f), IM_COL32(40, 40, 32, 230), caption);
    }
    // The needle and its shadow
    const ImVec2 tip = at(angle(eased), R - 2.f);
    dl->AddLine(ImVec2(pivot.x + 2, pivot.y + 1), ImVec2(tip.x + 2, tip.y + 1), IM_COL32(0, 0, 0, 60), 2.f);
    dl->AddLine(pivot, tip, IM_COL32(20, 20, 18, 255), 1.8f);
    dl->PopClipRect();
    dl->AddRect(fa, fb, IM_COL32(0, 0, 0, 120), bezel, 0, 1.f);
}
} // namespace EvoSkin
