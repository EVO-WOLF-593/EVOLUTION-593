// EVOLUTION-593 motion field (phase 2.0): what is at each spot of the generated frame, found by carrying every surface of
// the current frame to where it is at time T, the nearest one on top. A thin object (a sword's hilt) lands whole, and a
// spot where nothing lands is what the current frame hides: the background, which the previous frame shows.
//
// Entry points, in the order they run, all at the size of the game's vectors:
//   EVO_FIELD_CLEAR   empties the nearness grid
//   EVO_FIELD_NEAR    carries how near each surface is; the nearest stays
//   EVO_FIELD_MOTION  carries the motion of the surface that stayed
//   EVO_FIELD_KEEP    a readable copy of the depth, for the next frame (at the size of the depth texture)
//   EVO_FIELD_FILL    gives each empty spot the motion of the background around it
// Result: xy the motion (uv units, current -> previous), z how near (larger is nearer), w 1 carried, 0 empty and filled

cbuffer Params : register(b0)
{
    float2 AreaSize;     // the grid: the part of the motion texture in use
    float2 MvTexSize;
    float2 MvScale;
    float2 DepthTexSize;
    float2 DepthAreaSize;
    float T;             // time of the generated frame
    float GivenInverted;
};

Texture2D<float2> Motion : register(t0);
Texture2D<float> Depth : register(t1);
Texture2D<uint> Nearest : register(t2);
Texture2D<float4> Carried : register(t3);

float2 MotionOf(int2 p) { return Motion.Load(int3(min(p, int2(MvTexSize) - 1), 0)) * MvScale / AreaSize; }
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

float NearOf(int2 p)
{
    const int2 d = int2((float2(p) + 0.5) / AreaSize * DepthAreaSize);
    const float z = UsualDepth(Depth.Load(int3(min(d, int2(DepthTexSize) - 1), 0)));
    return max(InvertedDepth > 0.5 ? z : 1.0 - z, 1e-9); // never 0: that is "empty"
}
int2 Landing(int2 p) { return int2(floor(float2(p) + 0.5 + (1.0 - T) * MotionOf(p) * AreaSize)); }

#if defined(EVO_FIELD_CLEAR)
RWTexture2D<uint> Grid : register(u0);
[numthreads(16, 16, 1)] void CSMain(uint3 id : SV_DispatchThreadID) { Grid[id.xy] = 0; }

#elif defined(EVO_FIELD_KEEP)
RWTexture2D<float> Kept : register(u0);
[numthreads(16, 16, 1)] void CSMain(uint3 id : SV_DispatchThreadID) { Kept[id.xy] = Depth.Load(int3(id.xy, 0)); }

#elif defined(EVO_FIELD_NEAR)
RWTexture2D<uint> Grid : register(u0);
[numthreads(16, 16, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= (uint2) AreaSize))
        return;
    const int2 to = Landing(id.xy);
    if (all(to >= 0) && all(to < int2(AreaSize)))
        InterlockedMax(Grid[to], asuint(NearOf(id.xy))); // positive floats sort like their bits
}

#elif defined(EVO_FIELD_MOTION)
RWTexture2D<float4> Field : register(u0);
[numthreads(16, 16, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= (uint2) AreaSize))
        return;
    const int2 to = Landing(id.xy);
    const float n = NearOf(id.xy);
    if (all(to >= 0) && all(to < int2(AreaSize)) && Nearest.Load(int3(to, 0)) == asuint(n))
        Field[to] = float4(MotionOf(id.xy), n, 1.0);
}

#elif defined(EVO_FIELD_FILL)
#ifndef EVO_FIELD_LEAK
#define EVO_FIELD_LEAK 2 // n: what is behind, seen through a gap of up to n texels in a nearer surface, is closed (phase 2.1; 0: off)
#endif
RWTexture2D<float4> Field : register(u0);
bool Nearer(float a, float b) { return InvertedDepth > 0.5 ? a > b * 1.5 + 1e-6 : a - b > 0.02; }
float NearAt(int2 p) { return any(p < 0) || any(p >= int2(AreaSize)) ? 0.0 : asfloat(Nearest.Load(int3(p, 0))); }
bool Has(int2 p) { return all(p >= 0) && all(p < int2(AreaSize)) && Nearest.Load(int3(p, 0)) != 0; }
[numthreads(16, 16, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= (uint2) AreaSize))
        return;
    const int2 p = id.xy;
    const int2 sides[4] = { int2(1, 0), int2(0, 1), int2(1, 1), int2(1, -1) };
    if (Has(p))
    {
        const float own = NearAt(p);
        int2 from = p;
        // The background through a gap in what is in front of it: something clearly nearer on both sides
        [unroll] for (int s = 0; s < 4 && EVO_FIELD_LEAK > 0; s++)
            [unroll] for (int i = 1; i <= EVO_FIELD_LEAK; i++)
                [unroll] for (int j = 1; j <= EVO_FIELD_LEAK + 1 - i; j++)
                {
                    const float a = NearAt(p + sides[s] * i), b = NearAt(p - sides[s] * j);
                    if (all(from == p) && Nearer(a, own) && Nearer(b, own) && !Nearer(a, b) && !Nearer(b, a))
                        from = a < b ? p + sides[s] * i : p - sides[s] * j;
                }
        Field[p] = Carried.Load(int3(from, 0));
        return;
    }
    // A crack (a surface that grows leaves lines one texel wide): it has the surface on both sides
    [unroll] for (int s = 0; s < 4; s++)
        if (Has(p + sides[s]) && Has(p - sides[s]))
        {
            const float4 a = Carried.Load(int3(p + sides[s], 0)), b = Carried.Load(int3(p - sides[s], 0));
            Field[p] = a.z < b.z ? a : b;
            return;
        }
    // Uncovered: the farthest of what is found in eight directions, each looked along until something is there
    const int2 dirs[8] = { int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1), int2(1, 1), int2(-1, 1), int2(1, -1), int2(-1, -1) };
    float4 best = float4(0, 0, 1e9, 0);
    [loop] for (int d = 0; d < 8; d++)
        [loop] for (int r = 1; r <= 96; r += 1 + r / 8)
        {
            const int2 q = p + dirs[d] * r;
            if (Has(q))
            {
                const float4 f = Carried.Load(int3(q, 0));
                if (f.z < best.z)
                    best = f;
                break;
            }
        }
    if (best.z > 1e8) // nothing around: outside what the current frame shows
        best = float4(MotionOf(p), 1e-9, 0.0);
    best.w = 0.0;
    Field[p] = best;
}
#endif
