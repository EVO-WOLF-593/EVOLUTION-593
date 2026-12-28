#include "pch.h"
#include "EvoFlow_Dx12.h"

#include <State.h>
#include "precompile/EvoFlowDown_Shader.h"
#include "precompile/EvoFlowLevel_Shader.h"
#include "precompile/EvoHudPool_Shader.h"
#include "precompile/EvoHudAmong_Shader.h"
#include "precompile/EvoHudZone_Shader.h"
#include "precompile/EvoShadeSum_Shader.h"
#include "precompile/EvoShadeSolve_Shader.h"
#include "precompile/EvoField_Shader.h"
#include "precompile/EvoMend_Shader.h"

static constexpr D3D12_RESOURCE_STATES kRead = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
static constexpr D3D12_RESOURCE_STATES kWrite = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

// ---- One pass ---------------------------------------------------------------------------------------------------------
EvoFlowPass_Dx12::EvoFlowPass_Dx12(std::string name, ID3D12Device* device, const void* bytecode, size_t size) : Shader_Dx12(name, device)
{
    if (device == nullptr)
        return;

    D3D12_STATIC_SAMPLER_DESC sampler = {};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    sampler.ShaderRegister = 0;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    if (!SetupRootSignature(device, 4, 1, 1, 0, 0, 1, &sampler) ||
        !CreateComputePipeline(device, &_pipelineState, bytecode, size, nullptr))
    {
        LOG_ERROR("[{}] EVOLUTION-593 flow pass could not be created", _name);
        return;
    }
    _init = InitHeaps(device, _heaps, kHeaps);
}

EvoFlowPass_Dx12::~EvoFlowPass_Dx12()
{
    if (State::Instance().isShuttingDown)
        return;
    for (auto& h : _heaps)
        h.ReleaseHeaps();
}

void EvoFlowPass_Dx12::CreateView(ID3D12Resource* r, DXGI_FORMAT f, D3D12_CPU_DESCRIPTOR_HANDLE h)
{
    if (f == DXGI_FORMAT_UNKNOWN) // the resource's own format, typeless ones translated
    {
        CreateShaderResourceView(_device, r, h);
        return;
    }
    D3D12_SHADER_RESOURCE_VIEW_DESC d {};
    d.Format = f;
    d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    d.Texture2D.MipLevels = 1;
    _device->CreateShaderResourceView(r, &d, h);
}

void EvoFlowPass_Dx12::CreateUav(ID3D12Resource* r, DXGI_FORMAT f, D3D12_CPU_DESCRIPTOR_HANDLE h)
{
    if (f == DXGI_FORMAT_UNKNOWN) // the resource's own format
    {
        CreateUnorderedAccessView(_device, r, h, 0);
        return;
    }
    D3D12_UNORDERED_ACCESS_VIEW_DESC d {};
    d.Format = f;
    d.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    _device->CreateUnorderedAccessView(r, nullptr, &d, h);
}

// ---- The flow ---------------------------------------------------------------------------------------------------------
struct alignas(256) DownConstants
{
    float w, h, isColour, pad;
};

struct alignas(256) LevelConstants
{
    float w, h, seedW, seedH, mvTexW, mvTexH, mvAreaW, mvAreaH, mvScaleX, mvScaleY, radius, hasSeed, hasGame, p0, p1, p2;
};

EvoFlow_Dx12::EvoFlow_Dx12(ID3D12Device* device) : _device(device)
{
    _down = new EvoFlowPass_Dx12("EvoFlowDown", device, EvoFlowDown_cso, sizeof(EvoFlowDown_cso));
    _level = new EvoFlowPass_Dx12("EvoFlowLevel", device, EvoFlowLevel_cso, sizeof(EvoFlowLevel_cso));
    _pool = new EvoFlowPass_Dx12("EvoHudPool", device, EvoHudPool_cso, sizeof(EvoHudPool_cso));
    _among = new EvoFlowPass_Dx12("EvoHudAmong", device, EvoHudAmong_cso, sizeof(EvoHudAmong_cso));
    _mend = new EvoFlowPass_Dx12("EvoMend", device, EvoMend_cso, sizeof(EvoMend_cso));
    _zonePass = new EvoFlowPass_Dx12("EvoHudZone", device, EvoHudZone_cso, sizeof(EvoHudZone_cso));
    _shadeClear = new EvoFlowPass_Dx12("EvoShadeClear", device, EvoFieldClear_cso, sizeof(EvoFieldClear_cso));
    _shadeSum = new EvoFlowPass_Dx12("EvoShadeSum", device, EvoShadeSum_cso, sizeof(EvoShadeSum_cso));
    _shadeSolve = new EvoFlowPass_Dx12("EvoShadeSolve", device, EvoShadeSolve_cso, sizeof(EvoShadeSolve_cso));
}

