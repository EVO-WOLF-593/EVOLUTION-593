// EVOLUTION-593 test bench (banco de pruebas).
//
//   banco.exe <recording folder> [--hlsl <EvoFg.hlsl>] [--out <folder>] [--images N] [--define NAME=VALUE ...]
//
// A recording (made in the game with "Record for the test bench") holds real consecutive frames. For every three
// in a row (A, B, C) the generator's shader makes the frame between A and C (T = 0.5), from C's image, depth and the
// motion C -> A (C's vectors followed by B's), and the result is compared with the real B.
// The shader is compiled here from its source, so a change to EvoFg.hlsl is measured without building the game's DLL.
//
// Results: resultados.csv (one line per frame) and a summary on the screen, with two references computed the same
// way: "repetir" (showing C again, what no generation does) and "mezcla" (A and C averaged, without motion).
// The first N frames also get pictures: generado, real and error (the difference, 4x brighter).

#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>
#include <array>

using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

// ---- Recording files ------------------------------------------------------------------------------------------------
struct Image
{
    uint32_t width = 0, height = 0, format = 0, rowBytes = 0;
    std::vector<uint8_t> data;
    bool Valid() const { return width > 0 && !data.empty(); }
};

struct Frame
{
    uint64_t id = 0;
    float mvScaleX = 1, mvScaleY = 1, mvAreaW = 0, mvAreaH = 0, depthAreaW = 0, depthAreaH = 0;
    bool invertedDepth = false, hasHudless = false;
    std::map<std::string, Image> images;
    const Image* Get(const char* tag) const
    {
        auto it = images.find(tag);
        return it == images.end() ? nullptr : &it->second;
    }
};

// --interfaz 1: a made-up HUD is put on every frame and the recorded picture is given as the one without HUD (phase 2.6)
static bool madeUpHud = false;
static int HudKind(int x, int y, int w, int h) // 0 none, 1 a round map, 2 a see-through sign, 3 letters
{
    const int dx = x - w * 3 / 10, dy = y - h / 2;
    if (dx * dx + dy * dy < 130 * 130)
        return 1;
    if (y > h * 45 / 100 && y < h * 45 / 100 + 60 && x > w * 45 / 100 && x < w * 45 / 100 + 300)
        return (y / 6) % 3 == 1 && (x / 3) % 4 == 1 ? 3 : 2;
    return 0;
}
static void PutHud(Frame& frame)
{
    auto it = frame.images.find("PRES");
    if (it == frame.images.end() || it->second.rowBytes < it->second.width * 4)
        return;
    frame.images["BASE"] = it->second;
    frame.hasHudless = true;
    Image& p = it->second;
    for (int y = 0; y < (int) p.height; y++)
        for (int x = 0; x < (int) p.width; x++)
        {
            uint8_t* c = p.data.data() + (size_t) y * p.rowBytes + (size_t) x * 4;
            const int kind = HudKind(x, y, (int) p.width, (int) p.height);
            for (int k = 0; k < 3 && kind; k++)
                c[k] = kind == 1 ? (uint8_t) (40 + ((x / 9 + y / 13) % 5) * 22 + ((x * 7 + y * 3) % 11 == 0 ? 60 : 0) + k * 12) : kind == 2 ? c[k] / 2 : 230;
        }
}

static bool LoadFrame(const fs::path& path, Frame& frame)
{
    std::ifstream in(path, std::ios::binary);
    char magic[4] {};
    in.read(magic, 4);
    if (std::memcmp(magic, "EVO1", 4) != 0)
        return false;
    uint32_t version = 0, count = 0;
    in.read((char*) &version, 4);
    in.read((char*) &count, 4);
    in.read((char*) &frame.id, 8);
    float f[6];
    in.read((char*) f, sizeof(f));
    frame.mvScaleX = f[0], frame.mvScaleY = f[1], frame.mvAreaW = f[2], frame.mvAreaH = f[3], frame.depthAreaW = f[4], frame.depthAreaH = f[5];
    uint32_t flags[2];
    in.read((char*) flags, 8);
    frame.invertedDepth = flags[0] != 0;
    frame.hasHudless = flags[1] != 0;
    for (uint32_t i = 0; i < count; i++)
    {
        char tag[5] {};
        in.read(tag, 4);
        Image image;
        uint32_t h[4];
        in.read((char*) h, 16);
        image.width = h[0], image.height = h[1], image.format = h[2], image.rowBytes = h[3];
        image.data.resize((size_t) image.rowBytes * image.height);
        in.read((char*) image.data.data(), (std::streamsize) image.data.size());
        frame.images[tag] = std::move(image);
    }
    if (madeUpHud)
        PutHud(frame);
    return in.good();
}

// ---- Pixel formats ---------------------------------------------------------------------------------------------------
static float HalfSlow(uint16_t h)
{
    const uint32_t s = (h >> 15) & 1, e = (h >> 10) & 31, m = h & 1023;
    float v = e == 0 ? std::ldexp((float) m, -24) : e == 31 ? (m ? NAN : INFINITY) : std::ldexp((float) (m | 1024), (int) e - 25);
    return s ? -v : v;
}
static float Half(uint16_t h)
{
    static const std::vector<float> table = [] { std::vector<float> v(65536); for (int i = 0; i < 65536; i++) v[i] = HalfSlow((uint16_t) i); return v; }();
    return table[h];
}

static float Float11(uint32_t v) { return std::ldexp((float) ((v & 63) | 64), (int) ((v >> 6) & 31) - 21) * (((v >> 6) & 31) ? 1.f : 0.f) + (((v >> 6) & 31) ? 0.f : std::ldexp((float) (v & 63), -20)); }
static float Float10(uint32_t v) { return std::ldexp((float) ((v & 31) | 32), (int) ((v >> 5) & 31) - 20) * (((v >> 5) & 31) ? 1.f : 0.f) + (((v >> 5) & 31) ? 0.f : std::ldexp((float) (v & 31), -19)); }

// Colour images to RGB floats; false when the format isn't one of the usual back buffer formats
static bool DecodeColour(const Image& img, std::vector<float>& rgb)
{
    rgb.resize((size_t) img.width * img.height * 3);
    for (uint32_t y = 0; y < img.height; y++)
    {
        const uint8_t* row = img.data.data() + (size_t) y * img.rowBytes;
        for (uint32_t x = 0; x < img.width; x++)
        {
            float* o = &rgb[((size_t) y * img.width + x) * 3];
            switch ((DXGI_FORMAT) img.format)
            {
            case DXGI_FORMAT_R8G8B8A8_TYPELESS: case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
                for (int c = 0; c < 3; c++) o[c] = row[x * 4 + c] / 255.f;
                break;
            case DXGI_FORMAT_B8G8R8A8_TYPELESS: case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
                for (int c = 0; c < 3; c++) o[c] = row[x * 4 + 2 - c] / 255.f;
                break;
            case DXGI_FORMAT_R10G10B10A2_TYPELESS: case DXGI_FORMAT_R10G10B10A2_UNORM:
            {
                uint32_t v;
                std::memcpy(&v, row + x * 4, 4);
                for (int c = 0; c < 3; c++) o[c] = ((v >> (10 * c)) & 1023) / 1023.f;
                break;
            }
            case DXGI_FORMAT_R16G16B16A16_TYPELESS: case DXGI_FORMAT_R16G16B16A16_FLOAT:
            {
                uint16_t v[4];
                std::memcpy(v, row + x * 8, 8);
                for (int c = 0; c < 3; c++) o[c] = Half(v[c]);
                break;
            }
            case DXGI_FORMAT_R11G11B10_FLOAT:
            {
                uint32_t v;
                std::memcpy(&v, row + x * 4, 4);
                o[0] = Float11(v & 2047), o[1] = Float11((v >> 11) & 2047), o[2] = Float10(v >> 22);
                break;
            }
            default:
                return false;
            }
        }
    }
    return true;
}

// A format the shader can read: typeless back buffer formats as UNORM / FLOAT
static DXGI_FORMAT Readable(uint32_t f)
{
    switch ((DXGI_FORMAT) f)
    {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case DXGI_FORMAT_R32_TYPELESS: case DXGI_FORMAT_D32_FLOAT: return DXGI_FORMAT_R32_FLOAT;
    case DXGI_FORMAT_R16G16_TYPELESS: return DXGI_FORMAT_R16G16_FLOAT;
    case DXGI_FORMAT_R32G32_TYPELESS: return DXGI_FORMAT_R32G32_FLOAT;
    default: return (DXGI_FORMAT) f;
    }
}

// Motion vectors to float pairs (raw units)
static bool DecodeMotion(const Image& img, std::vector<float>& mv)
{
    mv.resize((size_t) img.width * img.height * 2);
    for (uint32_t y = 0; y < img.height; y++)
    {
        const uint8_t* row = img.data.data() + (size_t) y * img.rowBytes;
        for (uint32_t x = 0; x < img.width; x++)
        {
            float* o = &mv[((size_t) y * img.width + x) * 2];
            switch ((DXGI_FORMAT) img.format)
            {
            case DXGI_FORMAT_R16G16_TYPELESS: case DXGI_FORMAT_R16G16_FLOAT:
            {
                uint16_t v[2];
                std::memcpy(v, row + x * 4, 4);
                o[0] = Half(v[0]), o[1] = Half(v[1]);
                break;
            }
            case DXGI_FORMAT_R16G16B16A16_TYPELESS: case DXGI_FORMAT_R16G16B16A16_FLOAT:
            {
                uint16_t v[2];
                std::memcpy(v, row + x * 8, 4);
                o[0] = Half(v[0]), o[1] = Half(v[1]);
                break;
            }
            case DXGI_FORMAT_R32G32_TYPELESS: case DXGI_FORMAT_R32G32_FLOAT:
                std::memcpy(o, row + x * 8, 8);
                break;
            case DXGI_FORMAT_R32G32B32A32_TYPELESS: case DXGI_FORMAT_R32G32B32A32_FLOAT:
                std::memcpy(o, row + x * 16, 8);
                break;
            default:
                return false;
            }
        }
    }
    return true;
}

// Depth to 32-bit floats
static bool DecodeDepth(const Image& img, std::vector<float>& z)
{
    z.resize((size_t) img.width * img.height);
    for (uint32_t y = 0; y < img.height; y++)
    {
        const uint8_t* row = img.data.data() + (size_t) y * img.rowBytes;
        for (uint32_t x = 0; x < img.width; x++)
        {
            float& o = z[(size_t) y * img.width + x];
            switch ((DXGI_FORMAT) img.format)
            {
            case DXGI_FORMAT_R32_TYPELESS: case DXGI_FORMAT_D32_FLOAT: case DXGI_FORMAT_R32_FLOAT:
            case DXGI_FORMAT_R32G8X24_TYPELESS: case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
                std::memcpy(&o, row + x * (img.rowBytes / img.width), 4);
                break;
            case DXGI_FORMAT_R24G8_TYPELESS: case DXGI_FORMAT_D24_UNORM_S8_UINT: case DXGI_FORMAT_R24_UNORM_X8_TYPELESS:
            {
                uint32_t v;
                std::memcpy(&v, row + x * 4, 4);
                o = (v & 0xFFFFFF) / 16777215.f;
                break;
            }
            case DXGI_FORMAT_R16_TYPELESS: case DXGI_FORMAT_D16_UNORM: case DXGI_FORMAT_R16_UNORM:
            {
                uint16_t v;
                std::memcpy(&v, row + x * 2, 2);
                o = v / 65535.f;
                break;
            }
            default:
                return false;
            }
        }
    }
    return true;
}

