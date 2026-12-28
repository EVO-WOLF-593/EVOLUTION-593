// EVOLUTION-593: pasa el suavizador por una imagen guardada:  suavizador ancho alto entrada.rgba salida.rgba nitidez(0..3) suavizar(0/1) [limpieza(0..1)]
#include <d3d11.h>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "../../OptiScaler/shaders/evo_smooth/precompile/EvoSmooth_Shader.h"
#pragma comment(lib, "d3d11.lib")
int main(int n, char** a)
{
    if (n < 7) return 1;
    const UINT w = atoi(a[1]), h = atoi(a[2]);
    std::vector<char> data(w * h * 4);
    FILE* f = nullptr;
    if (fopen_s(&f, a[3], "rb") || fread(data.data(), 1, data.size(), f) != data.size()) return 2;
    fclose(f);
    ID3D11Device* d; ID3D11DeviceContext* c;
    if (D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &d, nullptr, &c)) return 3;
    auto tex = [&](DXGI_FORMAT fmt, const void* init) {
        D3D11_TEXTURE2D_DESC t { w, h, 1, 1, fmt, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS };
        D3D11_SUBRESOURCE_DATA s { init, w * 4 }; ID3D11Texture2D* x = nullptr; d->CreateTexture2D(&t, init ? &s : nullptr, &x); return x; };
    ID3D11Texture2D* t[5] = { tex(DXGI_FORMAT_R8G8B8A8_UNORM, data.data()), tex(DXGI_FORMAT_R8G8B8A8_UNORM, nullptr), tex(DXGI_FORMAT_R16G16B16A16_FLOAT, nullptr), tex(DXGI_FORMAT_R8G8_UNORM, nullptr), tex(DXGI_FORMAT_R8G8B8A8_UNORM, nullptr) }; // imagen, limpia, nitida, bordes, final
    ID3D11ShaderResourceView* v[5]; ID3D11UnorderedAccessView* u[5];
    for (int i = 0; i < 5; i++) d->CreateShaderResourceView(t[i], nullptr, &v[i]), d->CreateUnorderedAccessView(t[i], nullptr, &u[i]);
    struct { int w, h; float sharp, threshold; UINT smooth, split, linear; float clean; } k { (int) w, (int) h, (float) atof(a[5]), 0.06f, (UINT) atoi(a[6]), 0, 0, n > 7 ? (float) atof(a[7]) : 0.35f };
    D3D11_BUFFER_DESC bd { sizeof(k), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER }; D3D11_SUBRESOURCE_DATA bs { &k };
    ID3D11Buffer* b; d->CreateBuffer(&bd, &bs, &b); c->CSSetConstantBuffers(0, 1, &b);
    D3D11_SAMPLER_DESC sd { D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, 0, 1, D3D11_COMPARISON_NEVER, {}, 0, D3D11_FLOAT32_MAX };
    ID3D11SamplerState* sm; d->CreateSamplerState(&sd, &sm); c->CSSetSamplers(0, 1, &sm);
    ID3D11ComputeShader* s[4];
    d->CreateComputeShader(EvoSmoothClean_cso, sizeof(EvoSmoothClean_cso), nullptr, &s[0]);
    d->CreateComputeShader(EvoSmoothSharp_cso, sizeof(EvoSmoothSharp_cso), nullptr, &s[1]);
    d->CreateComputeShader(EvoSmoothEdges_cso, sizeof(EvoSmoothEdges_cso), nullptr, &s[2]);
    d->CreateComputeShader(EvoSmoothSmooth_cso, sizeof(EvoSmoothSmooth_cso), nullptr, &s[3]);
    ID3D11Query *q0, *q1, *qd; D3D11_QUERY_DESC qa { D3D11_QUERY_TIMESTAMP }, qb { D3D11_QUERY_TIMESTAMP_DISJOINT };
    d->CreateQuery(&qa, &q0); d->CreateQuery(&qa, &q1); d->CreateQuery(&qb, &qd);
    for (int r = 0; r < 60; r++)
    {
        if (r == 10) c->Begin(qd), c->End(q0);
        for (int i = 0; i < 4; i++)
        {
            ID3D11ShaderResourceView* no[3] {}; ID3D11UnorderedAccessView* nu = nullptr;
            c->CSSetShaderResources(0, 3, no); c->CSSetUnorderedAccessViews(0, 1, &u[i + 1], nullptr);
            ID3D11ShaderResourceView* in[3] { v[i < 3 ? i : 2], i == 3 ? v[3] : nullptr, i == 3 ? v[0] : nullptr };
            c->CSSetShaderResources(0, 3, in); c->CSSetShader(s[i], nullptr, 0); c->Dispatch((w + 7) / 8, (h + 7) / 8, 1);
            c->CSSetUnorderedAccessViews(0, 1, &nu, nullptr);
        }
    }
    c->End(q1); c->End(qd);
    UINT64 t0, t1; D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj;
    while (c->GetData(qd, &dj, sizeof(dj), 0) != S_OK) {} while (c->GetData(q0, &t0, 8, 0) != S_OK) {} while (c->GetData(q1, &t1, 8, 0) != S_OK) {}
    printf("%.3f ms\n", (t1 - t0) * 1000.0 / dj.Frequency / 50);
    D3D11_TEXTURE2D_DESC td; t[4]->GetDesc(&td); td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* st; d->CreateTexture2D(&td, nullptr, &st); c->CopyResource(st, t[4]);
    D3D11_MAPPED_SUBRESOURCE m; c->Map(st, 0, D3D11_MAP_READ, 0, &m);
    fopen_s(&f, a[4], "wb"); for (UINT y = 0; y < h; y++) fwrite((char*) m.pData + y * m.RowPitch, 4, w, f); fclose(f);
}