struct alignas(256) PoolConstants
{
    float w, h, srcW, srcH, valid, p0, p1, p2;
};

ID3D12Resource* EvoFlow_Dx12::HudBlocks(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* hud, bool valid, uint32_t width,
                                        uint32_t height, uint32_t* blocksW, uint32_t* blocksH, bool useZone)
{
    if (!PoolInit() || cmdList == nullptr || hud == nullptr)
        return nullptr;
    const uint32_t w = (width + 7) / 8, h = (height + 7) / 8;
    auto before = _blocks;
    if (!EvoFlowPass_Dx12::MakeTexture(_device, hud, kWrite, &_blocks, w, h, DXGI_FORMAT_R16_FLOAT))
        return nullptr;
    if (_blocks != before)
        _blocksState = kWrite, _blocks->SetName(L"EvoFg_HudBlocks");
    before = _hudOnly;
    if (!EvoFlowPass_Dx12::MakeTexture(_device, hud, kWrite, &_hudOnly, w, h, DXGI_FORMAT_R16_FLOAT))
        return nullptr;
    if (_hudOnly != before)
        _hudOnlyState = kWrite, _hudOnly->SetName(L"EvoFg_HudOnly");
    To(cmdList, _blocks, _blocksState, kWrite);
    To(cmdList, _hudOnly, _hudOnlyState, kWrite);
    ID3D12Resource* srvs[4] = { hud, nullptr, nullptr, nullptr };
    DXGI_FORMAT formats[4] = { DXGI_FORMAT_R16G16_FLOAT, DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_R16_FLOAT }; // the memory holds two numbers (phase 2.3)
    PoolConstants k { (float) w, (float) h, (float) width, (float) height, valid ? 1.0f : 0.0f, 0, 0, 0 };
    if (useZone && _zoneValid)
        k.p0 = 1.0f, srvs[1] = _zone[_zoneRead];
    if (!_pool->Run(cmdList, srvs, formats, _hudOnly, DXGI_FORMAT_R16_FLOAT, k, (w + 15) / 16, (h + 15) / 16))
        return nullptr;
    To(cmdList, _hudOnly, _hudOnlyState, kRead);
    srvs[0] = _hudOnly;
    formats[0] = DXGI_FORMAT_R16_FLOAT;
    if (!_among->Run(cmdList, srvs, formats, _blocks, DXGI_FORMAT_R16_FLOAT, k, (w + 15) / 16, (h + 15) / 16))
        return nullptr;
    To(cmdList, _blocks, _blocksState, kRead);
    *blocksW = w, *blocksH = h;
    return _blocks;
}

EvoFlow_Dx12::~EvoFlow_Dx12()
{
    delete _down;
    delete _level;
    delete _pool;
    delete _among;
    delete _zonePass;
    delete _mend;
    delete _shadeClear;
    delete _shadeSum;
    delete _shadeSolve;
    if (State::Instance().isShuttingDown)
        return;
    DeferredRelease::Release(_blocks);
    DeferredRelease::Release(_hudOnly);
    DeferredRelease::Release(_mended);
    DeferredRelease::Release(_sums);
    DeferredRelease::Release(_shade[0]);
    DeferredRelease::Release(_shade[1]);
    DeferredRelease::Release(_zone[0]);
    DeferredRelease::Release(_zone[1]);
    for (int l = 0; l < kLevels; l++)
    {
        DeferredRelease::Release(_pyramid[0][l]);
        DeferredRelease::Release(_pyramid[1][l]);
        DeferredRelease::Release(_flow[l]);
    }
}

