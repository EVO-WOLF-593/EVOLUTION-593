// EVOLUTION-593 frame generation: the frame between two presented frames.
//
// Motion vectors follow the FSR / DLSS convention: for a pixel of the current frame, the offset to where it was in the
// previous frame, in pixels of the motion-vector grid once multiplied by MvScale.
// For an output pixel at time T (0 = previous frame, 1 = current frame) we look for the current-frame position c whose
// object passes through this pixel at T:  uv = c + (1 - T) * d(c)  ->  c = uv - (1 - T) * d(c), solved by iterating.
// The previous-frame position of that object is c + d(c). Both frames are sampled there. They are blended only where
// they agree closely; anywhere else the current frame, moved, is used alone: two copies that don't line up would show
// as a ghost, one copy moved can at worst stretch an edge (phase 1.2).
//
// Phase 1.4: each pixel picks among three motions by how well the frames match (see CSMain). Phase 1.1:
// - Edges: the vector read at a position is the one of the nearest surface (by depth) in its 3x3 neighbourhood, so an
//   object's edge moves with the object and not with what is behind it.
// - Still pixels: what is the same in both frames at the same place, while the world under it moves, is the HUD or
//   something fixed to the screen. It stays where it is, from the current frame.
// - With a HUD-less image, the HUD (present - hudless) is taken from the current frame as it is, never moved.

// Tuning, so the test bench can try values with --define (the game uses these defaults)
#ifndef EVO_AGREE_LO
#define EVO_AGREE_LO 0.08 // below this difference both samples are blended (bench: 0.08/0.25 best)
#endif
#ifndef EVO_AGREE_HI
#define EVO_AGREE_HI 0.25 // above it the current sample is used alone
#endif
#ifndef EVO_SHARP
#define EVO_SHARP 1 // 1: Catmull-Rom sampling of the colour (bench: +0.7 dB)
#endif
#ifndef EVO_DILATE
#define EVO_DILATE 1 // 1: the vector of the nearest surface in a 3x3 neighbourhood
#endif
#ifndef EVO_EDGE_STEP
#define EVO_EDGE_STEP 1.0 // how far around a sample a depth jump is looked for, in depth texels (bench: 1.0 beats 1.5, 2.5)
#endif
#ifndef EVO_BIAS_ZERO
#define EVO_BIAS_ZERO 1.15 // preference against "no motion"
#endif
#ifndef EVO_BIAS_BACK
#define EVO_BIAS_BACK 1.10 // preference against "background motion"
#endif

#ifndef EVO_HUD
#define EVO_HUD 1 // 1: the HUD memory (below)
#endif
#ifndef EVO_CAND_RAW
#define EVO_CAND_RAW 0 // 1: a fourth candidate, the raw vector (bench: worse at edges, off)
#endif
#ifndef EVO_EDGE_SINGLE
#define EVO_EDGE_SINGLE 1 // 1: no blending at object edges (a depth jump next to the sample): one frame only (no faint double edge)
#endif
#ifndef EVO_STILL_SINGLE
#define EVO_STILL_SINGLE 1 // 1: no blending where "no motion" won (the minimap turning, see-through HUD)
#endif
#ifndef EVO_HUD_GROW
#define EVO_HUD_GROW 1 // n: a pixel within n pixels of the HUD memory is kept in place too (the soft edges of letters)
#endif
#ifndef EVO_FLOW_CAND
#define EVO_FLOW_CAND 1 // 1: the optical flow (EvoFlow.hlsl, bound at t6) is one more candidate motion
#endif
#ifndef EVO_FLOW_TAPS
#define EVO_FLOW_TAPS 2 // 1: the 4 flow texels around the spot are tried too, unblended; 2: the 3x3 (bench: +0.27 dB at edges)
#endif
#ifndef EVO_GAME_TAPS
#define EVO_GAME_TAPS 1 // 1: the game's vectors 2 texels around are tried too: another surface's motion, at an edge (bench: +0.13 dB at edges)
#endif
#ifndef EVO_GAME_TAP_DIST
#define EVO_GAME_TAP_DIST 2.0 // how far, in vector texels
#endif
#ifndef EVO_TAPS_GATE
#define EVO_TAPS_GATE 0.05 // both kinds of taps are tried only while the best motion matches worse than this (phase 3.4)
#endif
#ifndef EVO_FLOW_GATE
#define EVO_FLOW_GATE 0.0 // the flow is tried only where the other candidates match worse than this (0: always)
#endif
#ifndef EVO_BIAS_FLOW
#define EVO_BIAS_FLOW 1.0 // preference against the flow
#endif
#ifndef EVO_REFINE
#define EVO_REFINE 0 // 1: where the best motion still matches badly, search around it (bench 1.10: off is better once the flow and vector taps are in)
#endif
#ifndef EVO_REFINE_COST
#define EVO_REFINE_COST 0.05 // the match above which the search runs
#endif
#ifndef EVO_REFINE_FAR
#define EVO_REFINE_FAR 0 // 1: the search also goes to 16 and 24 pixels (bench: worse, false matches)
#endif
#ifndef EVO_REFINE_GAIN
#define EVO_REFINE_GAIN 0.5 // a searched motion is taken only when it matches this much better (bench: 0.5 best; 0.7, 0.85 worse)
#endif
#ifndef EVO_PATCH_STEP
#define EVO_PATCH_STEP 1.0 // distance in pixels between the taps of the match (bench: 1 beats 1.5 and 2)
#endif
#ifndef EVO_HUD_SIDE
#define EVO_HUD_SIDE 0 // 1: a motion with only one of its samples on the HUD takes the other frame alone (bench: worse on the HUD, off)
#endif
#ifndef EVO_HUD_SIDE_COST
#define EVO_HUD_SIDE_COST 0.08 // the match such a motion is given, as it can't be measured
#endif
#ifndef EVO_OCCLUDE
#define EVO_OCCLUDE 1 // 1: when the motion of what is behind wins but the current frame shows something nearer there, the previous frame alone
#endif
#ifndef EVO_CROSS
#define EVO_CROSS 1 // 1: a motion whose path goes through the HUD (in one side of the minimap's ring and out the other) is not the world's (phase 1.11)
#endif
#ifndef EVO_CROSS_SKIP
#define EVO_CROSS_SKIP 1 // 1: the stretches without HUD are jumped over (phase 2.5; 0: every step, the same picture four times slower)
#endif
#ifndef EVO_CROSS_COST
#define EVO_CROSS_COST 1.0 // what such a motion is charged
#endif
#ifndef EVO_FIELD
#define EVO_FIELD 1 // 1: the first motion tried is that of the surface carried to this spot (EvoField.hlsl, phase 2.0)
#endif
#ifndef EVO_FIELD_BIAS
#define EVO_FIELD_BIAS 0.05 // preference for it: the others have to match this much better
#endif
#ifndef EVO_SURE
#define EVO_SURE 0.03 // the carried motion is taken without trying the others when the frames match this well under it (phase 2.1; below 0: never)
#endif
#ifndef EVO_SLIP
#define EVO_SLIP 1 // a still background hidden by something that moves counts as moving too (phase 3.2; 0: off)
#endif
#ifndef EVO_FIELD_SLOW
#define EVO_FIELD_SLOW 6.0 // with less motion than this around, EVO_FIELD_BIAS_HUD is used: every way works and the closest match looks best...
#endif
#ifndef EVO_FIELD_FAST
#define EVO_FIELD_FAST 24.0 // ...and from this on EVO_FIELD_BIAS, in pixels between two real frames
#endif
#ifndef EVO_FIELD_BIAS_HUD
#define EVO_FIELD_BIAS_HUD 0.9 // the same near and inside the HUD, where the game's vectors are not those of the picture
#endif
#ifndef EVO_COVER_COST
#define EVO_COVER_COST -1.0 // the match it is given where only one frame shows the surface, as the two can't be compared (below 0: it is taken, phase 2.1)
#endif
#ifndef EVO_COVER_MATCH
#define EVO_COVER_MATCH 0.03 // below this the two frames match, so nothing covers anything
#endif
#ifndef EVO_COVER_BOTH
#define EVO_COVER_BOTH 1.0 // charged when neither frame shows the surface
#endif
#ifndef EVO_HUD_COVERS
#define EVO_HUD_COVERS 5 // the HUD covers the world too, so the frame that has it at its sample does not show the surface: 1 by the HUD memory, 2 by what stays still there while the world moves, 4 by what moves little there (the optical flow) while the world moves a lot; added up
#endif
#ifndef EVO_OWN_NEED
#define EVO_OWN_NEED 0.4 // ...looked for only where the two frames differ more than this under the world's motion
#endif
#ifndef EVO_OWN_SHARE
#define EVO_OWN_SHARE 0.2 // moving by less than this share of the world's motion is not being part of it (the minimap turning)
#endif
#ifndef EVO_OWN_MATCH
#define EVO_OWN_MATCH 0.08 // ...when the two frames match this well that way
#endif
#ifndef EVO_FIELD_CROSS
#define EVO_FIELD_CROSS 0 // 1: the carried motion is also turned down for going through the HUD (not needed: both its ends are checked)
#endif
#ifndef EVO_COVER_RATIO
#define EVO_COVER_RATIO 1.5 // how much nearer the thing in front has to be
#endif
#ifndef EVO_VIEW
#define EVO_VIEW 0 // the test bench forces a diagnostic view with this
#endif
#ifndef EVO_HUD_DIFF
#define EVO_HUD_DIFF 0.025 // a pixel this close in both frames, at the same place, looks still (bench: 0.04)
#endif
#ifndef EVO_HUD_MOTION
#define EVO_HUD_MOTION 2.0 // ...while the world under it moves at least this many pixels
#endif
#ifndef EVO_SHADE
#define EVO_SHADE 1 // 1: brightness is corrected for the game's darkening towards the corners (phase 2.2)
#endif
#ifndef EVO_HUD_PROOF
#define EVO_HUD_PROOF 0.35 // ...and the world's motion must match worse than staying still by this much, or it proves nothing: a flat wall, a dark floor (phase 2.1; 0: off)
#endif
#ifndef EVO_HUD_DOUBT
#define EVO_HUD_DOUBT 0.98 // what the memory keeps, frame by frame, where nothing is proved
#endif
#ifndef EVO_HUD_RISE
#define EVO_HUD_RISE 0.35 // how fast a still pixel becomes HUD
#endif
#ifndef EVO_HUD_FALL
#define EVO_HUD_FALL 0.6 // how fast a pixel that changed stops being HUD
#endif

