// EVOLUTION-593 optical flow (phase 4): the motion between the previous and the current frame, found in the images
// themselves, for what the game's vectors don't follow (a body swaying, animated limbs, the minimap turning, fire).
//
// Three entry points, chosen when compiling:
//   EVO_DOWN  a level of the luminance pyramid: half the size of its source (the colour image, or the level above)
//   EVO_PASS_HUDPOOL  (phase 1.11) the HUD memory at 1/8 size: 1 where any pixel of the 8x8 block is HUD
//   EVO_FLOW  the flow at one level: the best of a few starting motions (none, the game's vector, the coarser level's
//             flow here and around), then a search around it. Coarse to fine: 1/8, 1/4, 1/2 of the screen.
// The flow follows the game's convention: for a pixel of the current frame, the offset to where it was in the previous
// frame, here in uv units.

#if defined(EVO_DOWN)

cbuffer Params : register(b0)
{
    float2 DstSize; // size of the level made here
    float IsColour; // 1: the source is the colour image (its luminance is taken)
    float Pad;
};

Texture2D<float4> Src : register(t0);
RWTexture2D<float> Dst : register(u0);
SamplerState Linear : register(s0);

[numthreads(16, 16, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= (uint2) DstSize))
        return;
    // The bilinear sample at the corner of four source texels is their average
    const float2 uv = (float2(id.xy) + 0.5) / DstSize;
    const float4 s = Src.SampleLevel(Linear, uv, 0);
    Dst[id.xy] = IsColour > 0.5 ? dot(saturate(s.rgb), float3(0.299, 0.587, 0.114)) : s.r;
}

#elif defined(EVO_PASS_HUDPOOL)

#ifndef EVO_POOL_GROW
#define EVO_POOL_GROW 1 // 1: a block next to the HUD counts as HUD too (closes gaps in the ring)
#endif

#ifndef EVO_POOL_LEVEL
#define EVO_POOL_LEVEL 0.35 // the HUD memory above which a pixel counts (bench: 0.35 closes the minimap ring; 0.25 marks the sky)
#endif
#ifndef EVO_POOL_COUNT
#define EVO_POOL_COUNT 3 // that many pixels are needed: one alone is a mistake, not HUD, and would spoil all around it (phase 2.3)
#endif

cbuffer Params : register(b0)
{
    float2 DstSize;  // the 1/8 grid
    float2 SrcSize;  // the HUD memory (output size)
    float Valid;     // 1 when the HUD memory holds something
    float Pad0, Pad1, Pad2;
};

Texture2D<float> Src : register(t0); // the HUD memory
RWTexture2D<float> Dst : register(u0);

[numthreads(16, 16, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= (uint2) DstSize))
        return;
    if (Valid < 0.5)
    {
        Dst[id.xy] = 0.0;
        return;
    }
    float m = 0.0;
    int many = 0;
    const int2 origin = int2(id.xy) * 8 - 8 * EVO_POOL_GROW; // with EVO_POOL_GROW, the blocks around too (closes gaps in the ring)
    [loop] for (int y = 0; y < 8 * (1 + 2 * EVO_POOL_GROW); y++)
        [loop] for (int x = 0; x < 8 * (1 + 2 * EVO_POOL_GROW); x++)
        {
            m = Src.Load(int3(clamp(origin + int2(x, y), int2(0, 0), int2(SrcSize) - 1), 0));
            many += m > EVO_POOL_LEVEL ? 1 : 0;
        }
    Dst[id.xy] = many >= EVO_POOL_COUNT ? 1.0 : 0.0;
}

#elif defined(EVO_PASS_HUDAMONG)

#ifndef EVO_AMONG
#define EVO_AMONG 5 // directions, of eight, in which HUD has to be found to be inside it
#endif

#ifndef EVO_FAR
#define EVO_FAR 10
#endif
#ifndef EVO_ZONE_AROUND
#define EVO_ZONE_AROUND 3 // blocks around that are asked too
#endif
#ifndef EVO_ZONE_KNOWN
#define EVO_ZONE_KNOWN 0.6 // with less than this known around, nothing is said
#endif
#ifndef EVO_ZONE_HUD
#define EVO_ZONE_HUD 0.3 // from here on a block is among the HUD whatever surrounds it...
#endif
#ifndef EVO_ZONE_NEED
#define EVO_ZONE_NEED 3 // directions in which there has to be HUD for that: Geralt stays on the screen too, but alone
#endif
#ifndef EVO_ZONE_WORLD
#define EVO_ZONE_WORLD 0.1 // ...and below minus this it is the world
#endif
#ifndef EVO_AMONG_NEXT
#define EVO_AMONG_NEXT 1 // 1: a block next to the HUD's is among it too
#endif
#ifndef EVO_AMONG_PAIRS
#define EVO_AMONG_PAIRS 0 // opposite directions, of four pairs, that both have to find it: the world between the minimap and the signs beside it is open to one side (phase 2.4)
#endif

cbuffer Params : register(b0)
{
    float2 DstSize; // the 1/8 grid
    float2 Pad;
    float Pad2;
    float HasZone;  // 1 when Zone holds what was learnt
};

Texture2D<float> Src : register(t0);   // what EVO_PASS_HUDPOOL made
Texture2D<float> Zone : register(t1);  // what EVO_PASS_HUDZONE learnt
RWTexture2D<float> Dst : register(u0); // 1 HUD, 0.25 next to it or among it (inside the minimap), 0 world

