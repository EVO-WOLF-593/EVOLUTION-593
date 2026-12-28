#pragma once
// optiscaler-renegado: connects the NVIDIA Neural Rendering pass (NrNvidia.h) to OptiScaler's Direct3D 12 upscaling.
// Radeon keeps ILION's own provider (dlssnr/mochi); nothing here runs unless the primary GPU is NVIDIA.

#include "NrNvidia.h"

class IFeature_Dx12;

namespace NrNvBridge
{
bool Supported(); // the primary GPU is NVIDIA

// What BeforeUpscale changed, to be given back to Restore
struct Swap
{
    bool before = false;              // NR belongs before the upscaler this frame: don't call AfterUpscale
    ID3D12Resource* game = nullptr;   // the game's colour, while the parameters point at our edited copy
    bool typed = false;               // how the game had set it
};

// Before the upscaler reads its input (only does something with "before upscaling" chosen)
Swap BeforeUpscale(ID3D12GraphicsCommandList* cmd, NVSDK_NGX_Parameter* params, IFeature_Dx12* feature);
void Restore(NVSDK_NGX_Parameter* params, const Swap& swap);

// After the upscaler has written its output, on the same command list
void AfterUpscale(ID3D12GraphicsCommandList* cmd, NVSDK_NGX_Parameter* params, IFeature_Dx12* feature);

void Shutdown(); // NGX is shutting down

NrNv::Status GetStatus();
bool RecentlyActive(); // the model processed a frame in the last second
} // namespace NrNvBridge
