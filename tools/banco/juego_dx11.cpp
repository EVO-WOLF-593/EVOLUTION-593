// Un juego de mentira de DirectX 11, con dxgi.dll (nuestro mod) al lado: juego_dx11.exe <fps> <segundos>
// Pide el escalado como los juegos con DLSS (NGX), con profundidad, movimiento y un cuadrado que avanza siempre lo mismo
// Variables: JUNTOS (dispositivo y pantalla en una sola llamada), VIEJO (pantalla sin "flip"), CAMBIO (cambio de tamano cada n), MENU, AVISOS
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_6.h>
#include <cstdio>
#include <cstdlib>
#include "../../external/nvidia_dlss_sdk/include/nvsdk_ngx.h"
#include "../../external/nvidia_dlss_sdk/include/nvsdk_ngx_defs.h"
#include "../../external/nvidia_dlss_sdk/include/nvsdk_ngx_params.h"
static void ok(HRESULT h, const char* what) { if (FAILED(h)) { printf("FALLO %s %lx\n", what, h); TerminateProcess(GetCurrentProcess(), 1); } }
static void ngx(NVSDK_NGX_Result r, const char* what) { if (r != NVSDK_NGX_Result_Success) { printf("FALLO NGX %s %x\n", what, (unsigned) r); TerminateProcess(GetCurrentProcess(), 1); } }
static ID3D11Device* d;
static ID3D11DeviceContext1* c;
struct Tex { ID3D11Texture2D* t; ID3D11RenderTargetView* v; };
static Tex tex(DXGI_FORMAT f, UINT w, UINT h, UINT bind)
{
    D3D11_TEXTURE2D_DESC r { w, h, 1, 1, f, { 1, 0 }, D3D11_USAGE_DEFAULT, bind | D3D11_BIND_SHADER_RESOURCE, 0, 0 };
    Tex x {}; ok(d->CreateTexture2D(&r, nullptr, &x.t), "textura");
    if (bind & D3D11_BIND_RENDER_TARGET) ok(d->CreateRenderTargetView(x.t, nullptr, &x.v), "vista");
    return x;
}
int main(int argc, char** argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    const double fps = argc > 1 ? atof(argv[1]) : 60, seconds = argc > 2 ? atof(argv[2]) : 8;
    const int resizeAt = getenv("CAMBIO") ? atoi(getenv("CAMBIO")) : 0;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc {}; wc.lpfnWndProc = DefWindowProcW; wc.lpszClassName = L"mini11"; wc.hInstance = GetModuleHandle(nullptr); RegisterClassW(&wc);
    HWND w = CreateWindowExW(WS_EX_TOPMOST, L"mini11", L"prueba DirectX 11", WS_POPUP | WS_VISIBLE, 0, 0, 1920, 1080, nullptr, nullptr, wc.hInstance, nullptr);
    SetForegroundWindow(w);
    DXGI_SWAP_CHAIN_DESC sd {}; sd.BufferDesc.Width = 1920; sd.BufferDesc.Height = 1080; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.OutputWindow = w; sd.Windowed = TRUE;
    sd.BufferCount = getenv("VIEJO") ? 1 : 2; sd.SwapEffect = getenv("VIEJO") ? DXGI_SWAP_EFFECT_DISCARD : DXGI_SWAP_EFFECT_FLIP_DISCARD;
    const D3D_FEATURE_LEVEL levels[] { D3D_FEATURE_LEVEL_11_0 };
    IDXGISwapChain* sc = nullptr; ID3D11DeviceContext* c0 = nullptr;
    HMODULE mod = LoadLibraryA("dxgi.dll");
    if (getenv("JUNTOS"))
        ok(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 1, D3D11_SDK_VERSION, &sd, &sc, &d, nullptr, &c0), "todo junto");
    else
    {
        IDXGIFactory1* f = nullptr; ok(CreateDXGIFactory1(IID_PPV_ARGS(&f)), "factory");
        ok(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 1, D3D11_SDK_VERSION, &d, nullptr, &c0), "device");
        ok(f->CreateSwapChain(d, &sd, &sc), "swapchain");
    }
    ok(c0->QueryInterface(IID_PPV_ARGS(&c)), "contexto 11.1");
    const UINT RW = 1280, RH = 720;
    const Tex color = tex(DXGI_FORMAT_R16G16B16A16_FLOAT, RW, RH, D3D11_BIND_RENDER_TARGET), depth = tex(DXGI_FORMAT_R32_FLOAT, RW, RH, D3D11_BIND_RENDER_TARGET),
              mv = tex(DXGI_FORMAT_R16G16_FLOAT, RW, RH, D3D11_BIND_RENDER_TARGET), out = tex(DXGI_FORMAT_R8G8B8A8_UNORM, 1920, 1080, D3D11_BIND_UNORDERED_ACCESS);