void EvoFlow_Dx12::To(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* r, D3D12_RESOURCE_STATES& state, D3D12_RESOURCE_STATES want)
{
    if (state == want || r == nullptr)
        return;
    D3D12_RESOURCE_BARRIER b = {};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = r;
    b.Transition.StateBefore = state;
    b.Transition.StateAfter = want;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    cmdList->ResourceBarrier(1, &b);
    state = want;
}

// The textures of the three levels, for this output size; new ones forget the previous pyramid
bool EvoFlow_Dx12::Ensure(uint32_t width, uint32_t height)
{
    uint32_t w = (width + 1) / 2, h = (height + 1) / 2;
    for (int l = 0; l < kLevels; l++)
    {
        _w[l] = w, _h[l] = h;
        w = (w + 1) / 2, h = (h + 1) / 2;
    }
    return true;
}

bool EvoFlow_Dx12::Pyramid(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* colour, int set)
{
    for (int l = 0; l < kLevels; l++)
    {
        To(cmdList, _pyramid[set][l], _pyramidState[set][l], kWrite);
        ID3D12Resource* src = l == 0 ? colour : _pyramid[set][l - 1];
        const DXGI_FORMAT srcFormat = l == 0 ? DXGI_FORMAT_UNKNOWN : DXGI_FORMAT_R16_FLOAT;
        ID3D12Resource* srvs[4] = { src, nullptr, nullptr, nullptr };
        const DXGI_FORMAT formats[4] = { srcFormat, srcFormat, srcFormat, srcFormat };
        DownConstants k { (float) _w[l], (float) _h[l], l == 0 ? 1.0f : 0.0f, 0 };
        if (!_down->Run(cmdList, srvs, formats, _pyramid[set][l], DXGI_FORMAT_R16_FLOAT, k, (_w[l] + 15) / 16, (_h[l] + 15) / 16))
            return false;
        To(cmdList, _pyramid[set][l], _pyramidState[set][l], kRead);
    }
    return true;
}

ID3D12Resource* EvoFlow_Dx12::Run(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* previous, ID3D12Resource* current,
                                  bool previousIsLast, const Motion& given, uint32_t width, uint32_t height)
{
    Motion motion = given;
    _mendedNow = false;
    if (!IsInit() || cmdList == nullptr || previous == nullptr || current == nullptr || motion.resource == nullptr)
        return nullptr;

    // Textures for this size (created from the colour copy, which has the right heap; only size and format change)
    Ensure(width, height);
    bool fresh = false;
    for (int l = 0; l < kLevels; l++)
    {
        for (int s = 0; s < 2; s++)
        {
            auto before = _pyramid[s][l];
            if (!EvoFlowPass_Dx12::MakeTexture(_device, current, kWrite, &_pyramid[s][l], _w[l], _h[l], DXGI_FORMAT_R16_FLOAT))
                return nullptr;
            if (_pyramid[s][l] != before)
                _pyramidState[s][l] = kWrite, fresh = true, _pyramid[s][l]->SetName(L"EvoFlow_Pyramid");
        }
        auto before = _flow[l];
        if (!EvoFlowPass_Dx12::MakeTexture(_device, current, kWrite, &_flow[l], _w[l], _h[l], DXGI_FORMAT_R16G16_FLOAT))
            return nullptr;
        if (_flow[l] != before)
            _flowState[l] = kWrite, _flow[l]->SetName(L"EvoFlow_Flow");
    }

    // This frame's pyramid in the other set; the previous one is kept when it is that of 'previous'
    _cur = 1 - _cur;
    if (!Pyramid(cmdList, current, _cur))
        return nullptr;
    if (fresh || !previousIsLast || !_havePrevious)
    {
        if (!Pyramid(cmdList, previous, 1 - _cur))
            return nullptr;
    }
    _havePrevious = true;

    // The flow, coarse to fine: searches of 4, 2 and 1 texels around the best start
    const float radii[kLevels] = { 1.0f, 2.0f, 4.0f };
    const auto mvDesc = motion.resource->GetDesc();
    for (int l = kLevels - 1; l >= 0; l--)
    {
        To(cmdList, _flow[l], _flowState[l], kWrite);
        ID3D12Resource* srvs[4] = { _pyramid[_cur][l], _pyramid[1 - _cur][l], l + 1 < kLevels ? _flow[l + 1] : _pyramid[_cur][l],
                                    motion.resource };
        const DXGI_FORMAT formats[4] = { DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_R16_FLOAT,
                                         l + 1 < kLevels ? DXGI_FORMAT_R16G16_FLOAT : DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_UNKNOWN };
        LevelConstants k {};
        k.w = (float) _w[l], k.h = (float) _h[l];
        k.seedW = l + 1 < kLevels ? (float) _w[l + 1] : 1.0f;
        k.seedH = l + 1 < kLevels ? (float) _h[l + 1] : 1.0f;
        k.mvTexW = (float) mvDesc.Width, k.mvTexH = (float) mvDesc.Height;
        k.mvAreaW = motion.areaW > 0 ? motion.areaW : (float) mvDesc.Width;
        k.mvAreaH = motion.areaH > 0 ? motion.areaH : (float) mvDesc.Height;
        k.mvScaleX = motion.scaleX, k.mvScaleY = motion.scaleY;
        k.radius = radii[l];
        k.hasSeed = l + 1 < kLevels ? 1.0f : 0.0f;
        k.hasGame = 1.0f;
        if (!_level->Run(cmdList, srvs, formats, _flow[l], DXGI_FORMAT_R16G16_FLOAT, k, (_w[l] + 15) / 16, (_h[l] + 15) / 16))
            return nullptr;
        To(cmdList, _flow[l], _flowState[l], kRead);
    }
    if (motion.guessed && Mend(cmdList, current, motion))
    {
        const auto desc = _mended->GetDesc(); // everything from here on takes it for the game's
        motion.resource = _mended;
        motion.texW = motion.areaW = (float) desc.Width, motion.texH = motion.areaH = (float) desc.Height;
        motion.scaleX = motion.scaleY = 1;
        _mendedNow = true;
    }
    LearnShade(cmdList, current, motion);
    LearnZone(cmdList, current, motion, width, height);
    return _flow[0];
}

