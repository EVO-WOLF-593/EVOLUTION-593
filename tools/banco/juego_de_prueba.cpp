// Se compila como witcher3.exe junto a dxgi.dll y las dll de AMD: juego_de_prueba.exe <fps> <segundos> [cambio de tamano cada n]
// Variables: CPU (ms), CARGA (copias 4K), TIRON (ms), BUF (2 o 3), IRREGULAR, SALIDA
// Un juego de mentira: escalado de AMD, profundidad, movimiento y un cuadrado que avanza siempre lo mismo
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <initializer_list>
#include "../../external/FidelityFX-SDK-v2/Kits/FidelityFX/api/include/dx12/ffx_api_dx12.h"
#include "../../external/FidelityFX-SDK-v2/Kits/FidelityFX/upscalers/include/ffx_upscale.h"
template <class T> static void ok(HRESULT h, T what) { if (FAILED(h)) { printf("FALLO %s %lx\n", what, h); fflush(stdout); TerminateProcess(GetCurrentProcess(), 1); } }
static ID3D12Device* d;
static ID3D12Resource* tex(DXGI_FORMAT f, UINT w, UINT h, D3D12_RESOURCE_FLAGS fl, D3D12_RESOURCE_STATES s)
{
    D3D12_HEAP_PROPERTIES hp { D3D12_HEAP_TYPE_DEFAULT }; D3D12_RESOURCE_DESC r {}; r.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; r.Width = w; r.Height = h; r.DepthOrArraySize = 1; r.MipLevels = 1; r.Format = f; r.SampleDesc.Count = 1; r.Flags = fl;
    ID3D12Resource* t = nullptr; ok(d->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &r, s, nullptr, IID_PPV_ARGS(&t)), "textura"); return t;
}
int main(int argc, char** argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    const double fps = argc > 1 ? atof(argv[1]) : 60, seconds = argc > 2 ? atof(argv[2]) : 8; const int resizeAt = argc > 3 ? atoi(argv[3]) : 0;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc {}; wc.lpfnWndProc = DefWindowProcW; wc.lpszClassName = L"mini"; wc.hInstance = GetModuleHandle(nullptr); RegisterClassW(&wc);
    HWND w = CreateWindowExW(WS_EX_TOPMOST, L"mini", L"prueba", WS_POPUP | WS_VISIBLE, 0, 0, 1920, 1080, nullptr, nullptr, wc.hInstance, nullptr);
    if (getenv("CAPA")) { ID3D12Debug* dbg; if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&dbg)))) { dbg->EnableDebugLayer(); puts("capa de depuracion activa"); } }
    IDXGIFactory4* f = nullptr; ok(CreateDXGIFactory2(0, IID_PPV_ARGS(&f)), "factory");
    IDXGIAdapter1* a = nullptr; f->EnumAdapters1(0, &a);
    ok(D3D12CreateDevice(a, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&d)), "device");
    D3D12_COMMAND_QUEUE_DESC q {}; ID3D12CommandQueue* queue; d->CreateCommandQueue(&q, IID_PPV_ARGS(&queue));
    DXGI_SWAP_CHAIN_DESC1 sd {}; sd.Width = 1920; sd.Height = 1080; sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = getenv("BUF") ? atoi(getenv("BUF")) : 3; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING; SetForegroundWindow(w);
    IDXGISwapChain1* sc1 = nullptr; ok(f->CreateSwapChainForHwnd(queue, w, &sd, nullptr, nullptr, &sc1), "swapchain");
    IDXGISwapChain3* sc; ok(sc1->QueryInterface(IID_PPV_ARGS(&sc)), "sc3");
    const UINT RW = 1280, RH = 720;
    const auto RT = D3D12_RESOURCE_STATE_RENDER_TARGET, RD = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, UA = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    ID3D12Resource *color = tex(DXGI_FORMAT_R16G16B16A16_FLOAT, RW, RH, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, RD), *depth = tex(DXGI_FORMAT_R32_FLOAT, RW, RH, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, RD),
                   *mv = tex(DXGI_FORMAT_R16G16_FLOAT, RW, RH, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, RD), *out = tex(DXGI_FORMAT_R8G8B8A8_UNORM, 1920, 1080, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, UA);
    D3D12_DESCRIPTOR_HEAP_DESC hd { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 8 }; ID3D12DescriptorHeap* heap; d->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&heap));
    const UINT inc = d->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    auto rtv = [&](int i) { auto h = heap->GetCPUDescriptorHandleForHeapStart(); h.ptr += (SIZE_T) i * inc; return h; };
    d->CreateRenderTargetView(color, nullptr, rtv(0)); d->CreateRenderTargetView(depth, nullptr, rtv(1)); d->CreateRenderTargetView(mv, nullptr, rtv(2));
    ID3D12CommandAllocator* al[3]; for (auto& x : al) d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&x));
    ID3D12GraphicsCommandList* l; d->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, al[0], nullptr, IID_PPV_ARGS(&l)); l->Close();
    ID3D12Fence* fence; d->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)); UINT64 fv[3] {}, next = 0; HANDLE ev = CreateEvent(0, 0, 0, 0);

    HMODULE m = LoadLibraryA("amd_fidelityfx_loader_dx12.dll"); if (!m) m = LoadLibraryA("amd_fidelityfx_upscaler_dx12.dll");
    auto create = (PfnFfxCreateContext) GetProcAddress(m, "ffxCreateContext"); auto dispatch = (PfnFfxDispatch) GetProcAddress(m, "ffxDispatch");
    ffxCreateBackendDX12Desc be {}; be.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12; be.device = d;
    ffxCreateContextDescUpscale cu {}; cu.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE; cu.header.pNext = &be.header; cu.maxRenderSize = { RW, RH }; cu.maxUpscaleSize = { 1920, 1080 }; cu.flags = FFX_UPSCALE_ENABLE_AUTO_EXPOSURE | FFX_UPSCALE_ENABLE_DEPTH_INVERTED;
    ffxContext ctx = nullptr; printf("escalador: %d\n", (int) create(&ctx, &cu.header, nullptr));
    LARGE_INTEGER fr, t0, now; QueryPerformanceFrequency(&fr); QueryPerformanceCounter(&t0); timeBeginPeriod(1);
    const int total = (int) (fps * seconds);
    const int carga = getenv("CARGA") ? atoi(getenv("CARGA")) : 0, tiron = getenv("TIRON") ? atoi(getenv("TIRON")) : 0; const double cpu = getenv("CPU") ? atof(getenv("CPU")) : 0; static double ft[20000]; LARGE_INTEGER ult = t0; // carga de la grafica (escalados de mas), un tiron cada 150 fotogramas (ms), trabajo del procesador (ms)
    for (int n = 0; n < total; n++)
    {
        MSG msg; while (PeekMessage(&msg, 0, 0, 0, PM_REMOVE)) DispatchMessage(&msg);
        if (resizeAt && n && n % resizeAt == 0) // como al cambiar las opciones de video
        {
            queue->Signal(fence, ++next); fence->SetEventOnCompletion(next, ev); WaitForSingleObject(ev, INFINITE);
            const HRESULT h = sc->ResizeBuffers(sd.BufferCount, 1920, 1080, DXGI_FORMAT_R8G8B8A8_UNORM, sd.Flags); printf("cambio de tamano en %d: %lx\n", n, h);
        }
        if (getenv("REHACER") && n == total / 2)
        {
            queue->Signal(fence, ++next); fence->SetEventOnCompletion(next, ev); WaitForSingleObject(ev, INFINITE);
            const ULONG r1 = sc1->Release(), r2 = sc->Release(); sc1 = nullptr;
            const HRESULT h = f->CreateSwapChainForHwnd(queue, w, &sd, nullptr, nullptr, &sc1); printf("rehecho: quedaban %lu %lu, nuevo %lx\n", r1, r2, h); ok(h, "rehacer"); sc1->QueryInterface(IID_PPV_ARGS(&sc));
        }
        if (getenv("MENU") && (n == 240 || n == 243)) keybd_event(VK_INSERT, (BYTE) MapVirtualKey(VK_INSERT, 0), KEYEVENTF_EXTENDEDKEY | (n == 243 ? KEYEVENTF_KEYUP : 0), 0);
        const int k = n % 3;
        if (fence->GetCompletedValue() < fv[k]) { fence->SetEventOnCompletion(fv[k], ev); WaitForSingleObject(ev, INFINITE); }
        al[k]->Reset(); l->Reset(al[k], nullptr);
        auto bar = [&](ID3D12Resource* r, D3D12_RESOURCE_STATES x, D3D12_RESOURCE_STATES y) { D3D12_RESOURCE_BARRIER b {}; b.Transition = { r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, x, y }; l->ResourceBarrier(1, &b); };
        for (auto r : { color, depth, mv }) bar(r, RD, RT);
        const LONG x = 60 + (n % 100) * 10; D3D12_RECT box { x, 240, x + 120, 420 };
        const float gris[] { .2f, .2f, .25f, 1 }, lejos[] { .01f, 0, 0, 0 }, cerca[] { .05f, 0, 0, 0 }, nada[] { 0, 0, 0, 0 }, vel[] { n % 100 ? -10.f : 990.f, 0, 0, 0 };
        l->ClearRenderTargetView(rtv(0), gris, 0, nullptr); l->ClearRenderTargetView(rtv(1), lejos, 0, nullptr); l->ClearRenderTargetView(rtv(2), nada, 0, nullptr);
        { // textura: fondo quieto y cuadrado, los dos a cuadritos de tonos al azar
            static D3D12_RECT fondo[6][600]; static int nf[6]; static bool hecho = false;
            if (!hecho) { hecho = true; srand(5); for (int yy = 0; yy < 720; yy += 24) for (int xx = 0; xx < 1280; xx += 24) { int t = rand() % 6; if (nf[t] < 600) fondo[t][nf[t]++] = { xx, yy, xx + 24 > 1280 ? 1280 : xx + 24, yy + 24 }; } }
            for (int t = 0; t < 6; t++) { const float c[] { .10f + .04f * t, .12f + .035f * t, .1f + .03f * t, 1 }; for (int i = 0; i < nf[t]; i += 32) l->ClearRenderTargetView(rtv(0), c, nf[t] - i < 32 ? nf[t] - i : 32, fondo[t] + i); }
            D3D12_RECT celda[6][200]; int nc[6] {}; srand(9);
            for (int yy = 0; yy < 180; yy += 15) for (int xx = 0; xx < 120; xx += 15) { int t = rand() % 6; celda[t][nc[t]++] = { x + xx, 240 + yy, x + xx + 15, 255 + yy }; }
            for (int t = 0; t < 6; t++) { const float c[] { .65f + .06f * t, .62f + .06f * t, .6f + .05f * t, 1 }; l->ClearRenderTargetView(rtv(0), c, nc[t], celda[t]); }
        } l->ClearRenderTargetView(rtv(1), cerca, 1, &box); l->ClearRenderTargetView(rtv(2), vel, 1, &box);
        for (auto r : { color, depth, mv }) bar(r, RT, RD);
        ffxDispatchDescUpscale u {}; u.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE; u.commandList = l;
        u.color = ffxApiGetResourceDX12(color, FFX_API_RESOURCE_STATE_COMPUTE_READ); u.depth = ffxApiGetResourceDX12(depth, FFX_API_RESOURCE_STATE_COMPUTE_READ); u.motionVectors = ffxApiGetResourceDX12(mv, FFX_API_RESOURCE_STATE_COMPUTE_READ);
        u.output = ffxApiGetResourceDX12(out, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS); u.motionVectorScale = { 1, 1 }; u.renderSize = { RW, RH }; u.upscaleSize = { 1920, 1080 }; u.frameTimeDelta = (float) (1000 / fps); u.preExposure = 1; u.cameraNear = .1f; u.cameraFar = 1000; u.cameraFovAngleVertical = 1; u.viewSpaceToMetersFactor = 1; u.reset = n == 0;
        const int r = (int) dispatch(&ctx, &u.header); if (n == 0) printf("escalado: %d\n", r);
        { static ID3D12Resource *pa = nullptr, *pb = nullptr; if (carga && !pa) { pa = tex(DXGI_FORMAT_R16G16B16A16_FLOAT, 3840, 2160, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_SOURCE); pb = tex(DXGI_FORMAT_R16G16B16A16_FLOAT, 3840, 2160, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST); }
          for (int q = 0; q < carga; q++) l->CopyResource(pb, pa); } // no otro escalado: cada uno cuenta como un fotograma nuevo y el generador empieza de cero
        ID3D12Resource* bb; sc->GetBuffer(sc->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&bb));
        bar(out, UA, D3D12_RESOURCE_STATE_COPY_SOURCE); bar(bb, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_DEST); l->CopyResource(bb, out); bar(out, D3D12_RESOURCE_STATE_COPY_SOURCE, UA);
        bar(bb, D3D12_RESOURCE_STATE_COPY_DEST, RT); d->CreateRenderTargetView(bb, nullptr, rtv(4 + k)); D3D12_RECT hud { 1700, 900, 1880, 1040 }; const float verde[] { .1f, .8f, .2f, 1 }; l->ClearRenderTargetView(rtv(4 + k), verde, 1, &hud);
        bar(bb, RT, D3D12_RESOURCE_STATE_PRESENT); l->Close(); ID3D12CommandList* ls[] { l }; queue->ExecuteCommandLists(1, ls); bb->Release();
        const HRESULT p = sc->Present(0, DXGI_PRESENT_ALLOW_TEARING); if (FAILED(p)) ok(d->GetDeviceRemovedReason(), "present");
        queue->Signal(fence, fv[k] = ++next);
        { QueryPerformanceCounter(&now); if (n < 20000) ft[n] = 1000.0 * (now.QuadPart - ult.QuadPart) / fr.QuadPart; ult = now; }
        if (cpu > 0 || (tiron && n % 150 == 149)) { LARGE_INTEGER c0, c1; QueryPerformanceCounter(&c0); const double w = cpu + (tiron && n % 150 == 149 ? tiron : 0); do QueryPerformanceCounter(&c1); while (1000.0 * (c1.QuadPart - c0.QuadPart) / fr.QuadPart < w); }
        QueryPerformanceCounter(&now); if ((double) (now.QuadPart - t0.QuadPart) / fr.QuadPart > (n + 1) / fps) t0.QuadPart = now.QuadPart - (LONGLONG) ((n + 1) / fps * fr.QuadPart);
        if (getenv("IRREGULAR")) t0.QuadPart += (LONGLONG) ((rand() % 13 - 6) / 1000.0 * fr.QuadPart);
        do { QueryPerformanceCounter(&now); if ((n + 1) / fps - (double) (now.QuadPart - t0.QuadPart) / fr.QuadPart > .002) Sleep(1); } while ((double) (now.QuadPart - t0.QuadPart) / fr.QuadPart < (n + 1) / fps);
    }
    { double g[6] {}; int c[6] {}; for (int n = 300; n < total && n < 20000; n++) { const int k = n % 150; const int b = k == 0 ? 0 : k <= 5 ? 1 : k <= 10 ? 2 : k <= 20 ? 3 : k <= 40 ? 4 : 5; g[b] += ft[n]; c[b]++; }
      printf("ms por fotograma real: tiron %.1f | 1-5: %.1f | 6-10: %.1f | 11-20: %.1f | 21-40: %.1f | resto %.1f\n", g[0]/c[0], g[1]/c[1], g[2]/c[2], g[3]/c[3], g[4]/c[4], g[5]/c[5]); }
    QueryPerformanceCounter(&now); printf("reales por segundo: %.1f\nfin bien\n", total / ((double) (now.QuadPart - t0.QuadPart) / fr.QuadPart));
    ID3D12InfoQueue* iq; if (getenv("CAPA") && SUCCEEDED(d->QueryInterface(IID_PPV_ARGS(&iq))))
    {
        int seen[64], ns = 0; const UINT64 c = iq->GetNumStoredMessages(); printf("avisos guardados %llu\n", c);
        for (UINT64 i = 0; i < c; i++) { SIZE_T z = 0; iq->GetMessage(i, nullptr, &z); auto m = (D3D12_MESSAGE*) malloc(z); iq->GetMessage(i, m, &z);
            bool dup = false; for (int j = 0; j < ns; j++) dup |= seen[j] == m->ID; if (!dup && ns < 64 && m->Severity <= D3D12_MESSAGE_SEVERITY_ERROR) { seen[ns++] = m->ID; printf("CAPA %d/%d: %.420s\n", m->Severity, m->ID, m->pDescription); } free(m); }
    }
    if (getenv("SALIDA")) { queue->Signal(fence, ++next); fence->SetEventOnCompletion(next, ev); WaitForSingleObject(ev, INFINITE); sc1->Release(); printf("al soltar: %lu\n", sc->Release()); Sleep(300); }
    TerminateProcess(GetCurrentProcess(), 0);
}