// ---- D3D12 --------------------------------------------------------------------------------------------------------------
struct Gpu
{
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    UINT64 fenceValue = 0;
    HANDLE event = nullptr;

    bool Init()
    {
        // EVO_WARP=1: Windows' own software card, nothing of NVIDIA in it: what works there works on AMD and Intel
        ComPtr<IUnknown> card;
        if (_wgetenv(L"EVO_WARP") != nullptr)
        {
            ComPtr<IDXGIFactory4> factory;
            if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) || FAILED(factory->EnumWarpAdapter(IID_PPV_ARGS(&card))))
                return false;
        }
        if (FAILED(D3D12CreateDevice(card.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))))
            return false;
        D3D12_COMMAND_QUEUE_DESC q {};
        q.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        device->CreateCommandQueue(&q, IID_PPV_ARGS(&queue));
        device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator));
        device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list));
        device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence));
        event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        return list != nullptr && fence != nullptr;
    }

    // Runs what was recorded and waits for it
    void Flush()
    {
        list->Close();
        ID3D12CommandList* lists[] = { list.Get() };
        queue->ExecuteCommandLists(1, lists);
        queue->Signal(fence.Get(), ++fenceValue);
        fence->SetEventOnCompletion(fenceValue, event);
        WaitForSingleObject(event, INFINITE);
        allocator->Reset();
        list->Reset(allocator.Get(), nullptr);
    }

    ComPtr<ID3D12Resource> Buffer(UINT64 size, D3D12_HEAP_TYPE type, D3D12_RESOURCE_STATES state)
    {
        D3D12_HEAP_PROPERTIES heap { type };
        D3D12_RESOURCE_DESC d {};
        d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        d.Width = size;
        d.Height = 1;
        d.DepthOrArraySize = 1;
        d.MipLevels = 1;
        d.SampleDesc.Count = 1;
        d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ComPtr<ID3D12Resource> r;
        device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d, state, nullptr, IID_PPV_ARGS(&r));
        return r;
    }

    // A texture filled with rows of rowBytes bytes, left readable by compute shaders
    ComPtr<ID3D12Resource> Texture(DXGI_FORMAT format, uint32_t w, uint32_t h, const void* data, uint32_t rowBytes,
                                   D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE)
    {
        D3D12_HEAP_PROPERTIES heap { D3D12_HEAP_TYPE_DEFAULT };
        D3D12_RESOURCE_DESC d {};
        d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        d.Width = w;
        d.Height = h;
        d.DepthOrArraySize = 1;
        d.MipLevels = 1;
        d.Format = format;
        d.SampleDesc.Count = 1;
        d.Flags = flags;
        ComPtr<ID3D12Resource> tex;
        if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                   IID_PPV_ARGS(&tex))))
            return nullptr;
        if (data != nullptr)
        {
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp {};
            UINT64 total = 0;
            device->GetCopyableFootprints(&d, 0, 1, 0, &fp, nullptr, nullptr, &total);
            auto upload = Buffer(total, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
            uint8_t* mapped = nullptr;
            upload->Map(0, nullptr, (void**) &mapped);
            for (uint32_t y = 0; y < h; y++)
                std::memcpy(mapped + fp.Offset + (size_t) y * fp.Footprint.RowPitch, (const uint8_t*) data + (size_t) y * rowBytes, rowBytes);
            upload->Unmap(0, nullptr);
            D3D12_TEXTURE_COPY_LOCATION dst { tex.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX }, src { upload.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT };
            dst.SubresourceIndex = 0;
            src.PlacedFootprint = fp;
            list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
            Barrier(tex.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            Flush(); // keeps the upload buffer alive until the copy is done
        }
        return tex;
    }

    void Barrier(ID3D12Resource* r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b)
    {
        D3D12_RESOURCE_BARRIER barrier {};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = r;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = a;
        barrier.Transition.StateAfter = b;
        list->ResourceBarrier(1, &barrier);
    }
};

// The shader's constants, in the order of its cbuffer
struct Constants
{
    float outW, outH, mvTexW, mvTexH, mvAreaW, mvAreaH, mvScaleX, mvScaleY;
    float depthTexW, depthTexH, depthAreaW, depthAreaH;
    float t, hasHudless, hudThreshold, reset, hasDepth, invertedDepth, debugView, hudValid, hasFlow, pad0, pad1, pad2, hasShade, hasPrevDepth;
};

// ---- Quality --------------------------------------------------------------------------------------------------------------
static double Psnr(const std::vector<float>& a, const std::vector<float>& b)
{
    double mse = 0;
    for (size_t i = 0; i < a.size(); i++)
    {
        const double d = std::clamp(a[i], 0.f, 1.f) - std::clamp(b[i], 0.f, 1.f);
        mse += d * d;
    }
    mse /= (double) a.size();
    return mse <= 1e-12 ? 99.0 : 10.0 * std::log10(1.0 / mse);
}

// PSNR over the pixels of a mask only (99 when the mask is empty)
static double PsnrMasked(const std::vector<float>& a, const std::vector<float>& b, const std::vector<uint8_t>& mask)
{
    double mse = 0;
    size_t n = 0;
    for (size_t p = 0; p < mask.size(); p++)
    {
        if (!mask[p])
            continue;
        for (int c = 0; c < 3; c++)
        {
            const double d = std::clamp(a[p * 3 + c], 0.f, 1.f) - std::clamp(b[p * 3 + c], 0.f, 1.f);
            mse += d * d;
        }
        n += 3;
    }
    if (n == 0)
        return 99.0;
    mse /= (double) n;
    return mse <= 1e-12 ? 99.0 : 10.0 * std::log10(1.0 / mse);
}

// Mean SSIM of luma over 8x8 windows
static double Ssim(const std::vector<float>& a, const std::vector<float>& b, uint32_t w, uint32_t h)
{
    const auto luma = [](const float* p) { return 0.299 * std::clamp(p[0], 0.f, 1.f) + 0.587 * std::clamp(p[1], 0.f, 1.f) + 0.114 * std::clamp(p[2], 0.f, 1.f); };
    const double c1 = 0.01 * 0.01, c2 = 0.03 * 0.03;
    double sum = 0;
    int count = 0;
    for (uint32_t by = 0; by + 8 <= h; by += 8)
        for (uint32_t bx = 0; bx + 8 <= w; bx += 8)
        {
            double ma = 0, mb = 0, va = 0, vb = 0, cov = 0;
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++)
                {
                    const size_t i = ((size_t) (by + y) * w + bx + x) * 3;
                    const double la = luma(&a[i]), lb = luma(&b[i]);
                    ma += la, mb += lb, va += la * la, vb += lb * lb, cov += la * lb;
                }
            ma /= 64, mb /= 64;
            va = va / 64 - ma * ma, vb = vb / 64 - mb * mb, cov = cov / 64 - ma * mb;
            sum += ((2 * ma * mb + c1) * (2 * cov + c2)) / ((ma * ma + mb * mb + c1) * (va + vb + c2));
            count++;
        }
    return count ? sum / count : 0;
}

static void WriteBmp(const fs::path& path, const std::vector<float>& rgb, uint32_t w, uint32_t h, float gain = 1.f)
{
    const uint32_t rowBytes = (w * 3 + 3) & ~3u;
    const uint32_t size = 54 + rowBytes * h;
    std::vector<uint8_t> file(size, 0);
    file[0] = 'B', file[1] = 'M';
    std::memcpy(&file[2], &size, 4);
    const uint32_t offset = 54, header = 40, planesBits = 1 | (24 << 16);
    std::memcpy(&file[10], &offset, 4);
    std::memcpy(&file[14], &header, 4);
    std::memcpy(&file[18], &w, 4);
    std::memcpy(&file[22], &h, 4);
    std::memcpy(&file[26], &planesBits, 4);
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++)
        {
            const float* p = &rgb[((size_t) (h - 1 - y) * w + x) * 3];
            uint8_t* o = &file[54 + (size_t) y * rowBytes + x * 3];
            for (int c = 0; c < 3; c++)
                o[2 - c] = (uint8_t) std::clamp(p[c] * gain * 255.f + 0.5f, 0.f, 255.f);
        }
    std::ofstream(path, std::ios::binary).write((const char*) file.data(), file.size());
}

