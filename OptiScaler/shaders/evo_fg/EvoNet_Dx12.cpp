#include "pch.h"
#include "EvoNet_Dx12.h"

#include <State.h>
#include <d3dx/d3dx12.h>
#include <shaders/Shader_Dx12Utils.h>
#include "precompile/EvoNet_Shader.h"
#include "precompile/EvoNet_Weights.h"

static constexpr D3D12_RESOURCE_STATES kRead = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
static constexpr D3D12_RESOURCE_STATES kWrite = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

// The layers in the order of the weights (tools/exportar_red_evo.py writes them so). Each is run in pieces of some outputs:
// a shader reads up to 64 KB of weights
struct NetLayer
{
    int in, out, piece; // channels
    int code;           // index in EvoNet_Conv
    int stored;         // outputs of each piece in EvoNet_Weights.h
    int thread, bx, by; // outputs and points of each thread
};
struct NetStage
{
    int channels, inputs, convs;
    NetLayer first, one, two, last;
};
static constexpr NetStage kStages[3] = {
    { 64, 31, 6, { 124, 64, 4, 0, 4, 4, 1, 1 }, { 64, 64, 4, 1, 4, 4, 1, 1 }, { 64, 64, 4, 2, 4, 4, 1, 1 }, { 64, 20, 4, 3, 4, 4, 1, 1 } },
    { 48, 24, 6, { 96, 48, 8, 4, 8, 8, 1, 1 }, { 48, 48, 8, 5, 8, 8, 1, 1 }, { 48, 48, 8, 6, 8, 8, 1, 1 }, { 48, 20, 4, 7, 4, 4, 1, 1 } },
    { 32, 24, 4, { 96, 32, 8, 4, 8, 8, 1, 1 }, { 32, 32, 32, 8, 16, 8, 2, 1 }, { 32, 32, 32, 9, 16, 8, 2, 1 }, { 32, 20, 20, 10, 4, 4, 2, 1 } },
};
static constexpr NetLayer kChoice[5] = { { 56, 24, 24, 11, 24, 8, 2, 2 }, { 24, 24, 24, 12, 24, 8, 2, 2 }, { 24, 24, 24, 12, 24, 8, 2, 2 }, { 24, 24, 24, 12, 24, 8, 2, 2 }, { 24, 24, 24, 13, 24, 8, 2, 2 } };
static uint32_t PieceNumbers(const NetLayer& l) { return 9u * l.in * l.piece + l.piece; }
static uint32_t PieceBytes(const NetLayer& l) { return (PieceNumbers(l) * 2 + 255) & ~255u; }
template <typename F> static void EachLayer(F f)
{
    for (const auto& s : kStages)
    {
        f(s.first);
        for (int i = 0; i < s.convs; i += 2)
            f(s.one), f(s.two);
        f(s.last);
    }
    for (const auto& l : kChoice)
        f(l);
}

static DXGI_FORMAT ViewFormat(DXGI_FORMAT f)
{
    switch (f)
    {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default: return f;
    }
}

static DXGI_FORMAT DepthFormat(DXGI_FORMAT f) // to read it
{
    switch (f)
    {
    case DXGI_FORMAT_R32_TYPELESS:
    case DXGI_FORMAT_D32_FLOAT: return DXGI_FORMAT_R32_FLOAT;
    case DXGI_FORMAT_R32G8X24_TYPELESS:
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT: return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    case DXGI_FORMAT_R24G8_TYPELESS:
    case DXGI_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    case DXGI_FORMAT_R16_TYPELESS:
    case DXGI_FORMAT_D16_UNORM: return DXGI_FORMAT_R16_UNORM;
    default: return f;
    }
}

