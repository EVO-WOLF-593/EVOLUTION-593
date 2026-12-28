#include "pch.h"
#include "EvoScout_Dx12.h"

#include <State.h>
#include <misc/DeferredRelease.h>
#include <resource_tracking/ResTrack_dx12.h>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>

namespace
{
constexpr int kFrames = 6;        // frames noted
constexpr int kPictureFrame = 3;  // the one with pictures
constexpr int kWait = 12;         // presents between the last copy and reading it
constexpr size_t kMaxLdr = 36, kMaxOther = 6, kMaxLines = 20000;

struct Line
{
    std::string text; // without the count
    uint32_t times = 1;
};

struct Picture
{
    ID3D12Resource* buffer = nullptr;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint {};
    uint32_t format = 0;
    std::string name;
};

std::mutex lock;
std::filesystem::path folder;
std::vector<Line> lines;
std::vector<Picture> pictures;
std::map<ID3D12Resource*, int> names;
std::map<ID3D12Resource*, int> back; // the swapchain's own textures
std::map<ID3D12Resource*, uint32_t> draws;
std::map<const void*, int> lists;
int frame = 0, waited = 0;
size_t ldrTaken = 0, otherTaken = 0;

bool Ldr(uint32_t f) { return f == 27 || f == 28 || f == 29 || f == 87 || f == 90 || f == 91 || f == 23 || f == 24; }
bool Hdr(uint32_t f) { return f == 9 || f == 10 || f == 26; }

std::string Name(const EvoScout_Dx12::Tex& t)
{
    const auto [it, added] = names.try_emplace(t.resource, (int) names.size() + 1);
    const auto b = back.find(t.resource);
    return std::format("T{}{}(f{}){}", it->second, t.uav ? "u" : "", t.format, b != back.end() ? std::format("=PANTALLA{}", b->second) : "");
}

void Add(ID3D12GraphicsCommandList* list, const std::string& text)
{
    if (lines.size() >= kMaxLines)
        return;
    const auto [it, added] = lists.try_emplace(list, (int) lists.size() + 1);
    auto full = std::format("F{} lista{} hilo{} {}", frame, it->second, GetCurrentThreadId(), text);
    if (!lines.empty() && lines.back().text == full)
        lines.back().times++;
    else
        lines.push_back({ std::move(full), 1 });
}

float Half(uint16_t h)
{
    const int e = (h >> 10) & 31, m = h & 1023;
    const float v = e == 0 ? std::ldexp((float) m, -24) : e == 31 ? 65504.0f : std::ldexp((float) (m + 1024), e - 25);
    return (h & 0x8000) ? -v : v;
}

float Small(uint32_t v, int mantissa) // the unsigned floats of R11G11B10
{
    const int e = (int) (v >> mantissa), m = (int) (v & ((1u << mantissa) - 1));
    return e == 0 ? std::ldexp((float) m, -14 - mantissa) : std::ldexp((float) (m + (1 << mantissa)), e - 15 - mantissa);
}

void Pixel(const uint8_t* p, uint32_t f, uint8_t* bgr)
{
    float c[3] {};
    if (f == 27 || f == 28 || f == 29)
    {
        bgr[0] = p[2], bgr[1] = p[1], bgr[2] = p[0];
        return;
    }
    if (f == 87 || f == 90 || f == 91)
    {
        bgr[0] = p[0], bgr[1] = p[1], bgr[2] = p[2];
        return;
    }
    if (f == 23 || f == 24)
    {
        const uint32_t v = *(const uint32_t*) p;
        bgr[0] = (uint8_t) (((v >> 20) & 1023) >> 2), bgr[1] = (uint8_t) (((v >> 10) & 1023) >> 2), bgr[2] = (uint8_t) ((v & 1023) >> 2);
        return;
    }
    if (f == 26)
    {
        const uint32_t v = *(const uint32_t*) p;
        c[0] = Small(v & 2047, 6), c[1] = Small((v >> 11) & 2047, 6), c[2] = Small(v >> 22, 5);
    }
    else
        for (int i = 0; i < 3; i++)
            c[i] = Half(((const uint16_t*) p)[i]);
    for (int i = 0; i < 3; i++)
    {
        const float v = std::max(0.0f, c[i]);
        bgr[2 - i] = (uint8_t) (255.0f * std::sqrt(v / (1.0f + v)));
    }
}

// Half size: enough to see what is in it
void WritePicture(const Picture& picture, const std::filesystem::path& to)
{
    void* mapped = nullptr;
    if (FAILED(picture.buffer->Map(0, nullptr, &mapped)) || mapped == nullptr)
        return;
    const auto& f = picture.footprint.Footprint;
    const uint32_t w = f.Width / 2, h = f.Height / 2, row = (w * 3 + 3) & ~3u, bytes = (picture.format == 9 || picture.format == 10) ? 8 : 4;
    std::vector<uint8_t> out(54 + (size_t) row * h);
    const auto put = [&](size_t at, uint32_t v) { std::memcpy(out.data() + at, &v, 4); };
    out[0] = 'B', out[1] = 'M';
    put(2, (uint32_t) out.size()), put(10, 54), put(14, 40), put(18, w), put(22, h);
    out[26] = 1, out[28] = 24;
    for (uint32_t y = 0; y < h; y++)
    {
        const uint8_t* src = (const uint8_t*) mapped + (size_t) (y * 2) * f.RowPitch;
        for (uint32_t x = 0; x < w; x++)
            Pixel(src + (size_t) x * 2 * bytes, picture.format, out.data() + 54 + (size_t) (h - 1 - y) * row + x * 3);
    }
    D3D12_RANGE none { 0, 0 };
    picture.buffer->Unmap(0, &none);
    std::ofstream file(to, std::ios::binary | std::ios::trunc);
    file.write((const char*) out.data(), (std::streamsize) out.size());
}
} // namespace

