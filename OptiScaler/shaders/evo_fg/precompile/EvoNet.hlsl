// EVOLUTION-593 generator B: a small neural network, trained by us, that corrects the motion and chooses which real sample
// is seen at each point. Runs after generator A, on what A already works out (its motion field and its optical flow).
// One entry per NET_*; compiled by tools/compilar_red_evo.py with dxc (cs_6_2, 16 bit types).
cbuffer Net : register(b1)
{
    uint2 Size0; // the picture
    uint2 Size;  // the picture up to a multiple of 32
    float T;     // when the frame being made is: 0 the previous frame, 1 this one
    uint Slice;  // first slice written by a piece of a layer
    uint First;  // the first stage: no motion yet
    uint KeepHud; // there is no picture without the HUD: what A marked as HUD stays
    float Step;  // screen points of one point of this level
    uint HasWas; // both frames' depth: 0 there is none, 1 larger is nearer, 2 larger is farther
    float2 WasArea; // the part of it in use
    float2 MvArea, MvScale; // the game's motion: the part in use, and what makes points of it
    uint Sure;   // it is the game's own: 0 is still, not unknown, and what moves by itself says where to
    uint Only;   // 0 everywhere, 1 or 2: only where NET_NEED says so, in x or in y
};
SamplerState Lin : register(s0);
float NearIn(Texture2D<float> t, float2 uv) // how near what is there is, as EvoField.hlsl does it, metres too
{
    const float z = t.Load(int3(clamp(int2(uv * WasArea), 0, int2(WasArea) - 1), 0));
    return z >= 0 && z <= 1 ? (HasWas == 1 ? z : 1 - z) : min(0.1 / abs(z), 1);
}

// Where a point of the picture that stands still is in the other frame, and how near. row 0: to the previous one, 4: to this one
float3 Taken(Texture2D<float4> cam, int row, float2 at, float z, float most)
{
    const float2 middle = Size0 / 2.0; const float4 x = float4((at - middle) / middle.x, 1, z / most);
    const float w = dot(cam.Load(int3(row + 2, 0, 0)), x);
    return float3(float2(dot(cam.Load(int3(row, 0, 0)), x), dot(cam.Load(int3(row + 1, 0, 0)), x)) / w * middle.x + middle, dot(cam.Load(int3(row + 3, 0, 0)), x) / w * most);
}
#define NET_FAINT 1e-3 // of the nearest: as far as the sky
// The point of this frame that is at 'at' in the middle, by Newton: at the sides of a fast turn the picture stretches a lot
float2 Settled(Texture2D<float4> cam, float2 at, float z, float most)
{
    const float2 middle = Size0 / 2.0; const float4 ra = cam.Load(int3(0, 0, 0)), rb = cam.Load(int3(1, 0, 0)), rc = cam.Load(int3(2, 0, 0)); float2 c = at;
    [unroll] for (int i = 0; i < 4; i++)
    {
        const float4 x = float4((c - middle) / middle.x, 1, z / most); const float w = dot(rc, x); const float2 q = float2(dot(ra, x), dot(rb, x)) / w;
        const float2 e = lerp(q * middle.x + middle, c, T) - at;
        const float2 jx = (1 - T) * (ra.xy - q.x * rc.xy) / w + float2(T, 0), jy = (1 - T) * (rb.xy - q.y * rc.xy) / w + float2(0, T);
        const float d = jx.x * jy.y - jx.y * jy.x; c -= float2(e.x * jy.y - e.y * jx.y, e.y * jx.x - e.x * jy.x) / (abs(d) > 1e-4 ? d : 1e-4);
    }
    return c;
}
#ifndef NET_LAYER
#define NET_LAYER 0.98 // with the exact motion, what the previous frame shows is always kept underneath: a shirt right behind a lapel is not 15 % farther
#endif
#define NET_GLOW 0.7 // that bright: it may be fire
#ifndef NET_BETTER
#define NET_BETTER 0.65
#endif
#ifndef NET_PARTS
#define NET_PARTS 16 // of 64
#endif

#if defined(NET_CONV) // ---- a piece of a layer: 3x3, CI channels to CO, four to a slice; NET_ADD: plus what entered the pair; NET_RAW: as it is
Texture2DArray<float4> E : register(t0);
Texture2DArray<float4> R : register(t1);
Texture2D<float2> Need : register(t2);
RWTexture2DArray<float4> S : register(u0);
#define F4 float16_t4
struct Two { F4 a, b; }; // 16 bits each: half the memory to go through
cbuffer Weights : register(b0) { Two Pc[(9 * CI * CO / 4 + CO / 4 + 1) / 2]; };
#define P(from, k) ((k) & 1 ? Pc[(from) / 2 + (k) / 2].b : Pc[(from) / 2 + (k) / 2].a) // from: even
#define GI (CI / 4)
#define GO (CO / 4) // slices these weights make
#define GT (TO / 4) // and those of them each thread does; the rest are other groups, all in one go: the card does not queue them
// Each thread does BX x BY points: they share what is read of the picture and, above all, of the weights
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    const int2 at = id.xy * uint2(BX, BY); if (Only > 0 && Need.Load(int3(Only == 1 ? at / 2 : at, 0))[Only - 1] == 0) return;
    const uint first = id.z * GT; F4 r[GT][BX * BY]; uint o; int b;
    [unroll] for (o = 0; o < GT; o++) { const F4 w = P(9 * GI * GO * 4, first + o); [unroll] for (b = 0; b < BX * BY; b++) r[o][b] = w; }
    [loop] for (uint i = 0; i < GI; i++) // not unrolled: the weights are read by turns, all at once they choke the card
    {
        const uint from = i * 9 * GO * 4 + first * 4; F4 v[(BX + 2) * (BY + 2)];
        [unroll] for (b = 0; b < (BX + 2) * (BY + 2); b++) v[b] = (F4) E.Load(int4(at + int2(b % (BX + 2), b / (BX + 2)) - 1, i, 0));
        [unroll] for (int y = 0; y < 3; y++) [unroll] for (int x = 0; x < 3; x++) [unroll] for (o = 0; o < GT; o++)
        {
            const uint n = ((y * 3 + x) * GO + o) * 4; const F4 w0 = P(from, n), w1 = P(from, n + 1), w2 = P(from, n + 2), w3 = P(from, n + 3);
            [unroll] for (b = 0; b < BX * BY; b++) { const F4 q = v[(b / BX + y) * (BX + 2) + b % BX + x]; r[o][b] += q.x * w0 + q.y * w1 + q.z * w2 + q.w * w3; }
        }
    }
    [unroll] for (o = 0; o < GT; o++) [unroll] for (b = 0; b < BX * BY; b++)
    {
        const int3 p = int3(at + int2(b % BX, b / BX), Slice + first + o); F4 t = r[o][b];
#ifdef NET_ADD
        t += (F4) R.Load(int4(p, 0));
#endif
#ifndef NET_RAW
        t = max(t, (F4) 0);
#endif
        S[p] = t;
    }
}

#elif defined(NET_PREPARE) // ---- both frames and both motions at half size
Texture2D<float4> A : register(t0);
Texture2D<float4> C : register(t1);
Texture2D<float4> Field : register(t2);
Texture2D<float2> Flow : register(t3);
Texture2D<float> Was : register(t4); // the previous frame's depth
RWTexture2D<float4> OA : register(u0); // rgb, 1 carried / 0 uncovered
RWTexture2D<float4> OC : register(u1); // rgb, nearness
RWTexture2D<float4> OP : register(u2); // the game's motion and the flow's, in points
float3 Half(Texture2D<float4> t, uint2 p)
{
    float3 s = 0;
    for (uint k = 0; k < 4; k++) s += saturate(t.Load(int3(min(p * 2 + uint2(k & 1, k >> 1), Size0 - 1), 0)).rgb);
    return s / 4;
}
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= Size / 2)) return;
    const uint2 half0 = Size0 / 2, p = min(id.xy, half0 - 1);
    uint2 fs; Field.GetDimensions(fs.x, fs.y);
    float4 f = Field.Load(int3(p * fs / half0, 0));
    const float2 uv = (p + 0.5) / half0;
    // Where an arm uncovers the body, the body has not landed and what is far behind shows through. If there is something nearer at
    // both sides, and the previous frame had it here, it is that: only the previous frame shows it
#ifndef NET_LEAK
#define NET_LEAK 1
#endif
#ifndef NET_BEHIND
#define NET_BEHIND 1.4
#endif
    [branch] if (NET_LEAK && HasWas)
    {
        static const int2 d[4] = { int2(1, 0), int2(0, 1), int2(1, 1), int2(1, -1) }; static const int r[4] = { 3, 7, 12, 18 };
        float4 best = 0;
        [unroll] for (uint i = 0; i < 4; i++) // the four lines through the point
        {
            float4 one = 0, two = 0; // the first thing nearer at each side
            [unroll] for (uint j = 0; j < 4; j++)
            {
                const int2 o = d[i] * (i < 2 ? r[j] : r[j] * 3 / 4);
                const float4 u = Field.Load(int3(clamp(int2(p) + o, 0, int2(half0) - 1) * int2(fs) / int2(half0), 0)), v = Field.Load(int3(clamp(int2(p) - o, 0, int2(half0) - 1) * int2(fs) / int2(half0), 0));
                if (one.z == 0 && u.w > 0.5 && u.z > f.z * NET_BEHIND) one = u;
                if (two.z == 0 && v.w > 0.5 && v.z > f.z * NET_BEHIND) two = v;
            }
            if (one.z > 0 && two.z > 0) { const float4 q = one.z < two.z ? one : two; const float was = NearIn(Was, uv + T * q.xy); if (was > q.z / NET_BEHIND && was < q.z * NET_BEHIND && (best.z == 0 || q.z < best.z)) best = q; } // the farther one is what the other uncovers
        }
        if (best.z > 0) f = float4(best.xyz, 0);
    }
    float2 m = Flow.SampleLevel(Lin, uv, 0);
    m = Flow.SampleLevel(Lin, uv - (1 - T) * m, 0);
    m = Flow.SampleLevel(Lin, uv - (1 - T) * m, 0);
    OA[id.xy] = float4(Half(A, id.xy), f.w);
    OC[id.xy] = float4(Half(C, id.xy), log2(clamp(f.z, 1e-5, 1)) / 16 + 1);
    OP[id.xy] = float4(f.xy, m) * float4(Size0, Size0);
}

#elif defined(NET_POOL) // ---- the next level, half the size
Texture2D<float4> I0 : register(t0);
Texture2D<float4> I1 : register(t1);
Texture2D<float4> I2 : register(t2);
RWTexture2D<float4> O0 : register(u0);
RWTexture2D<float4> O1 : register(u1);
RWTexture2D<float4> O2 : register(u2);
float4 Mean(Texture2D<float4> t, int2 p) { p *= 2; return (t.Load(int3(p, 0)) + t.Load(int3(p + int2(1, 0), 0)) + t.Load(int3(p + int2(0, 1), 0)) + t.Load(int3(p + 1, 0))) / 4; }
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID) { O0[id.xy] = Mean(I0, id.xy); O1[id.xy] = Mean(I1, id.xy); O2[id.xy] = Mean(I2, id.xy); }

