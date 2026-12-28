// Un juego de mentira de DirectX 12 SIN escalador y con MUCHOS dibujos por fotograma, para medir cuanto procesador anaden el mod y
// el buscador de profundidad: juego_dx12_dibujos.exe <dibujos> <segundos>. Escribe lo que tarda en dar las ordenes y el fotograma
#include <windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>
template <class T> static void ok(HRESULT h, T what) { if (FAILED(h)) { printf("FALLO %s %lx\n", what, h); TerminateProcess(GetCurrentProcess(), 1); } }
static const char* code = R"(
cbuffer O : register(b0) { float4 at; float4 tint; } cbuffer K : register(b1) { float t; float aspect; float2 pad; }
struct V { float4 p : SV_Position; float4 c : COLOR; };
V vs(uint i : SV_VertexID) { const float2 q[6] = { float2(0,0), float2(1,0), float2(0,1), float2(0,1), float2(1,0), float2(1,1) };
 float3 w = float3(at.x + sin(t * .5) * 4, at.y, at.z) + float3((q[i] - .5) * at.w, 0); V o; o.p = float4(w.x / aspect, w.y, .1, w.z); o.c = tint * (1 - q[i].y * .4); return o; }
float4 ps(V i) : SV_Target { return i.c; })";
int main(int argc, char** argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0); const int draws = argc > 1 ? atoi(argv[1]) : 4000; const double seconds = argc > 2 ? atof(argv[2]) : 10;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW wc {}; wc.lpfnWndProc = DefWindowProcW; wc.lpszClassName = L"dibujos"; wc.hInstance = GetModuleHandle(nullptr); RegisterClassW(&wc);
    HWND w = CreateWindowExW(WS_EX_TOPMOST, L"dibujos", L"prueba de dibujos", WS_POPUP | WS_VISIBLE, 0, 0, 1920, 1080, nullptr, nullptr, wc.hInstance, nullptr); SetForegroundWindow(w);
    IDXGIFactory4* f; ok(CreateDXGIFactory2(0, IID_PPV_ARGS(&f)), "factory"); IDXGIAdapter1* a; f->EnumAdapters1(0, &a);
    ID3D12Device* d; ok(D3D12CreateDevice(a, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&d)), "device");
    D3D12_COMMAND_QUEUE_DESC qd {}; ID3D12CommandQueue* q; ok(d->CreateCommandQueue(&qd, IID_PPV_ARGS(&q)), "cola");
    DXGI_SWAP_CHAIN_DESC1 sd {}; sd.Width = 1920; sd.Height = 1080; sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 3; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    IDXGISwapChain1* s1; ok(f->CreateSwapChainForHwnd(q, w, &sd, nullptr, nullptr, &s1), "swapchain"); IDXGISwapChain3* sc; ok(s1->QueryInterface(IID_PPV_ARGS(&sc)), "sc3");
    D3D12_DESCRIPTOR_HEAP_DESC hd { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 3 }; ID3D12DescriptorHeap *rh, *dh; d->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&rh)); hd = { D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1 }; d->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&dh));
    const UINT step = d->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    auto rtv = [&](UINT i) { auto h = rh->GetCPUDescriptorHandleForHeapStart(); h.ptr += SIZE_T(i) * step; return h; };
    ID3D12Resource* bb[3]; for (UINT i = 0; i < 3; i++) { ok(sc->GetBuffer(i, IID_PPV_ARGS(&bb[i])), "buffer"); d->CreateRenderTargetView(bb[i], nullptr, rtv(i)); }
    D3D12_HEAP_PROPERTIES hp { D3D12_HEAP_TYPE_DEFAULT }; D3D12_RESOURCE_DESC r {}; r.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; r.Width = 1920; r.Height = 1080; r.DepthOrArraySize = 1; r.MipLevels = 1; r.Format = DXGI_FORMAT_D32_FLOAT; r.SampleDesc.Count = 1; r.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    D3D12_CLEAR_VALUE cv { DXGI_FORMAT_D32_FLOAT }; ID3D12Resource* z; ok(d->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &r, D3D12_RESOURCE_STATE_DEPTH_WRITE, &cv, IID_PPV_ARGS(&z)), "profundidad"); const auto dsv = dh->GetCPUDescriptorHandleForHeapStart(); d->CreateDepthStencilView(z, nullptr, dsv);
    D3D12_ROOT_PARAMETER rp[2] {}; rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[1].Constants = { 1, 0, 4 };
    D3D12_ROOT_SIGNATURE_DESC rd { 2, rp, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE }; ID3DBlob *b, *e = nullptr, *vb, *pb; ok(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &b, &e), "firma"); ID3D12RootSignature* rs; ok(d->CreateRootSignature(0, b->GetBufferPointer(), b->GetBufferSize(), IID_PPV_ARGS(&rs)), "firma2");
    ok(D3DCompile(code, strlen(code), nullptr, nullptr, nullptr, "vs", "vs_5_0", 0, 0, &vb, &e), "vs"); ok(D3DCompile(code, strlen(code), nullptr, nullptr, nullptr, "ps", "ps_5_0", 0, 0, &pb, &e), "ps");
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd {}; pd.pRootSignature = rs; pd.VS = { vb->GetBufferPointer(), vb->GetBufferSize() }; pd.PS = { pb->GetBufferPointer(), pb->GetBufferSize() }; for (auto& t : pd.BlendState.RenderTarget) t.RenderTargetWriteMask = 15; pd.SampleMask = ~0u;
    pd.RasterizerState = { D3D12_FILL_MODE_SOLID, D3D12_CULL_MODE_NONE }; pd.RasterizerState.DepthClipEnable = TRUE; pd.DepthStencilState.DepthEnable = TRUE; pd.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL; pd.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_GREATER; pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; pd.NumRenderTargets = 1; pd.RTVFormats[0] = sd.Format; pd.DSVFormat = r.Format; pd.SampleDesc.Count = 1;
    ID3D12PipelineState* ps[2]; ok(d->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&ps[0])), "pso"); pd.RasterizerState.CullMode = D3D12_CULL_MODE_FRONT; pd.RasterizerState.FrontCounterClockwise = TRUE; pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE; ok(d->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&ps[1])), "pso2");
    hp.Type = D3D12_HEAP_TYPE_UPLOAD; r = {}; r.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; r.Width = UINT64(draws) * 256; r.Height = r.DepthOrArraySize = r.MipLevels = 1; r.SampleDesc.Count = 1; r.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ID3D12Resource* cb; ok(d->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &r, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&cb)), "datos"); char* m; cb->Map(0, nullptr, (void**) &m); srand(3); auto rnd = [] { return rand() / float(RAND_MAX); };
    for (int i = 0; i < draws; i++) { const float zz = 4 + rnd() * 60; const float v[8] { (rnd() * 2 - 1) * zz * 1.9f, (rnd() * 2 - 1) * zz, zz, .5f + rnd() * 1.5f, .2f + rnd() * .8f, .2f + rnd() * .8f, .2f + rnd() * .8f, 1 }; memcpy(m + i * 256, v, sizeof v); }
    ID3D12CommandAllocator* al[3]; for (auto& x : al) d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&x)); ID3D12GraphicsCommandList* c; ok(d->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, al[0], nullptr, IID_PPV_ARGS(&c)), "lista"); c->Close();
    ID3D12Fence* fe; d->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fe)); HANDLE ev = CreateEvent(nullptr, FALSE, FALSE, nullptr); UINT64 val[3] {}, next = 0;
    LARGE_INTEGER fr, t0, x, y, last; QueryPerformanceFrequency(&fr); QueryPerformanceCounter(&t0); last = t0; std::vector<double> rec, sub, pre, all;
    for (int n = 0;; n++)
    {
        MSG msg; while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessage(&msg);
        const int k = n % 3; if (fe->GetCompletedValue() < val[k]) { fe->SetEventOnCompletion(val[k], ev); WaitForSingleObject(ev, INFINITE); }
        QueryPerformanceCounter(&x); const double now = double(x.QuadPart - t0.QuadPart) / fr.QuadPart; if (now > seconds) break;
        const UINT i = sc->GetCurrentBackBufferIndex(); al[k]->Reset(); c->Reset(al[k], ps[0]);
        D3D12_RESOURCE_BARRIER ba {}; ba.Transition = { bb[i], 0, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET }; c->ResourceBarrier(1, &ba);
        const auto h = rtv(i); c->OMSetRenderTargets(1, &h, FALSE, &dsv); const float sky[] { .3f, .5f, .8f, 1 }; c->ClearRenderTargetView(h, sky, 0, nullptr); c->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 0, 0, 0, nullptr);
        const D3D12_VIEWPORT vp { 0, 0, 1920, 1080, 0, 1 }; const D3D12_RECT sr { 0, 0, 1920, 1080 }; c->RSSetViewports(1, &vp); c->RSSetScissorRects(1, &sr); c->SetGraphicsRootSignature(rs); c->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        const float kk[4] { (float) now, 16.f / 9 }; c->SetGraphicsRoot32BitConstants(1, 4, kk, 0); const auto base = cb->GetGPUVirtualAddress();
        for (int j = 0; j < draws; j++) { if (j % 8 == 0) c->SetPipelineState(ps[j / 8 & 1]); c->SetGraphicsRootConstantBufferView(0, base + UINT64(j) * 256); c->DrawInstanced(6, 1, 0, 0); }
        std::swap(ba.Transition.StateBefore, ba.Transition.StateAfter); c->ResourceBarrier(1, &ba); c->Close(); QueryPerformanceCounter(&y); const double tr = 1e3 * (y.QuadPart - x.QuadPart) / fr.QuadPart;
        ID3D12CommandList* l = c; q->ExecuteCommandLists(1, &l); QueryPerformanceCounter(&x); const double ts = 1e3 * (x.QuadPart - y.QuadPart) / fr.QuadPart; ok(sc->Present(0, DXGI_PRESENT_ALLOW_TEARING), "present"); QueryPerformanceCounter(&y); q->Signal(fe, ++next); val[k] = next;
        if (now > seconds / 2) { rec.push_back(tr); sub.push_back(ts); pre.push_back(1e3 * (y.QuadPart - x.QuadPart) / fr.QuadPart); all.push_back(1e3 * (y.QuadPart - last.QuadPart) / fr.QuadPart); } last = y;
    }
    auto med = [](std::vector<double> v, double p) { std::sort(v.begin(), v.end()); return v.empty() ? 0 : v[size_t(v.size() * p)]; };
    printf("%d dibujos: ordenes %.2f ms, entregar %.2f, presentar %.2f, fotograma %.2f (p99 %.2f)\n", draws, med(rec, .5), med(sub, .5), med(pre, .5), med(all, .5), med(all, .99)); TerminateProcess(GetCurrentProcess(), 0);
}