void EvoScout_Dx12::Request(const std::filesystem::path& root)
{
    if (Busy())
        return;

    const std::time_t now = std::time(nullptr);
    std::tm local {};
    localtime_s(&local, &now);
    wchar_t name[64];
    wcsftime(name, 64, L"%Y-%m-%d_%H-%M-%S", &local);
    std::error_code ec;
    std::filesystem::create_directories(root / name, ec);
    if (ec)
    {
        LOG_ERROR("EVOLUTION-593 scout: can't create {}", (root / name).string());
        return;
    }

    std::lock_guard<std::mutex> guard(lock);
    folder = root / name;
    lines.clear();
    pictures.clear();
    names.clear();
    back.clear();
    draws.clear();
    lists.clear();
    frame = waited = 0;
    ldrTaken = otherTaken = 0;
    for (auto& c : _counters)
        c = 0;
    _active = true;
}

std::wstring EvoScout_Dx12::Folder()
{
    std::lock_guard<std::mutex> guard(lock);
    return folder.wstring();
}

void EvoScout_Dx12::Snapshot(ID3D12GraphicsCommandList* list, const Tex& tex, uint32_t draw)
{
    const bool ldr = Ldr(tex.format);
    if (!ldr && !Hdr(tex.format))
        return;
    if (list->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT || (ldr ? ldrTaken >= kMaxLdr : otherTaken >= kMaxOther))
        return;

    // Several levels can be in different states: left alone, moving them all at once isn't safe
    const auto desc = tex.resource->GetDesc();
    if (desc.MipLevels != 1 || desc.SampleDesc.Count != 1)
        return;

    ID3D12Device* device = nullptr;
    if (FAILED(list->GetDevice(IID_PPV_ARGS(&device))) || device == nullptr)
        return;

    Picture picture;
    UINT64 total = 0;
    device->GetCopyableFootprints(&desc, 0, 1, 0, &picture.footprint, nullptr, nullptr, &total);
    D3D12_HEAP_PROPERTIES heap {};
    heap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC buffer {};
    buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    buffer.Width = total;
    buffer.Height = buffer.DepthOrArraySize = buffer.MipLevels = 1;
    buffer.SampleDesc.Count = 1;
    buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    const auto result = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                        IID_PPV_ARGS(&picture.buffer));
    device->Release();
    if (FAILED(result))
        return;

    D3D12_RESOURCE_BARRIER barrier {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = tex.resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = tex.uav ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS : D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    list->ResourceBarrier(1, &barrier);
    D3D12_TEXTURE_COPY_LOCATION dst {}, src {};
    dst.pResource = picture.buffer;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint = picture.footprint;
    src.pResource = tex.resource;
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    list->ResourceBarrier(1, &barrier);

    picture.format = tex.format;
    picture.name = std::format("{:02}_T{}_f{}_dibujo{:03}.bmp", pictures.size() + 1, names[tex.resource], tex.format, draw);
    Add(list, "   foto " + picture.name);
    pictures.push_back(std::move(picture));
    (ldr ? ldrTaken : otherTaken)++;
}