#ifndef EVO_HUD_DIFF_TRUST
#define EVO_HUD_DIFF_TRUST 0.045 // EVO_HUD_DIFF for a fully trusted pixel: see-through signs change a little with what is behind
#endif
#ifndef EVO_HUD_TRUST
#define EVO_HUD_TRUST 1 // 1: what has been HUD for long is forgotten slower (phase 2.3)
#endif
#ifndef EVO_HUD_TRUST_UP
#define EVO_HUD_TRUST_UP 0.08 // how fast that trust grows, for each frame that proves it
#endif
#ifndef EVO_HUD_TRUST_FALL
#define EVO_HUD_TRUST_FALL 0.96 // what a fully trusted pixel keeps of the memory in a frame where it changed (EVO_HUD_FALL without trust)
#endif
#ifndef EVO_HUD_ANYFALL
#define EVO_HUD_ANYFALL 1 // 1: a pixel that changes is forgotten even where the world's vectors stay still (over Geralt)
#endif

#ifndef EVO_HUD_NOW
#define EVO_HUD_NOW 1 // 1: what proves to stay still in this very frame is kept in place at once, before the memory knows it (phase 2.5)
#endif
#ifndef EVO_DOUBT
#define EVO_DOUBT 0.04 // where the two frames match worse than this under what was chosen, the pixel is in doubt (phase 2.3)
#endif

#ifndef EVO_DOUBT_MOTION
#define EVO_DOUBT_MOTION 16.0 // ...and the world moves more than this many pixels there: with less, what stands out is detail
#endif

#ifndef EVO_FIRE
#define EVO_FIRE 1 // 1: a flame goes with what holds it, not with the wall behind it, whose vectors the game gives it (phase 2.6)
#endif
#ifndef EVO_FIRE_MATCH
#define EVO_FIRE_MATCH 0.08 // a flame is only what does not match under the world's motion: a lit wall does
#endif

// Phase 7: the wall behind matches itself perfectly, so inside an arm whose own motion fits badly some pixels took the
// wall's and showed it through the arm. Where something near was carried to, a motion clearly different from its own that
// leads to what is farther, in either frame, is charged this (bench: 23 recordings, none worse)
#ifndef EVO_FAR_COST
#define EVO_FAR_COST 2.0 // 0: off
#endif
#ifndef EVO_FAR_RATIO
#define EVO_FAR_RATIO 1.5 // how much farther
#endif
#ifndef EVO_FAR_ONE
#define EVO_FAR_ONE 1 // 1: in either frame is enough
#endif
#ifndef EVO_FAR_STILL
#define EVO_FAR_STILL 0 // 1: what stays still on the screen is charged as well (it broke letters)
#endif
#ifndef EVO_FAR_MOVES
#define EVO_FAR_MOVES 16.0 // ...only a motion this many pixels away from that of the surface here: with less, among leaves, every way is about right
#endif

cbuffer Params : register(b0)
{
    float2 OutSize;       // output (display) size in pixels
    float2 MvTexSize;     // size of the motion-vector texture
    float2 MvAreaSize;    // the part of it that holds this frame's vectors (render size, or display size)
    float2 MvScale;       // the game's scale to pixels of that area
    float2 DepthTexSize;  // size of the depth texture
    float2 DepthAreaSize; // the part of it in use (render size)
    float T;              // time of the generated frame, 0..1
    float HasHudless;     // 1 when Current and Previous are HUD-less and Present has the HUD
    float HudThreshold;   // difference above which a pixel is HUD; 0: the HUD is put on by the cleaning, after this (phase 2.6)
    float Reset;          // 1: no usable previous frame, the current one is shown
    float HasDepth;       // 1 when Depth holds this frame's depth
    float GivenInverted;  // 1: near is 1, far is 0
    float DebugView;      // 0 normal, 1 motion vectors, 2 HUD memory and chosen motion, 3 previous moved, 4 current moved
    float HudValid;       // 1 when HudIn holds the HUD memory of the frames before
    float HasFlow;        // 1 when FlowTex holds this frame's optical flow
    float HasRing;        // 1 when HudBlocks holds the HUD memory at 1/8
    float2 RingSize;      // size of that grid
    float HasShade;       // 1 when Shade holds what was learnt of the darkening towards the corners
    float HasField;       // 1 when Field and PrevDepth hold this frame's motion field and the previous frame's depth; 2: and the motion is a guess (phase 6)
    float FarOff;         // 1: without EVO_FAR_COST, to compare
    float Network;        // 1: generator B makes the picture; only the HUD memory and what is HUD are done here
};

Texture2D<float4> Previous : register(t0); // previous frame (HUD-less when available)
Texture2D<float4> Current : register(t1);  // current frame (HUD-less when available)
Texture2D<float4> Present : register(t2);  // current frame as presented, with the HUD
Texture2D<float2> Motion : register(t3);   // the game's motion vectors
Texture2D<float> Depth : register(t4);     // the game's depth
Texture2D<float2> HudIn : register(t5);    // the HUD memory so far: 1 HUD, 0 world
Texture2D<float2> FlowTex : register(t6); // the optical flow at half size (uv units), when EVO_FLOW_CAND
Texture2D<float> HudBlocks : register(t7); // 1 where an 8x8 block holds HUD, 0.25 where it is among HUD (EvoFlow.hlsl EVO_PASS_HUDPOOL, _HUDAMONG)
Texture2D<float> PrevDepth : register(t8); // the previous frame's depth, same area and convention
Texture2D<float4> Field : register(t9);    // the motion field (EvoField.hlsl): motion, nearness, 1 carried / 0 uncovered
Texture2D<float> Shade : register(t10);    // its three numbers (EvoFlow.hlsl EVO_PASS_SHADESOLVE)
RWTexture2D<float4> Output : register(u0);
RWTexture2D<float2> HudOut : register(u1); // the HUD memory, updated with this frame: x how sure, y for how long (phase 2.3)

SamplerState Linear : register(s0);

float Luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }

// Some games give the distance in metres instead of the card's depth (007 First Light, for Ray Reconstruction, and below 0).
// Turned into the usual one, near / distance, which never leaves 0..1: without it nothing was in front of anything (phase 4.4)
// Others (Control) give it the other way round, 1 far. Turned over it is near / distance too, and everything is compared as
// a part of the distance: with a fixed step, legs a few metres away were not in front of the stairs behind (phase 4.5)
static const float InvertedDepth = 1.0; // from UsualDepth on
float UsualDepth(float z)
{
    if (z >= 0.0 && z <= 1.0)
        return GivenInverted > 0.5 ? z : 1.0 - z;
    return min(0.1 / abs(z), 1.0);
}

float DepthAt(float2 uv)
{
    const int2 texel = int2(clamp(uv, 0.0, 1.0) * DepthAreaSize);
    const float z = UsualDepth(Depth.Load(int3(min(texel, int2(DepthTexSize) - 1), 0)));
    return InvertedDepth > 0.5 ? 1.0 - z : z; // smaller is nearer
}

// The motion at uv, in uv units (current -> previous): the vector of the nearest surface around it
float2 MotionAt(float2 uv)
{
    const float2 mvTexel = 1.0 / MvAreaSize;
    float2 best = uv;

    if (HasDepth > 0.5 && EVO_DILATE)
    {
        float nearest = 2.0;
        [unroll] for (int y = -EVO_DILATE; y <= EVO_DILATE; y++)
        {
            [unroll] for (int x = -EVO_DILATE; x <= EVO_DILATE; x++)
            {
                const float2 at = uv + float2(x, y) * mvTexel;
                const float z = DepthAt(at);
                if (z < nearest)
                {
                    nearest = z;
                    best = at;
                }
            }
        }
    }

    const int2 texel = int2(clamp(best, 0.0, 1.0) * MvAreaSize);
    const float2 mv = Motion.Load(int3(min(texel, int2(MvTexSize) - 1), 0));
    return mv * MvScale / MvAreaSize;
}

// The game's vector at uv as it is, in uv units
float2 RawMotionAt(float2 uv)
{
    const int2 texel = int2(clamp(uv, 0.0, 1.0) * MvAreaSize);
    return Motion.Load(int3(min(texel, int2(MvTexSize) - 1), 0)) * MvScale / MvAreaSize;
}

