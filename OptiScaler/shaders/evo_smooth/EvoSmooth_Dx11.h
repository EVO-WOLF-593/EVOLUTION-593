#pragma once
#include <d3d11.h>
#include <dxgi.h>
#include <cstdint>
#include <utility>

// EVOLUTION-593: smoothing and sharpness on the finished image of a DirectX 11 game, before the menu is drawn and before the
// frame goes to frame generation. It asks nothing of the game: no upscaler, no depth, no motion
namespace EvoSmooth
{
inline bool compare = false;    // left half untouched, not saved
inline double gpuMs = 0.0;      // what it takes on the graphics card
inline const char* state = "";  // why it does not run, empty when it does

bool Wanted();

// What the shaders take, the same in DirectX 11 and 12
struct Constants
{
    int32_t width, height;
    float sharp, threshold;
    uint32_t smooth, split, linear;
    float clean;
};
inline constexpr int kPasses = 4; // clean, sharpen, find the edges, smooth them
Constants Values(int32_t width, int32_t height, DXGI_FORMAT format);
// Read and written as they are, without the sRGB conversion: {typeless, plain}, unknown when it can't be smoothed
std::pair<DXGI_FORMAT, DXGI_FORMAT> Formats(DXGI_FORMAT format);

void Apply(IDXGISwapChain* swapChain);

// The game's own swapchain is presented hidden when frame generation shows the frames: its image is done already
struct Done
{
    Done();
    ~Done();
};
} // namespace EvoSmooth
