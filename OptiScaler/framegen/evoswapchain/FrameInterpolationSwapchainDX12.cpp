// This file is part of the FidelityFX SDK.
//
// Copyright (C) 2026 Advanced Micro Devices, Inc.
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files(the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and /or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions :
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.

// EVOLUTION-593: copy of AMD's file (see the notice above), changed to present up to three generated frames per real one
#include "EvoNames.h"
#include <tuple>
#include <initguid.h>
#include "FrameInterpolationSwapchainDX12.h"

#include "FrameInterpolationSwapchainDX12_UiComposition.h"
#include "FrameInterpolationSwapchainDX12_DebugPacing.h"
#include "antilag2/ffx_antilag2_dx12.h"


#include "EvoSwapchain.h"
#include <atomic>
#include <algorithm>
#include <timeapi.h>
#include <dwmapi.h>
#include <misc/renegado/PausasPaso.h>
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "dwmapi.lib")

// {a6da8964-3545-426e-96f7-dcfa4462fc2c}
DEFINE_GUID(IID_AMDFFXABIVersion, 0xa6da8964, 0x3545, 0x426e, 0x96, 0xf7, 0xdc, 0xfa, 0x44, 0x62, 0xfc, 0x2c);

static std::atomic<uint32_t> evoCapacity = 1;  // for the next swapchain made
static std::atomic<uint32_t> evoGenerated = 1; // asked for now, up to what the swapchain can do
static std::atomic<uint32_t> evoLast = 0;      // generated for the last real frame

// How evenly the frames come out: the time between each two shown, over the last second or so
static std::atomic<int64_t> evoGaps[256] = {};
static std::atomic<uint32_t> evoGapNext = 0;
static double evoMs()
{
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    return double(now.QuadPart) * 1000.0 / double(frequency.QuadPart);
}
static void evoShown()
{
    static int64_t previous = 0; // the presenter thread only
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (previous != 0)
        evoGaps[evoGapNext++ % 256] = now.QuadPart - previous;
    previous = now.QuadPart;
    if (EvoSwapchain::Shown != nullptr)
        EvoSwapchain::Shown();
}

// The screen's real rate, and how many frames wait for it. The presenter thread, after each present
static void evoLookAtScreen(IDXGISwapChain4* swapChain, bool vsync, int64_t frequency)
{
    // A line through (time, refreshes) of the last seconds: each reading can be one refresh off, which alone is a 2 % in a second
    static double weight = 0, meanT = 0, meanN = 0, spreadT = 0, spreadTN = 0, lastT = 0;
    static int64_t base = 0;
    static UINT baseCount = 0;
    DXGI_FRAME_STATISTICS now {};
    UINT last = 0;
    if (!vsync || FAILED(swapChain->GetFrameStatistics(&now)) || FAILED(swapChain->GetLastPresentCount(&last)) || now.SyncQPCTime.QuadPart == 0)
    {
        weight = 0;
        EvoSwapchain::Queued = 0;
        EvoSwapchain::ScreenRate = 0;
        return;
    }
    EvoSwapchain::Queued = last - now.PresentCount;
    double t = double(now.SyncQPCTime.QuadPart - base) / double(frequency), n = double(int32_t(now.SyncRefreshCount - baseCount));
    const bool jumped = weight > 60 && std::abs(n - meanN - spreadTN / spreadT * (t - meanT)) > 3;
    if (weight == 0 || t < lastT || t > lastT + 0.5 || jumped)
    {
        base = now.SyncQPCTime.QuadPart, baseCount = now.SyncRefreshCount;
        weight = 1, meanT = meanN = spreadT = spreadTN = lastT = 0;
        EvoSwapchain::ScreenRate = 0;
        return;
    }
    if (t == lastT)
        return;
    lastT = t;
    weight = weight * 0.998 + 1;
    const double offT = t - meanT;
    meanT += offT / weight;
    meanN += (n - meanN) / weight;
    spreadT = spreadT * 0.998 + offT * (t - meanT);
    spreadTN = spreadTN * 0.998 + offT * (n - meanN);
    if (weight > 90)
        EvoSwapchain::ScreenRate = spreadTN / spreadT;
}

static FfxABIVersion gDefaultABIStatus = FfxABIVersion::FFX_ABI_INVALID;

// This type *is* ABI stable and you are allowed to modify the internal structures without worrying that they will be exposed to callers.
class FrameInterpolationSwapChainDX12Stable : public TFrameInterpolationSwapChainDX12<IFrameInterpolationSwapChainDX12, FrameinterpolationPresentInfoExt, FfxFrameGenerationConfig, ffxCallbackDescFrameGenerationPresent, FFX_FRAME_INTERPOLATION_SWAP_CHAIN_MAX_BUFFER_COUNT_SDK2>
{
public:
    FrameInterpolationSwapChainDX12Stable() {}
    virtual ~FrameInterpolationSwapChainDX12Stable() {}

    // IUnknown
    virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject);

    // New functions overrides go here - note that all functions called from the frame-generation or other modules needs to be a pure-virtuall declared in a parent interface.

private:
    // New members can go here.
};

template<typename ConfigType>
void InitConfigType(ConfigType& config)
{
    config = {};
}

template<>
void InitConfigType<FfxFrameGenerationConfig>(FfxFrameGenerationConfig& config)
{
    config = {};
    config.header.pNext = nullptr;
    config.header.type = FFX_API_FRAME_GENERATION_CONFIG;
}

template<>
void InitConfigType<ffxCallbackDescFrameGenerationPresent>(ffxCallbackDescFrameGenerationPresent& config)
{
    config = {};
    config.header.pNext = nullptr;
    config.header.type = FFX_API_CALLBACK_DESC_TYPE_FRAMEGENERATION_PRESENT;
}

template<typename PresentCallbackType>
void InitPresentCallback(PresentCallbackType& desc, ffxCallbackDescFrameGenerationPresentPremulAlpha&, FfxDevice device, FfxCommandList cmdList, bool isInterpolated, FfxApiResource swapChainBuffer, FfxApiResource backBuffer, FfxApiResource currentUI, bool usePremulAlpha, uint64_t frameID)
{
    InitConfigType(desc);
    desc.commandList = cmdList;
    desc.device = device;
    desc.isInterpolatedFrame = isInterpolated;
    desc.outputSwapChainBuffer = swapChainBuffer;
    desc.currentBackBuffer = backBuffer;
    desc.currentUI = currentUI;
    desc.usePremulAlpha = usePremulAlpha;
    desc.frameID = frameID;
}

template<>
void InitPresentCallback<ffxCallbackDescFrameGenerationPresent>(ffxCallbackDescFrameGenerationPresent& desc, ffxCallbackDescFrameGenerationPresentPremulAlpha& extra, FfxDevice device, FfxCommandList cmdList, bool isInterpolated, FfxApiResource swapChainBuffer, FfxApiResource backBuffer, FfxApiResource currentUI, bool usePremulAlpha, uint64_t frameID)
{
    InitConfigType(desc);
    desc.commandList = cmdList;
    desc.device = device;
    desc.isGeneratedFrame = isInterpolated;
    desc.outputSwapChainBuffer = swapChainBuffer;
    desc.currentBackBuffer = backBuffer;
    desc.currentUI = currentUI;
    desc.frameID = frameID;

    extra.usePremulAlpha = usePremulAlpha;
    extra.header.pNext = nullptr;
    extra.header.type = FFX_API_CALLBACK_DESC_TYPE_FRAMEGENERATION_PRESENT_PREMUL_ALPHA;

    desc.header.pNext = &extra.header;
}

void ffxSetDefaultSwapchainABIDX12(FfxABIVersion status)
{
    if (status != FfxABIVersion::FFX_ABI_INVALID)
    {
        gDefaultABIStatus = status;
    }
}

FfxABIVersion ffxGetSwapchainABIDX12(FfxSwapchain gameSwapChain)
{
    FfxABIVersion version = FfxABIVersion::FFX_ABI_INVALID;
    IDXGISwapChain4* swapChain = ffxGetDX12SwapchainPtr(gameSwapChain);

    if (swapChain)
    {
        IFrameInterpolationSwapChainDX12* iFrameInterpolationSwapchain = nullptr;
        FrameInterpolationSwapChainDX12* frameInterpolationSwapchain = nullptr;
        if (SUCCEEDED(swapChain->QueryInterface(IID_PPV_ARGS(&iFrameInterpolationSwapchain))))
        {
            UINT sizeVersion = sizeof(version);
            if (swapChain->GetPrivateData(IID_AMDFFXABIVersion, &sizeVersion, &version) != S_OK)
            {
                if (gDefaultABIStatus != FfxABIVersion::FFX_ABI_INVALID)
                {
                    swapChain->SetPrivateData(IID_AMDFFXABIVersion, sizeof(gDefaultABIStatus), &gDefaultABIStatus);
                    version = gDefaultABIStatus;
                }
            }
            SafeRelease(iFrameInterpolationSwapchain);
        }
        else if (SUCCEEDED(swapChain->QueryInterface(IID_PPV_ARGS(&frameInterpolationSwapchain))))
        {
            UINT sizeVersion = sizeof(version);
            if (swapChain->GetPrivateData(IID_AMDFFXABIVersion, &sizeVersion, &version) != S_OK)
            {
                if (gDefaultABIStatus != FfxABIVersion::FFX_ABI_INVALID)
                {
                    swapChain->SetPrivateData(IID_AMDFFXABIVersion, sizeof(gDefaultABIStatus), &gDefaultABIStatus);
                    version = gDefaultABIStatus;
                }
            }
            SafeRelease(frameInterpolationSwapchain);
        }
    }

    return version;
}

struct FfxSwapChainABICaller
{
    template<typename T>
    static void Call(T* swapChain, FfxApiResource uiResource, uint32_t flags)
    {
        swapChain->registerUiResource(uiResource, flags);
    }

    template<typename T>
    static void Call(T* swapChain, FfxFrameGenerationConfig const* config)
    {
        swapChain->setFrameGenerationConfig(config);
    }

    template<typename T>
    static void Call(T* swapChain, FfxWaitCallbackFunc waitCallbackFunc)
    {
        swapChain->setWaitCallback(waitCallbackFunc);
    }

    template<typename T>
    static void Call(T* swapChain, const FfxApiSwapchainFramePacingTuning* framePacingTuning)
    {
        swapChain->setFramePacingTuning(framePacingTuning);
    }

    template<typename T>
    static void Call(T* swapChain, FfxApiEffectMemoryUsage* vramUsage)
    {
        swapChain->GetGpuMemoryUsage(vramUsage);
    }

    template<typename T>
    static FfxApiResource Call(T* swapChain, int index)
    {
        return swapChain->interpolationOutput(index);
    }

    enum FfxGetInterpolationCommandList
    {
        FFX_GET_INTERPOLATION_COMMAND_LIST
    };

    template<typename T>
    static ID3D12GraphicsCommandList* Call(T* swapChain, FfxGetInterpolationCommandList)
    {
        return swapChain->getInterpolationCommandList();
    }

    enum FfxWaitForPresent
    {
        FFX_WAIT_FOR_PRESENT
    };

    template<typename T>
    static bool Call(T* swapChain, FfxWaitForPresent)
    {
        return swapChain->waitForPresents();
    }
};

template<typename... Args>
FfxErrorCode FfxAbiFrameGenSwapChainCall(IDXGISwapChain4* swapChain, Args... args)
{
    FfxErrorCode errorCode = FFX_ERROR_INVALID_ARGUMENT;

    IFrameInterpolationSwapChainDX12* iFrameInterpolationSwapchain = nullptr;
    FrameInterpolationSwapChainDX12* frameInterpolationSwapchain = nullptr;
    if (SUCCEEDED(swapChain->QueryInterface(IID_PPV_ARGS(&iFrameInterpolationSwapchain))))
    {
        FfxSwapChainABICaller::Call(iFrameInterpolationSwapchain, args...);
        errorCode = FFX_OK;

        SafeRelease(iFrameInterpolationSwapchain);
    }
    else if (SUCCEEDED(swapChain->QueryInterface(IID_PPV_ARGS(&frameInterpolationSwapchain))))
    {
        FfxABIVersion version = FfxABIVersion::FFX_ABI_INVALID;
        UINT sizeVersion = sizeof(version);
        if (swapChain->GetPrivateData(IID_AMDFFXABIVersion, &sizeVersion, &version) == S_OK)
        {
            switch (version)
            {
            case FfxABIVersion::FFX_ABI_1_1_4:
            {
                FfxSwapChainABICaller::Call(((FrameInterpolationSwapChainDX12SDK1*)frameInterpolationSwapchain), args...);
                errorCode = FFX_OK;
                break;
            }
            case FfxABIVersion::FFX_ABI_1_1_5:
            {
                FfxSwapChainABICaller::Call(((FrameInterpolationSwapChainDX12SDK115*)frameInterpolationSwapchain), args...);
                errorCode = FFX_OK;
                break;
            }
            case FfxABIVersion::FFX_ABI_2_0_0:
            {
                FfxSwapChainABICaller::Call(((FrameInterpolationSwapChainDX12SDK2*)frameInterpolationSwapchain), args...);
                errorCode = FFX_OK;
                break;
            }
            default:
            {
                FFX_PRINT_MESSAGE(FFX_API_MESSAGE_TYPE_ERROR, TEXT("Invalid ABI set, cannot call functions on the swapchain."));
                errorCode = FFX_ERROR_INVALID_VERSION;
                break;
            }
            }
        }
        else
        {
            FFX_PRINT_MESSAGE(FFX_API_MESSAGE_TYPE_ERROR, TEXT("No ABI set, cannot call functions on the swapchain."));
            errorCode = FFX_ERROR_INVALID_VERSION;
        }

        SafeRelease(frameInterpolationSwapchain);
    }

    return errorCode;
}

template<typename ReturnType, typename... Args>
FfxErrorCode FfxAbiFrameGenSwapChainCall(ReturnType& result, IDXGISwapChain4* swapChain, Args... args)
{
    FfxErrorCode errorCode = FFX_ERROR_INVALID_ARGUMENT;

    IFrameInterpolationSwapChainDX12* iFrameInterpolationSwapchain = nullptr;
    FrameInterpolationSwapChainDX12* frameInterpolationSwapchain = nullptr;
    if (SUCCEEDED(swapChain->QueryInterface(IID_PPV_ARGS(&iFrameInterpolationSwapchain))))
    {
        result = FfxSwapChainABICaller::Call(iFrameInterpolationSwapchain, args...);
        errorCode = FFX_OK;

        SafeRelease(iFrameInterpolationSwapchain);
    }
    else if (SUCCEEDED(swapChain->QueryInterface(IID_PPV_ARGS(&frameInterpolationSwapchain))))
    {
        FfxABIVersion version = FfxABIVersion::FFX_ABI_INVALID;
        UINT sizeVersion = sizeof(version);
        if (swapChain->GetPrivateData(IID_AMDFFXABIVersion, &sizeVersion, &version) == S_OK)
        {
            switch (version)
            {
            case FfxABIVersion::FFX_ABI_1_1_4:
            {
                result = FfxSwapChainABICaller::Call(((FrameInterpolationSwapChainDX12SDK1*)frameInterpolationSwapchain), args...);
                errorCode = FFX_OK;
                break;
            }
            case FfxABIVersion::FFX_ABI_1_1_5:
            {
                result = FfxSwapChainABICaller::Call(((FrameInterpolationSwapChainDX12SDK115*)frameInterpolationSwapchain), args...);
                errorCode = FFX_OK;
                break;
            }
            case FfxABIVersion::FFX_ABI_2_0_0:
            {
                result = FfxSwapChainABICaller::Call(((FrameInterpolationSwapChainDX12SDK2*)frameInterpolationSwapchain), args...);
                errorCode = FFX_OK;
                break;
            }
            default:
            {
                FFX_PRINT_MESSAGE(FFX_API_MESSAGE_TYPE_ERROR, TEXT("Invalid ABI set, cannot call functions on the swapchain."));
                errorCode = FFX_ERROR_INVALID_VERSION;
                break;
            }
            }
        }
        else
        {
            FFX_PRINT_MESSAGE(FFX_API_MESSAGE_TYPE_ERROR, TEXT("No ABI set, cannot call functions on the swapchain."));
            errorCode = FFX_ERROR_INVALID_VERSION;
        }

        SafeRelease(frameInterpolationSwapchain);
    }
    return errorCode;
}