// The vector of what is behind: the farthest surface in a wider neighbourhood (for what an object uncovers)
float2 BackgroundMotionAt(float2 uv, out float farthestDepth)
{
    farthestDepth = 1.0;
    if (HasDepth < 0.5)
        return RawMotionAt(uv);
    const float2 step = 3.0 / MvAreaSize;
    float farthest = -1.0;
    float2 best = uv;
    [unroll] for (int y = -2; y <= 2; y++)
    {
        [unroll] for (int x = -2; x <= 2; x++)
        {
            const float2 at = uv + float2(x, y) * step;
            const float z = DepthAt(at);
            if (z > farthest)
            {
                farthest = z;
                best = at;
            }
        }
    }
    farthestDepth = farthest;
    return RawMotionAt(best);
}

// True when depth a (from DepthAt) is clearly nearer than depth b
bool MuchNearer(float a, float b)
{
    if (InvertedDepth > 0.5)
        return (1.0 - a) > (1.0 - b) * 1.5 + 1e-6;
    return b - a > 0.02;
}

bool Inside(float2 uv) { return all(uv >= 0.0) && all(uv <= 1.0); }

// How different two colours are, relative to their brightness
float Difference(float3 a, float3 b)
{
    const float3 d = abs(a - b);
    return max(d.r, max(d.g, d.b)) / max(0.06, max(Luma(a), Luma(b)));
}

// A colour sample: bilinear, or Catmull-Rom (9 bilinear taps) when EVO_SHARP
float4 SampleColour(Texture2D<float4> tex, float2 uv)
{
#if EVO_SHARP
    const float2 pos = uv * OutSize - 0.5;
    const float2 f = frac(pos), t1 = floor(pos) + 0.5;
    const float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    const float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f);
    const float2 w12 = w1 + w2, o12 = w2 / w12;
    const float2 a = (t1 - 1.0) / OutSize, m = (t1 + o12) / OutSize, b = (t1 + 2.0) / OutSize;
    float4 r = 0.0;
    r += tex.SampleLevel(Linear, float2(a.x, a.y), 0) * w0.x * w0.y;
    r += tex.SampleLevel(Linear, float2(m.x, a.y), 0) * w12.x * w0.y;
    r += tex.SampleLevel(Linear, float2(b.x, a.y), 0) * w3.x * w0.y;
    r += tex.SampleLevel(Linear, float2(a.x, m.y), 0) * w0.x * w12.y;
    r += tex.SampleLevel(Linear, float2(m.x, m.y), 0) * w12.x * w12.y;
    r += tex.SampleLevel(Linear, float2(b.x, m.y), 0) * w3.x * w12.y;
    r += tex.SampleLevel(Linear, float2(a.x, b.y), 0) * w0.x * w3.y;
    r += tex.SampleLevel(Linear, float2(m.x, b.y), 0) * w12.x * w3.y;
    r += tex.SampleLevel(Linear, float2(b.x, b.y), 0) * w3.x * w3.y;
    return max(r, 0.0);
#else
    return tex.SampleLevel(Linear, uv, 0);
#endif
}

// True when the straight path from a to b goes into the HUD and out of it again: across the minimap's ring, so one end
// is inside the minimap and the other outside, and the motion can't be the world's. Read on the 1/8 grid, so a thin
// ring is not missed; the HUD the path starts or ends in doesn't count (a pixel next to the ring)
bool CrossesHud(float2 a, float2 b)
{
    if (!EVO_CROSS || HasRing < 0.5 || HudValid < 0.5)
        return false;
    const float2 span = (b - a) * OutSize;
    const float len = length(span);
    if (len < 12.0)
        return false;
    const int steps = (int) clamp(len / 4.0, 3.0, 64.0);
    int state = 0; // 0 still in the HUD the path starts in, 1 outside, 2 inside again after being outside
    const float stride = len / steps;
    [loop] for (int i = 0; i <= steps; i++)
    {
        const float2 q = lerp(a, b, i / (float) steps);
        const float block = HudBlocks.Load(int3(clamp(int2(q * RingSize), int2(0, 0), int2(RingSize) - 1), 0));
        const bool on = block > 0.5;
#if EVO_CROSS_SKIP
        if (block < -1.0 && state != 2) // no HUD nearer than that many blocks: those steps can't find any (same result, far fewer reads)
        {
            state = 1;
            i += max(0, (int) floor((-block - 1.0) * 8.0 / stride) - 1);
            continue;
        }
#endif
        if (state == 0 && !on)
            state = 1;
        else if (state == 1 && on)
            state = 2;
        else if (state == 2 && !on)
            return true;
    }
    return false;
}

// True on the HUD's blocks or among them (inside the minimap): worked out for each block by EvoFlow.hlsl EVO_PASS_HUDAMONG
bool AmongHud(float2 uv)
{
    return HasRing > 0.5 && HudValid > 0.5 && HudBlocks.Load(int3(int2(uv * RingSize), 0)) > 0.1;
}

// The HUD memory at a position (as it was before this frame), with what it surrounds
float HudAt(float2 uv)
{
    if (HudValid < 0.5 || !EVO_HUD)
        return 0.0;
    return HudIn.Load(int3(min(int2(clamp(uv, 0.0, 1.0) * OutSize), int2(OutSize) - 1), 0)).x;
}

// The match for the search: a 3x3 grid two pixels apart, wider than PatchCost so a repeated texture is not mistaken
float SearchCost(float2 c, float2 p)
{
    const float2 px = 2.0 / OutSize;
    float sum = 0.0;
    [unroll] for (int y = -1; y <= 1; y++)
        [unroll] for (int x = -1; x <= 1; x++)
            sum += Difference(Current.SampleLevel(Linear, c + float2(x, y) * px, 0).rgb, Previous.SampleLevel(Linear, p + float2(x, y) * px, 0).rgb);
    return sum / 9.0;
}

// True when the depth jumps around uv: an object's edge (nearer over farther, by more than half again)
bool DepthEdgeAt(float2 uv)
{
    if (HasDepth < 0.5)
        return false;
    const float2 step = EVO_EDGE_STEP / DepthAreaSize;
    float lo = 1e9, hi = -1e9;
    [unroll] for (int y = -1; y <= 1; y++)
    {
        [unroll] for (int x = -1; x <= 1; x++)
        {
            const float z = 1.0 - DepthAt(uv + float2(x, y) * step); // larger is nearer
            lo = min(lo, z);
            hi = max(hi, z);
        }
    }
    return hi > 1e-6 && (InvertedDepth > 0.5 ? hi / max(lo, 1e-6) > 1.5 : (hi - lo) > 0.02);
}

// The HUD memory around a pixel: the highest of its 3x3 neighbourhood
float HudNear(int2 p)
{
    if (HudValid < 0.5 || !EVO_HUD)
        return 0.0;
    float m = 0.0;
    [unroll] for (int y = -EVO_HUD_GROW; y <= EVO_HUD_GROW; y++)
        [unroll] for (int x = -EVO_HUD_GROW; x <= EVO_HUD_GROW; x++)
            m = max(m, HudIn.Load(int3(clamp(p + int2(x, y), int2(0, 0), int2(OutSize) - 1), 0)).x);
    return m;
}

// Phase 2.2: the game darkens the picture towards its corners (a vignette), and that stays on the screen while the world
// moves under it: a surface brought from the centre to the edge comes too bright. How much is learnt from the game
// itself (EvoFlow.hlsl EVO_PASS_SHADESUM): the logarithm of what is left of a brightness l at a distance r2 (squared) is
// (k.x r2 + k.y r2^2 + k.z r2^3) (1 - l)^2, as dark parts take more of it than bright ones
static float3 gShade = 0.0; // k, read once
static float gShadeHere = 0.0; // the curve at the pixel being made
// Phase 4.5: how much lighter the whole picture is than in the previous frame (a logarithm, EvoFlow.hlsl). The generated
// frame is in between, each sample is taken there
#ifndef EVO_GAIN
#define EVO_GAIN 1
#endif
#ifndef EVO_GAIN_POW
#define EVO_GAIN_POW 0.0 // the same as in EvoFlow.hlsl
#endif
static float gGainNow = 0.0, gGainBefore = 0.0;
float Exposed(float gain, float l) { return gain == 0.0 ? 0.0 : gain * pow(max(1.0 - l, 1e-3), EVO_GAIN_POW); }

float ShadeCurve(float2 uv)
{
    const float2 q = uv * 2.0 - 1.0;
    const float r2 = dot(q, q);
    return r2 * (gShade.x + r2 * (gShade.y + r2 * gShade.z));
}

// What a colour of brightness l seen at 'from' has to be multiplied by to be seen at the pixel being made
float Relight(float2 from, float l, float gain)
{
    const float a = ShadeCurve(from) * (1.0 - l) * (1.0 - l);
    float dark = 1.0 - l;
    dark = 1.0 - saturate(l * exp(clamp(gShadeHere * dark * dark - a, -1.5, 1.5)));
    return exp(clamp(gShadeHere * dark * dark - a, -1.5, 1.5) + Exposed(gain, l));
}
// The same, near enough to compare
float RelightFast(float2 from, float l, float gain)
{
    return exp(clamp((gShadeHere - ShadeCurve(from)) * (1.0 - l) * (1.0 - l), -1.5, 1.5) + Exposed(gain, l));
}

// How badly the two frames match around c (current) and p (previous): a cross of five pixels two apart
float PatchCost(float2 c, float2 p)
{
    const float2 px = EVO_PATCH_STEP / OutSize;
    const float2 taps[5] = { float2(0, 0), float2(1, 0), float2(-1, 0), float2(0, 1), float2(0, -1) };
    float3 now[5], before[5];
    [unroll] for (int k = 0; k < 5; k++)
    {
        now[k] = Current.SampleLevel(Linear, c + taps[k] * px, 0).rgb;
        before[k] = Previous.SampleLevel(Linear, p + taps[k] * px, 0).rgb;
    }
    const float gn = RelightFast(c, saturate(Luma(now[0])), gGainNow), gb = RelightFast(p, saturate(Luma(before[0])), gGainBefore);
    float sum = 0.0;
    [unroll] for (int j = 0; j < 5; j++)
        sum += Difference(now[j] * gn, before[j] * gb);
    return sum / 5.0;
}

