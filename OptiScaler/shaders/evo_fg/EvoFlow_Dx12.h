#pragma once

// EVOLUTION-593 optical flow (phase 4), run before the generator in the same command list: the luminance pyramid of
// the current frame (1/2, 1/4, 1/8), the previous frame's pyramid kept from the frame before, and the flow coarse to
// fine. The generator reads the finest flow (1/2) as one more candidate motion. Shaders: precompile/EvoFlow.hlsl.

#include "SysUtils.h"

#include <d3d12.h>
#include <d3dx/d3dx12.h>
#include <shaders/Shader_Dx12Utils.h>
#include <shaders/Shader_Dx12.h>

// One compute pass of the flow (a pyramid level or a flow level): SRV t0-t3, UAV u0, CBV b0, a linear clamp sampler
class EvoFlowPass_Dx12 : public Shader_Dx12
{
  public:
    static constexpr int kHeaps = 32;

    EvoFlowPass_Dx12(std::string name, ID3D12Device* device, const void* bytecode, size_t size);

    // A texture like 'like' (its heap) with this size, format and flags, kept when it already matches
    static bool MakeTexture(ID3D12Device* device, ID3D12Resource* like, D3D12_RESOURCE_STATES state, ID3D12Resource** out,
                            uint32_t w, uint32_t h, DXGI_FORMAT format)
    {
        return CreateBufferResource(device, like, state, out, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, w, h, format);
    }
    ~EvoFlowPass_Dx12();

    // srvs: 4 resources with their view formats (nullptr: the first one again, unread); constants: up to 256 bytes
    template <typename T>
    bool Run(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* const* srvs, const DXGI_FORMAT* formats, ID3D12Resource* uav,
             DXGI_FORMAT uavFormat, const T& constants, UINT groupsX, UINT groupsY)
    {
        if (!_init)
            return false;
        _counter = (_counter + 1) % kHeaps;
        FrameDescriptorHeap& heap = _heaps[_counter];
        for (int i = 0; i < 4; i++)
            CreateView(srvs[i] != nullptr ? srvs[i] : srvs[0], formats[srvs[i] != nullptr ? i : 0], heap.GetSrvCPU(i));
        CreateUav(uav, uavFormat, heap.GetUavCPU(0));
        if (!CreateConstantsBuffer(_device, heap, constants, heap.GetCbvCPU(0)))
            return false;
        ID3D12DescriptorHeap* heaps[] = { heap.GetHeapCSU() };
        cmdList->SetDescriptorHeaps(1, heaps);
        cmdList->SetComputeRootSignature(_rootSignature);
        cmdList->SetPipelineState(_pipelineState);
        cmdList->SetComputeRootDescriptorTable(0, heap.GetTableGPUStart());
        cmdList->Dispatch(groupsX, groupsY, 1);
        return true;
    }

  private:
    FrameDescriptorHeap _heaps[kHeaps];
    void CreateView(ID3D12Resource* r, DXGI_FORMAT f, D3D12_CPU_DESCRIPTOR_HANDLE h);
    void CreateUav(ID3D12Resource* r, DXGI_FORMAT f, D3D12_CPU_DESCRIPTOR_HANDLE h);
};

// The motion field (phase 2.0): every surface of the current frame carried to where it is at time T, the nearest on top.
// It also keeps the depth of each frame for the next one. Shaders: precompile/EvoField.hlsl
class EvoField_Dx12
{
  public:
    struct Input
    {
        ID3D12Resource *motion = nullptr, *depth = nullptr; // both readable (NON_PIXEL_SHADER_RESOURCE)
        float mvTexW = 0, mvTexH = 0, areaW = 0, areaH = 0, scaleX = 1, scaleY = 1;
        float depthTexW = 0, depthTexH = 0, depthAreaW = 0, depthAreaH = 0;
        float t = 0.5f;
        bool invertedDepth = false;
    };

    EvoField_Dx12(ID3D12Device* device);
    ~EvoField_Dx12();
    bool IsInit() const;

    // The field, readable (RGBA32F: motion in uv, nearness, 1 carried / 0 uncovered), or nullptr
    ID3D12Resource* Run(ID3D12GraphicsCommandList* cmdList, const Input& in);
    // The depth kept by the last Keep, readable, when it was of the frame before this one and has the same shape
    ID3D12Resource* PreviousDepth(const Input& in, uint64_t frameId) const;
    // Keeps this frame's depth for the next one; the depth kept before is no longer readable as the previous one
    bool Keep(ID3D12GraphicsCommandList* cmdList, const Input& in, uint64_t frameId);

  private:
    static constexpr int kPasses = 5; // clear, near, motion, fill, keep
    ID3D12Device* _device = nullptr;
    EvoFlowPass_Dx12* _pass[kPasses] = {};
    ID3D12Resource *_grid = nullptr, *_carried = nullptr, *_field = nullptr, *_kept = nullptr;
    D3D12_RESOURCE_STATES _gridState {}, _carriedState {}, _fieldState {}, _keptState {};
    uint64_t _keptFrame = 0;
    bool _keptValid = false;
    Input _keptInput;

