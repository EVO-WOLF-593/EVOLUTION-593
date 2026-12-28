// EVOLUTION-593: smoothing and sharpness for the finished image, of any game. Nothing of the game is needed.
// The same one EVO-DESKTOP has for video, pass by pass and in the same order:
// 1 EVO_CLEAN  every pixel is averaged with the neighbours that are almost like it: noise goes, a real edge stays
// 2 EVO_SHARP  detail against its surroundings at three distances. An edge gets steeper and hardly leaves what is near it
// 3 EVO_EDGES  where two neighbouring pixels differ, on the left and on top of each one
// 4 EVO_SMOOTH every edge is followed to its two ends. Steps there say which way the real line leans, and how much of each
//              pixel it covers is worked out from it: that share is taken from the pixel across the edge. Coming after the
//              sharpness, it takes away the steps that one brings out too

cbuffer Params : register(b0)
{
    int2 Size;
    float Sharp;     // 0..3
    float Threshold; // smallest difference that is an edge
    uint Smooth;
    uint Split;      // left half untouched, to compare
    uint Linear;     // the image is in linear light (HDR)
    float Clean;     // 0..1
};

Texture2D<float4> Original : register(t0); // what the pass before left
#ifdef EVO_SMOOTH
Texture2D<float2> Edges : register(t1);
Texture2D<float4> Untouched : register(t2); // as the game made it
#endif
SamplerState Soft : register(s0);

int2 In(int2 p) { return clamp(p, 0, Size - 1); }
float Luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }
// Linear light as the eye sees it, 0..1, and back
float3 See(float3 c) { return Linear ? sqrt(max(c, 0) / (1 + max(c, 0))) : c; }
float3 Unsee(float3 c) { return Linear ? c * c / max(1 - c * c, 1e-4) : c; }

#ifdef EVO_CLEAN
RWTexture2D<float4> Out : register(u0);

[numthreads(8, 8, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    int2 p = id.xy;
    if (any(p >= Size))
        return;
    float4 before = Original[p];
    if (Clean <= 0)
    {
        Out[p] = before;
        return;
    }
    float3 c = See(before.rgb), sum = c;
    float weight = 1, margin = lerp(0.012, 0.045, Clean);
    static const int2 places[20] = { int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1), int2(1, 1), int2(-1, 1), int2(1, -1), int2(-1, -1), int2(2, 0), int2(-2, 0),
                                     int2(0, 2), int2(0, -2), int2(3, 1), int2(-3, -1), int2(-1, 3), int2(1, -3), int2(4, 0), int2(-4, 0), int2(0, 4), int2(0, -4) };
    [loop] for (int i = 0; i < 20; i++)
    {
        float3 v = See(Original[In(p + places[i])].rgb), d = v - c;
        float k = abs(Luma(d)) / margin, tint = (abs(d.r - d.g) + abs(d.b - d.g)) / (margin * 3);
        float w = exp(-k * k - tint * tint) * exp(-dot(places[i], places[i]) / 14.0);
        sum += v * w, weight += w;
    }
    Out[p] = float4(Linear ? before.rgb + Unsee(sum / weight) - Unsee(c) : sum / weight, before.a);
}
#endif

#ifdef EVO_SHARP
RWTexture2D<float4> Out : register(u0);

float Light(float3 c)
{
    float y = Luma(c);
    return Linear ? sqrt(max(y, 0) / (1 + max(y, 0))) : y;
}
float Light(float2 uv) { return Light(Original.SampleLevel(Soft, uv, 0).rgb); }

