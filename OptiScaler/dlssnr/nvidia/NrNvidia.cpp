// optiscaler-renegado: NVIDIA Neural Rendering pass. See NrNvidia.h.
// Built without the precompiled header on purpose.

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "NrNvidia.h"
#include "NrConstants.h"
#include "NrShader.h"
#include "NrReuseConstants.h"
#include "NrReuseShader.h"
#include "NrStabShader.h"

#include <d3dcompiler.h>
#include <nvsdk_ngx_defs.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace NrNv
{
DXGI_FORMAT TypedFormat(DXGI_FORMAT format)
{
    switch (format)
    {
    case DXGI_FORMAT_R32_TYPELESS:
        return DXGI_FORMAT_R32_FLOAT;
    case DXGI_FORMAT_R16_TYPELESS:
        return DXGI_FORMAT_R16_UNORM;
    case DXGI_FORMAT_R24G8_TYPELESS:
        return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    case DXGI_FORMAT_R32G8X24_TYPELESS:
        return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    case DXGI_FORMAT_D32_FLOAT:
        return DXGI_FORMAT_R32_FLOAT;
    case DXGI_FORMAT_R32G32_TYPELESS:
        return DXGI_FORMAT_R32G32_FLOAT;
    case DXGI_FORMAT_R16G16_TYPELESS:
        return DXGI_FORMAT_R16G16_FLOAT;
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
        return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default:
        return format;
    }
}

namespace
{
constexpr unsigned int kSrvCount = 6;             // the codec reads five, reuse six
constexpr unsigned int kUavCount = 2;
constexpr unsigned int kDescriptorsPerSlot = kSrvCount + kUavCount + 1;
constexpr unsigned int kSlots = 256;           // twelve dispatches a frame at most, over sixteen frames in flight
constexpr unsigned int kConstantStride = 256;
constexpr uint64_t kKeepFrames = 16;           // retired objects outlive every frame the GPU may still be running
constexpr uint64_t kCreationWait = 8;          // frames between CreateFeature and the first evaluation
constexpr unsigned int kSettleFrames = 30;     // a model setting must hold this long before the model is rebuilt
constexpr DXGI_FORMAT kWorkFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
constexpr auto kRead = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
constexpr auto kWrite = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

// Codec modes
constexpr uint32_t kEncode = 0;
constexpr uint32_t kResolve = 1;
constexpr uint32_t kDownsample = 2;
constexpr uint32_t kClampProxy = 8; // the encoded range, restored between two passes
constexpr uint32_t kSuppressHalo = 13;

// Reuse modes (NrReuseShader.h)
constexpr uint32_t kCapture = 0;
constexpr uint32_t kSaveMotion = 2;
constexpr uint32_t kCompose = 3;
constexpr uint32_t kEstimate = 5;
constexpr uint32_t kFill = 6;

template <typename T> void SafeRelease(T*& object)
{
    if (object != nullptr)
        object->Release();
    object = nullptr;
}

void Transition(ID3D12GraphicsCommandList* cmd, ID3D12Resource* resource, D3D12_RESOURCE_STATES from,
                D3D12_RESOURCE_STATES to)
{
    if (resource == nullptr || from == to)
        return;

    D3D12_RESOURCE_BARRIER barrier {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = from;
    barrier.Transition.StateAfter = to;
    cmd->ResourceBarrier(1, &barrier);
}

float Bounded(float value, float fallback, float low, float high)
{
    return std::isfinite(value) ? (std::min)((std::max)(value, low), high) : fallback;
}

void SetTuning(NVSDK_NGX_Parameter* params, const ModelSettings& settings)
{
    params->Set("DLSSNR.Intensity", settings.intensity);
    params->Set("DLSSNR.Style", settings.style);
    params->Set("DLSSNR.LocalStructureStrength", settings.structure);
    params->Set("DLSSNR.LocalToneStrength", settings.tone);
    params->Set("DLSSNR.SkinStructureStrength", settings.skin);
    params->Set("DLSSNR.UseAutoMask", settings.autoMask ? 1u : 0u);
}

void SetCreationParameters(NVSDK_NGX_Parameter* params, const ModelSettings& settings, unsigned int width,
                           unsigned int height)
{
    params->Set("DLSSNR.Enabled", 1u);
    params->Set("DLSSNR.Width", width);
    params->Set("DLSSNR.Height", height);
    params->Set("CreationNodeMask", 1u);
    params->Set("VisibilityNodeMask", 1u);
    params->Set("DLSSNR.Hint.Render.Preset", settings.preset);
    SetTuning(params, settings);
    params->Set("DLSSNR.UICorrection", 1u);

    for (const char* key :
         { "DLSSNR.ControlMask", "DLSSNR.UI", "DLSSNR.UIAlpha", "DLSSNR.Backbuffer" })
        params->Set(key, static_cast<ID3D12Resource*>(nullptr));

    for (const char* key :
         { "DLSSNR.UISubrectBaseX", "DLSSNR.UISubrectBaseY", "DLSSNR.UISubrectWidth", "DLSSNR.UISubrectHeight",
           "DLSSNR.UIAlphaSubrectBaseX", "DLSSNR.UIAlphaSubrectBaseY", "DLSSNR.UIAlphaSubrectWidth",
           "DLSSNR.UIAlphaSubrectHeight", "DLSSNR.BackbufferSubrectBaseX", "DLSSNR.BackbufferSubrectBaseY",
           "DLSSNR.BackbufferSubrectWidth", "DLSSNR.BackbufferSubrectHeight" })
        params->Set(key, 0u);
}

DlssNrConstants BaseConstants(uint32_t mode, unsigned int width, unsigned int height)
{
    DlssNrConstants constants {};
    constants.Mode = mode;
    constants.Width = width;
    constants.Height = height;
    constants.WhitePoint = 1.0f;
    constants.CompareZoom = 1.0f;
    constants.PreExposure = 1.0f;
    return constants;
}
} // namespace

ID3D12Resource* Pass::CreateTexture(DXGI_FORMAT format, unsigned int width, unsigned int height,
                                    D3D12_RESOURCE_STATES state, D3D12_RESOURCE_FLAGS flags)
{
    D3D12_HEAP_PROPERTIES heap {};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC desc {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = height;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = format;
    desc.SampleDesc.Count = 1;
    desc.Flags = flags;

    ID3D12Resource* resource = nullptr;

    if (FAILED(_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr,
                                                IID_PPV_ARGS(&resource))))
        return nullptr;

    return resource;
}

bool Pass::EnsureShader(ID3D12Device* device)
{
    if (_pipeline != nullptr && _heap != nullptr && _constantsMapped != nullptr)
        return true;

    if (_shaderFailed)
        return false;

    _shaderFailed = true; // cleared on success

    D3D12_DESCRIPTOR_RANGE ranges[3] {};
    ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    ranges[0].NumDescriptors = kSrvCount;
    ranges[0].OffsetInDescriptorsFromTableStart = 0;
    ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
    ranges[1].NumDescriptors = kUavCount;
    ranges[1].OffsetInDescriptorsFromTableStart = kSrvCount;
    ranges[2].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_CBV;
    ranges[2].NumDescriptors = 1;
    ranges[2].OffsetInDescriptorsFromTableStart = kSrvCount + kUavCount;

    D3D12_ROOT_PARAMETER parameter {};
    parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameter.DescriptorTable.NumDescriptorRanges = 3;
    parameter.DescriptorTable.pDescriptorRanges = ranges;
    parameter.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_STATIC_SAMPLER_DESC sampler {};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    D3D12_ROOT_SIGNATURE_DESC signature {};
    signature.NumParameters = 1;
    signature.pParameters = &parameter;
    signature.NumStaticSamplers = 1;
    signature.pStaticSamplers = &sampler;

    // Loaded at run time: the module adds no import to the dll
    const HMODULE d3d12 = GetModuleHandleW(L"d3d12.dll");
    const auto serialize =
        d3d12 != nullptr ? reinterpret_cast<decltype(&D3D12SerializeRootSignature)>(
                               reinterpret_cast<void*>(GetProcAddress(d3d12, "D3D12SerializeRootSignature")))
                         : nullptr;
    ID3DBlob* blob = nullptr;
    ID3DBlob* error = nullptr;

    if (serialize == nullptr || FAILED(serialize(&signature, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &error)))
    {
        SafeRelease(error);
        SafeRelease(blob);
        return false;
    }

    SafeRelease(error);
    const HRESULT made = device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                                     IID_PPV_ARGS(&_rootSignature));
    SafeRelease(blob);

    if (FAILED(made))
        return false;

    D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline {};
    pipeline.pRootSignature = _rootSignature;
    pipeline.CS.pShaderBytecode = DlssNr_cso;
    pipeline.CS.BytecodeLength = sizeof(DlssNr_cso);

    if (FAILED(device->CreateComputePipelineState(&pipeline, IID_PPV_ARGS(&_pipeline))))
        return false;

    D3D12_DESCRIPTOR_HEAP_DESC heap {};
    heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    heap.NumDescriptors = kSlots * kDescriptorsPerSlot;
    heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;

    if (FAILED(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&_heap))))
        return false;

    _descriptorSize = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    D3D12_HEAP_PROPERTIES upload {};
    upload.Type = D3D12_HEAP_TYPE_UPLOAD;

    D3D12_RESOURCE_DESC buffer {};
    buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    buffer.Width = UINT64(kSlots) * kConstantStride;
    buffer.Height = 1;
    buffer.DepthOrArraySize = 1;
    buffer.MipLevels = 1;
    buffer.SampleDesc.Count = 1;
    buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    if (FAILED(device->CreateCommittedResource(&upload, D3D12_HEAP_FLAG_NONE, &buffer,
                                               D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&_constants))))
        return false;

    D3D12_RANGE nothing { 0, 0 };
    void* mapped = nullptr;

    if (FAILED(_constants->Map(0, &nothing, &mapped)) || mapped == nullptr)
        return false;

    _constantsMapped = static_cast<unsigned char*>(mapped);
    _shaderFailed = false;
    return true;
}

