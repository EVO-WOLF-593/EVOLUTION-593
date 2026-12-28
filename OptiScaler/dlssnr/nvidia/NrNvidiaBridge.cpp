#include "pch.h"
#include "NrNvidiaBridge.h"

#include <Config.h>
#include <State.h>
#include <misc/IdentifyGpu.h>
#include <proxies/Nvngx_Proxy.h>
#include <upscalers/IFeature_Dx12.h>

#include <mutex>
#include <utility>
#include <vector>

namespace NrNvBridge
{
namespace
{
std::mutex mutex;
NrNv::Pass pass;
bool used = false; // the pass holds something
uint64_t lastFrames = 0;
ULONGLONG lastActive = 0;

NrNv::Ngx NgxFunctions()
{
    NrNv::Ngx ngx;
    ngx.GetCapabilityParameters = NVNGXProxy::D3D12_GetCapabilityParameters();
    ngx.DestroyParameters = NVNGXProxy::D3D12_DestroyParameters();
    ngx.CreateFeature = NVNGXProxy::D3D12_CreateFeature();
    ngx.ReleaseFeature = NVNGXProxy::D3D12_ReleaseFeature();
    ngx.EvaluateFeature = NVNGXProxy::D3D12_EvaluateFeature();
    return ngx;
}

ID3D12Resource* Resource(NVSDK_NGX_Parameter* params, const char* first, const char* second)
{
    for (const char* key : { first, second })
    {
        ID3D12Resource* resource = nullptr;

        if (params->Get(key, &resource) == NVSDK_NGX_Result_Success && resource != nullptr)
            return resource;
    }

    for (const char* key : { first, second })
    {
        void* resource = nullptr;

        if (params->Get(key, &resource) == NVSDK_NGX_Result_Success && resource != nullptr)
            return static_cast<ID3D12Resource*>(resource);
    }

    return nullptr;
}

unsigned int Number(NVSDK_NGX_Parameter* params, const char* key)
{
    unsigned int value = 0;

    if (params->Get(key, &value) != NVSDK_NGX_Result_Success)
    {
        int asInt = 0;

        if (params->Get(key, &asInt) == NVSDK_NGX_Result_Success && asInt > 0)
            value = static_cast<unsigned int>(asInt);
    }

    return value;
}

// The part of a guide texture the game really rendered
NrNv::Region Guide(ID3D12Resource* texture, unsigned int x, unsigned int y, unsigned int width, unsigned int height)
{
    NrNv::Region region;

    if (texture == nullptr)
        return region;

    const D3D12_RESOURCE_DESC desc = texture->GetDesc();
    const auto allocationWidth = static_cast<unsigned int>(desc.Width);
    region.x = x < allocationWidth ? x : 0;
    region.y = y < desc.Height ? y : 0;
    const unsigned int availableWidth = allocationWidth - region.x;
    const unsigned int availableHeight = desc.Height - region.y;
    region.width = width != 0 && width < availableWidth ? width : availableWidth;
    region.height = height != 0 && height < availableHeight ? height : availableHeight;
    return region;
}

NrNv::Settings ReadSettings()
{
    const auto& cfg = *Config::Instance();
    NrNv::Settings settings;
    settings.passes = cfg.NvNrPasses.value_or_default();
    settings.model[0].preset = cfg.NvNrPreset.value_or_default();
    settings.model[0].style = cfg.NvNrStyle.value_or_default();
    settings.model[0].intensity = cfg.NvNrIntensity.value_or_default();
    settings.model[0].structure = cfg.NvNrStructure.value_or_default();
    settings.model[0].tone = cfg.NvNrTone.value_or_default();
    settings.model[0].skin = cfg.NvNrSkin.value_or_default();
    settings.model[0].autoMask = cfg.NvNrAutoMask.value_or_default();
    settings.model[1].preset = cfg.NvNrPass2Preset.value_or_default();
    settings.model[1].style = cfg.NvNrPass2Style.value_or_default();
    settings.model[1].intensity = cfg.NvNrPass2Intensity.value_or_default();
    settings.model[1].structure = cfg.NvNrPass2Structure.value_or_default();
    settings.model[1].tone = cfg.NvNrPass2Tone.value_or_default();
    settings.model[1].skin = cfg.NvNrPass2Skin.value_or_default();
    settings.model[1].autoMask = cfg.NvNrPass2AutoMask.value_or_default();
    settings.model[2].preset = cfg.NvNrPass3Preset.value_or_default();
    settings.model[2].style = cfg.NvNrPass3Style.value_or_default();
    settings.model[2].intensity = cfg.NvNrPass3Intensity.value_or_default();
    settings.model[2].structure = cfg.NvNrPass3Structure.value_or_default();
    settings.model[2].tone = cfg.NvNrPass3Tone.value_or_default();
    settings.model[2].skin = cfg.NvNrPass3Skin.value_or_default();
    settings.model[2].autoMask = cfg.NvNrPass3AutoMask.value_or_default();
    settings.modelScale = cfg.NvNrModelScale.value_or_default();
    settings.transfer = cfg.NvNrTransfer.value_or_default();
    settings.colour = cfg.NvNrColour.value_or_default();
    settings.paperWhite = cfg.NvNrPaperWhite.value_or_default();
    settings.compare = cfg.NvNrCompare.value_or_default();
    // Only on the finished picture: before the upscaler the input jitters from frame to frame
    settings.stabilize = cfg.NvNrStabilize.value_or_default() && !cfg.NvNrBeforeUpscale.value_or_default();
    settings.reuse = cfg.NvNrReuse.value_or_default() && !cfg.NvNrBeforeUpscale.value_or_default();
    settings.skinProtection = cfg.NvNrSkinProtection.value_or_default();
    settings.skinDetail = cfg.NvNrSkinDetail.value_or_default();
    settings.skinColour = cfg.NvNrSkinColour.value_or_default();
    settings.envDetail = cfg.NvNrEnvDetail.value_or_default();
    settings.envColour = cfg.NvNrEnvColour.value_or_default();
    settings.maxRatio = cfg.NvNrMaxRatio.value_or_default();
    settings.haloDark = cfg.NvNrHaloDark.value_or_default();
    settings.haloBright = cfg.NvNrHaloBright.value_or_default();
    settings.haloRadius = cfg.NvNrHaloRadius.value_or_default();
    settings.showSkinMask = cfg.NvNrShowSkinMask.value_or_default();
    return settings;
}
void RenderSize(NVSDK_NGX_Parameter* params, IFeature_Dx12* feature, unsigned int& renderWidth,
                unsigned int& renderHeight)
{
    renderWidth = Number(params, NVSDK_NGX_Parameter_DLSS_Render_Subrect_Dimensions_Width);
    renderHeight = Number(params, NVSDK_NGX_Parameter_DLSS_Render_Subrect_Dimensions_Height);

    if (renderWidth == 0 || renderHeight == 0)
    {
        renderWidth = feature->RenderWidth();
        renderHeight = feature->RenderHeight();
    }
}

// Depth, movement and the state of the game's frame. The picture itself (output, width, height) is the caller's
void FillGuides(NrNv::Frame& frame, NVSDK_NGX_Parameter* params, IFeature_Dx12* feature, unsigned int renderWidth,
                unsigned int renderHeight)
{
    const auto& cfg = *Config::Instance();
    frame.depth = Resource(params, NVSDK_NGX_Parameter_Depth, "DLSSD.Depth");
    frame.motion = Resource(params, NVSDK_NGX_Parameter_MotionVectors, "DLSSD.MotionVectors");

    const bool lowResMotion = feature->LowResMV();
    frame.depthRegion = Guide(frame.depth, Number(params, NVSDK_NGX_Parameter_DLSS_Input_Depth_Subrect_Base_X),
                              Number(params, NVSDK_NGX_Parameter_DLSS_Input_Depth_Subrect_Base_Y), renderWidth,
                              renderHeight);
    frame.motionRegion = Guide(frame.motion, Number(params, NVSDK_NGX_Parameter_DLSS_Input_MV_SubrectBase_X),
                               Number(params, NVSDK_NGX_Parameter_DLSS_Input_MV_SubrectBase_Y),
                               lowResMotion ? renderWidth : feature->DisplayWidth(),
                               lowResMotion ? renderHeight : feature->DisplayHeight());

    if (params->Get(NVSDK_NGX_Parameter_MV_Scale_X, &frame.mvScaleX) != NVSDK_NGX_Result_Success ||
        frame.mvScaleX == 0.0f)
        frame.mvScaleX = 1.0f;

    if (params->Get(NVSDK_NGX_Parameter_MV_Scale_Y, &frame.mvScaleY) != NVSDK_NGX_Result_Success ||
        frame.mvScaleY == 0.0f)
        frame.mvScaleY = 1.0f;

    frame.depthInverted = feature->DepthInverted();
    frame.linearHdr = feature->IsHdr();
    frame.reset = Number(params, NVSDK_NGX_Parameter_Reset) != 0;

    if (cfg.OutputResourceBarrier.has_value())
        frame.outputState = static_cast<D3D12_RESOURCE_STATES>(cfg.OutputResourceBarrier.value());

    if (cfg.DepthResourceBarrier.has_value())
        frame.depthState = static_cast<D3D12_RESOURCE_STATES>(cfg.DepthResourceBarrier.value());

    if (cfg.MVResourceBarrier.has_value())
        frame.motionState = static_cast<D3D12_RESOURCE_STATES>(cfg.MVResourceBarrier.value());
}

void RunPass(ID3D12Device* device, ID3D12GraphicsCommandList* cmd, const NrNv::Frame& frame)
{
    const auto before = pass.GetStatus();
    pass.Run(device, cmd, frame, ReadSettings(), NgxFunctions());
    used = true;

    const auto now = pass.GetStatus();

    if (now.frames != lastFrames)
    {
        lastFrames = now.frames;
        lastActive = GetTickCount64();
    }

    if (now.state != before.state || now.passes != before.passes || now.failedPass != before.failedPass)
        LOG_INFO("NVIDIA NR: state {} (code 0x{:X}), picture {}x{}, model {}x{}, passes {}/{}, failed pass {}",
                 static_cast<int>(now.state), now.code, now.width, now.height, now.modelWidth, now.modelHeight,
                 now.passes, now.wantedPasses, now.failedPass);
}

// The device of the command list, with NGX ready on it
ID3D12Device* Device(ID3D12GraphicsCommandList* cmd)
{
    ID3D12Device* device = nullptr;

    if (FAILED(cmd->GetDevice(IID_PPV_ARGS(&device))) || device == nullptr)
        return nullptr;

    device->Release(); // the game keeps it alive

    if (!NVNGXProxy::IsDx12Inited())
        NVNGXProxy::InitDx12(device);

    return device;
}

ID3D12Resource* copy = nullptr;
std::vector<std::pair<unsigned int, ID3D12Resource*>> oldCopies; // freed once the GPU is done with them

void DropCopy()
{
    if (copy != nullptr)
        oldCopies.push_back({ 0u, copy });

    copy = nullptr;
}

void CollectCopies()
{
    for (size_t i = 0; i < oldCopies.size();)
    {
        if (++oldCopies[i].first > 16)
        {
            oldCopies[i].second->Release();
            oldCopies.erase(oldCopies.begin() + static_cast<std::ptrdiff_t>(i));
        }
        else
            ++i;
    }
}

// A texture like the game's colour that a shader can also write to
bool EnsureCopy(ID3D12Device* device, ID3D12Resource* colour, D3D12_RESOURCE_STATES state)
{
    D3D12_RESOURCE_DESC desc = colour->GetDesc();

    if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.SampleDesc.Count != 1)
        return false;