[numthreads(16, 16, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= (uint2) DstSize))
        return;
    const int2 b = id.xy;
    if (Src.Load(int3(b, 0)) > 0.5)
    {
        Dst[id.xy] = 1.0;
        return;
    }
    const int2 dirs[8] = { int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1), int2(1, 1), int2(-1, -1), int2(1, -1), int2(-1, 1) };
    int found = 0, pairs = 0;
    bool other = false; // the direction before, opposite to every second one
    [loop] for (int d = 0; d < 8; d++)
    {
        bool hit = false;
        [loop] for (int r = 1; r <= 26; r++)
        {
            const int2 q = b + dirs[d] * r;
            if (any(q < 0) || any(q >= int2(DstSize)))
                break;
            if (Src.Load(int3(q, 0)) > 0.5)
            {
                found += r == 1 && EVO_AMONG_NEXT ? 8 : 1;
                pairs += r == 1 && EVO_AMONG_NEXT ? 4 : 0;
                hit = true;
                break;
            }
        }
        pairs += (d & 1) && hit && other ? 1 : 0;
        other = hit;
    }
    bool among = found >= EVO_AMONG && pairs >= EVO_AMONG_PAIRS;
    // What was seen for long there decides (phase 2.4): the world between the minimap and the signs beside it is not HUD
    if (HasZone > 0.5)
    {
        // With its neighbours, so that whole regions come out and not loose blocks
        float sum = 0.0, known = 0.0;
        [loop] for (int y = -EVO_ZONE_AROUND; y <= EVO_ZONE_AROUND; y++)
            [loop] for (int x = -EVO_ZONE_AROUND; x <= EVO_ZONE_AROUND; x++)
            {
                const int2 q = b + int2(x, y);
                const float z = any(q < 0) || any(q >= int2(DstSize)) ? 0.0 : Zone.Load(int3(q, 0));
                const float w = 1.0 / (1.0 + 0.25 * (x * x + y * y));
                sum += z * w;
                known += abs(z) * w;
            }
        const float zone = known > EVO_ZONE_KNOWN ? sum / known : 0.0;
        among = (zone > EVO_ZONE_HUD && found >= EVO_ZONE_NEED) || (among && zone > -EVO_ZONE_WORLD);
    }
    if (among)
    {
        Dst[id.xy] = 0.25;
        return;
    }
    // The world: minus how many blocks away the nearest HUD is (at most EVO_FAR), so that a search can jump that far
    int away = 1;
    bool near = false;
    [loop] for (; away < EVO_FAR && !near; away++)
        [loop] for (int e = -away; e <= away && !near; e++)
        {
            const int2 edge[4] = { int2(e, -away), int2(e, away), int2(-away, e), int2(away, e) };
            [unroll] for (int side = 0; side < 4; side++)
            {
                const int2 q = b + edge[side];
                near = near || (all(q >= 0) && all(q < int2(DstSize)) && Src.Load(int3(q, 0)) > 0.5);
            }
        }
    Dst[id.xy] = -(float) (near ? away - 1 : away);
}

#elif defined(EVO_PASS_HUDZONE)

// Phase 2.4: what each 8x8 block of the screen usually shows, learnt while the camera turns: -1 the world (it goes where
// the game's vectors say), 1 the HUD (it stays, or moves a little by itself, as the minimap turning). 0 not known

#ifndef EVO_ZONE_MOVE
#define EVO_ZONE_MOVE 10.0 // pixels the world has to move there to tell one from the other
#endif
#ifndef EVO_ZONE_RATE
#define EVO_ZONE_RATE 0.2 // how fast it is learnt
#endif
#ifndef EVO_ZONE_FIT
#define EVO_ZONE_FIT 0.5 // the difference, as a share of the contrast there, below which a motion explains the picture
#endif
#ifndef EVO_ZONE_MARGIN
#define EVO_ZONE_MARGIN 0.6 // ...and it has to be this much better than the other one
#endif

cbuffer Params : register(b0)
{
    float2 Size;       // the 1/8 grid
    float2 OutSize;    // the screen, in pixels
    float2 MvTexSize;
    float2 MvAreaSize;
    float2 MvScale;
    float Radius;
    float HasState;
};

Texture2D<float> Cur : register(t0);  // the luminance at 1/4
Texture2D<float> Prev : register(t1);
Texture2D<float> State : register(t2);
Texture2D<float2> Motion : register(t3);
RWTexture2D<float> Dst : register(u0);
SamplerState Linear : register(s0);

float2 MotionOf(float2 uv)
{
    const int2 t = int2(clamp(uv, 0.0, 1.0) * MvAreaSize);
    return Motion.Load(int3(min(t, int2(MvTexSize) - 1), 0)) * MvScale / MvAreaSize;
}

static float gCur[25];
static float gContrast;
float Fit(float2 at) // the previous frame at 'at' against the current one here, without their mean brightness
{
    float b[25], mean = 0.0, sum = 0.0;
    [unroll] for (int i = 0; i < 25; i++)
    {
        b[i] = Prev.SampleLevel(Linear, at + float2(i % 5 - 2, i / 5 - 2) * 4.0 / OutSize, 0);
        mean += b[i] / 25.0;
    }
    [unroll] for (int j = 0; j < 25; j++)
        sum += abs(gCur[j] - (b[j] - mean));
    return sum / 25.0 / gContrast;
}