void Pass::Bind(ID3D12GraphicsCommandList* cmd, ID3D12PipelineState* pipeline, const void* constants,
                ID3D12Resource* const* reads, ID3D12Resource* target, ID3D12Resource* second, unsigned int width,
                unsigned int height)
{
    const unsigned int slot = _slot;
    _slot = (_slot + 1) % kSlots;

    D3D12_CPU_DESCRIPTOR_HANDLE cpu = _heap->GetCPUDescriptorHandleForHeapStart();
    cpu.ptr += SIZE_T(slot) * kDescriptorsPerSlot * _descriptorSize;

    for (unsigned int i = 0; i < kSrvCount; ++i)
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC view {};
        view.Format = TypedFormat(reads[i]->GetDesc().Format);
        view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.Texture2D.MipLevels = 1;
        _device->CreateShaderResourceView(reads[i], &view, cpu);
        cpu.ptr += _descriptorSize;
    }

    ID3D12Resource* const outputs[kUavCount] = { target, second ? second : target };

    for (unsigned int i = 0; i < kUavCount; ++i)
    {
        D3D12_UNORDERED_ACCESS_VIEW_DESC view {};
        view.Format = TypedFormat(outputs[i]->GetDesc().Format);
        view.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        _device->CreateUnorderedAccessView(outputs[i], nullptr, &view, cpu);
        cpu.ptr += _descriptorSize;
    }

    std::memcpy(_constantsMapped + SIZE_T(slot) * kConstantStride, constants, sizeof(DlssNrConstants));

    D3D12_CONSTANT_BUFFER_VIEW_DESC view {};
    view.BufferLocation = _constants->GetGPUVirtualAddress() + UINT64(slot) * kConstantStride;
    view.SizeInBytes = kConstantStride;
    _device->CreateConstantBufferView(&view, cpu);

    D3D12_GPU_DESCRIPTOR_HANDLE gpu = _heap->GetGPUDescriptorHandleForHeapStart();
    gpu.ptr += UINT64(slot) * kDescriptorsPerSlot * _descriptorSize;

    cmd->SetDescriptorHeaps(1, &_heap);
    cmd->SetComputeRootSignature(_rootSignature);
    cmd->SetPipelineState(pipeline);
    cmd->SetComputeRootDescriptorTable(0, gpu);
    cmd->Dispatch((width + 7) / 8, (height + 7) / 8, 1);
}

bool Pass::Dispatch(ID3D12GraphicsCommandList* cmd, const void* constants, ID3D12Resource* source,
                    ID3D12Resource* model, ID3D12Resource* original, ID3D12Resource* target, ID3D12Resource* keep,
                    unsigned int width, unsigned int height)
{
    ID3D12Resource* const reads[kSrvCount] = { source, model ? model : source, original ? original : source,
                                               source, source, source };
    Bind(cmd, _pipeline, constants, reads, target, keep, width, height);
    return true;
}

void Pass::Retire(ID3D12Resource*& texture)
{
    if (ID3D12Resource* held = texture)
        _retired.push_back({ _frame, [held]() { held->Release(); } });

    texture = nullptr;
}

void Pass::RetireReuse()
{
    ID3D12Resource** const textures[] = { &_history.detail[0],      &_history.detail[1],
                                          &_history.colourDepth[0], &_history.colourDepth[1],
                                          &_history.motion,         &_history.composed,
                                          &_history.estimate };

    for (ID3D12Resource** texture : textures)
        Retire(*texture);

    _history = History {};
}

