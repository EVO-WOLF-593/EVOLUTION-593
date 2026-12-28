#include "pch.h"
#include "EvoSmooth_Dx12.h"

#include <Config.h>
#include <State.h>
#include <gpu_time/GpuTime_Dx12.h>
#include <misc/DeferredRelease.h>
#include <d3dx/d3dx12.h>
#include "precompile/EvoSmooth_Shader.h"

using Microsoft::WRL::ComPtr;

namespace EvoSmooth
{
static constexpr auto kRead = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
static constexpr auto kWrite = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

static void Move(ID3D12GraphicsCommandList* list, ID3D12Resource* resource, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to)
{
    if (from == to)
        return;
    const auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(resource, from, to);
    list->ResourceBarrier(1, &barrier);
}

// The graphics card can still be using it: let go of some frames later
template <typename T> static void Later(ComPtr<T>& object)
{
    if (T* raw = object.Detach(); raw != nullptr)
        DeferredRelease::Release(raw);
}

static bool Signature(ID3D12Device* device, ComPtr<ID3D12RootSignature>& signature)
{
    CD3DX12_DESCRIPTOR_RANGE ranges[2];
    ranges[0].Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 3, 0);
    ranges[1].Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0);
    CD3DX12_ROOT_PARAMETER parameters[2];
    parameters[0].InitAsConstants(sizeof(Constants) / 4, 0);
    parameters[1].InitAsDescriptorTable(2, ranges);
    const CD3DX12_STATIC_SAMPLER_DESC sampler(0, D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
                                              D3D12_TEXTURE_ADDRESS_MODE_CLAMP);
    const CD3DX12_ROOT_SIGNATURE_DESC desc(2, parameters, 1, &sampler);
    ComPtr<ID3DBlob> blob, error;
    return SUCCEEDED(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &error)) &&
           SUCCEEDED(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&signature)));
}

static bool Pipeline(ID3D12Device* device, ID3D12RootSignature* signature, D3D12_SHADER_BYTECODE code, ComPtr<ID3D12PipelineState>& pipeline)
{
    D3D12_COMPUTE_PIPELINE_STATE_DESC desc {};
    desc.pRootSignature = signature;
    desc.CS = code;
    return SUCCEEDED(device->CreateComputePipelineState(&desc, IID_PPV_ARGS(&pipeline)));
}

static bool Texture(ID3D12Device* device, UINT64 width, UINT height, DXGI_FORMAT format, bool written, ComPtr<ID3D12Resource>& texture)
{
    const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_DEFAULT);
    const auto desc = CD3DX12_RESOURCE_DESC::Tex2D(format, width, height, 1, 1, 1, 0,
                                                   written ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE);
    return SUCCEEDED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, kRead, nullptr, IID_PPV_ARGS(&texture)));
}

static bool Heap(ID3D12Device* device, UINT count, ComPtr<ID3D12DescriptorHeap>& heap)
{
    const D3D12_DESCRIPTOR_HEAP_DESC desc { D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, count, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE };
    return SUCCEEDED(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&heap)));
}

static void Bind(ID3D12GraphicsCommandList* list, ID3D12RootSignature* signature, ID3D12DescriptorHeap* heap, const Constants& constants)
{
    list->SetDescriptorHeaps(1, &heap);
    list->SetComputeRootSignature(signature);
    list->SetComputeRoot32BitConstants(0, sizeof(constants) / 4, &constants, 0);
}

// Writes the views of a heap one after the other
struct Views
{
    ID3D12Device* device;
    CD3DX12_CPU_DESCRIPTOR_HANDLE at;
    UINT step;

    Views(ID3D12Device* d, ID3D12DescriptorHeap* heap)
        : device(d), at(heap->GetCPUDescriptorHandleForHeapStart()), step(d->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV))
    {
    }
    void Read(ID3D12Resource* texture, DXGI_FORMAT format)
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC view { format, D3D12_SRV_DIMENSION_TEXTURE2D, D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING };
        view.Texture2D.MipLevels = 1;
        device->CreateShaderResourceView(texture, &view, at);
        at.Offset(step);
    }
    void Write(ID3D12Resource* texture, DXGI_FORMAT format)
    {
        const D3D12_UNORDERED_ACCESS_VIEW_DESC view { format, D3D12_UAV_DIMENSION_TEXTURE2D };
        device->CreateUnorderedAccessView(texture, nullptr, &view, at);
        at.Offset(step);
    }
};

// The passes over one image. Its textures are used again every frame: always from the same queue
class Passes
{
    ComPtr<ID3D12Device> _device;
    ComPtr<ID3D12RootSignature> _signature;
    ComPtr<ID3D12PipelineState> _pipelines[kPasses];
    ComPtr<ID3D12DescriptorHeap> _heap;
    ComPtr<ID3D12Resource> _original, _clean, _sharp, _edges, _result; // between frames all are in kRead
    UINT64 _width = 0;
    UINT _height = 0;
    DXGI_FORMAT _format = DXGI_FORMAT_UNKNOWN;
    bool _broken = false, _failed = false; // the device, this kind of image: not tried again every frame