[numthreads(16, 16, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= (uint2) Size))
        return;
    const float2 uv = min((float2(id.xy) + 0.5) * 8.0 / OutSize, 1.0);
    float state = HasState > 0.5 ? State.Load(int3(id.xy, 0)) : 0.0;
    const float2 d = MotionOf(uv);
    const float moves = length(d * OutSize);
    // The same motion all around: next to an object that moves otherwise (Geralt) nothing can be told
    float spread = 0.0;
    [unroll] for (int s = 0; s < 4; s++)
        spread = max(spread, length((MotionOf(uv + float2(s & 1 ? 1 : -1, s & 2 ? 1 : -1) * 12.0 / OutSize) - d) * OutSize));
    const float2 p = uv + d;
    [branch] if (moves > EVO_ZONE_MOVE && spread < 0.25 * moves && all(p > 0.0) && all(p < 1.0))
    {
        float mean = 0.0, contrast = 0.0;
        [unroll] for (int i = 0; i < 25; i++)
        {
            gCur[i] = Cur.SampleLevel(Linear, uv + float2(i % 5 - 2, i / 5 - 2) * 4.0 / OutSize, 0);
            mean += gCur[i] / 25.0;
        }
        [unroll] for (int j = 0; j < 25; j++)
        {
            gCur[j] -= mean;
            contrast += abs(gCur[j]) / 25.0;
        }
        gContrast = contrast + 0.002;
        // Where the world would come from the HUD's place it can't be seen, and says nothing against it
        const bool hidden = HasState > 0.5 && State.Load(int3(int2(p * OutSize / 8.0), 0)) > 0.3;
        if (contrast > 0.004)
        {
            const float world = Fit(p);
            float own = Fit(uv);
            const float reach = min(moves * 0.3, 16.0);
            [unroll] for (int r = 1; r <= 2; r++)
                [unroll] for (int a = 0; a < 8; a++)
                    own = min(own, Fit(uv + float2(cos(a * 0.785398), sin(a * 0.785398)) * reach * r * 0.5 / OutSize));
            if (own < EVO_ZONE_FIT && own < world * EVO_ZONE_MARGIN)
                state = lerp(state, 1.0, EVO_ZONE_RATE);
            else if (!hidden && world < EVO_ZONE_FIT && world < own * EVO_ZONE_MARGIN)
                state = lerp(state, -1.0, EVO_ZONE_RATE);
        }
    }
    Dst[id.xy] = state;
}

#elif defined(EVO_PASS_SHADESUM) || defined(EVO_PASS_SHADESOLVE)

// Phase 2.2: how the game darkens the picture towards its corners, learnt from surfaces seen at two places of the screen in
// two frames. Model: log(brightness) = log(what it would be) + (k.x r2 + k.y r2^2 + k.z r2^3) (1 - brightness)^2, r2 the
// squared distance to the centre (1 at the middle of the sides). A least-squares fit, a little more of it each frame.
//   EVO_PASS_SHADESUM    adds up this frame's evidence (whole numbers, as only those can be added by many at once)
//   EVO_PASS_SHADESOLVE  mixes it with that of the frames before and solves for k
// The state, 16 numbers: 0-2 k, 3 how much evidence, 4-9 the matrix (00 01 02 11 12 22), 10-12 the right side, 13 this
// frame's change of exposure
// Phase 4.5: some games (Control) make the whole picture lighter or darker as the camera turns, up to a quarter between two
// frames: nothing matched, and the parts taken from each frame showed as light and dark patches. How much is what most of
// the picture says: the fullest place of a histogram of log(now / before), once the corners are taken into account

#ifndef EVO_GAIN_POW
#define EVO_GAIN_POW 0.0 // how much less the bright parts change: (1 - brightness) to this (bench: 0 beats 1 and 2)
#endif
#ifndef EVO_GAIN_MOST
#define EVO_GAIN_MOST 0.2 // the part of the picture that has to agree
#endif
#define EVO_GAIN_BIN 0.02
#define EVO_GAIN_BINS 64

#ifndef EVO_SHADE_KEEP
#define EVO_SHADE_KEEP 0.92 // what the evidence before keeps, for each frame that brings plenty
#endif
#ifndef EVO_SHADE_TOL
#define EVO_SHADE_TOL 0.06 // a pair this far (in logarithms) from what was learnt counts half: it may not be the same surface
#endif

cbuffer Params : register(b0)
{
    float2 Size;       // of the luminance level (1/8)
    float2 SeedSize;
    float2 MvTexSize;
    float2 MvAreaSize;
    float2 MvScale;
    float Radius;
    float HasState;    // 1: State holds what was learnt so far
};

float Unit() { return 4e8 / (Size.x * Size.y); } // so that the sums fit in 32 bits

#if defined(EVO_PASS_SHADESUM)

Texture2D<float> Cur : register(t0);
Texture2D<float> Prev : register(t1);
Texture2D<float> State : register(t2);
Texture2D<float2> Motion : register(t3);
RWTexture2D<uint> Sums : register(u0);
SamplerState Linear : register(s0);

float3 Terms(float2 uv, float l)
{
    const float2 q = uv * 2.0 - 1.0;
    const float r2 = dot(q, q);
    return float3(r2, r2 * r2, r2 * r2 * r2) * (1.0 - l) * (1.0 - l) * float3(1.0, 0.5, 0.25);
}
void Add(uint i, float v) { InterlockedAdd(Sums[uint2(i, 0)], asuint((int) round(v * Unit()))); }