template<typename PresentCallbackType>
ffxReturnCode_t ffxFrameInterpolationUiCompositionWrapper(PresentCallbackType* params, void* unusedUserCtx)
{
    // This always calls the *current* version of the code so must use the *current* type
    ffxCallbackDescFrameGenerationPresent            desc;
    ffxCallbackDescFrameGenerationPresentPremulAlpha premulAlpha;
    InitPresentCallback(desc, premulAlpha, params->device, params->commandList, params->isInterpolatedFrame, params->outputSwapChainBuffer, params->currentBackBuffer, params->currentUI, params->usePremulAlpha, params->frameID);

    return ffxFrameInterpolationUiComposition(&desc, unusedUserCtx);
}

template<>
ffxReturnCode_t ffxFrameInterpolationUiCompositionWrapper<ffxCallbackDescFrameGenerationPresent>(ffxCallbackDescFrameGenerationPresent* params, void* unusedUserCtx)
{
    return ffxFrameInterpolationUiComposition(params, unusedUserCtx);
}

FfxResourceSDK1 ffxGetNamedResourceDX12(const ID3D12Resource* dx12Resource,
    FfxApiResourceDescription ffxResDescription,
    const wchar_t* ffxResName,
    uint32_t state /*=FFX_API_RESOURCE_STATE_COMPUTE_READ*/)
{
    FfxResourceSDK1 resource = {};
    resource.resource    = reinterpret_cast<void*>(const_cast<ID3D12Resource*>(dx12Resource));
    resource.state = state;
    resource.description = ffxResDescription;

    (void)ffxResName;

    return resource;
}

FfxErrorCode ffxRegisterFrameinterpolationUiResourceDX12(FfxSwapchain gameSwapChain, FfxApiResource uiResource, uint32_t flags)
{
    IDXGISwapChain4* swapChain = ffxGetDX12SwapchainPtr(gameSwapChain);
    return FfxAbiFrameGenSwapChainCall(swapChain, uiResource, flags);
}

FFX_API FfxErrorCode ffxSetFrameGenerationConfigToSwapchainDX12(FfxFrameGenerationConfig const* config)
{
    FfxErrorCode result = FFX_ERROR_INVALID_ARGUMENT;

    if (config->swapChain)
    {
        IDXGISwapChain4* swapChain = ffxGetDX12SwapchainPtr(config->swapChain);
        result = FfxAbiFrameGenSwapChainCall(swapChain, config);
    }

    return result;
}

FfxErrorCode ffxConfigureFrameInterpolationSwapchainDX12(FfxSwapchain gameSwapChain, FfxFrameInterpolationSwapchainConfigureKey key, void* valuePtr)
{
    FfxErrorCode errorCode = FFX_ERROR_INVALID_ARGUMENT;
    IDXGISwapChain4* swapChain = ffxGetDX12SwapchainPtr(gameSwapChain);
    switch (key)
    {
        case FFX_FI_SWAPCHAIN_CONFIGURE_KEY_WAITCALLBACK:
        {
            errorCode = FfxAbiFrameGenSwapChainCall(swapChain, static_cast<FfxWaitCallbackFunc>(valuePtr));
            break;
        }
        case FFX_FI_SWAPCHAIN_CONFIGURE_KEY_FRAMEPACINGTUNING:
        {
            if (valuePtr != nullptr)
            {
                errorCode = FfxAbiFrameGenSwapChainCall(swapChain, static_cast<FfxApiSwapchainFramePacingTuning*>(valuePtr));
            }
            break;
        }
    }

    return errorCode;
}

FfxApiResource ffxGetFrameinterpolationTextureDX12(FfxSwapchain gameSwapChain)
{
    FfxApiResource                      res = { nullptr };
    IDXGISwapChain4* swapChain = ffxGetDX12SwapchainPtr(gameSwapChain);
    FfxErrorCode errorCode = FfxAbiFrameGenSwapChainCall(res, swapChain, 0);
    if (errorCode != FFX_OK)
    {
        res = { nullptr };
    }
    return res;
}

FfxErrorCode ffxGetFrameinterpolationCommandlistDX12(FfxSwapchain gameSwapChain, FfxCommandList& gameCommandlist)
{
    // 1) query FrameInterpolationSwapChainDX12 from gameSwapChain
    // 2) call  TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::getInterpolationCommandList()
    IDXGISwapChain4* swapChain = ffxGetDX12SwapchainPtr(gameSwapChain);
    return FfxAbiFrameGenSwapChainCall(gameCommandlist, swapChain, FfxSwapChainABICaller::FFX_GET_INTERPOLATION_COMMAND_LIST);
}

FfxErrorCode ffxFrameInterpolationSwapchainGetGpuMemoryUsageDX12(FfxSwapchain gameSwapChain, FfxApiEffectMemoryUsage* vramUsage)
{
    IDXGISwapChain4* swapChain = ffxGetDX12SwapchainPtr(gameSwapChain);
    return FfxAbiFrameGenSwapChainCall(swapChain, vramUsage);
}

FfxErrorCode ffxReplaceSwapchainForFrameinterpolationDX12(FfxCommandQueue gameQueue, FfxSwapchain& gameSwapChain)
{
    FfxErrorCode     status            = FFX_ERROR_INVALID_ARGUMENT;
    IDXGISwapChain4* dxgiGameSwapChain = reinterpret_cast<IDXGISwapChain4*>(gameSwapChain);
    FFX_ASSERT(dxgiGameSwapChain);

    ID3D12CommandQueue* queue = reinterpret_cast<ID3D12CommandQueue*>(gameQueue);
    FFX_ASSERT(queue);

    // we just need the desc, release the real swapchain as we'll replace that with one doing frameinterpolation
    HWND                            hWnd;
    DXGI_SWAP_CHAIN_DESC1           desc1;
    DXGI_SWAP_CHAIN_FULLSCREEN_DESC fullscreenDesc;
    if (SUCCEEDED(dxgiGameSwapChain->GetDesc1(&desc1)) &&
        SUCCEEDED(dxgiGameSwapChain->GetFullscreenDesc(&fullscreenDesc)) &&
        SUCCEEDED(dxgiGameSwapChain->GetHwnd(&hWnd))
        )
    {
        FFX_ASSERT_MESSAGE(fullscreenDesc.Windowed == TRUE, "Illegal to release a fullscreen swap chain.");

        IDXGIFactory* dxgiFactory = getDXGIFactoryFromSwapChain(dxgiGameSwapChain);
        SafeRelease(dxgiGameSwapChain);

        FfxSwapchain proxySwapChain;
        status = ffxCreateFrameinterpolationSwapchainForHwndDX12(hWnd, &desc1, &fullscreenDesc, queue, dxgiFactory, proxySwapChain);
        if (status == FFX_OK)
        {
            gameSwapChain = proxySwapChain;
        }

        SafeRelease(dxgiFactory);
    }

    return status;
}

FfxErrorCode ffxCreateFrameinterpolationSwapchainDX12(const DXGI_SWAP_CHAIN_DESC*   desc,
                                                      ID3D12CommandQueue*           queue,
                                                      IDXGIFactory*                 dxgiFactory,
                                                      FfxSwapchain&                 outGameSwapChain)
{
    FFX_ASSERT(desc);
    FFX_ASSERT(queue);
    FFX_ASSERT(dxgiFactory);

    DXGI_SWAP_CHAIN_DESC1 desc1{};
    desc1.Width         = desc->BufferDesc.Width;
    desc1.Height        = desc->BufferDesc.Height;
    desc1.Format        = desc->BufferDesc.Format;
    desc1.SampleDesc    = desc->SampleDesc;
    desc1.BufferUsage   = desc->BufferUsage;
    desc1.BufferCount   = desc->BufferCount;
    desc1.SwapEffect    = desc->SwapEffect;
    desc1.Flags         = desc->Flags;

    // for clarity, params not part of DXGI_SWAP_CHAIN_DESC
    // implicit behavior of DXGI when you call the IDXGIFactory::CreateSwapChain
    desc1.Scaling       = DXGI_SCALING_STRETCH;
    desc1.AlphaMode     = DXGI_ALPHA_MODE_UNSPECIFIED;
    desc1.Stereo        = FALSE;

    DXGI_SWAP_CHAIN_FULLSCREEN_DESC fullscreenDesc{};
    fullscreenDesc.Scaling          = desc->BufferDesc.Scaling;
    fullscreenDesc.RefreshRate      = desc->BufferDesc.RefreshRate;
    fullscreenDesc.ScanlineOrdering = desc->BufferDesc.ScanlineOrdering;
    fullscreenDesc.Windowed         = desc->Windowed;

    return ffxCreateFrameinterpolationSwapchainForHwndDX12(desc->OutputWindow, &desc1, &fullscreenDesc, queue, dxgiFactory, outGameSwapChain);
}

FfxErrorCode ffxCreateFrameinterpolationSwapchainForHwndDX12(HWND                                   hWnd,
                                                             const DXGI_SWAP_CHAIN_DESC1*           desc1,
                                                             const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreenDesc,
                                                             ID3D12CommandQueue*                    queue,
                                                             IDXGIFactory*                          dxgiFactory,
                                                             FfxSwapchain&                          outGameSwapChain)
{
    // don't assert fullscreenDesc, nullptr valid
    FFX_ASSERT(hWnd != 0);
    FFX_ASSERT(desc1);
    FFX_ASSERT(queue);
    FFX_ASSERT(dxgiFactory);

    FfxErrorCode err = FFX_ERROR_INVALID_ARGUMENT;

    IDXGIFactory2* dxgiFactory2 = nullptr;
    if (SUCCEEDED(dxgiFactory->QueryInterface(IID_PPV_ARGS(&dxgiFactory2))))
    {
        // Create proxy swapchain
        FrameInterpolationSwapChainDX12Stable* fiSwapchain = new FrameInterpolationSwapChainDX12Stable();
        if (fiSwapchain)
        {
            HRESULT hr = fiSwapchain->init(hWnd, desc1, fullscreenDesc, queue, dxgiFactory2);
            if (SUCCEEDED(hr))
            {
                FfxABIVersion abiVersion = FFX_ABI_VALID;
                fiSwapchain->SetPrivateData(IID_AMDFFXABIVersion, sizeof(abiVersion), &abiVersion);

                outGameSwapChain = ffxGetSwapchainDX12(fiSwapchain);

                err = FFX_OK;
            }
            else
            {
                delete fiSwapchain;
                if (hr == E_ACCESSDENIED)
                    err = FFX_ERROR_ACCESS_DENIED;
                else
                    err = FFX_ERROR_INVALID_ARGUMENT;
            }
        }
        else
        {
            err = FFX_ERROR_OUT_OF_MEMORY;
        }

        SafeRelease(dxgiFactory2);
    }

    return err;
}

FfxErrorCode ffxWaitForPresents(FfxSwapchain gameSwapChain)
{
    FfxErrorCode errorCode = FFX_ERROR_INVALID_ARGUMENT;
    IDXGISwapChain4* swapChain = ffxGetDX12SwapchainPtr(gameSwapChain);
    FfxErrorCode result = FfxAbiFrameGenSwapChainCall(errorCode, swapChain, FfxSwapChainABICaller::FFX_WAIT_FOR_PRESENT);
    if (result != FFX_OK)
    {
        errorCode = result;
    }
    return errorCode;
}

void setSwapChainBufferResourceInfo(IDXGISwapChain4* swapChain, bool isInterpolated)
{
    uint32_t        currBackbufferIndex = swapChain->GetCurrentBackBufferIndex();
    ID3D12Resource* swapchainBackbuffer = nullptr;

    if (SUCCEEDED(swapChain->GetBuffer(currBackbufferIndex, IID_PPV_ARGS(&swapchainBackbuffer))))
    {
        FfxFrameInterpolationSwapChainResourceInfo info{};
        info.version = FFX_SDK_MAKE_VERSION(FFX_FRAME_INTERPOLATION_SWAP_CHAIN_VERSION_MAJOR,
                                            FFX_FRAME_INTERPOLATION_SWAP_CHAIN_VERSION_MINOR,
                                            FFX_FRAME_INTERPOLATION_SWAP_CHAIN_VERSION_PATCH);
        info.isInterpolated = isInterpolated;
        HRESULT hr = swapchainBackbuffer->SetPrivateData(IID_IFfxFrameInterpolationSwapChainResourceInfo, sizeof(info), &info);
        FFX_ASSERT(SUCCEEDED(hr));

        /*
        usage example:

        FfxFrameInterpolationSwapChainResourceInfo info{};
        UINT size = sizeof(info);
        if (SUCCEEDED(swapchainBackbuffer->GetPrivateData(IID_IFfxFrameInterpolationSwapChainResourceInfo, &size, &info))) {

        } else {
            // buffer was not presented using proxy swapchain
        }
        */

        SafeRelease(swapchainBackbuffer);
    }
}

