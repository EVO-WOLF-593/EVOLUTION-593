#pragma once
#include "EvoSmooth_Dx11.h"
#include <d3d12.h>

// EVOLUTION-593: the same smoothing for DirectX 12 games
namespace EvoSmooth
{
// On the game's image, in the PRESENT state, before the menu is drawn. queue: the one the swapchain was made with
void Apply(IDXGISwapChain* swapChain, ID3D12CommandQueue* queue);

// The image without the HUD that goes to frame generation: the HUD is found by comparing it with the finished image, both
// have to be smoothed alike. Recorded in cmdList; gives back the smoothed copy (NON_PIXEL_SHADER_RESOURCE), the game's own
// is left as it was. nullptr when the finished image of this frame wasn't smoothed, or this one can't be
ID3D12Resource* WithoutHud(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* image, D3D12_RESOURCE_STATES state);
} // namespace EvoSmooth