[numthreads(16, 16, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= (uint2) Size))
        return;
    const float2 uv = (float2(id.xy) + 0.5) / Size;
    const int2 t = int2(uv * MvAreaSize);
    const float2 d = Motion.Load(int3(min(t, int2(MvTexSize) - 1), 0)) * MvScale / MvAreaSize;
    const float2 p = uv + d, edge = 1.0 / Size;
    if (length(d * Size) < 1.5 || any(p < edge) || any(p > 1.0 - edge) || any(uv < edge) || any(uv > 1.0 - edge))
        return;
    const float now = Cur.SampleLevel(Linear, uv, 0), before = Prev.SampleLevel(Linear, p, 0);
    if (min(now, before) < 0.02)
        return;
    const float3 x = Terms(uv, now) - Terms(p, before);
    const float y = log(now / before);
    const float3 k = HasState > 0.5 ? float3(State.Load(int3(0, 0, 0)), State.Load(int3(1, 0, 0)), State.Load(int3(2, 0, 0))) : 0.0;
    const float e = (y - dot(k * float3(1.0, 2.0, 4.0), x)) / EVO_SHADE_TOL;
    const float w = 1.0 / (1.0 + e * e);
    const float gain = e * EVO_SHADE_TOL / pow(max(1.0 - 0.5 * (now + before), 0.2), EVO_GAIN_POW);
    Add(16 + (uint) clamp(round(gain / EVO_GAIN_BIN) + EVO_GAIN_BINS / 2, 0.0, EVO_GAIN_BINS - 1.0), 1.0);
    Add(3, w);
    Add(4, w * x.x * x.x);
    Add(5, w * x.x * x.y);
    Add(6, w * x.x * x.z);
    Add(7, w * x.y * x.y);
    Add(8, w * x.y * x.z);
    Add(9, w * x.z * x.z);
    Add(10, w * x.x * y);
    Add(11, w * x.y * y);
    Add(12, w * x.z * y);
}

#else

Texture2D<uint> Sums : register(t0);
Texture2D<float> State : register(t1);
RWTexture2D<float> NewState : register(u0);

[numthreads(1, 1, 1)]
void CSMain()
{
    float s[16];
    const float total = Size.x * Size.y;
    const float fresh = asint(Sums.Load(int3(3, 0, 0))) / Unit() / total; // the share of the picture that gave evidence
    // The change of exposure: the five places in a row that hold the most
    float all5 = 0.0, most = 0.0, middle = 0.0, votes[EVO_GAIN_BINS];
    [unroll] for (int h = 0; h < EVO_GAIN_BINS; h++)
    {
        votes[h] = asint(Sums.Load(int3(16 + h, 0, 0))) / Unit() / total;
        all5 += votes[h];
    }
    [unroll] for (int g = 2; g < EVO_GAIN_BINS - 2; g++)
    {
        const float sum = votes[g - 2] + votes[g - 1] + votes[g] + votes[g + 1] + votes[g + 2];
        if (sum > most)
        {
            most = sum;
            middle = g + (votes[g + 1] - votes[g - 1] + 2.0 * (votes[g + 2] - votes[g - 2])) / sum - EVO_GAIN_BINS / 2;
        }
    }
    float exposure = middle * EVO_GAIN_BIN;
    exposure *= smoothstep(0.006, 0.015, abs(exposure)) * smoothstep(EVO_GAIN_MOST * 0.7, EVO_GAIN_MOST, most / max(all5, 1e-6)) * smoothstep(0.02, 0.06, all5);
    // The corners are learnt while it stays the same
    const float steady = 1.0 - smoothstep(0.015, 0.04, abs(exposure));
    const float keep = HasState > 0.5 ? lerp(1.0, EVO_SHADE_KEEP, saturate(fresh / 0.1) * steady) : 0.0;
    [unroll] for (int i = 0; i < 16; i++)
        s[i] = i < 3 || i > 12 ? 0.0 : steady * asint(Sums.Load(int3(i, 0, 0))) / Unit() / total + (keep > 0.0 ? keep * State.Load(int3(i, 0, 0)) : 0.0);

    const float ridge = 1e-6 + 1e-3 * s[4]; // with little evidence, no correction
    const float a = s[4] + ridge, b = s[5], c = s[6], d = s[7] + ridge, e = s[8], f = s[9] + ridge;
    const float A = d * f - e * e, B = c * e - b * f, C = b * e - c * d;
    const float det = a * A + b * B + c * C;
    float3 k = 0.0;
    if (s[3] > 0.02 && det > 1e-20)
    {
        const float3 y = float3(s[10], s[11], s[12]);
        k = float3(A * y.x + B * y.y + C * y.z,
                   B * y.x + (a * f - c * c) * y.y + (b * c - a * e) * y.z,
                   C * y.x + (b * c - a * e) * y.y + (a * d - b * b) * y.z) / det;
        k *= float3(1.0, 0.5, 0.25);
        if (any(isnan(k)) || any(isinf(k)))
            k = 0.0;
    }
    s[0] = k.x;
    s[1] = k.y;
    s[2] = k.z;
    s[13] = exposure;
    [unroll] for (int j = 0; j < 16; j++)
        NewState[uint2(j, 0)] = s[j];
}
#endif

#elif defined(EVO_PASS_CLEAN)

// Phase 2.3: each pixel of the generated frame chooses its motion alone, so where nothing matches well some choose
// differently from all those around and leave specks. Those in doubt that stand out from their surroundings take the
// colour of the neighbour that is most like all the others (a vector median: no new colours, edges stay sharp)

#ifndef EVO_CLEAN_RADIUS
#define EVO_CLEAN_RADIUS 3
#endif
#ifndef EVO_CLEAN_NEAR
#define EVO_CLEAN_NEAR 4 // how far the neighbours in doubt are looked for (0: only the pixel itself)
#endif
#ifndef EVO_CLEAN_FEW
#define EVO_CLEAN_FEW 1 // how many of the eight are enough
#endif
#ifndef EVO_CLEAN_RATIO
#define EVO_CLEAN_RATIO 1.1 // it stands out when it differs from the others this much more than the most typical one
#endif
#ifndef EVO_CLEAN_SURE
#define EVO_CLEAN_SURE 1.0 // what a neighbour that is not in doubt counts, next to one that is
#endif
#ifndef EVO_CLEAN_STEP
#define EVO_CLEAN_STEP 1
#endif
#ifndef EVO_CLEAN_TRY
#define EVO_CLEAN_TRY 4
#endif
#ifndef EVO_CLEAN_AGAINST
#define EVO_CLEAN_AGAINST 2
#endif
#define EVO_CLEAN_N ((2 * EVO_CLEAN_RADIUS + 1) * (2 * EVO_CLEAN_RADIUS + 1))
#define EVO_CLEAN_READ ((EVO_CLEAN_N + EVO_CLEAN_AGAINST - 1) / EVO_CLEAN_AGAINST)
#define EVO_CLEAN_EACH (EVO_CLEAN_TRY / EVO_CLEAN_AGAINST) // EVO_CLEAN_TRY has to be a multiple of EVO_CLEAN_AGAINST
#define EVO_CLEAN_FIRST (EVO_CLEAN_READ / 2 % EVO_CLEAN_EACH)