    void Drop()
    {
        Later(_heap), Later(_original), Later(_clean), Later(_sharp), Later(_edges), Later(_result);
    }

  public:
    explicit Passes(ID3D12Device* device) : _device(device)
    {
        _broken = !Signature(device, _signature);
        const D3D12_SHADER_BYTECODE code[kPasses] { { EvoSmoothClean_cso, sizeof(EvoSmoothClean_cso) },
                                                    { EvoSmoothSharp_cso, sizeof(EvoSmoothSharp_cso) },
                                                    { EvoSmoothEdges_cso, sizeof(EvoSmoothEdges_cso) },
                                                    { EvoSmoothSmooth_cso, sizeof(EvoSmoothSmooth_cso) } };
        for (int i = 0; i < kPasses && !_broken; i++)
            _broken = !Pipeline(device, _signature.Get(), code[i], _pipelines[i]);
        LOG_INFO("EVOLUTION-593 smoothing DX12: {}", _broken ? "this device can't" : "ready");
    }

    ~Passes()
    {
        Drop();
        Later(_signature);
        for (auto& p : _pipelines)
            Later(p);
    }

    ID3D12Device* Device() const { return _device.Get(); }
    bool Broken() const { return _broken; }
    ID3D12Resource* Original() const { return _original.Get(); }
    ID3D12Resource* Result() const { return _result.Get(); }

    bool Prepare(const D3D12_RESOURCE_DESC& image)
    {
        if (_broken)
            return false;
        if (_width == image.Width && _height == image.Height && _format == image.Format)
            return !_failed;

        Drop();
        _width = image.Width, _height = image.Height, _format = image.Format;
        const auto [typeless, plain] = Formats(image.Format);
        D3D12_FEATURE_DATA_FORMAT_SUPPORT support { plain };
        const auto texture = [&](DXGI_FORMAT f, bool written, ComPtr<ID3D12Resource>& t)
        { return Texture(_device.Get(), _width, _height, f, written, t); };
        _failed = plain == DXGI_FORMAT_UNKNOWN || image.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || image.SampleDesc.Count > 1 ||
                  image.DepthOrArraySize > 1 || image.MipLevels > 1 ||
                  FAILED(_device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))) ||
                  (support.Support1 & D3D12_FORMAT_SUPPORT1_TYPED_UNORDERED_ACCESS_VIEW) == 0 || !texture(typeless, false, _original) ||
                  !texture(DXGI_FORMAT_R8G8_UNORM, true, _edges) || !texture(typeless, true, _clean) ||
                  !texture(DXGI_FORMAT_R16G16B16A16_FLOAT, true, _sharp) ||
                  !texture(typeless, true, _result) || !Heap(_device.Get(), kPasses * 4, _heap);
        LOG_INFO("EVOLUTION-593 smoothing DX12: image {}x{} format {} samples {}: {}", image.Width, image.Height, (int) image.Format,
                 image.SampleDesc.Count, _failed ? "not possible" : "ready");
        if (_failed)
            return false;

        Views views(_device.Get(), _heap.Get());
        constexpr auto kFine = DXGI_FORMAT_R16G16B16A16_FLOAT, kEdges = DXGI_FORMAT_R8G8_UNORM;
        ID3D12Resource* const reads[kPasses] { _original.Get(), _clean.Get(), _sharp.Get(), _sharp.Get() };
        ID3D12Resource* const outputs[kPasses] { _clean.Get(), _sharp.Get(), _edges.Get(), _result.Get() };
        const DXGI_FORMAT formats[kPasses] { plain, kFine, kEdges, plain };
        for (int i = 0; i < kPasses; i++)
        {
            views.Read(reads[i], i < 2 ? plain : kFine);
            views.Read(i == 3 ? _edges.Get() : nullptr, kEdges);
            views.Read(i == 3 ? _original.Get() : nullptr, plain);
            views.Write(outputs[i], formats[i]);
        }
        return true;
    }

    // image is left in the state it came in; the result in kRead
    void Record(ID3D12GraphicsCommandList* list, ID3D12Resource* image, D3D12_RESOURCE_STATES state)
    {
        Move(list, _original.Get(), kRead, D3D12_RESOURCE_STATE_COPY_DEST);
        Move(list, image, state, D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->CopyResource(_original.Get(), image);
        Move(list, image, D3D12_RESOURCE_STATE_COPY_SOURCE, state);
        Move(list, _original.Get(), D3D12_RESOURCE_STATE_COPY_DEST, kRead);

        Bind(list, _signature.Get(), _heap.Get(), Values((int32_t) _width, (int32_t) _height, _format));
        const UINT step = _device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        ID3D12Resource* const outputs[kPasses] { _clean.Get(), _sharp.Get(), _edges.Get(), _result.Get() };
        for (int i = 0; i < kPasses; i++)
        {
            Move(list, outputs[i], kRead, kWrite);
            list->SetPipelineState(_pipelines[i].Get());
            list->SetComputeRootDescriptorTable(1, CD3DX12_GPU_DESCRIPTOR_HANDLE(_heap->GetGPUDescriptorHandleForHeapStart(), i * 4, step));
            list->Dispatch((UINT) (_width + 7) / 8, (_height + 7) / 8, 1);
            Move(list, outputs[i], kWrite, kRead); // waits for the pass too
        }
    }
};

