#pragma once
// EVOLUTION-593: the look of the in-game menu (menu/mesa) for the installer's window: the same picture and the same
// handwriting, drawn with GDI+. Everything is placed in design units; the Graphics carries the scale
#include <windows.h>
#include <objidl.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
using std::max;
using std::min;
#include <gdiplus.h>
#include "../../../menu/mesa/MesaPiezas.h"

namespace Estilo
{
using namespace Gdiplus;
namespace Pieces = EvoMesa::Pieces;
using EvoMesa::Piece;

inline constexpr DWORD kCream = 0xD9D6C8, kDim = 0xA9A89D, kBright = 0xEEF6F8, kInk = 0x22211C, kAmber = 0xFFC24A, kRed = 0xFF7A5C, kBlue = 0x5CCBF2;

inline Color C(DWORD rgb, float alpha = 1.f) { return Color((BYTE) (alpha * 255), (BYTE) (rgb >> 16), (BYTE) (rgb >> 8), (BYTE) rgb); }

inline std::unique_ptr<Bitmap> sheet;
inline std::unique_ptr<PrivateFontCollection> fonts;
inline std::unique_ptr<FontFamily> marker, bold, plain, typed;
inline int boldStyle = FontStyleRegular;

inline bool Load(HINSTANCE module)
{
    const auto bytes = [&](const wchar_t* name, DWORD& size) -> void*
    {
        const HRSRC found = FindResourceW(module, name, RT_RCDATA);
        size = found ? SizeofResource(module, found) : 0;
        return found ? LockResource(LoadResource(module, found)) : nullptr;
    };
    DWORD size = 0;
    if (void* data = bytes(L"EVO_MESA", size))
        if (IStream* stream = nullptr; SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)))
        {
            stream->Write(data, size, nullptr);
            Bitmap file(stream);
            // Premultiplied and in memory: much faster to draw
            sheet.reset(file.Clone(0, 0, file.GetWidth(), file.GetHeight(), PixelFormat32bppPARGB));
            stream->Release();
        }
    fonts = std::make_unique<PrivateFontCollection>();
    if (void* data = bytes(L"EVO_MARKER", size))
        fonts->AddMemoryFont(data, (INT) size);
    int found = 0;
    marker = std::make_unique<FontFamily>();
    fonts->GetFamilies(1, marker.get(), &found);
    const auto family = [](const wchar_t* name, const wchar_t* instead)
    {
        auto f = std::make_unique<FontFamily>(name);
        return f->IsAvailable() ? std::move(f) : std::make_unique<FontFamily>(instead);
    };
    bold = family(L"Segoe UI Semibold", L"Arial");
    plain = family(L"Segoe UI", L"Arial");
    typed = family(L"Consolas", L"Courier New");
    return sheet && sheet->GetLastStatus() == Ok && found == 1;
}

struct Brushes
{
    Graphics& g;

    void Part(const Piece& p, float u0, float v0, float u1, float v1, float x0, float y0, float x1, float y1, float alpha = 1.f) const
    {
        ImageAttributes how;
        how.SetWrapMode(WrapModeTileFlipXY);
        if (alpha < 1.f)
        {
            ColorMatrix m { { { 1, 0, 0, 0, 0 }, { 0, 1, 0, 0, 0 }, { 0, 0, 1, 0, 0 }, { 0, 0, 0, alpha, 0 }, { 0, 0, 0, 0, 1 } } };
            how.SetColorMatrix(&m);
        }
        g.DrawImage(sheet.get(), RectF(x0, y0, x1 - x0, y1 - y0), p.x + u0, p.y + v0, u1 - u0, v1 - v0, UnitPixel, &how);
    }
    void Put(const Piece& p, float x, float y, float scale = 1.f, float degrees = 0.f, float alpha = 1.f) const
    {
        const auto state = g.Save();
        g.TranslateTransform(x, y);
        g.RotateTransform(degrees);
        const float k = scale / p.k;
        Part(p, 0, 0, p.w, p.h, -p.ax * scale, -p.ay * scale, p.w * k - p.ax * scale, p.h * k - p.ay * scale, alpha);
        g.Restore(state);
    }
    // Its corners stay as they are, the middle grows
    void Stretch(const Piece& p, float x, float y, float w, float h, float corner) const
    {
        const float cx = p.ax + corner, cy = p.ay + corner;
        const float u[4] = { 0, cx * p.k, p.w - cx * p.k, p.w }, v[4] = { 0, cy * p.k, p.h - cy * p.k, p.h };
        const float px[4] = { x - p.ax, x + corner, x + w - corner, x + w + p.ax }, py[4] = { y - p.ay, y + corner, y + h - corner, y + h + p.ay };
        for (int j = 0; j < 3; j++)
            for (int i = 0; i < 3; i++)
                Part(p, u[i], v[j], u[i + 1], v[j + 1], px[i], py[j], px[i + 1], py[j + 1]);
    }