    bool Dispatch(ID3D12GraphicsCommandList* cmdList, int pass, const Input& in, ID3D12Resource* out, DXGI_FORMAT format, uint32_t w, uint32_t h);
};

class EvoFlow_Dx12
{
  public:
    EvoFlow_Dx12(ID3D12Device* device);
    ~EvoFlow_Dx12();
    bool IsInit() const { return _down && _down->IsInit() && _level && _level->IsInit(); }
    bool PoolInit() const { return _pool && _pool->IsInit() && _among && _among->IsInit(); }

    // What was learnt of the game's darkening towards the corners (phase 2.2; R32_FLOAT 16x1, readable), or nullptr. After Run
    // The guessed motion once mended (R32G32_FLOAT, readable, in pixels of itself), or nullptr. After Run
    ID3D12Resource* Mended() const { return _mendedNow ? _mended : nullptr; }

    ID3D12Resource* Shade() const { return _shadeValid ? _shade[_shadeRead] : nullptr; }

    // The HUD memory (R16G16_FLOAT, readable) at 1/8 size: 1 where an 8x8 block, or one next to it, holds HUD (phase 1.11), 0.25
    // where it is among HUD, inside the minimap (phase 2.1).
    // useZone: with what was learnt of each block of the screen, world or HUD (phase 2.4).
    // valid false: all 0. Returns it readable, or nullptr
    ID3D12Resource* HudBlocks(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* hud, bool valid, uint32_t width, uint32_t height,
                              uint32_t* blocksW, uint32_t* blocksH, bool useZone);

    struct Motion
    {
        ID3D12Resource* resource = nullptr; // the game's vectors, readable (NON_PIXEL_SHADER_RESOURCE) during Run
        float texW = 0, texH = 0, areaW = 0, areaH = 0, scaleX = 1, scaleY = 1;
        bool guessed = false; // worked out by another program: tried on the picture and mended (phase 6)
    };

    // previous and current: the generator's readable copies of both frames (NON_PIXEL_SHADER_RESOURCE). previousIsLast:
    // 'previous' is the frame given as 'current' last time, so its pyramid is kept. Returns the flow at half size
    // (R16G16_FLOAT, readable), or nullptr when it couldn't be made
    ID3D12Resource* Run(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* previous, ID3D12Resource* current, bool previousIsLast,
                        const Motion& motion, uint32_t width, uint32_t height);

  private:
    static constexpr int kLevels = 3;
    ID3D12Device* _device = nullptr;
    EvoFlowPass_Dx12* _down = nullptr;
    EvoFlowPass_Dx12* _level = nullptr;
    EvoFlowPass_Dx12* _pool = nullptr;
    EvoFlowPass_Dx12* _among = nullptr;
    EvoFlowPass_Dx12* _mend = nullptr;
    ID3D12Resource* _mended = nullptr;
    D3D12_RESOURCE_STATES _mendedState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    bool _mendedNow = false;
    bool Mend(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* like, const Motion& motion);
    EvoFlowPass_Dx12 *_shadeClear = nullptr, *_shadeSum = nullptr, *_shadeSolve = nullptr;
    ID3D12Resource *_sums = nullptr, *_shade[2] = {};
    D3D12_RESOURCE_STATES _sumsState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS, _shadeState[2] = {};
    int _shadeRead = 0;
    bool _shadeValid = false;
    bool LearnShade(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* like, const Motion& motion);
    EvoFlowPass_Dx12* _zonePass = nullptr;
    ID3D12Resource* _zone[2] = {}; // what each 8x8 block usually shows: -1 the world, 1 the HUD (phase 2.4)
    D3D12_RESOURCE_STATES _zoneState[2] = {};
    int _zoneRead = 0;
    bool _zoneValid = false;
    bool LearnZone(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* like, const Motion& motion, uint32_t width, uint32_t height);
    ID3D12Resource *_blocks = nullptr, *_hudOnly = nullptr; // what is returned, and the first of its two passes
    D3D12_RESOURCE_STATES _blocksState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS, _hudOnlyState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    ID3D12Resource* _pyramid[2][kLevels] = {}; // two pyramids: [_cur] is this frame's, [1 - _cur] the previous one
    ID3D12Resource* _flow[kLevels] = {};
    D3D12_RESOURCE_STATES _pyramidState[2][kLevels] = {}, _flowState[kLevels] = {};
    uint32_t _w[kLevels] = {}, _h[kLevels] = {};
    int _cur = 0;
    bool _havePrevious = false;

    bool Ensure(uint32_t width, uint32_t height);
    void To(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* r, D3D12_RESOURCE_STATES& state, D3D12_RESOURCE_STATES want);
    bool Pyramid(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* colour, int set);
};
