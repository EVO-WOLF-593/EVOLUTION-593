// Un juego de mentira de DirectX 11 SIN escalador: ciudad de cubos en 3D, camara que avanza y gira, un cubo que se mueve y marcador fijo.
// Variable SINCRONIA: espera a la pantalla (1, 2, 3 o 4 refrescos)
// Como los juegos de 2015: COMPLETA (pantalla completa exclusiva), VIEJO (pantalla sin "flip"), JUNTOS (dispositivo y pantalla a la vez), DIFERIDO (la escena en una
// lista de otro contexto), CERCA (profundidad normal, 0 cerca, con D24S8), PERSONAJE (figura con brazos y piernas que la camara sigue), BGRA,
// PLANO (sin profundidad: se pinta de lejos a cerca, para que el buscador no encuentre nada)
// juego_sin_escalador.exe <fps> <segundos>. Sirve para probar FGInput=plugin (el buscador de profundidad y movimiento)
#include <algorithm>
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <DirectXMath.h>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace DirectX;
static void ok(HRESULT h, const char* what) { if (FAILED(h)) { printf("FALLO %s %lx\n", what, h); TerminateProcess(GetCurrentProcess(), 1); } }
static const char* code = R"(
cbuffer Camera : register(b0) { row_major float4x4 viewProj; row_major float4x4 view; row_major float4x4 proj; float4 eye; }
cbuffer Object : register(b1) { row_major float4x4 world; float4 tint; }
struct V { float4 p : SV_Position; float3 n : NORMAL; float2 uv : TEXCOORD0; };
Texture2D scene : register(t0); Texture2D wall : register(t1); SamplerState s : register(s0);
V vs(float3 p : POSITION, float3 n : NORMAL, float2 uv : TEXCOORD0) { V o; o.p = mul(mul(float4(p, 1), world), viewProj); o.n = mul(n, (float3x3) world); o.uv = uv; return o; }
float4 ps(V i) : SV_Target { float l = 0.35 + 0.65 * saturate(dot(normalize(i.n), normalize(float3(0.4, 0.8, -0.45)))); return float4(wall.Sample(s, i.uv * 3).rgb * tint.rgb * l, 1); }
struct Q { float4 p : SV_Position; float2 uv : TEXCOORD0; };
Q vq(uint i : SV_VertexID) { Q o; o.uv = float2((i << 1) & 2, i & 2); o.p = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1); return o; }
float4 pq(Q i) : SV_Target { float3 c = scene.SampleLevel(s, i.uv, 0).rgb; return float4(c / (1 + c * 0.35), 1); }
)";
struct Vert { float p[3], n[3], uv[2]; };
struct Camera { XMFLOAT4X4 viewProj, view, proj; XMFLOAT4 eye; };
struct Object { XMFLOAT4X4 world; XMFLOAT4 tint; };
int main(int argc, char** argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    const UINT sync = getenv("SINCRONIA") ? atoi(getenv("SINCRONIA")) : 0;
    const double fps = argc > 1 ? atof(argv[1]) : 60, seconds = argc > 2 ? atof(argv[2]) : 20;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc {}; wc.lpfnWndProc = DefWindowProcW; wc.lpszClassName = L"mini3d"; wc.hInstance = GetModuleHandle(nullptr); RegisterClassW(&wc);
    HWND w = CreateWindowExW(WS_EX_TOPMOST, L"mini3d", L"prueba sin escalador", WS_POPUP | WS_VISIBLE, 0, 0, 1920, 1080, nullptr, nullptr, wc.hInstance, nullptr);
    SetForegroundWindow(w);
    DXGI_SWAP_CHAIN_DESC sd {}; sd.BufferDesc.Width = 1920; sd.BufferDesc.Height = 1080; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.OutputWindow = w; sd.Windowed = TRUE; sd.BufferCount = getenv("VIEJO") ? 1 : 2; sd.SwapEffect = getenv("VIEJO") ? DXGI_SWAP_EFFECT_DISCARD : DXGI_SWAP_EFFECT_FLIP_DISCARD;
    if (getenv("BGRA")) sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    if (getenv("COMPLETA")) sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    const bool standard = getenv("CERCA") != nullptr, hero = getenv("PERSONAJE") != nullptr, flat = getenv("PLANO") != nullptr;
    ID3D11Device* d; ID3D11DeviceContext* c; IDXGISwapChain* sc; IDXGIFactory1* f;
    ok(CreateDXGIFactory1(IID_PPV_ARGS(&f)), "factory");
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    if (getenv("JUNTOS")) ok(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &level, 1, D3D11_SDK_VERSION, &sd, &sc, &d, nullptr, &c), "todo junto");
    else
    {
        ok(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &level, 1, D3D11_SDK_VERSION, &d, nullptr, &c), "device");
        ok(f->CreateSwapChain(d, &sd, &sc), "swapchain");
    }
    if (getenv("COMPLETA")) { const HRESULT h = sc->SetFullscreenState(TRUE, nullptr); printf("pantalla completa %lx\n", h); ok(sc->ResizeBuffers(sd.BufferCount, 1920, 1080, sd.BufferDesc.Format, sd.Flags), "resize"); }
    ID3D11DeviceContext *now = c, *later = nullptr; if (getenv("DIFERIDO")) ok(d->CreateDeferredContext(0, &later), "contexto diferido");
    auto blob = [&](const char* entry, const char* target) { ID3DBlob *b = nullptr, *e = nullptr; HRESULT h = D3DCompile(code, strlen(code), nullptr, nullptr, nullptr, entry, target, 0, 0, &b, &e); if (e) puts((char*) e->GetBufferPointer()); ok(h, entry); return b; };
    ID3DBlob *bv = blob("vs", "vs_5_0"), *bp = blob("ps", "ps_5_0"), *bq = blob("vq", "vs_5_0"), *bt = blob("pq", "ps_5_0");
    ID3D11VertexShader *vs, *vq; ID3D11PixelShader *ps, *pq; ID3D11InputLayout* il;
    d->CreateVertexShader(bv->GetBufferPointer(), bv->GetBufferSize(), nullptr, &vs); d->CreateVertexShader(bq->GetBufferPointer(), bq->GetBufferSize(), nullptr, &vq);
    d->CreatePixelShader(bp->GetBufferPointer(), bp->GetBufferSize(), nullptr, &ps); d->CreatePixelShader(bt->GetBufferPointer(), bt->GetBufferSize(), nullptr, &pq);
    const D3D11_INPUT_ELEMENT_DESC el[] { { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0 }, { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12 }, { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24 } };
    ok(d->CreateInputLayout(el, 3, bv->GetBufferPointer(), bv->GetBufferSize(), &il), "layout");
    std::vector<Vert> v; std::vector<unsigned short> ix;
    for (int a = 0; a < 3; a++) for (int s = -1; s <= 1; s += 2)
    {
        const unsigned short base = (unsigned short) v.size();
        for (int k = 0; k < 4; k++) { Vert q {}; const float x = (k & 1) ? 1.f : -1.f, y = (k & 2) ? 1.f : -1.f; q.p[a] = (float) s; q.p[(a + 1) % 3] = x; q.p[(a + 2) % 3] = y; q.n[a] = (float) s; q.uv[0] = x * .5f + .5f; q.uv[1] = y * .5f + .5f; v.push_back(q); }
        for (int k : { 0, 1, 2, 2, 1, 3 }) ix.push_back((unsigned short) (base + k));
    }
    auto buf = [&](const void* data, UINT size, UINT bind, bool dyn) { D3D11_BUFFER_DESC b { size, dyn ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_IMMUTABLE, bind, dyn ? (UINT) D3D11_CPU_ACCESS_WRITE : 0u }; D3D11_SUBRESOURCE_DATA s { data }; ID3D11Buffer* r; ok(d->CreateBuffer(&b, data ? &s : nullptr, &r), "buffer"); return r; };
    ID3D11Buffer *vb = buf(v.data(), (UINT) (v.size() * sizeof(Vert)), D3D11_BIND_VERTEX_BUFFER, false), *ib = buf(ix.data(), (UINT) (ix.size() * 2), D3D11_BIND_INDEX_BUFFER, false);
    ID3D11Buffer *cb = buf(nullptr, sizeof(Camera), D3D11_BIND_CONSTANT_BUFFER, true), *ob = buf(nullptr, sizeof(Object), D3D11_BIND_CONSTANT_BUFFER, true);
    std::vector<unsigned> px(256 * 256); srand(5);
    for (int y = 0; y < 256; y++) for (int x = 0; x < 256; x++) { const int m = (y % 32 < 3 || (x + (y / 32 & 1) * 32) % 64 < 3) ? 60 : 150 + rand() % 90; px[y * 256 + x] = 0xff000000u | m << 16 | m << 8 | m; }
    D3D11_TEXTURE2D_DESC td { 256, 256, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE }; D3D11_SUBRESOURCE_DATA ts { px.data(), 1024 };
    ID3D11Texture2D *wt, *ct, *dt; ID3D11ShaderResourceView *ws, *cs; ID3D11RenderTargetView* cr; ID3D11DepthStencilView* dv;
    ok(d->CreateTexture2D(&td, &ts, &wt), "pared"); d->CreateShaderResourceView(wt, nullptr, &ws);
    td = { 1920, 1080, 1, 1, DXGI_FORMAT_R11G11B10_FLOAT, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET };
    ok(d->CreateTexture2D(&td, nullptr, &ct), "color"); d->CreateShaderResourceView(ct, nullptr, &cs); d->CreateRenderTargetView(ct, nullptr, &cr);
    td.Format = standard ? DXGI_FORMAT_R24G8_TYPELESS : DXGI_FORMAT_R32_TYPELESS; td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_DEPTH_STENCIL; ok(d->CreateTexture2D(&td, nullptr, &dt), "profundidad");
    D3D11_DEPTH_STENCIL_VIEW_DESC dd { standard ? DXGI_FORMAT_D24_UNORM_S8_UINT : DXGI_FORMAT_D32_FLOAT, D3D11_DSV_DIMENSION_TEXTURE2D }; ok(d->CreateDepthStencilView(dt, &dd, &dv), "vista");
    D3D11_DEPTH_STENCIL_DESC ds {}; ds.DepthEnable = TRUE; ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; ds.DepthFunc = standard ? D3D11_COMPARISON_LESS : D3D11_COMPARISON_GREATER; ID3D11DepthStencilState* dss; d->CreateDepthStencilState(&ds, &dss);
    D3D11_RASTERIZER_DESC rd {}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.DepthClipEnable = TRUE; ID3D11RasterizerState* rs; d->CreateRasterizerState(&rd, &rs);
    D3D11_SAMPLER_DESC sm {}; sm.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sm.AddressU = sm.AddressV = sm.AddressW = D3D11_TEXTURE_ADDRESS_WRAP; sm.MaxLOD = 9; ID3D11SamplerState* sam; d->CreateSamplerState(&sm, &sam);
    struct Box { XMFLOAT3 at, size; XMFLOAT4 tint; }; std::vector<Box> boxes { { { 0, -1, 60 }, { 120, 1, 160 }, { .55f, .5f, .45f, 1 } } };
    for (int i = 0; i < 160; i++) { const float h = 2 + rand() % 90 / 10.f, side = (i & 1) ? 1.f : -1.f; boxes.push_back({ { side * (7 + rand() % 300 / 10.f), h, -20 + i * 1.1f }, { 1.5f + rand() % 20 / 10.f, h, 1.5f + rand() % 20 / 10.f }, { .4f + rand() % 60 / 100.f, .4f + rand() % 60 / 100.f, .4f + rand() % 60 / 100.f, 1 } }); }
    auto put = [&](ID3D11Buffer* b, const void* p, size_t n) { D3D11_MAPPED_SUBRESOURCE m; c->Map(b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m); memcpy(m.pData, p, n); c->Unmap(b, 0); };
    LARGE_INTEGER q, t0, t; QueryPerformanceFrequency(&q); QueryPerformanceCounter(&t0); int n = 0, half = 0; LARGE_INTEGER tHalf = t0; timeBeginPeriod(1);
    for (;; n++)
    {
        MSG msg; while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessage(&msg);
        const double due = n / fps; do { QueryPerformanceCounter(&t); if (due - double(t.QuadPart - t0.QuadPart) / q.QuadPart > .002) Sleep(1); } while (double(t.QuadPart - t0.QuadPart) / q.QuadPart < due);
        if (due > seconds || double(t.QuadPart - t0.QuadPart) / q.QuadPart > seconds) break;
        if (!half && double(t.QuadPart - t0.QuadPart) / q.QuadPart > seconds / 2) { half = n; tHalf = t; }
        const float s = (float) due, z = 40 + 45 * sinf(s * .12f), yaw = .55f * sinf(s * .7f);
        const XMVECTOR eye = XMVectorSet(1.5f * sinf(s * .4f), 3, z, 1), dir = XMVectorSet(sinf(yaw), .03f, cosf(yaw), 0);
        const XMMATRIX view = XMMatrixLookToLH(eye, dir, XMVectorSet(0, 1, 0, 0)), proj = standard ? XMMatrixPerspectiveFovLH(1.05f, 16.f / 9, .1f, 1000.f) : XMMatrixPerspectiveFovLH(1.05f, 16.f / 9, 1000.f, .1f);
        if (later) c = later;
        Camera k; XMStoreFloat4x4(&k.viewProj, view * proj); XMStoreFloat4x4(&k.view, view); XMStoreFloat4x4(&k.proj, proj); XMStoreFloat4(&k.eye, eye); put(cb, &k, sizeof k);
        const float sky[] { .35f, .5f, .8f, 1 }; c->ClearRenderTargetView(cr, sky); c->ClearDepthStencilView(dv, D3D11_CLEAR_DEPTH, standard ? 1.f : 0.f, 0);
        const D3D11_VIEWPORT vp { 0, 0, 1920, 1080, 0, 1 }; c->RSSetViewports(1, &vp); c->RSSetState(rs); c->OMSetDepthStencilState(dss, 0); c->OMSetRenderTargets(1, &cr, flat ? nullptr : dv);
        const UINT stride = sizeof(Vert), off = 0; c->IASetInputLayout(il); c->IASetVertexBuffers(0, 1, &vb, &stride, &off); c->IASetIndexBuffer(ib, DXGI_FORMAT_R16_UINT, 0); c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D11Buffer* cbs[] { cb, ob }; c->VSSetShader(vs, nullptr, 0); c->PSSetShader(ps, nullptr, 0); c->VSSetConstantBuffers(0, 2, cbs); c->PSSetConstantBuffers(0, 2, cbs); c->PSSetSamplers(0, 1, &sam); c->PSSetShaderResources(1, 1, &ws);
        auto draw = [&](const Box& b) { Object o; XMStoreFloat4x4(&o.world, XMMatrixScaling(b.size.x, b.size.y, b.size.z) * XMMatrixTranslation(b.at.x, b.at.y, b.at.z)); o.tint = b.tint; put(ob, &o, sizeof o); c->DrawIndexed(36, 0, 0); };
        if (flat) std::sort(boxes.begin() + 1, boxes.end(), [&](const Box& a, const Box& b) { return fabsf(a.at.z - z) > fabsf(b.at.z - z); });
        for (const Box& b : boxes) draw(b);
        draw({ { 4 * sinf(s * 1.6f) + sinf(yaw) * 9, 2.2f, z + 9 }, { .5f, 1.1f, .4f }, { 1, .25f, .2f, 1 } }); // el "personaje", delante de la camara
        if (hero)
        {
            // De espaldas y en el centro, como en los juegos en tercera persona: el tronco casi quieto en pantalla, brazos y piernas que van y vienen
            const XMMATRIX body = XMMatrixRotationY(yaw) * XMMatrixTranslation(XMVectorGetX(eye) + sinf(yaw) * 5, 0, z + cosf(yaw) * 5);
            auto limb = [&](float x, float y, float len, float thick, float swing, XMFLOAT4 tint) { Object o; XMStoreFloat4x4(&o.world, XMMatrixScaling(thick, len, thick) * XMMatrixTranslation(0, -len, 0) * XMMatrixRotationX(swing) * XMMatrixTranslation(x, y, 0) * body); o.tint = tint; put(ob, &o, sizeof o); c->DrawIndexed(36, 0, 0); };
            const float step = sinf(s * 9);
            limb(0, 3.1f + .04f * fabsf(step), .5f, .32f, 0, { .75f, .5f, .3f, 1 }); limb(0, 3.6f + .04f * fabsf(step), .2f, .2f, 0, { 1, .8f, .65f, 1 });
            limb(-.46f, 3.05f, .48f, .11f, .8f * step, { .9f, .65f, .5f, 1 }); limb(.46f, 3.05f, .48f, .11f, -.8f * step, { .9f, .65f, .5f, 1 });
            limb(-.18f, 2.1f, .55f, .14f, -.7f * step, { .35f, .35f, .45f, 1 }); limb(.18f, 2.1f, .55f, .14f, .7f * step, { .35f, .35f, .45f, 1 });
        }
        if (later) { ID3D11CommandList* list; ok(later->FinishCommandList(FALSE, &list), "lista"); c = now; c->ExecuteCommandList(list, FALSE); list->Release(); c->RSSetViewports(1, &vp); c->RSSetState(rs); c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); c->PSSetSamplers(0, 1, &sam); }
        ID3D11Texture2D* bb; ok(sc->GetBuffer(0, IID_PPV_ARGS(&bb)), "imagen"); ID3D11RenderTargetView* rv; ok(d->CreateRenderTargetView(bb, nullptr, &rv), "vista final");
        c->OMSetRenderTargets(1, &rv, nullptr); c->IASetInputLayout(nullptr); c->VSSetShader(vq, nullptr, 0); c->PSSetShader(pq, nullptr, 0); c->PSSetShaderResources(0, 1, &cs); c->Draw(3, 0);
        ID3D11ShaderResourceView* none = nullptr; c->PSSetShaderResources(0, 1, &none);
        ID3D11DeviceContext1* c1; if (SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&c1)))) { const float white[] { 1, 1, 1, 1 }; for (int i = 0; i < 9; i++) { const D3D11_RECT r { 60 + i * 34, 960, 82 + i * 34, 1010 }; c1->ClearView(rv, white, &r, 1); } c1->Release(); }
        rv->Release(); bb->Release(); ok(sc->Present(sync, 0), "present");
    }
    printf("%d fotogramas, los ultimos a %.1f por segundo\n", n, (n - half) / (double(t.QuadPart - tHalf.QuadPart) / q.QuadPart)); TerminateProcess(GetCurrentProcess(), 0);
}