// The motion a game didn't give, tried on the picture and mended where it doesn't fit (EvoFlow.hlsl EVO_PASS_MEND)
bool EvoFlow_Dx12::Mend(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* like, const Motion& motion)
{
    if (_mend == nullptr || !_mend->IsInit())
        return false;
    const auto mvDesc = motion.resource->GetDesc();
    LevelConstants k {};
    k.mvTexW = (float) mvDesc.Width, k.mvTexH = (float) mvDesc.Height;
    k.mvAreaW = motion.areaW > 0 ? motion.areaW : k.mvTexW;
    k.mvAreaH = motion.areaH > 0 ? motion.areaH : k.mvTexH;
    k.mvScaleX = motion.scaleX, k.mvScaleY = motion.scaleY;
    const uint32_t w = (uint32_t) k.mvAreaW, h = (uint32_t) k.mvAreaH;
    auto before = _mended;
    if (w == 0 || h == 0 || !EvoFlowPass_Dx12::MakeTexture(_device, like, kWrite, &_mended, w, h, DXGI_FORMAT_R32G32_FLOAT))
        return false;
    if (_mended != before)
        _mendedState = kWrite, _mended->SetName(L"EvoFlow_Mended");
    To(cmdList, _mended, _mendedState, kWrite);
    k.w = (float) w, k.h = (float) h, k.seedW = (float) _w[0], k.seedH = (float) _h[0];
    ID3D12Resource* srvs[4] = { _pyramid[_cur][0], _pyramid[1 - _cur][0], _flow[0], motion.resource };
    const DXGI_FORMAT formats[4] = { DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_R16G16_FLOAT, DXGI_FORMAT_UNKNOWN };
    if (!_mend->Run(cmdList, srvs, formats, _mended, DXGI_FORMAT_R32G32_FLOAT, k, (w + 31) / 32, (h + 31) / 32))
        return false;
    To(cmdList, _mended, _mendedState, kRead);
    return true;
}

