#include "pch.h"
#include "EvoFg_Dx12.h"

#include <State.h>
#include <misc/EvoFluidez.h>
#include "precompile/EvoFg_Shader.h"
#include "precompile/EvoClean_Shader.h"

// Between dispatches: _previous is readable (NON_PIXEL_SHADER_RESOURCE), _current and _present wait for a copy
// (COPY_DEST). Each dispatch copies this frame in, generates, then _current becomes the next dispatch's _previous.
static constexpr D3D12_RESOURCE_STATES kRead = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
static constexpr D3D12_RESOURCE_STATES kWait = D3D12_RESOURCE_STATE_COPY_DEST;

void EvoFg_Dx12::Barrier(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* resource, D3D12_RESOURCE_STATES before,
                         D3D12_RESOURCE_STATES after)
{
    if (before == after || resource == nullptr)
        return;

    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    cmdList->ResourceBarrier(1, &barrier);
}

// A copy of 'from' in a texture of ours, left readable by the shader
bool EvoFg_Dx12::Copy(ID3D12GraphicsCommandList* cmdList, const Input& from, ID3D12Resource** to, const wchar_t* name)
{
    auto before = *to;
    if (!Shader_Dx12::CreateBufferResource(_device, from.resource, kWait, to, D3D12_RESOURCE_FLAG_NONE))
        return false;
    if (*to != before)
        (*to)->SetName(name);

    Barrier(cmdList, from.resource, from.state, D3D12_RESOURCE_STATE_COPY_SOURCE);
    cmdList->CopyResource(*to, from.resource);
    Barrier(cmdList, from.resource, D3D12_RESOURCE_STATE_COPY_SOURCE, from.state);
    Barrier(cmdList, *to, kWait, kRead);
    return true;
}

// A frame that couldn't be finished leaves the copies half way, in states the next one doesn't expect: new ones are made
void EvoFg_Dx12::StartAgain()
{
    DeferredRelease::Release(_previous);
    DeferredRelease::Release(_current);
    DeferredRelease::Release(_present);
    _previousValid = false;
}