// The same, given up after the middle one when that alone is already worse than 'limit': it loses all the same (phase 3.4)
float PatchCostUpTo(float2 c, float2 p, float limit)
{
    const float3 now = Current.SampleLevel(Linear, c, 0).rgb, before = Previous.SampleLevel(Linear, p, 0).rgb;
    const float gn = RelightFast(c, saturate(Luma(now)), gGainNow), gb = RelightFast(p, saturate(Luma(before)), gGainBefore);
    float sum = Difference(now * gn, before * gb);
    [branch] if (sum < limit * 5.0)
    {
        const float2 px = EVO_PATCH_STEP / OutSize;
        const float2 taps[4] = { float2(1, 0), float2(-1, 0), float2(0, 1), float2(0, -1) };
        [unroll] for (int k = 0; k < 4; k++)
            sum += Difference(Current.SampleLevel(Linear, c + taps[k] * px, 0).rgb * gn, Previous.SampleLevel(Linear, p + taps[k] * px, 0).rgb * gb);
    }
    return sum / 5.0;
}
bool SameMotion(float2 a, float2 b) { return all(abs((a - b) * OutSize) < 0.03); } // in pixels: nothing new to measure

// 1 where the picture is the same in both frames at this place (a cross of five taps) while the world here moves by
// 'moving' pixels: the HUD, or anything fixed to the screen
float StillAt(float2 at, float moving)
{
    const float2 px = 1.0 / OutSize;
    const float2 taps[5] = { float2(0, 0), float2(1, 0), float2(-1, 0), float2(0, 1), float2(0, -1) };
    float worst = 0.0;
    [unroll] for (int k = 0; k < 5; k++)
    {
        const float2 q = at + taps[k] * px;
        worst = max(worst, Difference(Previous.SampleLevel(Linear, q, 0).rgb, Current.SampleLevel(Linear, q, 0).rgb));
    }
    return (1.0 - smoothstep(0.03, 0.08, worst)) * smoothstep(1.0, 3.0, moving);
}

// How near the surface at uv is, larger is nearer: in the current frame and in the previous one
float NearNow(float2 uv) { return 1.0 - DepthAt(uv); }
float NearBefore(float2 uv)
{
    const int2 texel = int2(clamp(uv, 0.0, 1.0) * DepthAreaSize);
    const float z = UsualDepth(PrevDepth.Load(int3(min(texel, int2(DepthTexSize) - 1), 0)));
    return InvertedDepth > 0.5 ? z : 1.0 - z;
}
// Depth is measured straight ahead, not along the line of sight: when the camera turns, that of a wall changes though it is
// just as far. What turns the depth of a spot of the previous frame into the one it has in the current frame (phase 3.0)
#ifndef EVO_TAN
#define EVO_TAN 0.8 // tangent of half the vertical field of view, measured in The Witcher 3; 0: off
#endif
#ifndef EVO_SLANT_FIRE
#define EVO_SLANT_FIRE 0.12
#endif
#ifndef EVO_SLANT_SAME
#define EVO_SLANT_SAME 0.08 // as far in both frames, as a part of the distance
#endif
float Slant(float2 now, float2 before)
{
    if (InvertedDepth < 0.5)
        return 1.0;
    const float2 size = float2(OutSize.x / OutSize.y, 1.0) * EVO_TAN;
    const float2 a = (now * 2.0 - 1.0) * size, b = (before * 2.0 - 1.0) * size;
    return sqrt((1.0 + dot(a, a)) / (1.0 + dot(b, b)));
}
bool InFront(float a, float b) { return InvertedDepth > 0.5 ? a > b * EVO_COVER_RATIO + 1e-6 : a - b > 0.02; }

// True where the picture has a motion of its own, small next to the world's (d): the HUD, without waiting for the memory
bool OwnMotion(float2 at, float2 d)
{
    if (HasFlow < 0.5)
        return false;
    const float2 f = FlowTex.SampleLevel(Linear, at, 0);
    return length(f * OutSize) < EVO_OWN_SHARE * length(d * OutSize) && PatchCost(at, at + f) < EVO_OWN_MATCH;
}

#ifndef EVO_FIRE_LO
#define EVO_FIRE_LO 0.05 // the light it adds: from this on it begins to be a flame...
#endif
#ifndef EVO_FIRE_HI
#define EVO_FIRE_HI 0.16 // ...and here it is one
#endif
#ifndef EVO_FIRE_SIDE
#define EVO_FIRE_SIDE 70.0 // how far to the sides what is behind it is looked for, in pixels at 1080 lines
#endif

float2 Lines(float x, float y) { return float2(x * OutSize.y / OutSize.x, y) / 1080.0; } // pixels at 1080 lines to uv

#ifndef EVO_NEAR_MODE
#define EVO_NEAR_MODE 3 // 0: only where both seemed to show it; 3: also puts right the other cases, without the HUD in the picture
#endif
#ifndef EVO_NEAR_SLANT
#define EVO_NEAR_SLANT 1 // the camera turning is not something coming nearer (phase 4.5): in Control it helps, in The Witcher 3 it takes 0.06 dB away, so only with a depth that is 1 far
#endif
#ifndef EVO_NEAR_STEP
#define EVO_NEAR_STEP 0.05 // how much nearer, as a part of the distance, is something else in front (0: off, phase 2.9)
#endif
// The pixels around an object hold some of its colour (soft edges, motion blur): taken for the wall behind it, they draw
// the object's outline on it. Where to go from a spot next to something nearer to be clear of it; 0 when nothing is near
#ifndef EVO_RIM
#define EVO_RIM 3.0 // how far it reaches, in depth texels (0: off, phase 2.7)
#endif
float2 AwayFrom(bool now, float2 at, float nearness)
{
    float2 away = 0.0;
    [unroll] for (int k = 0; k < 8; k++)
    {
        const float a = k * 0.785398;
        const float2 o = float2(cos(a), sin(a));
        const float2 q = at + o * EVO_RIM / DepthAreaSize;
        if (InFront(now ? NearNow(q) : NearBefore(q), nearness))
            away -= o;
    }
    return dot(away, away) > 0.01 ? normalize(away) * EVO_RIM / DepthAreaSize : 0.0;
}

// How much of a flame there is at a spot of a frame, 0..1: it adds a yellow or orange light to what is at its sides
// (the darker of both, the other can be Geralt). Its edges are see-through, so it is not a yes or no (phase 2.7)
float FlameAt(Texture2D<float4> tex, float2 at)
{
    const float3 here = tex.SampleLevel(Linear, at, 0).rgb;
    if (here.r < 0.3 || here.b > 0.8 * here.r)
        return 0.0;
#ifdef EVO_FIRE_1TAP
    const float3 a = tex.SampleLevel(Linear, saturate(at + Lines(EVO_FIRE_SIDE, 0)), 0).rgb, b = tex.SampleLevel(Linear, saturate(at - Lines(EVO_FIRE_SIDE, 0)), 0).rgb;
#else
    // Three places on each side: against one alone, the grain of the wood drew itself on the flame (phase 2.8)
    float3 a = 0.0, b = 0.0;
    [unroll] for (int k = -1; k <= 1; k++)
    {
        a += tex.SampleLevel(Linear, saturate(at + Lines(EVO_FIRE_SIDE + k * 9.0, k * 11.0)), 0).rgb / 3.0;
        b += tex.SampleLevel(Linear, saturate(at - Lines(EVO_FIRE_SIDE + k * 9.0, k * 11.0)), 0).rgb / 3.0;
    }
#endif
    const float3 more = here - (Luma(a) < Luma(b) ? a : b);
    if (more.b > 0.75 * more.g || more.g < 0.4 * more.r)
        return 0.0;
    return smoothstep(EVO_FIRE_LO, EVO_FIRE_HI, more.g);
}

#ifndef EVO_FIRE_BRIGHT
#define EVO_FIRE_BRIGHT 0.9 // ...and some of it is this bright: a lit hand or strap is not
#endif
#ifndef EVO_FIRE_GLOW
#define EVO_FIRE_GLOW 0.6 // how bright what holds a flame is
#endif
float Behind(float2 now, float2 before, float4 f) // f: the field here
{
    if (EVO_FAR_COST <= 0.0 || FarOff > 0.5 || HasField < 0.5 || f.w < 0.5)
        return 0.0;
    const bool a = InvertedDepth > 0.5 ? f.z > NearNow(now) * EVO_FAR_RATIO + 1e-6 : f.z - NearNow(now) > 0.02;
    [branch] if (EVO_FAR_ONE ? a : !a)
        return EVO_FAR_ONE ? EVO_FAR_COST : 0.0;
    const bool b = InvertedDepth > 0.5 ? f.z > NearBefore(before) * EVO_FAR_RATIO + 1e-6 : f.z - NearBefore(before) > 0.02;
    return b ? EVO_FAR_COST : 0.0;
}
bool Glows(float3 c) { return c.r > EVO_FIRE_GLOW && c.b < 0.6 * c.r && c.g > 0.4 * c.r; }
bool NearerThan(float a, float b) { return InvertedDepth > 0.5 ? a > b * 1.03 : a > b; }