// How the game darkens the picture towards its corners, a little better known each frame (EvoFlow.hlsl)
bool EvoFlow_Dx12::LearnShade(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* like, const Motion& motion)
{
    if (!_shadeClear->IsInit() || !_shadeSum->IsInit() || !_shadeSolve->IsInit())
        return false;
    auto before = _sums;
    if (!EvoFlowPass_Dx12::MakeTexture(_device, like, kWrite, &_sums, 80, 1, DXGI_FORMAT_R32_UINT))
        return false;
    if (_sums != before)
        _sumsState = kWrite, _sums->SetName(L"EvoShade_Sums");
    for (int i = 0; i < 2; i++)
    {
        before = _shade[i];
        if (!EvoFlowPass_Dx12::MakeTexture(_device, like, kWrite, &_shade[i], 16, 1, DXGI_FORMAT_R32_FLOAT))
            return false;
        if (_shade[i] != before)
            _shadeState[i] = kWrite, _shadeValid = false, _shade[i]->SetName(L"EvoShade_State");
    }
    constexpr int l = kLevels - 1;
    ID3D12Resource *old = _shade[_shadeRead], *now = _shade[1 - _shadeRead];
    To(cmdList, old, _shadeState[_shadeRead], kRead);
    To(cmdList, now, _shadeState[1 - _shadeRead], kWrite);
    To(cmdList, _sums, _sumsState, kWrite);

    const auto mvDesc = motion.resource->GetDesc();
    LevelConstants k {};
    k.w = (float) _w[l], k.h = (float) _h[l], k.seedW = 1, k.seedH = 1;
    k.mvTexW = (float) mvDesc.Width, k.mvTexH = (float) mvDesc.Height;
    k.mvAreaW = motion.areaW > 0 ? motion.areaW : (float) mvDesc.Width;
    k.mvAreaH = motion.areaH > 0 ? motion.areaH : (float) mvDesc.Height;
    k.mvScaleX = motion.scaleX, k.mvScaleY = motion.scaleY;
    k.hasSeed = _shadeValid ? 1.0f : 0.0f; // HasState in the shader

    const DXGI_FORMAT F16 = DXGI_FORMAT_R16_FLOAT, F32 = DXGI_FORMAT_R32_FLOAT;
    ID3D12Resource* sumSrvs[4] = { _pyramid[_cur][l], _pyramid[1 - _cur][l], old, motion.resource };
    const DXGI_FORMAT sumFormats[4] = { F16, F16, F32, DXGI_FORMAT_UNKNOWN };
    if (!_shadeClear->Run(cmdList, sumSrvs, sumFormats, _sums, DXGI_FORMAT_R32_UINT, k, 5, 1)) // 16 sums and 64 votes
        return false;
    const auto wait = CD3DX12_RESOURCE_BARRIER::UAV(_sums);
    cmdList->ResourceBarrier(1, &wait);
    if (!_shadeSum->Run(cmdList, sumSrvs, sumFormats, _sums, DXGI_FORMAT_R32_UINT, k, (_w[l] + 15) / 16, (_h[l] + 15) / 16))
        return false;
    To(cmdList, _sums, _sumsState, kRead);
    ID3D12Resource* solveSrvs[4] = { _sums, old, nullptr, nullptr };
    const DXGI_FORMAT solveFormats[4] = { DXGI_FORMAT_R32_UINT, F32, F32, F32 };
    if (!_shadeSolve->Run(cmdList, solveSrvs, solveFormats, now, F32, k, 1, 1))
        return false;
    To(cmdList, now, _shadeState[1 - _shadeRead], kRead);
    _shadeRead = 1 - _shadeRead;
    _shadeValid = true;
    return true;
}