    const DXGI_FORMAT format = NrNv::TypedFormat(desc.Format);
    D3D12_FEATURE_DATA_FORMAT_SUPPORT support { format, D3D12_FORMAT_SUPPORT1_NONE, D3D12_FORMAT_SUPPORT2_NONE };

    if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))) ||
        !(support.Support1 & D3D12_FORMAT_SUPPORT1_TYPED_UNORDERED_ACCESS_VIEW))
        return false;

    if (copy != nullptr)
    {
        const D3D12_RESOURCE_DESC have = copy->GetDesc();

        if (have.Width == desc.Width && have.Height == desc.Height && have.Format == format)
            return true;

        DropCopy();
    }

    desc.Format = format;
    desc.MipLevels = 1;
    desc.DepthOrArraySize = 1;
    desc.Alignment = 0;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    D3D12_HEAP_PROPERTIES heap {};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    return SUCCEEDED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr,
                                                     IID_PPV_ARGS(&copy)));
}

void Barrier(ID3D12GraphicsCommandList* cmd, ID3D12Resource* resource, D3D12_RESOURCE_STATES from,
             D3D12_RESOURCE_STATES to)
{
    if (from == to)
        return;

    D3D12_RESOURCE_BARRIER barrier {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = 0;
    barrier.Transition.StateBefore = from;
    barrier.Transition.StateAfter = to;
    cmd->ResourceBarrier(1, &barrier);
}

void SetColour(NVSDK_NGX_Parameter* params, ID3D12Resource* colour, bool typed)
{
    if (typed)
        params->Set(NVSDK_NGX_Parameter_Color, colour);
    else
        params->Set(NVSDK_NGX_Parameter_Color, static_cast<void*>(colour));
}

// With NR off: lets go of the model, then forgets the pass
bool Idled()
{
    if (Config::Instance()->NvNrEnabled.value_or_default())
        return false;

    if (used)
    {
        pass.Idle(NgxFunctions());

        // A few more calls free what was retired
        static unsigned int quiet = 0;

        if (++quiet > 32)
        {
            used = false;
            quiet = 0;
        }
    }

    DropCopy();
    return true;
}
} // namespace

