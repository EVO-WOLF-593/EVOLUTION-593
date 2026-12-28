#pragma once

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <d3d12.h>
#include <dxgi1_6.h>

// EVOLUTION-593 (phase 5, x3 and up): AMD's swapchain, in its dll, shows one generated frame per real one and nothing changes that.
// This is our copy of its source, extended to several evenly spaced ones. The x2 keeps using AMD's
namespace EvoSwapchain
{
// The most frames per real one that can be shown without restarting the game (2: AMD's swapchain)
inline std::atomic<int> MultiplierReady = 2;

// capacity: the most generated frames per real one it will be able to show (fixed: textures and buffers)
HRESULT Create(IDXGIFactory* factory, ID3D12CommandQueue* queue, HWND hwnd, const DXGI_SWAP_CHAIN_DESC1* desc,
               const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen, uint32_t capacity, IDXGISwapChain4** out);
HRESULT Create(IDXGIFactory* factory, ID3D12CommandQueue* queue, const DXGI_SWAP_CHAIN_DESC* desc, uint32_t capacity, IDXGISwapChain4** out);
void SetGenerated(uint32_t count); // at once, from the next frame
// Instead of so many per real frame: as many as it takes to reach this number on the screen (EvoTarget.h). 0: no
inline std::atomic<double> TargetFps = 0;  // as asked for, or just under the screen's own rate when it is about the same
inline std::atomic<double> RealFps = 0;    // the game's own, while that is on
inline std::atomic<double> ScreenRate = 0; // the screen's own, counted from what it shows with V-Sync on (the number of Windows is rounded)
inline std::atomic<bool> Vsync = false;
inline std::atomic<double> Late = 0;       // how far behind their moments they are shown, in seconds
inline std::atomic<uint32_t> Queued = 0;   // presented and not on the screen yet
inline float Phases[3] = {};               // when each picture asked of the generator belongs: 0 the previous real frame, 1 this one
void SetTarget(double fps);        // at once
uint32_t LastGenerated();          // for the last real frame; 0: none. With a target, those shown besides the first
struct Pace
{
    double average = 0, low = 0, high = 0; // ms between two shown frames: average, and what 9 out of 10 stay between
};
Pace Pacing();
inline double Waits[4] = {}; // ms the game was held in its last present: earlier frames shown, evened out, generator, its next picture
inline void (*Shown)() = nullptr; // told of each frame handed to the screen (in Vulkan games the menu only sees the real ones)
void RegisterUi(IDXGISwapChain4* swapChain, const void* ffxApiResource, uint32_t flags);
void SetFramePacing(IDXGISwapChain4* swapChain, void* tuning);
} // namespace EvoSwapchain