#define GET(name) auto name = (decltype(&NVSDK_NGX_##name)) GetProcAddress(mod, "NVSDK_NGX_" #name); if (!name) { puts("falta " #name); return 1; }
    GET(D3D11_Init) GET(D3D11_AllocateParameters) GET(D3D11_CreateFeature) GET(D3D11_EvaluateFeature)
    ngx(D3D11_Init(0x1337, L".", d, nullptr, NVSDK_NGX_Version_API), "init");
    NVSDK_NGX_Parameter* p = nullptr; ngx(D3D11_AllocateParameters(&p), "parametros");
    p->Set(NVSDK_NGX_Parameter_CreationNodeMask, 1u); p->Set(NVSDK_NGX_Parameter_VisibilityNodeMask, 1u);
    p->Set(NVSDK_NGX_Parameter_Width, RW); p->Set(NVSDK_NGX_Parameter_Height, RH); p->Set(NVSDK_NGX_Parameter_OutWidth, 1920u); p->Set(NVSDK_NGX_Parameter_OutHeight, 1080u);
    p->Set(NVSDK_NGX_Parameter_PerfQualityValue, (int) NVSDK_NGX_PerfQuality_Value_MaxQuality);
    p->Set(NVSDK_NGX_Parameter_DLSS_Feature_Create_Flags, (int) (NVSDK_NGX_DLSS_Feature_Flags_MVLowRes | NVSDK_NGX_DLSS_Feature_Flags_DepthInverted | NVSDK_NGX_DLSS_Feature_Flags_AutoExposure));
    NVSDK_NGX_Handle* h = nullptr; ngx(D3D11_CreateFeature(c, NVSDK_NGX_Feature_SuperSampling, p, &h), "crear escalador");
    puts("escalador creado");

    LARGE_INTEGER fr, t0, now; QueryPerformanceFrequency(&fr); QueryPerformanceCounter(&t0); timeBeginPeriod(1);
    const int total = (int) (fps * seconds);
    for (int n = 0; n < total; n++)
    {
        MSG msg; while (PeekMessage(&msg, 0, 0, 0, PM_REMOVE)) DispatchMessage(&msg);
        if (resizeAt && n && n % resizeAt == 0) { c->ClearState(); c->Flush(); printf("cambio de tamano en %d: %lx\n", n, sc->ResizeBuffers(0, 1920, 1080, DXGI_FORMAT_UNKNOWN, 0)); }
        if (getenv("MENU") && (n == 240 || n == 243)) keybd_event(VK_INSERT, (BYTE) MapVirtualKey(VK_INSERT, 0), KEYEVENTF_EXTENDEDKEY | (n == 243 ? KEYEVENTF_KEYUP : 0), 0);
        const LONG x = 60 + (n % 100) * 10; const D3D11_RECT box { x, 240, x + 120, 420 };
        const float lejos[] { .01f, 0, 0, 0 }, cerca[] { .05f, 0, 0, 0 }, nada[] { 0, 0, 0, 0 }, vel[] { n % 100 ? -10.f : 990.f, 0, 0, 0 };
        c->ClearRenderTargetView(depth.v, lejos); c->ClearRenderTargetView(mv.v, nada);
        c->ClearView(depth.v, cerca, &box, 1); c->ClearView(mv.v, vel, &box, 1);
        srand(5); // fondo quieto y cuadrado, los dos a cuadritos de tonos al azar
        for (int yy = 0; yy < 720; yy += 48) for (int xx = 0; xx < 1280; xx += 48) { const int t = rand() % 6; const float k[] { .10f + .04f * t, .12f + .035f * t, .1f + .03f * t, 1 }; const D3D11_RECT r { xx, yy, xx + 48 > 1280 ? 1280 : xx + 48, yy + 48 }; c->ClearView(color.v, k, &r, 1); }
        for (int yy = 0; yy < 180; yy += 30) for (int xx = 0; xx < 120; xx += 30) { const int t = rand() % 6; const float k[] { .65f + .06f * t, .62f + .06f * t, .6f + .05f * t, 1 }; const D3D11_RECT r { x + xx, 240 + yy, x + xx + 30, 270 + yy }; c->ClearView(color.v, k, &r, 1); }
        p->Set(NVSDK_NGX_Parameter_Color, (ID3D11Resource*) color.t); p->Set(NVSDK_NGX_Parameter_Depth, (ID3D11Resource*) depth.t);
        p->Set(NVSDK_NGX_Parameter_MotionVectors, (ID3D11Resource*) mv.t); p->Set(NVSDK_NGX_Parameter_Output, (ID3D11Resource*) out.t);
        p->Set(NVSDK_NGX_Parameter_MV_Scale_X, 1.f); p->Set(NVSDK_NGX_Parameter_MV_Scale_Y, 1.f); p->Set(NVSDK_NGX_Parameter_Jitter_Offset_X, 0.f); p->Set(NVSDK_NGX_Parameter_Jitter_Offset_Y, 0.f);
        p->Set(NVSDK_NGX_Parameter_DLSS_Render_Subrect_Dimensions_Width, RW); p->Set(NVSDK_NGX_Parameter_DLSS_Render_Subrect_Dimensions_Height, RH);
        p->Set(NVSDK_NGX_Parameter_Reset, n == 0 ? 1 : 0); p->Set(NVSDK_NGX_Parameter_FrameTimeDeltaInMsec, (float) (1000 / fps));
        const auto r = D3D11_EvaluateFeature(c, h, p, nullptr); if (n == 0) printf("escalado: %x\n", (unsigned) r);
        ID3D11Texture2D* bb = nullptr; ok(sc->GetBuffer(0, IID_PPV_ARGS(&bb)), "imagen"); c->CopyResource(bb, out.t);
        ID3D11RenderTargetView* v = nullptr; ok(d->CreateRenderTargetView(bb, nullptr, &v), "vista final"); const D3D11_RECT hud { 1700, 900, 1880, 1040 }; const float verde[] { .1f, .8f, .2f, 1 }; c->ClearView(v, verde, &hud, 1); v->Release(); bb->Release();
        const HRESULT q = sc->Present(0, 0); if (FAILED(q)) { printf("motivo %lx\n", d->GetDeviceRemovedReason()); ok(q, "present"); }
        QueryPerformanceCounter(&now); if ((double) (now.QuadPart - t0.QuadPart) / fr.QuadPart > (n + 1) / fps) t0.QuadPart = now.QuadPart - (LONGLONG) ((n + 1) / fps * fr.QuadPart);
        do { QueryPerformanceCounter(&now); if ((n + 1) / fps - (double) (now.QuadPart - t0.QuadPart) / fr.QuadPart > .002) Sleep(1); } while ((double) (now.QuadPart - t0.QuadPart) / fr.QuadPart < (n + 1) / fps);
    }
    puts("fin bien");
    if (getenv("SALIDA")) { printf("al soltar: %lu\n", sc->Release()); Sleep(300); }
    TerminateProcess(GetCurrentProcess(), 0);
}
