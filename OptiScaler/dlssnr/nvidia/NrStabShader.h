#pragma once
// Stabiliser for a model that works at reduced resolution: the model's edit goes through a private DLSS (DLAA) with the
// game's depth and motion, so it holds still from frame to frame. The idea (the edit carried on a 0.5 grey) is that of
// Superior Scaling in janblade/OptiScaler-F5-DLSSNR-Multipass and mattjaas's v59 (GPL-3.0); this is a small
// stand-alone version of it, compiled at run time. Entry points: Guides, Encode, Decode.
#include <cstdint>

namespace NrNv
{
struct alignas(256) StabConstants
{
    uint32_t width, height;             // model resolution
    uint32_t motionX, motionY;          // the game's motion region
    uint32_t motionWidth, motionHeight;
    uint32_t depthX, depthY;            // the game's depth region
    uint32_t depthWidth, depthHeight;
    float mvScaleX, mvScaleY;           // the game's scale: raw vectors to pixels of the motion region
};

inline constexpr char kStabShader[] = R"(
cbuffer Params : register(b0)
{
    uint2 gSize;
    uint2 gMotionBase;
    uint2 gMotionSize;
    uint2 gDepthBase;
    uint2 gDepthSize;
    float2 gMvScale;
};

Texture2D<float4> t0 : register(t0);
Texture2D<float4> t1 : register(t1);
Texture2D<float4> t2 : register(t2);

float3 Finite(float3 v, float3 fallback)
{
    return float3(isfinite(v.x) ? v.x : fallback.x, isfinite(v.y) ? v.y : fallback.y,
                  isfinite(v.z) ? v.z : fallback.z);
}

#if defined(STAB_GUIDES)
// t0 the game's motion, t1 the game's depth -> both on the model's grid, vectors in model pixels
RWTexture2D<float> uDepth : register(u0);
RWTexture2D<float2> uMotion : register(u1);

[numthreads(8, 8, 1)]
void Guides(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= gSize.x || id.y >= gSize.y)
        return;
    float2 uv = (float2(id.xy) + 0.5) / float2(gSize);
    uint2 m = gMotionBase + min(uint2(uv * float2(gMotionSize)), gMotionSize - 1);
    uint2 d = gDepthBase + min(uint2(uv * float2(gDepthSize)), gDepthSize - 1);
    float2 mv = t0.Load(int3(m, 0)).xy * gMvScale / float2(gMotionSize) * float2(gSize);
    float depth = t1.Load(int3(d, 0)).x;
    uMotion[id.xy] = float2(isfinite(mv.x) ? mv.x : 0.0, isfinite(mv.y) ? mv.y : 0.0);
    uDepth[id.xy] = isfinite(depth) ? depth : 0.0;
}
#else
RWTexture2D<float4> uColour : register(u0);

#if defined(STAB_ENCODE)
// t0 what the model read, t1 its answer -> the edit around 0.5
[numthreads(8, 8, 1)]
void Encode(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= gSize.x || id.y >= gSize.y)
        return;
    int3 p = int3(id.xy, 0);
    float3 input = Finite(t0.Load(p).rgb, 0.0);
    float3 answer = Finite(t1.Load(p).rgb, input);
    uColour[id.xy] = float4(clamp(0.5 + (answer - input), 0.0, 65504.0), 1.0);
}
#else
// t0 what the model read, t1 the stabilised edit, t2 the unstabilised answer (alpha kept)
[numthreads(8, 8, 1)]
void Decode(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= gSize.x || id.y >= gSize.y)
        return;
    int3 p = int3(id.xy, 0);
    float3 input = Finite(t0.Load(p).rgb, 0.0);
    float3 edit = Finite(t1.Load(p).rgb, 0.5) - 0.5;
    uColour[id.xy] = float4(max(input + edit, 0.0), t2.Load(p).a);
}
#endif
#endif
)";
} // namespace NrNv