template<typename PresentType, typename PacingData, typename PresentCallbackType>
HRESULT compositeSwapChainFrame(PresentType* presenter, PacingData* pacingEntry, uint32_t frameID)
{

    const typename PacingData::FrameInfo& frameInfo = pacingEntry->frames[frameID];

    {
        if(frameID != FrameType::Real)
            presenter->presentQueue->Wait(presenter->interpolationFence, frameInfo.interpolationCompletedFenceValue);

        auto gpuCommands = presenter->commandPool.get(presenter->presentQueue, L"compositeSwapChainFrame");
        FfxCommandList cmdList = ffxGetCommandListDX12(gpuCommands->reset());

        uint32_t        currBackbufferIndex = presenter->swapChain->GetCurrentBackBufferIndex();
        ID3D12Resource* swapchainBackbuffer = nullptr;
        presenter->swapChain->GetBuffer(currBackbufferIndex, IID_PPV_ARGS(&swapchainBackbuffer));

        if (pacingEntry->drawDebugPacingLines)
        {
            // This always calls the *current* version of the code so must use the *current* type
            ffxCallbackDescFrameGenerationPresent desc;
            ffxCallbackDescFrameGenerationPresentPremulAlpha premulAlpha;
            InitPresentCallback(desc, premulAlpha, presenter->device, cmdList, frameID != FrameType::Real, ffxGetNamedResourceDX12(swapchainBackbuffer, ffxGetResourceDescriptionDX12(swapchainBackbuffer), nullptr, FFX_API_RESOURCE_STATE_PRESENT), frameInfo.resource, pacingEntry->uiSurface, pacingEntry->usePremulAlphaComposite, pacingEntry->currentFrameID);

            ffxFrameInterpolationDebugPacing(&desc);
        }

        FFX_ASSERT(pacingEntry->presentCallback != nullptr);

        PresentCallbackType desc;
        ffxCallbackDescFrameGenerationPresentPremulAlpha premulAlpha;
        InitPresentCallback(desc, premulAlpha, presenter->device, cmdList, frameID != FrameType::Real, ffxGetNamedResourceDX12(swapchainBackbuffer, ffxGetResourceDescriptionDX12(swapchainBackbuffer), nullptr, FFX_API_RESOURCE_STATE_PRESENT), frameInfo.resource, pacingEntry->uiSurface, pacingEntry->usePremulAlphaComposite, pacingEntry->currentFrameID);

        pacingEntry->presentCallback(reinterpret_cast<ffxCallbackDescFrameGenerationPresent*> (&desc), pacingEntry->presentCallbackContext);

        gpuCommands->execute(true);

        SafeRelease(swapchainBackbuffer);

        presenter->presentQueue->Signal(presenter->compositionFenceGPU, frameInfo.presentIndex);
        presenter->compositionFenceCPU->Signal(frameInfo.presentIndex);
    }
    return S_OK;
}

template<typename PresentType, typename PacingData, typename PresentCallbackType>
HRESULT compositeSwapChainFrameCompute(PresentType* presenter, PacingData* pacingEntry, uint32_t frameID)
{
    return S_OK;
}

template<typename PresentType, typename PacingData>
void presentToSwapChain(PresentType* presenter, PacingData* pacingEntry, FrameType frameType)
{
    const typename PacingData::FrameInfo& frameInfo = pacingEntry->frames[frameType];

    const UINT uSyncInterval            = pacingEntry->vsync ? 1 : 0;
    const bool bExclusiveFullscreen     = isExclusiveFullscreen(presenter->swapChain);
    const bool bSetAllowTearingFlag     = pacingEntry->tearingSupported && !bExclusiveFullscreen && (0 == uSyncInterval);
    const UINT uFlags                   = bSetAllowTearingFlag * DXGI_PRESENT_ALLOW_TEARING;

    struct AntiLag2Data
    {
        AMD::AntiLag2DX12::Context* context;
        bool                        enabled;
    } data;

    // {5083ae5b-8070-4fca-8ee5-3582dd367d13}
    static const GUID IID_IFfxAntiLag2Data = {0x5083ae5b, 0x8070, 0x4fca, {0x8e, 0xe5, 0x35, 0x82, 0xdd, 0x36, 0x7d, 0x13}};

    bool isInterpolated = frameType != FrameType::Real;

    UINT size = sizeof(data);
    if (SUCCEEDED(presenter->swapChain->GetPrivateData(IID_IFfxAntiLag2Data, &size, &data)))
    {
        if (data.enabled)
        {
            AMD::AntiLag2DX12::SetFrameGenFrameType(data.context, isInterpolated);
        }
    }

    evoShown();
    presenter->swapChain->Present(uSyncInterval, uFlags);

    // tick frames sent for presentation
    presenter->presentQueue->Signal(presenter->presentFence, frameInfo.presentIndex);
}

template<typename PresentType, typename PacingData, typename PresentCallbackType>
DWORD WINAPI presenterThread(LPVOID param)
{
    PresentType* presenter = static_cast<PresentType*>(param);

    if (presenter)
    {
        UINT64  numFramesSentForPresentation = 0;
        int64_t qpcFrequency                 = 0;

        LARGE_INTEGER freq;
        QueryPerformanceFrequency(&freq);
        qpcFrequency = freq.QuadPart;

        TIMECAPS timerCaps;
        timerCaps.wPeriodMin = UNKNOWN_TIMER_RESOlUTION; //Default to unknown to prevent sleep without guarantees.

        presenter->previousPresentQpc = 0;

        while (!presenter->shutdown)
        {

            WaitForSingleObject(presenter->pacerEvent, INFINITE);

            for (bool more = true; more && !presenter->shutdown;)
            {
                EnterCriticalSection(&presenter->criticalSectionScheduledFrame);

                PacingData entry;
                if (presenter->evoQueued > 0)
                {
                    entry = presenter->evoQueue[0];
                    presenter->evoQueued--;
                    for (uint32_t i = 0; i < presenter->evoQueued; i++)
                        presenter->evoQueue[i] = presenter->evoQueue[i + 1];
                }
                else
                {
                    entry = presenter->scheduledPresents;
                    presenter->scheduledPresents.invalidate();
                }
                more = entry.numFramesToPresent > 0;

                LeaveCriticalSection(&presenter->criticalSectionScheduledFrame);

                if (entry.numFramesToPresent > 0)
                {
                    presenter->presentQueue->Signal(presenter->presentFence, entry.numFramesSentForPresentationBase);
                    presenter->presentQueue->Wait(presenter->interpolationFence, entry.interpolationCompletedFenceValue);

                    for (uint32_t frameType = 0; frameType < FrameType::Count; frameType++)
                    {
                        const typename PacingData::FrameInfo& frameInfo = entry.frames[frameType];
                        if (frameInfo.doPresent)
                        {
                            compositeSwapChainFrame<PresentType, PacingData, PresentCallbackType>(presenter, &entry, frameType);

                            if (frameInfo.presentIndex == entry.replacementBufferFenceSignal)
                            {
                                presenter->presentQueue->Signal(presenter->replacementBufferFence, entry.replacementBufferFenceSignal);
                            }

                            MMRESULT result = timeGetDevCaps(&timerCaps, sizeof(timerCaps));
                            if (result != MMSYSERR_NOERROR || !presenter->allowHybridSpin)
                            {
                                timerCaps.wPeriodMin = UNKNOWN_TIMER_RESOlUTION;
                            }
                            else
                            {
                                timerCaps.wPeriodMin = FFX_MAXIMUM(1, timerCaps.wPeriodMin);
                            }

                            waitForFenceValue(presenter->compositionFenceGPU, frameInfo.presentIndex);
                            uint64_t targetQpc = presenter->previousPresentQpc + frameInfo.presentQpcDelta;
                            if (entry.evoArrival > 0) // EVOLUTION-593: each at its own moment, not so long after the one before
                                targetQpc = uint64_t((frameInfo.evoDue + entry.evoDelay) * double(qpcFrequency));
                            waitForPerformanceCount(targetQpc, qpcFrequency, timerCaps.wPeriodMin, presenter->hybridSpinTime);

                            int64_t currentPresentQPC;
                            QueryPerformanceCounter(reinterpret_cast<LARGE_INTEGER*>(&currentPresentQPC));
                            presenter->previousPresentQpc = currentPresentQPC;

                            presentToSwapChain(presenter, &entry, (FrameType)frameType);
                            if (entry.evoArrival > 0)
                            {
                                const double behind = double(currentPresentQPC - int64_t(targetQpc)) / double(qpcFrequency);
                                EvoSwapchain::Late = EvoSwapchain::Late + 0.25 * (std::clamp(behind, 0.0, 0.1) - EvoSwapchain::Late);
                                evoLookAtScreen(presenter->swapChain, entry.vsync, qpcFrequency);
                            }
                        }
                    }

                    numFramesSentForPresentation = entry.numFramesSentForPresentationBase + entry.numFramesToPresent;

                }
            }
        }

        // ensure present queue has signaled the final value to avoid race condition
        waitForFenceValue(presenter->presentFence, numFramesSentForPresentation);
    }

    return 0;
}

template<typename PresentType, typename PacingData, typename PresentCallbackType>
DWORD WINAPI interpolationThread(LPVOID param)
{
    PresentType* presenter = static_cast<PresentType*>(param);

    if (presenter)
    {
        HANDLE presenterThreadHandle = CreateThread(nullptr, 0, presenterThread<PresentType, PacingData, PresentCallbackType>, param, 0, nullptr);
        FFX_ASSERT(presenterThreadHandle != NULL);

        if (presenterThreadHandle != 0)
        {
            SetThreadPriority(presenterThreadHandle, THREAD_PRIORITY_HIGHEST);
            SetThreadDescription(presenterThreadHandle, L"AMD FSR Presenter Thread");

            SimpleMovingAverage<10, double> frameTime{};

            int64_t previousQpc = 0;
            int64_t previousDelta = 0;
            EvoTargetDelay evoDelay;
            EvoPaceCheck evoPace;
            int64_t qpcFrequency;
            QueryPerformanceFrequency(reinterpret_cast<LARGE_INTEGER*>(&qpcFrequency));

            while (!presenter->shutdown)
            {
                WaitForSingleObject(presenter->presentEvent, INFINITE);

                if (!presenter->shutdown)
                {
                    EnterCriticalSection(&presenter->criticalSectionScheduledFrame);

                    PacingData entry = presenter->scheduledInterpolations;
                    presenter->scheduledInterpolations.invalidate();

                    LeaveCriticalSection(&presenter->criticalSectionScheduledFrame);

                    int64_t preWaitQPC = 0;
                    QueryPerformanceCounter(reinterpret_cast<LARGE_INTEGER*>(&preWaitQPC));
                    int64_t previousPresentQPC = presenter->previousPresentQpc;
                    int64_t targetDelta = (previousPresentQPC + previousDelta) - preWaitQPC;

                    if (previousPresentQPC && (targetDelta * 1000000) / qpcFrequency > 2000)
                    {
                        waitForFenceValue(
                            presenter->interpolationFence,
                            entry.frames[FrameType::Interpolated_1].interpolationCompletedFenceValue,
                            INFINITE,
                            nullptr,
                            presenter->allowWaitForSingleObjectOnFence
                        );
                    }
                    else
                    {
                        waitForFenceValue(
                            presenter->interpolationFence,
                            entry.frames[FrameType::Interpolated_1].interpolationCompletedFenceValue,
                            INFINITE,
                            nullptr,
                            false
                        );
                    }
                    if (entry.evoArrival > 0) // with nothing generated too: the real frame was copied there
                        waitForFenceValue(presenter->interpolationFence, entry.interpolationCompletedFenceValue, INFINITE, nullptr, false);
                    SetEvent(presenter->interpolationEvent);

                    int64_t currentQpc = 0;
                    QueryPerformanceCounter(reinterpret_cast<LARGE_INTEGER*>(&currentQpc));

                    const double deltaQpc = double(currentQpc - previousQpc) * (previousQpc > 0);
                    previousQpc           = currentQpc;

                    const float fTimeoutInSeconds       = 0.1f;
                    double      deltaQpcResetThreashold = double(qpcFrequency * fTimeoutInSeconds);
                    if ((deltaQpc > deltaQpcResetThreashold) || presenter->resetTimer)
                    {
                        frameTime.reset();
                    }
                    else
                    {
                        frameTime.update(deltaQpc);
                        if (entry.evoArrival <= 0 &&
                            evoPace.StartOver(frameTime.getAverage() / double(qpcFrequency), deltaQpc / double(qpcFrequency), entry.evoWork,
                                              double(currentQpc) / double(qpcFrequency) - entry.evoSubmitted, entry.vsync))
                            frameTime.reset();
                    }

                    int64_t qpcSafetyMargin         = int64_t(qpcFrequency * presenter->safetyMarginInSec);
                    // EVOLUTION-593: the time between two real frames shared out evenly among all those to show, not in two halves
                    const double  shown             = double(FFX_MAXIMUM(2u, entry.numFramesToPresent));
                    const int64_t conservativeAvg   = int64_t((frameTime.getAverage() - 2.0 * frameTime.getVariance() * presenter->varianceFactor) / shown);
                    const int64_t deltaToUse        = conservativeAvg > qpcSafetyMargin ? (conservativeAvg - qpcSafetyMargin) : 0;
                    for (auto& frame : entry.frames)
                        frame.presentQpcDelta = deltaToUse;
                    previousDelta                                           = deltaToUse;
                    if (entry.evoArrival > 0)
                        entry.evoDelay = evoDelay.Ready(double(currentQpc) / double(qpcFrequency), entry.evoArrival, entry.evoPeriod, entry.evoFull);

                    EnterCriticalSection(&presenter->criticalSectionScheduledFrame);
                    if (entry.evoArrival > 0 && presenter->evoQueued < _countof(presenter->evoQueue)) // the game waits before a third
                        presenter->evoQueue[presenter->evoQueued++] = entry;
                    else
                        presenter->scheduledPresents = entry;
                    LeaveCriticalSection(&presenter->criticalSectionScheduledFrame);
                    SetEvent(presenter->pacerEvent);
                }
            }

            // signal event to allow thread to finish
            bool signaledPacerEvent = false;
            if (!signaledPacerEvent)
            {
                SetEvent(presenter->pacerEvent);
            }
            WaitForSingleObject(presenterThreadHandle, INFINITE);
            SafeCloseHandle(presenterThreadHandle);
        }
    }

    return 0;
}

DWORD WINAPI waitableSignalThread(LPVOID param)
{
    FrameinterpolationPresentInfoExt* presenter = static_cast<FrameinterpolationPresentInfoExt*>(param);
    presenter->shutdownWaitableSignalThread     = false;

    while (!presenter->shutdownWaitableSignalThread)
    {
        // EVOLUTION-593: in two steps. SignalObjectAndWait does not wait when the semaphore is already full, which it is for good
        // in a game that never waits on it, and this thread then took a whole core at the highest priority
        ReleaseSemaphore(presenter->waitableObjectSemaphoreHandle, 1, NULL);
        if (WaitForSingleObject(presenter->frameDoneEventHandle, INFINITE) == WAIT_FAILED)
            Sleep(1);
    }

    // this code only is reached when swapchain gets destroyed
    // make sure semaphore is not blocking the game
    ReleaseSemaphore(presenter->waitableObjectSemaphoreHandle, FFX_FRAME_INTERPOLATION_SWAP_CHAIN_MAX_BUFFER_COUNT_SDK2, NULL);

    return 0;
}

template<typename PresentType>
HANDLE CreateReplaceableObjectHandle(PresentType* presenter, UINT latency, UINT bufferCount)
{
    return CreateEvent(0, false, TRUE, nullptr);
}

template<>
HANDLE CreateReplaceableObjectHandle<FrameinterpolationPresentInfoExt>(FrameinterpolationPresentInfoExt* presenter, UINT latency, UINT bufferCount)
{
    // Create internal semaphore and worker thread for frame latency waitable object.
    // The semaphore will be duplicated when returned to the application via GetFrameLatencyWaitableObject().
    presenter->frameDoneEventHandle          = CreateEvent(0, false, TRUE, nullptr);
    presenter->waitableObjectSemaphoreHandle = CreateSemaphore(0, latency, bufferCount, nullptr);

    if (presenter->waitableThreadHandle == NULL) {
        presenter->waitableThreadHandle = CreateThread(nullptr, 0, &waitableSignalThread, reinterpret_cast<void*>(presenter), 0, nullptr);

        FFX_ASSERT(presenter->waitableThreadHandle != NULL);
        if (presenter->waitableThreadHandle != 0) {
            SetThreadPriority(presenter->waitableThreadHandle, THREAD_PRIORITY_HIGHEST);
            SetThreadDescription(presenter->waitableThreadHandle, L"AMD FSR WaitableObject tracking Thread");
        }
    }

    return presenter->waitableObjectSemaphoreHandle;
}