EvoNet_Dx12::EvoNet_Dx12(ID3D12Device* device) : _device(device)
{
    if (device == nullptr)
        return;
    D3D12_FEATURE_DATA_SHADER_MODEL model { D3D_SHADER_MODEL_6_2 };
    D3D12_FEATURE_DATA_D3D12_OPTIONS4 options {};
    if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &model, sizeof(model))) || model.HighestShaderModel < D3D_SHADER_MODEL_6_2 ||
        FAILED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS4, &options, sizeof(options))) || !options.Native16BitShaderOpsSupported)
    {
        LOG_WARN("EVOLUTION-593 generator B needs 16 bit shaders: this card stays with generator A");
        return;
    }

    CD3DX12_DESCRIPTOR_RANGE ranges[2];
    ranges[0].Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, kSrvs, 0, 0, 0);
    ranges[1].Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, kUavs, 0, 0, kSrvs);
    CD3DX12_ROOT_PARAMETER params[3];
    params[0].InitAsDescriptorTable(2, ranges);
    params[1].InitAsConstantBufferView(0);
    params[2].InitAsConstants(sizeof(Constants) / 4, 1);
    D3D12_STATIC_SAMPLER_DESC sampler {};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    CD3DX12_ROOT_SIGNATURE_DESC rootDesc(3, params, 1, &sampler);
    ID3DBlob *blob = nullptr, *error = nullptr;
    HRESULT hr = D3D12SerializeRootSignature(&rootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &error);
    if (SUCCEEDED(hr))
        hr = device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&_root));
    if (blob != nullptr)
        blob->Release();
    if (error != nullptr)
        error->Release();
    if (FAILED(hr))
    {
        LOG_ERROR("EVOLUTION-593 generator B: no root signature ({:X})", (UINT) hr);
        return;
    }
    for (const auto& code : EvoNet_Code)
    {
        D3D12_COMPUTE_PIPELINE_STATE_DESC desc {};
        desc.pRootSignature = _root;
        desc.CS = { code.data, code.size };
        ID3D12PipelineState* pipe = nullptr;
        hr = device->CreateComputePipelineState(&desc, IID_PPV_ARGS(&pipe));
        if (FAILED(hr))
        {
            LOG_ERROR("EVOLUTION-593 generator B: shader {} not accepted ({:X})", _pipes.size(), (UINT) hr);
            return;
        }
        _pipes.push_back(pipe);
    }

    // The weights, each piece at a multiple of 256 bytes
    uint64_t bytes = 0;
    size_t numbers = 0;
    EachLayer([&](const NetLayer& l) { bytes += (uint64_t) PieceBytes(l) * (l.out / l.piece), numbers += (size_t) PieceNumbers(l) * (l.out / l.piece); });
    if (numbers != EvoNet_Numbers)
    {
        LOG_ERROR("EVOLUTION-593 generator B: {} weights, {} expected", (size_t) EvoNet_Numbers, numbers);
        return;
    }
    const CD3DX12_HEAP_PROPERTIES up(D3D12_HEAP_TYPE_UPLOAD), own(D3D12_HEAP_TYPE_DEFAULT);
    const auto buffer = CD3DX12_RESOURCE_DESC::Buffer(bytes);
    if (FAILED(device->CreateCommittedResource(&up, D3D12_HEAP_FLAG_NONE, &buffer, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&_upload))) ||
        FAILED(device->CreateCommittedResource(&own, D3D12_HEAP_FLAG_NONE, &buffer, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&_weights))))
        return;
    uint8_t* to = nullptr;
    if (FAILED(_upload->Map(0, nullptr, (void**) &to)))
        return;
    const uint16_t* from = (const uint16_t*) EvoNet_Halves;
    EachLayer([&](const NetLayer& l) {
        // stored piece by piece: a slice of input, a point of the 3x3, a slice of output, four and four; the biases behind
        const int gi = l.in / 4, gs = l.stored / 4, gp = l.piece / 4; const uint32_t each = 9u * l.in * l.stored + l.stored;
        for (int p = 0; p < l.out / l.piece; p++, to += PieceBytes(l))
            for (int o = 0; o < gp; o++)
            {
                const int whole = p * gp + o; const uint16_t* q = from + (size_t) (whole / gs) * each; uint16_t* w = (uint16_t*) to; const int at = whole % gs;
                for (int i = 0; i < gi * 9; i++)
                    memcpy(w + (i * gp + o) * 16, q + (i * gs + at) * 16, 32);
                memcpy(w + gi * 9 * gp * 16 + o * 4, q + gi * 9 * gs * 16 + at * 4, 8);
            }
        from += (size_t) (l.out / l.stored) * each;
    });
    _upload->Unmap(0, nullptr);
    _weights->SetName(L"EvoNet_Weights");

    D3D12_DESCRIPTOR_HEAP_DESC heap { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kRing * kPasses * kTable, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0 };
    if (FAILED(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&_heap))))
        return;
    _step = device->GetDescriptorHandleIncrementSize(heap.Type);
    _init = true;
    LOG_INFO("EVOLUTION-593 generator B ready: {} weights", numbers);
}

