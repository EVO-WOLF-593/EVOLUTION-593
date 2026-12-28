#pragma once
#include "SysUtils.h"
#include <NVNGX_Parameter.h>
#include <upscalers/IFeature_Vk.h>



// OptiFG on Vulkan with a DX12 FG output, the upscaler's inputs are copied to textures shared with D3D12
class UpscalerInputsVkwDx12
{
  public:
    static void UpscaleStart(VkCommandBuffer cmdBuffer, NVSDK_NGX_Parameter* parameters, IFeature_Vk* feature);
    // The upscale is the picture on the screen, not a smaller one the game also makes. Always true without the DX12 bridge
    static bool IsTheFrame(IFeature_Vk* feature);
    static void Shutdown();
};