// The image without the HUD, one light pass: it takes the change already worked out for the finished image
class Follower
{
    ComPtr<ID3D12Device> _device;
    ComPtr<ID3D12RootSignature> _signature;
    ComPtr<ID3D12PipelineState> _pipeline;
    ComPtr<ID3D12DescriptorHeap> _heap;
    ComPtr<ID3D12Resource> _original, _result; // between frames in kRead
    ID3D12Resource* _madeFor = nullptr;        // the finished image's textures, only to notice that they changed
    D3D12_RESOURCE_DESC _image {};
    bool _broken = false, _failed = false;

    void Drop()
    {
        Later(_heap), Later(_original), Later(_result);
    }

  public:
    explicit Follower(ID3D12Device* device) : _device(device)
    {
        _broken = !Signature(device, _signature) ||
                  !Pipeline(device, _signature.Get(), { EvoSmoothFollow_cso, sizeof(EvoSmoothFollow_cso) }, _pipeline);
    }

    ~Follower()
    {
        Drop();
        Later(_signature), Later(_pipeline);
    }

    ID3D12Device* Device() const { return _device.Get(); }

    // nullptr when it can't be done
    ID3D12Resource* Record(ID3D12GraphicsCommandList* list, ID3D12Resource* image, D3D12_RESOURCE_STATES state, const Passes& screen)
    {
        const auto desc = image->GetDesc();
        const auto [typeless, plain] = Formats(desc.Format);
        if (_broken)
            return nullptr;
        if (_madeFor != screen.Result() || _image.Width != desc.Width || _image.Height != desc.Height || _image.Format != desc.Format)
        {
            Drop();
            _madeFor = screen.Result(), _image = desc;
            const auto finished = screen.Result()->GetDesc();
            _failed = finished.Width != desc.Width || finished.Height != desc.Height || finished.Format != typeless ||
                      desc.SampleDesc.Count > 1 || desc.DepthOrArraySize > 1 || desc.MipLevels > 1 ||
                      !Texture(_device.Get(), desc.Width, desc.Height, typeless, false, _original) ||
                      !Texture(_device.Get(), desc.Width, desc.Height, typeless, true, _result) || !Heap(_device.Get(), 4, _heap);
            if (!_failed)
            {
                Views views(_device.Get(), _heap.Get());
                views.Read(_original.Get(), plain), views.Read(screen.Original(), plain), views.Read(screen.Result(), plain);
                views.Write(_result.Get(), plain);
            }
            LOG_INFO("EVOLUTION-593 smoothing DX12: image without the HUD: {}", _failed ? "not possible" : "ready");
        }
        if (_failed)
            return nullptr;

        Move(list, _original.Get(), kRead, D3D12_RESOURCE_STATE_COPY_DEST);
        Move(list, image, state, D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->CopyResource(_original.Get(), image);
        Move(list, image, D3D12_RESOURCE_STATE_COPY_SOURCE, state);
        Move(list, _original.Get(), D3D12_RESOURCE_STATE_COPY_DEST, kRead);
        Bind(list, _signature.Get(), _heap.Get(), Values((int32_t) desc.Width, (int32_t) desc.Height, desc.Format));
        Move(list, _result.Get(), kRead, kWrite);
        list->SetPipelineState(_pipeline.Get());
        list->SetComputeRootDescriptorTable(1, _heap->GetGPUDescriptorHandleForHeapStart());
        list->Dispatch((UINT) (desc.Width + 7) / 8, (desc.Height + 7) / 8, 1);
        Move(list, _result.Get(), kWrite, kRead);
        return _result.Get();
    }
};

// The game's image, with command lists of its own
struct Screen
{
    static constexpr int kLists = 4;

    Passes passes;
    std::unique_ptr<GpuTime_Dx12> time;
    ComPtr<ID3D12CommandAllocator> allocators[kLists];
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    UINT64 used[kLists] = {}, last = 0;
    int slot = 0;
    bool ready = false;