EvoNet_Dx12::~EvoNet_Dx12()
{
    if (State::Instance().isShuttingDown)
        return;
    Drop();
    DeferredRelease::Release(_weights);
    DeferredRelease::Release(_upload);
    DeferredRelease::Release(_heap);
    for (auto& p : _pipes)
        DeferredRelease::Release(p);
    DeferredRelease::Release(_root);
}

void EvoNet_Dx12::Drop()
{
    const auto drop = [](Tex& t) { DeferredRelease::Release(t.r); t = {}; };
    for (int i = 0; i < 4; i++)
    {
        drop(_a[i]), drop(_c[i]), drop(_p[i]), drop(_x[i]), drop(_o[i]);
        for (auto& y : _y[i])
            drop(y);
    }
    for (int i = 0; i < 3; i++)
        drop(_start[i]), drop(_flow[i]), drop(_mask[i]);
    drop(_votes[0]), drop(_votes[1]), drop(_edges), drop(_still);
    drop(_strokes[0]), drop(_strokes[1]), drop(_busy), drop(_thin[0]), drop(_thin[1]), drop(_camera), drop(_carried), drop(_from), drop(_fire), drop(_fireM), drop(_fireA), drop(_fireC), drop(_differ[0]), drop(_differ[1]), drop(_over0), drop(_over), drop(_count), drop(_left), drop(_tiles[0]), drop(_tiles[1]), drop(_need), drop(_cross);
    _w = _h = 0;
}