// The reuse shader and its textures. A failure only turns reuse off.
bool Pass::EnsureReuse(ID3D12Device* device, ID3D12Resource* motion)
{
    if (_reuseFailed)
        return false;

    if (_reusePipeline == nullptr)
    {
        D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline {};
        pipeline.pRootSignature = _rootSignature;
        pipeline.CS.pShaderBytecode = dlssnr_detail_reuse_cso;
        pipeline.CS.BytecodeLength = sizeof(dlssnr_detail_reuse_cso);

        if (FAILED(device->CreateComputePipelineState(&pipeline, IID_PPV_ARGS(&_reusePipeline))))
        {
            _reusePipeline = nullptr;
            _reuseFailed = true;
            return false;
        }
    }

    // The two-frame vectors replace the game's motion texture, so they are as large as it is
    const D3D12_RESOURCE_DESC desc = motion->GetDesc();

    if (_history.composed != nullptr)
    {
        const D3D12_RESOURCE_DESC have = _history.composed->GetDesc();

        if (have.Width != desc.Width || have.Height != desc.Height)
            RetireReuse();
    }

    if (_history.composed != nullptr)
        return true;

    const auto flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    for (unsigned int i = 0; i < 2; ++i)
    {
        _history.detail[i] = CreateTexture(kWorkFormat, _modelWidth, _modelHeight, kWrite, flags);
        _history.colourDepth[i] =
            CreateTexture(DXGI_FORMAT_R32G32B32A32_FLOAT, _modelWidth, _modelHeight, kWrite, flags);
    }

    _history.motion = CreateTexture(DXGI_FORMAT_R32G32_FLOAT, _modelWidth, _modelHeight, kWrite, flags);
    _history.estimate = CreateTexture(kWorkFormat, _modelWidth, _modelHeight, kWrite, flags);
    _history.composed = CreateTexture(DXGI_FORMAT_R32G32_FLOAT, static_cast<unsigned int>(desc.Width), desc.Height,
                                      kWrite, flags);

    if (_history.detail[0] == nullptr || _history.detail[1] == nullptr || _history.colourDepth[0] == nullptr ||
        _history.colourDepth[1] == nullptr || _history.motion == nullptr || _history.estimate == nullptr ||
        _history.composed == nullptr)
    {
        RetireReuse();
        _reuseFailed = true;
        return false;
    }

    return true;
}