#elif defined(NET_INPUT) // ---- what a stage looks at; each channel is a slice and each 2x2 points a texel
Texture2D<float4> A : register(t0);
Texture2D<float4> C : register(t1);
Texture2D<float4> Mo : register(t2);
Texture2D<float4> Fl : register(t3);
Texture2D<float> Ms : register(t4);
Texture2D<float2> Need : register(t5);
RWTexture2DArray<float4> X : register(u0);
RWTexture2D<float4> F0 : register(u1); // the motion the stage starts from
float Off(float3 a, float3 b) { return dot(abs(a - b), 1.0 / 3); }
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    const int2 n = Size / (uint) Step;
    if (any(id.xy >= (uint2) n / 2)) return;
#if NET_INPUT == 1
    [branch] if (Only > 0 && Need.Load(int3(id.xy, 0)).y == 0) // not looked at: the motion of the stage before stands
    {
        [unroll] for (uint s = 0; s < 4; s++) { const int2 p = id.xy * 2 + uint2(s & 1, s >> 1); F0[p] = Fl.SampleLevel(Lin, (p + 0.5) / n, 0); }
        return;
    }
#endif
    float v[31][4];
    [loop] for (uint s = 0; s < 4; s++)
    {
        const int2 p = id.xy * 2 + uint2(s & 1, s >> 1);
        const float2 uv = (p + 0.5) / n;
        const float4 a = A.Load(int3(p, 0)), c = C.Load(int3(p, 0)), mo = Mo.Load(int3(p, 0));
        uint q = 0, k;
#define PUT1(V_) v[q++][s] = V_
#define PUT3(V_) { const float3 z_ = V_; PUT1(z_.x); PUT1(z_.y); PUT1(z_.z); }
#define PUT4(V_) { const float4 z_ = V_; PUT1(z_.x); PUT1(z_.y); PUT1(z_.z); PUT1(z_.w); }
        PUT3(a.rgb) PUT3(c.rgb)
#if NET_INPUT == 0
        float d1 = 0, d2 = 0, e1 = 0, e2 = 0; float3 w[4] = { (float3) 0, (float3) 0, (float3) 0, (float3) 0 };
        for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++)
        {
            const int2 b = p + int2(x, y);
            if (any(b < 0) || any(b >= n)) continue;
            const float2 g = (b + 0.5) / n; const float4 m = Mo.Load(int3(b, 0)) / float4(Size, Size);
            const float3 va = A.SampleLevel(Lin, g + T * m.xy, 0).rgb, vc = C.SampleLevel(Lin, g - (1 - T) * m.xy, 0).rgb;
            const float3 za = A.SampleLevel(Lin, g + T * m.zw, 0).rgb, zc = C.SampleLevel(Lin, g - (1 - T) * m.zw, 0).rgb;
            const float o1 = Off(va, vc), o2 = Off(za, zc); d1 += o1 / 9; d2 += o2 / 9;
            if (x == 0 && y == 0) { w[0] = va; w[1] = vc; w[2] = za; w[3] = zc; e1 = o1; e2 = o2; }
        }
        const float2 m = lerp(mo.xy, mo.zw, 1 / (1 + exp(1 - (d1 - d2) * 60)));
        const float4 fl = float4(T * m, -(1 - T) * m);
        PUT3(w[0]) PUT3(w[1]) PUT3(w[2]) PUT3(w[3])
        PUT1(e1); PUT1(e2); PUT1(a.w); PUT1(c.w);
        PUT4(clamp(fl, -256, 256) / 64) PUT1(0);
        const float2 far = clamp(mo.xy - mo.zw, -128, 128) / 32; PUT1(far.x); PUT1(far.y); PUT1(0); PUT1(0);
#else
        const float4 fl = Fl.SampleLevel(Lin, uv, 0); const float ms = Ms.SampleLevel(Lin, uv, 0);
        PUT3(A.SampleLevel(Lin, uv + fl.xy / Size, 0).rgb) PUT3(C.SampleLevel(Lin, uv + fl.zw / Size, 0).rgb)
        PUT1(a.w); PUT1(c.w); PUT1(ms); PUT4(clamp(fl, -256, 256) / 64)
        PUT4(clamp(T * mo - fl.xyxy, -64, 64) / 16) PUT1(0);
#endif
        F0[p] = fl;
    }
#if NET_INPUT == 0
    [unroll] for (uint q = 0; q < 31; q++)
#else
    [unroll] for (uint q = 0; q < 24; q++)
#endif
        X[uint3(id.xy, q)] = float4(v[q][0], v[q][1], v[q][2], v[q][3]);
}

#elif defined(NET_UPDATE) // ---- the motion and the choice, corrected by the stage
Texture2D<float4> F0 : register(t0);
Texture2DArray<float4> O : register(t1);
Texture2D<float> Ms : register(t2);
Texture2D<float2> Need : register(t3);
RWTexture2D<float4> Fl : register(u0);
RWTexture2D<float> OM : register(u1);
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    const uint2 n = Size / (uint) Step;
    if (any(id.xy >= n)) return;
    const uint s = (id.y & 1) * 2 + (id.x & 1);
    float o[5];
    [unroll] for (uint k = 0; k < 5; k++) o[k] = O.Load(int4(id.xy / 2, k, 0))[s];
    if (Only > 0 && Need.Load(int3(id.xy / 2, 0)).y == 0) [unroll] for (uint j = 0; j < 5; j++) o[j] = 0;
    Fl[id.xy] = F0[id.xy] + float4(o[0], o[1], o[2], o[3]) * Step;
    OM[id.xy] = (First ? 0 : Ms.SampleLevel(Lin, (id.xy + 0.5) / n, 0)) + o[4];
}

#elif defined(NET_SAMPLES) // ---- what the choice looks at, at half size
Texture2D<float4> A : register(t0);
Texture2D<float4> C : register(t1);
Texture2D<float4> Mo : register(t2);
Texture2D<float4> Fl : register(t3);
Texture2D<float> Ms : register(t4);
Texture2D<float2> Need : register(t5);
RWTexture2DArray<float4> X : register(u0);
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    const uint2 n = Size / 2;
    if (any(id.xy >= n / 2) || (Only > 0 && Need.Load(int3(id.xy / 2, 0)).x == 0)) return;
    float v[14][4];
    [unroll] for (uint s = 0; s < 4; s++)
    {
        const uint2 p = id.xy * 2 + uint2(s & 1, s >> 1);
        const float2 uv = (p + 0.5) / n;
        const float4 mo = Mo.Load(int3(p, 0)), fl = Fl.SampleLevel(Lin, uv, 0);
        const float4 q[3] = { float4(T * mo.xy, -(1 - T) * mo.xy), float4(T * mo.zw, -(1 - T) * mo.zw), fl };
        [unroll] for (uint k = 0; k < 3; k++)
        {
            const float3 a = A.SampleLevel(Lin, uv + q[k].xy / Size, 0).rgb, c = C.SampleLevel(Lin, uv + q[k].zw / Size, 0).rgb;
            v[k * 2][s] = dot(a, float3(.299, .587, .114)); v[k * 2 + 1][s] = dot(c, float3(.299, .587, .114)); v[6 + k][s] = dot(abs(a - c), 1.0 / 3);
        }
        const float2 d = clamp((T * mo.xy - fl.xy) / 16, -2, 2);
        v[9][s] = Ms.SampleLevel(Lin, uv, 0); v[10][s] = d.x; v[11][s] = d.y; v[12][s] = A.Load(int3(p, 0)).w; v[13][s] = C.Load(int3(p, 0)).w;
    }
    [unroll] for (uint c = 0; c < 14; c++) X[uint3(id.xy, c)] = float4(v[c][0], v[c][1], v[c][2], v[c][3]);
}

#elif defined(NET_UNPACK) // ---- the six votes, as two pictures at half size
Texture2DArray<float4> O : register(t0);
Texture2D<float2> Need : register(t1);
RWTexture2D<float4> W0 : register(u0);
RWTexture2D<float2> W1 : register(u1);
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (Only > 0 && Need.Load(int3(id.xy / 4, 0)).x == 0) return;
    const uint s = (id.y & 1) * 2 + (id.x & 1); float o[6];
    [unroll] for (uint k = 0; k < 6; k++) o[k] = O.Load(int4(id.xy / 2, k, 0))[s];
    W0[id.xy] = float4(o[0], o[1], o[2], o[3]); W1[id.xy] = float2(o[4], o[5]);
}

#elif defined(NET_EDGES) // ---- in each 4x4 block, how many strokes stay the same at the same place and how many change
Texture2D<float4> A : register(t0);
Texture2D<float4> C : register(t1);
RWTexture2D<float2> O : register(u0);
float3 L(Texture2D<float4> t, int2 p) { return t.Load(int3(min(p, int2(Size0) - 1), 0)).rgb; }
float Most(float3 v) { v = abs(v); return max(v.r, max(v.g, v.b)); }
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    float2 n = 0;
    [unroll] for (uint k = 0; k < 8; k++) // half of the points, like a chessboard
    {
        const int2 p = id.xy * 4 + int2((k & 3) , (k >> 2) * 2 + ((k & 1)));
        const float3 a = L(A, p), c = L(C, p), ax = L(A, p + int2(2, 0)) - a, cx = L(C, p + int2(2, 0)) - c, ay = L(A, p + int2(0, 2)) - a, cy = L(C, p + int2(0, 2)) - c;
        const float edge = max(Most(cx), Most(cy)), was = max(Most(ax), Most(ay)), change = max(Most(ax - cx), Most(ay - cy));
        if (edge > 0.12 && change < 0.25 * edge && Most(a - c) < 0.06) n.x += 1;
        else if (max(edge, was) > 0.12 && change > 0.5 * max(edge, was)) n.y += 1;
    }
    O[id.xy] = n / 8;
}

#elif defined(NET_STILL) // ---- the blocks among strokes that stay
Texture2D<float2> E : register(t0);
RWTexture2D<float> O : register(u0);
#ifndef NET_MANY
#define NET_MANY 0.4
#endif
#ifndef NET_AGAINST
#define NET_AGAINST 0.3
#endif
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    float2 n = 0;
    [unroll] for (int y = -2; y <= 2; y++) [unroll] for (int x = -2; x <= 2; x++) n += E.Load(int3(int2(id.xy) + int2(x, y), 0));
    O[id.xy] = n.x > NET_MANY && n.x > NET_AGAINST * n.y ? 1 : 0;
}

