#pragma once

// EVOLUTION-593 generator B: a small neural network of ours after generator A. It reads both frames, A's motion field and A's
// optical flow, corrects the motion from coarse to fine and chooses, point by point, which real sample is seen. Ordinary
// compute shaders (precompile/EvoNet.hlsl), any brand; the card has to know 16 bit numbers (shader model 6.2).

#include <d3d12.h>
#include <cstdint>
#include <initializer_list>
#include <vector>

class EvoNet_Dx12
{
  public:
    struct Input // all readable (NON_PIXEL_SHADER_RESOURCE)
    {
        ID3D12Resource *previous = nullptr, *current = nullptr; // the bases
        ID3D12Resource *field = nullptr, *flow = nullptr;       // EvoField_Dx12 at t, EvoFlow_Dx12
        ID3D12Resource* hud = nullptr;                          // A's marks: where the HUD is, A's picture stays. nullptr: nowhere
        float t = 0.5f;
        ID3D12Resource *previousDepth = nullptr, *depth = nullptr; // both frames' depth. nullptr: there is none
        bool nearIsLarge = false;
        float depthArea[2] {}; // the part of it in use
        ID3D12Resource* motion = nullptr; // the game's, as it came: with it and both depths, what stands still is made exactly
        float motionArea[2] {}, motionScale[2] {};
        ID3D12Resource* shade = nullptr; // how the game darkens the corners (EvoFlow_Dx12::Shade)
        bool motionSure = false; // the game's own: 0 is still. Another program's: 0 is not known
    };

    EvoNet_Dx12(ID3D12Device* device);
    ~EvoNet_Dx12();
    bool IsInit() const { return _init; }
    // True: Run will work at this size (its textures are made). A's picture is then not needed, only its marks
    bool Ready(uint32_t width, uint32_t height) { return _init && Make(width, height); }
    // Writes over 'out' (RGBA16F, A's picture, UNORDERED_ACCESS). False: nothing was written, A's picture stands
    bool Run(ID3D12GraphicsCommandList* cmdList, const Input& in, ID3D12Resource* out, uint32_t width, uint32_t height);

  private:
    struct Tex
    {
        ID3D12Resource* r = nullptr;
        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
        uint32_t w = 0, h = 0, slices = 0; // slices 0: not an array
        D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    };
    struct Constants
    {
        uint32_t w0, h0, w, h;
        float t;
        uint32_t slice, first, keepHud;
        float step;
        uint32_t hasWas;
        float wasArea[2], mvArea[2], mvScale[2];
        uint32_t sure, only = 0;
    };
    enum { kPrepare, kPool, kInput0, kInput, kUpdate, kSamples, kUnpack, kFinal, kEdges, kStill, kStrokes, kBusy, kSearch0, kSearch, kSettle, kCamera, kClear, kCarry, kFrom, kFire0, kFire1, kFire2, kOver0, kOver1, kOver, kExact, kNeed0, kNeed1, kNeed, kCross, kConv }; // from kConv on, the layers
    static constexpr uint32_t kSrvs = 23, kUavs = 3, kTable = kSrvs + kUavs, kPasses = 73, kRing = 16;

    ID3D12Device* _device = nullptr;
    ID3D12RootSignature* _root = nullptr;
    std::vector<ID3D12PipelineState*> _pipes;
    ID3D12Resource *_weights = nullptr, *_upload = nullptr;
    bool _uploaded = false, _init = false;
    ID3D12DescriptorHeap* _heap = nullptr; // kRing frames of kPasses tables
    uint32_t _deep = 1; // groups one behind another
    uint32_t _step = 0, _frame = 0, _pass = 0, _w = 0, _h = 0;
    // levels 0 to 3 (1/2, 1/4, 1/8, 1/16): both frames and the motions; per stage: the start, the motion and the choice
    Tex _a[4], _c[4], _p[4], _start[3], _flow[3], _mask[3], _x[4], _y[4][3], _o[4], _votes[2], _edges, _still;
    Tex _strokes[2], _busy, _thin[2], _camera, _carried, _from, _fire, _fireM, _fireA, _fireC, _differ[2], _over0, _over, _count, _left, _tiles[2], _need, _cross; // poles, lamps, wires: the strokes of both frames, how many there are around, and the motion found

    bool Make(uint32_t width, uint32_t height);
    bool MakeTexture(Tex& t, uint32_t w, uint32_t h, uint32_t slices, DXGI_FORMAT format, const wchar_t* name);
    void Drop();
    void Pass(ID3D12GraphicsCommandList* cmdList, int pipe, std::initializer_list<Tex*> read, std::initializer_list<Tex*> write,
              const Constants& k, uint32_t w, uint32_t h, uint64_t weights = 0, bool sameTable = false);
};