// Which blocks of the screen show the world and which the HUD, learnt while the camera turns (EvoFlow.hlsl EVO_PASS_HUDZONE)
bool EvoFlow_Dx12::LearnZone(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* like, const Motion& motion, uint32_t width, uint32_t height)
{
    if (_zonePass == nullptr || !_zonePass->IsInit())
        return false;
    const uint32_t w = (width + 7) / 8, h = (height + 7) / 8;
    for (int i = 0; i < 2; i++)
    {
        auto before = _zone[i];
        if (!EvoFlowPass_Dx12::MakeTexture(_device, like, kWrite, &_zone[i], w, h, DXGI_FORMAT_R16_FLOAT))
        {
            _zoneValid = false;
            return false;
        }
        if (_zone[i] != before)
            _zoneState[i] = kWrite, _zoneValid = false, _zone[i]->SetName(L"EvoFg_HudZone");
    }
    ID3D12Resource *old = _zone[_zoneRead], *now = _zone[1 - _zoneRead];
    To(cmdList, old, _zoneState[_zoneRead], kRead);
    To(cmdList, now, _zoneState[1 - _zoneRead], kWrite);
    const auto mvDesc = motion.resource->GetDesc();
    LevelConstants k {};
    k.w = (float) w, k.h = (float) h, k.seedW = (float) width, k.seedH = (float) height;
    k.mvTexW = (float) mvDesc.Width, k.mvTexH = (float) mvDesc.Height;
    k.mvAreaW = motion.areaW > 0 ? motion.areaW : (float) mvDesc.Width;
    k.mvAreaH = motion.areaH > 0 ? motion.areaH : (float) mvDesc.Height;
    k.mvScaleX = motion.scaleX, k.mvScaleY = motion.scaleY;
    k.hasSeed = _zoneValid ? 1.0f : 0.0f; // HasState in the shader
    ID3D12Resource* srvs[4] = { _pyramid[_cur][1], _pyramid[1 - _cur][1], old, motion.resource };
    const DXGI_FORMAT formats[4] = { DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_UNKNOWN };
    if (!_zonePass->Run(cmdList, srvs, formats, now, DXGI_FORMAT_R16_FLOAT, k, (w + 15) / 16, (h + 15) / 16))
        return false;
    To(cmdList, now, _zoneState[1 - _zoneRead], kRead);
    _zoneRead = 1 - _zoneRead;
    _zoneValid = true;
    return true;
}

// ---- The motion field -------------------------------------------------------------------------------------------------
struct alignas(256) FieldConstants
{
    float w, h, mvTexW, mvTexH, scaleX, scaleY, depthTexW, depthTexH, depthAreaW, depthAreaH, t, inverted;
};

static void Turn(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* r, D3D12_RESOURCE_STATES& state, D3D12_RESOURCE_STATES want)
{
    if (state == want || r == nullptr)
        return;
    const auto b = CD3DX12_RESOURCE_BARRIER::Transition(r, state, want);
    cmdList->ResourceBarrier(1, &b);
    state = want;
}

EvoField_Dx12::EvoField_Dx12(ID3D12Device* device) : _device(device)
{
    _pass[0] = new EvoFlowPass_Dx12("EvoFieldClear", device, EvoFieldClear_cso, sizeof(EvoFieldClear_cso));
    _pass[1] = new EvoFlowPass_Dx12("EvoFieldNear", device, EvoFieldNear_cso, sizeof(EvoFieldNear_cso));
    _pass[2] = new EvoFlowPass_Dx12("EvoFieldMotion", device, EvoFieldMotion_cso, sizeof(EvoFieldMotion_cso));
    _pass[3] = new EvoFlowPass_Dx12("EvoFieldFill", device, EvoFieldFill_cso, sizeof(EvoFieldFill_cso));
    _pass[4] = new EvoFlowPass_Dx12("EvoFieldKeep", device, EvoFieldKeep_cso, sizeof(EvoFieldKeep_cso));
}

EvoField_Dx12::~EvoField_Dx12()
{
    for (auto* p : _pass)
        delete p;
    if (State::Instance().isShuttingDown)
        return;
    DeferredRelease::Release(_grid);
    DeferredRelease::Release(_carried);
    DeferredRelease::Release(_field);
    DeferredRelease::Release(_kept);
}

bool EvoField_Dx12::IsInit() const
{
    for (auto* p : _pass)
        if (p == nullptr || !p->IsInit())
            return false;
    return true;
}

bool EvoField_Dx12::Dispatch(ID3D12GraphicsCommandList* cmdList, int pass, const Input& in, ID3D12Resource* out, DXGI_FORMAT format,
                             uint32_t w, uint32_t h)
{
    // Only what is readable now is bound; the rest stays unread (the motion again)
    ID3D12Resource* srvs[4] = { in.motion, in.depth, _gridState == kRead ? _grid : nullptr, _carriedState == kRead ? _carried : nullptr };
    const DXGI_FORMAT formats[4] = { DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_R32_UINT, DXGI_FORMAT_R32G32B32A32_FLOAT };
    FieldConstants k { in.areaW, in.areaH, in.mvTexW, in.mvTexH, in.scaleX, in.scaleY, in.depthTexW, in.depthTexH,
                       in.depthAreaW, in.depthAreaH, in.t, in.invertedDepth ? 1.0f : 0.0f };
    return _pass[pass]->Run(cmdList, srvs, formats, out, format, k, (w + 15) / 16, (h + 15) / 16);
}