#elif defined(NET_STROKES) // ---- thin things (poles, lamps, wires): how much lighter (+) or darker (-) than both sides
Texture2D<float4> A : register(t0);
Texture2D<float4> C : register(t1);
RWTexture2D<float4> OA : register(u0); // rgb, stroke
RWTexture2D<float4> OC : register(u1);
RWTexture2D<float2> Count : register(u2); // of each block of 8, how many of 16 points are strokes
groupshared uint gOne, gTwo;
float L(Texture2D<float4> t, int2 p) { return dot(t.Load(int3(clamp(p, 0, int2(Size / 2) - 1), 0)).rgb, float3(.299, .587, .114)); }
float Stroke(Texture2D<float4> t, int2 p)
{
    static const int2 d[4] = { int2(0, 3), int2(3, 0), int2(0, 6), int2(6, 0) };
    const float l = L(t, p); float r = 0;
    [unroll] for (uint k = 0; k < 4; k++)
    {
        const float a = L(t, p + d[k]), b = L(t, p - d[k]), c = max(l - max(a, b), 0) - max(min(a, b) - l, 0);
        if (abs(c) > abs(r)) r = c;
    }
    return r;
}
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint3 own : SV_GroupThreadID)
{
    if (all(own == 0)) { gOne = 0; gTwo = 0; }
    GroupMemoryBarrierWithGroupSync();
    const float a = Stroke(A, id.xy), c = Stroke(C, id.xy);
    OA[id.xy] = float4(A.Load(int3(id.xy, 0)).rgb, a);
    OC[id.xy] = float4(C.Load(int3(id.xy, 0)).rgb, c);
    if ((own.y & 1) == 0 && (own.x & 1) == (own.y / 2 & 1)) { if (abs(a) > 0.03) InterlockedAdd(gOne, 1); if (abs(c) > 0.03) InterlockedAdd(gTwo, 1); }
    GroupMemoryBarrierWithGroupSync();
    if (all(own == 0)) Count[group.xy] = float2(gOne, gTwo) / 16;
}

#elif defined(NET_BUSY) // ---- how much of what is around (80 points) are strokes, in each frame
Texture2D<float2> Count : register(t0); // NET_STROKES
RWTexture2D<float2> O : register(u0);
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    float2 n = 0;
    [unroll] for (int y = -2; y <= 2; y++) [unroll] for (int x = -2; x <= 2; x++) n += Count.Load(int3(clamp(int2(id.xy) + int2(x, y), 0, int2(Size / 16) - 1), 0));
    O[id.xy] = n / 25;
}

#elif defined(NET_SEARCH) || defined(NET_SETTLE) // ---- a thin thing on something smooth takes the motion of its piece that matches best; one answer for each 4x4 points
Texture2D<float4> A : register(t0); // NET_STROKES
Texture2D<float4> C : register(t1);
Texture2D<float2> Busy : register(t2);
Texture2D<float4> Mo : register(t3);
Texture2D<float4> Fl : register(t4);
Texture2D<float4> Before : register(t5);
Texture2D<float4> Ca : register(t6); // NET_PREPARE: w carried
Texture2D<float4> Cc : register(t7); // w nearness
Texture2D<float2> Need : register(t8);
Texture2D<float> Cross : register(t9); // NET_NEED 3
RWTexture2D<float4> O : register(u0); // the motion, how badly the network's matched, 1 + how near it is: looked at. The last one: the motion, 0, how much it counts
static const float kDense = 0.5;
#ifndef NET_FITS
#define NET_FITS 0.006
#endif
float2 Uv(float2 p) { return p * 2 / Size; } // p in points of half the picture
float2 Around(float2 p, float2 m) { return float2(Busy.SampleLevel(Lin, Uv(p + T * m / 2), 0).x, Busy.SampleLevel(Lin, Uv(p - (1 - T) * m / 2), 0).y); }
static float gPeak = 0; // the strongest stroke seen so far
float2 Match(float2 p, float2 m) // how much both frames differ with that motion, and how much of a stroke both have
{
    const float2 a = p + T * m / 2, c = p - (1 - T) * m / 2; float2 r = 0;
#ifndef NET_READS
#define NET_READS 25
#endif
#if NET_READS == 13 // like a chessboard
    [unroll] for (int k = 0; k < 13; k++)
    {
        const int x = (k * 2 % 5) * 2 - 4, y = (k * 2 / 5) * 2 - 4;
#else
    [loop] for (int y = -4; y <= 4; y += 2) [unroll] for (int x = -4; x <= 4; x += 2)
    {
#endif
        const float4 u = A.SampleLevel(Lin, Uv(a + float2(x, y)), 0), v = C.SampleLevel(Lin, Uv(c + float2(x, y)), 0); const float3 e = abs(u.rgb - v.rgb);
        r += float2((e.r + e.g + e.b) / 3, u.a * v.a > 0 ? min(abs(u.a), abs(v.a)) : 0); gPeak = max(gPeak, max(abs(u.a), abs(v.a)));
    }
    return r / NET_READS;
}
// In a fast turn what is behind the head is seen in both frames, at the sides, and matches as well as the head does: what the
// game says is here, when it matches, only gives way to something as near or nearer
#ifndef NET_NEARER
#define NET_NEARER 0.01 // 11 % of the distance
#endif
#ifndef NET_OWN
#define NET_OWN 0.03
#endif
float Near(int2 p) { return Cc.Load(int3(p * 2, 0)).w; }
bool Held(float2 p, int2 b, float2 g)
{
    if (Ca.Load(int3(b * 2, 0)).w < 0.5) return false;
    float r = 0;
    [unroll] for (int k = 0; k < 5; k++)
    {
        const float2 o = float2(k == 1 ? 1 : k == 2 ? -1 : 0, k == 3 ? 1 : k == 4 ? -1 : 0); const float3 e = abs(A.SampleLevel(Lin, Uv(p + o + T * g / 2), 0).rgb - C.SampleLevel(Lin, Uv(p + o - (1 - T) * g / 2), 0).rgb);
        r += (e.r + e.g + e.b) / 15;
    }
    return r < NET_OWN;
}
float2 Net(float2 p) { const float4 f = Fl.SampleLevel(Lin, Uv(p), 0); return f.xy - f.zw; }
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    const float2 at = id.xy * 2 + 1; const int2 last = int2(Size / 4) - 1; const float2 net = Net(at); // at: in points of half the picture
#if defined(NET_SEARCH) && NET_SEARCH == 0
    if (Only > 0 && Cross.Load(int3(id.xy / 2, 0)) == 0) { O[id.xy] = float4(net, 0, 0); return; }
    const float4 mo = Mo.Load(int3(id.xy * 2, 0)); const float2 b0 = Around(at, net), b1 = Around(at, mo.xy), b2 = Around(at, mo.zw);
    const float some = max(max(b0.x + b0.y, b1.x + b1.y), b2.x + b2.y), least = min(max(b0.x, b0.y), min(max(b1.x, b1.y), max(b2.x, b2.y)));
    if (some <= 0 || least >= kDense) { O[id.xy] = float4(net, 0, 0); return; } // nothing thin here, or all of it is texture
    const float2 n = Match(at, net); float2 best = net; bool fits = false;
    if (n.x < 0.006 && n.y > 0.01) { O[id.xy] = float4(net, 0, 0); return; } // the network has it right
    float cost = n.x - n.y - 0.003;
    const float here = Near(id.xy); float near = here; const bool held = Held(at, id.xy, mo.xy);
    // first the game's motion and the flow's here; those of around only where none of them makes both frames match
    [unroll] for (uint o = 0; o < 2; o++)
    {
        const float2 q = o == 0 ? mo.xy : mo.zw;
        [branch] if (any(abs(q - best) > 0.25) && any(abs(q - net) > 0.25) && !(held && any(abs(q - mo.xy) > 2))) { const float2 e = Match(at, q); if (e.x - e.y < cost) { cost = e.x - e.y; best = q; fits = e.x < NET_FITS && e.y > 0.01; } }
    }
    // smooth in all of them: the next pass brings here the strokes found around
#ifndef NET_PEAK
#define NET_PEAK 0.03
#endif
    [branch] if (!fits && gPeak > NET_PEAK)
    [loop] for (uint k = 0; k < 24; k++)
    {
        static const int2 d[8] = { int2(0, 4), int2(0, -4), int2(4, 0), int2(-4, 0), int2(0, 12), int2(0, -12), int2(12, 0), int2(-12, 0) };
        const int2 p = clamp(int2(id.xy) + d[k % 8], 0, last); const float4 m = Mo.Load(int3(p * 2, 0));
        const float2 q = k < 8 ? Net(p * 2 + 1) : k < 16 ? m.xy : m.zw; const float2 own = k < 8 ? net : k < 16 ? mo.xy : mo.zw;
        [branch] if (any(abs(q - best) > 0.25) && any(abs(q - net) > 0.25) && any(abs(q - own) > 0.25) && !(held && (Near(p) < here - NET_NEARER || any(abs(q - m.xy) > 2)))) { const float2 e = Match(at, q); if (e.x - e.y < cost) { cost = e.x - e.y; best = q; near = Near(p); } }
    }
    O[id.xy] = float4(best, n.x, 1 + near);
#else
    const float4 b = Before.Load(int3(id.xy, 0));
    if (b.w <= 0 || (Only > 0 && Need.Load(int3(id.xy / 2, 0)).x == 0)) { O[id.xy] = float4(b.xy, 0, 0); return; }
    float2 best = b.xy, e = Match(at, best); const bool held = Held(at, id.xy, Mo.Load(int3(id.xy * 2, 0)).xy);
#if defined(NET_SEARCH)
    float cost = e.x - e.y - (all(abs(best - net) < 0.01) ? 0.003 : 0), near = b.w;
    [branch] if (e.x >= NET_FITS || e.y <= 0.01)
    [loop] for (uint k = 0; k < 8; k++)
    {
        static const int2 d[8] = { int2(0, 4), int2(0, -4), int2(4, 0), int2(-4, 0), int2(0, 12), int2(0, -12), int2(12, 0), int2(-12, 0) };
        const float4 u = Before.Load(int3(clamp(int2(id.xy) + d[k], 0, last), 0)); const float2 q = u.xy;
        [branch] if (any(abs(q - best) > 0.25) && any(abs(q - b.xy) > 0.25) && !(held && u.w < 1 + Near(id.xy) - NET_NEARER)) { e = Match(at, q); if (e.x - e.y < cost) { cost = e.x - e.y; best = q; near = u.w; } }
    }
    O[id.xy] = float4(best, b.z, near);
#else
    // what most of those around do, unless it matches clearly worse: no loose points
    #ifndef NET_ROUND
#define NET_ROUND 5
#endif
#define NN (NET_ROUND * NET_ROUND)
    float2 v[NN]; uint i, j; bool same = true;
    [unroll] for (i = 0; i < NN; i++) { v[i] = Before.Load(int3(clamp(int2(id.xy) + (int2(i % NET_ROUND, i / NET_ROUND) - NET_ROUND / 2) * NET_SETTLE, 0, last), 0)).xy; same = same && all(abs(v[i] - best) < 0.25); }
    [branch] if (!same && !held)
    {
        float2 q = best;
        [loop] for (i = 0; i < NN; i++)
        {
            uint2 less = 0, equal = 0;
            [unroll] for (j = 0; j < NN; j++) { less += uint2(v[j] < v[i]); equal += uint2(v[j] == v[i]); }
            const bool2 mid = and(less <= NN / 2, less + equal > NN / 2); q = select(mid, v[i], q);
        }
        const float2 m = Match(at, q); if (m.x - m.y - 0.02 < e.x - e.y) { best = q; e = m; }
    }
    // it counts where there is a stroke in both, and where the network left a copy of one and with this motion both match
    float much = max(saturate((e.y - 0.01) / 0.01), saturate((b.z - e.x - 0.01) / 0.01) * saturate((0.02 - e.x) / 0.01)); const float2 u = Around(at, best);
    much *= length(best - net) > 1 ? saturate((kDense - max(u.x, u.y)) / (0.4 * kDense)) : 0;
    O[id.xy] = float4(best, 0, much);
#endif
#endif
}