bool Pass::EnsureStabilizerShaders(ID3D12Device* device)
{
    if (_stabPipelines[2] != nullptr)
        return true;

    // Windows' own shader compiler, loaded at run time
    const HMODULE compiler = LoadLibraryW(L"d3dcompiler_47.dll");
    const auto compile = compiler != nullptr ? reinterpret_cast<pD3DCompile>(
                                                   reinterpret_cast<void*>(GetProcAddress(compiler, "D3DCompile")))
                                             : nullptr;

    if (compile == nullptr)
        return false;

    const char* const entries[3] = { "Guides", "Encode", "Decode" };
    const char* const defines[3] = { "STAB_GUIDES", "STAB_ENCODE", "STAB_DECODE" };

    for (unsigned int i = 0; i < 3; ++i)
    {
        const D3D_SHADER_MACRO macros[] = { { defines[i], "1" }, { nullptr, nullptr } };
        ID3DBlob* code = nullptr;
        ID3DBlob* errors = nullptr;
        const HRESULT built = compile(kStabShader, sizeof(kStabShader) - 1, nullptr, macros, nullptr, entries[i],
                                      "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
        SafeRelease(errors);

        if (FAILED(built) || code == nullptr)
        {
            SafeRelease(code);
            return false;
        }

        D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline {};
        pipeline.pRootSignature = _rootSignature;
        pipeline.CS.pShaderBytecode = code->GetBufferPointer();
        pipeline.CS.BytecodeLength = code->GetBufferSize();
        SafeRelease(_stabPipelines[i]);
        const HRESULT made = device->CreateComputePipelineState(&pipeline, IID_PPV_ARGS(&_stabPipelines[i]));
        SafeRelease(code);

        if (FAILED(made))
        {
            _stabPipelines[i] = nullptr;
            return false;
        }
    }

    return true;
}

bool Pass::CreateStabilizer(ID3D12GraphicsCommandList* cmd, const Frame& frame, const Ngx& ngx)
{
    const auto flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    _stab.carrier = CreateTexture(kWorkFormat, _modelWidth, _modelHeight, kWrite, flags);
    _stab.steady = CreateTexture(kWorkFormat, _modelWidth, _modelHeight, kWrite, flags);
    _stab.answer = CreateTexture(kWorkFormat, _modelWidth, _modelHeight, kWrite, flags);
    _stab.depth = CreateTexture(DXGI_FORMAT_R32_FLOAT, _modelWidth, _modelHeight, kWrite, flags);
    _stab.motion = CreateTexture(DXGI_FORMAT_R32G32_FLOAT, _modelWidth, _modelHeight, kWrite, flags);

    if (_stab.carrier == nullptr || _stab.steady == nullptr || _stab.answer == nullptr || _stab.depth == nullptr ||
        _stab.motion == nullptr)
    {
        FailStabilizer(0, ngx);
        return false;
    }

    auto result = ngx.GetCapabilityParameters(&_stab.params);

    if (result == NVSDK_NGX_Result_Success && _stab.params != nullptr)
    {
        NVSDK_NGX_Parameter* p = _stab.params;
        const unsigned int featureFlags =
            NVSDK_NGX_DLSS_Feature_Flags_IsHDR | NVSDK_NGX_DLSS_Feature_Flags_MVLowRes |
            NVSDK_NGX_DLSS_Feature_Flags_AutoExposure |
            (frame.depthInverted ? NVSDK_NGX_DLSS_Feature_Flags_DepthInverted : 0);
        p->Set(NVSDK_NGX_Parameter_CreationNodeMask, 1u);
        p->Set(NVSDK_NGX_Parameter_VisibilityNodeMask, 1u);
        p->Set(NVSDK_NGX_Parameter_Width, _modelWidth);
        p->Set(NVSDK_NGX_Parameter_Height, _modelHeight);
        p->Set(NVSDK_NGX_Parameter_OutWidth, _modelWidth);
        p->Set(NVSDK_NGX_Parameter_OutHeight, _modelHeight);
        p->Set(NVSDK_NGX_Parameter_PerfQualityValue, static_cast<int>(NVSDK_NGX_PerfQuality_Value_DLAA));
        p->Set(NVSDK_NGX_Parameter_DLSS_Feature_Create_Flags, featureFlags);
        result = ngx.CreateFeature(cmd, NVSDK_NGX_Feature_SuperSampling, p, &_stab.feature);
    }

    if (result != NVSDK_NGX_Result_Success || _stab.feature == nullptr)
    {
        _stab.feature = nullptr;
        FailStabilizer(static_cast<unsigned int>(result), ngx);
        return false;
    }

    _stab.createdAt = _frame;
    _stab.depthInverted = frame.depthInverted;
    return true;
}

void Pass::RetireStabilizer(const Ngx& ngx)
{
    if (_stab.feature != nullptr || _stab.params != nullptr)
    {
        NVSDK_NGX_Handle* feature = _stab.feature;
        NVSDK_NGX_Parameter* params = _stab.params;
        auto release = ngx.ReleaseFeature;
        auto destroy = ngx.DestroyParameters;

        _retired.push_back({ _frame,
                             [feature, params, release, destroy]()
                             {
                                 if (feature != nullptr && release != nullptr)
                                     release(feature);
                                 if (params != nullptr && destroy != nullptr)
                                     destroy(params);
                             } });
    }

    for (ID3D12Resource** texture : { &_stab.carrier, &_stab.steady, &_stab.answer, &_stab.depth, &_stab.motion })
        Retire(*texture);

    _stab = Stabilizer {};
}

// Stays off until it is switched off and on again; NR itself is not touched
void Pass::FailStabilizer(unsigned int code, const Ngx& ngx)
{
    RetireStabilizer(ngx);
    _stabFailed = true;
    _status.stabilizer = StabState::Failed;
    _status.stabilizerCode = code;
}

// Returns the answer to compose: the steadied one, or the one handed in while there is none. Reads input, answer,
// depth and motion; what it returns is readable.
ID3D12Resource* Pass::Stabilize(ID3D12Device* device, ID3D12GraphicsCommandList* cmd, const Frame& frame,
                                ID3D12Resource* input, ID3D12Resource* answer, ID3D12Resource* depth,
                                ID3D12Resource* motion, bool mayCreate, const Ngx& ngx)
{
    if (_stabFailed)
    {
        _status.stabilizer = StabState::Failed;
        return answer;
    }

    _status.stabilizer = StabState::Starting;
    _status.stabilizerCode = 0;

    if (!EnsureStabilizerShaders(device))
    {
        FailStabilizer(0, ngx);
        return answer;
    }

    if (_stab.feature != nullptr && _stab.depthInverted != frame.depthInverted)
        RetireStabilizer(ngx);

    if (_stab.feature == nullptr)
    {
        if (mayCreate)
            CreateStabilizer(cmd, frame, ngx);

        return answer;
    }

    if (_frame < _stab.createdAt + kCreationWait)
        return answer;

    StabConstants constants {};
    constants.width = _modelWidth;
    constants.height = _modelHeight;
    constants.motionX = frame.motionRegion.x;
    constants.motionY = frame.motionRegion.y;
    constants.motionWidth = frame.motionRegion.width;
    constants.motionHeight = frame.motionRegion.height;
    constants.depthX = frame.depthRegion.x;
    constants.depthY = frame.depthRegion.y;
    constants.depthWidth = frame.depthRegion.width;
    constants.depthHeight = frame.depthRegion.height;
    constants.mvScaleX = frame.mvScaleX;
    constants.mvScaleY = frame.mvScaleY;

    const auto step = [&](unsigned int which, ID3D12Resource* t0, ID3D12Resource* t1, ID3D12Resource* t2,
                          ID3D12Resource* target, ID3D12Resource* second)
    {
        ID3D12Resource* const reads[kSrvCount] = { t0, t1, t2 ? t2 : t0, t0, t0, t0 };
        Bind(cmd, _stabPipelines[which], &constants, reads, target, second, _modelWidth, _modelHeight);
    };

    step(0, motion, depth, nullptr, _stab.depth, _stab.motion);
    step(1, input, answer, nullptr, _stab.carrier, nullptr);
    Transition(cmd, _stab.depth, kWrite, kRead);
    Transition(cmd, _stab.motion, kWrite, kRead);
    Transition(cmd, _stab.carrier, kWrite, kRead);

    NVSDK_NGX_Parameter* p = _stab.params;
    p->Set(NVSDK_NGX_Parameter_Color, _stab.carrier);
    p->Set(NVSDK_NGX_Parameter_Output, _stab.steady);
    p->Set(NVSDK_NGX_Parameter_Depth, _stab.depth);
    p->Set(NVSDK_NGX_Parameter_MotionVectors, _stab.motion);
    p->Set(NVSDK_NGX_Parameter_Jitter_Offset_X, 0.0f);
    p->Set(NVSDK_NGX_Parameter_Jitter_Offset_Y, 0.0f);
    p->Set(NVSDK_NGX_Parameter_MV_Scale_X, 1.0f);
    p->Set(NVSDK_NGX_Parameter_MV_Scale_Y, 1.0f);
    // A frame it did not see breaks its history
    p->Set(NVSDK_NGX_Parameter_Reset, (frame.reset || _stab.ranAt + 1 != _frame) ? 1 : 0);
    p->Set(NVSDK_NGX_Parameter_DLSS_Render_Subrect_Dimensions_Width, _modelWidth);
    p->Set(NVSDK_NGX_Parameter_DLSS_Render_Subrect_Dimensions_Height, _modelHeight);
    p->Set(NVSDK_NGX_Parameter_DLSS_Pre_Exposure, 1.0f);
    p->Set(NVSDK_NGX_Parameter_DLSS_Exposure_Scale, 1.0f);
    p->Set(NVSDK_NGX_Parameter_Sharpness, 0.0f);

    const auto result = ngx.EvaluateFeature(cmd, _stab.feature, p, nullptr);

    Transition(cmd, _stab.depth, kRead, kWrite);
    Transition(cmd, _stab.motion, kRead, kWrite);
    Transition(cmd, _stab.carrier, kRead, kWrite);

    if (result != NVSDK_NGX_Result_Success)
    {
        FailStabilizer(static_cast<unsigned int>(result), ngx);
        return answer;
    }

    Transition(cmd, _stab.steady, kWrite, kRead);
    step(2, input, _stab.steady, answer, _stab.answer, nullptr);
    Transition(cmd, _stab.steady, kRead, kWrite);
    Transition(cmd, _stab.answer, kWrite, kRead);

    _stab.ranAt = _frame;
    _status.stabilizer = StabState::Running;
    return _stab.answer;
}

void Pass::RetireFeature(Slot& slot, const Ngx& ngx)
{
    if (slot.feature != nullptr || slot.params != nullptr)
    {
        NVSDK_NGX_Handle* feature = slot.feature;
        NVSDK_NGX_Parameter* params = slot.params;
        auto release = ngx.ReleaseFeature;
        auto destroy = ngx.DestroyParameters;

        _retired.push_back({ _frame,
                             [feature, params, release, destroy]()
                             {
                                 if (feature != nullptr && release != nullptr)
                                     release(feature);
                                 if (params != nullptr && destroy != nullptr)
                                     destroy(params);
                             } });
    }

    slot = Slot {};
}

void Pass::RetireAllFeatures(const Ngx& ngx)
{
    for (Slot& slot : _slots)
        RetireFeature(slot, ngx);

    RetireStabilizer(ngx);
}

void Pass::RetireTextures()
{
    ID3D12Resource** const textures[] = { &_proxy, &_original, &_small, &_answer, &_between, &_depthClone, &_motionClone };

    for (ID3D12Resource** texture : textures)
    {
        if (ID3D12Resource* held = *texture)
            _retired.push_back({ _frame, [held]() { held->Release(); } });

        *texture = nullptr;
    }

    _width = _height = _modelWidth = _modelHeight = 0;
    RetireReuse();
}

void Pass::Collect(bool everything)
{
    for (size_t i = 0; i < _retired.size();)
    {
        if (everything || _frame >= _retired[i].frame + kKeepFrames)
        {
            _retired[i].free();
            _retired.erase(_retired.begin() + static_cast<std::ptrdiff_t>(i));
        }
        else
        {
            ++i;
        }
    }
}

bool Pass::EnsureTextures(const Frame& frame, unsigned int modelWidth, unsigned int modelHeight)
{
    if (_proxy != nullptr && _width == frame.width && _height == frame.height && _modelWidth == modelWidth &&
        _modelHeight == modelHeight)
        return true;

    RetireTextures();

    const auto flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    _proxy = CreateTexture(kWorkFormat, frame.width, frame.height, kWrite, flags);
    _original = CreateTexture(kWorkFormat, frame.width, frame.height, kWrite, flags);
    _answer = CreateTexture(kWorkFormat, modelWidth, modelHeight, kWrite, flags);
    _between = CreateTexture(kWorkFormat, modelWidth, modelHeight, kWrite, flags);
    const bool reduced = modelWidth != frame.width || modelHeight != frame.height;

    if (reduced)
        _small = CreateTexture(kWorkFormat, modelWidth, modelHeight, kWrite, flags);

    if (_proxy == nullptr || _original == nullptr || _answer == nullptr || _between == nullptr ||
        (reduced && _small == nullptr))
    {
        RetireTextures();
        return false;
    }

    _width = frame.width;
    _height = frame.height;
    _modelWidth = modelWidth;
    _modelHeight = modelHeight;
    return true;
}

// Typeless guides are copied into a typed texture the model can read
ID3D12Resource* Pass::ReadableGuide(ID3D12GraphicsCommandList* cmd, ID3D12Resource* source,
                                    D3D12_RESOURCE_STATES state, ID3D12Resource*& clone)
{
    const D3D12_RESOURCE_DESC desc = source->GetDesc();
    const DXGI_FORMAT typed = TypedFormat(desc.Format);

    if (typed == desc.Format)
    {
        Transition(cmd, source, state, kRead);
        return source;
    }

    if (clone != nullptr)
    {
        const D3D12_RESOURCE_DESC have = clone->GetDesc();

        if (have.Width != desc.Width || have.Height != desc.Height || have.Format != typed)
        {
            ID3D12Resource* held = clone;
            _retired.push_back({ _frame, [held]() { held->Release(); } });
            clone = nullptr;
        }
    }

    if (clone == nullptr)
    {
        clone = CreateTexture(typed, static_cast<unsigned int>(desc.Width), desc.Height,
                              D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE);

        if (clone == nullptr)
            return nullptr;
    }

    Transition(cmd, source, state, D3D12_RESOURCE_STATE_COPY_SOURCE);
    cmd->CopyResource(clone, source);
    Transition(cmd, source, D3D12_RESOURCE_STATE_COPY_SOURCE, state);
    Transition(cmd, clone, D3D12_RESOURCE_STATE_COPY_DEST, kRead);
    return clone;
}

void Pass::Idle(const Ngx& ngx)
{
    ++_frame;
    RetireAllFeatures(ngx);
    RetireTextures();
    Collect(false);
    _status = {};
}

void Pass::Shutdown(const Ngx& ngx)
{
    RetireAllFeatures(ngx);
    RetireTextures();
    Collect(true);

    if (_constants != nullptr && _constantsMapped != nullptr)
        _constants->Unmap(0, nullptr);

    _constantsMapped = nullptr;
    SafeRelease(_constants);
    SafeRelease(_heap);
    SafeRelease(_pipeline);
    SafeRelease(_reusePipeline);
    _reuseFailed = false;
    for (auto& pipeline : _stabPipelines)
        SafeRelease(pipeline);
    _stabFailed = false;
    SafeRelease(_rootSignature);
    _shaderFailed = false;
    _device = nullptr;
    _status = {};
}

bool Pass::CreateModel(Slot& slot, ID3D12GraphicsCommandList* cmd, const ModelSettings& settings, const Ngx& ngx)
{
    slot.created = settings;
    auto result = ngx.GetCapabilityParameters(&slot.params);

    if (result == NVSDK_NGX_Result_Success && slot.params != nullptr)
    {
        SetCreationParameters(slot.params, settings, _modelWidth, _modelHeight);
        result = ngx.CreateFeature(cmd, static_cast<NVSDK_NGX_Feature>(18), slot.params, &slot.feature);
    }

    if (result != NVSDK_NGX_Result_Success || slot.feature == nullptr)
    {
        slot.feature = nullptr;
        RetireFeature(slot, ngx);
        slot.created = settings;
        slot.failed = true;
        slot.code = static_cast<unsigned int>(result);
        return false;
    }

    slot.createdAt = _frame;
    slot.reset = true;
    return true;
}

NVSDK_NGX_Result Pass::Evaluate(Slot& slot, ID3D12GraphicsCommandList* cmd, const Frame& frame, ID3D12Resource* input,
                                ID3D12Resource* depth, ID3D12Resource* motion, const Ngx& ngx)
{
    slot.params->Set("DLSSNR.Color", input);
    slot.params->Set("DLSSNR.Depth", depth);
    slot.params->Set("DLSSNR.MVec", motion);
    slot.params->Set("DLSSNR.Output", _answer);
    slot.params->Set("DLSSNR.Enabled", 1u);
    slot.params->Set("DLSSNR.Width", _modelWidth);
    slot.params->Set("DLSSNR.Height", _modelHeight);
    slot.params->Set("DLSSNR.DepthInverted", frame.depthInverted ? 1u : 0u);
    slot.params->Set("DLSSNR.Reset", (frame.reset || slot.reset) ? 1u : 0u);

    for (const char* key : { "DLSSNR.ColorSubrectBaseX", "DLSSNR.ColorSubrectBaseY", "DLSSNR.OutputSubrectBaseX",
                             "DLSSNR.OutputSubrectBaseY" })
        slot.params->Set(key, 0u);

    slot.params->Set("DLSSNR.ColorSubrectWidth", _modelWidth);
    slot.params->Set("DLSSNR.ColorSubrectHeight", _modelHeight);
    slot.params->Set("DLSSNR.OutputSubrectWidth", _modelWidth);
    slot.params->Set("DLSSNR.OutputSubrectHeight", _modelHeight);
    slot.params->Set("DLSSNR.DepthSubrectBaseX", frame.depthRegion.x);
    slot.params->Set("DLSSNR.DepthSubrectBaseY", frame.depthRegion.y);
    slot.params->Set("DLSSNR.DepthSubrectWidth", frame.depthRegion.width);
    slot.params->Set("DLSSNR.DepthSubrectHeight", frame.depthRegion.height);
    slot.params->Set("DLSSNR.MVecSubrectBaseX", frame.motionRegion.x);
    slot.params->Set("DLSSNR.MVecSubrectBaseY", frame.motionRegion.y);
    slot.params->Set("DLSSNR.MVecSubrectWidth", frame.motionRegion.width);
    slot.params->Set("DLSSNR.MVecSubrectHeight", frame.motionRegion.height);
    slot.params->Set("DLSSNR.MVecScaleX", frame.mvScaleX);
    slot.params->Set("DLSSNR.MVecScaleY", frame.mvScaleY);
    SetTuning(slot.params, slot.created);

    const auto result = ngx.EvaluateFeature(cmd, slot.feature, slot.params, nullptr);

    if (result == NVSDK_NGX_Result_Success)
        slot.reset = false;

    return result;
}

void Pass::Run(ID3D12Device* device, ID3D12GraphicsCommandList* cmd, const Frame& frame, const Settings& wanted,
               const Ngx& ngx)
{
    ++_frame;
    Collect(false);

    // Only a frame that saves its detail leaves a usable history for the next one
    const bool historyValid = _history.valid;
    const bool lastReused = _history.reused;
    const ID3D12Resource* const historyWas = _history.composed; // new textures hold nothing yet
    _history.valid = _history.reused = false;

    if (!ngx.Complete())
    {
        _status.state = State::NoDriver;
        return;
    }

    if (device == nullptr || cmd == nullptr || frame.output == nullptr || frame.depth == nullptr ||
        frame.motion == nullptr || frame.width == 0 || frame.height == 0 || frame.depthRegion.width == 0 ||
        frame.depthRegion.height == 0 || frame.motionRegion.width == 0 || frame.motionRegion.height == 0)
    {
        _status = { State::BadInputs };
        return;
    }

    const D3D12_RESOURCE_DESC output = frame.output->GetDesc();

    if (output.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || output.SampleDesc.Count != 1 ||
        !(output.Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) || output.Width < frame.width ||
        output.Height < frame.height)
    {
        _status = { State::BadInputs };
        return;
    }

    if (_device != device)
    {
        // A new device: what belonged to the old one is left alone rather than freed under its feet
        if (_device != nullptr)
        {
            _retired.clear();
            for (Slot& slot : _slots)
                slot = Slot {};

            _proxy = _original = _small = _answer = _between = _depthClone = _motionClone = nullptr;
            _history = History {};
            _stab = Stabilizer {};
            for (auto& pipeline : _stabPipelines)
                pipeline = nullptr;
            _stabFailed = false;
            _reusePipeline = nullptr;
            _reuseFailed = false;
            _rootSignature = nullptr;
            _pipeline = nullptr;
            _heap = nullptr;
            _constants = nullptr;
            _constantsMapped = nullptr;
            _shaderFailed = false;
        }

        _device = device;
    }

    Settings settings = wanted;
    settings.modelScale = Bounded(wanted.modelScale, 1.0f, 0.5f, 1.0f);
    const unsigned int passes = (std::min)((std::max)(wanted.passes, 1u), kMaxPasses);
    const auto modelWidth = static_cast<unsigned int>(float(frame.width) * settings.modelScale + 0.5f);
    const auto modelHeight = static_cast<unsigned int>(float(frame.height) * settings.modelScale + 0.5f);

    _status.width = frame.width;
    _status.height = frame.height;
    _status.modelWidth = modelWidth;
    _status.modelHeight = modelHeight;
    _status.wantedPasses = passes;

    // A change of size rebuilds every model; a change of a pass's settings rebuilds that pass and clears its failure
    if (_proxy != nullptr && (_modelWidth != modelWidth || _modelHeight != modelHeight || _width != frame.width ||
                              _height != frame.height))
        RetireAllFeatures(ngx);

    for (unsigned int i = 0; i < kMaxPasses; ++i)
    {
        Slot& slot = _slots[i];

        if (i >= passes)
        {
            RetireFeature(slot, ngx);
            continue;
        }

        if ((slot.feature == nullptr && !slot.failed) || settings.model[i] == slot.created)
        {
            slot.pendingFrames = 0;
            continue;
        }

        if (!(settings.model[i] == slot.pending))
        {
            slot.pending = settings.model[i];
            slot.pendingFrames = 0;
        }

        if (++slot.pendingFrames >= kSettleFrames)
            RetireFeature(slot, ngx);
    }

    if (_slots[0].failed)
    {
        _status.passes = 0;
        return;
    }

    if (!EnsureShader(device) || !EnsureTextures(frame, modelWidth, modelHeight))
    {
        _status.state = State::ResourceFailed;
        return;
    }

    // At most one model is created per frame; a pass runs once every pass before it does
    bool createdNow = false;

    for (unsigned int i = 0; i < passes && !createdNow; ++i)
    {
        Slot& slot = _slots[i];

        if (slot.failed)
            break;

        if (slot.feature == nullptr)
        {
            createdNow = true;

            if (!CreateModel(slot, cmd, settings.model[i], ngx) && i == 0)
            {
                _status.state = State::CreateFailed;
                _status.code = slot.code;
                _status.passes = 0;
                return;
            }
        }
    }

    unsigned int ready = 0;

    while (ready < passes && _slots[ready].feature != nullptr && !_slots[ready].failed && _frame >= _slots[ready].createdAt + kCreationWait)
        ++ready;

    _status.failedPass = 0;

    for (unsigned int i = 1; i < passes; ++i)
    {
        if (_slots[i].failed)
        {
            _status.failedPass = i + 1;
            _status.code = _slots[i].code;
            break;
        }
    }

    // A model just created has put its own work on this list: start evaluating from the next frame on
    if (ready == 0 || createdNow)
    {
        if (ready == 0)
        {
            _status.state = State::Starting;
            _status.passes = 0;
        }

        return;
    }

    ID3D12Resource* depth = ReadableGuide(cmd, frame.depth, frame.depthState, _depthClone);
    ID3D12Resource* motion =
        depth != nullptr ? ReadableGuide(cmd, frame.motion, frame.motionState, _motionClone) : nullptr;

    const auto restoreGuide = [&](ID3D12Resource* used, ID3D12Resource* original, D3D12_RESOURCE_STATES state)
    {
        if (used == nullptr)
            return;

        if (used == original)
            Transition(cmd, original, kRead, state);
        else
            Transition(cmd, used, kRead, D3D12_RESOURCE_STATE_COPY_DEST);
    };

    if (depth == nullptr || motion == nullptr)
    {
        restoreGuide(depth, frame.depth, frame.depthState);
        _status.state = State::ResourceFailed;
        _slots[0].reset = true;
        return;
    }

    const float paperWhite = Bounded(settings.paperWhite, 1.0f, 0.05f, 20.0f);
    const uint32_t passthrough = frame.linearHdr ? 0u : 1u;

    // 1. The picture becomes what the model expects, and is kept as it was
    Transition(cmd, frame.output, frame.outputState, kRead);

    DlssNrConstants encode = BaseConstants(kEncode, frame.width, frame.height);
    encode.WhitePoint = paperWhite;
    encode.Passthrough = passthrough;
    Dispatch(cmd, &encode, frame.output, nullptr, nullptr, _proxy, _original, frame.width, frame.height);

    Transition(cmd, _proxy, kWrite, kRead);
    Transition(cmd, _original, kWrite, kRead);
    Transition(cmd, frame.output, kRead, kWrite);

    // 2. Smaller model resolution
    ID3D12Resource* input = _proxy;

    if (_small != nullptr)
    {
        DlssNrConstants down = BaseConstants(kDownsample, modelWidth, modelHeight);
        Dispatch(cmd, &down, _proxy, nullptr, nullptr, _small, nullptr, modelWidth, modelHeight);
        Transition(cmd, _small, kWrite, kRead);
        input = _small;
    }

    // Constants of the reuse shader for this frame
    DlssNrDetailReuseConstants reuse {};
    reuse.WorkWidth = modelWidth;
    reuse.WorkHeight = modelHeight;
    reuse.MotionWidth = frame.motionRegion.width;
    reuse.MotionHeight = frame.motionRegion.height;
    reuse.MotionBaseX = frame.motionRegion.x;
    reuse.MotionBaseY = frame.motionRegion.y;
    reuse.DepthWidth = frame.depthRegion.width;
    reuse.DepthHeight = frame.depthRegion.height;
    reuse.DepthBaseX = frame.depthRegion.x;
    reuse.DepthBaseY = frame.depthRegion.y;
    reuse.DepthInverted = frame.depthInverted ? 1u : 0u;
    reuse.MvScaleX = frame.mvScaleX;
    reuse.MvScaleY = frame.mvScaleY;
    reuse.DepthTolerance = 0.051f;
    reuse.ClipGamma = 1.25f;
    reuse.ClipFalloff = 1.0f;
    reuse.SigmaFloor = 0.01f;
    reuse.MotionReject = 0.5f;
    reuse.FillStrength = 1.0f;
    reuse.FillRadius = 24.0f * float(modelHeight) / 1080.0f;

    const auto reuseStep = [&](uint32_t mode, ID3D12Resource* t0, ID3D12Resource* t1, ID3D12Resource* t2,
                               ID3D12Resource* t3, ID3D12Resource* t4, ID3D12Resource* target,
                               ID3D12Resource* second, unsigned int width, unsigned int height)
    {
        reuse.Mode = mode;
        ID3D12Resource* const reads[kSrvCount] = { t0,           t1 ? t1 : t0, t2 ? t2 : t0,
                                                   t3 ? t3 : t0, t4 ? t4 : t0, t0 };
        Bind(cmd, _reusePipeline, &reuse, reads, target, second, width, height);
    };

    bool keep = false;

    if (settings.reuse && EnsureReuse(device, frame.motion))
        keep = true;
    else if (!settings.reuse)
        RetireReuse();

    bool modelMustRun = false;

    for (unsigned int i = 0; i < ready; ++i)
        modelMustRun = modelMustRun || _slots[i].reset;

    const bool sameHistory = historyWas != nullptr && _history.composed == historyWas;
    const bool reusing = keep && sameHistory && historyValid && !lastReused && !frame.reset && !modelMustRun && ready == passes &&
                         _status.failedPass == 0;

    // The model last ran two frames ago: give it the movement across both
    Frame modelFrame = frame;
    ID3D12Resource* modelMotion = motion;
    const bool composed = keep && sameHistory && lastReused && !reusing;

    if (composed)
    {
        Transition(cmd, _history.motion, kWrite, kRead);
        reuseStep(kCompose, motion, nullptr, nullptr, motion, _history.motion, _history.composed, nullptr,
                  frame.motionRegion.width, frame.motionRegion.height);
        Transition(cmd, _history.motion, kRead, kWrite);
        Transition(cmd, _history.composed, kWrite, kRead);
        modelMotion = _history.composed;
        modelFrame.motionRegion.x = modelFrame.motionRegion.y = 0;
    }

    // 3. The passes. Each reads the previous answer, brought back into the encoded range
    bool evaluated = false;
    ID3D12Resource* passInput = input;
    unsigned int done = 0;
    auto result = NVSDK_NGX_Result_Success;

    for (unsigned int i = 0; i < (reusing ? 0 : ready); ++i)
    {
        if (i > 0)
        {
            // _answer holds the previous pass and is readable; _between takes it and becomes the input
            if (i > 1)
                Transition(cmd, _between, kRead, kWrite);

            DlssNrConstants clamp = BaseConstants(kClampProxy, modelWidth, modelHeight);
            Dispatch(cmd, &clamp, _answer, nullptr, nullptr, _between, nullptr, modelWidth, modelHeight);
            Transition(cmd, _between, kWrite, kRead);
            Transition(cmd, _answer, kRead, kWrite);
            passInput = _between;
        }

        result = Evaluate(_slots[i], cmd, modelFrame, passInput, depth, modelMotion, ngx);

        if (result != NVSDK_NGX_Result_Success)
        {
            _slots[i].failed = true;
            _slots[i].code = static_cast<unsigned int>(result);

            // The previous pass's answer is still in _between
            if (i > 0)
                _status.failedPass = i + 1;

            break;
        }

        Transition(cmd, _answer, kWrite, kRead);
        ++done;
    }

    evaluated = done > 0;

    if (composed)
        Transition(cmd, _history.composed, kRead, kWrite);

    // After a later pass failed, _answer is writable again and the last good answer is the clamped copy
    const bool fellBack = !reusing && evaluated && done < ready;
    bool answerReadable = evaluated && !fellBack;
    bool betweenReadable = passInput == _between;
    ID3D12Resource* finalAnswer = fellBack ? _between : _answer;

    if (reusing)
    {
        // The saved detail, moved to where things are now, then gaps filled from neighbours
        const unsigned int current = _history.current;
        Transition(cmd, _history.detail[current], kWrite, kRead);
        Transition(cmd, _history.colourDepth[current], kWrite, kRead);
        reuseStep(kEstimate, input, _history.detail[current], _history.colourDepth[current], motion, depth,
                  _history.estimate, nullptr, modelWidth, modelHeight);
        Transition(cmd, _history.detail[current], kRead, kWrite);
        Transition(cmd, _history.colourDepth[current], kRead, kWrite);
        Transition(cmd, _history.estimate, kWrite, kRead);
        reuseStep(kFill, input, _history.estimate, nullptr, nullptr, depth, _answer, nullptr, modelWidth,
                  modelHeight);
        Transition(cmd, _history.estimate, kRead, kWrite);
        reuseStep(kSaveMotion, motion, nullptr, nullptr, motion, nullptr, _history.motion, nullptr, modelWidth,
                  modelHeight);
        Transition(cmd, _answer, kWrite, kRead);
        evaluated = true;
        answerReadable = true;
        finalAnswer = _answer;
    }

    // Dark rims are lifted on the model's own grid, into whichever work texture is free
    const float haloDark = Bounded(settings.haloDark, 0.0f, 0.0f, 1.0f);
    const float haloBright = Bounded(settings.haloBright, 0.0f, 0.0f, 1.0f);

    if (evaluated && !reusing && (haloDark > 0.0f || haloBright > 0.0f))
    {
        ID3D12Resource* const target = fellBack ? _answer : _between;
        bool& targetReadable = fellBack ? answerReadable : betweenReadable;

        if (targetReadable)
            Transition(cmd, target, kRead, kWrite);

        DlssNrConstants halo = BaseConstants(kSuppressHalo, modelWidth, modelHeight);
        halo.HaloSuppression = haloDark;
        halo.HaloBrightSuppression = haloBright;
        halo.HaloRadius = Bounded(settings.haloRadius, 2.0f, 1.0f, 4.0f);
        Dispatch(cmd, &halo, input, finalAnswer, nullptr, target, nullptr, modelWidth, modelHeight);
        Transition(cmd, target, kWrite, kRead);
        targetReadable = true;
        finalAnswer = target;
    }

    // Keep this frame's detail for the next one
    if (keep && evaluated && !fellBack)
    {
        const unsigned int next = 1u - _history.current;
        reuseStep(kCapture, input, finalAnswer, depth, nullptr, nullptr, _history.detail[next],
                  _history.colourDepth[next], modelWidth, modelHeight);
        _history.current = next;
        _history.valid = true;
        _history.reused = reusing;
    }

    // The steadied edit, if asked for
    bool steadied = false;

    if (settings.stabilize && evaluated)
    {
        ID3D12Resource* const stable =
            Stabilize(device, cmd, frame, input, finalAnswer, depth, motion, !createdNow, ngx);
        steadied = stable != finalAnswer;
        finalAnswer = stable;
    }
    else if (!settings.stabilize)
    {
        RetireStabilizer(ngx);
        _stabFailed = false;
        _status.stabilizer = StabState::Off;
    }

    // 4. The models' change goes back onto the real picture, once
    if (evaluated)
    {
        DlssNrConstants resolve = BaseConstants(kResolve, frame.width, frame.height);
        resolve.WhitePoint = paperWhite;
        resolve.Passthrough = passthrough;
        resolve.TransferStrength = Bounded(settings.transfer, 1.0f, 0.0f, 2.0f);
        resolve.ColourStrength = Bounded(settings.colour, 1.0f, 0.0f, 2.0f);
        resolve.MaxRatio = Bounded(settings.maxRatio, 2.0f, 1.0f, 8.0f);
        resolve.Transfer = 1; // matched residual
        resolve.DebugScale = paperWhite;
        resolve.ApplyModel = 1;
        resolve.CompareMode = settings.compare ? 2u : 0u;
        resolve.CompareSplit = 0.5f;
        resolve.SkinProtection = settings.skinProtection ? 1u : 0u;
        resolve.ShowSkinMask = settings.skinProtection && settings.showSkinMask ? 1u : 0u;
        resolve.SkinDetail = Bounded(settings.skinDetail, 1.0f, 0.0f, 1.0f);
        resolve.SkinColour = Bounded(settings.skinColour, 1.0f, 0.0f, 1.0f);
        resolve.EnvironmentDetail = Bounded(settings.envDetail, 1.0f, 0.0f, 1.0f);
        resolve.EnvironmentColour = Bounded(settings.envColour, 1.0f, 0.0f, 1.0f);
        resolve.ModelWorkScale = settings.modelScale;
        resolve.HaloRadius = 2.0f;
        Dispatch(cmd, &resolve, input, finalAnswer, _original, frame.output, nullptr, frame.width, frame.height);

        D3D12_RESOURCE_BARRIER written {};
        written.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        written.UAV.pResource = frame.output;
        cmd->ResourceBarrier(1, &written);

        _status.state = State::Running;
        _status.passes = reusing ? passes : done;

        if (reusing)
            ++_status.reused;

        _status.code = _status.failedPass ? _slots[_status.failedPass - 1].code : 0;
        ++_status.frames;
    }
    else
    {
        _status.state = State::EvaluateFailed;
        _status.code = static_cast<unsigned int>(result);
        _status.passes = 0;
    }

    if (steadied)
        Transition(cmd, _stab.answer, kRead, kWrite);

    if (answerReadable)
        Transition(cmd, _answer, kRead, kWrite);

    if (betweenReadable)
        Transition(cmd, _between, kRead, kWrite);

    Transition(cmd, frame.output, kWrite, frame.outputState);
    Transition(cmd, _proxy, kRead, kWrite);
    Transition(cmd, _original, kRead, kWrite);

    if (_small != nullptr)
        Transition(cmd, _small, kRead, kWrite);

    restoreGuide(depth, frame.depth, frame.depthState);
    restoreGuide(motion, frame.motion, frame.motionState);
}
} // namespace NrNv