// A torch is narrow: what is at both its sides is farther. The ground and the walls it lights glow too, but go on
#ifndef EVO_FIRE_GROUND
#define EVO_FIRE_GROUND 0 // 1: a fire on the ground is taken from the current frame alone
#endif
#ifndef EVO_FIRE_WALL
#define EVO_FIRE_WALL 1
#endif
#ifndef EVO_FIRE_WIDE
#define EVO_FIRE_WIDE 36.0
#endif
bool NarrowNow(float2 q)
{
    const float z = NearNow(q);
    return NearerThan(z, NearNow(saturate(q + Lines(EVO_FIRE_WIDE, 0)))) && NearerThan(z, NearNow(saturate(q - Lines(EVO_FIRE_WIDE, 0))));
}
bool NarrowBefore(float2 q)
{
    const float z = NearBefore(q);
    return NearerThan(z, NearBefore(saturate(q + Lines(EVO_FIRE_WIDE, 0)))) && NearerThan(z, NearBefore(saturate(q - Lines(EVO_FIRE_WIDE, 0))));
}

// A flame has no depth nor vectors of its own: the glowing surface under it, nearer than what is behind, holds it. The 256
// pixels of a group look for it together, each in a place of its own below the group: one by one, with a few places each,
// some found it and others did not, and the flame came out in dots (phase 2.7)
#ifndef EVO_FIRE_AROUND
#define EVO_FIRE_AROUND 0.0 // off: fuller flames, but lit wood passed for fire more often
#endif
#ifndef EVO_FIRE_SAME
#define EVO_FIRE_SAME 0.04
#endif
#ifndef EVO_FIRE_TALL
#define EVO_FIRE_TALL 150.0 // how far down, in pixels at 1080 lines
#endif
#ifndef EVO_FIRE_ASIDE
#define EVO_FIRE_ASIDE 32.0 // how far to each side
#endif
#ifndef EVO_FIRE_SEEN
#define EVO_FIRE_SEEN 10.0 // in how many of the 256 places it has to be
#endif
groupshared uint gHolders;
groupshared int gMotionX, gMotionY; // the motion of them all together, in millionths
groupshared uint gUnderNow, gUnderBefore; // the same under where the wall of these pixels was in each frame
groupshared uint gBrightNow, gBrightBefore;
groupshared uint gBrightest; // brightness * 65536 + which pixel found it

float2 HolderSide(uint n) { return Lines(((n % 16) / 7.5 - 1.0) * EVO_FIRE_ASIDE, (n / 16 + 1) / 16.0 * EVO_FIRE_TALL); }
float2 HolderPlace(uint2 group, uint n) { return (float2(group) * 16.0 + 8.0) / OutSize + HolderSide(n); }
float Seen(uint places, float brightest) { return smoothstep(EVO_FIRE_SEEN * 0.4, EVO_FIRE_SEEN, (float) places) * smoothstep(EVO_FIRE_BRIGHT - 0.2, EVO_FIRE_BRIGHT, brightest); }

void FindUnder(uint2 group, uint n)
{
    const float2 centre = (float2(group) * 16.0 + 8.0) / OutSize;
    const float4 f = Field.Load(int3(int2((float2(group) * 16.0 + float2(n % 16, n / 16) + 0.5) / OutSize * MvAreaSize), 0)); // each pixel's own
    const float2 c = centre - (1.0 - T) * f.xy + HolderSide(n), p = centre + T * f.xy + HolderSide(n);
    const float3 glowNow = Current.SampleLevel(Linear, c, 0).rgb;
    [branch] if (Inside(c) && Glows(glowNow)) // the cheap question first: hardly anything glows (phase 3.4)
    {
        [branch] if (NearerThan(NearNow(c), f.z) && NarrowNow(c))
        {
            InterlockedAdd(gUnderNow, 1);
            InterlockedMax(gBrightNow, (uint) (saturate(glowNow.r) * 255.0));
        }
    }
    const float3 glowBefore = Previous.SampleLevel(Linear, p, 0).rgb;
    [branch] if (Inside(p) && Glows(glowBefore)) // the cheap question first: hardly anything glows (phase 3.4)
    {
        [branch] if (NearerThan(NearBefore(p), f.z) && NarrowBefore(p))
        {
            InterlockedAdd(gUnderBefore, 1);
            InterlockedMax(gBrightBefore, (uint) (saturate(glowBefore.r) * 255.0));
        }
    }
}
float HeldFlameNow(float2 at) { return gUnderNow == 0 ? 0.0 : Seen(gUnderNow, gBrightNow / 255.0) * FlameAt(Current, at); }
float HeldFlameBefore(float2 at) { return gUnderBefore == 0 ? 0.0 : Seen(gUnderBefore, gBrightBefore / 255.0) * FlameAt(Previous, at); }

void FindHolder(uint2 group, uint n)
{
    const float2 at = HolderPlace(group, n);
    if (at.y >= 1.0 || at.x <= 0.0 || at.x >= 1.0)
        return;
    const float4 f = Field.Load(int3(int2(at * MvAreaSize), 0));
    const float2 q = at - (1.0 - T) * f.xy;
    const float3 glow = Current.SampleLevel(Linear, q, 0).rgb;
    [branch] if (!Inside(q) || !Glows(glow))
        return;
    [branch] if (!NearerThan(NearNow(q), f.z) && NarrowNow(q)) // the wall's motion can lead to where the torch is now
    {
        InterlockedAdd(gHolders, 1);
        InterlockedAdd(gMotionX, (int) (clamp(f.x, -4.0, 4.0) * 1e6));
        InterlockedAdd(gMotionY, (int) (clamp(f.y, -4.0, 4.0) * 1e6));
        InterlockedMax(gBrightest, ((uint) (saturate(glow.r) * 255.0) << 16) | n);
    }
}

// How sure it is, 0..1
float Holder(uint2 group, float nearness, out float2 motion)
{
    motion = 0.0;
    if (gHolders == 0)
        return 0.0;
    const float4 f = Field.Load(int3(int2(HolderPlace(group, gBrightest & 0xFFFF) * MvAreaSize), 0));
#ifdef EVO_FIRE_ONE
    motion = f.xy;
#else
    motion = float2(gMotionX, gMotionY) / (gHolders * 1e6); // of one alone, next to another group's, it cut the flame in strips (phase 2.8)
#endif
    if (!NearerThan(f.z, nearness))
        return 0.0;
    return Seen(gHolders, (gBrightest >> 16) / 255.0);
}

