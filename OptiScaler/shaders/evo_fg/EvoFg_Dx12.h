#pragma once

// EVOLUTION-593 frame generation (phase 1): writes the frame between the previous presented frame and the current one,
// moved along the game's motion vectors. It runs inside FSR FG's frame generation callback, in place of AMD's generator:
// FSR FG keeps presenting the frames and pacing them.

#include "SysUtils.h"

#include <d3d12.h>
#include <d3dx/d3dx12.h>
#include <dxgi1_6.h>
#include <shaders/Shader_Dx12Utils.h>
#include <shaders/Shader_Dx12.h>
#include "EvoCapture_Dx12.h"
#include "EvoFlow_Dx12.h"
#include "EvoMatch_Dx12.h"
#include "EvoNet_Dx12.h"

#include <atomic>
#include <memory>

#define EvoFg_NUM_OF_HEAPS 16 // four frames in flight, up to three generated each

class EvoFg_Dx12 : public Shader_Dx12
{
  public:
    static constexpr uint32_t kMaxGenerated = 3; // up to x4

    struct Input
    {
        ID3D12Resource* resource = nullptr;
        D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    };

    // For the menu: whether the image without the HUD reaches the generator. 0 no, 1 yes, 2 it arrives with another size or format, 3 it is not the picture on screen
    inline static std::atomic<int> HudlessState { 0 };
    // Graphics card time of the last frames generated, all of a real frame together
    inline static std::atomic<double> GpuMs { 0.0 };

    // For the menu: generator B. 0 not asked for, 1 working, 2 this card cannot, 3 not on this frame (only halfway between two, X2, and with the game's depth)
    inline static std::atomic<int> NetworkState { 0 };

    struct Frame
    {
        Input present;  // the current frame as presented, with the HUD
        Input hudless;  // the current frame without the HUD, when the game gives one
        Input motion;   // the game's motion vectors
        Input depth;    // the game's depth, when available
        bool invertedDepth = false;
        float mvAreaWidth = 0, mvAreaHeight = 0; // the part of the motion texture in use (render or display size)
        float depthAreaWidth = 0, depthAreaHeight = 0; // the part of the depth texture in use (render size)
        int debugView = 0; // 0 normal, 1 motion vectors, 2 still pixels, 3 previous moved, 4 current moved
        float mvScaleX = 1, mvScaleY = 1;
        bool reset = false;
        bool guessed = false; // the motion is another program's guess, not the game's: mended with the picture (phase 6)
        bool farOff = false; // without the guard against what is behind (phase 7), to compare
        bool network = false; // generator B: the neural network over the picture made here (EvoNet_Dx12)
        bool carry = true; // phase 2.0: the motion field; false: the generator as it was in 1.11, to compare
        uint64_t frameId = 0;
    };

    // Writes 'count' generated frames into outputs (in their states, restored after), at 'phases' between the previous frame (0)
    // and this one (1), evenly spaced without them. With none, this frame is only kept for the next; outputs[0] gives the size. False: nothing was written, the
    // caller should use another generator for this frame
    bool Dispatch(ID3D12GraphicsCommandList* cmdList, const Frame& frame, const Input* outputs, uint32_t count, const float* phases = nullptr);

    EvoFg_Dx12(std::string InName, ID3D12Device* InDevice);
    ~EvoFg_Dx12();

  private:
    struct alignas(256) Constants
    {
        float outW, outH;
        float mvTexW, mvTexH;
        float mvAreaW, mvAreaH;
        float mvScaleX, mvScaleY;
        float depthTexW, depthTexH;
        float depthAreaW, depthAreaH;
        float t;
        float hasHudless;
        float hudThreshold;
        float reset;
        float hasDepth;
        float invertedDepth;
        float debugView;
        float hudValid;
        float hasFlow;
        float hasRing, ringW, ringH; // the HUD memory at 1/8 (phase 1.11)
        float hasShade;             // the darkening towards the corners (phase 2.2)
        float hasField;             // the motion field and the previous depth (phase 2.0)
        float farOff;               // without the guard against what is behind (phase 7)
        float network;              // generator B makes the picture
    };

    FrameDescriptorHeap _frameHeaps[EvoFg_NUM_OF_HEAPS];
    EvoMatch_Dx12 _match; // whether the HUD-less image is this frame's
    EvoCapture_Dx12 _capture; // the test bench recording
    std::unique_ptr<EvoFlow_Dx12> _flow; // the optical flow (phase 4)
    std::unique_ptr<EvoField_Dx12> _field; // the motion field and the previous depth (phase 2.0)
    std::unique_ptr<EvoFlowPass_Dx12> _clean; // takes away the specks (phase 2.3)
    std::unique_ptr<EvoNet_Dx12> _net;         // generator B, made the first time it is asked for
    ID3D12Resource* _raw = nullptr;           // the generated frame before that
    D3D12_RESOURCE_STATES _rawState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    uint64_t _flowFrameId = 0;           // the frame the flow last ran for
    ID3D12Resource* _previous = nullptr; // the base of the last frame (HUD-less when there was one)
    ID3D12Resource* _current = nullptr;  // a readable copy of this frame's base
    ID3D12Resource* _present = nullptr;  // a readable copy of the presented frame
    ID3D12Resource* _hud[2] = {};        // the HUD memory: one read, the other written, swapped each frame
    D3D12_RESOURCE_STATES _hudState[2] = {};
    int _hudRead = 0;
    bool _hudValid = false;
    uint64_t _lastFrameId = 0;
    bool _previousValid = false;
    bool _previousHudless = false;

    static void Barrier(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* resource, D3D12_RESOURCE_STATES before,
                        D3D12_RESOURCE_STATES after);
    void StartAgain();
    bool Copy(ID3D12GraphicsCommandList* cmdList, const Input& from, ID3D12Resource** to, const wchar_t* name);
};