cbuffer Params : register(b0)
{
    float2 Size;
    float On;         // 2: the motion is a guess, lone dots are taken away too (phase 6.1)
    float HasHudless; // 1: Present is World with the HUD on it, put on here, last (phase 2.6)
};

Texture2D<float4> Raw : register(t0);
Texture2D<float2> Hud : register(t1); // the HUD memory: x HUD, y below 0 in doubt
Texture2D<float4> Present : register(t2); // this frame as presented
Texture2D<float4> World : register(t3);   // this frame before the HUD
RWTexture2D<float4> Dst : register(u0);

float HudOver(int2 p) // how much the HUD changes this pixel
{
    const int3 q = int3(clamp(p, int2(0, 0), int2(Size) - 1), 0);
    const float3 d = abs(Present.Load(q).rgb - World.Load(q).rgb);
    return max(d.r, max(d.g, d.b));
}

// Any difference is HUD where a clear one is near: its soft edges and the spots where it happens to look like the world
// behind. Alone, a small one may be grain that the game adds at the end
bool IsHud(int2 p)
{
    const float here = HudOver(p);
    if (here > 0.03)
        return true;
    if (here < 0.002)
        return false;
    const int2 around[8] = { int2(2, 0), int2(-2, 0), int2(0, 2), int2(0, -2), int2(4, 4), int2(-4, 4), int2(4, -4), int2(-4, -4) };
    [unroll] for (int k = 0; k < 8; k++)
        if (HudOver(p + around[k]) > 0.03)
            return true;
    return false;
}

// Phase 4.4: what is seen through the HUD moves with the world. Put on as it was presented, a see-through compass kept the
// world of the current frame behind it. The least the HUD can cover here: a dark glass takes a part of the light away, the
// same part around; something lighter covers at least what is needed to get there from the world to white
#ifndef EVO_HUD_THROUGH
#define EVO_HUD_THROUGH 2 // 0: as presented; 1: dark glass only; 2: light marks as well
#endif
#ifndef EVO_HUD_GLASS
#define EVO_HUD_GLASS 0.02 // how equally the three colours have to be darkened to be a dark glass
#endif
#ifndef EVO_HUD_PROVE
#define EVO_HUD_PROVE 0.0004 // how much the world has to change around for it to tell whether it is seen (0: not asked)
#endif
#ifndef EVO_HUD_PRIOR
#define EVO_HUD_PRIOR 0.5 // what is believed where the world does not tell
#endif
// How much of the world's detail around is in the presented image too: none in a map or an icon that covers it all
float Shows(int2 p, float most)
{
    float3 a1 = 0.0, b1 = 0.0;
    float ab = 0.0, aa = 0.0;
    [unroll] for (int y = -2; y <= 2; y++)
        [unroll] for (int x = -2; x <= 2; x++)
        {
            const int3 q = int3(clamp(p + int2(x, y) * 3, int2(0, 0), int2(Size) - 1), 0);
            const float3 a = World.Load(q).rgb, b = Present.Load(q).rgb;
            a1 += a;
            b1 += b;
            ab += dot(a, b);
            aa += dot(a, a);
        }
    const float covary = (ab - dot(a1, b1) / 25.0) / 75.0, vary = (aa - dot(a1, a1) / 25.0) / 75.0;
    return (covary + EVO_HUD_PROVE * EVO_HUD_PRIOR * most) / (max(vary, 0.0) + EVO_HUD_PROVE);
}

float3 HudOn(int2 p, float3 world)
{
    const float3 on = Present.Load(int3(p, 0)).rgb, under = World.Load(int3(p, 0)).rgb;
    if (EVO_HUD_THROUGH == 0 || max(max(under.r, under.g), under.b) > 1.0 || max(max(on.r, on.g), on.b) > 1.0)
        return on;
    const int2 around[9] = { int2(0, 0), int2(2, 0), int2(-2, 0), int2(0, 2), int2(0, -2), int2(4, 4), int2(-4, 4), int2(4, -4), int2(-4, -4) };
    float3 lit = 0.0, left = 0.0;
    float glass = 0.0;
    [unroll] for (int k = 0; k < 9; k++)
    {
        const int3 q = int3(clamp(p + around[k], int2(0, 0), int2(Size) - 1), 0);
        const float3 a = World.Load(q).rgb, b = Present.Load(q).rgb;
        if (all(b <= a + 0.006))
        {
            lit += a;
            left += b;
            glass += 1.0;
        }
    }
    const float passes = dot(left, 1.0) / max(dot(lit, 1.0), 1e-4); // how much light gets through
    const float off = max(max(abs(on.r - under.r * passes), abs(on.g - under.g * passes)), abs(on.b - under.b * passes));
    float through = 0.0;
    if (glass >= 5.0 && dot(lit, 1.0) > 0.05)
        through = saturate(passes) * (1.0 - smoothstep(EVO_HUD_GLASS, EVO_HUD_GLASS * 2.0, off));
    if (EVO_HUD_THROUGH == 2)
    {
        const float3 d = on - under;
        const float3 needs = d > 0.0 ? d / max(1.0 - under, 0.004) : -d / max(under, 0.004);
        through = max(through, 1.0 - saturate(max(max(needs.r, needs.g), needs.b)));
    }
    [branch] if (EVO_HUD_PROVE > 0.0 && through > 0.0)
        through = clamp(Shows(p, through), 0.0, through);
    return saturate(on + through * (world - under));
}