#elif defined(NET_CAMERA) // ---- how the camera moved: a 4x4 matrix takes what stands still from this frame to the previous one
// Some games leave holes in their motion (0: not known) right where something was hidden, that is, around the character. What
// stands still moves only with the camera, and its matrix comes out of the good points: 24x24 of them, the others count less each time
#ifndef NET_SIDE
#define NET_SIDE 3
#endif
#ifndef NET_SHIFTS
#define NET_SHIFTS 6
#define NET_FITS 11
#define NET_DEPTHS 4
#endif
#define NET_OWNS (NET_SIDE * NET_SIDE)
Texture2D<float2> Motion : register(t0);
Texture2D<float> Was : register(t1);
Texture2D<float> Now : register(t2);
RWTexture2D<float4> O : register(u0); // rows of the matrix, rows of its inverse, 8: x how near the nearest is, y 1: it can be trusted
groupshared float gAll[64 * 51]; groupshared float gSum[51]; groupshared float gK[16]; groupshared float gMost, gSeen;
#define PUTS(k, v) gAll[lane * 51 + (k)] = v
// gSum -> gK, by Cholesky. All unrolled: with an index they would go to the card's memory, ten times slower
#define SOLVE(name, N, camera) void name() { \
    float a[N][N], b[N]; int i, j, k, s = 0; [unroll] for (i = 0; i < N; i++) [unroll] for (j = 0; j < N; j++) a[i][j] = 0; \
    [unroll] for (i = 0; i < 4; i++) [unroll] for (j = i; j < 4; j++) { a[i][j] = a[j][i] = gSum[s]; if (camera) a[(4 + i) % N][(4 + j) % N] = a[(4 + j) % N][(4 + i) % N] = gSum[s]; s++; } \
    if (camera) { [unroll] for (i = 0; i < 4; i++) [unroll] for (j = 0; j < 3; j++) { a[i][(8 + j) % N] = a[(8 + j) % N][i] = gSum[10 + i * 3 + j]; a[(4 + i) % N][(8 + j) % N] = a[(8 + j) % N][(4 + i) % N] = gSum[22 + i * 3 + j]; } \
        s = 34; [unroll] for (i = 0; i < 3; i++) [unroll] for (j = i; j < 3; j++) { a[(8 + i) % N][(8 + j) % N] = a[(8 + j) % N][(8 + i) % N] = gSum[s]; s++; } } \
    const float some = 1e-6 * gSum[7] + 1e-9; /* 7: how much they count */ [unroll] for (i = 0; i < N; i++) { b[i] = gSum[40 + i]; a[i][i] += some; } \
    [unroll] for (j = 0; j < N; j++) { float d = a[j][j]; [unroll] for (k = 0; k < j; k++) d -= a[j][k] * a[j][k]; d = sqrt(max(d, 1e-12)); a[j][j] = d; \
        [unroll] for (i = j + 1; i < N; i++) { float v = a[i][j]; [unroll] for (k = 0; k < j; k++) v -= a[i][k] * a[j][k]; a[i][j] = v / d; } } \
    [unroll] for (i = 0; i < N; i++) { [unroll] for (k = 0; k < i; k++) b[i] -= a[i][k] * b[k]; b[i] /= a[i][i]; } \
    [unroll] for (i = N - 1; i >= 0; i--) { [unroll] for (k = i + 1; k < N; k++) b[i] -= a[k][i] * b[k]; b[i] /= a[i][i]; } \
    if (!camera) { [unroll] for (i = 0; i < 4; i++) gK[12 + i] += b[i]; } \
    else { [unroll] for (i = 0; i < 8; i++) gK[i] += b[i % N]; gK[8] += b[8 % N]; gK[9] += b[9 % N]; gK[11] += b[10 % N]; } }
SOLVE(Solve, 11, true)
SOLVE(Near4, 4, false)
[numthreads(64, 1, 1)] void CSMain(uint lane : SV_GroupIndex)
{
    float4 X[NET_OWNS]; float2 U[NET_OWNS]; bool good[NET_OWNS]; float most = 0, seen = 0; uint i, j, k;
    uint2 mt; Motion.GetDimensions(mt.x, mt.y);
    [loop] for (i = 0; i < NET_OWNS; i++)
    {
        const float2 uv = (float2(lane % 8, lane / 8) * NET_SIDE + float2(i % NET_SIDE, i / NET_SIDE) + 0.5) / (8 * NET_SIDE);
        const int2 p = min(int2(uv * MvArea), int2(mt) - 1); const float2 m = Motion.Load(int3(p, 0)) * MvScale / MvArea, at = (p + 0.5) / MvArea;
        const float2 half_ = float2(1, float(Size0.y) / Size0.x); // -1 to 1 across; the same scale down
        X[i] = float4((at * 2 - 1) * half_, 1, NearIn(Now, at)); U[i] = ((at + m) * 2 - 1) * half_;
        good[i] = any(m != 0) && all(abs(m) < 1); if (good[i]) { most = max(most, X[i].w); seen++; }
    }
    gAll[lane] = most; gAll[64 + lane] = seen;
    GroupMemoryBarrierWithGroupSync();
    if (lane == 0)
    {
        gMost = 1e-7; gSeen = 0; [loop] for (i = 0; i < 64; i++) { gMost = max(gMost, gAll[i]); gSeen += gAll[64 + i]; }
        [loop] for (i = 0; i < 16; i++) gK[i] = i % 5 == 0;
    }
    GroupMemoryBarrierWithGroupSync();
    [loop] for (i = 0; i < NET_OWNS; i++) X[i].w /= gMost;
    const float px = Size0.x / 2.0;
    [loop] for (uint turn = 0; turn < NET_SHIFTS + NET_FITS + NET_DEPTHS; turn++) // what most move; the matrix; how near they were
    {
        float s[51]; [unroll] for (i = 0; i < 51; i++) s[i] = 0;
        const float4 a = float4(gK[0], gK[1], gK[2], gK[3]), b = float4(gK[4], gK[5], gK[6], gK[7]), c = float4(gK[8], gK[9], gK[10], gK[11]), d = float4(gK[12], gK[13], gK[14], gK[15]);
        [loop] for (i = 0; i < NET_OWNS; i++) if (good[i])
        {
            const float w = dot(c, X[i]); const float2 q = float2(dot(a, X[i]), dot(b, X[i])) / w; const float far = length(q - U[i]) * px;
            if (turn < NET_SHIFTS)
            {
                const float t = max(400 >> turn, 40), g = 1 / (1 + far * far / (t * t)); s[0] += g; s[1] += g * (U[i].x - X[i].x); s[2] += g * (U[i].y - X[i].y);
            }
            else if (turn < NET_SHIFTS + NET_FITS)
            {
                const float t = max(60.0 / (1u << (turn - NET_SHIFTS)), 1); float g = 1 / (1 + far * far / (t * t)); g *= g; if (turn == NET_SHIFTS) g = sqrt(g);
                const float2 e = U[i] * w - float2(dot(a, X[i]), dot(b, X[i])); const float3 z = float3(X[i].x, X[i].y, X[i].w); uint n = 0;
                [unroll] for (j = 0; j < 4; j++) [unroll] for (k = j; k < 4; k++) s[n++] += g * X[i][j] * X[i][k];
                [unroll] for (j = 0; j < 4; j++) [unroll] for (k = 0; k < 3; k++) { s[10 + j * 3 + k] -= g * U[i].x * X[i][j] * z[k]; s[22 + j * 3 + k] -= g * U[i].y * X[i][j] * z[k]; }
                n = 34; [unroll] for (j = 0; j < 3; j++) [unroll] for (k = j; k < 3; k++) s[n++] += g * dot(U[i], U[i]) * z[j] * z[k];
                [unroll] for (j = 0; j < 4; j++) { s[40 + j] += g * e.x * X[i][j]; s[44 + j] += g * e.y * X[i][j]; }
                [unroll] for (j = 0; j < 3; j++) s[48 + j] -= g * dot(e, U[i]) * z[j];
            }
            else if (far < 1)
            {
                const float y = NearIn(Was, (q / float2(1, float(Size0.y) / Size0.x) + 1) / 2) / gMost * w, e = y - dot(d, X[i]);
                const float rel = e / max(y, 1e-6) / (turn < NET_SHIFTS + NET_FITS + 1 ? 0.2 : 0.03); float g = 1 / (1 + rel * rel); g *= g / ((y + 1e-4) * (y + 1e-4)); uint n = 0;
                [unroll] for (j = 0; j < 4; j++) [unroll] for (k = j; k < 4; k++) s[n++] += g * X[i][j] * X[i][k];
                [unroll] for (j = 0; j < 4; j++) s[40 + j] += g * e * X[i][j];
            }
        }
        [unroll] for (i = 0; i < 51; i++) PUTS(i, s[i]);
        GroupMemoryBarrierWithGroupSync();
        if (lane < 51) { float t = 0; [loop] for (i = 0; i < 64; i++) t += gAll[i * 51 + lane]; gSum[lane] = t; }
        GroupMemoryBarrierWithGroupSync();
        if (lane == 0)
        {
            if (turn < NET_SHIFTS) { gK[2] = gSum[1] / max(gSum[0], 1e-6); gK[6] = gSum[2] / max(gSum[0], 1e-6); }
            else if (turn < NET_SHIFTS + NET_FITS) Solve(); else Near4();
        }
        GroupMemoryBarrierWithGroupSync();
    }
    // how many fit, and in how many parts of the picture
    const float4x4 M = float4x4(gK[0], gK[1], gK[2], gK[3], gK[4], gK[5], gK[6], gK[7], gK[8], gK[9], gK[10], gK[11], gK[12], gK[13], gK[14], gK[15]);
    float fit = 0; [loop] for (i = 0; i < NET_OWNS; i++) if (good[i]) { const float4 q = mul(M, X[i]); if (length(q.xy / q.z - U[i]) * px < 1) fit++; }
    gAll[lane] = fit;
    GroupMemoryBarrierWithGroupSync();
    if (lane != 0) return;
    float all_ = 0, parts = 0; [loop] for (i = 0; i < 64; i++) { all_ += gAll[i]; parts += gAll[i] * 12 >= NET_OWNS; }
    // the inverse, by Gauss-Jordan: it is close to the identity
    float4 l[4] = { M[0], M[1], M[2], M[3] }, r[4] = { float4(1, 0, 0, 0), float4(0, 1, 0, 0), float4(0, 0, 1, 0), float4(0, 0, 0, 1) };
    [loop] for (i = 0; i < 4; i++)
    {
        const float v = l[i][i]; l[i] /= v; r[i] /= v;
        [loop] for (j = 0; j < 4; j++) if (j != i) { const float f = l[j][i]; l[j] -= f * l[i]; r[j] -= f * r[i]; }
    }
    [loop] for (i = 0; i < 4; i++) { O[uint2(i, 0)] = M[i]; O[uint2(4 + i, 0)] = r[i]; }
    bool fine = HasWas && gSeen > 5.5 * NET_OWNS && all_ > 0.6 * gSeen && all_ > 5 * NET_OWNS && parts >= NET_PARTS;
    [loop] for (i = 0; i < 4; i++) fine = fine && !any(isnan(M[i])) && !any(isinf(M[i])) && !any(isnan(r[i])) && !any(isinf(r[i]));
    O[uint2(8, 0)] = float4(gMost, fine, all_, parts);
}