    float WidthOf(const FontFamily& f, float size, const std::wstring& text, int style = FontStyleRegular) const
    {
        Font font(&f, size, style, UnitPixel);
        StringFormat format(StringFormat::GenericTypographic());
        format.SetFormatFlags(format.GetFormatFlags() | StringFormatFlagsMeasureTrailingSpaces);
        RectF box;
        g.MeasureString(text.c_str(), (INT) text.size(), &font, PointF(0, 0), &format, &box);
        return box.Width;
    }
    // One line, by its middle height. anchor 0 left, 0.5 centre, 1 right. Smaller when it doesn't fit
    void Write(const FontFamily& f, float size, float x, float middle, const std::wstring& text, DWORD colour, float anchor = 0.f, float most = 0.f) const
    {
        if (const float w = WidthOf(f, size, text); most > 0 && w > most)
            size *= most / w;
        Font font(&f, size, FontStyleRegular, UnitPixel);
        const float w = WidthOf(f, size, text);
        SolidBrush brush(C(colour));
        StringFormat format(StringFormat::GenericTypographic());
        format.SetFormatFlags(format.GetFormatFlags() | StringFormatFlagsNoWrap | StringFormatFlagsNoClip);
        format.SetLineAlignment(StringAlignmentCenter);
        g.DrawString(text.c_str(), (INT) text.size(), &font, RectF(x - w * anchor, middle - size, w + 40, size * 2), &format, &brush);
    }
    // As many lines as it needs. Returns their height
    float Lines(const FontFamily& f, float size, float x, float y, float w, const std::wstring& text, DWORD colour) const
    {
        Font font(&f, size, FontStyleRegular, UnitPixel);
        StringFormat format(StringFormat::GenericTypographic());
        RectF box;
        g.MeasureString(text.c_str(), (INT) text.size(), &font, RectF(x, y, w, 2000), &format, &box);
        SolidBrush brush(C(colour));
        g.DrawString(text.c_str(), (INT) text.size(), &font, RectF(x, y, w, box.Height + size), &format, &brush);
        return box.Height;
    }

    void Tape(float x, float y, float w, float h, const std::wstring& text, float size, float degrees, int which = 0) const
    {
        static const Piece* const strips[] = { &Pieces::Tape0, &Pieces::Tape1, &Pieces::Tape2 };
        const Piece& p = *strips[which % 3];
        const auto state = g.Save();
        g.TranslateTransform(x, y);
        g.RotateTransform(degrees);
        const float end = 14.f, y0 = -p.ay * h / 48.f, y1 = (p.h / p.k - p.ay) * h / 48.f;
        const float u[4] = { 0, (p.ax + end) * p.k, p.w - (p.ax + end) * p.k, p.w }, at[4] = { -p.ax, end, w - end, w + p.ax };
        // The middle goes a little over the ends: side by side, the soft edges of a turned picture leave a line
        const float over = 1.2f;
        Part(p, u[0], 0, u[1], p.h, at[0], y0, at[1], y1);
        Part(p, u[2], 0, u[3], p.h, at[2], y0, at[3], y1);
        Part(p, u[1] - over * p.k, 0, u[2] + over * p.k, p.h, at[1] - over, y0, at[2] + over, y1);
        Write(*marker, size, w / 2, h / 2, text, kInk, 0.5f, w - 30.f);
        g.Restore(state);
    }
    // Typed on a small strip of paper. Returns its width
    float Label(float x, float y, const std::wstring& text) const
    {
        const float w = WidthOf(*typed, 15.f, text) + 18.f;
        Stretch(Pieces::Paper, x, y, w, 25.f, 3.f);
        Write(*typed, 15.f, x + w / 2, y + 12.5f, text, 0x26251F, 0.5f);
        return w;
    }
    void Jewel(float x, float y, bool on, float r = 15.f) const { Put(on ? Pieces::JewelOn : Pieces::JewelOff, x, y, r / 15.f); }

    void Sheet(float x, float y, float w, float h, bool khaki = false) const
    {
        const Piece& p = khaki ? Pieces::Caqui : Pieces::Acero;
        const float uw = min(w, p.w), uh = min(h, p.h);
        Part(p, 0, 0, uw, uh, x, y, x + w, y + h);
        LinearGradientBrush light(RectF(x, y, w, h), C(0xFFFFFF, 0.08f), C(0, 0.42f), LinearGradientModeVertical);
        g.FillRectangle(&light, x, y, w, h);
        Pen bright(C(0xFFFFFF, 0.28f), 2), dark(C(0, 0.65f), 3);
        g.DrawLine(&bright, x + 1.5f, y + h - 3, x + 1.5f, y + 1.5f);
        g.DrawLine(&bright, x + 1.5f, y + 1.5f, x + w - 2, y + 1.5f);
        g.DrawLine(&dark, x + 2, y + h - 1.5f, x + w - 1.5f, y + h - 1.5f);
        g.DrawLine(&dark, x + w - 1.5f, y + h - 1.5f, x + w - 1.5f, y + 2);
        const float in = 16.f;
        const float at[4][2] = { { in, in }, { w - in, in }, { in, h - in }, { w - in, h - in } };
        for (int i = 0; i < 4; i++)
            Put(Pieces::Screw, x + at[i][0], y + at[i][1], 0.9f, (float) (i * 53 % 90));
    }
    // The dark part of a drawer, where there is text to read
    void Well(float x, float y, float w, float h) const
    {
        SolidBrush fill(C(0x0C0D0E, 0.72f));
        g.FillRectangle(&fill, x, y, w, h);
        Pen dark(C(0, 0.7f), 2), bright(C(0xFFFFFF, 0.12f), 1);
        g.DrawRectangle(&dark, x, y, w, h);
        g.DrawLine(&bright, x, y + h + 1.5f, x + w, y + h + 1.5f);
    }
    void Button(float x, float y, float w, const std::wstring& text, bool on, bool dead, bool over) const
    {
        Stretch(on && !dead ? Pieces::ButtonOn : dead ? Pieces::ButtonDead : Pieces::Button, x, y, w, 42, 8);
        if (over && !dead)
        {
            SolidBrush glow(C(0xFFFFFF, on ? 0.18f : 0.08f));
            g.FillRectangle(&glow, x + 2, y + 2, w - 4, 38.f);
        }
        Write(*bold, 17.f, x + w / 2, y + 21, text, dead ? 0x85878A : on ? 0x052531 : 0xECE9DC, 0.5f, w - 14);
    }
};
} // namespace Estilo