// Phase 6.1: with a guessed motion the choice of each pixel is less sure, and some differ from all those around: dots along
// the outline of who runs, even with the world still. Such a dot has few alike around it (looking for two or three together as well took detail away: worse on the bench); so does the game's own grain, so
// only what stands out clearly more than anything the real frame has around here is taken for one
#ifndef EVO_DOT_FLOOR
#define EVO_DOT_FLOOR 0.10 // bench: 0.05 takes grain away in noisy pictures
#endif
#ifndef EVO_DOT_RATIO
#define EVO_DOT_RATIO 1.3
#endif
#ifndef EVO_DOT_ALIKE
#define EVO_DOT_ALIKE 4 // how many of the eight around have to be alike for it not to be one
#endif
static const int2 kRound[8] = { int2(-1, -1), int2(0, -1), int2(1, -1), int2(-1, 0), int2(1, 0), int2(-1, 1), int2(0, 1), int2(1, 1) };

float Alone(Texture2D<float4> tex, int2 p) // the difference to the EVO_DOT_ALIKE-th most alike of those around
{
    const int2 last = int2(Size) - 1;
    const float3 here = tex.Load(int3(clamp(p, int2(0, 0), last), 0)).rgb;
    float least[EVO_DOT_ALIKE];
    [unroll] for (int i = 0; i < EVO_DOT_ALIKE; i++)
        least[i] = 1e9;
    [unroll] for (int k = 0; k < 8; k++)
    {
        const float3 d = abs(here - tex.Load(int3(clamp(p + kRound[k], int2(0, 0), last), 0)).rgb);
        float v = max(d.r, max(d.g, d.b));
        [unroll] for (int j = 0; j < EVO_DOT_ALIKE; j++)
        {
            const float low = min(least[j], v);
            v = max(least[j], v);
            least[j] = low;
        }
    }
    return least[EVO_DOT_ALIKE - 1];
}

float3 WithoutDot(int2 p, float3 colour)
{
    const float alone = Alone(Raw, p);
    [branch] if (alone <= EVO_DOT_FLOOR)
        return colour;
    float usual = 0.0;
    [loop] for (int n = 0; n < 9 && alone > usual * EVO_DOT_RATIO; n++)
        usual = max(usual, Alone(World, p + (int2(n % 3, n / 3) - 1) * 2));
    [branch] if (alone <= usual * EVO_DOT_RATIO)
        return colour;
    // The one around most like the others
    float3 c[8];
    [unroll] for (int i = 0; i < 8; i++)
        c[i] = Raw.Load(int3(clamp(p + kRound[i], int2(0, 0), int2(Size) - 1), 0)).rgb;
    float best = 1e9;
    [unroll] for (int a = 0; a < 8; a++)
    {
        float sum = 0.0;
        [unroll] for (int b = 0; b < 8; b++)
            sum += dot(abs(c[a] - c[b]), 1.0);
        if (sum < best)
        {
            best = sum;
            colour = c[a];
        }
    }
    return colour;
}

[numthreads(16, 16, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= (uint2) Size))
        return;
    const bool hudHere = HasHudless > 0.5 && IsHud(int2(id.xy));
    [branch] if (hudHere && EVO_HUD_THROUGH == 0)
    {
        Dst[id.xy] = Present.Load(int3(id.xy, 0));
        return;
    }
    float4 colour = Raw.Load(int3(id.xy, 0));
    // In doubt itself, or with some next to it: the edge of a patch of specks is specks too
    const float2 self = Hud.Load(int3(id.xy, 0));
    int doubts = self.y < 0.0 ? 99 : 0;
    [unroll] for (int v = -1; v <= 1 && EVO_CLEAN_NEAR > 0; v++)
        [unroll] for (int u = -1; u <= 1; u++)
            doubts += Hud.Load(int3(clamp(int2(id.xy) + int2(u, v) * EVO_CLEAN_NEAR, int2(0, 0), int2(Size) - 1), 0)).y < 0.0 ? 1 : 0;
    [branch] if (On > 0.5 && EVO_CLEAN_RADIUS > 0 && self.x <= 0.5 && doubts >= EVO_CLEAN_FEW)
    {
        // One of every EVO_CLEAN_AGAINST is read: the others are neither tried nor compared with (phase 3.4)
        float3 c[EVO_CLEAN_READ];
        float w[EVO_CLEAN_READ], sums[EVO_CLEAN_READ];
        const int side = 2 * EVO_CLEAN_RADIUS + 1;
        [unroll] for (int n = 0; n < EVO_CLEAN_READ; n++)
        {
            const int2 o = int2(n * EVO_CLEAN_AGAINST % side, n * EVO_CLEAN_AGAINST / side) - EVO_CLEAN_RADIUS;
            const int3 q = int3(clamp(int2(id.xy) + o * EVO_CLEAN_STEP, int2(0, 0), int2(Size) - 1), 0);
            const float2 h = Hud.Load(q);
            c[n] = Raw.Load(q).rgb;
            w[n] = h.x > 0.5 ? 0.0 : h.y < 0.0 ? 1.0 : EVO_CLEAN_SURE; // the HUD is not a neighbour
            sums[n] = 0.0;
        }
        // One of every few is tried, the pixel itself among them. Two that are both tried are compared once for the two
        [unroll] for (int p = EVO_CLEAN_FIRST; p < EVO_CLEAN_READ; p += EVO_CLEAN_EACH)
            [unroll] for (int k = 0; k < EVO_CLEAN_READ; k++)
            {
                const bool both = k % EVO_CLEAN_EACH == EVO_CLEAN_FIRST;
                if (both && k <= p)
                    continue;
                const float off = dot(abs(c[p] - c[k]), 1.0);
                sums[p] += w[k] * off;
                if (both)
                    sums[k] += w[p] * off;
            }
        const float own = sums[EVO_CLEAN_READ / 2];
        float best = 1e9;
        float3 typical = colour.rgb;
        [unroll] for (int t = EVO_CLEAN_FIRST; t < EVO_CLEAN_READ; t += EVO_CLEAN_EACH)
            if (w[t] > 0.0 && sums[t] < best)
            {
                best = sums[t];
                typical = c[t];
            }
        if (own > best * EVO_CLEAN_RATIO)
            colour.rgb = typical;
    }
    else if (On > 1.5 && self.x <= 0.5)
        colour.rgb = WithoutDot(int2(id.xy), colour.rgb);
    [branch] if (hudHere)
        colour = float4(HudOn(int2(id.xy), colour.rgb), Present.Load(int3(id.xy, 0)).a);
    Dst[id.xy] = colour;
}