bool Supported() { return IdentifyGpu::getPrimaryGpu().vendorId == VendorId::Nvidia; }

Swap BeforeUpscale(ID3D12GraphicsCommandList* cmd, NVSDK_NGX_Parameter* params, IFeature_Dx12* feature)
{
    Swap swap;

    if (cmd == nullptr || params == nullptr || feature == nullptr)
        return swap;

    const auto& cfg = *Config::Instance();
    swap.before = cfg.NvNrBeforeUpscale.value_or_default();
    std::lock_guard lock(mutex);
    CollectCopies();

    if (!swap.before)
    {
        DropCopy();
        return swap;
    }

    if (Idled() || !Supported())
        return swap;

    ID3D12Device* device = Device(cmd);

    if (device == nullptr)
        return swap;

    ID3D12Resource* colour = nullptr;
    swap.typed = params->Get(NVSDK_NGX_Parameter_Color, &colour) == NVSDK_NGX_Result_Success && colour != nullptr;

    if (!swap.typed)
        colour = Resource(params, NVSDK_NGX_Parameter_Color, NVSDK_NGX_Parameter_Color);

    const auto state = cfg.ColorResourceBarrier.has_value()
                           ? static_cast<D3D12_RESOURCE_STATES>(cfg.ColorResourceBarrier.value())
                           : D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    unsigned int renderWidth = 0, renderHeight = 0;
    RenderSize(params, feature, renderWidth, renderHeight);

    NrNv::Frame frame;
    FillGuides(frame, params, feature, renderWidth, renderHeight);
    frame.outputState = state;

    // A colour placed away from the corner of its texture is not handled yet
    const bool usable = colour != nullptr && Number(params, NVSDK_NGX_Parameter_DLSS_Input_Color_Subrect_Base_X) == 0 &&
                        Number(params, NVSDK_NGX_Parameter_DLSS_Input_Color_Subrect_Base_Y) == 0 &&
                        EnsureCopy(device, colour, state);

    if (usable)
    {
        const D3D12_RESOURCE_DESC desc = colour->GetDesc();
        frame.output = copy;
        frame.width = renderWidth != 0 && renderWidth < desc.Width ? renderWidth : static_cast<unsigned int>(desc.Width);
        frame.height = renderHeight != 0 && renderHeight < desc.Height ? renderHeight : desc.Height;

        Barrier(cmd, colour, state, D3D12_RESOURCE_STATE_COPY_SOURCE);
        Barrier(cmd, copy, state, D3D12_RESOURCE_STATE_COPY_DEST);

        D3D12_TEXTURE_COPY_LOCATION to {}, from {};
        to.pResource = copy;
        to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        from.pResource = colour;
        from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        cmd->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);

        Barrier(cmd, colour, D3D12_RESOURCE_STATE_COPY_SOURCE, state);
        Barrier(cmd, copy, D3D12_RESOURCE_STATE_COPY_DEST, state);
    }

    const uint64_t done = pass.GetStatus().frames;
    RunPass(device, cmd, frame);

    // The upscaler only reads our copy when the model really edited it
    if (usable && pass.GetStatus().frames != done)
    {
        SetColour(params, copy, swap.typed);
        swap.game = colour;
    }

    return swap;
}