bool EvoFg_Dx12::Dispatch(ID3D12GraphicsCommandList* cmdList, const Frame& given, const Input* outputs, uint32_t count, const float* phases)
{
    Frame frame = given; // its motion may be mended below; the given one keeps its state
    // One generated frame (x2), or several evenly spaced between the previous frame and this one (x3 and up, phase 5)
    if (!_init || cmdList == nullptr || frame.present.resource == nullptr || frame.motion.resource == nullptr ||
        outputs == nullptr || outputs[0].resource == nullptr || count > kMaxGenerated)
        return false;
    for (uint32_t n = 0; n < count; n++)
        if (outputs[n].resource == nullptr)
            return false;

    if (auto queue = State::Instance().currentCommandQueue; queue != nullptr && GpuTime != nullptr)
        if (const auto ms = GpuTime->ReadGpuTime(queue); ms.has_value() && *ms < 1000.0)
            GpuMs = *ms;
    ScopedGpuTime_Dx12 scopedGpuTime(GpuTime.get(), cmdList);

    bool hudless = frame.hudless.resource != nullptr;
    if (hudless)
    {
        Barrier(cmdList, frame.hudless.resource, frame.hudless.state, D3D12_RESOURCE_STATE_COPY_SOURCE);
        Barrier(cmdList, frame.present.resource, frame.present.state, D3D12_RESOURCE_STATE_COPY_SOURCE);
        hudless = _match.Check(_device, cmdList, frame.hudless.resource, frame.present.resource);
        Barrier(cmdList, frame.present.resource, D3D12_RESOURCE_STATE_COPY_SOURCE, frame.present.state);
        Barrier(cmdList, frame.hudless.resource, D3D12_RESOURCE_STATE_COPY_SOURCE, frame.hudless.state);
        HudlessState = hudless ? 1 : 3;
    }
    const Input& base = hudless ? frame.hudless : frame.present;

    // This frame in: its base (HUD-less when there is one) and the presented image
    if (!Copy(cmdList, base, &_current, L"EvoFg_Current") || !Copy(cmdList, frame.present, &_present, L"EvoFg_Present"))
    {
        StartAgain();
        return false;
    }

    // Nothing to blend with: first frame, a jump in the frame ids, a reset, a change of size or of HUD-less source
    bool reset = frame.reset || !_previousValid || _previous == nullptr || frame.frameId != _lastFrameId + 1 ||
                 hudless != _previousHudless;
    if (!reset)
    {
        const auto a = _previous->GetDesc(), b = _current->GetDesc();
        reset = a.Width != b.Width || a.Height != b.Height || a.Format != b.Format;
    }
    if (reset && count > 0)
        EvoFluidez::Again++;

    const auto outDesc = outputs[0].resource->GetDesc();
    auto mvDesc = frame.motion.resource->GetDesc();

    // The HUD memory follows the output's size; a new one starts empty
    for (int h = 0; h < 2; h++)
    {
        auto before = _hud[h];
        if (!Shader_Dx12::CreateBufferResource(_device, outputs[0].resource, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, &_hud[h],
                                               D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, outDesc.Width, outDesc.Height,
                                               DXGI_FORMAT_R16G16_FLOAT))
        {
            StartAgain();
            return false;
        }
        if (_hud[h] != before)
        {
            _hud[h]->SetName(L"EvoFg_HudMemory");
            _hudState[h] = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            _hudValid = false;
        }
    }
    if (hudless) // nothing to remember: only this frame's marks for the cleaning are kept there (phase 2.7)
        _hudValid = false;
    Barrier(cmdList, _hud[_hudRead], _hudState[_hudRead], kRead);
    _hudState[_hudRead] = kRead;
    Barrier(cmdList, _hud[1 - _hudRead], _hudState[1 - _hudRead], D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    _hudState[1 - _hudRead] = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

    const bool hasDepth = frame.depth.resource != nullptr;
    Barrier(cmdList, frame.motion.resource, frame.motion.state, kRead);
    if (hasDepth)
        Barrier(cmdList, frame.depth.resource, frame.depth.state, kRead);
    for (uint32_t n = 0; n < count; n++)
        Barrier(cmdList, outputs[n].resource, outputs[n].state, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

    // The optical flow between the previous frame and this one (phase 4), before the generator
    ID3D12Resource* flow = nullptr;
    if (count > 0 && !reset && _flow != nullptr && _flow->IsInit())
    {
        EvoFlow_Dx12::Motion m;
        m.resource = frame.motion.resource;
        m.texW = (float) mvDesc.Width, m.texH = (float) mvDesc.Height;
        m.areaW = frame.mvAreaWidth, m.areaH = frame.mvAreaHeight;
        m.scaleX = frame.mvScaleX, m.scaleY = frame.mvScaleY;
        m.guessed = frame.guessed;
        flow = _flow->Run(cmdList, _previous, _current, _flowFrameId + 1 == frame.frameId, m, (uint32_t) outDesc.Width, outDesc.Height);
        _flowFrameId = frame.frameId;
        if (auto mended = _flow->Mended(); flow != nullptr && mended != nullptr)
        {
            frame.motion.resource = mended;
            mvDesc = mended->GetDesc();
            frame.mvAreaWidth = (float) mvDesc.Width, frame.mvAreaHeight = (float) mvDesc.Height;
            frame.mvScaleX = frame.mvScaleY = 1;
        }
    }

    // The HUD memory at 1/8, for the test of motions that go through the HUD (phase 1.11)
    uint32_t ringW = 0, ringH = 0;
    ID3D12Resource* ring = count > 0 && _flow != nullptr ? _flow->HudBlocks(cmdList, _hud[_hudRead], _hudValid, (uint32_t) outDesc.Width,
                                                               outDesc.Height, &ringW, &ringH, frame.carry)
                                            : nullptr;

    // The motion field and the previous frame's depth (phase 2.0); this frame's depth is kept after the generator
    EvoField_Dx12::Input fieldIn;
    ID3D12Resource *field = nullptr, *previousDepth = nullptr;
    if (hasDepth && frame.carry && _field != nullptr)
    {
        const auto depthDesc = frame.depth.resource->GetDesc();
        fieldIn.motion = frame.motion.resource, fieldIn.depth = frame.depth.resource;
        fieldIn.mvTexW = (float) mvDesc.Width, fieldIn.mvTexH = (float) mvDesc.Height;
        fieldIn.areaW = frame.mvAreaWidth > 0 ? frame.mvAreaWidth : (float) mvDesc.Width;
        fieldIn.areaH = frame.mvAreaHeight > 0 ? frame.mvAreaHeight : (float) mvDesc.Height;
        fieldIn.scaleX = frame.mvScaleX, fieldIn.scaleY = frame.mvScaleY;
        fieldIn.depthTexW = (float) depthDesc.Width, fieldIn.depthTexH = (float) depthDesc.Height;
        fieldIn.depthAreaW = frame.depthAreaWidth > 0 ? frame.depthAreaWidth : (float) depthDesc.Width;
        fieldIn.depthAreaH = frame.depthAreaHeight > 0 ? frame.depthAreaHeight : (float) depthDesc.Height;
        fieldIn.invertedDepth = frame.invertedDepth;
        previousDepth = reset ? nullptr : _field->PreviousDepth(fieldIn, frame.frameId);
    }

    // What follows is done once for each generated frame; everything above is shared by all of them
    bool written = true;
    for (uint32_t n = 0; n < count && written; n++)
    {
    const float t = phases != nullptr ? phases[n] : (float) (n + 1) / (float) (count + 1);
    const Input& output = outputs[n];
    _counter = (_counter + 1) % EvoFg_NUM_OF_HEAPS;
    FrameDescriptorHeap& heap = _frameHeaps[_counter];
    if (previousDepth != nullptr)
    {
        fieldIn.t = t;
        field = _field->Run(cmdList, fieldIn);
    }
    if (n > 0) // the marks for the cleaning are those of the frame being made
    {
        if (_hudState[1 - _hudRead] == D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
        {
            const auto wait = CD3DX12_RESOURCE_BARRIER::UAV(_hud[1 - _hudRead]);
            cmdList->ResourceBarrier(1, &wait);
        }
        Barrier(cmdList, _hud[1 - _hudRead], _hudState[1 - _hudRead], D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        _hudState[1 - _hudRead] = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    }

    CreateShaderResourceView(_device, reset ? _current : _previous, heap.GetSrvCPU(0));
    CreateShaderResourceView(_device, _current, heap.GetSrvCPU(1));
    CreateShaderResourceView(_device, _present, heap.GetSrvCPU(2));
    CreateShaderResourceView(_device, frame.motion.resource, heap.GetSrvCPU(3));
    CreateShaderResourceView(_device, hasDepth ? frame.depth.resource : _current, heap.GetSrvCPU(4)); // unread without depth
    CreateShaderResourceView(_device, _hud[_hudRead], heap.GetSrvCPU(5));
    if (flow != nullptr)
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC fd {};
        fd.Format = DXGI_FORMAT_R16G16_FLOAT;
        fd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        fd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        fd.Texture2D.MipLevels = 1;
        _device->CreateShaderResourceView(flow, &fd, heap.GetSrvCPU(6));
    }
    else
        CreateShaderResourceView(_device, _current, heap.GetSrvCPU(6)); // unread without flow
    if (ring != nullptr)
        CreateShaderResourceView(_device, ring, heap.GetSrvCPU(7));
    else
        CreateShaderResourceView(_device, _hud[_hudRead], heap.GetSrvCPU(7)); // unread without it
    CreateShaderResourceView(_device, field != nullptr ? previousDepth : _current, heap.GetSrvCPU(8)); // unread without the field
    CreateShaderResourceView(_device, field != nullptr ? field : _current, heap.GetSrvCPU(9));
    ID3D12Resource* shade = field != nullptr && flow != nullptr ? _flow->Shade() : nullptr; // 1.11 goes without it
    CreateShaderResourceView(_device, shade != nullptr ? shade : _current, heap.GetSrvCPU(10));

    // With the motion field, the frame is made in a texture of ours and then cleaned into the output (phase 2.3)
    bool clean = field != nullptr && _clean != nullptr && _clean->IsInit();
    if (clean)
    {
        auto before = _raw;
        clean = EvoFlowPass_Dx12::MakeTexture(_device, output.resource, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, &_raw,
                                              (uint32_t) outDesc.Width, outDesc.Height, DXGI_FORMAT_R16G16B16A16_FLOAT);
        if (clean && _raw != before)
            _rawState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS, _raw->SetName(L"EvoFg_Raw");
    }
    if (clean)
    {
        Barrier(cmdList, _raw, _rawState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        _rawState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    }
    CreateUnorderedAccessView(_device, clean ? _raw : output.resource, heap.GetUavCPU(0), 0);
    CreateUnorderedAccessView(_device, _hud[1 - _hudRead], heap.GetUavCPU(1), 0);

    Constants constants {};
    constants.outW = (float) outDesc.Width;
    constants.outH = (float) outDesc.Height;
    constants.mvTexW = (float) mvDesc.Width;
    constants.mvTexH = (float) mvDesc.Height;
    constants.mvAreaW = frame.mvAreaWidth > 0 ? frame.mvAreaWidth : (float) mvDesc.Width;
    constants.mvAreaH = frame.mvAreaHeight > 0 ? frame.mvAreaHeight : (float) mvDesc.Height;
    constants.mvScaleX = frame.mvScaleX;
    constants.mvScaleY = frame.mvScaleY;
    if (hasDepth)
    {
        const auto depthDesc = frame.depth.resource->GetDesc();
        constants.depthTexW = (float) depthDesc.Width;
        constants.depthTexH = (float) depthDesc.Height;
        constants.depthAreaW = frame.depthAreaWidth > 0 ? frame.depthAreaWidth : (float) depthDesc.Width;
        constants.depthAreaH = frame.depthAreaHeight > 0 ? frame.depthAreaHeight : (float) depthDesc.Height;
    }
    constants.hasDepth = hasDepth ? 1.0f : 0.0f;
    constants.invertedDepth = frame.invertedDepth ? 1.0f : 0.0f;
    constants.debugView = (float) frame.debugView;
    constants.hudValid = _hudValid ? 1.0f : 0.0f;
    constants.hasFlow = flow != nullptr ? 1.0f : 0.0f;
    constants.hasRing = ring != nullptr ? 1.0f : 0.0f;
    constants.ringW = (float) ringW;
    constants.ringH = (float) ringH;
    constants.hasShade = shade != nullptr ? 1.0f : 0.0f;
    constants.hasField = field == nullptr ? 0.0f : frame.guessed ? 2.0f : 1.0f;
    constants.farOff = frame.farOff ? 1.0f : 0.0f;
    // Generator B: known before, so that A does not make a picture nobody sees
    if (frame.network && !reset && _net == nullptr)
        _net = std::make_unique<EvoNet_Dx12>(_device);
    const bool network = frame.network && !reset && clean && flow != nullptr && frame.debugView == 0 && std::abs(t - 0.5f) < 0.1f && // it was taught halfway
                         _net->Ready((uint32_t) outDesc.Width, outDesc.Height);
    constants.network = network ? 1.0f : 0.0f;
    constants.t = t;
    constants.hasHudless = hudless ? 1.0f : 0.0f;
    constants.hudThreshold = clean && frame.debugView == 0 ? 0.0f : 0.03f; // 0: the cleaning puts the HUD on, after its work
    constants.reset = reset ? 1.0f : 0.0f;

    if (!CreateConstantsBuffer(_device, heap, constants, heap.GetCbvCPU(0)))
    {
        LOG_ERROR("[{}] Failed to create the constants buffer", _name);
        Barrier(cmdList, given.motion.resource, kRead, given.motion.state);
        if (hasDepth)
            Barrier(cmdList, frame.depth.resource, kRead, frame.depth.state);
        for (uint32_t m = 0; m < count; m++)
            Barrier(cmdList, outputs[m].resource, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, outputs[m].state);
        StartAgain();
        return false;
    }

    ID3D12DescriptorHeap* heaps[] = { heap.GetHeapCSU() };
    cmdList->SetDescriptorHeaps(_countof(heaps), heaps);
    cmdList->SetComputeRootSignature(_rootSignature);
    cmdList->SetPipelineState(_pipelineState);
    cmdList->SetComputeRootDescriptorTable(0, heap.GetTableGPUStart());
    cmdList->Dispatch((UINT) ((outDesc.Width + 15) / 16), (outDesc.Height + 15) / 16, 1);
    // Generator B: the network makes the picture; what A wrote stays where the HUD is
    if (!frame.network)
        NetworkState = 0;
    else if (!reset)
    {
        int state = _net->IsInit() ? 3 : 2;
        if (network)
        {
            EvoNet_Dx12::Input in;
            in.previous = _previous, in.current = _current, in.field = field, in.flow = flow, in.t = t;
            in.previousDepth = previousDepth, in.depth = frame.depth.resource, in.nearIsLarge = frame.invertedDepth;
            in.depthArea[0] = fieldIn.depthAreaW, in.depthArea[1] = fieldIn.depthAreaH;
            const auto rawDesc = given.motion.resource->GetDesc(); // as it came: 0 where it is not known
            in.motion = given.motion.resource;
            in.motionSure = !given.guessed; // in the game's own, 0 is still, not unknown
            in.shade = shade;
            in.motionArea[0] = given.mvAreaWidth > 0 ? given.mvAreaWidth : (float) rawDesc.Width;
            in.motionArea[1] = given.mvAreaHeight > 0 ? given.mvAreaHeight : (float) rawDesc.Height;
            in.motionScale[0] = given.mvScaleX, in.motionScale[1] = given.mvScaleY;
            if (!hudless)
            {
                Barrier(cmdList, _hud[1 - _hudRead], _hudState[1 - _hudRead], kRead);
                _hudState[1 - _hudRead] = kRead;
                in.hud = _hud[1 - _hudRead];
            }
            if (_net->Run(cmdList, in, _raw, (uint32_t) outDesc.Width, outDesc.Height))
                state = 1;
        }
        if (NetworkState.exchange(state) != state)
            LOG_INFO("[{}] EVOLUTION-593 generator B: {}", _name, state == 1 ? "working" : state == 2 ? "not on this card" : "not on this frame");
        if (static uint32_t made = 0; state == 1 && ++made % 300 == 0)
            LOG_INFO("[{}] EVOLUTION-593 generator B: {} frames made, the graphics card takes {:.2f} ms with A", _name, made, GpuMs.load());
    }
    if (clean)
    {
        Barrier(cmdList, _raw, _rawState, kRead);
        _rawState = kRead;
        Barrier(cmdList, _hud[1 - _hudRead], _hudState[1 - _hudRead], kRead);
        _hudState[1 - _hudRead] = kRead;
        struct alignas(256) CleanConstants
        {
            float w, h, on, hasHudless;
        } k { (float) outDesc.Width, (float) outDesc.Height, frame.debugView != 0 || network ? 0.0f : frame.guessed ? 2.0f : 1.0f, hudless && !reset && frame.debugView == 0 ? 1.0f : 0.0f };
        ID3D12Resource* srvs[4] = { _raw, _hud[1 - _hudRead], _present, _current };
        const DXGI_FORMAT formats[4] = { DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16_FLOAT, DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN };
        written = _clean->Run(cmdList, srvs, formats, output.resource, DXGI_FORMAT_UNKNOWN, k,
                              (UINT) ((outDesc.Width + 15) / 16), (outDesc.Height + 15) / 16);
    }
    } // each generated frame
    if (count > 0)
    {
        _hudRead = 1 - _hudRead; // what was just written is read by the next frame
        _hudValid = true;
    }

    if (fieldIn.depth != nullptr)
        _field->Keep(cmdList, fieldIn, frame.frameId);

    // States back as they came; the presented copy waits for the next frame
    for (uint32_t n = 0; n < count; n++)
        Barrier(cmdList, outputs[n].resource, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, outputs[n].state);
    Barrier(cmdList, given.motion.resource, kRead, given.motion.state);
    if (hasDepth)
        Barrier(cmdList, frame.depth.resource, kRead, frame.depth.state);
    // The test bench: this frame's images as the generator saw them, when a recording is on
    {
        EvoCapture_Dx12::Image images[4] = {
            { { 'P', 'R', 'E', 'S' }, _present, kRead },
            { { 'B', 'A', 'S', 'E' }, hudless ? _current : nullptr, kRead },
            { { 'M', 'O', 'T', 'N' }, given.motion.resource, given.motion.state },
            { { 'D', 'P', 'T', 'H' }, hasDepth ? frame.depth.resource : nullptr, hasDepth ? frame.depth.state : D3D12_RESOURCE_STATE_COMMON },
        };
        EvoCapture_Dx12::Meta meta;
        meta.frameId = frame.frameId;
        const auto givenDesc = given.motion.resource->GetDesc(); // as it came: the bench mends it itself
        meta.mvScaleX = given.mvScaleX;
        meta.mvScaleY = given.mvScaleY;
        meta.mvAreaW = given.mvAreaWidth > 0 ? given.mvAreaWidth : (float) givenDesc.Width;
        meta.mvAreaH = given.mvAreaHeight > 0 ? given.mvAreaHeight : (float) givenDesc.Height;
        if (hasDepth)
        {
            const auto depthDesc = frame.depth.resource->GetDesc();
            meta.depthAreaW = frame.depthAreaWidth > 0 ? frame.depthAreaWidth : (float) depthDesc.Width;
            meta.depthAreaH = frame.depthAreaHeight > 0 ? frame.depthAreaHeight : (float) depthDesc.Height;
        }
        meta.invertedDepth = frame.invertedDepth;
        meta.hasHudless = hudless;
        _capture.Frame(_device, cmdList, images, 4, meta);
    }

    Barrier(cmdList, _present, kRead, kWait);

    // This frame's base is the next one's previous; the old previous waits for the next copy
    if (_previous != nullptr)
        Barrier(cmdList, _previous, kRead, kWait);
    std::swap(_previous, _current);
    _previousValid = true;
    _previousHudless = hudless;
    _lastFrameId = frame.frameId;

    if (_current == nullptr) // first dispatch: the next one creates it
        _previousValid = _previous != nullptr;

    return written;
}

EvoFg_Dx12::EvoFg_Dx12(std::string InName, ID3D12Device* InDevice) : Shader_Dx12(InName, InDevice)
{
    if (InDevice == nullptr)
    {
        LOG_ERROR("InDevice is nullptr!");
        return;
    }

    D3D12_STATIC_SAMPLER_DESC sampler = {};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    sampler.ShaderRegister = 0;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

    if (!SetupRootSignature(InDevice, 11, 2, 1, 0, 0, 1, &sampler))
    {
        LOG_ERROR("[{}] Failed to set up the root signature", _name);
        return;
    }

    if (!CreateComputePipeline(InDevice, &_pipelineState, EvoFg_cso, sizeof(EvoFg_cso), nullptr))
    {
        LOG_ERROR("[{}] Failed to create the compute pipeline", _name);
        return;
    }

    _init = InitHeaps(InDevice, _frameHeaps, EvoFg_NUM_OF_HEAPS);
    _flow = std::make_unique<EvoFlow_Dx12>(InDevice);
    _field = std::make_unique<EvoField_Dx12>(InDevice);
    _clean = std::make_unique<EvoFlowPass_Dx12>("EvoClean", InDevice, EvoClean_cso, sizeof(EvoClean_cso));
    LOG_INFO("[{}] EVOLUTION-593 speck cleaning ready: {}", _name, _clean->IsInit());
    LOG_INFO("[{}] EVOLUTION-593 motion field ready: {}", _name, _field->IsInit());
    LOG_INFO("[{}] EVOLUTION-593 optical flow ready: {}", _name, _flow->IsInit());
    LOG_INFO("[{}] EVOLUTION-593 frame generator ready: {}", _name, _init);
}

EvoFg_Dx12::~EvoFg_Dx12()
{
    if (State::Instance().isShuttingDown)
        return;

    for (int i = 0; i < EvoFg_NUM_OF_HEAPS; i++)
        _frameHeaps[i].ReleaseHeaps();

    DeferredRelease::Release(_previous);
    DeferredRelease::Release(_current);
    DeferredRelease::Release(_present);
    DeferredRelease::Release(_hud[0]);
    DeferredRelease::Release(_hud[1]);
    DeferredRelease::Release(_raw);
}