#elif defined(EVO_PASS_MEND)

// Phase 6: the motion of a game that gives none. What another program worked out for it is right for the still world at best:
// what moves by itself (the player's character) has the world's motion or none, and now and then all of it is wrong. Each
// motion is tried on the picture, and where it doesn't fit, one that does takes its place: the flow's, here or around, or that
// of a neighbour. Everything after this pass takes it for the game's

#ifndef EVO_MEND_BLOCK
#define EVO_MEND_BLOCK 2 // the block compared is (2 x 2 + 1)^2 samples (bench: 3 costs 0.6 ms more for 0.03 dB)...
#endif
#ifndef EVO_MEND_STEP
#define EVO_MEND_STEP 2.0 // ...this many texels of the half-size picture apart
#endif
#ifndef EVO_MEND_ENOUGH
#define EVO_MEND_ENOUGH 0.010 // given motions that match this well stay
#endif
#ifndef EVO_MEND_KEEP
#define EVO_MEND_KEEP 0.95 // another has to be this much better (bench: 0.95 beats 0.8)
#endif
#ifndef EVO_MEND_REACH
#define EVO_MEND_REACH 16.0 // texels to the neighbours whose motion is tried too
#endif

cbuffer Params : register(b0)
{
    float2 Size;       // the motion area: what is written
    float2 LumSize;    // the half-size picture
    float2 MvTexSize;
    float2 MvAreaSize;
    float2 MvScale;
};

Texture2D<float> Cur : register(t0);
Texture2D<float> Prev : register(t1);
Texture2D<float2> Seed : register(t2);   // the flow, half size, uv units
Texture2D<float2> Motion : register(t3); // as given
RWTexture2D<float2> Dst : register(u0);  // in pixels of the motion area
SamplerState Linear : register(s0);

float2 GivenAt(float2 uv)
{
    const int2 t = int2(saturate(uv) * MvAreaSize);
    return Motion.Load(int3(min(t, int2(MvTexSize) - 1), 0)) * MvScale / MvAreaSize;
}

#define EVO_MEND_SIDE (2 * EVO_MEND_BLOCK + 1)
static float gBlock[EVO_MEND_SIDE * EVO_MEND_SIDE];

float Cost(float2 uv, float2 d, float limit)
{
    const float2 texel = EVO_MEND_STEP / LumSize;
    const float n = EVO_MEND_SIDE * EVO_MEND_SIDE;
    float sum = 0.0;
    [unroll] for (int y = 0; y < EVO_MEND_SIDE; y++)
    {
        [branch] if (sum <= limit * n)
        {
            [unroll] for (int x = 0; x < EVO_MEND_SIDE; x++)
                sum += abs(gBlock[y * EVO_MEND_SIDE + x] - Prev.SampleLevel(Linear, uv + d + float2(x - EVO_MEND_BLOCK, y - EVO_MEND_BLOCK) * texel, 0));
        }
    }
    return sum / n;
}