void Restore(NVSDK_NGX_Parameter* params, const Swap& swap)
{
    if (params != nullptr && swap.game != nullptr)
        SetColour(params, swap.game, swap.typed);
}

void AfterUpscale(ID3D12GraphicsCommandList* cmd, NVSDK_NGX_Parameter* params, IFeature_Dx12* feature)
{
    if (cmd == nullptr || params == nullptr || feature == nullptr)
        return;

    std::lock_guard lock(mutex);

    if (Idled() || !Supported())
        return;

    ID3D12Device* device = Device(cmd);

    if (device == nullptr)
        return;

    NrNv::Frame frame;
    frame.output = Resource(params, NVSDK_NGX_Parameter_Output, NVSDK_NGX_Parameter_Output);
    frame.width = feature->DisplayWidth();
    frame.height = feature->DisplayHeight();

    if (frame.output != nullptr)
    {
        const D3D12_RESOURCE_DESC desc = frame.output->GetDesc();

        if (frame.width == 0 || frame.width > desc.Width)
            frame.width = static_cast<unsigned int>(desc.Width);

        if (frame.height == 0 || frame.height > desc.Height)
            frame.height = desc.Height;
    }

    // A picture placed away from the corner of its texture is not handled yet
    if (Number(params, NVSDK_NGX_Parameter_DLSS_Output_Subrect_Base_X) != 0 ||
        Number(params, NVSDK_NGX_Parameter_DLSS_Output_Subrect_Base_Y) != 0)
        frame.output = nullptr;

    unsigned int renderWidth = 0, renderHeight = 0;
    RenderSize(params, feature, renderWidth, renderHeight);
    FillGuides(frame, params, feature, renderWidth, renderHeight);
    RunPass(device, cmd, frame);
}

void Shutdown()
{
    if (State::Instance().isShuttingDown)
        return;

    std::lock_guard lock(mutex);
    DropCopy();

    for (auto& old : oldCopies)
        old.second->Release();

    oldCopies.clear();

    if (used)
    {
        pass.Shutdown(NgxFunctions());
        used = false;
    }
}

NrNv::Status GetStatus()
{
    std::lock_guard lock(mutex);
    return pass.GetStatus();
}

bool RecentlyActive()
{
    std::lock_guard lock(mutex);
    return lastActive != 0 && GetTickCount64() - lastActive < 1000;
}
} // namespace NrNvBridge