[numthreads(8, 8, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    int2 p = id.xy;
    if (any(p >= Size))
        return;
    float4 c = Original[p];
    if (Sharp <= 0)
    {
        Out[p] = c;
        return;
    }
    float2 uv = (p + 0.5) / Size;
    float l = Light(c.rgb), k = clamp(Size.y / 1080.0, 0.7, 2.5);
    static const float2 d[8] = { float2(1, 0), float2(-1, 0), float2(0, 1), float2(0, -1), float2(0.7071, 0.7071), float2(-0.7071, 0.7071), float2(0.7071, -0.7071), float2(-0.7071, -0.7071) };
    float near_ = 0, mid = 0, far_ = 0, low = l, high = l;
    [unroll] for (int i = 0; i < 8; i++)
    {
        float x = Light(uv + d[i] * 1.2 * k / Size), y = Light(uv + d[i] * 2.8 * k / Size);
        near_ += x / 8, mid += y / 8, far_ += Light(uv + d[i] * 9 * k / Size) / 8;
        low = min(low, min(x, y)), high = max(high, max(x, y));
    }
    float more = max(Sharp - 1, 0), range = high - low;
    // Where hardly anything changes there is only noise: left alone
    float v = l + smoothstep(0.012, 0.05, range) * Sharp * (2.2 * (l - near_) + 2.4 * (l - mid)) +
              smoothstep(0.02, 0.1, range) * Sharp * 0.45 * clamp(l - far_, -0.12 - 0.03 * more, 0.12 + 0.03 * more);
    float room = (0.30 * min(Sharp, 1) + 0.22 * more) * range; // above 1 some halo is let through: it is what looks sharpest
    v = clamp(v, low - room, high + room);
    if (Linear)
    {
        v = clamp(v, 0, 0.995);
        Out[p] = float4(c.rgb * (Unsee(v).x + 1e-5) / (Unsee(l).x + 1e-5), c.a);
    }
    else
        Out[p] = float4(saturate(c.rgb + v - l), c.a);
}
#endif

#ifdef EVO_EDGES
RWTexture2D<float2> Out : register(u0);

float3 Seen(int2 p) { return See(Original[In(p)].rgb); }
float Differ(float3 a, float3 b)
{
    float3 d = abs(a - b);
    return max(max(d.r, d.g), d.b);
}

[numthreads(8, 8, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    int2 p = id.xy;
    float3 c = Seen(p), l = Seen(p + int2(-1, 0)), t = Seen(p + int2(0, -1));
    float2 d = float2(Differ(c, l), Differ(c, t));
    // In the dark a smaller difference is seen just as well
    float light = max(max(c.r, c.g), c.b);
    float2 e = step(Threshold * lerp(0.35, 1, saturate(3 * max(light, float2(max(max(l.r, l.g), l.b), max(max(t.r, t.g), t.b))))), d);
    if (any(e > 0))
    {
        // Next to a much stronger edge a weak one is its shadow or a texture
        float2 most = max(d, float2(Differ(c, Seen(p + int2(1, 0))), Differ(c, Seen(p + int2(0, 1)))));
        most = max(most, float2(Differ(l, Seen(p + int2(-2, 0))), Differ(t, Seen(p + int2(0, -2)))));
        e *= step(max(most.x, most.y), 2.0 * d);
    }
    Out[p] = e;
}
#endif

#ifdef EVO_SMOOTH
RWTexture2D<float4> Out : register(u0);
static const int Reach = 48;

// Everything is written for an edge that runs along x; for the other direction x and y change places
float2 E(int2 q, bool turned)
{
    int2 p = turned ? q.yx : q;
    if (any(p < 0) || any(p >= Size))
        return 0;
    float2 e = Edges[p];
    return turned ? e.yx : e;
}

// The step at one end of an edge: +0.5 the line leaves on the upper side, -0.5 on the lower one, 0 it does not lean
float Step(int x, int y, bool turned, bool lengthy)
{
    bool up = E(int2(x, y - 1), turned).x > 0.5, down = E(int2(x, y), turned).x > 0.5;
    if (up == down)
        return 0;
    // A long side meeting a long edge is a corner (letters, boxes, windows), not a step of a line
    bool corner = lengthy && E(int2(x, up ? y - 2 : y + 1), turned).x > 0.5;
    return (up ? 0.5 : -0.5) * (corner ? 0.2 : 1.0);
}

float Piece(float from, float half_)
{
    float a = min(from, half_), b = min(from + 1, half_);
    return (b - a) - (b * b - a * a) / (2 * half_);
}

// Share of the pixel above (x) and below (y) that the other one covers, for the edge on top of q
float2 Cover(int2 q, bool turned)
{
    if (E(q, turned).y < 0.5)
        return 0;
    int before = 0, after = 0;
    bool endB = false, endA = false;
    [loop] for (; before < Reach; before++)
    {
        int x = q.x - before;
        if (E(int2(x, q.y - 1), turned).x > 0.5 || E(int2(x, q.y), turned).x > 0.5 || E(int2(x - 1, q.y), turned).y < 0.5)
        {
            endB = true;
            break;
        }
    }
    [loop] for (; after < Reach; after++)
    {
        int x = q.x + after + 1;
        if (E(int2(x, q.y - 1), turned).x > 0.5 || E(int2(x, q.y), turned).x > 0.5 || E(int2(x, q.y), turned).y < 0.5)
        {
            endA = true;
            break;
        }
    }
    float len = before + after + 1, half_ = len * 0.5;
    float hb = endB ? Step(q.x - before, q.y, turned, len > 2.5) : 0;
    float ha = endA ? Step(q.x + after + 1, q.y, turned, len > 2.5) : 0;
    float b = hb * Piece(before, half_), a = ha * Piece(after, half_);
    return float2(max(b, 0) + max(a, 0), max(-b, 0) + max(-a, 0));
}

float3 ToLight(float3 c) { return Linear ? c : c * c; }
float3 FromLight(float3 c) { return Linear ? c : sqrt(max(c, 0)); }

[numthreads(8, 8, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    int2 p = id.xy;
    if (any(p >= Size))
        return;
    float4 c = Original[p], before = Untouched[p];
    if (Split && p.x <= Size.x / 2)
    {
        Out[p] = p.x >= Size.x / 2 - 1 ? float4(1, 1, 1, before.a) : before;
        return;
    }
    float2 e = Edges[p];
    float right = E(p + int2(1, 0), false).x, bottom = E(p + int2(0, 1), false).y;
    if (Smooth == 0 || e.x + e.y + right + bottom < 0.5)
    {
        Out[p] = float4(c.rgb, before.a);
        return;
    }
    float top = Cover(p, false).y, below = Cover(p + int2(0, 1), false).x;
    float left = Cover(p.yx, true).y, beyond = Cover(p.yx + int2(0, 1), true).x;
    int2 step_ = int2(0, 1);
    float2 w = float2(top, below);
    if (max(left, beyond) > max(top, below))
        step_ = int2(1, 0), w = float2(left, beyond);
    float3 light = ToLight(c.rgb) * (1 - w.x - w.y) + ToLight(Original[In(p - step_)].rgb) * w.x + ToLight(Original[In(p + step_)].rgb) * w.y;
    Out[p] = float4(w.x + w.y > 0 ? FromLight(light) : c.rgb, before.a);
}
#endif

// 5 EVO_FOLLOW for frame generation: the image without the HUD changes as the finished one did. Where the HUD is, and right next to
//              it, it stays as it was
#ifdef EVO_FOLLOW
Texture2D<float4> Before : register(t1); // the finished image, before and after
Texture2D<float4> After : register(t2);
RWTexture2D<float4> Out : register(u0);

[numthreads(8, 8, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    int2 p = id.xy;
    if (any(p >= Size))
        return;
    float hud = 0;
    [unroll] for (int i = 0; i < 9; i++)
    {
        int2 q = In(p + int2(i % 3 - 1, i / 3 - 1));
        float3 d = abs(Original[q].rgb - Before[q].rgb);
        hud = max(hud, max(max(d.r, d.g), d.b));
    }
    float4 c = Original[p];
    Out[p] = float4(max(c.rgb + (After[p].rgb - Before[p].rgb) * (1 - smoothstep(0.02, 0.06, hud)), 0), c.a);
}
#endif