[numthreads(16, 16, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    // One decision for each 2x2: a quarter of the work, the same result on the bench
    const uint2 first = id.xy * 2;
    if (any(first >= (uint2) Size))
        return;
    const float2 uv = min((float2(first) + 1.0) / Size, 1.0);
    [unroll] for (int b = 0; b < EVO_MEND_SIDE * EVO_MEND_SIDE; b++)
        gBlock[b] = Cur.SampleLevel(Linear, uv + float2(b % EVO_MEND_SIDE - EVO_MEND_BLOCK, b / EVO_MEND_SIDE - EVO_MEND_BLOCK) * EVO_MEND_STEP / LumSize, 0);

    float2 best = GivenAt(uv);
    float bestCost = Cost(uv, best, 1e9);
    bool mended = false;
    [branch] if (bestCost > EVO_MEND_ENOUGH)
    {
        bestCost *= EVO_MEND_KEEP;
        const float2 reach = EVO_MEND_REACH / LumSize;
        const float2 offs[9] = { float2(0, 0), float2(1, 0), float2(-1, 0), float2(0, 1), float2(0, -1), float2(2, 2), float2(-2, 2), float2(2, -2), float2(-2, -2) };
        [loop] for (int k = 0; k < 18; k++)
        {
            const float2 at = uv + offs[k % 9] * reach;
            const float2 d = k < 9 ? Seed.SampleLevel(Linear, at, 0) : GivenAt(at);
            const float c = Cost(uv, d, bestCost);
            if (c < bestCost)
            {
                best = d;
                bestCost = c;
                mended = true;
            }
        }
    }
    [unroll] for (int i = 0; i < 4; i++)
    {
        const uint2 at = first + uint2(i & 1, i >> 1);
        if (all(at < (uint2) Size))
            Dst[at] = (mended ? best : GivenAt((float2(at) + 0.5) / Size)) * MvAreaSize;
    }
}

#elif defined(EVO_FLOW)

#ifndef EVO_FLOW_ENOUGH
#define EVO_FLOW_ENOUGH 0.012 // a motion that matches this well is not searched any further (phase 2.1; 0: always searched)
#endif

#ifndef EVO_FLOW_BLOCK
#define EVO_FLOW_BLOCK 3 // the block compared is (2 x 3 + 1)^2 = 7x7 texels of the level (bench: 3 beats 2)
#endif
#ifndef EVO_FLOW_SMOOTH
#define EVO_FLOW_SMOOTH 0.012 // cost added per texel of distance from the starting motion (keeps the flow smooth; bench: 0.012)
#endif

cbuffer Params : register(b0)
{
    float2 Size;       // size of this level
    float2 SeedSize;   // size of the coarser level's flow
    float2 MvTexSize;  // the game's motion vectors
    float2 MvAreaSize;
    float2 MvScale;
    float Radius;      // search radius, in texels of this level
    float HasSeed;     // 1: Seed holds the coarser level's flow
    float HasGame;     // 1: Motion holds the game's vectors
    float Pad0, Pad1, Pad2;
};

Texture2D<float> Cur : register(t0);    // this level, current frame
Texture2D<float> Prev : register(t1);   // this level, previous frame
Texture2D<float2> Seed : register(t2);  // coarser level's flow (uv units)
Texture2D<float2> Motion : register(t3); // the game's vectors
RWTexture2D<float2> Flow : register(u0);
SamplerState Linear : register(s0);

#define EVO_FLOW_SIDE (2 * EVO_FLOW_BLOCK + 1)
static float gBlock[EVO_FLOW_SIDE * EVO_FLOW_SIDE]; // the block around the pixel in the current frame, read once

// How badly it matches the block around p + d (previous); d in uv units. A motion that already matches worse than 'limit'
// half way is not measured any further: what comes back is then above it too, and it loses all the same (phase 3.4)
float Cost(float2 uv, float2 d, float limit)
{
    const float2 texel = 1.0 / Size;
    const float n = EVO_FLOW_SIDE * EVO_FLOW_SIDE;
    float sum = 0.0;
    [unroll] for (int y = 0; y < EVO_FLOW_SIDE; y++)
    {
        [branch] if (sum <= limit * n)
        {
            [unroll] for (int x = 0; x < EVO_FLOW_SIDE; x++)
                sum += abs(gBlock[y * EVO_FLOW_SIDE + x] - Prev.SampleLevel(Linear, uv + d + float2(x - EVO_FLOW_BLOCK, y - EVO_FLOW_BLOCK) * texel, 0));
        }
    }
    return sum / n;
}

[numthreads(16, 16, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= (uint2) Size))
        return;
    const float2 uv = (float2(id.xy) + 0.5) / Size;
    const float2 texel = 1.0 / Size;

    [unroll] for (int b = 0; b < EVO_FLOW_SIDE * EVO_FLOW_SIDE; b++)
        gBlock[b] = Cur.Load(int3(clamp(int2(id.xy) + int2(b % EVO_FLOW_SIDE, b / EVO_FLOW_SIDE) - EVO_FLOW_BLOCK, int2(0, 0), int2(Size) - 1), 0));

    // Starting motions: none, the game's vector, the coarser flow here and at its four neighbours
    float2 best = 0.0;
    float bestCost = Cost(uv, best, 1e9);
    if (HasGame > 0.5)
    {
        const int2 t = int2(saturate(uv) * MvAreaSize);
        const float2 g = Motion.Load(int3(min(t, int2(MvTexSize) - 1), 0)) * MvScale / MvAreaSize;
        const float c = Cost(uv, g, bestCost);
        if (c < bestCost)
        {
            best = g;
            bestCost = c;
        }
    }
    if (HasSeed > 0.5)
    {
        const float2 seedTexel = 1.0 / SeedSize;
        const float2 offs[5] = { float2(0, 0), float2(1, 0), float2(-1, 0), float2(0, 1), float2(0, -1) };
        [loop] for (int k = 0; k < 5; k++)
        {
            const float2 s = Seed.SampleLevel(Linear, uv + offs[k] * seedTexel, 0);
            if (all(abs(s - best) * Size < 0.01)) // measured already
                continue;
            const float c = Cost(uv, s, bestCost);
            if (c < bestCost)
            {
                best = s;
                bestCost = c;
            }
        }
    }

    // The search around the best start, a little dearer the farther it goes
    if (bestCost < EVO_FLOW_ENOUGH)
    {
        Flow[id.xy] = best;
        return;
    }
    const float2 start = best;
    const int r = (int) Radius;
    [loop] for (int y = -r; y <= r; y++)
    {
        [loop] for (int x = -r; x <= r; x++)
        {
            if (x == 0 && y == 0)
                continue;
            const float2 d = start + float2(x, y) * texel;
            const float dearer = EVO_FLOW_SMOOTH * length(float2(x, y));
            if (dearer >= bestCost)
                continue;
            const float c = Cost(uv, d, bestCost - dearer) + dearer;
            if (c < bestCost)
            {
                best = d;
                bestCost = c;
            }
        }
    }

    Flow[id.xy] = best;
}

#endif