// ---- Main ---------------------------------------------------------------------------------------------------------------------
// Compiles a shader, or takes it from the cache folder when it is there
static HRESULT Compile(const fs::path& hlsl, const D3D_SHADER_MACRO* macros, const fs::path& cache, const char* name,
                       ID3DBlob** code, ID3DBlob** errors)
{
    const fs::path file = cache.empty() ? fs::path() : cache / (std::string(name) + ".cso");
    if (!cache.empty() && fs::exists(file) && SUCCEEDED(D3DReadFileToBlob(file.c_str(), code)))
        return S_OK;
    const HRESULT hr = D3DCompileFromFile(hlsl.c_str(), macros, D3D_COMPILE_STANDARD_FILE_INCLUDE, "CSMain", "cs_5_1",
                                          D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, code, errors);
    if (SUCCEEDED(hr) && !cache.empty())
    {
        fs::create_directories(cache);
        D3DWriteBlobToFile(*code, file.c_str(), TRUE);
    }
    return hr;
}

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2)
    {
        std::printf("Uso: banco.exe <carpeta de grabacion> [--hlsl EvoFg.hlsl] [--out carpeta] [--images N] [--define NOMBRE=VALOR]\n");
        return 1;
    }

    fs::path folder = argv[1], hlsl, out;
    int pictures = 3;
    fs::path cache; // --cache folder: compiled shaders are kept there, one folder per set of values (the caller picks it)
    int timing = 0; // --time N: the first N frames only, each repeated to have the card at full speed; the time of each part is printed
    int vignette = 0; // --vignette 1: only measures how the game darkens the picture towards its corners
    std::vector<std::array<double, 4>> vig;
    int nearFrames = 0; // --near N, with --pick: only from N frames before the first picked one (for the HUD memory) to the last one
    int fourth = 0; // --cuarto 1|2|3: x4, the same with three in between
    int third = 0; // --tercio 1|2: x3 (phase 5): between a frame and the third after it, the first or the second of the two in between
    bool mend = false; // --arreglo 1: the given motion is tried on the picture and mended (phase 6), as with a game that gives none
    bool quick = false; // --quick 1: the references (repeat, blend) are not measured, only the generated frame
    // The HUD zones, as fractions of the screen (x0,y0,x1,y1;...). The default is The Witcher 3's: the minimap with the
    // time and the counter at the top right, the key hints at the bottom right
    std::string hudZones = "0.77,0.0,1.0,0.25;0.79,0.78,1.0,0.94";
    std::vector<unsigned long long> picks;
    std::vector<std::string> defineStore;
    for (int i = 2; i + 1 < argc; i += 2)
    {
        const std::wstring opt = argv[i];
        if (opt == L"--hlsl")
            hlsl = argv[i + 1];
        else if (opt == L"--out")
            out = argv[i + 1];
        else if (opt == L"--images")
            pictures = _wtoi(argv[i + 1]);
        else if (opt == L"--cache")
            cache = argv[i + 1];
        else if (opt == L"--time")
            timing = std::stoi(argv[i + 1]);
        else if (opt == L"--vignette")
            vignette = std::stoi(argv[i + 1]);
        else if (opt == L"--near")
            nearFrames = std::stoi(argv[i + 1]);
        else if (opt == L"--interfaz")
            madeUpHud = _wtoi(argv[i + 1]) != 0;
        else if (opt == L"--tercio")
            third = std::clamp(_wtoi(argv[i + 1]), 0, 2);
        else if (opt == L"--cuarto")
            third = fourth = std::clamp(_wtoi(argv[i + 1]), 0, 3);
        else if (opt == L"--arreglo")
            mend = _wtoi(argv[i + 1]) != 0;
        else if (opt == L"--quick")
            quick = _wtoi(argv[i + 1]) != 0;
        else if (opt == L"--pick")
        {
            // Frames to save pictures of, by id: "1234,1250"
            std::string list = fs::path(argv[i + 1]).string();
            for (size_t s = 0; s < list.size();)
            {
                picks.push_back(std::strtoull(list.c_str() + s, nullptr, 10));
                const size_t next = list.find(',', s);
                s = next == std::string::npos ? list.size() : next + 1;
            }
        }
        else if (opt == L"--hud")
            hudZones = fs::path(argv[i + 1]).string();
        else if (opt == L"--define")
            defineStore.push_back(fs::path(argv[i + 1]).string());
    }
    if (hlsl.empty())
        hlsl = fs::path(argv[0]).parent_path() / L"EvoFg.hlsl";
    if (out.empty())
        out = folder / L"resultados";
    fs::create_directories(out);

    // The recording, in order
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(folder))
        if (e.path().extension() == L".evo")
            files.push_back(e.path());
    std::sort(files.begin(), files.end());
    if (nearFrames > 0 && !picks.empty())
    {
        const auto idOf = [](const fs::path& f) { unsigned long long id = 0; std::ifstream in(f, std::ios::binary); in.seekg(12); in.read((char*) &id, 8); return id; };
        const auto lo = *std::min_element(picks.begin(), picks.end()), hi = *std::max_element(picks.begin(), picks.end());
        std::erase_if(files, [&](const fs::path& f) { const auto id = idOf(f); return id + nearFrames < lo || id > hi + 1; });
    }
    if (timing > 0 && files.size() > (size_t) timing + 2)
        files.resize((size_t) timing + 2);
    std::printf("%zu fotogramas en %ls\n", files.size(), folder.c_str());
    if (files.size() < 3)
        return 1;

    // The shader, compiled from its source
    std::vector<std::string> names, values;
    for (const auto& d : defineStore)
    {
        const auto eq = d.find('=');
        names.push_back(d.substr(0, eq));
        values.push_back(eq == std::string::npos ? "1" : d.substr(eq + 1));
    }
    std::vector<D3D_SHADER_MACRO> macros;
    for (size_t i = 0; i < names.size(); i++)
        macros.push_back({ names[i].c_str(), values[i].c_str() });
    macros.push_back({ nullptr, nullptr });
    ComPtr<ID3DBlob> code, errors;
    if (FAILED(Compile(hlsl, macros.data(), cache, "EvoFg", &code, &errors)))
    {
        std::printf("El shader no compila:\n%s\n", errors ? (const char*) errors->GetBufferPointer() : "?");
        return 1;
    }

    // The optical flow (phase 4): its two entry points, from EvoFlow.hlsl next to the generator's shader
    const fs::path flowHlsl = hlsl.parent_path() / L"EvoFlow.hlsl";
    ComPtr<ID3DBlob> downCode, flowCode, poolCode, amongCode, shadeSumCode, shadeSolveCode, cleanCode, zoneCode, mendCode;
    {
        const char* entries[9] = { "EVO_DOWN", "EVO_FLOW", "EVO_PASS_HUDPOOL", "EVO_PASS_HUDAMONG", "EVO_PASS_SHADESUM", "EVO_PASS_SHADESOLVE", "EVO_PASS_CLEAN", "EVO_PASS_HUDZONE", "EVO_PASS_MEND" };
        ComPtr<ID3DBlob>* targets[9] = { &downCode, &flowCode, &poolCode, &amongCode, &shadeSumCode, &shadeSolveCode, &cleanCode, &zoneCode, &mendCode };
        for (int pass = 0; pass < 9; pass++)
        {
            std::vector<D3D_SHADER_MACRO> m(macros.begin(), macros.end() - 1);
            m.push_back({ entries[pass], "1" });
            m.push_back({ nullptr, nullptr });
            ComPtr<ID3DBlob>& target = *targets[pass];
            if (FAILED(Compile(flowHlsl, m.data(), cache, entries[pass], &target, &errors)))
            {
                std::printf("EvoFlow.hlsl no compila:\n%s\n", errors ? (const char*) errors->GetBufferPointer() : "?");
                return 1;
            }
        }
    }

    // The motion field (phase 2.0), from EvoField.hlsl next to it
    const char* fieldNames[4] = { "EVO_FIELD_CLEAR", "EVO_FIELD_NEAR", "EVO_FIELD_MOTION", "EVO_FIELD_FILL" };
    ComPtr<ID3DBlob> fieldCode[4];
    for (int pass = 0; pass < 4; pass++)
    {
        std::vector<D3D_SHADER_MACRO> m(macros.begin(), macros.end() - 1);
        m.push_back({ fieldNames[pass], "1" });
        m.push_back({ nullptr, nullptr });
        if (FAILED(Compile(hlsl.parent_path() / L"EvoField.hlsl", m.data(), cache, fieldNames[pass], &fieldCode[pass], &errors)))
        {
            std::printf("EvoField.hlsl no compila:\n%s\n", errors ? (const char*) errors->GetBufferPointer() : "?");
            return 1;
        }
    }

    if (pictures < 0) // --images -1: only compile, for --cache
        return 0;

    Gpu gpu;
    if (!gpu.Init())
    {
        std::printf("No hay dispositivo D3D12\n");
        return 1;
    }

    // Root signature: SRV t0-t9, UAV u0-u1, CBV b0 in one table, a linear clamp sampler
    D3D12_DESCRIPTOR_RANGE ranges[3] = {
        { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 11, 0, 0, 0 },
        { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 2, 0, 0, 11 },
        { D3D12_DESCRIPTOR_RANGE_TYPE_CBV, 1, 0, 0, 13 },
    };
    D3D12_ROOT_PARAMETER param {};
    param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    param.DescriptorTable = { 3, ranges };
    D3D12_STATIC_SAMPLER_DESC sampler {};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    D3D12_ROOT_SIGNATURE_DESC rsd { 1, &param, 1, &sampler, D3D12_ROOT_SIGNATURE_FLAG_NONE };
    ComPtr<ID3DBlob> rsBlob;
    D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, &errors);
    ComPtr<ID3D12RootSignature> rootSig;
    gpu.device->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(), IID_PPV_ARGS(&rootSig));
    D3D12_COMPUTE_PIPELINE_STATE_DESC psd {};
    psd.pRootSignature = rootSig.Get();
    psd.CS = { code->GetBufferPointer(), code->GetBufferSize() };
    ComPtr<ID3D12PipelineState> pso;
    if (FAILED(gpu.device->CreateComputePipelineState(&psd, IID_PPV_ARGS(&pso))))
    {
        std::printf("No se pudo crear el pipeline\n");
        return 1;
    }

    // The flow passes: SRV t0-t3, UAV u0, CBV b0
    D3D12_DESCRIPTOR_RANGE flowRanges[3] = {
        { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 4, 0, 0, 0 },
        { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 4 },
        { D3D12_DESCRIPTOR_RANGE_TYPE_CBV, 1, 0, 0, 5 },
    };
    D3D12_ROOT_PARAMETER flowParam {};
    flowParam.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    flowParam.DescriptorTable = { 3, flowRanges };
    D3D12_ROOT_SIGNATURE_DESC frsd { 1, &flowParam, 1, &sampler, D3D12_ROOT_SIGNATURE_FLAG_NONE };
    ComPtr<ID3DBlob> frsBlob;
    D3D12SerializeRootSignature(&frsd, D3D_ROOT_SIGNATURE_VERSION_1, &frsBlob, &errors);
    ComPtr<ID3D12RootSignature> flowRoot;
    gpu.device->CreateRootSignature(0, frsBlob->GetBufferPointer(), frsBlob->GetBufferSize(), IID_PPV_ARGS(&flowRoot));
    ComPtr<ID3D12PipelineState> downPso, flowPso, poolPso, amongPso, shadeSumPso, shadeSolvePso, cleanPso, zonePso, mendPso;
    {
        D3D12_COMPUTE_PIPELINE_STATE_DESC d {};
        d.pRootSignature = flowRoot.Get();
        d.CS = { downCode->GetBufferPointer(), downCode->GetBufferSize() };
        gpu.device->CreateComputePipelineState(&d, IID_PPV_ARGS(&downPso));
        d.CS = { flowCode->GetBufferPointer(), flowCode->GetBufferSize() };
        gpu.device->CreateComputePipelineState(&d, IID_PPV_ARGS(&flowPso));
        d.CS = { poolCode->GetBufferPointer(), poolCode->GetBufferSize() };
        gpu.device->CreateComputePipelineState(&d, IID_PPV_ARGS(&poolPso));
        d.CS = { amongCode->GetBufferPointer(), amongCode->GetBufferSize() };
        gpu.device->CreateComputePipelineState(&d, IID_PPV_ARGS(&amongPso));
        d.CS = { shadeSumCode->GetBufferPointer(), shadeSumCode->GetBufferSize() };
        gpu.device->CreateComputePipelineState(&d, IID_PPV_ARGS(&shadeSumPso));
        d.CS = { shadeSolveCode->GetBufferPointer(), shadeSolveCode->GetBufferSize() };
        gpu.device->CreateComputePipelineState(&d, IID_PPV_ARGS(&shadeSolvePso));
        d.CS = { cleanCode->GetBufferPointer(), cleanCode->GetBufferSize() };
        gpu.device->CreateComputePipelineState(&d, IID_PPV_ARGS(&cleanPso));
        d.CS = { zoneCode->GetBufferPointer(), zoneCode->GetBufferSize() };
        gpu.device->CreateComputePipelineState(&d, IID_PPV_ARGS(&zonePso));
        d.CS = { mendCode->GetBufferPointer(), mendCode->GetBufferSize() };
        gpu.device->CreateComputePipelineState(&d, IID_PPV_ARGS(&mendPso));
    }

    ComPtr<ID3D12PipelineState> fieldPso[4];
    for (int pass = 0; pass < 4; pass++)
    {
        D3D12_COMPUTE_PIPELINE_STATE_DESC d {};
        d.pRootSignature = flowRoot.Get();
        d.CS = { fieldCode[pass]->GetBufferPointer(), fieldCode[pass]->GetBufferSize() };
        gpu.device->CreateComputePipelineState(&d, IID_PPV_ARGS(&fieldPso[pass]));
    }

    // Descriptors: the generator uses 0-12, each flow pass 6 after that; constants: one 256-byte slot per dispatch
    D3D12_DESCRIPTOR_HEAP_DESC hd { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 192, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE };
    ComPtr<ID3D12DescriptorHeap> heap;
    gpu.device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&heap));
    const UINT inc = gpu.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    const auto slot = [&](int i) { auto h = heap->GetCPUDescriptorHandleForHeapStart(); h.ptr += (SIZE_T) i * inc; return h; };
    auto cbuffer = gpu.Buffer(256 * 64, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);

    FILE* csv = _wfopen((out / L"resultados.csv").c_str(), L"w");
    std::fprintf(csv, "fotograma,psnr_generado,psnr_repetir,psnr_mezcla,ssim_generado,ssim_repetir,ssim_mezcla,hud_generado,hud_mezcla,bordes_generado,bordes_mezcla,geralt,geralt_mal,mapa,mapa_mal,falso_hud,falso_hud_geralt,izq,izq_mal\n");

    std::vector<float> zones;
    for (size_t s = 0; s < hudZones.size();)
    {
        float z[4];
        if (std::sscanf(hudZones.c_str() + s, "%f,%f,%f,%f", &z[0], &z[1], &z[2], &z[3]) == 4)
            zones.insert(zones.end(), z, z + 4);
        const size_t next = hudZones.find(';', s);
        s = next == std::string::npos ? hudZones.size() : next + 1;
    }

    // The HUD memory, carried from one generated frame to the next as in the game: one is read, the other written
    ComPtr<ID3D12Resource> hudTex[2];
    D3D12_RESOURCE_STATES hudState[2] = {};
    int hudRead = 0;
    ComPtr<ID3D12Resource> shadeTex[2]; // what was learnt of the darkening towards the corners, carried on too
    int shadeRead = 0;
    bool shadeValid = false;
    ComPtr<ID3D12Resource> zoneTex[2]; // what each block of the screen usually shows, world or HUD (phase 2.4)
    int zoneRead = 0;
    bool zoneValid = false;
    bool hudValid = false;

    double sum[6] = {}, sumHud[2] = {}, sumEdge[2] = {};
    double zone[8] = {}; // Geralt's outline: dB, % of wrong pixels; the minimap: dB, % wrong; % of the world, and of Geralt's zone, taken for HUD
    int doneEdge = 0;
    int done = 0;
    double gpuSum = 0, gpuWorst = 0;
    double dots = 0;
    std::vector<double> partMs[5]; // flow, HUD and light, field, generator, cleaning
    // a and c are what the generator gets. In between: b, and with x3 also b2. The game drew them: one is what should come out
    Frame a, b, b2, b3, c; // b3 with x4
    bool haveA = LoadFrame(files[0], a), haveB = LoadFrame(files[1], b);
    bool haveB2 = third && files.size() > 2 && LoadFrame(files[2], b2);
    bool haveB3 = fourth && files.size() > 3 && LoadFrame(files[3], b3);
    Frame& last = fourth ? b3 : third ? b2 : b;             // the one just before c
    Frame& truth = third == 3 ? b3 : third == 2 ? b2 : b; // what the generated one is compared with
    const float time = fourth ? fourth / 4.f : third ? third / 3.f : 0.5f;
    const auto shift = [&]
    {
        a = std::move(b), haveA = haveB;
        if (fourth)
            b = std::move(b2), haveB = haveB2, b2 = std::move(b3), haveB2 = haveB3, b3 = std::move(c), haveB3 = true;
        else if (third)
            b = std::move(b2), haveB = haveB2, b2 = std::move(c), haveB2 = true;
        else
            b = std::move(c), haveB = true;
        c = Frame {};
    };

    for (size_t i = fourth ? 4 : third ? 3 : 2; i < files.size(); i++)
    {
        const bool haveC = LoadFrame(files[i], c);
        if (!(haveA && haveB && haveC && b.id == a.id + 1 && c.id == last.id + 1 && (!third || (haveB2 && b2.id == b.id + 1)) && (!fourth || (haveB3 && b3.id == b2.id + 1))))
            hudValid = false;
        else
        {
            const Image* presA = a.Get("PRES");
            const Image* presB = truth.Get("PRES");
            const Image* presC = c.Get("PRES");
            const Image* baseA = c.hasHudless && a.Get("BASE") ? a.Get("BASE") : presA;
            const Image* baseC = c.hasHudless && c.Get("BASE") ? c.Get("BASE") : presC;
            hudValid = hudValid && baseC == presC; // as the game does: nothing to remember without HUD
            const Image* mvB = last.Get("MOTN");
            const Image* mvC = c.Get("MOTN");
            const Image* depthC = c.Get("DPTH");

            std::vector<float> rgbA, rgbB, rgbC, mvbf, mvcf, zc;
            if (presA && presB && presC && mvB && mvC && (quick || DecodeColour(*presA, rgbA)) && DecodeColour(*presB, rgbB) &&
                (quick || DecodeColour(*presC, rgbC)) && DecodeMotion(*mvB, mvbf) && DecodeMotion(*mvC, mvcf))
            {
                // Motion C -> A in pixels of the vector area: C's own vector, then B's where that lands
                const uint32_t aw = (uint32_t) (c.mvAreaW > 0 ? c.mvAreaW : mvC->width), ah = (uint32_t) (c.mvAreaH > 0 ? c.mvAreaH : mvC->height);
                std::vector<float> composed((size_t) aw * ah * 2);
                const auto mvAt = [](const std::vector<float>& mv, uint32_t texW, uint32_t texH, float x, float y, float* o)
                {
                    const int xi = std::clamp((int) std::floor(x), 0, (int) texW - 1), yi = std::clamp((int) std::floor(y), 0, (int) texH - 1);
                    o[0] = mv[((size_t) yi * texW + xi) * 2], o[1] = mv[((size_t) yi * texW + xi) * 2 + 1];
                };
                // Where C's vector lands in B, the texel of the 3x3 around as near as C's surface is the one that moves on:
                // without this a thin object (a sword) takes the background's motion for the second half
                const Image* depthB = last.Get("DPTH");
                std::vector<float> zb, zc0;
                const bool match = depthB && depthC && depthB->width == depthC->width && depthB->height == depthC->height &&
                                   c.depthAreaW == (float) aw && last.depthAreaW == (float) aw && DecodeDepth(*depthB, zb) && DecodeDepth(*depthC, zc0);
                const auto nearestLike = [&](float z, float& px, float& py)
                {
                    const int cx = (int) std::floor(px), cy = (int) std::floor(py);
                    float bestE = 1e9f;
                    int bx = cx, by = cy;
                    for (int oy = -1; oy <= 1; oy++)
                        for (int ox = -1; ox <= 1; ox++)
                        {
                            const int xi = cx + ox, yi = cy + oy;
                            if (xi < 0 || yi < 0 || xi >= (int) aw || yi >= (int) ah)
                                continue;
                            const float zz = zb[(size_t) yi * depthB->width + xi];
                            const float e = std::fabs(std::log((zz + 1e-7f) / (z + 1e-7f))) + 0.02f * (std::abs(ox) + std::abs(oy));
                            if (e < bestE)
                                bestE = e, bx = xi, by = yi;
                        }
                    px = bx + 0.5f, py = by + 0.5f;
                };
                for (uint32_t y = 0; y < ah; y++)
                    for (uint32_t x = 0; x < aw; x++)
                    {
                        float m1[2], m2[2];
                        mvAt(mvcf, mvC->width, mvC->height, x + 0.5f, y + 0.5f, m1);
                        const float d1x = m1[0] * c.mvScaleX, d1y = m1[1] * c.mvScaleY;
                        float px = x + 0.5f + d1x, py = y + 0.5f + d1y;
                        if (match)
                            nearestLike(zc0[(size_t) y * depthC->width + x], px, py);
                        mvAt(mvbf, mvB->width, mvB->height, px, py, m2);
                        composed[((size_t) y * aw + x) * 2] = d1x + m2[0] * last.mvScaleX;
                        composed[((size_t) y * aw + x) * 2 + 1] = d1y + m2[1] * last.mvScaleY;
                    }

                // x3: one step more, with the motion of the frame before that; x4: two
                for (const Frame* step : { fourth ? &b2 : nullptr, third ? &b : nullptr })
                {
                const Image* mvFirst = step ? step->Get("MOTN") : nullptr;
                std::vector<float> mvff;
                if (mvFirst && DecodeMotion(*mvFirst, mvff))
                {
                    const Image* depthFirst = step->Get("DPTH");
                    const bool matchFirst = match && depthFirst && depthFirst->width == depthC->width && depthFirst->height == depthC->height && DecodeDepth(*depthFirst, zb);
                    for (uint32_t y = 0; y < ah; y++)
                        for (uint32_t x = 0; x < aw; x++)
                        {
                            float* d = &composed[((size_t) y * aw + x) * 2];
                            float px = x + 0.5f + d[0], py = y + 0.5f + d[1], m3[2];
                            if (matchFirst)
                                nearestLike(zc0[(size_t) y * depthC->width + x], px, py);
                            mvAt(mvff, mvFirst->width, mvFirst->height, px, py, m3);
                            d[0] += m3[0] * step->mvScaleX, d[1] += m3[1] * step->mvScaleY;
                        }
                }
                }

                if (vignette)
                {
                    // The same surface seen at two places: how its brightness changes with the distance to the centre
                    std::vector<float> ia, ic;
                    DecodeColour(*presA, ia), DecodeColour(*presC, ic);
                    const int VW = (int) presC->width, VH = (int) presC->height;
                    const auto mean = [&](const std::vector<float>& im, int x, int y)
                    {
                        double s = 0;
                        for (int oy = -9; oy <= 9; oy += 3)
                            for (int ox = -9; ox <= 9; ox += 3)
                            {
                                const float* q = &im[((size_t) (y + oy) * VW + x + ox) * 3];
                                s += 0.299 * q[0] + 0.587 * q[1] + 0.114 * q[2];
                            }
                        return s / 49;
                    };
                    for (int y = 12; y < VH - 12; y += 12)
                        for (int x = 12; x < VW - 12; x += 12)
                        {
                            const size_t m = ((size_t) (y * (int) ah / VH) * aw + x * (int) aw / VW) * 2;
                            const int px = (int) std::lround(x + composed[m] * VW / aw), py = (int) std::lround(y + composed[m + 1] * VH / ah);
                            if (std::hypot(px - x, py - y) < 25 || px < 12 || py < 12 || px >= VW - 12 || py >= VH - 12)
                                continue;
                            const double l1 = mean(ic, x, y), l0 = mean(ia, px, py);
                            if (l1 < 0.02 || l0 < 0.02)
                                continue;
                            const auto rr = [&](double u, double v) { u = u / VW * 2 - 1, v = v / VH * 2 - 1; return u * u + v * v; };
                            const double r1 = rr(x, y), r0 = rr(px, py);
                            // How much of it a brightness takes: 1 all the same; 2 to 4 less the brighter it is
                            const auto part = [&](double l) { return vignette == 2 ? 1 - l : vignette == 3 ? (1 - l) * (1 - l) : vignette == 4 ? std::max(0.0, 1 - 2 * l) : 1.0; };
                            const double w1 = part(l1), w0 = part(l0);
                            vig.push_back({ r1 * w1 - r0 * w0, r1 * r1 * w1 - r0 * r0 * w0, r1 * r1 * r1 * w1 - r0 * r0 * r0 * w0, std::log(l1 / l0) });
                        }
                    shift();
                    continue;
                }
                const std::vector<uint32_t> none(80, 0);
                auto sums = gpu.Texture(DXGI_FORMAT_R32_UINT, 80, 1, none.data(), 320, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
                for (auto& s : shadeTex)
                    if (!s)
                        s = gpu.Texture(DXGI_FORMAT_R32_FLOAT, 16, 1, none.data(), 64, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
                auto tPrev = gpu.Texture(Readable(baseA->format), baseA->width, baseA->height, baseA->data.data(), baseA->rowBytes);
                auto tCur = gpu.Texture(Readable(baseC->format), baseC->width, baseC->height, baseC->data.data(), baseC->rowBytes);
                auto tPres = gpu.Texture(Readable(presC->format), presC->width, presC->height, presC->data.data(), presC->rowBytes);
                ComPtr<ID3D12Resource> given; // kept alive until the work is done
                auto tMv = gpu.Texture(DXGI_FORMAT_R32G32_FLOAT, aw, ah, composed.data(), aw * 8);
                ComPtr<ID3D12Resource> tDepth;
                bool hasDepth = false;
                if (depthC && DecodeDepth(*depthC, zc))
                {
                    tDepth = gpu.Texture(DXGI_FORMAT_R32_FLOAT, depthC->width, depthC->height, zc.data(), depthC->width * 4);
                    hasDepth = tDepth != nullptr;
                }
                // The previous frame's depth (phase 1.15), only when it has the same shape
                ComPtr<ID3D12Resource> tPrevDepth;
                bool hasPrevDepth = false;
                const Image* depthA = a.Get("DPTH");
                std::vector<float> za;
                if (hasDepth && depthA && depthA->width == depthC->width && depthA->height == depthC->height &&
                    a.depthAreaW == c.depthAreaW && a.depthAreaH == c.depthAreaH && DecodeDepth(*depthA, za))
                {
                    tPrevDepth = gpu.Texture(DXGI_FORMAT_R32_FLOAT, depthA->width, depthA->height, za.data(), depthA->width * 4);
                    hasPrevDepth = tPrevDepth != nullptr;
                }
                const uint32_t W = presC->width, H = presC->height;
                if (!hudTex[0] || hudTex[0]->GetDesc().Width != W || hudTex[0]->GetDesc().Height != H)
                {
                    for (int h = 0; h < 2; h++)
                    {
                        hudTex[h] = gpu.Texture(DXGI_FORMAT_R16G16_FLOAT, W, H, nullptr, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
                        hudState[h] = D3D12_RESOURCE_STATE_COPY_DEST;
                    }
                    hudValid = false;
                }
                const auto toState = [&](int h, D3D12_RESOURCE_STATES s)
                {
                    if (hudState[h] != s)
                        gpu.Barrier(hudTex[h].Get(), hudState[h], s), hudState[h] = s;
                };
                toState(hudRead, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                toState(1 - hudRead, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                auto tOut = gpu.Texture(DXGI_FORMAT_R16G16B16A16_FLOAT, W, H, nullptr, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
                gpu.Barrier(tOut.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

                const auto srv = [&](ID3D12Resource* r, DXGI_FORMAT f, int i)
                {
                    D3D12_SHADER_RESOURCE_VIEW_DESC d {};
                    d.Format = f;
                    d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    d.Texture2D.MipLevels = 1;
                    gpu.device->CreateShaderResourceView(r, &d, slot(i));
                };
                const auto uav = [&](ID3D12Resource* r, DXGI_FORMAT f, int i)
                {
                    D3D12_UNORDERED_ACCESS_VIEW_DESC d {};
                    d.Format = f;
                    d.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                    gpu.device->CreateUnorderedAccessView(r, nullptr, &d, slot(i));
                };
                uint8_t* cbMapped = nullptr;
                cbuffer->Map(0, nullptr, (void**) &cbMapped);
                const auto cbv = [&](const void* data, size_t size, int cbSlot, int i)
                {
                    std::memcpy(cbMapped + cbSlot * 256, data, size);
                    D3D12_CONSTANT_BUFFER_VIEW_DESC d { cbuffer->GetGPUVirtualAddress() + cbSlot * 256, 256 };
                    gpu.device->CreateConstantBufferView(&d, slot(i));
                };
                ID3D12DescriptorHeap* flowHeaps[] = { heap.Get() };
                gpu.list->SetDescriptorHeaps(1, flowHeaps);

                ComPtr<ID3D12QueryHeap> clockHeap;
                D3D12_QUERY_HEAP_DESC qd { D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 8, 0 };
                gpu.device->CreateQueryHeap(&qd, IID_PPV_ARGS(&clockHeap));
                auto clockBuffer = gpu.Buffer(64, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
                // With --time every pass is repeated, and the card first works a while to get to its full speed
                const auto clock = [&](int i) { gpu.list->EndQuery(clockHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, i); };
                const auto go = [&](UINT x, UINT y, int times = 10)
                {
                    D3D12_RESOURCE_BARRIER w {};
                    w.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                    for (int n = 0; n < (timing > 0 ? times : 1); n++)
                    {
                        gpu.list->Dispatch(x, y, 1);
                        if (timing > 0)
                            gpu.list->ResourceBarrier(1, &w);
                    }
                };

                // Optical flow: the luminance pyramids (1/2, 1/4, 1/8) of both frames, then the flow coarse to fine
                uint32_t lw[3], lh[3];
                lw[0] = (W + 1) / 2, lh[0] = (H + 1) / 2;
                for (int l = 1; l < 3; l++)
                    lw[l] = (lw[l - 1] + 1) / 2, lh[l] = (lh[l - 1] + 1) / 2;
                ComPtr<ID3D12Resource> lumP[3], lumC[3], flow[3];
                for (int l = 0; l < 3; l++)
                {
                    lumP[l] = gpu.Texture(DXGI_FORMAT_R16_FLOAT, lw[l], lh[l], nullptr, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
                    lumC[l] = gpu.Texture(DXGI_FORMAT_R16_FLOAT, lw[l], lh[l], nullptr, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
                    flow[l] = gpu.Texture(DXGI_FORMAT_R16G16_FLOAT, lw[l], lh[l], nullptr, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
                    for (auto* r : { lumP[l].Get(), lumC[l].Get(), flow[l].Get() })
                        gpu.Barrier(r, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                }
                int nextSlot = 14, nextCb = 1;
                struct DownK { float w, h, isColour, pad; };
                const auto down = [&](ID3D12Resource* src, DXGI_FORMAT srcFormat, bool colour, ID3D12Resource* dst, uint32_t w, uint32_t h)
                {
                    const int base = nextSlot;
                    nextSlot += 6;
                    srv(src, srcFormat, base);
                    for (int j = 1; j < 4; j++)
                        srv(src, srcFormat, base + j); // unused by this pass
                    uav(dst, DXGI_FORMAT_R16_FLOAT, base + 4);
                    DownK dk { (float) w, (float) h, colour ? 1.f : 0.f, 0 };
                    cbv(&dk, sizeof(dk), nextCb++, base + 5);
                    gpu.list->SetComputeRootSignature(flowRoot.Get());
                    gpu.list->SetPipelineState(downPso.Get());
                    D3D12_GPU_DESCRIPTOR_HANDLE g = heap->GetGPUDescriptorHandleForHeapStart();
                    g.ptr += (UINT64) base * inc;
                    gpu.list->SetComputeRootDescriptorTable(0, g);
                    go((w + 15) / 16, (h + 15) / 16, w == lw[0] ? 600 : 1);
                    gpu.Barrier(dst, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                };
                down(tPrev.Get(), Readable(baseA->format), true, lumP[0].Get(), lw[0], lh[0]);
                down(tCur.Get(), Readable(baseC->format), true, lumC[0].Get(), lw[0], lh[0]);
                for (int l = 1; l < 3; l++)
                {
                    down(lumP[l - 1].Get(), DXGI_FORMAT_R16_FLOAT, false, lumP[l].Get(), lw[l], lh[l]);
                    down(lumC[l - 1].Get(), DXGI_FORMAT_R16_FLOAT, false, lumC[l].Get(), lw[l], lh[l]);
                }
                struct FlowK { float w, h, sw, sh, mvTexW, mvTexH, mvAreaW, mvAreaH, mvScaleX, mvScaleY, radius, hasSeed, hasGame, p0, p1, p2; };
                const float radii[3] = { 1.f, 2.f, 4.f };
                clock(0);
                for (int l = 2; l >= 0; l--)
                {
                    const int base = nextSlot;
                    nextSlot += 6;
                    srv(lumC[l].Get(), DXGI_FORMAT_R16_FLOAT, base);
                    srv(lumP[l].Get(), DXGI_FORMAT_R16_FLOAT, base + 1);
                    if (l < 2)
                        srv(flow[l + 1].Get(), DXGI_FORMAT_R16G16_FLOAT, base + 2);
                    else
                        srv(tMv.Get(), DXGI_FORMAT_R32G32_FLOAT, base + 2); // no coarser level: unread
                    srv(tMv.Get(), DXGI_FORMAT_R32G32_FLOAT, base + 3);
                    uav(flow[l].Get(), DXGI_FORMAT_R16G16_FLOAT, base + 4);
                    FlowK fk { (float) lw[l], (float) lh[l], l < 2 ? (float) lw[l + 1] : 1.f, l < 2 ? (float) lh[l + 1] : 1.f,
                               (float) aw, (float) ah, (float) aw, (float) ah, 1.f, 1.f, radii[l], l < 2 ? 1.f : 0.f, 1.f, 0, 0, 0 };
                    cbv(&fk, sizeof(fk), nextCb++, base + 5);
                    gpu.list->SetComputeRootSignature(flowRoot.Get());
                    gpu.list->SetPipelineState(flowPso.Get());
                    D3D12_GPU_DESCRIPTOR_HANDLE g = heap->GetGPUDescriptorHandleForHeapStart();
                    g.ptr += (UINT64) base * inc;
                    gpu.list->SetComputeRootDescriptorTable(0, g);
                    go((lw[l] + 15) / 16, (lh[l] + 15) / 16);
                    gpu.Barrier(flow[l].Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                }
                clock(2);
                if (mend)
                {
                    auto mended = gpu.Texture(DXGI_FORMAT_R32G32_FLOAT, aw, ah, nullptr, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
                    gpu.Barrier(mended.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                    const int base = nextSlot;
                    nextSlot += 6;
                    srv(lumC[0].Get(), DXGI_FORMAT_R16_FLOAT, base), srv(lumP[0].Get(), DXGI_FORMAT_R16_FLOAT, base + 1);
                    srv(flow[0].Get(), DXGI_FORMAT_R16G16_FLOAT, base + 2), srv(tMv.Get(), DXGI_FORMAT_R32G32_FLOAT, base + 3);
                    uav(mended.Get(), DXGI_FORMAT_R32G32_FLOAT, base + 4);
                    FlowK fk { (float) aw, (float) ah, (float) lw[0], (float) lh[0], (float) aw, (float) ah, (float) aw, (float) ah, 1.f, 1.f, 0, 0, 0, 0, 0, 0 };
                    cbv(&fk, sizeof(fk), nextCb++, base + 5);
                    gpu.list->SetComputeRootSignature(flowRoot.Get());
                    gpu.list->SetPipelineState(mendPso.Get());
                    D3D12_GPU_DESCRIPTOR_HANDLE g = heap->GetGPUDescriptorHandleForHeapStart();
                    g.ptr += (UINT64) base * inc;
                    gpu.list->SetComputeRootDescriptorTable(0, g);
                    go((aw + 31) / 32, (ah + 31) / 32);
                    gpu.Barrier(mended.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    given = tMv, tMv = mended; // everything from here on reads it
                }
                // The darkening towards the corners (phase 2.2)
                {
                    const auto UA = D3D12_RESOURCE_STATE_UNORDERED_ACCESS, RD = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                    gpu.Barrier(sums.Get(), RD, UA);
                    ID3D12Resource *old = shadeTex[shadeRead].Get(), *now = shadeTex[1 - shadeRead].Get();
                    FlowK fk { (float) lw[2], (float) lh[2], 1.f, 1.f, (float) aw, (float) ah, (float) aw, (float) ah, 1.f, 1.f, 0, shadeValid ? 1.f : 0.f, 1.f, 0, 0, 0 };
                    for (int pass = 0; pass < 2; pass++)
                    {
                        const int base = nextSlot;
                        nextSlot += 6;
                        if (pass == 0)
                        {
                            srv(lumC[2].Get(), DXGI_FORMAT_R16_FLOAT, base), srv(lumP[2].Get(), DXGI_FORMAT_R16_FLOAT, base + 1);
                            srv(old, DXGI_FORMAT_R32_FLOAT, base + 2), srv(tMv.Get(), DXGI_FORMAT_R32G32_FLOAT, base + 3);
                            uav(sums.Get(), DXGI_FORMAT_R32_UINT, base + 4);
                        }
                        else
                        {
                            srv(sums.Get(), DXGI_FORMAT_R32_UINT, base), srv(old, DXGI_FORMAT_R32_FLOAT, base + 1);
                            srv(old, DXGI_FORMAT_R32_FLOAT, base + 2), srv(old, DXGI_FORMAT_R32_FLOAT, base + 3);
                            uav(now, DXGI_FORMAT_R32_FLOAT, base + 4);
                            gpu.Barrier(now, RD, UA);
                        }
                        cbv(&fk, sizeof(fk), nextCb++, base + 5);
                        gpu.list->SetComputeRootSignature(flowRoot.Get());
                        gpu.list->SetPipelineState(pass ? shadeSolvePso.Get() : shadeSumPso.Get());
                        D3D12_GPU_DESCRIPTOR_HANDLE g = heap->GetGPUDescriptorHandleForHeapStart();
                        g.ptr += (UINT64) base * inc;
                        gpu.list->SetComputeRootDescriptorTable(0, g);
                        go(pass ? 1 : (lw[2] + 15) / 16, pass ? 1 : (lh[2] + 15) / 16);
                        gpu.Barrier(pass ? now : sums.Get(), UA, RD);
                    }
                    shadeRead = 1 - shadeRead, shadeValid = true;
                    srv(now, DXGI_FORMAT_R32_FLOAT, 10);
                }
                // The HUD memory at 1/8 (phase 1.11), for the test of motions that go through the HUD
                const uint32_t ew = (W + 7) / 8, eh = (H + 7) / 8;
                {
                    const auto UA = D3D12_RESOURCE_STATE_UNORDERED_ACCESS, RD = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                    for (auto& z : zoneTex)
                        if (!z)
                            z = gpu.Texture(DXGI_FORMAT_R16_FLOAT, ew, eh, nullptr, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS), gpu.Barrier(z.Get(), D3D12_RESOURCE_STATE_COPY_DEST, RD);
                    ID3D12Resource *old = zoneTex[zoneRead].Get(), *now = zoneTex[1 - zoneRead].Get();
                    gpu.Barrier(now, RD, UA);
                    const int base = nextSlot;
                    nextSlot += 6;
                    srv(lumC[1].Get(), DXGI_FORMAT_R16_FLOAT, base), srv(lumP[1].Get(), DXGI_FORMAT_R16_FLOAT, base + 1);
                    srv(old, DXGI_FORMAT_R16_FLOAT, base + 2), srv(tMv.Get(), DXGI_FORMAT_R32G32_FLOAT, base + 3);
                    uav(now, DXGI_FORMAT_R16_FLOAT, base + 4);
                    FlowK fk { (float) ew, (float) eh, (float) W, (float) H, (float) aw, (float) ah, (float) aw, (float) ah, 1.f, 1.f, 0, zoneValid ? 1.f : 0.f, 1.f, 0, 0, 0 };
                    cbv(&fk, sizeof(fk), nextCb++, base + 5);
                    gpu.list->SetComputeRootSignature(flowRoot.Get());
                    gpu.list->SetPipelineState(zonePso.Get());
                    D3D12_GPU_DESCRIPTOR_HANDLE g = heap->GetGPUDescriptorHandleForHeapStart();
                    g.ptr += (UINT64) base * inc;
                    gpu.list->SetComputeRootDescriptorTable(0, g);
                    go((ew + 15) / 16, (eh + 15) / 16);
                    gpu.Barrier(now, UA, RD);
                    zoneRead = 1 - zoneRead, zoneValid = true;
                }
                auto pool = gpu.Texture(DXGI_FORMAT_R16_FLOAT, ew, eh, nullptr, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
                auto hudOnly = gpu.Texture(DXGI_FORMAT_R16_FLOAT, ew, eh, nullptr, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
                for (auto* r : { pool.Get(), hudOnly.Get() })
                    gpu.Barrier(r, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                for (int pass = 0; pass < 2; pass++) // the blocks with HUD, then those among them
                {
                    struct PoolK { float w, h, srcW, srcH, valid, p0, p1, p2; };
                    const int base = nextSlot;
                    nextSlot += 6;
                    for (int j = 0; j < 4; j++)
                        if (pass && j == 1)
                            srv(zoneTex[zoneRead].Get(), DXGI_FORMAT_R16_FLOAT, base + j);
                        else
                            srv(pass ? hudOnly.Get() : hudTex[hudRead].Get(), pass ? DXGI_FORMAT_R16_FLOAT : DXGI_FORMAT_R16G16_FLOAT, base + j);
                    uav(pass ? pool.Get() : hudOnly.Get(), DXGI_FORMAT_R16_FLOAT, base + 4);
                    PoolK pk { (float) ew, (float) eh, (float) W, (float) H, hudValid ? 1.f : 0.f, 1.f, 0, 0 };
                    cbv(&pk, sizeof(pk), nextCb++, base + 5);
                    gpu.list->SetComputeRootSignature(flowRoot.Get());
                    gpu.list->SetPipelineState(pass ? amongPso.Get() : poolPso.Get());
                    D3D12_GPU_DESCRIPTOR_HANDLE g = heap->GetGPUDescriptorHandleForHeapStart();
                    g.ptr += (UINT64) base * inc;
                    gpu.list->SetComputeRootDescriptorTable(0, g);
                    go((ew + 15) / 16, (eh + 15) / 16);
                    gpu.Barrier(pass ? pool.Get() : hudOnly.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                }

                clock(6);
                // The motion field (phase 2.0)
                auto grid = gpu.Texture(DXGI_FORMAT_R32_UINT, aw, ah, nullptr, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
                auto carried = gpu.Texture(DXGI_FORMAT_R32G32B32A32_FLOAT, aw, ah, nullptr, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
                auto field = gpu.Texture(DXGI_FORMAT_R32G32B32A32_FLOAT, aw, ah, nullptr, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
                for (auto* r : { grid.Get(), carried.Get(), field.Get() })
                    gpu.Barrier(r, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                if (hasDepth)
                {
                    struct FieldK { float w, h, mvW, mvH, sx, sy, dtw, dth, daw, dah, t, inv; };
                    FieldK fk { (float) aw, (float) ah, (float) aw, (float) ah, 1.f, 1.f, (float) depthC->width, (float) depthC->height,
                                c.depthAreaW > 0 ? c.depthAreaW : (float) depthC->width, c.depthAreaH > 0 ? c.depthAreaH : (float) depthC->height,
                                time, c.invertedDepth ? 1.f : 0.f };
                    const auto UA = D3D12_RESOURCE_STATE_UNORDERED_ACCESS, RD = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                    for (int pass = 0; pass < 4; pass++)
                    {
                        const int base = nextSlot;
                        nextSlot += 6;
                        srv(tMv.Get(), DXGI_FORMAT_R32G32_FLOAT, base);
                        srv(tDepth.Get(), DXGI_FORMAT_R32_FLOAT, base + 1);
                        srv(grid.Get(), DXGI_FORMAT_R32_UINT, base + 2);
                        srv(carried.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT, base + 3);
                        if (pass < 2)
                            uav(grid.Get(), DXGI_FORMAT_R32_UINT, base + 4);
                        else
                            uav(pass == 2 ? carried.Get() : field.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT, base + 4);
                        cbv(&fk, sizeof(fk), nextCb++, base + 5);
                        gpu.list->SetComputeRootSignature(flowRoot.Get());
                        gpu.list->SetPipelineState(fieldPso[pass].Get());
                        D3D12_GPU_DESCRIPTOR_HANDLE g = heap->GetGPUDescriptorHandleForHeapStart();
                        g.ptr += (UINT64) base * inc;
                        gpu.list->SetComputeRootDescriptorTable(0, g);
                        go((aw + 15) / 16, (ah + 15) / 16);
                        D3D12_RESOURCE_BARRIER wait {};
                        wait.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                        gpu.list->ResourceBarrier(1, &wait);
                        if (pass == 1)
                            gpu.Barrier(grid.Get(), UA, RD);
                        else if (pass == 2)
                            gpu.Barrier(carried.Get(), UA, RD);
                    }
                }
                gpu.Barrier(field.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                srv(field.Get(), DXGI_FORMAT_R32G32B32A32_FLOAT, 9);
                gpu.list->EndQuery(clockHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 3);

                srv(tPrev.Get(), Readable(baseA->format), 0);
                srv(tCur.Get(), Readable(baseC->format), 1);
                srv(tPres.Get(), Readable(presC->format), 2);
                srv(tMv.Get(), DXGI_FORMAT_R32G32_FLOAT, 3);
                srv(hasDepth ? tDepth.Get() : tMv.Get(), hasDepth ? DXGI_FORMAT_R32_FLOAT : DXGI_FORMAT_R32G32_FLOAT, 4);
                srv(hudTex[hudRead].Get(), DXGI_FORMAT_R16G16_FLOAT, 5);
                srv(flow[0].Get(), DXGI_FORMAT_R16G16_FLOAT, 6);
                srv(pool.Get(), DXGI_FORMAT_R16_FLOAT, 7);
                srv(hasPrevDepth ? tPrevDepth.Get() : tMv.Get(), hasPrevDepth ? DXGI_FORMAT_R32_FLOAT : DXGI_FORMAT_R32G32_FLOAT, 8);
                auto raw = gpu.Texture(DXGI_FORMAT_R16G16B16A16_FLOAT, W, H, nullptr, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS); // before the cleaning (phase 2.3)
                gpu.Barrier(raw.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                uav(raw.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT, 11);
                uav(hudTex[1 - hudRead].Get(), DXGI_FORMAT_R16G16_FLOAT, 12);

                Constants k {};
                k.outW = (float) W, k.outH = (float) H;
                k.mvTexW = (float) aw, k.mvTexH = (float) ah, k.mvAreaW = (float) aw, k.mvAreaH = (float) ah;
                k.mvScaleX = 1, k.mvScaleY = 1;
                if (hasDepth)
                {
                    k.depthTexW = (float) depthC->width, k.depthTexH = (float) depthC->height;
                    k.depthAreaW = c.depthAreaW > 0 ? c.depthAreaW : (float) depthC->width;
                    k.depthAreaH = c.depthAreaH > 0 ? c.depthAreaH : (float) depthC->height;
                }
                k.t = time;
                k.hasHudless = (c.hasHudless && baseC != presC) ? 1.f : 0.f;
                k.hudThreshold = std::getenv("EVO_ANTES") ? 0.03f : 0.f; // 0: the cleaning puts the HUD on
                k.hasDepth = hasDepth ? 1.f : 0.f;
                k.invertedDepth = c.invertedDepth ? 1.f : 0.f;
                k.hudValid = hudValid ? 1.f : 0.f;
                k.hasFlow = 1.f;
                k.hasShade = 1.f;
                k.pad0 = 1.f, k.pad1 = (float) ew, k.pad2 = (float) eh; // HasRing, RingSize
                k.hasPrevDepth = !hasPrevDepth ? 0.f : mend ? 2.f : 1.f;
                cbv(&k, sizeof(k), 0, 13);
                cbuffer->Unmap(0, nullptr);

                ID3D12DescriptorHeap* heaps[] = { heap.Get() };
                gpu.list->SetDescriptorHeaps(1, heaps);
                gpu.list->SetComputeRootSignature(rootSig.Get());
                gpu.list->SetPipelineState(pso.Get());
                gpu.list->SetComputeRootDescriptorTable(0, heap->GetGPUDescriptorHandleForHeapStart());
                D3D12_RESOURCE_BARRIER again {};
                again.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                clock(4);
                go((W + 15) / 16, (H + 15) / 16);
                gpu.list->ResourceBarrier(1, &again);
                clock(5);
                {
                    struct CleanK { float w, h, on, hasHudless; } ck { (float) W, (float) H, !hasPrevDepth ? 0.f : mend ? 2.f : 1.f, k.hasHudless };
                    const int base = nextSlot;
                    nextSlot += 6;
                    gpu.Barrier(raw.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    gpu.Barrier(hudTex[1 - hudRead].Get(), hudState[1 - hudRead], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    hudState[1 - hudRead] = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                    for (int j = 0; j < 4; j++)
                        if (j < 2)
                            srv(j == 1 ? hudTex[1 - hudRead].Get() : raw.Get(), j == 1 ? DXGI_FORMAT_R16G16_FLOAT : DXGI_FORMAT_R16G16B16A16_FLOAT, base + j);
                        else
                            srv(j == 2 ? tPres.Get() : tCur.Get(), Readable(j == 2 ? presC->format : baseC->format), base + j);
                    uav(tOut.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT, base + 4);
                    cbv(&ck, sizeof(ck), nextCb++, base + 5);
                    gpu.list->SetComputeRootSignature(flowRoot.Get());
                    gpu.list->SetPipelineState(cleanPso.Get());
                    D3D12_GPU_DESCRIPTOR_HANDLE g = heap->GetGPUDescriptorHandleForHeapStart();
                    g.ptr += (UINT64) base * inc;
                    gpu.list->SetComputeRootDescriptorTable(0, g);
                    go((W + 15) / 16, (H + 15) / 16);
                    gpu.list->ResourceBarrier(1, &again);
                }
                clock(7);
                gpu.Barrier(tOut.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
                gpu.list->EndQuery(clockHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 1);
                gpu.list->ResolveQueryData(clockHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0, 8, clockBuffer.Get(), 0);
                hudRead = 1 - hudRead; // the memory just written is read by the next frame
                hudValid = true;

                // Read the result back
                D3D12_RESOURCE_DESC od = tOut->GetDesc();
                D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp {};
                UINT64 total = 0;
                gpu.device->GetCopyableFootprints(&od, 0, 1, 0, &fp, nullptr, nullptr, &total);
                auto readback = gpu.Buffer(total, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
                D3D12_TEXTURE_COPY_LOCATION dst { readback.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT }, src { tOut.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX };
                dst.PlacedFootprint = fp;
                src.SubresourceIndex = 0;
                gpu.list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
                // The HUD memory just written, to see what of the world was taken for HUD
                D3D12_RESOURCE_DESC hd = hudTex[hudRead]->GetDesc();
                D3D12_PLACED_SUBRESOURCE_FOOTPRINT hfp {};
                UINT64 hudTotal = 0;
                gpu.device->GetCopyableFootprints(&hd, 0, 1, 0, &hfp, nullptr, nullptr, &hudTotal);
                auto hudBack = gpu.Buffer(hudTotal, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
                D3D12_TEXTURE_COPY_LOCATION hdst { hudBack.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT }, hsrc { hudTex[hudRead].Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX };
                hdst.PlacedFootprint = hfp;
                hsrc.SubresourceIndex = 0;
                gpu.Barrier(hudTex[hudRead].Get(), hudState[hudRead], D3D12_RESOURCE_STATE_COPY_SOURCE);
                gpu.list->CopyTextureRegion(&hdst, 0, 0, 0, &hsrc, nullptr);
                gpu.Barrier(hudTex[hudRead].Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, hudState[hudRead]);
                gpu.Flush();
                std::vector<uint8_t> isHud((size_t) W * H);
                {
                    uint8_t* h = nullptr;
                    hudBack->Map(0, nullptr, (void**) &h);
                    for (uint32_t y = 0; y < H; y++)
                        for (uint32_t x = 0; x < W; x++)
                            isHud[(size_t) y * W + x] = ((const uint16_t*) (h + hfp.Offset + (size_t) y * hfp.Footprint.RowPitch))[x * 2] > 0x3800; // 0.5 as a half
                    hudBack->Unmap(0, nullptr);
                }

                {
                    UINT64* ticks = nullptr;
                    UINT64 frequency = 1;
                    clockBuffer->Map(0, nullptr, (void**) &ticks);
                    gpu.queue->GetTimestampFrequency(&frequency);
                    const double ms = (ticks[1] - ticks[0]) * 1000.0 / frequency;
                    const int parts[5][2] = { { 0, 2 }, { 2, 6 }, { 6, 3 }, { 4, 5 }, { 5, 7 } };
                    for (int j = 0; j < 5; j++)
                        partMs[j].push_back((ticks[parts[j][1]] - ticks[parts[j][0]]) * 100.0 / frequency); // each done ten times
                    gpuSum += ms, gpuWorst = std::max(gpuWorst, ms);
                    clockBuffer->Unmap(0, nullptr);
                }
                Image result;
                result.width = W, result.height = H, result.format = DXGI_FORMAT_R16G16B16A16_FLOAT, result.rowBytes = W * 8;
                result.data.resize((size_t) W * 8 * H);
                uint8_t* rb = nullptr;
                readback->Map(0, nullptr, (void**) &rb);
                for (uint32_t y = 0; y < H; y++)
                    std::memcpy(result.data.data() + (size_t) y * W * 8, rb + fp.Offset + (size_t) y * fp.Footprint.RowPitch, W * 8);
                readback->Unmap(0, nullptr);
                std::vector<float> gen;
                DecodeColour(result, gen);
                if (madeUpHud) // the map must come out as it is, whatever the world does
                {
                    size_t all = 0, bad = 0, edge = 0, edgeBad = 0;
                    for (int y = 0; y < (int) H; y++)
                        for (int x = 0; x < (int) W; x++)
                        {
                            const int kind = HudKind(x, y, (int) W, (int) H);
                            const size_t at = ((size_t) y * W + x) * 3;
                            const float e = std::max({ std::abs(gen[at] - rgbB[at]), std::abs(gen[at + 1] - rgbB[at + 1]), std::abs(gen[at + 2] - rgbB[at + 2]) });
                            if (kind == 1 || kind == 3)
                                all++, bad += e > 0.02f;
                            const int dx = x - (int) W * 3 / 10, dy = y - (int) H / 2, r2 = dx * dx + dy * dy;
                            if (r2 >= 130 * 130 && r2 < 150 * 150)
                                edge++, edgeBad += e > 0.1f;
                        }
                    std::printf("interfaz %llu: mal en el mapa %.3f%%, mal alrededor %.3f%%\n", (unsigned long long) truth.id, 100.0 * bad / all, 100.0 * edgeBad / edge);
                }

                // The references: C repeated, and A and C averaged
                std::vector<float> blend(rgbA.size());
                for (size_t j = 0; j < blend.size(); j++)
                    blend[j] = 0.5f * (rgbA[j] + rgbC[j]);

                if (nearFrames > 0 && std::find(picks.begin(), picks.end(), (unsigned long long) truth.id) == picks.end())
                {
                    shift();
                    continue;
                }
                const double r[6] = { Psnr(gen, rgbB), quick ? 0 : Psnr(rgbC, rgbB), quick ? 0 : Psnr(blend, rgbB),
                                      Ssim(gen, rgbB, W, H), quick ? 0 : Ssim(rgbC, rgbB, W, H), quick ? 0 : Ssim(blend, rgbB, W, H) };

                // The HUD zones, and the edges of objects: where the depth jumps (a nearer surface in front of a farther
                // one) within a few pixels
                std::vector<uint8_t> hudMask((size_t) W * H, 0), edgeMask((size_t) W * H, 0);
                for (size_t z = 0; z + 3 < zones.size(); z += 4)
                    for (uint32_t y = (uint32_t) (zones[z + 1] * H); y < (uint32_t) (zones[z + 3] * H) && y < H; y++)
                        for (uint32_t x = (uint32_t) (zones[z] * W); x < (uint32_t) (zones[z + 2] * W) && x < W; x++)
                            hudMask[(size_t) y * W + x] = 1;
                bool anyEdge = false;
                if (hasDepth)
                {
                    const uint32_t dw = depthC->width, dh = depthC->height;
                    const float aw2 = k.depthAreaW, ah2 = k.depthAreaH;
                    const auto nearness = [&](int x, int y)
                    {
                        x = std::clamp(x, 0, (int) dw - 1), y = std::clamp(y, 0, (int) dh - 1);
                        const float z = zc[(size_t) y * dw + x];
                        if (z < 0.0f || z > 1.0f) // in metres (UsualDepth in EvoFg.hlsl)
                            return std::min(0.1f / std::fabs(z), 1.0f);
                        return c.invertedDepth ? z : 1.0f - z; // larger is nearer
                    };
                    for (uint32_t y = 0; y < H; y++)
                        for (uint32_t x = 0; x < W; x++)
                        {
                            if (hudMask[(size_t) y * W + x])
                                continue;
                            const int dx = (int) ((x + 0.5f) * aw2 / W), dy = (int) ((y + 0.5f) * ah2 / H);
                            float lo = 1e9f, hi = -1e9f;
                            for (int oy = -2; oy <= 2; oy += 2)
                                for (int ox = -2; ox <= 2; ox += 2)
                                {
                                    const float z = nearness(dx + ox, dy + oy);
                                    lo = std::min(lo, z), hi = std::max(hi, z);
                                }
                            if (hi > 1e-6f && hi / std::max(lo, 1e-6f) > 1.5f)
                                edgeMask[(size_t) y * W + x] = 1, anyEdge = true;
                        }
                }
                const double hud[2] = { PsnrMasked(gen, rgbB, hudMask), quick ? 0 : PsnrMasked(blend, rgbB, hudMask) };
                const double edge[2] = { anyEdge ? PsnrMasked(gen, rgbB, edgeMask) : 0.0, anyEdge && !quick ? PsnrMasked(blend, rgbB, edgeMask) : 0.0 };
                // By zones: the outline of what is in the middle (Geralt), and the minimap (the first HUD zone)
                std::vector<uint8_t> manMask((size_t) W * H, 0), mapMask((size_t) W * H, 0), leftMask((size_t) W * H, 0);
                double count[8] = {};
                for (uint32_t y = 0; y < H; y++)
                    for (uint32_t x = 0; x < W; x++)
                    {
                        const size_t j = (size_t) y * W + x;
                        const bool middle = x > W * 0.33f && x < W * 0.67f && y > H * 0.22f && y < H * 0.97f;
                        manMask[j] = middle && edgeMask[j];
                        mapMask[j] = zones.size() >= 4 && x >= zones[0] * W && x < zones[2] * W && y >= zones[1] * H && y < zones[3] * H;
                        leftMask[j] = x >= W * 0.70f && x < W * 0.866f && y < H * 0.27f; // the world left of the minimap, with its two signs
                        const float* g = &gen[j * (gen.size() / ((size_t) W * H))];
                        const float* t = &rgbB[j * (rgbB.size() / ((size_t) W * H))];
                        const float light = std::max(0.1f, 0.3f * t[0] + 0.59f * t[1] + 0.11f * t[2]);
                        const bool wrong = std::max({ std::fabs(g[0] - t[0]), std::fabs(g[1] - t[1]), std::fabs(g[2] - t[2]) }) > 0.35f * light;
                        count[0] += manMask[j], count[1] += manMask[j] && wrong, count[2] += mapMask[j], count[3] += mapMask[j] && wrong;
                        count[4] += !hudMask[j] && isHud[j], count[5] += middle && isHud[j];
                        count[6] += leftMask[j], count[7] += leftMask[j] && wrong;
                    }
                const double zoneNow[8] = { count[0] ? PsnrMasked(gen, rgbB, manMask) : 0, 100 * count[1] / std::max(1.0, count[0]), count[2] ? PsnrMasked(gen, rgbB, mapMask) : 0,
                                            100 * count[3] / std::max(1.0, count[2]), 100 * count[4] / (W * H), 100 * count[5] / (W * H * 0.255), PsnrMasked(gen, rgbB, leftMask), 100 * count[7] / std::max(1.0, count[6]) };
                for (int j = 0; j < 8; j++)
                    zone[j] += zoneNow[j];
                // Dots: pixels that few around are like, where the real frame has nothing of the kind (one of every two lines)
                {
                    const size_t gc = gen.size() / ((size_t) W * H), tc = rgbB.size() / ((size_t) W * H);
                    const auto alone = [&](const std::vector<float>& f, size_t n, int x, int y)
                    {
                        float v[8];
                        int m = 0;
                        for (int oy = -1; oy <= 1; oy++)
                            for (int ox = -1; ox <= 1; ox++)
                                if (ox || oy)
                                {
                                    const float *a = &f[((size_t) y * W + x) * n], *b = &f[((size_t) (y + oy) * W + x + ox) * n];
                                    v[m++] = std::max({ std::fabs(a[0] - b[0]), std::fabs(a[1] - b[1]), std::fabs(a[2] - b[2]) });
                                }
                        std::nth_element(v, v + 3, v + 8);
                        return v[3];
                    };
                    for (int y = 4; y < (int) H - 4; y += 2)
                        for (int x = 4; x < (int) W - 4; x++)
                        {
                            const float a = alone(gen, gc, x, y);
                            if (a < 0.1f)
                                continue;
                            float most = 0;
                            for (int n = 0; n < 9; n++)
                                most = std::max(most, alone(rgbB, tc, x + (n % 3 - 1) * 2, y + (n / 3 - 1) * 2));
                            dots += a > most * 1.5f ? 2 : 0;
                        }
                }
                std::fprintf(csv, "%llu,%.3f,%.3f,%.3f,%.4f,%.4f,%.4f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.4f,%.4f,%.3f,%.3f\n", (unsigned long long) truth.id, r[0], r[1], r[2], r[3],
                             r[4], r[5], hud[0], hud[1], edge[0], edge[1], zoneNow[0], zoneNow[1], zoneNow[2], zoneNow[3], zoneNow[4], zoneNow[5], zoneNow[6], zoneNow[7]);
                for (int j = 0; j < 6; j++)
                    sum[j] += r[j];
                sumHud[0] += hud[0], sumHud[1] += hud[1];
                if (anyEdge)
                    sumEdge[0] += edge[0], sumEdge[1] += edge[1], doneEdge++;
                std::printf("  %llu  generado %.2f dB / %.4f   repetir %.2f / %.4f   mezcla %.2f / %.4f\n", (unsigned long long) truth.id, r[0],
                            r[3], r[1], r[4], r[2], r[5]);

                if (done < pictures || std::find(picks.begin(), picks.end(), (unsigned long long) truth.id) != picks.end())
                {
                    wchar_t n[64];
                    swprintf(n, 64, L"%05llu", (unsigned long long) truth.id);
                    WriteBmp(out / (std::wstring(L"generado_") + n + L".bmp"), gen, W, H);
                    WriteBmp(out / (std::wstring(L"real_") + n + L".bmp"), rgbB, W, H);
                    std::vector<float> err(gen.size());
                    for (size_t j = 0; j < err.size(); j++)
                        err[j] = std::fabs(std::clamp(gen[j], 0.f, 1.f) - std::clamp(rgbB[j], 0.f, 1.f));
                    WriteBmp(out / (std::wstring(L"error_") + n + L".bmp"), err, W, H, 4.f);
                }
                done++;
            }
            else
                std::printf("  %llu: formato no soportado, se omite\n", (unsigned long long) truth.id);
        }

        shift();
        (fourth ? haveB3 : third ? haveB2 : haveB) = haveC;
    }
    std::fclose(csv);
    if (vignette)
    {
        double k[3] = {};
        const auto left = [&](const std::array<double, 4>& v) { return v[3] - k[0] * v[0] - k[1] * v[1] - k[2] * v[2]; };
        const auto median = [&] { std::vector<double> e; for (const auto& v : vig) e.push_back(std::fabs(left(v))); if (e.empty()) return 0.0; std::nth_element(e.begin(), e.begin() + e.size() / 2, e.end()); return e[e.size() / 2]; };
        const double before = median();
        for (int it = 0; it < 20 && vig.size() > 100; it++)
        {
            double m[3][4] = {};
            for (const auto& v : vig)
            {
                const double e = left(v), w = 1 / (1 + e * e / (0.06 * 0.06));
                for (int i = 0; i < 3; i++)
                {
                    for (int j = 0; j < 3; j++)
                        m[i][j] += w * v[i] * v[j];
                    m[i][3] += w * v[i] * v[3];
                }
            }
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++)
                    if (j != i)
                    {
                        const double f = m[j][i] / m[i][i];
                        for (int q = 0; q < 4; q++)
                            m[j][q] -= f * m[i][q];
                    }
            for (int i = 0; i < 3; i++)
                k[i] = m[i][3] / m[i][i];
        }
        std::printf("VIGNETA %zu puntos, k %.3f %.3f %.3f, diferencia mediana %.4f -> %.4f, ganancia", vig.size(), k[0], k[1], k[2], before, median());
        for (double q : { 0.25, 0.5, 1.0, 1.5, 2.0 })
            std::printf(" %.2f:%.3f", q, std::exp(k[0] * q + k[1] * q * q + k[2] * q * q * q));
        std::printf("\n");
        return 0;
    }

    if (done == 0)
    {
        std::printf("No hubo tres fotogramas seguidos utilizables\n");
        return 1;
    }
    std::printf("\nMEDIA de %d fotogramas (mas es mejor)\n", done);
    std::printf("  generado  PSNR %.2f dB   SSIM %.4f\n", sum[0] / done, sum[3] / done);
    std::printf("  hud       generado %.2f dB   mezcla %.2f dB\n", sumHud[0] / done, sumHud[1] / done);
    std::printf("  bordes    generado %.2f dB   mezcla %.2f dB\n", doneEdge ? sumEdge[0] / doneEdge : 0.0, doneEdge ? sumEdge[1] / doneEdge : 0.0);
    std::printf("  motas     %.0f por fotograma\n", dots / done);
    std::printf("  zonas     geralt %.3f dB, mal %.3f%%   mapa %.3f dB, mal %.3f%%   falso hud %.3f%%, en geralt %.3f%%\n", zone[0] / done, zone[1] / done, zone[2] / done, zone[3] / done, zone[4] / done, zone[5] / done);
    std::printf("  repetir   PSNR %.2f dB   SSIM %.4f\n", sum[1] / done, sum[4] / done);
    std::printf("  mezcla    PSNR %.2f dB   SSIM %.4f\n", sum[2] / done, sum[5] / done);
    if (timing > 0)
    {
        double m[5];
        for (int j = 0; j < 5; j++)
        {
            std::sort(partMs[j].begin(), partMs[j].end());
            m[j] = partMs[j].empty() ? 0 : partMs[j][partMs[j].size() / 2];
        }
        std::printf("  partes    flujo %.3f   interfaz y luz %.3f   campo %.3f   generador %.3f   limpieza %.3f ms (medianas)\n", m[0], m[1], m[2], m[3], m[4]);
    }
    std::printf("  gpu       %.2f ms de media, %.2f ms el peor\n", gpuSum / done, gpuWorst);
    std::printf("Resultados en %ls\n", out.c_str());
    return 0;
}
