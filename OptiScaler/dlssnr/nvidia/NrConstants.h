#pragma once
// Constant buffer of the colour codec, copied from wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass v0.10.3.3 (GPL-3.0).
// The layout must match NrShader.h.
#include <cstddef>
#include <cstdint>

namespace NrNv
{
struct alignas(256) DlssNrConstants
{
    uint32_t Mode;
    float WhitePoint;

    uint32_t Width;
    uint32_t Height;

    // How much of the model's edit lands, and how much of it is allowed to be colour rather than
    // luminance. Separating the two is what keeps saturated highlights from shifting hue.
    float TransferStrength;
    float ColourStrength;

    uint32_t DebugView;

    // A ceiling on how far a pixel may be brightened. The transfer is a ratio, and a ratio against a
    // near-black proxy pixel is unbounded without one.
    float MaxRatio;

    // Set when the game's buffer is already tone-mapped, in which case there is nothing to convert
    // and the transfer is the identity.
    uint32_t Passthrough;

    float MvScaleX;
    float MvScaleY;

    // Depth and motion vectors come from the upscaler's inputs and so may be at render resolution
    // while colour and output are at display resolution.
    uint32_t GuideWidth;
    uint32_t GuideHeight;

    // Showing the pass against itself. 0 off, 1 side by side, 2 a wipe.
    //
    // Both are drawn by the resolve rather than by a pass of their own, because the resolve is the
    // one place that already holds the frame as the upscaler produced it and the frame the model
    // edited. Comparing them anywhere else would mean keeping a second copy of one of them.
    uint32_t CompareMode;
    float CompareSplit;

    // How much of the frame side by side shows. 1 fits the whole thing at its right shape and
    // letterboxes what is left over; 2 fills the half and crops to the middle instead.
    float CompareZoom;

    // Which side the edited frame is on. Swapping matters because the eye is not even-handed about
    // left and right, so a difference can look like an improvement purely from where it sits.
    uint32_t CompareSwap;

    // Below-size reconstruction: 0 classic, 1/2 matched residual spatial/DLSS,
    // 3/4 relative lighting and chromaticity spatial/DLSS, 5 edge-aware. Native size bypasses resizing.
    //
    // Classic composes the model's own low-resolution picture against the full-resolution frame, so
    // the two disagree by the blur the downsample introduced as well as by the edit -- and the
    // composition reads that disagreement as headroom the frame has and the model never saw. Matched
    // residual takes only the model's *difference* from low resolution and lays it on the frame's own
    // full-resolution proxy, so the two pictures being compared are at the same scale and the only
    // thing carried up from small is the edit itself.
    //
    // The idea and the cube-scaled residual are hhkbble's, from the multi-pass PR against this fork.
    uint32_t Transfer;

    // What the debug views are multiplied by on their way out.
    //
    // They have to be scaled into the frame's units or the game's tonemapper shows them wrong, but
    // scaling them by the live white point makes the instrument move with the thing being measured:
    // two captures at different exposures then differ by the exposure, whatever the edit did. This
    // is the user's own multiplier, independent of the image's brightness.
    float DebugScale;

    // The reversible-proxy mode. 0 soft knee + our composition (default), 1 unclipped Neutwo proxy +
    // our composition, 2 Neutwo proxy + pure-inverse replace (model's answer straight back, no
    // composition). Trailing field, mirroring the shader's cbuffer, so the layout stays a flat run of
    // 4-byte scalars that C++ and HLSL agree on.
    uint32_t ReversibleMode;

    // 0 = output the clean upscaler frame (the pass still runs, so Hold frame keeps a frozen frame
    // to A/B against), 1 = apply the model's edit. Trailing scalar, mirrored in the shader cbuffer.
    uint32_t ApplyModel;

    uint32_t Reserved;   // Preserve the shared constant-buffer layout.
    float ResidualScale; // Scene pre-exposure used to encode/decode the private residual carrier.
    // Optional colour-based final-composition mask. Not the runtime's semantic mask.
    uint32_t SkinProtection;
    uint32_t ShowSkinMask;
    float SkinDetail;
    float SkinColour;
    float EnvironmentDetail;
    float EnvironmentColour;

    // ResidualAcrossRR v2 only (dlssnr_residual.hlsl). History blend rate for the MV-reprojected
    // accumulator, 0..1. Read only by that separate shader; dlssnr.hlsl never declares it. Appended
    // here rather than in a new struct so DispatchResidualPass reuses the existing constant upload --
    // it lands inside the 256-byte alignas padding, so sizeof(DlssNrConstants) is unchanged.
    float ResidualBlend;
    uint32_t ResidualHistoryValid;
    uint32_t ResidualMotionBaseX;
    uint32_t ResidualMotionBaseY;
    float ReplaceDetailStrength;
    float ModelWorkScale;
    float ResidualConfidenceSensitivity;
    uint32_t ExposureMode;
    float PreExposure;
    float ExposureTrim;
    float ExposureProtection;
    uint32_t ExposureAnchorCount;
    uint32_t ExposureSourceWidth;
    uint32_t ExposureSourceHeight;
    uint32_t ExposurePadding;
    float ExposureAnchors[16]; // Eight float2 pairs, packed as four float4s in HLSL.
    float HaloSuppression;
    float HaloBrightSuppression;
    float HaloRadius;
    uint32_t HistoryRejection;
};
static_assert(sizeof(DlssNrConstants) == 256);
static_assert(offsetof(DlssNrConstants, ExposureAnchors) == 176);
static_assert(offsetof(DlssNrConstants, HistoryRejection) == 252);
} // namespace NrNv