[numthreads(16, 16, 1)]
void CSMain(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint inGroup : SV_GroupIndex)
{
#if EVO_FIRE
    if (inGroup == 0)
    {
        gHolders = 0;
        gBrightest = 0;
        gMotionX = gMotionY = 0;
        gUnderNow = gUnderBefore = gBrightNow = gBrightBefore = 0;
    }
    GroupMemoryBarrierWithGroupSync();
    // With a guessed motion no flames are looked for: what moves by itself doesn't fit it, and Mad Max's lit leather trousers
    // passed for one, in 16x16 squares (phase 6.1)
    if (HasField > 0.5 && HasField < 1.5 && Network < 0.5)
    {
        FindHolder(group.xy, inGroup);
        if (EVO_FIRE_WALL)
            FindUnder(group.xy, inGroup);
    }
    GroupMemoryBarrierWithGroupSync();
#endif
    if (any(id.xy >= (uint2) OutSize))
        return;

    const float2 uv = (float2(id.xy) + 0.5) / OutSize;
    const float4 present = Present.Load(int3(id.xy, 0));
    if (HasShade > 0.5 && EVO_SHADE)
        gShade = float3(Shade.Load(int3(0, 0, 0)), Shade.Load(int3(1, 0, 0)), Shade.Load(int3(2, 0, 0)));
    if (HasShade > 0.5 && EVO_GAIN)
    {
        const float gain = Shade.Load(int3(13, 0, 0));
        gGainNow = -(1.0 - T) * gain;
        gGainBefore = T * gain;
    }
#ifdef EVO_SHADE_K
    gShade = float3(EVO_SHADE_K);
#endif
    gShadeHere = ShadeCurve(uv);

    // The HUD memory (phase 1.6): a pixel that stays the same at the same place, frame after frame, while the world
    // under it moves, is part of the HUD (a letter, an icon, the minimap's ring). After several such frames it is kept
    // in place and never copied elsewhere; a pixel that changes leaves the memory quickly
    const float2 memory = HudValid > 0.5 ? HudIn.Load(int3(id.xy, 0)) : float2(0.0, 0.0); // y below 0: that pixel was in doubt
    const float hudBefore = memory.x;
    float hud = hudBefore, trust = memory.y < 0.0 ? max(0.0, -memory.y - 0.01) : memory.y; // never below 0: rounding left the mark of doubt on for ever (fixed in 2.5)
    bool stillNow = false;
    const bool v2 = HasField > 0.5; // 1.11 keeps its own numbers, to compare
    const float worldMoves = length(RawMotionAt(uv) * OutSize);
    if (HasHudless > 0.5) // phase 2.6: there is no HUD in these pictures, what stays still in them is the world
        hud = trust = 0.0;
    else if (Reset < 0.5 && !v2 && worldMoves > EVO_HUD_MOTION)
    {
        const float same = Difference(Previous.Load(int3(id.xy, 0)).rgb, Current.Load(int3(id.xy, 0)).rgb);
        hud = same < 0.04 ? lerp(hudBefore, 1.0, 0.15) : hudBefore * EVO_HUD_FALL;
    }
    else if (Reset < 0.5 && v2 && (worldMoves > EVO_HUD_MOTION || (EVO_HUD_ANYFALL && hudBefore > 0.01)))
    {
        const float same = Difference(Previous.Load(int3(id.xy, 0)).rgb, Current.Load(int3(id.xy, 0)).rgb);
        if (same >= lerp(EVO_HUD_DIFF, EVO_HUD_DIFF_TRUST, saturate(trust * 2.0)))
        {
            hud = hudBefore * (EVO_HUD_TRUST ? lerp(EVO_HUD_FALL, EVO_HUD_TRUST_FALL, trust) : EVO_HUD_FALL);
            trust *= 0.97;
        }
        else if (worldMoves > EVO_HUD_MOTION)
        {
            const bool proved = PatchCost(uv, uv + RawMotionAt(uv)) >= PatchCost(uv, uv) + EVO_HUD_PROOF;
            hud = proved ? lerp(hudBefore, 1.0, EVO_HUD_RISE) : hudBefore * EVO_HUD_DOUBT;
            stillNow = EVO_HUD_NOW && proved;
            if (proved)
                trust = lerp(trust, 1.0, EVO_HUD_TRUST_UP);
        }
    }
    HudOut[id.xy] = float2(hud, trust); // y is written again below when the pixel is in doubt

    if (Reset > 0.5)
    {
        Output[id.xy] = present;
        return;
    }
    [branch] if (Network > 0.5) // no marks of doubt either: the cleaning took them for specks, and broke what B had whole
    {
        Output[id.xy] = float4(Current.Load(int3(id.xy, 0)).rgb, present.a);
        return;
    }

    float2 c = uv, d = 0.0;
    int chosen = 0;
    int sideOnly = 0; // 1: the current sample alone, 2: the previous sample alone
    bool anyCrossed = false; // a motion was turned down for going through the HUD
    float2 cc = uv, pc = uv; // where each frame is sampled
    float backDepth = 1.0;

    // Phase 2.0: the surface carried to this spot, tried before anything else
    const bool field = EVO_FIELD && HasField > 0.5;
    int covered = 0; // 3: neither
    float2 clear = 0.0;
    const float2 world = field ? Field.Load(int3(int2(uv * MvAreaSize), 0)).xy : 0.0;
    const bool amongHud = field && (AmongHud(uv) || ((EVO_HUD_COVERS & 4) && length(world * OutSize) > 16.0 && OwnMotion(uv, world)));
    // 1: only the current frame shows it, 2: only the previous one does
    float match = 1e9; // how the two frames match under the carried motion: asked for in many places below
    if (field)
    {
        const float4 f = Field.Load(int3(int2(uv * MvAreaSize), 0));
        d = f.xy;
        c = uv - (1.0 - T) * d;
        const float2 p = c + d;
        match = PatchCost(c, p);
        bool before = Inside(p) && !InFront(NearBefore(p), f.z), now = Inside(c) && !InFront(NearNow(c), f.z);
        const float slides = length(d * OutSize);
        if (!amongHud && slides > 8.0)
        {
            if (EVO_HUD_COVERS & 1)
            {
                now = now && !AmongHud(c);
                before = before && !AmongHud(p);
            }
            if ((EVO_HUD_COVERS & 4) && match > EVO_OWN_NEED)
            {
                now = now && !OwnMotion(c, d);
                before = before && !OwnMotion(p, d);
            }
            if (EVO_HUD_COVERS & 2)
            {
                now = now && StillAt(c, slides) < 0.5;
                before = before && StillAt(p, slides) < 0.5;
            }
        }
        // The same spot is as far in both frames. A boot on the ground, or the torch before the chest, is too near what it
        // hides for the test above, and was drawn twice: once more where the ground was taken from (phase 2.9)
        [branch] if (EVO_NEAR_STEP > 0.0 && ((EVO_NEAR_MODE > 0 && HasHudless > 0.5) || (now && before)) && slides > EVO_FIELD_SLOW && !amongHud)
        {
            const float zn = NearNow(c), zb = NearBefore(p) * (EVO_NEAR_SLANT && GivenInverted < 0.5 ? Slant(c, p) : 1.0);
            const bool nowNearer = InvertedDepth > 0.5 ? zn > zb * (1.0 + EVO_NEAR_STEP) : zn - zb > EVO_NEAR_STEP * (1.0 - zb);
            const bool beforeNearer = InvertedDepth > 0.5 ? zb > zn * (1.0 + EVO_NEAR_STEP) : zb - zn > EVO_NEAR_STEP * (1.0 - zn);
            if ((nowNearer || beforeNearer) && Inside(c) && Inside(p) && match > EVO_COVER_MATCH)
            {
#if EVO_NEAR_MODE > 0
                // The one that is as far as what belongs here
                const float offNow = InvertedDepth > 0.5 ? abs(log(max(zn, 1e-9) / max(f.z, 1e-9))) : abs(zn - f.z);
                const float offBefore = InvertedDepth > 0.5 ? abs(log(max(zb, 1e-9) / max(f.z, 1e-9))) : abs(zb - f.z);
                if (now && before && (EVO_NEAR_MODE == 3 || HasHudless < 0.5))
                {
                    now = !nowNearer;
                    before = !beforeNearer;
                }
                else if (EVO_NEAR_MODE == 2 || (now && before) || (!now && !before))
                {
                    now = offNow < offBefore;
                    before = !now;
                }
                else if (now ? offBefore < offNow * 0.5 : offNow < offBefore * 0.5)
                {
                    now = !now;
                    before = !before;
                }
#else
                now = !nowNearer;
                before = !beforeNearer;
#endif
            }
        }
        [branch] if (EVO_RIM > 0.0 && slides > EVO_FIELD_SLOW && (now || before) && !amongHud)
        {
            const float2 awayC = now ? AwayFrom(true, c, f.z) : 0.0, awayP = before ? AwayFrom(false, p, f.z) : 0.0;
            const bool rimC = any(awayC != 0.0), rimP = any(awayP != 0.0);
            if (now && before)
            {
                if (rimC && !rimP)
                    now = false;
                else if (rimP && !rimC)
                    before = false;
            }
            clear = now ? awayC : awayP; // the only frame that shows it: a little farther from the edge
        }
        if (now && !before)
            covered = 1;
        else if (before && !now)
            covered = 2;
        else if (!before && !now)
            covered = 3;
    }

    // How much what is hidden and what hides it move from each other. A still background had 0 of its own, and the object
    // about to cover it was drawn there as well: a strip along its leading edge (phase 3.2)
    float slip = length(d * OutSize);
    if (EVO_SLIP && field && covered == 2)
        slip = max(slip, length((RawMotionAt(c) - d) * OutSize));

    // Taken at once where it is sure: both frames match under it, or only one of them shows the surface (phase 2.1)
    bool sure = false;
    float doubt = 0.0; // how badly the two frames match under what was chosen (phase 2.3)
    if (field && EVO_SURE >= 0.0 && !amongHud && covered != 3)
    {
        const float2 p = c + d;
        if (Inside(c) && Inside(p))
        {
            const bool one = covered != 0 && slip > EVO_FIELD_SLOW && match > EVO_COVER_MATCH;
            if (one || (match < EVO_SURE && HudAt(c) <= 0.5 && HudAt(p) <= 0.5))
            {
                sure = true;
                sideOnly = one ? covered : 0;
                doubt = one ? 1.0 : 0.0;
                cc = one && covered == 1 ? c + clear : c;
                pc = one && covered == 2 ? p + clear : p;
            }
        }
    }

    // The flame itself is put on at the end, with the motion of what holds it (phase 2.7). Here, what is behind: the wall
    // does not carry the flame along, the frame where it was not in front shows it
    float flame = 0.0;
    float2 flameFrom = uv;
    [branch] if (EVO_FIRE && field && HasField < 1.5 && !AmongHud(uv))
    {
        float2 held;
        const float holds = Holder(group.xy, Field.Load(int3(int2(uv * MvAreaSize), 0)).z, held);
        [branch] if (holds > 0.0)
        {
            flameFrom = uv - (1.0 - T) * held;
            flame = Inside(flameFrom) ? holds * FlameAt(Current, flameFrom) : 0.0;
            // A lit wall or plank is found in the other frame where its motion says; a flame is not
            [branch] if (flame > 0.0)
            {
                const float2 was = flameFrom + RawMotionAt(flameFrom);
                if (Inside(was))
                {
                    float differs = PatchCost(flameFrom, was);
                    // ...nor are the ones around it: a spot of the flame can look like the wall by chance, and it left a hole (phase 2.8)
                    [loop] for (int k = 0; k < (EVO_FIRE_AROUND > 0.0 ? 6 : 0) && differs < EVO_FIRE_SAME * 2.5; k++)
                    {
                        const float2 o = Lines(cos(k * 1.0472), sin(k * 1.0472)) * EVO_FIRE_AROUND;
                        differs = max(differs, PatchCost(flameFrom + o, was + o));
                    }
                    flame *= smoothstep(EVO_FIRE_SAME, EVO_FIRE_SAME * 2.5, differs);
                }
            }
        }
        const float2 p = c + d;
        [branch] if (EVO_FIRE_WALL && covered == 0 && Inside(c) && Inside(p) && match > EVO_FIRE_MATCH * 0.5)
        {
            const float now = HeldFlameNow(c), before = HeldFlameBefore(p);
            if (max(now, before) > 0.15 && abs(now - before) > 0.1 && HudAt(c) <= 0.5 && HudAt(p) <= 0.5)
            {
                sure = true;
                sideOnly = now > before ? 2 : 1;
                doubt = 0.0;
                cc = c;
                pc = p;
            }
            else if (EVO_FIRE_GROUND && max(FlameAt(Current, c), FlameAt(Previous, p)) > 0.5 && HudAt(c) <= 0.5) // a fire on the ground: one shape, not two mixed
            {
                sure = true;
                sideOnly = 1;
                doubt = 0.0;
                cc = c;
                pc = p;
            }
        }
        // Only one frame shows this wall and there the flame is in front of it: the wall next to the flame is shown
        else if ((covered == 1 || covered == 2) && length(d * OutSize) > 6.0)
        {
            const float2 from = covered == 1 ? c : p;
            // It may be in the other one after all, only turned, and there without the flame: what holds it need not be found (phase 3.0)
            const float zn = NearNow(c), zb = NearBefore(p) * Slant(c, p);
            const float3 more = (Current.SampleLevel(Linear, c, 0).rgb - Previous.SampleLevel(Linear, p, 0).rgb) * (covered == 1 ? 1.0 : -1.0);
            const bool other = EVO_TAN > 0.0 && HasHudless > 0.5 && InvertedDepth > 0.5 && Inside(c) && Inside(p) && HudAt(c) <= 0.5 && HudAt(p) <= 0.5
                && max(zn, zb) < min(zn, zb) * (1.0 + EVO_SLANT_SAME)
                && more.g > EVO_SLANT_FIRE && more.r > more.g * 0.9 && more.b < 0.85 * more.g; // a flame adds warm light
            [flatten] if (other)
            {
                sure = true;
                sideOnly = covered == 1 ? 2 : 1;
                doubt = 0.0;
                cc = c;
                pc = p;
            }
            [branch] if (!other && (covered == 1 ? HeldFlameNow(from) : HeldFlameBefore(from)) > 0.15)
            {
                const float sides[8] = { 30, -30, 60, -60, 100, -100, 150, -150 };
                const float z = Field.Load(int3(int2(uv * MvAreaSize), 0)).z;
                [loop] for (int k = 0; k < 8; k++)
                {
                    const float2 q = from + float2(sides[k] / 1080.0 * OutSize.y / OutSize.x, 0.0);
                    if (Inside(q) && !InFront(covered == 1 ? NearNow(q) : NearBefore(q), z) && (covered == 1 ? FlameAt(Current, q) : FlameAt(Previous, q)) < 0.05 && HudAt(q) <= 0.5)
                    {
                        sure = true;
                        sideOnly = covered;
                        doubt = 1.0;
                        cc = pc = q;
                        break;
                    }
                }
            }
        }
    }

    [branch] if (!sure)
    {
    // Where the object under this pixel is in the current frame, and where it was in the previous one
    float2 dSearch = MotionAt(uv);
    float2 cSearch = uv - (1.0 - T) * dSearch;
    [unroll] for (int i = 0; i < 3; i++)
    {
        dSearch = MotionAt(cSearch);
        cSearch = uv - (1.0 - T) * dSearch;
    }
    dSearch = MotionAt(cSearch);
    const float residualSearch = length((uv - (cSearch + (1.0 - T) * dSearch)) * OutSize);
    if (!field)
        c = cSearch, d = dSearch;


    // Phase 1.4: three candidate motions for this pixel, and the one under which both frames match best wins:
    //   0 the game's vector (the world), 1 no motion (the HUD: the game's vectors are those of the world under it,
    //   and much of Witcher 3's HUD is see-through or turns, so it is never exactly still), 2 the motion of what is
    //   behind (what an object uncovers). The match is measured on a small cross of pixels around both samples.
    const float residual = field ? 0.0 : length((uv - (c + (1.0 - T) * d)) * OutSize);
    const float2 back = BackgroundMotionAt(uv, backDepth);
    const float2 cBack = uv - (1.0 - T) * back;

    // The game's vector as it is (no widening at edges), found the same way
    float2 dr = RawMotionAt(uv);
    float2 cr = uv - (1.0 - T) * dr;
    [unroll] for (int j = 0; j < 3; j++)
    {
        dr = RawMotionAt(cr);
        cr = uv - (1.0 - T) * dr;
    }
    dr = RawMotionAt(cr);

    // The optical flow, found the same way (phase 4)
    float2 df = 0.0, cf = uv;
#if EVO_FLOW_CAND
    df = FlowTex.SampleLevel(Linear, uv, 0);
    cf = uv - (1.0 - T) * df;
    [unroll] for (int f = 0; f < 3; f++)
    {
        df = FlowTex.SampleLevel(Linear, cf, 0);
        cf = uv - (1.0 - T) * df;
    }
    df = FlowTex.SampleLevel(Linear, cf, 0);
#endif

    const float moving = max(length(d * OutSize), length(back * OutSize));
    const float prefer = amongHud ? EVO_FIELD_BIAS_HUD : lerp(EVO_FIELD_BIAS_HUD, EVO_FIELD_BIAS, smoothstep(EVO_FIELD_SLOW, EVO_FIELD_FAST, moving));
    const float2 cs[5] = { c, uv, cBack, field ? cSearch : cr, cf };
    const float2 ds[5] = { d, float2(0.0, 0.0), back, field ? dSearch : dr, df };
    // A small preference: the game's vector first, then the background, then no motion
    const float bias[5] = { field ? prefer : residual < 1.5 ? 1.0 : 1.6, EVO_BIAS_ZERO, EVO_BIAS_BACK, field && residualSearch >= 1.5 ? 1.6 : 1.0, EVO_BIAS_FLOW };
    const float extra[5] = { 0.0, 0.01, 0.005, 0.0, 0.0 };

    const float4 here = field ? Field.Load(int3(int2(uv * MvAreaSize), 0)) : 0.0;
    float best = 1e9;
    float2 tapC = 0.0, tapD = 0.0; // the best unblended flow texel, when EVO_FLOW_TAPS
    [unroll] for (int k = 0; k < 5; k++)
    {
        if ((k == 3 && !EVO_CAND_RAW && !field) || (k == 4 && (!EVO_FLOW_CAND || HasFlow < 0.5 || best < EVO_FLOW_GATE)))
            continue;
        const float2 ck = cs[k], pk = ck + ds[k];
        // A sample that lands on the HUD can't be the world moving here (the no-motion candidate is this very pixel)
        const bool hudC = k != 1 && HudAt(ck) > 0.5, hudP = k != 1 && HudAt(pk) > 0.5;
        const float onHud = hudC || hudP ? 1.0 : 0.0;
        // Of the first one the whole match is needed; the others only while they can still win
        const float fit = k == 0 ? (field ? match : PatchCost(ck, pk)) : PatchCostUpTo(ck, pk, (best - extra[k]) / bias[k]);
        float cost = (fit + (Inside(pk) ? 0.0 : 1.0) + (Inside(ck) ? 0.0 : 1.0) + onHud) * bias[k] + extra[k];
        if (cost < best && k != 1 && (k != 0 || !field || amongHud || EVO_FIELD_CROSS) && CrossesHud(ck, pk))
            cost += EVO_CROSS_COST, anyCrossed = true;
        if (cost < best && k != 0 && (EVO_FAR_STILL || k != 1) && !amongHud && length((ds[k] - d) * OutSize) >= EVO_FAR_MOVES)
            cost += Behind(ck, pk, here);
        int side = 0;
        // Only one side on the HUD: the world here slides under it, seen in the other frame only
        if (EVO_HUD_SIDE && (k == 0 || (k == 2 && EVO_HUD_SIDE == 1)) && hudC != hudP && Inside(ck) && Inside(pk))
        {
            cost = EVO_HUD_SIDE_COST * bias[k] + extra[k];
            side = hudC ? 2 : 1;
        }
        if (k == 0 && field) // the preference is for the match only: outside the picture or on the HUD counts in full
            cost += ((Inside(pk) ? 0.0 : 1.0) + (Inside(ck) ? 0.0 : 1.0) + onHud) * (1.0 - prefer);
        if (k == 0 && covered == 3 && fit > EVO_COVER_MATCH && !amongHud && moving > EVO_FIELD_SLOW)
            cost += EVO_COVER_BOTH;
        else if (k == 0 && covered != 0 && covered != 3 && !amongHud && max(moving, slip) > EVO_FIELD_SLOW && fit > EVO_COVER_MATCH && (!EVO_FIELD_CROSS || !CrossesHud(ck, pk)))
        {
            cost = EVO_COVER_COST;
            side = covered;
        }
        if (cost < best)
        {
            best = cost;
            chosen = k;
            sideOnly = side;
        }
    }

#if EVO_FLOW_CAND && EVO_FLOW_TAPS
    [branch] if (HasFlow > 0.5 && best > EVO_TAPS_GATE)
    {
        float2 flowSize, lastFlow = df;
        FlowTex.GetDimensions(flowSize.x, flowSize.y);
#if EVO_FLOW_TAPS >= 2
        const int2 t0 = int2(floor(cf * flowSize)) - 1; // the 3x3 texels around
        [loop] for (int q = 0; q < 9; q++)
        {
            const int2 t = clamp(t0 + int2(q % 3, q / 3), int2(0, 0), int2(flowSize) - 1);
#else
        const int2 t0 = int2(floor(cf * flowSize - 0.5)); // the four texels around
        [unroll] for (int q = 0; q < 4; q++)
        {
            const int2 t = clamp(t0 + int2(q & 1, q >> 1), int2(0, 0), int2(flowSize) - 1);
#endif
            const float2 dq = FlowTex.Load(int3(t, 0));
            if (SameMotion(dq, lastFlow) || SameMotion(dq, df))
                continue;
            lastFlow = dq;
            const float2 ck = uv - (1.0 - T) * dq, pk = ck + dq;
            const float onHud = HudAt(ck) > 0.5 || HudAt(pk) > 0.5 ? 1.0 : 0.0;
            float cost = (PatchCostUpTo(ck, pk, best / EVO_BIAS_FLOW) + (Inside(pk) ? 0.0 : 1.0) + (Inside(ck) ? 0.0 : 1.0) + onHud) * EVO_BIAS_FLOW;
            if (cost < best && CrossesHud(ck, pk))
                cost += EVO_CROSS_COST, anyCrossed = true;
            if (cost < best && !amongHud && length((dq - d) * OutSize) >= EVO_FAR_MOVES)
                cost += Behind(ck, pk, here);
            if (cost < best)
            {
                best = cost;
                chosen = 5;
                sideOnly = 0;
                tapC = ck;
                tapD = dq;
            }
        }
    }
#endif
#if EVO_GAME_TAPS
    [branch] if (best > EVO_TAPS_GATE)
    {
        const float2 offs[8] = { float2(2, 0), float2(-2, 0), float2(0, 2), float2(0, -2), float2(2, 2), float2(-2, 2), float2(2, -2), float2(-2, -2) };
        float2 lastGame = dr;
        [loop] for (int q = 0; q < 8; q++)
        {
            const float2 dq = RawMotionAt(cr + offs[q] * (EVO_GAME_TAP_DIST * 0.5) / MvAreaSize);
            if (SameMotion(dq, lastGame) || SameMotion(dq, back) || SameMotion(dq, ds[3]))
                continue;
            lastGame = dq;
            const float2 ck = uv - (1.0 - T) * dq, pk = ck + dq;
            const float onHud = HudAt(ck) > 0.5 || HudAt(pk) > 0.5 ? 1.0 : 0.0;
            float cost = (PatchCostUpTo(ck, pk, best / 1.05) + (Inside(pk) ? 0.0 : 1.0) + (Inside(ck) ? 0.0 : 1.0) + onHud) * 1.05;
            if (cost < best && CrossesHud(ck, pk))
                cost += EVO_CROSS_COST, anyCrossed = true;
            if (cost < best && !amongHud && length((dq - d) * OutSize) >= EVO_FAR_MOVES)
                cost += Behind(ck, pk, here);
            if (cost < best)
            {
                best = cost;
                chosen = 5;
                sideOnly = 0;
                tapC = ck;
                tapD = dq;
            }
        }
    }
#endif
    cc = chosen == 5 ? tapC : cs[chosen];
    pc = cc + (chosen == 5 ? tapD : ds[chosen]);
    doubt = sideOnly != 0 ? 1.0 : best;

#if EVO_REFINE
    // Phase 1.8: the game's vectors are not exact everywhere (animated limbs, the minimap turning). Where even the best
    // candidate matches badly, motions around it are tried: 8 directions at 2, 5 and 10 pixels (and 16, 24 with
    // EVO_REFINE_FAR); one is taken only if it matches clearly better (EVO_REFINE_GAIN) on a wider grid
    if (best > EVO_REFINE_COST && sideOnly == 0)
    {
        const float2 around = pc - cc;
        const float start = SearchCost(cc, pc);
        float found = start * EVO_REFINE_GAIN; // what a searched motion has to beat
        const float radii[5] = { 2.0, 5.0, 10.0, 16.0, 24.0 };
        [loop] for (int r = 0; r < (EVO_REFINE_FAR ? 5 : 3); r++)
        {
            [unroll] for (int a = 0; a < 8; a++)
            {
                const float ang = a * 0.785398;
                const float2 dk = around + float2(cos(ang), sin(ang)) * radii[r] / OutSize;
                const float2 ck = uv - (1.0 - T) * dk, pk = ck + dk;
                const float onHud = HudAt(ck) > 0.5 || HudAt(pk) > 0.5 ? 1.0 : 0.0;
                const float cost = SearchCost(ck, pk) + (Inside(pk) ? 0.0 : 1.0) + (Inside(ck) ? 0.0 : 1.0) + onHud;
                if (cost < found)
                {
                    found = cost;
                    cc = ck;
                    pc = pk;
                    chosen = 4; // searched
                }
            }
        }
    }
#endif
    } // not sure

    // What is behind, uncovered: where the current frame shows something nearer at its sample, the previous frame has it
    if (EVO_OCCLUDE && chosen == 2 && HasDepth > 0.5 && MuchNearer(DepthAt(cc), backDepth) && HudAt(pc) < 0.5)
        sideOnly = 2;
    // One frame only where a faint second copy would show: at object edges, and where nothing moves (the minimap).
    // The one that is not used is not read (phase 3.4)
    const bool views = max((float) EVO_VIEW, DebugView) > 0.5;
    const bool previousAlone = sideOnly == 2 && Inside(pc);
    bool currentAlone = !previousAlone && (sideOnly == 1 || !Inside(pc) || (EVO_STILL_SINGLE && chosen == 1));
    [branch] if (EVO_EDGE_SINGLE && !currentAlone && !previousAlone)
        currentAlone = DepthEdgeAt(cc);
    float4 fromCurrent = 0.0, fromPrevious = 0.0;
    [branch] if (!previousAlone || views)
    {
        fromCurrent = SampleColour(Current, clamp(cc, 0.0, 1.0));
        fromCurrent.rgb *= Relight(cc, saturate(Luma(fromCurrent.rgb)), gGainNow);
    }
    [branch] if (!currentAlone || views)
    {
        fromPrevious = SampleColour(Previous, clamp(pc, 0.0, 1.0));
        fromPrevious.rgb *= Relight(pc, saturate(Luma(fromPrevious.rgb)), gGainBefore);
    }

    // Blended only when the two samples are nearly the same, else the current one alone (no double image)
    const float agree = 1.0 - smoothstep(EVO_AGREE_LO, EVO_AGREE_HI, Difference(fromCurrent.rgb, fromPrevious.rgb));
    const float wBlend = previousAlone ? 0.0 : currentAlone ? 1.0 : lerp(1.0, T, agree); // weight of the current sample
    float4 color = lerp(fromPrevious, fromCurrent, wBlend);
    const float still = chosen == 1 ? 1.0 : 0.0;
    if (flame > 0.0) // the current one alone: its shape is never the same twice
    {
        color.rgb = lerp(color.rgb, Current.SampleLevel(Linear, flameFrom, 0).rgb, flame);
        doubt = 0.0;
    }

    // The HUD stays where it is
    if (EVO_HUD && (hud > 0.5 || stillNow || (EVO_HUD_GROW && HudNear(int2(id.xy)) > 0.5)))
        color = Current.Load(int3(id.xy, 0));

    if (HasHudless > 0.5 && HudThreshold > 0.0)
    {
        // The HUD: what the presented image has over the HUD-less one, kept in place
        const float4 base = Current.Load(int3(id.xy, 0));
        const float3 hud = abs(present.rgb - base.rgb);
        const float mask = smoothstep(HudThreshold, HudThreshold * 2.0, max(hud.r, max(hud.g, hud.b)));
        color = lerp(color, present, mask);
    }

    // Diagnostic views
    const float view = EVO_VIEW > 0 ? EVO_VIEW : DebugView;
    if (view > 0.5 && view < 1.5)
    {
        const float2 m = d * OutSize / 96.0; // 48 pixels of motion = full colour
        color.rgb = float3(saturate(0.5 + m.x), saturate(0.5 + m.y), HasDepth > 0.5 ? 0.25 : 0.0);
    }
    else if (view > 1.5 && view < 2.5)
        color.rgb = hud > 0.5 ? float3(1.0, 0.85, 0.1) : sideOnly == 1 ? float3(1.0, 0.5, 0.0) : sideOnly == 2 ? float3(1.0, 0.1, 0.1) : anyCrossed ? float3(0.1, 0.5, 0.15) : chosen == 1 ? float3(1.0, 0.1, 0.8) : chosen == 2 ? float3(0.1, 0.8, 1.0) : color.rgb * 0.35;
    else if (view > 2.5 && view < 3.5)
        color = fromPrevious;
    else if (view > 3.5 && view < 4.5)
        color = fromCurrent;
    else if (view > 4.5 && view < 5.5)
        color = Previous.Load(int3(id.xy, 0)); // the frames as they are
    else if (view > 5.5 && view < 6.5)
        color = Current.Load(int3(id.xy, 0));
    else if (view > 6.5) // the HUD memory, and the 1/8 grid of it
        color.rgb = float3(HudIn.Load(int3(id.xy, 0)).x, HasRing > 0.5 ? HudBlocks.Load(int3(min(int2(uv * RingSize), int2(RingSize) - 1), 0)) * 0.5 : 0.0, 0.0) + Current.Load(int3(id.xy, 0)).rgb * 0.3;

    color.a = present.a;
    if (doubt > EVO_DOUBT && !amongHud && !AmongHud(uv) && hud <= 0.5 && !stillNow && field && length(world * OutSize) > EVO_DOUBT_MOTION) // EvoFlow.hlsl EVO_PASS_CLEAN looks at these again
        HudOut[id.xy] = float2(hud, -trust - 0.01);
    if (HasHudless > 0.5 && flame > 0.05) // the cleaning leaves it alone, and does not take its colour for others
        HudOut[id.xy] = float2(1.0, 0.0);
    Output[id.xy] = color;
}