#elif defined(NET_CLEAR)
RWTexture2D<uint> G : register(u0);
[numthreads(16, 16, 1)] void CSMain(uint3 id : SV_DispatchThreadID) { G[id.xy] = 0; }

#elif defined(NET_CARRY) // ---- every point of both frames to where it is in the middle, the nearest on top: how near, and 1 stands still, 2 only the previous frame has it, 3 it moves
Texture2D<float4> Cam : register(t0);
Texture2D<float2> Motion : register(t1);
Texture2D<float> Was : register(t2);
Texture2D<float> Now : register(t3);
#ifdef NET_FROM
Texture2D<uint> Carried : register(t4);
RWTexture2D<uint> From : register(u0);
#else
RWTexture2D<uint> G : register(u0);
// where the picture stretches, the points in between too
#define SPREAD(row, t_, z_, zo, what) { const float2 to = g + (t_) * (Taken(Cam, row, g, z_, info.x).xy - g); Land(to, zo, what); \
    [branch] if (Sure && max(abs(uv.x - 0.5), abs(to.x / Size0.x - 0.5)) > 0.2) { const float2 sx = (g + float2(1, 0) + (t_) * (Taken(Cam, row, g + float2(1, 0), z_, info.x).xy - g - float2(1, 0))) - to, \
        sy = (g + float2(0, 1) + (t_) * (Taken(Cam, row, g + float2(0, 1), z_, info.x).xy - g - float2(0, 1))) - to; \
        if (abs(sx.x) + abs(sx.y) > 1.1 || abs(sy.x) + abs(sy.y) > 1.1) { Land(to + sx * 0.5, zo, what); Land(to + sy * 0.5, zo, what); Land(to + (sx + sy) * 0.5, zo, what); } } }
void Land(float2 to, float z, uint what) { if (z > 0 && all(to >= 0) && all(to < Size0)) InterlockedMax(G[uint2(to)], (asuint(z) & ~3u) | what); }
#endif
[numthreads(16, 16, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    const float4 info = Cam.Load(int3(8, 0, 0));
    if (any(id.xy >= Size0) || info.y < 0.5) return;
    const float2 g = id.xy + 0.5, uv = g / Size0; uint2 mt; Motion.GetDimensions(mt.x, mt.y);
    const float z = max(NearIn(Now, uv), 1e-7); const float2 m = Motion.Load(int3(min(int2(uv * MvArea), int2(mt) - 1), 0)) * MvScale / MvArea * Size0;
    const float3 q = Taken(Cam, 0, g, z, info.x); const bool known = Sure || any(m != 0), moves = known && length(q.xy - g - m) > (Sure ? 1.5 + 0.02 * length(m) : 1.5);
#ifdef NET_FROM
    const float2 to = g + (1 - T) * m; // which point it is, for what moves by itself
    if (moves && all(to >= 0) && all(to < Size0) && Carried[uint2(to)] == ((asuint(z) & ~3u) | 3)) From[uint2(to)] = id.x | id.y << 16;
#else
    if (moves) Land(g + (1 - T) * m, z, 3);
    // not known, and the previous frame shows what is behind: it was not there, so it does not stand still
    else if (known || any(q.xy < 0) || any(q.xy > Size0) || NearIn(Was, q.xy / Size0) >= q.z / 1.15 - info.x * NET_FAINT)
    {
        if (known && !Sure) Land(g + (1 - T) * m, z, 1); else SPREAD(0, 1 - T, z, z, 1)
    }
    const float was = max(NearIn(Was, uv), 1e-7); const float3 r = Taken(Cam, 4, g, was, info.x);
    if (any(r.xy < 0) || any(r.xy > Size0) || NearIn(Now, r.xy / Size0) > r.z * (Sure ? NET_LAYER : 1.15) + info.x * NET_FAINT * (Sure ? 0.05 : 1.0)) SPREAD(4, T, was, max(r.z / 1.1, 1e-7), 2)
#endif
}

#elif defined(NET_FIRE) // ---- fire: the game gives it the motion of what is behind, and it goes with the torch
// 0: blocks of 8 that shine, are not where their motion says and are where that of something near says: that motion (xy), how
// near that is (z). 1: nothing marked. 2: the marks, larger, at the middle and in both frames
#if NET_FIRE == 0
Texture2D<float4> Ca : register(t0); // an eighth
Texture2D<float4> Cc : register(t1);
Texture2D<float> Now : register(t2);
Texture2D<float2> Motion : register(t3);
Texture2D<float> Was : register(t4);
Texture2D<float4> Half : register(t5); // this frame at half size
Texture2D<float4> HalfA : register(t6); // and the previous one
RWTexture2D<float4> O : register(u0);
float2 Moves(float2 g) { uint2 mt; Motion.GetDimensions(mt.x, mt.y); return Motion.Load(int3(clamp(int2(g / Size0 * MvArea), 0, int2(mt) - 1), 0)) * MvScale / MvArea * Size0; }
float Bright(float3 c) { return smoothstep(NET_GLOW * 0.5, NET_GLOW, max(c.r, max(c.g, c.b))); }
float Off(float2 g, float2 m, bool own) // own: only where the surface is seen in both, by its depth
{
    float n = 0;
    [unroll] for (int y = -2; y <= 2; y++) [unroll] for (int x = -2; x <= 2; x++)
    {
        const float2 p = g + float2(x, y) * 8;
        if (own)
        {
            const float2 q = p + m; if (any(q < 0) || any(q >= Size0)) continue;
            const float z = NearIn(Now, p / Size0), b = NearIn(Was, q / Size0); if (b > z * 1.5 + 1e-4 || b < z / 1.5 - 1e-4) continue;
        }
        n += abs(Bright(Cc.SampleLevel(Lin, p / Size, 0).rgb) - Bright(Ca.SampleLevel(Lin, (p + m) / Size, 0).rgb));
    }
    return n;
}
float White(Texture2D<float4> t, float2 g) // fire is so bright that it burns the picture: what is only lit does not
{
    float n = 0; [unroll] for (int s = 0; s < 36; s++) { const float3 c = t.Load(int3(int2(g / 2) + int2(s % 6, s / 6) * 2 - 5, 0)).rgb; n += c.r > 0.96 && c.g > 0.75; }
    return n;
}
static const float2 gWay[8] = { float2(0, 1), float2(0, -1), float2(1, 0), float2(-1, 0), float2(0.7, 0.7), float2(-0.7, 0.7), float2(0.7, -0.7), float2(-0.7, -0.7) };
// the fire the previous frame had and this one has no more: with the torch it would be here
float4 Gone(float2 g)
{
    const float z = NearIn(Now, g / Size0);
    [loop] for (uint i = 0; i < 15; i++) // it burns upwards, and lights what holds it
    {
        const float2 p = g + (i % 3 == 0 ? gWay[0] : i % 3 == 1 ? gWay[4] : gWay[5]) * (i / 3 + 1) * 20; if (any(p < 0) || any(p >= Size0)) continue;
        const float n = NearIn(Now, p / Size0); if (n < 1.3 * z || Bright(Cc.SampleLevel(Lin, p / Size, 0).rgb) < 0.6) continue;
        const float2 m = Moves(p), a = g + m; if (any(a < 0) || any(a >= Size0) || Bright(Ca.SampleLevel(Lin, a / Size, 0).rgb) < 0.6) continue;
        const float was = NearIn(Was, a / Size0); if (was * 1.3 > n || White(HalfA, a) < 6) continue;
        // where what is behind it is now: if it shines there too, it was not fire
        float2 b = g; [unroll] for (uint k = 0; k < 4; k++) b = a - Moves(b);
        if (any(b < 0) || any(b >= Size0) || length(b - g) < 16 || Bright(Cc.SampleLevel(Lin, b / Size, 0).rgb) > 0.3) continue;
        const float now = NearIn(Now, b / Size0); if (now > was * 1.5 + 1e-4 || now < was / 1.5 - 1e-4) continue;
        return float4(m, n, 2);
    }
    return 0;
}
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    O[id.xy] = 0;
    const float2 g = id.xy * 8 + 4.0;
    if (any(g >= Size0)) return;
    if (Bright(Cc.Load(int3(id.xy, 0)).rgb) < 0.3 || White(Half, g) < 3) { O[id.xy] = Gone(g); return; }
    const float z = NearIn(Now, g / Size0); const float own = Off(g, Moves(g), true);
    if (own < 1.5) return; // its motion is right
    float best = own * NET_BETTER; float4 r = 0;
    [loop] for (uint i = 0; i < 24; i++)
    {
        const float2 p = g + gWay[i % 8] * (i < 8 ? 16 : i < 16 ? 36 : 64); if (any(p < 0) || any(p >= Size0)) continue;
        const float n = NearIn(Now, p / Size0); if (n < 1.3 * z) continue;
        const float2 m = Moves(p); const float o = Off(g, m, false); if (o < best) { best = o; r = float4(m, n, 1); }
    }
    O[id.xy] = r;
}
#elif NET_FIRE == 1
RWTexture2D<float4> M : register(u0);
RWTexture2D<float> Oa : register(u1);
RWTexture2D<float> Oc : register(u2);
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID) { M[id.xy] = 0; Oa[id.xy] = 0; Oc[id.xy] = 0; }
#else
Texture2D<float4> E : register(t0);
RWTexture2D<float4> M : register(u0);
RWTexture2D<float> Oa : register(u1);
RWTexture2D<float> Oc : register(u2);
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    const float4 e = E.Load(int3(id.xy, 0)); if (e.w < 0.5) return;
    const float2 g = id.xy * 8 + 4.0; const int2 most = int2(Size / 8) - 1; bool gone = e.w > 1.5, both = false;
    if (gone) [loop] for (int k = 0; k < 441; k++) both = both || E.Load(int3(clamp(int2(id.xy) + int2(k % 21, k / 21) * 2 - 20, 0, most), 0)).w == 1; // it is still there: only that one is drawn
    [loop] for (int y = -4; y <= 4; y++) [loop] for (int x = -4; x <= 4; x++)
    {
        const float2 p = g + float2(x, y) * 8; const int2 a = int2(floor((p + e.xy) / 8)), m = int2(floor((p + (1 - T) * e.xy) / 8)), c = int2(p / 8);
        if (!gone && all(p >= 0) && all(c <= most)) Oc[c] = e.z;
        if (all(a >= 0) && all(a <= most)) Oa[a] = e.z;
        if (!both && all(m >= 0) && all(m <= most)) M[m] = e;
    }
}
#endif

