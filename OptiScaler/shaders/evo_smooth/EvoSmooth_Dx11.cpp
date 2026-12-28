#include "pch.h"
#include "EvoSmooth_Dx11.h"

#include <Config.h>
#include <State.h>
#include <gpu_time/GpuTime_Dx11.h>
#include "precompile/EvoSmooth_Shader.h"

using Microsoft::WRL::ComPtr;

namespace EvoSmooth
{
static thread_local int _done = 0;
Done::Done() { _done++; }
Done::~Done() { _done--; }

struct Pass
{
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> view;
    ComPtr<ID3D11UnorderedAccessView> target;
};

struct Work
{
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11ComputeShader> shaders[kPasses];
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11Buffer> constants;
    std::unique_ptr<GpuTime_Dx11> time;
    Pass original, clean, sharp, edges, result;
    D3D11_TEXTURE2D_DESC made {};
    bool failed = false; // this device or this kind of image can't: not tried again every frame
};
static std::unique_ptr<Work> _work;

std::pair<DXGI_FORMAT, DXGI_FORMAT> Formats(DXGI_FORMAT format)
{
    switch (format)
    {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        return { DXGI_FORMAT_R8G8B8A8_TYPELESS, DXGI_FORMAT_R8G8B8A8_UNORM };
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        return { DXGI_FORMAT_B8G8R8A8_TYPELESS, DXGI_FORMAT_B8G8R8A8_UNORM };
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
    case DXGI_FORMAT_R10G10B10A2_UNORM:
        return { DXGI_FORMAT_R10G10B10A2_TYPELESS, DXGI_FORMAT_R10G10B10A2_UNORM };
    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
        return { DXGI_FORMAT_R16G16B16A16_TYPELESS, DXGI_FORMAT_R16G16B16A16_FLOAT };
    default:
        return { DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN };
    }
}

Constants Values(int32_t width, int32_t height, DXGI_FORMAT format)
{
    auto config = Config::Instance();
    return { width,
             height,
             std::clamp(config->EvoSmoothStrength.value_or_default(), 0.0f, 3.0f),
             0.06f,
             config->EvoSmoothEdges.value_or_default() ? 1u : 0u,
             compare ? 1u : 0u,
             Formats(format).second == DXGI_FORMAT_R16G16B16A16_FLOAT ? 1u : 0u,
             std::clamp(config->EvoSmoothClean.value_or_default(), 0.0f, 1.0f) };
}

static bool Make(ID3D11Device* device, const D3D11_TEXTURE2D_DESC& image, DXGI_FORMAT texture, DXGI_FORMAT seen, bool written, Pass& pass)
{
    pass = {};
    D3D11_TEXTURE2D_DESC d {};
    d.Width = image.Width, d.Height = image.Height;
    d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = texture;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | (written ? D3D11_BIND_UNORDERED_ACCESS : 0);
    if (FAILED(device->CreateTexture2D(&d, nullptr, &pass.texture)))
        return false;
    const CD3D11_SHADER_RESOURCE_VIEW_DESC view(D3D11_SRV_DIMENSION_TEXTURE2D, seen, 0, 1);
    if (FAILED(device->CreateShaderResourceView(pass.texture.Get(), &view, &pass.view)))
        return false;
    const CD3D11_UNORDERED_ACCESS_VIEW_DESC target(D3D11_UAV_DIMENSION_TEXTURE2D, seen);
    return !written || SUCCEEDED(device->CreateUnorderedAccessView(pass.texture.Get(), &target, &pass.target));
}

static bool Prepare(ID3D11Device* device, const D3D11_TEXTURE2D_DESC& image)
{
    if (_work == nullptr || _work->device.Get() != device)
    {
        _work = std::make_unique<Work>();
        _work->device = device;
        const std::pair<const void*, size_t> code[kPasses] { { EvoSmoothClean_cso, sizeof(EvoSmoothClean_cso) },
                                                             { EvoSmoothSharp_cso, sizeof(EvoSmoothSharp_cso) },
                                                             { EvoSmoothEdges_cso, sizeof(EvoSmoothEdges_cso) },
                                                             { EvoSmoothSmooth_cso, sizeof(EvoSmoothSmooth_cso) } };
        const CD3D11_BUFFER_DESC buffer(sizeof(Constants), D3D11_BIND_CONSTANT_BUFFER);
        _work->failed = device->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0 || FAILED(device->CreateBuffer(&buffer, nullptr, &_work->constants));
        CD3D11_SAMPLER_DESC sampler(D3D11_DEFAULT);
        sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        _work->failed = _work->failed || FAILED(device->CreateSamplerState(&sampler, &_work->sampler));
        for (int i = 0; i < kPasses && !_work->failed; i++)
            _work->failed = FAILED(device->CreateComputeShader(code[i].first, code[i].second, nullptr, &_work->shaders[i]));
        if (!_work->failed)
            _work->time = std::make_unique<GpuTime_Dx11>(device);
        LOG_INFO("EVOLUTION-593 smoothing: {}", _work->failed ? "this device can't" : "ready");
        if (_work->failed)
            state = "this graphics device can't run it";
    }
    if (_work->failed && _work->made.Width == 0)
        return false;
    if (_work->made.Width == image.Width && _work->made.Height == image.Height && _work->made.Format == image.Format &&
        _work->made.SampleDesc.Count == image.SampleDesc.Count)
        return !_work->failed;

    _work->made = image;
    const auto [typeless, plain] = Formats(image.Format);
    UINT support = 0;
    device->CheckFormatSupport(plain, &support);
    _work->failed = plain == DXGI_FORMAT_UNKNOWN || image.SampleDesc.Count > 1 || image.ArraySize > 1 ||
                    (support & D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW) == 0 ||
                    !Make(device, image, typeless, plain, false, _work->original) ||
                    !Make(device, image, DXGI_FORMAT_R8G8_UNORM, DXGI_FORMAT_R8G8_UNORM, true, _work->edges) ||
                    !Make(device, image, typeless, plain, true, _work->clean) ||
                    !Make(device, image, DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16B16A16_FLOAT, true, _work->sharp) ||
                    !Make(device, image, typeless, plain, true, _work->result);
    LOG_INFO("EVOLUTION-593 smoothing: image {}x{} format {} samples {}: {}", image.Width, image.Height, (int) image.Format,
             image.SampleDesc.Count, _work->failed ? "not possible" : "ready");
    if (_work->failed)
        state = "this kind of image can't be smoothed";
    return !_work->failed;
}

bool Wanted() { return Config::Instance()->EvoSmoothEnabled.value_or_default(); }

void Apply(IDXGISwapChain* swapChain)
{
    if (_done > 0 || swapChain == nullptr || State::Instance().isShuttingDown)
        return;
    if (!Wanted())
    {
        _work.reset(); // its memory goes back to the game
        return;
    }

    ComPtr<ID3D11Texture2D> image;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&image))))
        return;
    image->GetDevice(&device);
    device->GetImmediateContext(&context);
    D3D11_TEXTURE2D_DESC desc {};
    image->GetDesc(&desc);
    if (desc.Width < 64 || desc.Height < 64 || !Prepare(device.Get(), desc))
        return;
    state = "";

    // The game's own bindings, they last from one frame to the next
    ComPtr<ID3D11ComputeShader> shader;
    ID3D11ClassInstance* instances[256] = {};
    UINT count = 256;
    ID3D11ShaderResourceView* views[3] = {};
    ComPtr<ID3D11UnorderedAccessView> target;
    ComPtr<ID3D11Buffer> buffer;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11Predicate> predicate;
    BOOL predicateValue = FALSE;
    context->CSGetShader(&shader, instances, &count);
    context->CSGetShaderResources(0, 3, views);
    context->CSGetUnorderedAccessViews(0, 1, &target);
    context->CSGetConstantBuffers(0, 1, &buffer);
    context->CSGetSamplers(0, 1, &sampler);
    context->GetPredication(&predicate, &predicateValue);
    context->SetPredication(nullptr, FALSE);

    if (const auto ms = _work->time->ReadGpuTime(context.Get()); ms.has_value() && ms.value() < 50.0)
        gpuMs = gpuMs * 0.95 + ms.value() * 0.05;
    {
        ScopedGpuTime_Dx11 timed(_work->time.get(), context.Get());
        context->CopyResource(_work->original.texture.Get(), image.Get());

        const Constants constants = Values((int32_t) desc.Width, (int32_t) desc.Height, desc.Format);
        context->UpdateSubresource(_work->constants.Get(), 0, nullptr, &constants, 0, 0);
        context->CSSetConstantBuffers(0, 1, _work->constants.GetAddressOf());
        context->CSSetSamplers(0, 1, _work->sampler.GetAddressOf());

        Pass* const reads[kPasses] { &_work->original, &_work->clean, &_work->sharp, &_work->sharp };
        Pass* const outputs[kPasses] { &_work->clean, &_work->sharp, &_work->edges, &_work->result };
        ID3D11ShaderResourceView* const none[3] = {};
        for (int i = 0; i < kPasses; i++)
        {
            context->CSSetShaderResources(0, 3, none);
            context->CSSetUnorderedAccessViews(0, 1, outputs[i]->target.GetAddressOf(), nullptr);
            ID3D11ShaderResourceView* const inputs[3] { reads[i]->view.Get(), i == 3 ? _work->edges.view.Get() : nullptr,
                                                        i == 3 ? _work->original.view.Get() : nullptr };
            context->CSSetShaderResources(0, 3, inputs);
            context->CSSetShader(_work->shaders[i].Get(), nullptr, 0);
            context->Dispatch((desc.Width + 7) / 8, (desc.Height + 7) / 8, 1);
        }
        ID3D11UnorderedAccessView* const nothing = nullptr;
        context->CSSetUnorderedAccessViews(0, 1, &nothing, nullptr);
        context->CSSetShaderResources(0, 3, none);
        context->CopyResource(image.Get(), _work->result.texture.Get());
    }

    context->CSSetShader(shader.Get(), instances, count);
    context->CSSetShaderResources(0, 3, views);
    context->CSSetUnorderedAccessViews(0, 1, target.GetAddressOf(), nullptr);
    context->CSSetConstantBuffers(0, 1, buffer.GetAddressOf());
    context->CSSetSamplers(0, 1, sampler.GetAddressOf());
    context->SetPredication(predicate.Get(), predicateValue);
    for (auto v : views)
        SAFE_RELEASE(v);
    for (UINT i = 0; i < count; i++)
        SAFE_RELEASE(instances[i]);
}
} // namespace EvoSmooth