    explicit Screen(ID3D12Device* device) : passes(device)
    {
        ready = !passes.Broken() && SUCCEEDED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
        for (auto& a : allocators)
            ready = ready && SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&a)));
        ready = ready &&
                SUCCEEDED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocators[0].Get(), nullptr, IID_PPV_ARGS(&list))) &&
                SUCCEEDED(list->Close());
        if (ready)
            time = std::make_unique<GpuTime_Dx12>(device);
    }

    ~Screen()
    {
        Later(list), Later(fence);
        for (auto& a : allocators)
            Later(a);
    }
};

static std::mutex _mutex; // frame generation can ask from a thread of its own
static std::unique_ptr<Screen> _screen;
static std::unique_ptr<Follower> _withoutHud;
static bool _smoothedNow = false; // the finished image of this frame is smoothed

void Apply(IDXGISwapChain* swapChain, ID3D12CommandQueue* queue)
{
    if (swapChain == nullptr || queue == nullptr || State::Instance().isShuttingDown)
        return;

    std::lock_guard lock(_mutex);
    _smoothedNow = false;
    if (!Wanted())
    {
        _screen.reset(), _withoutHud.reset(); // their memory goes back to the game
        return;
    }

    ComPtr<IDXGISwapChain3> chain;
    ComPtr<ID3D12Resource> image;
    ComPtr<ID3D12Device> device;
    if (queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT || FAILED(swapChain->QueryInterface(IID_PPV_ARGS(&chain))) ||
        FAILED(chain->GetBuffer(chain->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&image))) || FAILED(queue->GetDevice(IID_PPV_ARGS(&device))))
        return;
    const auto desc = image->GetDesc();
    if (desc.Width < 64 || desc.Height < 64)
        return;

    ScopedSkipHeapCapture skipHeapCapture {}; // not the game's: nobody has to look for its images here
    if (_screen == nullptr || _screen->passes.Device() != device.Get())
        _screen = std::make_unique<Screen>(device.Get());
    auto& s = *_screen;
    if (!s.ready)
    {
        state = "this graphics device can't run it";
        return;
    }
    if (!s.passes.Prepare(desc))
    {
        state = "this kind of image can't be smoothed";
        return;
    }

    // Four frames behind: that long the graphics card never is, but a list in use can't be written again
    if (s.fence->GetCompletedValue() < s.used[s.slot] && FAILED(s.fence->SetEventOnCompletion(s.used[s.slot], nullptr)))
        return;
    if (const auto ms = s.time->ReadGpuTime(queue); ms.has_value() && ms.value() < 50.0)
        gpuMs = gpuMs * 0.95 + ms.value() * 0.05;

    auto allocator = s.allocators[s.slot].Get();
    if (FAILED(allocator->Reset()) || FAILED(s.list->Reset(allocator, nullptr)))
        return;
    {
        ScopedGpuTime_Dx12 timed(s.time.get(), s.list.Get());
        s.passes.Record(s.list.Get(), image.Get(), D3D12_RESOURCE_STATE_PRESENT);
        Move(s.list.Get(), s.passes.Result(), kRead, D3D12_RESOURCE_STATE_COPY_SOURCE);
        Move(s.list.Get(), image.Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_DEST);
        s.list->CopyResource(image.Get(), s.passes.Result());
        Move(s.list.Get(), image.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PRESENT);
        Move(s.list.Get(), s.passes.Result(), D3D12_RESOURCE_STATE_COPY_SOURCE, kRead);
    }
    if (FAILED(s.list->Close()))
    {
        LOG_ERROR("EVOLUTION-593 smoothing DX12: the list didn't close");
        s.ready = false;
        return;
    }
    ID3D12CommandList* const lists[] { s.list.Get() };
    queue->ExecuteCommandLists(1, lists);
    if (SUCCEEDED(queue->Signal(s.fence.Get(), ++s.last)))
        s.used[s.slot] = s.last;
    s.slot = (s.slot + 1) % Screen::kLists;
    _smoothedNow = true;
    state = "";
}

ID3D12Resource* WithoutHud(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* image, D3D12_RESOURCE_STATES state)
{
    std::lock_guard lock(_mutex);
    ComPtr<ID3D12Device> device;
    // The finished image's textures are read: only on the game's own queue, where its next frame can't write them meanwhile
    if (!_smoothedNow || _screen == nullptr || cmdList->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT ||
        FAILED(cmdList->GetDevice(IID_PPV_ARGS(&device))) || device.Get() != _screen->passes.Device())
        return nullptr;

    ScopedSkipHeapCapture skipHeapCapture {};
    if (_withoutHud == nullptr || _withoutHud->Device() != device.Get())
        _withoutHud = std::make_unique<Follower>(device.Get());
    return _withoutHud->Record(cmdList, image, state, _screen->passes);
}
} // namespace EvoSmooth