void EvoScout_Dx12::Draw(ID3D12GraphicsCommandList* list, char kind, uint32_t vertices, uint32_t instances, const std::vector<Tex>& targets,
                         const std::vector<Tex>& inputs)
{
    if (targets.empty() && inputs.empty())
        return;

    std::lock_guard<std::mutex> guard(lock);
    if (!_active || frame >= kFrames)
        return;

    std::string text = kind == 'C' ? "calculo" : kind == 'I' ? "dibujo" : "dibujo_simple";
    if (kind != 'C')
        text += vertices <= 6 && instances <= 1 ? " (pantalla o cartel)" : "";
    for (const auto& t : targets)
        text += " -> " + Name(t);
    for (const auto& t : inputs)
        text += " <- " + Name(t);
    Add(list, text);

    if (frame != kPictureFrame)
        return;
    for (const auto& t : targets)
    {
        const uint32_t n = ++draws[t.resource];
        static constexpr uint32_t at[] = { 1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64, 96, 128, 192, 256 };
        if (Ldr(t.format) && !t.uav ? std::find(std::begin(at), std::end(at), n) != std::end(at) : n == 1)
            Snapshot(list, t, n);
    }
}

void EvoScout_Dx12::Note(ID3D12GraphicsCommandList* list, const std::string& text)
{
    if (!Active())
        return;
    std::lock_guard<std::mutex> guard(lock);
    if (frame < kFrames)
        Add(list, "*** " + text);
}

void EvoScout_Dx12::Present()
{
    if (!Active())
        return;
    std::lock_guard<std::mutex> guard(lock);
    if (!_active)
        return;

    if (frame < kFrames)
    {
        Add(nullptr, "*** EL JUEGO PRESENTA EL FOTOGRAMA");
        back.clear();
        if (auto swapchain = State::Instance().currentSwapchain; swapchain != nullptr)
        {
            DXGI_SWAP_CHAIN_DESC desc {};
            if (SUCCEEDED(swapchain->GetDesc(&desc)))
                for (UINT i = 0; i < desc.BufferCount; i++)
                {
                    ID3D12Resource* buffer = nullptr;
                    if (SUCCEEDED(swapchain->GetBuffer(i, IID_PPV_ARGS(&buffer))) && buffer != nullptr)
                    {
                        back[buffer] = (int) i;
                        buffer->Release();
                    }
                }
        }
        frame++;
        return;
    }
    if (++waited < kWait)
        return;

    _finishing = true;
    _active = false;
    std::thread(Finish).detach();
}

void EvoScout_Dx12::Finish()
{
    std::vector<Picture> taken;
    std::filesystem::path to;
    {
        std::lock_guard<std::mutex> guard(lock);
        taken.swap(pictures);
        to = folder;
        static const char* labels[] = { "dibujos con HUDFix sin buscar", "dibujos con HUDFix buscando", "candidatas rechazadas (tamano o formato)",
                                        "candidatas aceptadas", "capturadas", "dibujos en listas desconocidas", "dibujos sin destino",
                                        "dibujos a destinos que no son de pantalla o desconocidos" };
        std::ofstream report(to / L"informe.txt", std::ios::trunc);
        const auto& sc = State::Instance().currentSwapchainDesc.BufferDesc;
        report << "Pantalla " << sc.Width << "x" << sc.Height << " formato " << (int) sc.Format << "\n";
        report << "Entradas del controlador vigiladas: " << ResTrack_Dx12::driverEntriesHooked << "\n";
        for (int i = 0; i < CounterCount; i++)
            report << labels[i] << ": " << _counters[i].load() << "\n";
        report << "\n";
        for (const auto& l : lines)
            report << l.text << (l.times > 1 ? std::format("  x{}", l.times) : "") << "\n";
    }
    for (auto& picture : taken)
    {
        WritePicture(picture, to / picture.name);
        DeferredRelease::Release(picture.buffer);
    }
    _finishing = false;
}