ID3D12Resource* EvoField_Dx12::Run(ID3D12GraphicsCommandList* cmdList, const Input& in)
{
    if (!IsInit() || cmdList == nullptr || in.motion == nullptr || in.depth == nullptr)
        return nullptr;
    const uint32_t w = (uint32_t) in.areaW, h = (uint32_t) in.areaH;
    const auto make = [&](ID3D12Resource** r, D3D12_RESOURCE_STATES& state, DXGI_FORMAT format, const wchar_t* name)
    {
        auto before = *r;
        if (!EvoFlowPass_Dx12::MakeTexture(_device, in.motion, kWrite, r, w, h, format))
            return false;
        if (*r != before)
            state = kWrite, (*r)->SetName(name);
        Turn(cmdList, *r, state, kWrite);
        return true;
    };
    if (w == 0 || h == 0 || !make(&_grid, _gridState, DXGI_FORMAT_R32_UINT, L"EvoField_Near") ||
        !make(&_carried, _carriedState, DXGI_FORMAT_R32G32B32A32_FLOAT, L"EvoField_Carried") ||
        !make(&_field, _fieldState, DXGI_FORMAT_R32G32B32A32_FLOAT, L"EvoField_Field"))
        return nullptr;

    if (!Dispatch(cmdList, 0, in, _grid, DXGI_FORMAT_R32_UINT, w, h))
        return nullptr;
    const auto wait = CD3DX12_RESOURCE_BARRIER::UAV(_grid);
    cmdList->ResourceBarrier(1, &wait);
    if (!Dispatch(cmdList, 1, in, _grid, DXGI_FORMAT_R32_UINT, w, h))
        return nullptr;
    Turn(cmdList, _grid, _gridState, kRead);
    if (!Dispatch(cmdList, 2, in, _carried, DXGI_FORMAT_R32G32B32A32_FLOAT, w, h))
        return nullptr;
    Turn(cmdList, _carried, _carriedState, kRead);
    if (!Dispatch(cmdList, 3, in, _field, DXGI_FORMAT_R32G32B32A32_FLOAT, w, h))
        return nullptr;
    Turn(cmdList, _field, _fieldState, kRead);
    return _field;
}

ID3D12Resource* EvoField_Dx12::PreviousDepth(const Input& in, uint64_t frameId) const
{
    const auto& k = _keptInput;
    return _keptValid && _kept != nullptr && _keptFrame + 1 == frameId && k.depthTexW == in.depthTexW && k.depthTexH == in.depthTexH &&
                   k.depthAreaW == in.depthAreaW && k.depthAreaH == in.depthAreaH && k.invertedDepth == in.invertedDepth
               ? _kept
               : nullptr;
}

bool EvoField_Dx12::Keep(ID3D12GraphicsCommandList* cmdList, const Input& in, uint64_t frameId)
{
    _keptValid = false;
    if (!IsInit() || cmdList == nullptr || in.depth == nullptr || in.motion == nullptr)
        return false;
    const uint32_t w = (uint32_t) in.depthTexW, h = (uint32_t) in.depthTexH;
    auto before = _kept;
    if (w == 0 || h == 0 || !EvoFlowPass_Dx12::MakeTexture(_device, in.motion, kWrite, &_kept, w, h, DXGI_FORMAT_R32_FLOAT))
        return false;
    if (_kept != before)
        _keptState = kWrite, _kept->SetName(L"EvoField_PreviousDepth");
    Turn(cmdList, _kept, _keptState, kWrite);
    if (!Dispatch(cmdList, 4, in, _kept, DXGI_FORMAT_R32_FLOAT, w, h))
        return false;
    Turn(cmdList, _kept, _keptState, kRead);
    _keptInput = in;
    _keptFrame = frameId;
    return _keptValid = true;
}