template<typename PresentType>
bool ReleaseReplaceableObjectHandle(PresentType*)
{
    // return false to indicate swapchain class should close the handle
    return false;
}

template<>
bool ReleaseReplaceableObjectHandle<FrameinterpolationPresentInfoExt>(FrameinterpolationPresentInfoExt* presenter)
{
    // Shutdown the SDK's internal waitable object infrastructure.
    // Note: The application is responsible for closing its duplicated handle(s) obtained
    // via GetFrameLatencyWaitableObject(). The handle duplication ensures independent
    // lifetime management - the semaphore object persists until both SDK and app close their handles.
    if (presenter->waitableThreadHandle != NULL) {

        // prepare present CPU thread for shutdown
        presenter->shutdownWaitableSignalThread = true;
        // signal event to allow thread to finish
        SetEvent(presenter->frameDoneEventHandle);
        // wait for thread function to finish
        WaitForSingleObject(presenter->waitableThreadHandle, INFINITE);
        // close thread
        SafeCloseHandle(presenter->waitableThreadHandle);
    }

    // close SDK's internal event & semaphore handles
    SafeCloseHandle(presenter->waitableObjectSemaphoreHandle);
    SafeCloseHandle(presenter->frameDoneEventHandle);

    return true;
}

template<typename PresentType>
void UpdateFrameLatencyWaitableObject(PresentType*, INT)
{
}

template<>
void UpdateFrameLatencyWaitableObject<FrameinterpolationPresentInfoExt>(FrameinterpolationPresentInfoExt* presenter, INT delta)
{
    // adjust semaphorecount to reflect new gameMaximumFrameLatency
    if (delta)
    {
        ReleaseSemaphore(presenter->waitableObjectSemaphoreHandle, delta, NULL);
    }

    for (INT i = 0; i < -delta; ++i)
    {
        WaitForSingleObject(presenter->waitableObjectSemaphoreHandle, INFINITE);
    }
}

template<typename PresentType>
void SignalFrameLatencyWaitableObject(PresentType*, ID3D12Fence* fence, UINT64 framesSentForPresentation, HANDLE waitableObjectHandle)
{
    if (waitableObjectHandle)
    {
        FFX_ASSERT(SUCCEEDED(fence->SetEventOnCompletion(framesSentForPresentation, waitableObjectHandle)));
    }
}