bool EvoNet_Dx12::MakeTexture(Tex& t, uint32_t w, uint32_t h, uint32_t slices, DXGI_FORMAT format, const wchar_t* name)
{
    const auto desc = CD3DX12_RESOURCE_DESC::Tex2D(format, w, h, (UINT16) (slices > 0 ? slices : 1), 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    const CD3DX12_HEAP_PROPERTIES own(D3D12_HEAP_TYPE_DEFAULT);
    t = {};
    t.format = format, t.w = w, t.h = h, t.slices = slices;
    if (FAILED(_device->CreateCommittedResource(&own, D3D12_HEAP_FLAG_NONE, &desc, kWrite, nullptr, IID_PPV_ARGS(&t.r))))
        return false;
    t.r->SetName(name);
    return true;
}

bool EvoNet_Dx12::Make(uint32_t width, uint32_t height)
{
    const uint32_t w = (width + 31) / 32 * 32, h = (height + 31) / 32 * 32;
    if (w == _w && h == _h)
        return true;
    Drop();
    constexpr auto four = DXGI_FORMAT_R16G16B16A16_FLOAT;
    bool ok = true;
    for (int i = 0; i < 4; i++)
    {
        const uint32_t k = 2u << i;
        ok = ok && MakeTexture(_a[i], w / k, h / k, 0, four, L"EvoNet_A") && MakeTexture(_c[i], w / k, h / k, 0, four, L"EvoNet_C") &&
             MakeTexture(_p[i], w / k, h / k, 0, four, L"EvoNet_P");
    }
    for (int s = 0; s < 4; s++) // three stages (1/16, 1/8, 1/4) and the choice (1/2), all worked at half their size
    {
        const uint32_t k = 16u >> s, n = s < 3 ? kStages[s].channels / 4 : 6;
        if (s < 3)
            ok = ok && MakeTexture(_start[s], w / k, h / k, 0, four, L"EvoNet_Start") && MakeTexture(_flow[s], w / k, h / k, 0, four, L"EvoNet_Flow") &&
                 MakeTexture(_mask[s], w / k, h / k, 0, DXGI_FORMAT_R16_FLOAT, L"EvoNet_Mask");
        ok = ok && MakeTexture(_x[s], w / k / 2, h / k / 2, s < 3 ? kStages[s].inputs : 14, four, L"EvoNet_X") &&
             MakeTexture(_o[s], w / k / 2, h / k / 2, s < 3 ? 5 : 6, four, L"EvoNet_O");
        for (int i = 0; i < (s < 3 ? 3 : 2); i++)
            ok = ok && MakeTexture(_y[s][i], w / k / 2, h / k / 2, n, four, L"EvoNet_Y");
    }
    ok = ok && MakeTexture(_votes[0], w / 2, h / 2, 0, four, L"EvoNet_Votes") && MakeTexture(_votes[1], w / 2, h / 2, 0, DXGI_FORMAT_R16G16_FLOAT, L"EvoNet_Votes") &&
         MakeTexture(_edges, w / 4, h / 4, 0, DXGI_FORMAT_R16G16_FLOAT, L"EvoNet_Edges") && MakeTexture(_still, w / 4, h / 4, 0, DXGI_FORMAT_R16_FLOAT, L"EvoNet_Still") &&
         MakeTexture(_busy, w / 16, h / 16, 0, DXGI_FORMAT_R16G16_FLOAT, L"EvoNet_Busy");
    for (int i = 0; i < 2; i++)
        ok = ok && MakeTexture(_strokes[i], w / 2, h / 2, 0, four, L"EvoNet_Strokes") && MakeTexture(_thin[i], w / 4, h / 4, 0, four, L"EvoNet_Thin");
    ok = ok && MakeTexture(_camera, 16, 1, 0, DXGI_FORMAT_R32G32B32A32_FLOAT, L"EvoNet_Camera") && MakeTexture(_carried, w, h, 0, DXGI_FORMAT_R32_UINT, L"EvoNet_Carried") && MakeTexture(_from, w, h, 0, DXGI_FORMAT_R32_UINT, L"EvoNet_From") && MakeTexture(_fire, w / 8, h / 8, 0, four, L"EvoNet_Fire") &&
         MakeTexture(_fireM, w / 8, h / 8, 0, four, L"EvoNet_FireM") && MakeTexture(_fireA, w / 8, h / 8, 0, DXGI_FORMAT_R16_FLOAT, L"EvoNet_FireA") &&
         MakeTexture(_fireC, w / 8, h / 8, 0, DXGI_FORMAT_R16_FLOAT, L"EvoNet_FireC") &&
         MakeTexture(_differ[0], w / 8, h / 8, 0, DXGI_FORMAT_R16G16_FLOAT, L"EvoNet_Differ") &&
         MakeTexture(_differ[1], w / 8, h / 8, 0, DXGI_FORMAT_R16G16_FLOAT, L"EvoNet_Differ") && MakeTexture(_over0, w / 8, h / 8, 0, DXGI_FORMAT_R16_FLOAT, L"EvoNet_Over0") && MakeTexture(_over, w / 8, h / 8, 0, DXGI_FORMAT_R16_FLOAT, L"EvoNet_Over") &&
         MakeTexture(_count, w / 16, h / 16, 0, DXGI_FORMAT_R16G16_FLOAT, L"EvoNet_Count") && MakeTexture(_left, w / 8, h / 8, 0, DXGI_FORMAT_R32G32_UINT, L"EvoNet_Left") &&
         MakeTexture(_tiles[0], w / 32, h / 32, 0, DXGI_FORMAT_R16G16_FLOAT, L"EvoNet_Tiles") && MakeTexture(_tiles[1], w / 32, h / 32, 0, DXGI_FORMAT_R16G16_FLOAT, L"EvoNet_Tiles") &&
         MakeTexture(_need, w / 8, h / 8, 0, DXGI_FORMAT_R16G16_FLOAT, L"EvoNet_Need") && MakeTexture(_cross, w / 8, h / 8, 0, DXGI_FORMAT_R16_FLOAT, L"EvoNet_Cross");
    if (!ok)
    {
        LOG_ERROR("EVOLUTION-593 generator B: no memory for {}x{}", width, height);
        Drop();
        return false;
    }
    _w = w, _h = h;
    return true;
}

void EvoNet_Dx12::Pass(ID3D12GraphicsCommandList* cmdList, int pipe, std::initializer_list<Tex*> read, std::initializer_list<Tex*> write,
                       const Constants& k, uint32_t w, uint32_t h, uint64_t weights, bool sameTable)
{
    if (!sameTable)
    {
        D3D12_RESOURCE_BARRIER barriers[kTable];
        UINT count = 0;
        const auto move = [&](Tex* t, D3D12_RESOURCE_STATES want) {
            if (t == nullptr || t->r == nullptr || t->state == want)
                return;
            barriers[count++] = CD3DX12_RESOURCE_BARRIER::Transition(t->r, t->state, want);
            t->state = want;
        };
        for (auto t : read)
            move(t, kRead);
        for (auto t : write)
            move(t, kWrite);
        if (count > 0)
            cmdList->ResourceBarrier(count, barriers);

        _pass++;
        const uint32_t at = (_frame * kPasses + _pass) * kTable;
        const CD3DX12_CPU_DESCRIPTOR_HANDLE cpu(_heap->GetCPUDescriptorHandleForHeapStart(), at, _step);
        for (uint32_t i = 0; i < kSrvs; i++)
        {
            const Tex* t = i < read.size() ? read.begin()[i] : nullptr;
            const bool some = t != nullptr && t->r != nullptr;
            D3D12_SHADER_RESOURCE_VIEW_DESC d {};
            d.Format = some ? t->format : DXGI_FORMAT_R16G16B16A16_FLOAT;
            d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            if (some && t->slices > 0)
                d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY, d.Texture2DArray.MipLevels = 1, d.Texture2DArray.ArraySize = t->slices;
            else
                d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D, d.Texture2D.MipLevels = 1;
            _device->CreateShaderResourceView(some ? t->r : nullptr, &d, CD3DX12_CPU_DESCRIPTOR_HANDLE(cpu, i, _step));
        }
        for (uint32_t i = 0; i < kUavs; i++)
        {
            const Tex* t = i < write.size() ? write.begin()[i] : nullptr;
            const bool some = t != nullptr && t->r != nullptr;
            D3D12_UNORDERED_ACCESS_VIEW_DESC d {};
            d.Format = some ? t->format : DXGI_FORMAT_R16G16B16A16_FLOAT;
            if (some && t->slices > 0)
                d.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY, d.Texture2DArray.ArraySize = t->slices;
            else
                d.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            _device->CreateUnorderedAccessView(some ? t->r : nullptr, nullptr, &d, CD3DX12_CPU_DESCRIPTOR_HANDLE(cpu, kSrvs + i, _step));
        }
        cmdList->SetComputeRootDescriptorTable(0, CD3DX12_GPU_DESCRIPTOR_HANDLE(_heap->GetGPUDescriptorHandleForHeapStart(), at, _step));
        cmdList->SetPipelineState(_pipes[pipe]);
    }
    cmdList->SetComputeRootConstantBufferView(1, weights != 0 ? weights : _weights->GetGPUVirtualAddress());
    cmdList->SetComputeRoot32BitConstants(2, sizeof(k) / 4, &k, 0);
    cmdList->Dispatch((w + 7) / 8, (h + 7) / 8, _deep);
}

bool EvoNet_Dx12::Run(ID3D12GraphicsCommandList* cmdList, const Input& in, ID3D12Resource* out, uint32_t width, uint32_t height)
{
    if (!_init || in.previous == nullptr || in.current == nullptr || in.field == nullptr || in.flow == nullptr || out == nullptr || !Make(width, height))
        return false;
    if (!_uploaded)
    {
        cmdList->CopyResource(_weights, _upload);
        const auto b = CD3DX12_RESOURCE_BARRIER::Transition(_weights, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
        cmdList->ResourceBarrier(1, &b);
        _uploaded = true;
    }
    _frame = (_frame + 1) % kRing, _pass = 0;
    cmdList->SetDescriptorHeaps(1, &_heap);
    cmdList->SetComputeRootSignature(_root);

    const auto given = [](ID3D12Resource* r, DXGI_FORMAT f) {
        Tex t;
        t.r = r, t.state = kRead, t.format = f;
        return t;
    };
    Tex previous = given(in.previous, ViewFormat(in.previous->GetDesc().Format)), current = given(in.current, ViewFormat(in.current->GetDesc().Format));
    Tex field = given(in.field, DXGI_FORMAT_R32G32B32A32_FLOAT), flow = given(in.flow, DXGI_FORMAT_R16G16_FLOAT), hud = given(in.hud, DXGI_FORMAT_R16G16_FLOAT);
    Tex picture = given(out, DXGI_FORMAT_R16G16B16A16_FLOAT);
    picture.state = kWrite;
    Tex was = given(in.previousDepth, in.previousDepth != nullptr ? DepthFormat(in.previousDepth->GetDesc().Format) : DXGI_FORMAT_R32_FLOAT);
    Tex now = given(in.depth, in.depth != nullptr ? DepthFormat(in.depth->GetDesc().Format) : DXGI_FORMAT_R32_FLOAT);

    Constants k { width, height, _w, _h, in.t, 0, 0, in.hud != nullptr ? 1u : 0u, 2, in.depth == nullptr || in.previousDepth == nullptr ? 0u : in.nearIsLarge ? 1u : 2u, { in.depthArea[0], in.depthArea[1] },
                  { in.motionArea[0], in.motionArea[1] }, { in.motionScale[0], in.motionScale[1] }, in.motionSure ? 1u : 0u };
    const bool still = k.hasWas != 0 && in.motion != nullptr;
    Pass(cmdList, kPrepare, { &previous, &current, &field, &flow, &was }, { &_a[0], &_c[0], &_p[0] }, k, _w / 2, _h / 2);
    for (int i = 1; i < 4; i++)
        Pass(cmdList, kPool, { &_a[i - 1], &_c[i - 1], &_p[i - 1] }, { &_a[i], &_c[i], &_p[i] }, k, _a[i].w, _a[i].h);

    if (in.hud != nullptr) // no picture without the HUD: the strokes that stay on the screen are looked for
    {
        Pass(cmdList, kEdges, { &previous, &current }, { &_edges }, k, _w / 4, _h / 4);
        Pass(cmdList, kStill, { &_edges }, { &_still }, k, _w / 4, _h / 4);
    }
    Tex shade = given(in.shade, DXGI_FORMAT_R32_FLOAT);
    Tex motion = still ? given(in.motion, ViewFormat(in.motion->GetDesc().Format)) : Tex {};
    if (still) // what stands still moves with the camera and nothing else: found once, and every point taken to its place
    {
        Pass(cmdList, kCamera, { &motion, &was, &now }, { &_camera }, k, 8, 8);
        Pass(cmdList, kClear, {}, { &_carried }, k, width * 8 / 16, height * 8 / 16);
        const auto empty = CD3DX12_RESOURCE_BARRIER::UAV(_carried.r);
        cmdList->ResourceBarrier(1, &empty);
        Pass(cmdList, kCarry, { &_camera, &motion, &was, &now }, { &_carried }, k, width * 8 / 16, height * 8 / 16);
        if (in.motionSure)
        {
            Pass(cmdList, kFrom, { &_camera, &motion, &was, &now, &_carried }, { &_from }, k, width * 8 / 16, height * 8 / 16);
            Pass(cmdList, kFire0, { &_a[2], &_c[2], &now, &motion, &was, &_c[0], &_a[0] }, { &_fire }, k, _w / 8, _h / 8);
            Pass(cmdList, kFire1, {}, { &_fireM, &_fireA, &_fireC }, k, _w / 8, _h / 8);
            const auto clear = CD3DX12_RESOURCE_BARRIER::UAV(nullptr);
            cmdList->ResourceBarrier(1, &clear);
            Pass(cmdList, kFire2, { &_fire }, { &_fireM, &_fireA, &_fireC }, k, _w / 8, _h / 8);
        }
        if (in.hud != nullptr)
        {
        Pass(cmdList, kOver0, { &_camera, &_a[2], &_c[2], &was, &now, &motion, &_differ[1] }, { &_differ[0] }, k, _w / 8, _h / 8);
        Pass(cmdList, kOver1, { &_differ[0] }, { &_over0 }, k, _w / 8, _h / 8);
        Pass(cmdList, kOver, { &_over0 }, { &_over }, k, _w / 8, _h / 8);
        std::swap(_differ[0], _differ[1]);
        }
    }
    const auto wait = CD3DX12_RESOURCE_BARRIER::UAV(out); // A has just written it
    cmdList->ResourceBarrier(1, &wait);
    const auto draw = [&](bool rest) { // what the camera or the HUD settle needs no network: first, and it says which points are left
        Pass(cmdList, rest ? kFinal : kExact, { &previous, &current, &_p[0], rest ? &_flow[2] : nullptr, rest ? &_mask[2] : nullptr, rest ? &_votes[0] : nullptr, rest ? &_votes[1] : nullptr, &hud, &_still, rest ? &_thin[0] : nullptr, &was, &now, &_c[0], still ? &_camera : nullptr, still ? &_carried : nullptr, still ? &_over : nullptr, still && in.motionSure ? &_from : nullptr, still ? &motion : nullptr, in.shade != nullptr ? &shade : nullptr,
           still && in.motionSure ? &_fireM : nullptr, still && in.motionSure ? &_fireA : nullptr, still && in.motionSure ? &_fireC : nullptr, rest ? &_left : nullptr }, { &picture, rest ? nullptr : &_left }, k, width, height);
    };
    draw(false);
    Pass(cmdList, kNeed0, { &_left }, { &_tiles[0] }, k, _w / 32, _h / 32);
    Pass(cmdList, kNeed1, { &_tiles[0] }, { &_tiles[1] }, k, _w / 32, _h / 32);
    Pass(cmdList, kNeed, { &_left, &_tiles[1] }, { &_need }, k, _w / 8, _h / 8);
    Pass(cmdList, kCross, { &_need }, { &_cross }, k, _w / 8, _h / 8);

    uint64_t weights = _weights->GetGPUVirtualAddress();
    const auto layer = [&](const NetLayer& l, Tex& from, Tex* add, Tex& to) {
        for (int p = 0; p < l.out / l.piece; p++, weights += PieceBytes(l))
        {
            k.slice = (uint32_t) (p * l.piece / 4);
            _deep = l.piece / l.thread;
            Pass(cmdList, kConv + l.code, { &from, add, &_need }, { &to }, k, (to.w + l.bx - 1) / l.bx, (to.h + l.by - 1) / l.by, weights, p > 0);
            _deep = 1;
        }
    };
    for (int s = 0; s < 3; s++)
    {
        const NetStage& g = kStages[s];
        const int level = 3 - s;
        k.step = (float) (16 >> s), k.first = s == 0, k.only = s == 2 ? 2 : 0;
        Tex *flowIn = s > 0 ? &_flow[s - 1] : nullptr, *maskIn = s > 0 ? &_mask[s - 1] : nullptr;
        Pass(cmdList, s == 0 ? kInput0 : kInput, { &_a[level], &_c[level], &_p[level], flowIn, maskIn, &_need }, { &_x[s], &_start[s] }, k, _x[s].w, _x[s].h);
        int y = 0;
        layer(g.first, _x[s], nullptr, _y[s][0]);
        for (int i = 0; i < g.convs; i += 2)
        {
            const int next = y == 0 ? 2 : 0; // 1 is always the one in between
            layer(g.one, _y[s][y], nullptr, _y[s][1]);
            layer(g.two, _y[s][1], &_y[s][y], _y[s][next]);
            y = next;
        }
        layer(g.last, _y[s][y], nullptr, _o[s]);
        Pass(cmdList, kUpdate, { &_start[s], &_o[s], maskIn, &_need }, { &_flow[s], &_mask[s] }, k, _flow[s].w, _flow[s].h);
    }
    k.only = 1;
    Pass(cmdList, kSamples, { &_a[0], &_c[0], &_p[0], &_flow[2], &_mask[2], &_need }, { &_x[3] }, k, _x[3].w, _x[3].h);
    layer(kChoice[0], _x[3], nullptr, _y[3][0]);
    for (int i = 1; i < 4; i++)
        layer(kChoice[i], _y[3][(i - 1) & 1], nullptr, _y[3][i & 1]);
    layer(kChoice[4], _y[3][1], nullptr, _o[3]);
    Pass(cmdList, kUnpack, { &_o[3], &_need }, { &_votes[0], &_votes[1] }, k, _w / 2, _h / 2);
    // poles, lamps and wires on something smooth break: the motion of the piece that matches is taken to the rest
    Pass(cmdList, kStrokes, { &_a[0], &_c[0] }, { &_strokes[0], &_strokes[1], &_count }, k, _w / 2, _h / 2);
    Pass(cmdList, kBusy, { &_count }, { &_busy }, k, _w / 16, _h / 16);
    for (int i = 0; i < 3; i++)
        Pass(cmdList, kSearch0 + i, { &_strokes[0], &_strokes[1], &_busy, &_p[0], &_flow[2], i > 0 ? &_thin[(i - 1) & 1] : nullptr, &_a[0], &_c[0], &_need, &_cross }, { &_thin[i & 1] }, k, _w / 4, _h / 4);
    cmdList->ResourceBarrier(1, &wait);
    draw(true);
    cmdList->ResourceBarrier(1, &wait);
    return true;
}