#elif defined(NET_OVER) // ---- what is drawn over the picture (map, icons, texts) does not follow the camera: 0 how much each block of 8 differs, 1 where, 2 with its holes closed
#if NET_OVER == 0
Texture2D<float4> Cam : register(t0);
Texture2D<float4> Ca : register(t1); // an eighth: a map that turns is still the same grey
Texture2D<float4> Cc : register(t2);
Texture2D<float> Was : register(t3);
Texture2D<float> Now : register(t4);
Texture2D<float2> Motion : register(t5);
Texture2D<float2> Before : register(t6); // what was drawn is still there: the pictures before count too
RWTexture2D<float2> O : register(u0);
#ifndef NET_REMEMBER
#define NET_REMEMBER 0.94
#endif
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    const float4 info = Cam.Load(int3(8, 0, 0)); float2 s = 0; uint2 mt; Motion.GetDimensions(mt.x, mt.y);
    [branch] if (info.y > 0.5) [unroll] for (uint i = 0; i < 4; i++)
    {
        const float2 g = id.xy * 8 + 2 + float2(i & 1, i >> 1) * 4; const float z = NearIn(Now, g / Size0); const float3 q = Taken(Cam, 0, g, z, info.x);
        if (any(q.xy < 0) || any(q.xy > Size0) || length(q.xy - g) < 4) continue;
        const float2 m = Motion.Load(int3(min(int2(g / Size0 * MvArea), int2(mt) - 1), 0)) * MvScale / MvArea * Size0;
        if (any(m != 0) && length(q.xy - g - m) > 1.5) continue; // it moves by itself
        const float n = NearIn(Was, q.xy / Size0); if (n > q.z * 1.15 || n < q.z / 1.3) continue;
        const float3 c = Cc.SampleLevel(Lin, g / Size, 0).rgb;
        s += float2(dot(abs(c - Ca.SampleLevel(Lin, q.xy / Size, 0).rgb), 1.0 / 3), dot(abs(c - Ca.SampleLevel(Lin, g / Size, 0).rgb), 1.0 / 3));
    }
    const float2 b = Before.Load(int3(id.xy, 0)); O[id.xy] = s.x > 0 || s.y > 0 ? b * NET_REMEMBER + s : b;
}
#elif NET_OVER == 1
Texture2D<float2> E : register(t0);
RWTexture2D<float> O : register(u0);
#ifndef NET_FOLLOW
#define NET_FOLLOW 0.8
#endif
#ifndef NET_DIFFER
#define NET_DIFFER 0.02
#endif
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    float2 n = 0;
    [unroll] for (int y = -2; y <= 2; y++) [unroll] for (int x = -2; x <= 2; x++) n += E.Load(int3(int2(id.xy) + int2(x, y), 0));
    O[id.xy] = n.x > NET_DIFFER * 100 && n.y < NET_FOLLOW * n.x ? 1 : 0;
}
#else
Texture2D<float> E : register(t0);
RWTexture2D<float> O : register(u0);
#ifndef NET_CLOSE
#define NET_CLOSE 0.25
#endif
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    float n = 0;
    [unroll] for (int y = -4; y <= 4; y++) [unroll] for (int x = -4; x <= 4; x++) n += E.Load(int3(int2(id.xy) + int2(x, y), 0));
    O[id.xy] = (E.Load(int3(id.xy, 0)) > 0 && n > 10) || n > NET_CLOSE * 81 ? 1 : 0;
}
#endif

#elif defined(NET_NEED) // ---- where the network is needed: 0 blocks of 32 with a point to do, 1 those around them, 2 each block of 8 (x: the choice, y: the last stage and what is around thin things)
#if NET_NEED == 0
Texture2D<uint2> Left : register(t0);
RWTexture2D<float2> O : register(u0);
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    uint2 n = 0; [unroll] for (uint k = 0; k < 16; k++) n |= Left.Load(int3(id.xy * 4 + uint2(k & 3, k >> 2), 0));
    O[id.xy] = any(n != 0) ? 1 : 0;
}
#elif NET_NEED == 1
Texture2D<float2> E : register(t0);
RWTexture2D<float2> O : register(u0);
#ifndef NET_REACH
#define NET_REACH 3 // blocks of 32: six layers of 8 points each, and what is asked of them from outside
#endif
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    float n = 0; [unroll] for (int y = -NET_REACH; y <= NET_REACH; y++) [unroll] for (int x = -NET_REACH; x <= NET_REACH; x++) n += E.Load(int3(int2(id.xy) + int2(x, y), 0)).x;
    O[id.xy] = n > 0 ? 1 : 0;
}
#elif NET_NEED == 3 // where the search looks from the others: a cross of 48 points
Texture2D<float2> E : register(t0);
RWTexture2D<float> O : register(u0);
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    float n = 0; [unroll] for (int i = -6; i <= 6; i++) n += E.Load(int3(int2(id.xy) + int2(i, 0), 0)).x + E.Load(int3(int2(id.xy) + int2(0, i), 0)).x;
    O[id.xy] = n > 0 ? 1 : 0;
}
#else
Texture2D<uint2> Left : register(t0);
Texture2D<float2> Wide : register(t1);
RWTexture2D<float2> O : register(u0);
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID)
{
    uint2 n = 0; const float y_ = Wide.Load(int3(id.xy / 4, 0)).x;
    [branch] if (y_ > 0) [unroll] for (int y = -4; y <= 4; y++) [unroll] for (int x = -4; x <= 4; x++) n |= Left.Load(int3(int2(id.xy) + int2(x, y), 0)); // five layers of 4 points each, and a bit
    O[id.xy] = float2(any(n != 0) ? 1 : 0, y_);
}
#endif