template<>
void SignalFrameLatencyWaitableObject<FrameinterpolationPresentInfoExt>(FrameinterpolationPresentInfoExt* presenter, ID3D12Fence* fence, UINT64 framesSentForPresentation, HANDLE)
{
    if (presenter->frameDoneEventHandle) {
        FFX_ASSERT(SUCCEEDED(fence->SetEventOnCompletion(framesSentForPresentation, presenter->frameDoneEventHandle)));
    }
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
bool TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::verifyBackbufferDuplicateResources()
{
    HRESULT hr = S_OK;

    ID3D12Device*   device = nullptr;
    ID3D12Resource* buffer = nullptr;
    if (SUCCEEDED(real()->GetBuffer(0, IID_PPV_ARGS(&buffer))))
    {
        if (SUCCEEDED(buffer->GetDevice(IID_PPV_ARGS(&device))))
        {
            auto bufferDesc = buffer->GetDesc();
            D3D12_CLEAR_VALUE clearValue{ bufferDesc.Format, 0.f, 0.f, 0.f, 1.f };
            D3D12_HEAP_PROPERTIES heapProperties{};
            D3D12_HEAP_FLAGS      heapFlags;
            buffer->GetHeapProperties(&heapProperties, &heapFlags);

            heapFlags &= ~D3D12_HEAP_FLAG_DENY_NON_RT_DS_TEXTURES;
            heapFlags &= ~D3D12_HEAP_FLAG_DENY_RT_DS_TEXTURES;
            heapFlags &= ~D3D12_HEAP_FLAG_DENY_BUFFERS;
            heapFlags &= ~D3D12_HEAP_FLAG_ALLOW_DISPLAY;

            for (size_t i = 0; i < gameBufferCount; i++)
            {
                if (replacementSwapBuffers[i].resource == nullptr)
                {

                    // create game render output resource
                    if (FAILED(device->CreateCommittedResource(&heapProperties,
                                                                heapFlags,
                                                                &bufferDesc,
                                                                D3D12_RESOURCE_STATE_PRESENT,
                                                                &clearValue,
                                                                IID_PPV_ARGS(&replacementSwapBuffers[i].resource))))
                    {
                        hr |= E_FAIL;
                    }
                    else
                    {
                        uint64_t resourceSize = GetResourceGpuMemorySize(replacementSwapBuffers[i].resource);
                        totalUsageInBytes += resourceSize;
                        replacementSwapBuffers[i].resource->SetName(L"AMD FSR Replacement BackBuffer");
                    }
                }
            }

            for (size_t i = 0; i < _countof(interpolationOutputs); i++)
            {
                if (i % EVO_MAX_GENERATED >= generatedCapacity)
                    continue;

                // create interpolation output resource
                bufferDesc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                if (interpolationOutputs[i].resource == nullptr)
                {
                    if (FAILED(device->CreateCommittedResource(
                            &heapProperties, heapFlags, &bufferDesc, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, &clearValue, IID_PPV_ARGS(&interpolationOutputs[i].resource))))
                    {
                        hr |= E_FAIL;
                    }
                    else
                    {
                        uint64_t resourceSize = GetResourceGpuMemorySize(interpolationOutputs[i].resource);
                        totalUsageInBytes += resourceSize;
                        interpolationOutputs[i].resource->SetName(L"AMD FSR Interpolation Output");
                    }
                }
            }

            for (size_t i = 0; i < _countof(realCopies) && generatedCapacity > 1; i++)
            {
                if (realCopies[i].resource != nullptr)
                    continue;
                bufferDesc.Flags &= ~D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                if (FAILED(device->CreateCommittedResource(
                        &heapProperties, heapFlags, &bufferDesc, D3D12_RESOURCE_STATE_COMMON, &clearValue, IID_PPV_ARGS(&realCopies[i].resource))))
                {
                    hr |= E_FAIL;
                }
                else
                {
                    totalUsageInBytes += GetResourceGpuMemorySize(realCopies[i].resource);
                    realCopies[i].resource->SetName(L"EVOLUTION-593 Real Frame Copy");
                }
            }

            SafeRelease(device);
        }

        SafeRelease(realBackBuffer0);
        realBackBuffer0 = buffer;
    }

    return SUCCEEDED(hr);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::init(HWND                                  hWnd,
                                              const DXGI_SWAP_CHAIN_DESC1*          desc,
                                              const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreenDesc,
                                              ID3D12CommandQueue* queue,
                                              IDXGIFactory2* dxgiFactory)
{
    FFX_ASSERT(desc);
    FFX_ASSERT(queue);
    FFX_ASSERT(dxgiFactory);

    // store values we modify, to return when application asks for info
    generatedCapacity  = std::clamp<uint32_t>(evoCapacity, 1, EVO_MAX_GENERATED);
    gameBufferCount    = desc->BufferCount;
    gameFlags          = desc->Flags;
    gameSwapEffect     = desc->SwapEffect;

    // set default ui composition / frame interpolation present function
    // This has to be handdled differently if compiling with a compatibility type to ensure proper offsets are provided.
    presentCallback = ffxFrameInterpolationUiCompositionWrapper;

    HRESULT hr = E_FAIL;

    if (SUCCEEDED(queue->GetDevice(IID_PPV_ARGS(&presentInfo.device))))
    {
        presentInfo.gameQueue       = queue;

        InitializeCriticalSection(&criticalSection);
        InitializeCriticalSection(&criticalSectionUpdateConfig);
        InitializeCriticalSection(&presentInfo.criticalSectionScheduledFrame);
        presentInfo.presentEvent       = CreateEvent(NULL, FALSE, FALSE, nullptr);
        presentInfo.interpolationEvent = CreateEvent(NULL, FALSE, TRUE, nullptr);
        presentInfo.pacerEvent         = CreateEvent(NULL, FALSE, FALSE, nullptr);
        tearingSupported               = isTearingSupported(dxgiFactory);

        // Create presentation queue
        D3D12_COMMAND_QUEUE_DESC presentQueueDesc = queue->GetDesc();
        presentQueueDesc.Type                     = D3D12_COMMAND_LIST_TYPE_DIRECT;
        presentQueueDesc.Flags                    = D3D12_COMMAND_QUEUE_FLAG_NONE;
        presentQueueDesc.Priority                 = D3D12_COMMAND_QUEUE_PRIORITY_HIGH;
        presentQueueDesc.NodeMask                 = 0;
        presentInfo.device->CreateCommandQueue(&presentQueueDesc, IID_PPV_ARGS(&presentInfo.presentQueue));
        presentInfo.presentQueue->SetName(L"AMD FSR PresentQueue");

        // Setup pass-through swapchain default state is disabled/passthrough
        IDXGISwapChain1* pSwapChain1 = nullptr;

        DXGI_SWAP_CHAIN_DESC1 realDesc = getInterpolationEnabledSwapChainDescription(desc);
        hr = dxgiFactory->CreateSwapChainForHwnd(presentInfo.presentQueue, hWnd, &realDesc, fullscreenDesc, nullptr, &pSwapChain1);
        if (SUCCEEDED(hr) && queue)
        {
            if (SUCCEEDED(hr = pSwapChain1->QueryInterface(IID_PPV_ARGS(&presentInfo.swapChain))))
            {
                // Register proxy swapchain to the real swap chain object
                presentInfo.swapChain->SetPrivateData(IID_IFfxFrameInterpolationSwapChain, sizeof(FrameInterpolationSwapChainDX12*), this);

                SafeRelease(pSwapChain1);
            }
            else
            {
                FFX_ASSERT_MESSAGE(hr == S_OK, "Could not query swapchain interface. Application will crash.");
                return hr;
            }
        }
        else
        {
            FFX_ASSERT_MESSAGE(hr == S_OK, "Could not create replacement swapchain. Application will crash.");
            return hr;
        }

        // init min and lax luminance according to monitor metadata
        // in case app doesn't set it through SetHDRMetadata
        getMonitorLuminanceRange(presentInfo.swapChain, &minLuminance, &maxLuminance);

        presentInfo.device->CreateFence(gameFenceValue, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&presentInfo.gameFence));
        presentInfo.gameFence->SetName(L"AMD FSR GameFence");

        presentInfo.device->CreateFence(interpolationFenceValue, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&presentInfo.interpolationFence));
        presentInfo.interpolationFence->SetName(L"AMD FSR InterpolationFence");

        presentInfo.device->CreateFence(framesSentForPresentation, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&presentInfo.presentFence));
        presentInfo.presentFence->SetName(L"AMD FSR PresentFence");

        presentInfo.device->CreateFence(framesSentForPresentation, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&presentInfo.replacementBufferFence));
        presentInfo.replacementBufferFence->SetName(L"AMD FSR ReplacementBufferFence");

        presentInfo.device->CreateFence(framesSentForPresentation, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&presentInfo.compositionFenceGPU));
        presentInfo.compositionFenceGPU->SetName(L"AMD FSR CompositionFence GPU");

        presentInfo.device->CreateFence(framesSentForPresentation, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&presentInfo.compositionFenceCPU));
        presentInfo.compositionFenceCPU->SetName(L"AMD FSR CompositionFence CPU");

        if ((desc->Flags & DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) == DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) {
            replacementFrameLatencyWaitableObjectHandle = CreateReplaceableObjectHandle(&presentInfo, gameMaximumFrameLatency, gameBufferCount);
        }

        // Create interpolation queue
        D3D12_COMMAND_QUEUE_DESC queueDesc = queue->GetDesc();
        queueDesc.Type                     = D3D12_COMMAND_LIST_TYPE_COMPUTE;
        queueDesc.Flags                    = D3D12_COMMAND_QUEUE_FLAG_NONE;
        queueDesc.Priority                 = D3D12_COMMAND_QUEUE_PRIORITY_HIGH;
        queueDesc.NodeMask                 = 0;
        presentInfo.device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&presentInfo.asyncComputeQueue));
        presentInfo.asyncComputeQueue->SetName(L"AMD FSR AsyncComputeQueue");

        // Default to dispatch interpolation workloads on the game queue
        presentInfo.interpolationQueue = presentInfo.gameQueue;
    }
    return hr;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::TFrameInterpolationSwapChainDX12()
{
    InitConfigType(nextFrameGenerationConfig);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::~TFrameInterpolationSwapChainDX12()
{
    shutdown();
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
UINT TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::getInterpolationEnabledSwapChainFlags(UINT nonAdjustedFlags)
{
    UINT flags = nonAdjustedFlags;

    // The DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT flag changes the D3D runtime behavior for fences
    // We will make our own waitable object for the app to wait on, but we need to keep the flag
    flags |= DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

    if (tearingSupported)
    {
        flags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    }

    return flags;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
DXGI_SWAP_CHAIN_DESC1 TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::getInterpolationEnabledSwapChainDescription(const DXGI_SWAP_CHAIN_DESC1* nonAdjustedDesc)
{
    DXGI_SWAP_CHAIN_DESC1 fiDesc = *nonAdjustedDesc;

    // adjust swap chain descriptor to fit FI requirements
    fiDesc.SwapEffect  = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    fiDesc.BufferCount = 2 + generatedCapacity;
    fiDesc.Flags = getInterpolationEnabledSwapChainFlags(fiDesc.Flags);

    return fiDesc;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
IDXGISwapChain4* TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::real()
{
    return presentInfo.swapChain;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::shutdown()
{
    //m_pDevice will be nullptr already shutdown
    if (presentInfo.device)
    {
        destroyReplacementResources();

        EvoContestar::Enter(&criticalSection);
        killPresenterThread();
        releaseUiBlitGpuResources();
        LeaveCriticalSection(&criticalSection);

        SafeCloseHandle(presentInfo.presentEvent);
        SafeCloseHandle(presentInfo.interpolationEvent);
        SafeCloseHandle(presentInfo.pacerEvent);

        // if we failed initialization, we may not have an interpolation queue or fence
        if (presentInfo.interpolationQueue)
        {
            if (presentInfo.interpolationFence)
            {
                presentInfo.interpolationQueue->Signal(presentInfo.interpolationFence, ++interpolationFenceValue);
                waitForFenceValue(presentInfo.interpolationFence, interpolationFenceValue, INFINITE, presentInfo.waitCallback);
            }
        }

        SafeRelease(presentInfo.asyncComputeQueue);
        SafeRelease(presentInfo.presentQueue);

        SafeRelease(presentInfo.interpolationFence);
        SafeRelease(presentInfo.presentFence);
        SafeRelease(presentInfo.replacementBufferFence);
        SafeRelease(presentInfo.compositionFenceGPU);
        SafeRelease(presentInfo.compositionFenceCPU);

        std::ignore = SafeRelease(presentInfo.swapChain);

        if (presentInfo.gameFence)
        {
            waitForFenceValue(presentInfo.gameFence, gameFenceValue, INFINITE, presentInfo.waitCallback);
        }
        SafeRelease(presentInfo.gameFence);

        DeleteCriticalSection(&criticalSection);
        DeleteCriticalSection(&criticalSectionUpdateConfig);
        DeleteCriticalSection(&presentInfo.criticalSectionScheduledFrame);

        if( ReleaseReplaceableObjectHandle(&presentInfo) )
        {
            replacementFrameLatencyWaitableObjectHandle = 0;
        }
        else
        {
            SafeCloseHandle(replacementFrameLatencyWaitableObjectHandle);
        }

        std::ignore = SafeRelease(presentInfo.device);
    }

    return S_OK;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
bool TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::killPresenterThread()
{
    bool removeInterpolationThread = false;

    if (!removeInterpolationThread) {
        if (interpolationThreadHandle != NULL) {
            // prepare present CPU thread for shutdown
            presentInfo.shutdown = true;

            // signal event to allow thread to finish
            SetEvent(presentInfo.presentEvent);
            EvoContestar::Wait(interpolationThreadHandle);
            SafeCloseHandle(interpolationThreadHandle);
        }
    }
    return interpolationThreadHandle == nullptr;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
bool TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::spawnPresenterThread()
{
    bool removeInterpolationThread = false;

    if (!removeInterpolationThread) {
        if (interpolationThreadHandle == NULL) {
            presentInfo.shutdown      = false;
            interpolationThreadHandle = CreateThread(nullptr, 0, &interpolationThread<PresentType, typename PresentType::PacingData, PresentCallbackType>, reinterpret_cast<void*>(&presentInfo), 0, nullptr);

            FFX_ASSERT(interpolationThreadHandle != NULL);

            if (interpolationThreadHandle != 0) {
                SetThreadPriority(interpolationThreadHandle, THREAD_PRIORITY_HIGHEST);
                SetThreadDescription(interpolationThreadHandle, L"AMD FSR Interpolation Thread");
            }

            SetEvent(presentInfo.interpolationEvent);
        }
    }
    return interpolationThreadHandle != NULL;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
void TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::discardOutstandingInterpolationCommandLists()
{
    // drop any outstanding interpolaton command lists
    for (size_t i = 0; i < _countof(registeredInterpolationCommandLists); i++)
    {
        if (registeredInterpolationCommandLists[i] != nullptr)
        {
            registeredInterpolationCommandLists[i]->drop(true);
            registeredInterpolationCommandLists[i] = nullptr;
        }
    }
}

template<typename PresentCallbackType>
FfxApiPresentCallbackFunc GetPresentCallbackFunc(FfxApiPresentCallbackFunc)
{
    return ffxFrameInterpolationUiComposition;
}

template<>
FfxApiPresentCallbackFunc GetPresentCallbackFunc<FfxPresentCallbackDescriptionSDK1>(FfxApiPresentCallbackFunc presentCallback)
{
    static HMODULE dll = GetModuleHandleW(L"amd_fidelityfx_dx12.dll");
    static FfxApiPresentCallbackFunc gameSDkPresent = nullptr;
    HMODULE hModule = NULL;
    if (!gameSDkPresent && presentCallback && GetModuleHandleEx(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        (LPCTSTR)presentCallback, &hModule))
    {
        if (hModule == dll)
        {
            gameSDkPresent = presentCallback;
        }
    }

    return gameSDkPresent ? gameSDkPresent : ffxFrameInterpolationUiComposition;
}

template<>
FfxApiPresentCallbackFunc GetPresentCallbackFunc<FfxPresentCallbackDescriptionSDK2>(FfxApiPresentCallbackFunc presentCallback)
{
    static HMODULE dll = GetModuleHandleW(L"amd_fidelityfx_framegeneration_dx12.dll");
    static FfxApiPresentCallbackFunc gameSDkPresent = nullptr;
    HMODULE hModule = NULL;
    if (!gameSDkPresent && presentCallback && GetModuleHandleEx(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        (LPCTSTR)presentCallback, &hModule))
    {
        if (hModule == dll)
        {
            gameSDkPresent = presentCallback;
        }
    }

    return gameSDkPresent ? gameSDkPresent : ffxFrameInterpolationUiComposition;
}


template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
void TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::setFrameGenerationConfig(FfxFrameGenerationConfig const* config)
{
    EvoContestar::Enter(&criticalSectionUpdateConfig);

    //FrameInterpolationSwapChainDX12* obj = reinterpret_cast<FrameInterpolationSwapChainDX12*>(config->swapChain);
    //CRITICAL_SECTION* pSection = (CRITICAL_SECTION*)((char*)obj + 3344);
    //EnterCriticalSection(pSection);

    FFX_ASSERT(config);

    // if config is a pointer to the internal config ::present called this function to apply the changes
    bool applyChangesNow = (config == (FfxFrameGenerationConfig*)&nextFrameGenerationConfig);

    FfxFrameGenerationConfig temp;
    if (applyChangesNow)
    {
        InitConfigType(temp);
        temp.swapChain = nextFrameGenerationConfig.swapChain;
        temp.presentCallback = nextFrameGenerationConfig.presentCallback;
        temp.presentCallbackContext = nextFrameGenerationConfig.presentCallbackContext;
        temp.frameGenerationCallback = nextFrameGenerationConfig.frameGenerationCallback;
        temp.frameGenerationCallbackContext = nextFrameGenerationConfig.frameGenerationCallbackContext;
        temp.frameGenerationEnabled = nextFrameGenerationConfig.frameGenerationEnabled;
        temp.allowAsyncWorkloads = nextFrameGenerationConfig.allowAsyncWorkloads;
        temp.allowAsyncPresent = nextFrameGenerationConfig.allowAsyncPresent;
        temp.HUDLessColor = nextFrameGenerationConfig.HUDLessColor;
        temp.flags = nextFrameGenerationConfig.flags;
        temp.onlyPresentInterpolated = nextFrameGenerationConfig.onlyPresentInterpolated;
        temp.interpolationRect = nextFrameGenerationConfig.interpolationRect;
        temp.frameID = nextFrameGenerationConfig.frameID;
        temp.drawDebugPacingLines = nextFrameGenerationConfig.drawDebugPacingLines;
        config = &temp;
    }

    FfxApiPresentCallbackFunc inputPresentCallback = (nullptr != config->presentCallback) ? config->presentCallback : GetPresentCallbackFunc<PresentCallbackType>(presentCallback);
    void*                  inputPresentCallbackCtx = (nullptr != config->presentCallback) ? config->presentCallbackContext : nullptr;
    ID3D12CommandQueue*    inputInterpolationQueue = config->allowAsyncWorkloads ? presentInfo.asyncComputeQueue : presentInfo.gameQueue;

    // if this is called externally just copy the new config to the internal copy to avoid potentially stalling on criticalSection
    if (!applyChangesNow)
    {
        nextFrameGenerationConfig = *config;

        // in case of actual reconfiguration: apply the changes immediately
        if ( presentInfo.interpolationQueue != inputInterpolationQueue
           || interpolationEnabled != config->frameGenerationEnabled
           || presentCallback != inputPresentCallback
           || presentCallbackContext != inputPresentCallbackCtx
           || frameGenerationCallback != config->frameGenerationCallback
           || frameGenerationCallbackContext != config->frameGenerationCallbackContext
           || drawDebugPacingLines != config->drawDebugPacingLines)
        {
            applyChangesNow = true;
        }
    }

    if (applyChangesNow)
    {
        EvoContestar::Enter(&criticalSection);

        currentFrameID          = config->frameID;
        presentInterpolatedOnly = config->onlyPresentInterpolated;
        interpolationRect       = config->interpolationRect;
        drawDebugPacingLines    = config->drawDebugPacingLines;

        if (presentInfo.interpolationQueue != inputInterpolationQueue)
        {
            waitForPresents();
            discardOutstandingInterpolationCommandLists();

            // change interpolation queue and reset fence value
            presentInfo.interpolationQueue = inputInterpolationQueue;
            interpolationFenceValue        = 0;
            presentInfo.interpolationQueue->Signal(presentInfo.interpolationFence, interpolationFenceValue);
        }

        if (interpolationEnabled != config->frameGenerationEnabled || presentCallback != inputPresentCallback ||
            frameGenerationCallback != config->frameGenerationCallback || configFlags != (FfxFrameInterpolationDispatchFlags)config->flags ||
            presentCallbackContext != inputPresentCallbackCtx || frameGenerationCallbackContext != config->frameGenerationCallbackContext)
        {
            waitForPresents();
            presentCallback                = inputPresentCallback;
            presentCallbackContext         = inputPresentCallbackCtx;
            frameGenerationCallback        = config->frameGenerationCallback;
            configFlags                    = FfxFrameInterpolationDispatchFlags(config->flags);
            frameGenerationCallbackContext = config->frameGenerationCallbackContext;

            // handle interpolation mode change
            if (interpolationEnabled != config->frameGenerationEnabled)
            {
                interpolationEnabled = config->frameGenerationEnabled;
                if (interpolationEnabled)
                {
                    frameInterpolationResetCondition = true;
                    nextPresentWaitValue             = framesSentForPresentation;

                    spawnPresenterThread();
                }
                else
                {
                    killPresenterThread();
                }
            }
        }
        LeaveCriticalSection(&criticalSection);
    }

    LeaveCriticalSection(&criticalSectionUpdateConfig);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
bool TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::destroyReplacementResources()
{
    HRESULT hr = S_OK;

    EvoContestar::Enter(&criticalSection);

    waitForPresents();

    const bool recreatePresenterThread = interpolationThreadHandle != nullptr;
    if (recreatePresenterThread)
    {
        killPresenterThread();
    }

    discardOutstandingInterpolationCommandLists();

    {
        for (size_t i = 0; i < _countof(replacementSwapBuffers); i++)
        {
            uint64_t resourceSize = GetResourceGpuMemorySize(replacementSwapBuffers[i].resource);
            totalUsageInBytes -= resourceSize;
            replacementSwapBuffers[i].destroy();
        }

        SafeRelease(realBackBuffer0);

        for (size_t i = 0; i < _countof(interpolationOutputs); i++)
        {
            uint64_t resourceSize = GetResourceGpuMemorySize(interpolationOutputs[i].resource);
            totalUsageInBytes -= resourceSize;
            interpolationOutputs[i].destroy();
        }

        for (auto& copy : realCopies)
        {
            if (copy.resource == nullptr)
                continue;
            totalUsageInBytes -= GetResourceGpuMemorySize(copy.resource);
            copy.destroy();
        }

        if (uiReplacementBuffer.resource !=nullptr)
        {
            uint64_t resourceSize = GetResourceGpuMemorySize(uiReplacementBuffer.resource);
            totalUsageInBytes -= resourceSize;
        }

        uiReplacementBuffer.destroy();
    }

    // reset counters used in buffer management
    framesSentForPresentation        = 0;
    nextPresentWaitValue             = 0;
    replacementSwapBufferIndex       = 0;
    presentCount                     = 0;
    interpolationFenceValue          = 0;
    gameFenceValue                   = 0;

    // if we didn't init correctly, some parameters may not exist
    if (presentInfo.gameFence)
    {
        presentInfo.gameFence->Signal(gameFenceValue);
    }

    if (presentInfo.interpolationFence)
    {
        presentInfo.interpolationFence->Signal(interpolationFenceValue);
    }

    if (presentInfo.presentFence)
    {
        presentInfo.presentFence->Signal(framesSentForPresentation);
    }

    if (presentInfo.replacementBufferFence)
    {
        presentInfo.replacementBufferFence->Signal(framesSentForPresentation);
    }

    if (presentInfo.compositionFenceGPU)
    {
        presentInfo.compositionFenceGPU->Signal(framesSentForPresentation);
    }

    if (presentInfo.compositionFenceCPU)
    {
        presentInfo.compositionFenceCPU->Signal(framesSentForPresentation);
    }

    frameInterpolationResetCondition = true;

    if (recreatePresenterThread)
    {
        spawnPresenterThread();
    }

    discardOutstandingInterpolationCommandLists();

    LeaveCriticalSection(&criticalSection);

    return SUCCEEDED(hr);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
bool TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::waitForPresents()
{
    // wait for interpolation to finish
    waitForFenceValue(presentInfo.gameFence, gameFenceValue, INFINITE, presentInfo.waitCallback);
    waitForFenceValue(presentInfo.interpolationFence, interpolationFenceValue, INFINITE, presentInfo.waitCallback);
    waitForFenceValue(presentInfo.presentFence, framesSentForPresentation, INFINITE, presentInfo.waitCallback);

    return true;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
FfxApiResource TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::interpolationOutput(int index)
{
    index = interpolationBufferIndex * EVO_MAX_GENERATED + std::clamp<int>(index, 0, (int)generatedCapacity - 1);

    FfxApiResourceDescription interpolateDesc = ffxGetResourceDescriptionDX12(interpolationOutputs[index].resource);
    return ffxGetResourceDX12(interpolationOutputs[index].resource, interpolateDesc, nullptr, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
}

//IUnknown
template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::QueryInterface(REFIID riid, void** ppvObject)
{

    const GUID guidReplacements[] = {
        IID_IUnknown,
        IID_IDXGIObject,
        IID_IDXGIDeviceSubObject,
        IID_IDXGISwapChain,
        IID_IDXGISwapChain1,
        IID_IDXGISwapChain2,
        IID_IDXGISwapChain3,
        IID_IDXGISwapChain4,
        IID_IFfxFrameInterpolationSwapChain
    };

    for (auto guid : guidReplacements)
    {
        if (IsEqualGUID(riid, guid) == TRUE)
        {
            AddRef();
            *ppvObject = this;
            return S_OK;
        }
    }

    return E_NOINTERFACE;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
ULONG STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::AddRef()
{
    InterlockedIncrement(&refCount);

    return refCount;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
ULONG STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::Release()
{
    ULONG ref = InterlockedDecrement(&refCount);
    if (ref != 0)
    {
        return refCount;
    }

    delete this;

    return 0;
}

// IDXGIObject
template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::SetPrivateData(REFGUID Name, UINT DataSize, const void* pData)
{
    return real()->SetPrivateData(Name, DataSize, pData);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::SetPrivateDataInterface(REFGUID Name, const IUnknown* pUnknown)
{
    return real()->SetPrivateDataInterface(Name, pUnknown);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetPrivateData(REFGUID Name, UINT* pDataSize, void* pData)
{
    return real()->GetPrivateData(Name, pDataSize, pData);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetParent(REFIID riid, void** ppParent)
{
    return real()->GetParent(riid, ppParent);
}

// IDXGIDeviceSubObject
template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetDevice(REFIID riid, void** ppDevice)
{
    return real()->GetDevice(riid, ppDevice);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
void TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::registerUiResource(FfxApiResource uiResource, uint32_t flags)
{
    EvoContestar::Enter(&criticalSection);

    presentInfo.currentUiSurface = uiResource;
    presentInfo.uiCompositionFlags = flags;
    if (nullptr == uiResource.resource)
        presentInfo.uiCompositionFlags &= ~FFX_FRAMEGENERATION_UI_COMPOSITION_FLAG_ENABLE_INTERNAL_UI_DOUBLE_BUFFERING;

    LeaveCriticalSection(&criticalSection);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
void TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::setWaitCallback(FfxWaitCallbackFunc waitCallbackFunc)
{
    presentInfo.waitCallback = waitCallbackFunc;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
void TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::setFramePacingTuning(const FfxApiSwapchainFramePacingTuning* framePacingTuning)
{
    presentInfo.safetyMarginInSec = static_cast<double> (framePacingTuning->safetyMarginInMs) / 1000.0;
    presentInfo.varianceFactor = static_cast<double> (framePacingTuning->varianceFactor);
    presentInfo.allowHybridSpin = framePacingTuning->allowHybridSpin;
    presentInfo.hybridSpinTime = framePacingTuning->hybridSpinTime;
    presentInfo.allowWaitForSingleObjectOnFence = framePacingTuning->allowWaitForSingleObjectOnFence;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
void TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetGpuMemoryUsage(FfxApiEffectMemoryUsage* vramUsage)
{
    vramUsage->totalUsageInBytes = totalUsageInBytes;
    vramUsage->aliasableUsageInBytes = aliasableUsageInBytes;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
void TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::presentPassthrough(UINT SyncInterval, UINT Flags)
{
    ID3D12Resource* dx12SwapchainBuffer    = nullptr;
    UINT            currentBackBufferIndex = presentInfo.swapChain->GetCurrentBackBufferIndex();
    presentInfo.swapChain->GetBuffer(currentBackBufferIndex, IID_PPV_ARGS(&dx12SwapchainBuffer));

    auto passthroughList = presentInfo.commandPool.get(presentInfo.presentQueue, L"passthroughList()");
    auto list            = passthroughList->reset();

    ID3D12Resource* dx12ResourceSrc = replacementSwapBuffers[replacementSwapBufferIndex].resource;
    ID3D12Resource* dx12ResourceDst = dx12SwapchainBuffer;

    D3D12_TEXTURE_COPY_LOCATION dx12SourceLocation = {};
    dx12SourceLocation.pResource                   = dx12ResourceSrc;
    dx12SourceLocation.Type                        = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dx12SourceLocation.SubresourceIndex            = 0;

    D3D12_TEXTURE_COPY_LOCATION dx12DestinationLocation = {};
    dx12DestinationLocation.pResource                   = dx12ResourceDst;
    dx12DestinationLocation.Type                        = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dx12DestinationLocation.SubresourceIndex            = 0;

    D3D12_RESOURCE_BARRIER barriers[2] = {};
    barriers[0].Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barriers[0].Transition.pResource   = dx12ResourceSrc;
    barriers[0].Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barriers[0].Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;

    barriers[1].Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barriers[1].Transition.pResource   = dx12ResourceDst;
    barriers[1].Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barriers[1].Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_DEST;
    list->ResourceBarrier(_countof(barriers), barriers);

    list->CopyResource(dx12ResourceDst, dx12ResourceSrc);

    for (size_t i = 0; i < _countof(barriers); ++i)
    {
        D3D12_RESOURCE_STATES tmpStateBefore = barriers[i].Transition.StateBefore;
        barriers[i].Transition.StateBefore   = barriers[i].Transition.StateAfter;
        barriers[i].Transition.StateAfter    = tmpStateBefore;
    }

    list->ResourceBarrier(_countof(barriers), barriers);

    passthroughList->execute(true);

    presentInfo.presentQueue->Signal(presentInfo.replacementBufferFence, ++framesSentForPresentation);
    presentInfo.presentQueue->Signal(presentInfo.compositionFenceGPU, framesSentForPresentation);
    presentInfo.compositionFenceCPU->Signal(framesSentForPresentation);

    setSwapChainBufferResourceInfo(presentInfo.swapChain, false);
    presentInfo.swapChain->Present(SyncInterval, Flags);

    presentInfo.presentQueue->Signal(presentInfo.presentFence, framesSentForPresentation);
    presentInfo.gameQueue->Wait(presentInfo.presentFence, framesSentForPresentation);

    SafeRelease(dx12SwapchainBuffer);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
void TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::presentWithUiComposition(UINT SyncInterval, UINT Flags)
{
    auto uiCompositionList = presentInfo.commandPool.get(presentInfo.presentQueue, L"uiCompositionList()");
    auto list              = uiCompositionList->reset();

    ID3D12Resource* dx12SwapchainBuffer    = nullptr;
    UINT            currentBackBufferIndex = presentInfo.swapChain->GetCurrentBackBufferIndex();
    presentInfo.swapChain->GetBuffer(currentBackBufferIndex, IID_PPV_ARGS(&dx12SwapchainBuffer));

    FfxApiResourceDescription outBufferDesc = ffxGetResourceDescriptionDX12(dx12SwapchainBuffer);
    FfxApiResourceDescription inBufferDesc  = ffxGetResourceDescriptionDX12(replacementSwapBuffers[replacementSwapBufferIndex].resource);

    FfxApiResource currentUI;
    if (presentInfo.uiCompositionFlags & FFX_FRAMEGENERATION_UI_COMPOSITION_FLAG_ENABLE_INTERNAL_UI_DOUBLE_BUFFERING)
    {
        FfxApiResourceDescription uiBufferDesc = ffxGetResourceDescriptionDX12(uiReplacementBuffer.resource);
        currentUI = ffxGetNamedResourceDX12(uiReplacementBuffer.resource, uiBufferDesc, nullptr, presentInfo.currentUiSurface.state);
    }
    else
    {
        currentUI = presentInfo.currentUiSurface;
    }

    // This may call into the game SDK so must use the template type
    PresentCallbackType desc;
    ffxCallbackDescFrameGenerationPresentPremulAlpha premulAlpha;
    InitPresentCallback(desc, premulAlpha, presentInfo.device, ffxGetCommandListDX12(list), false, ffxGetNamedResourceDX12(dx12SwapchainBuffer, outBufferDesc, nullptr, FFX_API_RESOURCE_STATE_PRESENT), ffxGetNamedResourceDX12(replacementSwapBuffers[replacementSwapBufferIndex].resource, inBufferDesc, nullptr, FFX_API_RESOURCE_STATE_PRESENT), currentUI, (presentInfo.uiCompositionFlags & FFX_FRAMEGENERATION_UI_COMPOSITION_FLAG_USE_PREMUL_ALPHA) != 0, currentFrameID);

    presentCallback(reinterpret_cast<ffxCallbackDescFrameGenerationPresent*> (&desc), presentCallbackContext);

    uiCompositionList->execute(true);

    presentInfo.presentQueue->Signal(presentInfo.replacementBufferFence, ++framesSentForPresentation);
    presentInfo.presentQueue->Signal(presentInfo.compositionFenceGPU, framesSentForPresentation);
    presentInfo.compositionFenceCPU->Signal(framesSentForPresentation);

    setSwapChainBufferResourceInfo(presentInfo.swapChain, false);
    presentInfo.swapChain->Present(SyncInterval, Flags);

    presentInfo.presentQueue->Signal(presentInfo.presentFence, framesSentForPresentation);
    presentInfo.gameQueue->Wait(presentInfo.presentFence, framesSentForPresentation);

    SafeRelease(dx12SwapchainBuffer);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
void TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::dispatchInterpolationCommands(FfxApiResource* pInterpolatedFrame, FfxApiResource* pRealFrame)
{
    FFX_ASSERT(pInterpolatedFrame);
    FFX_ASSERT(pRealFrame);

    const UINT             currentBackBufferIndex   = GetCurrentBackBufferIndex();
    ID3D12Resource*        pCurrentBackBuffer       = replacementSwapBuffers[currentBackBufferIndex].resource;
    FfxApiResourceDescription gameFrameDesc            = ffxGetResourceDescriptionDX12(pCurrentBackBuffer);
    FfxApiResource backbuffer                          = ffxGetResourceDX12(replacementSwapBuffers[currentBackBufferIndex].resource, gameFrameDesc, nullptr, FFX_API_RESOURCE_STATE_PRESENT);

    *pRealFrame = backbuffer;

    // interpolation queue must wait for output resource to become available
    const UINT32 wanted = evoFilling ? evoPlan.generated : std::clamp<uint32_t>(evoGenerated, 1, generatedCapacity);
    for (UINT32 i = 0; i < EVO_MAX_GENERATED; i++)
        EvoSwapchain::Phases[i] = evoFilling ? evoPlan.phase[i] : float(i + 1) / float(wanted + 1);
    ReplacementResource& realCopy = realCopies[interpolationBufferIndex];
    UINT64 available = realCopy.availabilityFenceValue;
    for (UINT32 i = 0; i < generatedCapacity; i++)
        available = std::max(available, interpolationOutputs[interpolationBufferIndex * EVO_MAX_GENERATED + i].availabilityFenceValue);
    if (available != 0)
        presentInfo.interpolationQueue->Wait(presentInfo.compositionFenceGPU, available);

    // When the interpolation thread is removed, UI composition for the interpolated frame is dispatched on
    // presentInfo.interpolationQueue *after* dispatchInterpolationCommands() returns (see runInterpolationThreadLogic()/
    // compositeSwapChainFrameCompute()), so signaling presentInfo.interpolationFence here would be premature - it is
    // instead signaled once that composition work has been recorded. In every other configuration (including this one
    // with FFX_INTERNAL_REMOVE_INTERP_THREAD disabled, or the runtime env-var override forcing the old thread back on)
    // the fence must be signaled immediately, exactly like HEAD.
    bool deferInterpolationFenceSignal = false;

    auto pRegisteredCommandList = registeredInterpolationCommandLists[currentBackBufferIndex];
    if (pRegisteredCommandList != nullptr)
    {
        pRegisteredCommandList->execute(true);

        if (!deferInterpolationFenceSignal)
        {
            presentInfo.interpolationQueue->Signal(presentInfo.interpolationFence, ++interpolationFenceValue);
        }

        *pInterpolatedFrame = interpolationOutput();
        frameInterpolationResetCondition = false;
    }
    else {
        Dx12Commands* interpolationCommandList = presentInfo.commandPool.get(presentInfo.interpolationQueue, L"getInterpolationCommandList()");
        auto dx12CommandList = interpolationCommandList->reset();

        ffxDispatchDescFrameGeneration desc{};
        desc.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION;
        desc.header.pNext = nullptr;
        desc.commandList = dx12CommandList;
        for (UINT32 i = 0; i < std::max(wanted, 1u); i++) // one even with none to make: its size is looked at
            desc.outputs[i] = interpolationOutput(i);
        desc.presentColor = backbuffer;
        desc.reset = frameInterpolationResetCondition;
        desc.numGeneratedFrames = wanted;
        desc.backbufferTransferFunction = static_cast<FfxApiBackbufferTransferFunction>(backBufferTransferFunction);
        desc.minMaxLuminance[0] = minLuminance;
        desc.minMaxLuminance[1] = maxLuminance;
        desc.generationRect  = interpolationRect;
        desc.frameID            = currentFrameID;

        if (frameGenerationCallback(&desc, frameGenerationCallbackContext) == FFX_OK)
        {
            if ((desc.numGeneratedFrames > 1 || (evoFilling && (evoPlan.real || desc.numGeneratedFrames == 0))) && realCopy.resource != nullptr)
            {
                D3D12_RESOURCE_BARRIER barriers[2] = {};
                for (auto& barrier : barriers)
                {
                    barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                }
                barriers[0].Transition.pResource  = pCurrentBackBuffer;
                barriers[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
                barriers[1].Transition.pResource  = realCopy.resource;
                barriers[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
                dx12CommandList->ResourceBarrier(_countof(barriers), barriers);
                dx12CommandList->CopyResource(realCopy.resource, pCurrentBackBuffer);
                for (auto& barrier : barriers)
                    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
                dx12CommandList->ResourceBarrier(_countof(barriers), barriers);
                *pRealFrame = ffxGetResourceDX12(realCopy.resource, gameFrameDesc, nullptr, FFX_API_RESOURCE_STATE_PRESENT);
            }

            interpolationCommandList->execute(true);

            if (!deferInterpolationFenceSignal)
            {
                presentInfo.interpolationQueue->Signal(presentInfo.interpolationFence, ++interpolationFenceValue);
            }
        }
        else
        {
            interpolationCommandList->drop(true);
            desc.numGeneratedFrames = 0;
        }

        if (evoFilling) // made or not, the generator has seen this frame
            frameInterpolationResetCondition = false;

        // reset condition if at least one frame was interpolated
        if (desc.numGeneratedFrames > 0)
        {
            frameInterpolationResetCondition = false;
            for (UINT32 i = 0; i < std::min<UINT32>(desc.numGeneratedFrames, wanted); i++)
                pInterpolatedFrame[i] = interpolationOutput(i);
        }
    }
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
void TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::presentInterpolated(UINT SyncInterval, UINT)
{
    const bool bVsync = SyncInterval > 0;

    // interpolation needs to wait for the game queue
    presentInfo.gameQueue->Signal(presentInfo.gameFence, ++gameFenceValue);
    presentInfo.interpolationQueue->Wait(presentInfo.gameFence, gameFenceValue);

    // EVOLUTION-593: which pictures the screen asks for between the previous real frame and this one
    const double target = EvoSwapchain::TargetFps;
    EvoSwapchain::Vsync = bVsync;
    evoFilling = target > 0 && generatedCapacity == EvoTargetPlan::kMax && realCopies[0].resource != nullptr;
    if (evoFilling)
    {
        LARGE_INTEGER now, frequency;
        QueryPerformanceCounter(&now);
        QueryPerformanceFrequency(&frequency);
        evoPlan = evoClock.Frame(double(now.QuadPart) / double(frequency.QuadPart), 1.0 / target, false,
                                 std::max(EvoSwapchain::Late.load(), EvoSwapchain::Queued > 2 ? (EvoSwapchain::Queued - 1) / target : 0.0));
        EvoSwapchain::RealFps = 1.0 / evoClock.Period();
    }

    FfxApiResource interpolatedFrames[EVO_MAX_GENERATED] {}, realFrame{};
    dispatchInterpolationCommands(interpolatedFrames, &realFrame);

    EnterCriticalSection(&presentInfo.criticalSectionScheduledFrame);

    typename PresentType::PacingData entry{};
    entry.presentCallback                   = presentCallback;
    entry.presentCallbackContext            = presentCallbackContext;
    entry.drawDebugPacingLines              = drawDebugPacingLines;

    if (presentInfo.uiCompositionFlags & FFX_FRAMEGENERATION_UI_COMPOSITION_FLAG_ENABLE_INTERNAL_UI_DOUBLE_BUFFERING)
    {
        FfxApiResourceDescription uiBufferDesc = ffxGetResourceDescriptionDX12(uiReplacementBuffer.resource);
        entry.uiSurface                     = ffxGetResourceDX12(uiReplacementBuffer.resource, uiBufferDesc, nullptr, presentInfo.currentUiSurface.state);
    }
    else
    {
        entry.uiSurface = presentInfo.currentUiSurface;
    }
    entry.vsync                             = bVsync;
    entry.tearingSupported                  = tearingSupported;
    entry.numFramesSentForPresentationBase  = framesSentForPresentation;
    entry.interpolationCompletedFenceValue  = interpolationFenceValue;
    entry.usePremulAlphaComposite           = (presentInfo.uiCompositionFlags & FFX_FRAMEGENERATION_UI_COMPOSITION_FLAG_USE_PREMUL_ALPHA) != 0;
    entry.currentFrameID                    = currentFrameID;

    // interpolated
    UINT32 generated = 0;
    for (UINT32 i = 0; i < EVO_MAX_GENERATED && interpolatedFrames[i].resource != nullptr; i++)
    {
        typename PresentType::PacingData::FrameInfo& fiInterpolated = entry.frames[FrameType::Interpolated_1 + i];
        generated++;
        fiInterpolated.doPresent                        = true;
        fiInterpolated.resource                         = interpolatedFrames[i];
        fiInterpolated.interpolationCompletedFenceValue = interpolationFenceValue;
        fiInterpolated.presentIndex                     = ++framesSentForPresentation;
        fiInterpolated.evoDue                           = evoPlan.due[i];
    }

    entry.evoWork      = evoWork / 1000;
    entry.evoSubmitted = evoMs() / 1000;
    if (evoFilling)
    {
        entry.evoArrival = evoPlan.arrival;
        entry.evoPeriod  = evoClock.Period();
        entry.evoFull    = evoClock.Full();
        if (generated < evoPlan.generated && !evoPlan.real) // they couldn't be made: the real one in their place
            evoPlan.real = true, evoPlan.realDue = evoPlan.due[generated];
    }

    // real
    if (!presentInterpolatedOnly && (!evoFilling || evoPlan.real || generated == 0))
    {
        typename PresentType::PacingData::FrameInfo& fiReal = entry.frames[FrameType::Real];
        if (realFrame.resource != nullptr)
        {
            fiReal.doPresent    = true;
            fiReal.resource     = realFrame;
            fiReal.presentIndex = ++framesSentForPresentation;
            fiReal.evoDue       = evoPlan.realDue;
        }
    }

    // From its copy, the game's back buffer is free once the first frame generated from it is composed
    const bool copied = realFrame.resource != nullptr && realFrame.resource == (void*) realCopies[interpolationBufferIndex].resource;
    entry.replacementBufferFenceSignal  = copied || (evoFilling && generated > 0) ? entry.numFramesSentForPresentationBase + 1 : framesSentForPresentation;
    if (copied)
        realCopies[interpolationBufferIndex].availabilityFenceValue = framesSentForPresentation;
    backBufferFreeAt = entry.replacementBufferFenceSignal;
    // With a target nothing looks at the game's back buffer once the pictures are made: it doesn't wait for their moment to be free
    if (evoFilling && (copied || !entry.frames[FrameType::Real].doPresent))
    {
        presentInfo.interpolationQueue->Signal(presentInfo.replacementBufferFence, backBufferFreeAt);
        entry.replacementBufferFenceSignal = 0; // told already
    }
    entry.numFramesToPresent            = UINT32(framesSentForPresentation - entry.numFramesSentForPresentationBase);

    for (UINT32 i = 0; i < generated; i++)
        interpolationOutputs[interpolationBufferIndex * EVO_MAX_GENERATED + i].availabilityFenceValue = entry.numFramesSentForPresentationBase + i + 1;
    evoLast = evoFilling ? std::max(entry.numFramesToPresent, 1u) - 1 : generated;

    evoBatchStart = entry.numFramesSentForPresentationBase;

    presentInfo.resetTimer              = frameInterpolationResetCondition;
    presentInfo.scheduledInterpolations = entry;

    LeaveCriticalSection(&presentInfo.criticalSectionScheduledFrame);

    bool removeInterpolationThread = false;

    // Set event to kick off async CPU present thread

    if (removeInterpolationThread && interpolatedFrames[0].resource != nullptr)
    {
        // if we have an interpolated frame, signal interpolationFence now that Compute composition is done, too.
        presentInfo.interpolationQueue->Signal(presentInfo.interpolationFence, interpolationFenceValue);
    }

    if (!removeInterpolationThread) {
        SetEvent(presentInfo.presentEvent);
    }

    // hold the replacement object back until previous frame or interpolated is presented
    nextPresentWaitValue = entry.numFramesSentForPresentationBase;

}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
bool TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::verifyUiDuplicateResource()
{
    HRESULT hr = S_OK;

    ID3D12Device*   device     = nullptr;
    ID3D12Resource* uiResource = reinterpret_cast<ID3D12Resource*>(presentInfo.currentUiSurface.resource);

    if ((0 == (presentInfo.uiCompositionFlags & FFX_FRAMEGENERATION_UI_COMPOSITION_FLAG_ENABLE_INTERNAL_UI_DOUBLE_BUFFERING)) || (uiResource == nullptr))
    {
        if (nullptr != uiReplacementBuffer.resource)
        {
            uint64_t resourceSize = GetResourceGpuMemorySize(uiReplacementBuffer.resource);
            totalUsageInBytes -= resourceSize;
            waitForFenceValue(presentInfo.compositionFenceGPU, framesSentForPresentation, INFINITE, presentInfo.waitCallback);
            SafeRelease(uiReplacementBuffer.resource);
            uiReplacementBuffer = {};
        }
    }
    else
    {
        auto uiResourceDesc = uiResource->GetDesc();

        if (uiReplacementBuffer.resource != nullptr)
        {
            auto internalDesc = uiReplacementBuffer.resource->GetDesc();

            if (uiResourceDesc.Format != internalDesc.Format || uiResourceDesc.Width != internalDesc.Width || uiResourceDesc.Height != internalDesc.Height)
            {
                waitForFenceValue(presentInfo.compositionFenceGPU, framesSentForPresentation, INFINITE, presentInfo.waitCallback);
                SafeRelease(uiReplacementBuffer.resource);
            }
        }

        if (uiReplacementBuffer.resource == nullptr)
        {
            if (SUCCEEDED(uiResource->GetDevice(IID_PPV_ARGS(&device))))
            {

                D3D12_HEAP_PROPERTIES heapProperties{};
                D3D12_HEAP_FLAGS      heapFlags;
                uiResource->GetHeapProperties(&heapProperties, &heapFlags);

                heapFlags &= ~D3D12_HEAP_FLAG_DENY_NON_RT_DS_TEXTURES;
                heapFlags &= ~D3D12_HEAP_FLAG_DENY_RT_DS_TEXTURES;
                heapFlags &= ~D3D12_HEAP_FLAG_DENY_BUFFERS;
                heapFlags &= ~D3D12_HEAP_FLAG_ALLOW_DISPLAY;

                // create game render output resource
                if (FAILED(device->CreateCommittedResource(&heapProperties,
                                                           heapFlags,
                                                           &uiResourceDesc,
                                                           ffxGetDX12StateFromResourceState((FfxApiResourceState)presentInfo.currentUiSurface.state),
                                                           nullptr,
                                                           IID_PPV_ARGS(&uiReplacementBuffer.resource))))
                {
                    hr |= E_FAIL;
                }
                else
                {
                    uint64_t resourceSize = GetResourceGpuMemorySize(uiReplacementBuffer.resource);
                    totalUsageInBytes += resourceSize;
                    uiReplacementBuffer.resource->SetName(L"AMD FSR Internal Ui Resource");
                }

                SafeRelease(device);
            }
        }
    }

    return SUCCEEDED(hr);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
void TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::copyUiResource()
{
    auto copyList = presentInfo.commandPool.get(presentInfo.gameQueue, L"uiResourceCopyList");
    auto dx12List = copyList->reset();

    ID3D12Resource* dx12ResourceSrc = reinterpret_cast<ID3D12Resource*>(presentInfo.currentUiSurface.resource);
    ID3D12Resource* dx12ResourceDst = uiReplacementBuffer.resource;

    D3D12_TEXTURE_COPY_LOCATION dx12SourceLocation = {};
    dx12SourceLocation.pResource                   = dx12ResourceSrc;
    dx12SourceLocation.Type                        = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dx12SourceLocation.SubresourceIndex            = 0;

    D3D12_TEXTURE_COPY_LOCATION dx12DestinationLocation = {};
    dx12DestinationLocation.pResource                   = dx12ResourceDst;
    dx12DestinationLocation.Type                        = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dx12DestinationLocation.SubresourceIndex            = 0;

    D3D12_RESOURCE_BARRIER barriers[2] = {};
    barriers[0].Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barriers[0].Transition.pResource   = dx12ResourceSrc;
    barriers[0].Transition.StateBefore = ffxGetDX12StateFromResourceState((FfxApiResourceState)presentInfo.currentUiSurface.state);
    barriers[0].Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;

    barriers[1].Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barriers[1].Transition.pResource   = dx12ResourceDst;
    barriers[1].Transition.StateBefore = ffxGetDX12StateFromResourceState((FfxApiResourceState)presentInfo.currentUiSurface.state);
    barriers[1].Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_DEST;
    dx12List->ResourceBarrier(_countof(barriers), barriers);

    dx12List->CopyResource(dx12ResourceDst, dx12ResourceSrc);

    for (size_t i = 0; i < _countof(barriers); ++i)
    {
        D3D12_RESOURCE_STATES tmpStateBefore = barriers[i].Transition.StateBefore;
        barriers[i].Transition.StateBefore   = barriers[i].Transition.StateAfter;
        barriers[i].Transition.StateAfter    = tmpStateBefore;
    }

    dx12List->ResourceBarrier(_countof(barriers), barriers);

    copyList->execute(true);

    presentInfo.currentUiSurface.resource = nullptr;
}

    // IDXGISwapChain1
template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::Present(UINT SyncInterval, UINT Flags)
{
    const UINT64 previousFramesSentForPresentation = framesSentForPresentation;

    if (Flags & DXGI_PRESENT_TEST)
    {
        return presentInfo.swapChain->Present(SyncInterval, Flags);
    }

    setFrameGenerationConfig((FfxFrameGenerationConfig*)&nextFrameGenerationConfig);

    EvoContestar::Enter(&criticalSection);

    const UINT currentBackBufferIndex = GetCurrentBackBufferIndex();

    // determine what present path to execute
    const bool fgCallbackConfigured    = frameGenerationCallback != nullptr;
    const bool fgCommandListConfigured = registeredInterpolationCommandLists[currentBackBufferIndex] != nullptr;
    const bool runInterpolation        = interpolationEnabled && (fgCallbackConfigured || fgCommandListConfigured);

    // EVOLUTION-593: the last frames of the previous real one are composed as the ones before them are shown. Waiting for all of
    // them, as with one generated, held the game for a third of its time with x3 and left the graphics card idle. It goes on
    // when the first one is shown, as with x2; the output set and the back buffer of the others have their own fences
    const double evoStart = evoMs();
    evoWork = evoLeft > 0 ? evoStart - evoLeft : 0;
    UINT64 composed = previousFramesSentForPresentation;
    if (runInterpolation && previousFrameWasInterpolated && evoLast > 1 && presentInfo.currentUiSurface.resource == nullptr && uiReplacementBuffer.resource == nullptr)
        composed -= evoLast - 1;
    // With a target they are shown later, each at its moment, and waiting for that would slow the game down: only for those of the
    // real frame before the previous one, whose pictures are the ones about to be used again
    if (runInterpolation && previousFrameWasInterpolated && evoFilling && presentInfo.currentUiSurface.resource == nullptr && uiReplacementBuffer.resource == nullptr)
    {
        composed = evoBatchStart;
        waitForFenceValue(presentInfo.compositionFenceCPU, composed, INFINITE, presentInfo.waitCallback);
        // Not on the card too: with V-Sync those are done at the screen's pace, and the game went at 17 and 33 ms instead of an
        // even 22. What is reused has its own fences: the pictures made, and the game's back buffer
        composed = 0;
    }

    // Ensure presenter thread has signaled before applying any wait to the game queue
    waitForFenceValue(presentInfo.compositionFenceCPU, composed, INFINITE, presentInfo.waitCallback);
    RenPausas::Step("previous frames shown");
    EvoSwapchain::Waits[0] = evoMs() - evoStart;
    EvoSwapchain::Waits[1] = EvoSwapchain::Waits[2] = 0;
    if (composed != 0)
        presentInfo.gameQueue->Wait(presentInfo.compositionFenceGPU, composed);

    // Verify integrity of internal Ui resource
    if (verifyUiDuplicateResource())
    {
        if ((presentInfo.uiCompositionFlags & FFX_FRAMEGENERATION_UI_COMPOSITION_FLAG_ENABLE_INTERNAL_UI_DOUBLE_BUFFERING) && (presentInfo.currentUiSurface.resource != nullptr))
        {
            copyUiResource();
        }
    }

    previousFrameWasInterpolated = runInterpolation;
    backBufferFreeAt = 0;
    if (runInterpolation)
    {
        {
            const double before = evoMs();
            EvoContestar::Wait(presentInfo.interpolationEvent);
            EvoSwapchain::Waits[2] = evoMs() - before;
        }
        RenPausas::Step("presenter thread");
        {
            const double now = evoMs();
            const double go = 1000 * evoGate.Release(now / 1000, (now - evoStart) / 1000);
            LARGE_INTEGER frequency;
            QueryPerformanceFrequency(&frequency);
            if (go > now + 0.2)
                waitForPerformanceCount(int64_t(go / 1000 * double(frequency.QuadPart)), frequency.QuadPart, 1, 2);
            EvoSwapchain::Waits[1] = evoMs() - now;
        }

        presentInterpolated(SyncInterval, Flags);
        RenPausas::Step("dispatch");

        SignalFrameLatencyWaitableObject(&presentInfo, presentInfo.compositionFenceGPU, evoFilling ? 0 : framesSentForPresentation, replacementFrameLatencyWaitableObjectHandle);
    }
    else
    {
        // if no interpolation, then we copied directly to the swapchain. Render UI, present and be done
        presentInfo.gameQueue->Signal(presentInfo.gameFence, ++gameFenceValue);
        presentInfo.presentQueue->Wait(presentInfo.gameFence, gameFenceValue);

        FFX_ASSERT(presentCallback != nullptr);
        presentWithUiComposition(SyncInterval, Flags);

        SignalFrameLatencyWaitableObject(&presentInfo, presentInfo.presentFence, framesSentForPresentation, replacementFrameLatencyWaitableObjectHandle);
    }

    replacementSwapBuffers[currentBackBufferIndex].availabilityFenceValue = backBufferFreeAt != 0 ? backBufferFreeAt : framesSentForPresentation;

    // Unregister any potential command list
    registeredInterpolationCommandLists[currentBackBufferIndex] = nullptr;
    presentCount++;
    interpolationBufferIndex                                                   = presentCount % 2; // two sets of outputs

    //update active backbuffer and block when no buffer is available
    replacementSwapBufferIndex = presentCount % gameBufferCount;

    LeaveCriticalSection(&criticalSection);

    const double evoPicture = evoMs();
    waitForFenceValue(presentInfo.replacementBufferFence, replacementSwapBuffers[replacementSwapBufferIndex].availabilityFenceValue, INFINITE, presentInfo.waitCallback);
    RenPausas::Step("graphics card");
    evoLeft = evoMs();
    EvoSwapchain::Waits[3] = evoLeft - evoPicture;

    return S_OK;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetBuffer(UINT Buffer, REFIID riid, void** ppSurface)
{
    EvoContestar::Enter(&criticalSection);

    HRESULT hr = E_FAIL;

    if (riid == IID_ID3D12Resource || riid == IID_ID3D12Resource1 || riid == IID_ID3D12Resource2)
    {
        if (verifyBackbufferDuplicateResources())
        {
            ID3D12Resource* pBuffer = replacementSwapBuffers[Buffer].resource;

            pBuffer->AddRef();
            *ppSurface = pBuffer;

            hr = S_OK;
        }
    }

    LeaveCriticalSection(&criticalSection);

    return hr;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::SetFullscreenState(BOOL Fullscreen, IDXGIOutput* pTarget)
{
    return real()->SetFullscreenState(Fullscreen, pTarget);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetFullscreenState(BOOL* pFullscreen, IDXGIOutput** ppTarget)
{
    return real()->GetFullscreenState(pFullscreen, ppTarget);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetDesc(DXGI_SWAP_CHAIN_DESC* pDesc)
{
    HRESULT hr = real()->GetDesc(pDesc);

    // hide interpolation swapchaindesc to keep FI transparent for ISV
    if (SUCCEEDED(hr))
    {
        //update values we changed
        pDesc->BufferCount  = gameBufferCount;
        pDesc->Flags        = gameFlags;
        pDesc->SwapEffect   = gameSwapEffect;
    }

    return hr;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::ResizeBuffers(UINT BufferCount, UINT Width, UINT Height, DXGI_FORMAT NewFormat, UINT SwapChainFlags)
{
    destroyReplacementResources();

    EvoContestar::Enter(&criticalSection);

    const UINT fiAdjustedFlags = getInterpolationEnabledSwapChainFlags(SwapChainFlags);

    // update params expected by the application
    if (BufferCount > 0)
    {
        FFX_ASSERT(BufferCount <= NumBuffers);
        gameBufferCount = BufferCount;
    }
    gameFlags       = SwapChainFlags;

    HRESULT hr = real()->ResizeBuffers(0 /* preserve count */, Width, Height, NewFormat, fiAdjustedFlags);

    LeaveCriticalSection(&criticalSection);

    return hr;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::ResizeTarget(const DXGI_MODE_DESC* pNewTargetParameters)
{
    return real()->ResizeTarget(pNewTargetParameters);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetContainingOutput(IDXGIOutput** ppOutput)
{
    HRESULT hr = DXGI_ERROR_INVALID_CALL;

    if (ppOutput)
    {
        *ppOutput = getMostRelevantOutputFromSwapChain(real());
        if (*ppOutput) {
            hr = S_OK;
        }
    }

    return hr;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetFrameStatistics(DXGI_FRAME_STATISTICS* pStats)
{
    return real()->GetFrameStatistics(pStats);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetLastPresentCount(UINT* pLastPresentCount)
{
    return real()->GetLastPresentCount(pLastPresentCount);
}

// IDXGISwapChain1
template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetDesc1(DXGI_SWAP_CHAIN_DESC1* pDesc)
{
    HRESULT hr = real()->GetDesc1(pDesc);

    // hide interpolation swapchaindesc to keep FI transparent for ISV
    if (SUCCEEDED(hr))
    {
        //update values we changed
        pDesc->BufferCount  = gameBufferCount;
        pDesc->Flags        = gameFlags;
        pDesc->SwapEffect   = gameSwapEffect;
    }

    return hr;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetFullscreenDesc(DXGI_SWAP_CHAIN_FULLSCREEN_DESC* pDesc)
{
    return real()->GetFullscreenDesc(pDesc);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetHwnd(HWND* pHwnd)
{
    return real()->GetHwnd(pHwnd);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetCoreWindow(REFIID refiid, void** ppUnk)
{
    return real()->GetCoreWindow(refiid, ppUnk);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::Present1(UINT SyncInterval, UINT PresentFlags, const DXGI_PRESENT_PARAMETERS*)
{
    return Present(SyncInterval, PresentFlags);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
BOOL STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::IsTemporaryMonoSupported(void)
{
    return real()->IsTemporaryMonoSupported();
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetRestrictToOutput(IDXGIOutput** ppRestrictToOutput)
{
    return real()->GetRestrictToOutput(ppRestrictToOutput);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::SetBackgroundColor(const DXGI_RGBA* pColor)
{
    return real()->SetBackgroundColor(pColor);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetBackgroundColor(DXGI_RGBA* pColor)
{
    return real()->GetBackgroundColor(pColor);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::SetRotation(DXGI_MODE_ROTATION Rotation)
{
    return real()->SetRotation(Rotation);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetRotation(DXGI_MODE_ROTATION* pRotation)
{
    return real()->GetRotation(pRotation);
}

// IDXGISwapChain2
template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::SetSourceSize(UINT Width, UINT Height)
{
    return real()->SetSourceSize(Width, Height);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetSourceSize(UINT* pWidth, UINT* pHeight)
{
    return real()->GetSourceSize(pWidth, pHeight);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::SetMaximumFrameLatency(UINT MaxLatency)
{
    INT newMaxLatency = std::min(MaxLatency, gameBufferCount);
    UpdateFrameLatencyWaitableObject(&presentInfo, newMaxLatency - gameMaximumFrameLatency);
    gameMaximumFrameLatency = newMaxLatency;
    return S_OK;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetMaximumFrameLatency(UINT* pMaxLatency)
{
    if (pMaxLatency)
    {
        *pMaxLatency = gameMaximumFrameLatency;
    }

    return pMaxLatency ? S_OK : DXGI_ERROR_INVALID_CALL;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HANDLE STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetFrameLatencyWaitableObject(void)
{
    // Duplicate the internal semaphore handle for the application (matches DXGI behavior).
    // This creates an independent handle with separate reference counting, allowing the SDK
    // and application to manage handle lifetimes independently without race conditions during shutdown.
    // Note: The application must close this handle when finished. If called multiple times,
    // each returned handle is independent and must be closed separately by the application.
    HANDLE gameWaitableHandle = nullptr;
    DuplicateHandle(GetCurrentProcess(),
                    replacementFrameLatencyWaitableObjectHandle,
                    GetCurrentProcess(),
                    &gameWaitableHandle,
                    0,
                    FALSE,
                    DUPLICATE_SAME_ACCESS);

    return gameWaitableHandle;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::SetMatrixTransform(const DXGI_MATRIX_3X2_F* pMatrix)
{
    return real()->SetMatrixTransform(pMatrix);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetMatrixTransform(DXGI_MATRIX_3X2_F* pMatrix)
{
    return real()->GetMatrixTransform(pMatrix);
}

// IDXGISwapChain3
template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
UINT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::GetCurrentBackBufferIndex(void)
{
    EvoContestar::Enter(&criticalSection);

    UINT result = (UINT)replacementSwapBufferIndex;

    LeaveCriticalSection(&criticalSection);

    return result;
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::CheckColorSpaceSupport(DXGI_COLOR_SPACE_TYPE ColorSpace, UINT* pColorSpaceSupport)
{
    return real()->CheckColorSpaceSupport(ColorSpace, pColorSpaceSupport);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::SetColorSpace1(DXGI_COLOR_SPACE_TYPE ColorSpace)
{
    switch (ColorSpace)
    {
    case DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709:
        backBufferTransferFunction = FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SRGB;
        break;
    case DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020:
        backBufferTransferFunction = FFX_API_BACKBUFFER_TRANSFER_FUNCTION_PQ;
        break;
    case DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709:
        backBufferTransferFunction = FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SCRGB;
        break;
    default:
        break;
    }

    return real()->SetColorSpace1(ColorSpace);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::ResizeBuffers1(
    UINT, UINT, UINT, DXGI_FORMAT, UINT, const UINT*, IUnknown* const*)
{
    FFX_ASSERT_MESSAGE(false, "AMD FSR Frame interpolaton proxy swapchain: ResizeBuffers1 currently not supported.");

    return S_OK;
}

// IDXGISwapChain4
template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
HRESULT STDMETHODCALLTYPE TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::SetHDRMetaData(DXGI_HDR_METADATA_TYPE Type, UINT Size, void* pMetaData)
{
    if (Size > 0 && pMetaData != nullptr)
    {
        DXGI_HDR_METADATA_HDR10* HDR10MetaData = NULL;

        switch (Type)
        {
        case DXGI_HDR_METADATA_TYPE_NONE:
            break;
        case DXGI_HDR_METADATA_TYPE_HDR10:
            HDR10MetaData = static_cast<DXGI_HDR_METADATA_HDR10*>(pMetaData);
            break;
        case DXGI_HDR_METADATA_TYPE_HDR10PLUS:
            break;
        }

        FFX_ASSERT_MESSAGE(HDR10MetaData != NULL, "FSR3 Frame interpolaton pxory swapchain: could not initialize HDR metadata");

        if (HDR10MetaData)
        {
            minLuminance = HDR10MetaData->MinMasteringLuminance / 10000.0f;
            maxLuminance = float(HDR10MetaData->MaxMasteringLuminance);
        }
    }

    return real()->SetHDRMetaData(Type, Size, pMetaData);
}

template<typename ParentType, typename PresentType, typename ConfigType, typename PresentCallbackType, size_t NumBuffers>
ID3D12GraphicsCommandList* TFrameInterpolationSwapChainDX12<ParentType, PresentType, ConfigType, PresentCallbackType, NumBuffers>::getInterpolationCommandList()
{
    EvoContestar::Enter(&criticalSection);

    ID3D12GraphicsCommandList* dx12CommandList = nullptr;

    // store active backbuffer index to the command list, used to verify list usage later
    if (interpolationEnabled) {
        ID3D12Resource* currentBackBuffer = nullptr;
        const UINT      currentBackBufferIndex = GetCurrentBackBufferIndex();
        if (SUCCEEDED(GetBuffer(currentBackBufferIndex, IID_PPV_ARGS(&currentBackBuffer))))
        {
            Dx12Commands* registeredCommands = registeredInterpolationCommandLists[currentBackBufferIndex];

            // drop if already existing
            if (registeredCommands != nullptr)
            {
                registeredCommands->drop(true);
                registeredCommands = nullptr;
            }

            registeredCommands = presentInfo.commandPool.get(presentInfo.interpolationQueue, L"getInterpolationCommandList()");
            FFX_ASSERT(registeredCommands);

            dx12CommandList = registeredCommands->reset();

            registeredInterpolationCommandLists[currentBackBufferIndex] = registeredCommands;

            SafeRelease(currentBackBuffer);
        }
    }

    LeaveCriticalSection(&criticalSection);

    return dx12CommandList;
}


HRESULT STDMETHODCALLTYPE FrameInterpolationSwapChainDX12Stable::QueryInterface(REFIID riid, void** ppvObject)
{

    const GUID guidReplacements[] = {
        IID_IUnknown,
        IID_IDXGIObject,
        IID_IDXGIDeviceSubObject,
        IID_IDXGISwapChain,
        IID_IDXGISwapChain1,
        IID_IDXGISwapChain2,
        IID_IDXGISwapChain3,
        IID_IDXGISwapChain4,
        IID_IFrameInterpolationSwapChainDX12
    };

    for (auto guid : guidReplacements)
    {
        if (IsEqualGUID(riid, guid) == TRUE)
        {
            AddRef();
            *ppvObject = this;
            return S_OK;
        }
    }

    return E_NOINTERFACE;
}

// EVOLUTION-593: what the rest of the program sees of this folder
namespace EvoSwapchain
{
HRESULT Create(IDXGIFactory* factory, ID3D12CommandQueue* queue, HWND hwnd, const DXGI_SWAP_CHAIN_DESC1* desc,
               const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen, uint32_t capacity, IDXGISwapChain4** out)
{
    evoCapacity = std::clamp<uint32_t>(capacity, 1, EVO_MAX_GENERATED);
    evoLast = 0;
    FfxSwapchain made = nullptr;
    const FfxErrorCode result = ffxCreateFrameinterpolationSwapchainForHwndDX12(hwnd, desc, fullscreen, queue, factory, made);
    if (result != FFX_OK || made == nullptr)
        return result == FFX_ERROR_ACCESS_DENIED ? E_ACCESSDENIED : E_FAIL;
    *out = ffxGetDX12SwapchainPtr(made);
    return S_OK;
}

HRESULT Create(IDXGIFactory* factory, ID3D12CommandQueue* queue, const DXGI_SWAP_CHAIN_DESC* desc, uint32_t capacity, IDXGISwapChain4** out)
{
    evoCapacity = std::clamp<uint32_t>(capacity, 1, EVO_MAX_GENERATED);
    evoLast = 0;
    FfxSwapchain made = nullptr;
    const FfxErrorCode result = ffxCreateFrameinterpolationSwapchainDX12(desc, queue, factory, made);
    if (result != FFX_OK || made == nullptr)
        return result == FFX_ERROR_ACCESS_DENIED ? E_ACCESSDENIED : E_FAIL;
    *out = ffxGetDX12SwapchainPtr(made);
    return S_OK;
}

void SetGenerated(uint32_t count) { evoGenerated = std::clamp<uint32_t>(count, 1, EVO_MAX_GENERATED); }
uint32_t LastGenerated() { return evoLast; }
void SetTarget(double fps)
{
    // At the screen's own rate, or about it, two clocks that never agree would give a stutter now and then, and frames queued
    // up when ours is the faster: a hair under it there is one repeated every half a minute, and nothing queued
    static double screen = 0;
    static uint64_t looked = 0;
    if (const uint64_t now = GetTickCount64(); fps > 0 && (looked == 0 || now - looked > 2000))
    {
        looked = now;
        DWM_TIMING_INFO info {};
        info.cbSize = sizeof(info);
        if (SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &info)) && info.rateRefresh.uiDenominator != 0)
            screen = double(info.rateRefresh.uiNumerator) / info.rateRefresh.uiDenominator;
    }
    // What was counted, when it is sensible: 60 for Windows may be 59 or 59.94, which matters
    const double counted = ScreenRate;
    const double rate = counted > 0 && std::abs(counted - screen) < 0.03 * screen ? counted : screen;
    if (fps > 0 && rate > 0 && fps > rate * 0.98 && (Vsync || fps < rate * 1.02)) // with V-Sync, never more than it can show
    {
        fps = rate * 0.9995;
        if (Vsync)
        {
            if (rate != counted) // not known yet: rather a little short, too many is what does harm
                fps *= 0.985;
            fps *= 1 - 0.0008 * std::clamp(Late * 1000 - 2, 0.0, 12.0); // still too many: they are getting late
        }
    }
    TargetFps = fps;
}
Pace Pacing()
{
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    double gaps[256];
    int count = 0;
    double sum = 0;
    for (const auto& gap : evoGaps)
        if (const int64_t ticks = gap; ticks > 0)
            sum += gaps[count++] = 1000.0 * ticks / frequency.QuadPart;
    if (count < 32)
        return {};
    std::sort(gaps, gaps + count);
    return { sum / count, gaps[count / 20], gaps[count - 1 - count / 20] };
}
void RegisterUi(IDXGISwapChain4* swapChain, const void* resource, uint32_t flags)
{
    ffxRegisterFrameinterpolationUiResourceDX12(ffxGetSwapchainDX12(swapChain), *static_cast<const FfxApiResource*>(resource), flags);
}
void SetFramePacing(IDXGISwapChain4* swapChain, void* tuning)
{
    ffxConfigureFrameInterpolationSwapchainDX12(ffxGetSwapchainDX12(swapChain), FFX_FI_SWAPCHAIN_CONFIGURE_KEY_FRAMEPACINGTUNING, tuning);
}
} // namespace EvoSwapchain
