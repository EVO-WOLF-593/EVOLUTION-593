#pragma once
// Constant buffer of NrReuseShader.h, from janblade/OptiScaler-F5-DLSSNR-Multipass (GPL-3.0). Modes: 0 capture,
// 2 save motion, 3 compose motion, 5 estimate (moved detail and its trust), 6 fill.
#include <cstdint>

namespace NrNv
{
struct alignas(256) DlssNrDetailReuseConstants
{
    uint32_t Mode;
    uint32_t WorkWidth;
    uint32_t WorkHeight;
    uint32_t MotionWidth;
    uint32_t MotionHeight;
    uint32_t MotionBaseX;
    uint32_t MotionBaseY;
    uint32_t DepthWidth;
    uint32_t DepthHeight;
    uint32_t DepthBaseX;
    uint32_t DepthBaseY;
    uint32_t DepthInverted;
    float MvScaleX; // the game's scale: raw vectors -> pixels of the motion subrect
    float MvScaleY;
    float DepthTolerance; // relative depth outside the saved 2x2 range still trusted fully; trust is gone at twice it
    float ClipGamma;      // half-width of the colour box around the current 3x3 mean, in standard deviations
    float ClipFalloff;    // distance outside the box, in standard deviations, over which trust fades to zero
    float SigmaFloor;     // smallest standard deviation used (proxy units), so flat areas do not reject on noise
    float Steady;         // full frames: how far the new detail is pulled toward the moved previous detail (0..1)
    uint32_t DebugView;   // Reproject / Fill: paint dropped detail magenta (Fill: filled detail cyan)
    float FillStrength;   // Fill: how much of the neighbours' detail goes into dropped pixels (0..1)
    float FillRadius;     // Fill: outer radius of the neighbour search, in working-size pixels
    // Which curve decodes a Replace answer (DlssNrReplaceCurve). Not None: a moved change lands as the difference or as
    // the ratio of light it made at its source, whichever moves the pixel less, since the decode's inverse amplifies a
    // moved difference of proxy values without bound near white.
    uint32_t ReplaceCurve;
    // A moved sample is distrusted where the current vectors at the place it came from differ from this pixel's own by
    // more than this share of (its length + 1), in working-size pixels: something else moves there now. 0 is off.
    float MotionReject;
    // Steady: a difference between the full frame and the moved detail smaller than this (proxy units; about one 8-bit step) is
    // taken as none, so rounding does not show the two apart. 0 is off.
    float SteadyDeadZone;
    // Reproject / Estimate: t5 holds an outside opinion of each pixel's history, distrust 0..1 in .r at any size
    // (DlssNrFrameInfo::HistoryDistrust; Optical F5Low's trust mask on native input), which scales the moved detail's
    // trust. 0: none, and t5 is a stand-in that is not read.
    uint32_t HistoryDistrust;
    // A reused frame that another reused frame may follow (every 3rd frame). Reproject / Fill: also write to u1 how
    // much of each pixel's detail is real (its trust plus what Fill put in). Capture: t3 holds that, and it is saved
    // as the detail's validity, so the next reused frame does not move "no detail" on as if it were detail.
    uint32_t CarryTrust;
};
static_assert(sizeof(DlssNrDetailReuseConstants) == 256);
} // namespace NrNv