#elif defined(NET_FINAL) // ---- the picture: the six samples by their votes. NET_EXACT, before the network: what does not need it, and which points are left
Texture2D<float4> A : register(t0);
Texture2D<float4> C : register(t1);
Texture2D<float4> Mo : register(t2);
Texture2D<float4> Fl : register(t3);
Texture2D<float> Ms : register(t4);
Texture2D<float4> W0 : register(t5);
Texture2D<float2> W1 : register(t6);
Texture2D<float2> Hud : register(t7);
Texture2D<float> Still : register(t8);
Texture2D<float4> Thin : register(t9);
Texture2D<float> Was : register(t10); // both frames' depth
Texture2D<float> Now : register(t11);
Texture2D<float4> Cc : register(t12); // NET_PREPARE: w how near what is here is
Texture2D<float4> Cam : register(t13); // NET_CAMERA
Texture2D<uint> Carried : register(t14); // NET_CARRY
Texture2D<float> Over : register(t15); // NET_OVER
Texture2D<uint> From : register(t16); // NET_FROM
Texture2D<float2> Motion : register(t17);
Texture2D<float> Shade : register(t18); // how the game darkens the corners (EvoFlow.hlsl)
Texture2D<float4> FireM : register(t19); // NET_FIRE
Texture2D<float> FireA : register(t20);
Texture2D<float> FireC : register(t21);
#ifdef NET_EXACT
RWTexture2D<uint2> Left : register(u1); // a bit for each point of a block of 8
groupshared uint gLeft[2];
#else
Texture2D<uint2> Left : register(t22);
#endif
#ifndef NET_BURNS
#define NET_BURNS 0.75
#endif
float Shines(Texture2D<float4> t, float2 p) { const float3 c = t.SampleLevel(Lin, p / Size0, 0).rgb; return max(c.r, max(c.g, c.b)); }
bool Burns(Texture2D<float4> t, Texture2D<float> mark, Texture2D<float> depth, float2 p) // there is fire over what is there
{
    const float n = mark.Load(int3(clamp(int2(p / 8), 0, int2(Size / 8) - 1), 0)); if (n == 0 || !Sure) return false;
    const float3 c = t.SampleLevel(Lin, p / Size0, 0).rgb; return max(c.r, max(c.g, c.b)) > NET_BURNS && NearIn(depth, p / Size0) * 1.3 < n; // what it only lights is less bright
}
// Fire hid what is there in the only frame that has it: what is beside it, as far away
bool Beside(Texture2D<float4> t, Texture2D<float> mark, Texture2D<float> depth, float2 p, out float2 o)
{
    const float z = NearIn(depth, p / Size0); o = p;
    [loop] for (uint i = 0; i < 12; i++)
    {
        o = p + float2((i & 1 ? -1 : 1) * (float) (i / 2 + 1) * 12, 0); if (o.x < 1 || o.x > Size0.x - 1) continue;
        const float n = NearIn(depth, o / Size0); if (n < 1.5 * z + 1e-4 && n > z / 1.5 - 1e-4 && !Burns(t, mark, depth, o)) return true;
    }
    return false;
}
// Neither frame has it, something nearer was over it in both: what is beside it, the most alike in distance. How unlike, 0 nothing
float Next(Texture2D<float4> t, Texture2D<float> mark, Texture2D<float> depth, float2 p, float z, float faint, out float2 o)
{
    o = p; float best = 0;
    [loop] for (uint i = 0; i < 28; i++)
    {
        const float d = (i / 2 + 1) * 8; const float2 b = p + float2(i & 1 ? -d : d, 0); if (any(b < 2) || any(b > Size0 - 2)) continue;
        const float n = NearIn(depth, b / Size0); if (n > 1.3 * z + faint) continue;
        const float s = d / 400 + max(0, abs(log2((n + faint) / (z + faint))) - 0.25); if ((best == 0 || s < best) && !Burns(t, mark, depth, b)) { best = s; o = b; }
    }
    return best;
}
static float3 gShade = 0; // read once
void Shaded() { if (Sure) gShade = float3(Shade.Load(int3(0, 0, 0)), Shade.Load(int3(1, 0, 0)), Shade.Load(int3(2, 0, 0))); }
float Dark(float2 uv) { const float2 q = uv * 2 - 1; const float r = dot(q, q); return r * (gShade.x + r * (gShade.y + r * gShade.z)); }
float3 Relit(float3 c, float2 from, float2 at) // seen at 'from', as it is at 'at'
{
    if (!Sure) return c;
    const float l = saturate(max(c.r, max(c.g, c.b))), d = 1 - l; return c * exp(clamp((Dark(at / Size0) - Dark(from / Size0)) * d * d, -1.0, 1.0));
}
bool Drawn(float2 p) { return KeepHud && Over.SampleLevel(Lin, p / Size, 0) > 0; }
#ifndef NET_HIDDEN
#define NET_HIDDEN 1.4 // that much nearer: another thing
#endif
RWTexture2D<float4> Out : register(u0);
#ifndef NET_SAME
#define NET_SAME 0.07 // the same at the same place in both frames
#endif
// HUD: what stays at its place on the screen where the drawing does not move
bool Fixed(int2 p)
{
    p = clamp(p, 0, int2(Size0) - 1);
    if (Hud.Load(int3(p, 0)).x > 0.5) return true;
    if (Still.Load(int3(p / 4, 0)) < 0.5) return false;
    const float3 e = abs(A.Load(int3(p, 0)).rgb - C.Load(int3(p, 0)).rgb);
    return max(e.r, max(e.g, e.b)) < NET_SAME;
}
float3 Cubic(Texture2D<float4> t, float2 at) // at: in points of the picture. Bicubic (-0.75) in nine bilinear reads
{
    const float2 b = floor(at - 0.5) + 0.5, f = at - b, g = 1 - f; const float a = -0.75;
    const float2 w0 = a * f * g * g, w3 = a * g * f * f, w2 = ((a + 2) * g - (a + 3)) * g * g + 1, w1 = 1 - w0 - w2 - w3, w12 = w1 + w2;
    const float2 p0 = (b - 1) / Size0, p12 = (b + w2 / w12) / Size0, p3 = (b + 2) / Size0;
#define TAP(x, y) t.SampleLevel(Lin, float2(x, y), 0).rgb
    return (TAP(p0.x, p0.y) * w0.x + TAP(p12.x, p0.y) * w12.x + TAP(p3.x, p0.y) * w3.x) * w0.y + (TAP(p0.x, p12.y) * w0.x + TAP(p12.x, p12.y) * w12.x + TAP(p3.x, p12.y) * w3.x) * w12.y +
           (TAP(p0.x, p3.y) * w0.x + TAP(p12.x, p3.y) * w12.x + TAP(p3.x, p3.y) * w3.x) * w3.y;
}
#ifndef NET_UNLIKE
#define NET_UNLIKE 0.12
#endif
uint Got(int2 p) { return Carried.Load(int3(clamp(p, 0, int2(Size0) - 1), 0)); }
float Edge(Texture2D<float> t, float2 p) // 1 beside something nearer or farther
{
    const float by = Sure ? max(1, 1.4 * Size0.x / WasArea.x) : 1; // a point of the depth may be larger than one of the picture
    float a = 1, b = 0; [unroll] for (int k = 0; k < 5; k++) { const float z = NearIn(t, (p + by * float2(k == 1 ? 1 : k == 2 ? -1 : 0, k == 3 ? 1 : k == 4 ? -1 : 0)) / Size0); a = min(a, z); b = max(b, z); }
    return b > 1.15 * a;
}
// What is behind, right beside something nearer: its picture has some of the colour of that (hair is wider than its depth). A bit away from it
float2 Clean(Texture2D<float> t, float2 p, float z)
{
    const float by = 1.5 * max(1, Size0.x / WasArea.x); float2 to = 0;
    [unroll] for (int k = 0; k < 8; k++)
    {
        static const float2 d[8] = { float2(1, 0), float2(-1, 0), float2(0, 1), float2(0, -1), float2(.7, .7), float2(-.7, -.7), float2(.7, -.7), float2(-.7, .7) };
        if (NearIn(t, (p + by * d[k]) / Size0) > 1.15 * z) to -= d[k];
    }
    const float l = length(to); if (l < 0.1) return p;
    const float2 q = p + to / l * by; return all(q > 1) && all(q < Size0 - 1) && NearIn(t, q / Size0) < 1.15 * z ? q : p;
}
// What stands still, with the camera's own motion: no doubt about where it was, nor about what hid it. False: the network makes it
static uint gMoves = 0; static bool gHole = false; // nothing at all came here
static float gTop = 0; // how near is the nearest that came here
static float4 gHid = 0; static float2 gHidZ = 0; // hidden in both frames: where it was in each and how near
bool Still_(int2 id, out float3 r)
{
    r = 0; const float4 info = Cam.Load(int3(8, 0, 0));
    if (!HasWas || info.y < 0.5) return false;
    uint own = Got(id), top = own, i, j, moving = 0; uint v[9];
    [unroll] for (i = 0; i < 9; i++) { v[i] = Got(id + int2(i % 3, i / 3) - 1); top = max(top, v[i]); moving += (v[i] & 3) == 3; }
    bool big = false; int2 whose = id; gTop = asfloat(top & ~3u);
    if (Sure && moving >= 6 && (own & 3) != 3) { own = 0; [unroll] for (i = 0; i < 9; i++) if ((v[i] & 3) == 3 && v[i] > own) { own = v[i]; whose = id + int2(i % 3, i / 3) - 1; } top = own; moving = 9; } // a crack in it
    gMoves = moving;
    if (moving > 0 && !Sure) return false;
    [branch] if (Sure && moving > 0 && moving < 9 && (own & 3) != 3) // what is behind, between two pieces of what moves: a crack in it
    {
        static const int2 e[4] = { int2(1, 0), int2(0, 1), int2(1, 1), int2(1, -1) }; static const int f[5] = { 1, 2, 4, 7, 11 }; const float mine = asfloat(own & ~3u) * 1.1; bool in_ = false;
        [unroll] for (i = 0; i < 4; i++)
        {
            bool one = false, two = false;
            [unroll] for (j = 0; j < 5; j++) { const uint a_ = Got(id + e[i] * f[j]), b_ = Got(id - e[i] * f[j]); one = one || ((a_ & 3) == 3 && asfloat(a_ & ~3u) > mine); two = two || ((b_ & 3) == 3 && asfloat(b_ & ~3u) > mine); }
            in_ = in_ || (one && two);
        }
        if (in_) { own = 0; [unroll] for (i = 0; i < 9; i++) if ((v[i] & 3) == 3 && v[i] > own) { own = v[i]; whose = id + int2(i % 3, i / 3) - 1; } top = own; }
    }
    if (Sure && moving > 0 && moving < 9) moving = (own & 3) == 3 ? 9 : 0;
    if (moving == 9 && gMoves < 6) return false; // loose bits (grass): the network does them better
    const uint alone = own;
    if (moving == 0 || (own & 3) != 3 || asfloat(own & ~3u) < asfloat(top & ~3u) / 1.4)
    if (own == 0 || asfloat(own & ~3u) < asfloat(top & ~3u) / 1.4) // a crack of a point
    {
        uint n = 0; [unroll] for (i = 0; i < 9; i++) n += asfloat(v[i] & ~3u) >= asfloat(top & ~3u) / 1.15;
        if (n >= (own == 0 ? 3 : Sure ? 4 : 5)) own = top;
        else if (own == 0)
        {
            if (!Sure) return false;
            // nothing came here: as far as what is at its sides, the closest one
            uint side[2] = { 0, 0 }, wide = 0; [loop] for (i = 1; i < 24 && side[0] == 0 && side[1] == 0; i++) [unroll] for (j = 0; j < 2; j++) if (side[j] == 0) { const uint s = Got(id + int2(j ? -4 : 4, 0) * int(i)); if ((s & 3) == 1 || (s & 3) == 2) side[j] = (s & ~3u) | 1; }
            wide = 2 * i;
            own = side[0] == 0 ? side[1] : side[1] == 0 ? side[0] : min(side[0], side[1]); if (own == 0) return false;
            if (top == 0) { gTop = asfloat(own & ~3u); gHole = wide >= 6; }
            big = wide >= 6; if (!big) return false; // a small one: the network does it well
        }
        if (own != alone) { moving = 0; if ((own & 3) == 3) { [unroll] for (i = 0; i < 9; i++) if (v[i] == own) { whose = id + int2(i % 3, i / 3) - 1; moving = 9; } } }
    }
    const float z = asfloat(own & ~3u);
    // between two pieces of something nearer: the piece in between is missing
    if (!Sure) [unroll] for (i = 0; i < 4; i++)
    {
        static const int2 d[4] = { int2(1, 0), int2(0, 1), int2(1, 1), int2(1, -1) }; static const int l[3] = { 2, 4, 7 }; bool one = false, two = false;
        [unroll] for (j = 0; j < 3; j++) { one = one || asfloat(Got(id + d[i] * l[j]) & ~3u) > 1.3 * z; two = two || asfloat(Got(id - d[i] * l[j]) & ~3u) > 1.3 * z; }
        if (one && two) return false;
    }
    const float2 at = id + 0.5; float2 c; float3 q; const float faint = info.x * NET_FAINT;
    if (moving > 0)
    {
        const uint from = From.Load(int3(whose, 0)); const float2 g = float2(from & 0xffff, from >> 16) + 0.5; uint2 mt; Motion.GetDimensions(mt.x, mt.y);
        const float2 m = Motion.Load(int3(min(int2(g / Size0 * MvArea), int2(mt) - 1), 0)) * MvScale / MvArea * Size0;
        c = at - (1 - T) * m; if (any(abs(c - g) > 2.5)) return false; // that one was not written this time
        q = float3(c + m, z);
    }
    else { const float near_ = (own & 3) == 2 ? z * 1.1 : z; c = Settled(Cam, at, near_, info.x); q = Taken(Cam, 0, c, near_, info.x); }
    const float2 a = q.xy; if (length(lerp(a, c, T) - at) > 0.5) return false;
    // the frame that has it: nothing nearer is there
    bool inA = all(a > 0) && all(a < Size0), inC = (own & 3) != 2 && all(c > 0) && all(c < Size0);
    if (inA && (own & 3) != 2) { const float n = NearIn(Was, a / Size0); inA = n < q.z * 1.15 + faint && n > q.z / 1.3 - faint; }
    if (inC) { const float n = NearIn(Now, c / Size0); inC = n < z * 1.15 + faint && n > z / 1.3 - faint; }
    if (inA && inC) { const float ea = Edge(Was, a), ec = Edge(Now, c); if (ea > ec) inA = false; else if (ec > ea) inC = false; }
    if (Drawn(at) || (inA && Drawn(a)) || (inC && Drawn(c))) return false;
    if (KeepHud) { inA = inA && !Fixed(int2(floor(a))); inC = inC && !Fixed(int2(floor(c))); }
    if (Sure) { bool fa = inA && Burns(A, FireA, Was, a), fc = inC && Burns(C, FireC, Now, c);
        if (inA && inC) // both show it: the one that is brighter there has the fire over it
        {
            const float sa = Shines(A, a), sc = Shines(C, c); const int2 most = int2(Size / 8) - 1;
            fa = sa > sc + 0.08 && FireA.Load(int3(clamp(int2(a / 8), 0, most), 0)) > 1.3 * NearIn(Was, a / Size0); fc = sc > sa + 0.08 && FireC.Load(int3(clamp(int2(c / 8), 0, most), 0)) > 1.3 * NearIn(Now, c / Size0);
        } inA = inA && !fa; inC = inC && !fc;
        float2 o; if (!inA && !inC) { if (fa && Beside(A, FireA, Was, a, o)) { r = Relit(Cubic(A, o), o, at); return true; } if (fc && Beside(C, FireC, Now, c, o)) { r = Relit(Cubic(C, o), o, at); return true; } } }
    if (!inA && !inC)
    {
        if (!Sure || moving > 0) return false;
        if (gTop > 0 && !big) { gHid = float4(a, c); gHidZ = float2(max(q.z, 1e-7), z); return false; }
        float2 oa, oc; const float da = Next(A, FireA, Was, a, max(q.z, 1e-7), faint, oa), dc = Next(C, FireC, Now, c, z, faint, oc);
        if (da == 0 && dc == 0) return false;
        if (dc == 0 || (da > 0 && da < dc)) r = Relit(Cubic(A, oa), oa, at); else r = Relit(Cubic(C, oc), oc, at);
        return true;
    }
    [branch] if (Sure && moving == 0 && !(inA && inC)) { const float2 b = inA ? Clean(Was, a, max(q.z, 1e-7)) : Clean(Now, c, z); r = inA ? Relit(Cubic(A, b), b, at) : Relit(Cubic(C, b), b, at); return true; }
    if (inA && inC)
    {
        float off = 0;
        [unroll] for (i = 0; i < 5; i++) { const float2 o = float2(i == 1 ? 2 : i == 2 ? -2 : 0, i == 3 ? 2 : i == 4 ? -2 : 0); off += dot(abs(Relit(A.SampleLevel(Lin, (a + o) / Size0, 0).rgb, a, at) - Relit(C.SampleLevel(Lin, (c + o) / Size0, 0).rgb, c, at)), 1.0 / 15); }
        float wa = 1 - T, wc = T;
        if (Sure) { const float2 ba = min(a, Size0 - a), bc = min(c, Size0 - c); wa *= saturate(min(ba.x, ba.y) / 160) + 1e-3; wc *= saturate(min(bc.x, bc.y) / 160) + 1e-3; off *= min(1, 2 * min(wa, wc) / max(wa, wc)); } // no seam where one of them ends
        if (off > NET_UNLIKE) return false; // it shines, or something else is over it
        r = (wa * Relit(Cubic(A, a), a, at) + wc * Relit(Cubic(C, c), c, at)) / (wa + wc);
    }
    else if (inA) r = Relit(Cubic(A, a), a, at); else r = Relit(Cubic(C, c), c, at);
    return true;
}
// The fire of this frame, whole, where the torch is in the middle
void Put(uint2 id, float3 under)
{
    if (Sure)
    {
        const float4 f = FireM.Load(int3(id / 8, 0));
        [branch] if (f.w > 0.5)
        {
            const float2 c = id + 0.5 - (1 - T) * f.xy, a = id + 0.5 + T * f.xy;
            if (f.w > 1.5)
            {
                if (all(a > 0) && all(a < Size0) && NearIn(Was, a / Size0) * 1.3 < f.z && FireA.Load(int3(int2(a) / 8, 0)) > 0)
                {
                    const float3 k = max(Cubic(A, a), 0); under = lerp(under, max(under, k), smoothstep(0.15, 0.5, max(k.r, max(k.g, k.b))));
                }
            }
            else
            if (all(c > 0) && all(c < Size0) && NearIn(Now, c / Size0) * 1.3 < f.z && FireC.Load(int3(int2(c) / 8, 0)) > 0)
            {
                const float3 k = max(Cubic(C, c), 0); under = lerp(under, max(under, k), smoothstep(0.15, 0.5, max(k.r, max(k.g, k.b))));
            }
        }
    }
    Out[id] = float4(max(under, 0), 1);
}
#ifdef NET_EXACT
bool Done(uint3 id)
{
    if (any(id.xy >= Size0)) return true;
    if (KeepHud && Hud.Load(int3(id.xy, 0)).x > 0.5) return true; // A has it
    const bool stays = KeepHud && Fixed(id.xy);
    [branch] if (HasWas && !stays) { float3 still; if (Still_(id.xy, still)) { Put(id.xy, still); return true; } }
    if (!stays || max(length(Mo.Load(int3(id.xy / 2, 0)).xy), length(Mo.SampleLevel(Lin, (id.xy + 0.5) / Size, 0).zw)) <= 3) return false;
    Out[id.xy] = float4(lerp(A.Load(int3(id.xy, 0)).rgb, C.Load(int3(id.xy, 0)).rgb, T), 1);
    return true;
}
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint3 own : SV_GroupThreadID)
{
    if (all(own.xy == 0)) { gLeft[0] = 0; gLeft[1] = 0; }
    GroupMemoryBarrierWithGroupSync();
    Shaded(); if (!Done(id)) InterlockedOr(gLeft[own.y / 4], 1u << ((own.y & 3) * 8 + own.x));
    GroupMemoryBarrierWithGroupSync();
    if (all(own.xy == 0)) Left[group.xy] = uint2(gLeft[0], gLeft[1]);
}
#else
[numthreads(8, 8, 1)] void CSMain(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint3 own : SV_GroupThreadID)
{
    if (!(Left.Load(int3(group.xy, 0))[own.y / 4] >> ((own.y & 3) * 8 + own.x) & 1)) return; // NET_EXACT did it
    Shaded(); const float2 at = id.xy + 0.5, uv = at / Size;
    [branch] if (HasWas && Sure) { float3 still; if (!(KeepHud && Fixed(id.xy))) Still_(id.xy, still); } // it was not enough, but it says what is here
    const float m = Ms.SampleLevel(Lin, uv, 0); const float4 a = W0.SampleLevel(Lin, uv, 0); const float2 b = W1.SampleLevel(Lin, uv, 0) + float2(m, -m);
    float w[6] = { a.x, a.y, a.z, a.w, b.x, b.y }; float top = w[0], sum = 0; uint k;
    [unroll] for (k = 1; k < 6; k++) top = max(top, w[k]);
    [unroll] for (k = 0; k < 6; k++) { w[k] = exp(max(w[k] - top, -30)); sum += w[k]; }
    const float2 g = Mo.Load(int3(id.xy / 2, 0)).xy, o = Mo.SampleLevel(Lin, uv, 0).zw; const float4 f = Fl.SampleLevel(Lin, uv, 0);
    const float2 q[6] = { T * g, -(1 - T) * g, T * o, -(1 - T) * o, f.xy, f.zw };
    // behind what is here there may be background that matches in both frames (in a fast turn, at the sides of a head): it is not
    // what is seen. Only where what is here is seen, with its motion, in both; loose points of it do not decide
    float here = 0;
    [branch] if (HasWas)
    {
        float around[5];
        [unroll] for (k = 0; k < 5; k++) { const int2 o = int2(k == 1 ? 2 : k == 2 ? -2 : 0, k == 3 ? 2 : k == 4 ? -2 : 0); around[k] = exp2((Cc.Load(int3(clamp(int2(id.xy / 2) + o, 0, int2(Size0 / 2) - 1), 0)).w - 1) * 16); }
        if (min(NearIn(Was, (at + q[0]) / Size0), NearIn(Now, (at + q[1]) / Size0)) * NET_HIDDEN > around[0]) here = around[0];
        [unroll] for (k = 2; k < 6; k += 2) [branch] if (here > 0 && w[k] + w[k + 1] > 0.01 * sum)
        {
            const float seen = max(NearIn(Was, (at + q[k]) / Size0), NearIn(Now, (at + q[k + 1]) / Size0)) * NET_HIDDEN; uint over = 0;
            [unroll] for (uint j = 0; j < 5; j++) over += around[j] > seen;
            if (over >= 4) { w[0] += w[k]; w[1] += w[k + 1]; w[k] = w[k + 1] = 0; }
        }
    }
    if (KeepHud)
    {
        sum = 0; // no piece of it is taken elsewhere
        [unroll] for (k = 0; k < 6; k++) { if (w[k] > 1e-6 && dot(q[k], q[k]) > 4 && Fixed(int2(floor(at + q[k])))) w[k] = 0; sum += w[k]; }
        if (sum <= 1e-6) return;
    }
    if (Sure)
    {
        float left = 0, v[6];
        [unroll] for (k = 0; k < 6; k++) { v[k] = w[k]; if (w[k] > 0.01 * sum) { if (k & 1 ? Burns(C, FireC, Now, at + q[k]) : Burns(A, FireA, Was, at + q[k])) v[k] = 0;
            // something much nearer than all that came here was over it
            else if (gTop > 0) { const float n = k & 1 ? NearIn(Now, (at + q[k]) / Size0) : NearIn(Was, (at + q[k]) / Size0); if (n > 1.6 * gTop + 1e-4 || (gHole && n < gTop / 1.6 - 1e-4)) v[k] = 0; } } left += v[k]; }
        if (left > 0.02 * sum) { sum = left; [unroll] for (k = 0; k < 6; k++) w[k] = v[k]; }
        else
        {
            if (gHidZ.x == 0 && gTop > 0) { gHid = float4(at + q[0], at + q[1]); gHidZ = gTop; }
            [branch] if (gHidZ.x > 0)
            {
                float2 oa, oc; const float da = Next(A, FireA, Was, gHid.xy, gHidZ.x, 1e-4, oa), dc = Next(C, FireC, Now, gHid.zw, gHidZ.y, 1e-4, oc);
                if (dc > 0 && (da == 0 || dc <= da)) { Put(id.xy, Relit(Cubic(C, oc), oc, at)); return; }
                if (da > 0) { Put(id.xy, Relit(Cubic(A, oa), oa, at)); return; }
            }
            uint one = 0; [unroll] for (k = 1; k < 6; k++) if (w[k] > w[one]) one = k;
            float2 o; const float2 p = at + (one == 0 ? q[0] : one == 1 ? q[1] : one == 2 ? q[2] : one == 3 ? q[3] : one == 4 ? q[4] : q[5]);
            [branch] if (one & 1) { if (Beside(C, FireC, Now, p, o)) { Put(id.xy, Relit(Cubic(C, o), o, at)); return; } }
            else if (Beside(A, FireA, Was, p, o)) { Put(id.xy, Relit(Cubic(A, o), o, at)); return; }
        }
    }
    float3 r = 0; float whole = 0;
    [unroll] for (k = 0; k < 6; k++) [branch] if (w[k] > 0.01 * sum) // what counts for nothing is not read
    {
        if (k & 1) r += w[k] * Relit(Cubic(C, at + q[k]), at + q[k], at); else r += w[k] * Relit(Cubic(A, at + q[k]), at + q[k], at);
        whole += w[k];
    }
    r /= whole;
    // poles, lamps, wires: whole, with the motion found for them
    float much = Thin.SampleLevel(Lin, uv, 0).w;
    if (Sure && gMoves > 0) much = 0; // a lock of hair is not a wire
    [branch] if (much > 0)
    {
        const float2 m = Thin.Load(int3(id.xy / 4, 0)).xy, a = at + T * m, c = at - (1 - T) * m;
        const float seen = HasWas ? max(NearIn(Was, a / Size0), NearIn(Now, c / Size0)) : 1;
        if (here <= NET_HIDDEN * seen && (!KeepHud || !(Fixed(int2(floor(a))) || Fixed(int2(floor(c)))))) r = lerp(r, (1 - T) * Relit(Cubic(A, a), a, at) + T * Relit(Cubic(C, c), c, at), much);
    }
    Put(id.xy, r);
}
#endif
#endif
