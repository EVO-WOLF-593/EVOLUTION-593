#include "pch.h"
#include "EvoVkBridge.h"

#include <Config.h>
#include <State.h>
#include <hooks/Dxgi_Hooks.h>
#include <hooks/Vulkan_Hooks.h>
#include <misc/EvoFluidez.h>
#include <proxies/DXGI_Proxy.h>
#include <with_dx12/with_dx12.h>

#include <dxgi1_6.h>
#include <magic_enum.hpp>

using Microsoft::WRL::ComPtr;

static constexpr uint64_t kPatience = 5'000'000'000; // ns, for a graphics card that stopped answering

static DXGI_FORMAT ToDxgi(VkFormat format)
{
    switch (format)
    {
    case VK_FORMAT_R8G8B8A8_UNORM:
    case VK_FORMAT_A8B8G8R8_UNORM_PACK32:
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case VK_FORMAT_B8G8R8A8_UNORM:
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
        return DXGI_FORMAT_R10G10B10A2_UNORM;
    case VK_FORMAT_B10G11R11_UFLOAT_PACK32:
        return DXGI_FORMAT_R11G11B10_FLOAT;
    case VK_FORMAT_R16G16B16A16_SFLOAT:
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case VK_FORMAT_R16G16B16A16_UNORM:
        return DXGI_FORMAT_R16G16B16A16_UNORM;
    case VK_FORMAT_R32G32B32A32_SFLOAT:
        return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case VK_FORMAT_R16G16_SFLOAT:
        return DXGI_FORMAT_R16G16_FLOAT;
    case VK_FORMAT_R32G32_SFLOAT:
        return DXGI_FORMAT_R32G32_FLOAT;
    case VK_FORMAT_R32_SFLOAT:
        return DXGI_FORMAT_R32_FLOAT;
    default:
        return DXGI_FORMAT_UNKNOWN;
    }
}

// Formats DXGI can show
static bool CanShow(DXGI_FORMAT format)
{
    return format == DXGI_FORMAT_R8G8B8A8_UNORM || format == DXGI_FORMAT_B8G8R8A8_UNORM ||
           format == DXGI_FORMAT_R10G10B10A2_UNORM || format == DXGI_FORMAT_R16G16B16A16_FLOAT;
}

static std::optional<DXGI_COLOR_SPACE_TYPE> ToDxgi(VkColorSpaceKHR space)
{
    switch (space)
    {
    case VK_COLOR_SPACE_SRGB_NONLINEAR_KHR:
        return DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
    case VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT:
        return DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;
    case VK_COLOR_SPACE_HDR10_ST2084_EXT:
        return DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
    default:
        return std::nullopt;
    }
}

static uint32_t LocalMemory(VkPhysicalDevice physicalDevice, uint32_t allowed)
{
    VkPhysicalDeviceMemoryProperties properties {};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice, &properties);

    for (uint32_t i = 0; i < properties.memoryTypeCount; i++)
    {
        if ((allowed & (1u << i)) && (properties.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
            return i;
    }

    return UINT32_MAX;
}

// The hooks mark everything done while the game makes its swapchain as Vulkan's own, ours is a DirectX 12 one
struct NotVulkans
{
    bool was = std::exchange(State::Instance().vulkanCreatingSC, false);
    ~NotVulkans() { State::Instance().vulkanCreatingSC = was; }
};

EvoVkBridge::EvoVkBridge()
{
    // Tells the game an image is free without touching its queues, which it may be using from another thread
    _extraQueues.push_back({ VK_QUEUE_TRANSFER_BIT });
}

EvoVkBridge::~EvoVkBridge() { _noting = nullptr; }

EvoVkBridge* EvoVkBridge::Current()
{
    auto bridge = dynamic_cast<EvoVkBridge*>(State::Instance().currentVkFG);
    return bridge != nullptr && bridge->_current != nullptr ? bridge : nullptr;
}

IFGFeature_Dx12* EvoVkBridge::Dx12() const { return State::Instance().currentFG; }

IFGFeature* EvoVkBridge::Generator()
{
    if (auto fg = Dx12(); fg != nullptr)
        return fg;

    return this;
}

void EvoVkBridge::Follow()
{
    auto fg = Dx12();
    if (fg == nullptr)
    {
        _isActive = false;
        return;
    }

    _isActive = fg->IsActive();
    _waitingNewFrameData = false;
    _frameCount = fg->FrameCount();
    _targetFrame = fg->IsPaused() ? _frameCount : 0;
    _lastDispatchedFrame = _frameCount;
}

void EvoVkBridge::FollowNewFrame(VkCommandBuffer commands, uint64_t size)
{
    Follow();

    {
        std::scoped_lock lock(_recordMutex);

        // Another generator, counting from the beginning
        if (_frameCount <= _newest)
        {
            _recorded.clear();
            _arrived.clear();
            _submitted = _sentFrame = _seen = 0;
        }

        _newest = _frameCount;
        std::erase_if(_recorded, [this](const auto& one) { return one.second.back().frame + 8 < _newest; });
        _recorded[commands].push_back({ _newest, size });
        _noting = this;
    }

    const auto index = GetIndex();
    _resourceReady[index].clear();
    _noHudless[index] = _noUi[index] = _noDistortionField[index] = true;
    NewFrame();
}

void EvoVkBridge::Submitted(VkCommandBuffer commands)
{
    auto bridge = _noting.load();
    if (bridge == nullptr)
        return;

    std::scoped_lock lock(bridge->_recordMutex);
    if (const auto it = bridge->_recorded.find(commands); it != bridge->_recorded.end())
    {
        bridge->_seen = std::max(bridge->_seen, it->second.back().frame);
        if (bridge->_arrived.size() > 64) // nothing is being shown
            bridge->_arrived.clear();
        bridge->_arrived.insert(bridge->_arrived.end(), it->second.begin(), it->second.end());
        bridge->_recorded.erase(it);
    }
}

void EvoVkBridge::Executed(VkCommandBuffer primary, VkCommandBuffer secondary)
{
    auto bridge = _noting.load();
    if (bridge == nullptr)
        return;

    std::scoped_lock lock(bridge->_recordMutex);
    if (const auto it = bridge->_recorded.find(secondary); it != bridge->_recorded.end())
    {
        const auto uses = std::move(it->second);
        bridge->_recorded.erase(it);
        auto& all = bridge->_recorded[primary];
        all.insert(all.end(), uses.begin(), uses.end());
    }
}

UINT64 EvoVkBridge::PresentedFrame()
{
    std::scoped_lock lock(_recordMutex);

    // Some games use the upscaler more than once in a frame: the one that makes the most pixels is the picture, the last of them
    // if they are equal
    if (!_arrived.empty())
    {
        Use best {};
        for (const auto& use : _arrived)
            if (use.frame > _submitted && (use.size > best.size || (use.size == best.size && use.frame > best.frame)))
                best = use;
        if (best.frame > 0)
            _submitted = best.frame;
        EvoFluidez::Extra += (uint32_t) _arrived.size() - 1;
        _arrived.clear();
    }

    // Sent in a way that isn't seen
    if (_newest > _seen + 3)
    {
        static std::once_flag told;
        std::call_once(told, [] { LOG_WARN("EVOLUTION-593: the game's frames aren't seen when sent, using the last one started"); });
        EvoFluidez::Unseen++;
        return _newest;
    }

    if (_newest > _seen)
        EvoFluidez::Ahead++;
    return _submitted;
}

void EvoVkBridge::EvaluateState(FG_Constants& fgConstants)
{
    if (auto fg = Dx12(); fg != nullptr && _dx != nullptr)
        fg->EvaluateState(_real.Get(), fgConstants);

    Follow();
}

// ---- the game's device

void EvoVkBridge::PrepareDevice(VkPhysicalDevice physicalDevice, VkDeviceCreateInfo& createInfo)
{
    _gameQueues.clear();
    for (uint32_t i = 0; i < createInfo.queueCreateInfoCount; i++)
    {
        const auto& info = createInfo.pQueueCreateInfos[i];
        if (info.flags == 0)
            _gameQueues.emplace_back(info.queueFamilyIndex, info.queueCount);
    }

    IFGFeature_Vk::PrepareDevice(physicalDevice, createInfo);
}

void EvoVkBridge::OnDeviceCreated(VkDevice device)
{
    IFGFeature_Vk::OnDeviceCreated(device);

    _families.clear();
    for (const auto& [family, count] : _gameQueues)
    {
        for (uint32_t i = 0; i < count; i++)
        {
            VkQueue queue = VK_NULL_HANDLE;
            vkGetDeviceQueue(device, family, i, &queue);
            _families[queue] = family;
        }
    }

    _handleProperties = (PFN_vkGetMemoryWin32HandlePropertiesKHR) VulkanHooks::GetDeviceProcAddr(
        device, "vkGetMemoryWin32HandlePropertiesKHR");
    _importSemaphore = (PFN_vkImportSemaphoreWin32HandleKHR) VulkanHooks::GetDeviceProcAddr(
        device, "vkImportSemaphoreWin32HandleKHR");
}

void EvoVkBridge::ReleaseDevice(VkDevice device)
{
    if (device != _device || device == VK_NULL_HANDLE)
        return;

    std::scoped_lock lock(_mutex);
    vkDeviceWaitIdle(device);
    WaitForDx12(_toVk.value);

    for (auto& chain : _chains)
        FreeChain(*chain);
    {
        std::unique_lock list(_listMutex);
        _chains.clear();
    }
    _current = nullptr;
    _swapchain = VK_NULL_HANDLE;

    for (auto& spare : _spares)
        FreeShared(spare);
    _spares.clear();

    for (auto& frame : _inputs)
    {
        for (auto& input : frame)
            FreeShared(input);
    }

    for (auto& frame : _copies)
    {
        for (auto& copy : frame)
            DestroyCopy(copy);
    }

    for (auto& frame : _flipped)
    {
        for (auto& copy : frame)
            DestroyCopy(copy);
    }

    for (auto& frame : _frameResources)
        frame.clear();

    _depthCopy.reset();
    CloseLink(_toDx);
    CloseLink(_toVk);
    _device = VK_NULL_HANDLE;
    _isActive = false;
}

// ---- DirectX 12

bool EvoVkBridge::OpenDx12()
{
    if (_dx != nullptr)
        return true;

    VkPhysicalDeviceIDProperties id { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES };
    VkPhysicalDeviceProperties2 properties { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &id };
    vkGetPhysicalDeviceProperties2(_physicalDevice, &properties);

    if (!id.deviceLUIDValid)
    {
        LOG_ERROR("EVOLUTION-593: Windows doesn't know the game's graphics card");
        return false;
    }

    LUID luid {};
    memcpy(&luid, id.deviceLUID, sizeof(luid));

    // Shared memory only works between two devices of the same card
    auto device = WithDx12::GetD3D12Device();
    if (device == nullptr)
    {
        ScopedSkipSpoofingThread skipSpoofing {};
        ComPtr<IDXGIFactory4> factory;
        ComPtr<IDXGIAdapter> adapter;

        const auto create = DxgiProxy::Module() != nullptr ? DxgiProxy::CreateDxgiFactory2_() : nullptr;
        ComPtr<IDXGIFactory2> factory2;
        const HRESULT made = create != nullptr ? create(0, __uuidof(IDXGIFactory2), &factory2) : CreateDXGIFactory2(0, IID_PPV_ARGS(&factory2));

        if (FAILED(made) || FAILED(factory2.As(&factory)) || FAILED(factory->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter))))
        {
            LOG_ERROR("EVOLUTION-593: the game's graphics card isn't in DXGI");
            return false;
        }

        device = WithDx12::RequestD3D12Device(D3D_FEATURE_LEVEL_12_0, adapter.Get());
    }

    if (device == nullptr || WithDx12::GetD3D12CommandQueue() == nullptr)
    {
        LOG_ERROR("EVOLUTION-593: no DirectX 12 device");
        return false;
    }

    const auto dxLuid = device->GetAdapterLuid();
    if (memcmp(&dxLuid, &luid, sizeof(luid)) != 0)
    {
        LOG_ERROR("EVOLUTION-593: DirectX 12 is on another graphics card than the game");
        return false;
    }

    for (auto& allocator : _allocators)
    {
        if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator))))
            return false;
    }

    if (FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, _allocators[0].Get(), nullptr, IID_PPV_ARGS(&_list))))
        return false;

    _list->Close();
    _event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    _dx = device;

    // With ReShade above, the generator gets the real queue: what is recorded for it has to be made by the real device
    ComPtr<IUnknown> original;
    original.Attach(Util::GetReShadeOriginal(device));
    if (original == nullptr || FAILED(original.As(&_real)))
        _real = device;
    _queue = WithDx12::GetD3D12CommandQueue();
    return true;
}

bool EvoVkBridge::OpenLink(Link& link)
{
    if (link.semaphore != VK_NULL_HANDLE)
        return true;

    link.value = 0;
    HANDLE handle = nullptr;
    if (FAILED(_dx->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(link.fence.ReleaseAndGetAddressOf()))) ||
        FAILED(_dx->CreateSharedHandle(link.fence.Get(), nullptr, GENERIC_ALL, nullptr, &handle)))
    {
        LOG_ERROR("EVOLUTION-593: can't make the shared fence");
        return false;
    }

    VkSemaphoreTypeCreateInfo type { VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO };
    type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    VkSemaphoreCreateInfo info { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &type };
    auto result = vkCreateSemaphore(_device, &info, nullptr, &link.semaphore);

    if (result == VK_SUCCESS)
    {
        VkImportSemaphoreWin32HandleInfoKHR import { VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_WIN32_HANDLE_INFO_KHR };
        import.semaphore = link.semaphore;
        import.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_D3D12_FENCE_BIT;
        import.handle = handle;
        result = _importSemaphore(_device, &import);
    }

    CloseHandle(handle);

    if (result != VK_SUCCESS)
    {
        LOG_ERROR("EVOLUTION-593: Vulkan doesn't take the shared fence: {}", magic_enum::enum_name(result));
        CloseLink(link);
        return false;
    }

    return true;
}

void EvoVkBridge::CloseLink(Link& link)
{
    if (link.semaphore != VK_NULL_HANDLE)
        vkDestroySemaphore(_device, link.semaphore, nullptr);

    link = {};
}

bool EvoVkBridge::WaitForDx12(uint64_t value)
{
    if (_toVk.fence == nullptr || _toVk.fence->GetCompletedValue() >= value)
        return true;

    if (FAILED(_toVk.fence->SetEventOnCompletion(value, _event)) ||
        WaitForSingleObject(_event, (DWORD) (kPatience / 1'000'000)) != WAIT_OBJECT_0)
    {
        LOG_ERROR("EVOLUTION-593: DirectX 12 didn't finish, {} of {}", _toVk.fence->GetCompletedValue(), value);
        return false;
    }

    return true;
}

void EvoVkBridge::WaitForEverything()
{
    for (auto& chain : _chains)
    {
        for (auto& slot : chain->slots)
        {
            if (slot.copied != VK_NULL_HANDLE)
                vkWaitForFences(_device, 1, &slot.copied, VK_TRUE, kPatience);
        }
    }

    WaitForDx12(_toVk.value);
}

bool EvoVkBridge::Show(HWND window, const VkSwapchainCreateInfoKHR& info, DXGI_FORMAT format)
{
    auto& state = State::Instance();
    const UINT count = std::clamp(info.minImageCount, 2u, 4u);
    const auto space = ToDxgi(info.imageColorSpace);

    HRESULT result = E_FAIL;

    if (_shown != nullptr && _shownWindow == window)
    {
        result = _shown->ResizeBuffers(count, info.imageExtent.width, info.imageExtent.height, format, _shownFlags);
        if (FAILED(result))
            LOG_WARN("EVOLUTION-593: the swapchain can't change to {}x{}: {:X}, making another", info.imageExtent.width,
                     info.imageExtent.height, (UINT) result);
    }

    if (FAILED(result))
    {
        _shown.Reset();

        // As the game would: through our own hooks, which give it the generator's swapchain
        NotVulkans notVulkans {};
        ComPtr<IDXGIFactory2> factory;
        if (DxgiProxy::Module() == nullptr)
            DxgiProxy::Init();
        DxgiHooks::Hook(); // only once, a Vulkan game may never have asked for DXGI
        const auto create = DxgiProxy::CreateDxgiFactory2_AsGame();
        if (create == nullptr || FAILED(create(0, __uuidof(IDXGIFactory2), &factory)))
        {
            LOG_ERROR("EVOLUTION-593: no DXGI factory");
            return false;
        }

        BOOL tearing = FALSE;
        ComPtr<IDXGIFactory5> factory5;
        if (SUCCEEDED(factory.As(&factory5)))
            factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing));

        _tearing = tearing;
        _shownFlags = tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;

        DXGI_SWAP_CHAIN_DESC1 desc {};
        desc.Width = info.imageExtent.width;
        desc.Height = info.imageExtent.height;
        desc.Format = format;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = count;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        desc.Flags = _shownFlags;

        ComPtr<IDXGISwapChain1> made;
        result = factory->CreateSwapChainForHwnd(_queue.Get(), window, &desc, nullptr, nullptr, &made);
        if (FAILED(result) || FAILED(made.As(&_shown)))
        {
            LOG_ERROR("EVOLUTION-593: no DirectX 12 swapchain for the game's window: {:X}", (UINT) result);
            _shown.Reset();
            return false;
        }

        // Vulkan games change to full screen by themselves
        factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
        _shownWindow = window;
    }

    _shownFormat = format;
    _colorSpace = space;
    if (space.has_value())
    {
        if (const auto set = _shown->SetColorSpace1(space.value()); FAILED(set))
            LOG_WARN("EVOLUTION-593: colour space {} not taken: {:X}", (UINT) space.value(), (UINT) set);
    }

    // Making the inner swapchain says there is no bridge
    state.swapchainInteropApi = SwapchainInteropApi::VulkanwDx12;
    state.currentD3D12Device = _real.Get();
    ((IDXGISwapChain*) _shown.Get())->GetDesc(&state.currentSwapchainDesc);
    state.scChanged = true;
    state.fgChanged = true;
    return true;
}

// ---- textures

bool EvoVkBridge::MakeShared(Shared& shared, VkFormat format, uint32_t width, uint32_t height, bool written)
{
    if (shared.image != VK_NULL_HANDLE && shared.format == format && shared.width == width && shared.height == height)
        return true;

    if (shared.image != VK_NULL_HANDLE)
    {
        EvoFluidez::Remade++;
        WaitForEverything();
    }
    FreeShared(shared);

    D3D12_RESOURCE_DESC desc {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = width;
    desc.Height = height;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = ToDxgi(format);
    desc.SampleDesc.Count = 1;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
    if (written)
        desc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    D3D12_HEAP_PROPERTIES heap { D3D12_HEAP_TYPE_DEFAULT };
    HANDLE handle = nullptr;

    if (desc.Format == DXGI_FORMAT_UNKNOWN ||
        FAILED(_dx->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_SHARED, &desc, D3D12_RESOURCE_STATE_COMMON, nullptr,
                                            IID_PPV_ARGS(shared.resource.ReleaseAndGetAddressOf()))) ||
        FAILED(_dx->CreateSharedHandle(shared.resource.Get(), nullptr, GENERIC_ALL, nullptr, &handle)))
    {
        LOG_ERROR("EVOLUTION-593: can't make a shared {}x{} texture, format {}", width, height, (int) format);
        FreeShared(shared);
        return false;
    }

    constexpr auto kind = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE_BIT;

    VkExternalMemoryImageCreateInfo external { VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO };
    external.handleTypes = kind;

    VkImageCreateInfo info { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &external };
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = { width, height, 1 };
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (written)
        info.usage |= VK_IMAGE_USAGE_STORAGE_BIT;

    auto result = vkCreateImage(_device, &info, nullptr, &shared.image);

    if (result == VK_SUCCESS)
    {
        VkMemoryRequirements needs {};
        vkGetImageMemoryRequirements(_device, shared.image, &needs);

        VkMemoryWin32HandlePropertiesKHR allowed { VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR };
        result = _handleProperties(_device, kind, handle, &allowed);

        VkMemoryDedicatedAllocateInfo dedicated { VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO };
        dedicated.image = shared.image;

        VkImportMemoryWin32HandleInfoKHR import { VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR, &dedicated };
        import.handleType = kind;
        import.handle = handle;

        VkMemoryAllocateInfo allocate { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &import };
        allocate.allocationSize = needs.size;
        allocate.memoryTypeIndex = LocalMemory(_physicalDevice, needs.memoryTypeBits & allowed.memoryTypeBits);

        if (result == VK_SUCCESS)
            result = allocate.memoryTypeIndex == UINT32_MAX ? VK_ERROR_OUT_OF_DEVICE_MEMORY
                                                            : vkAllocateMemory(_device, &allocate, nullptr, &shared.memory);
        if (result == VK_SUCCESS)
            result = vkBindImageMemory(_device, shared.image, shared.memory, 0);
    }

    CloseHandle(handle);

    if (result == VK_SUCCESS && written)
    {
        VkImageViewCreateInfo view { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        view.image = shared.image;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = format;
        view.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        result = vkCreateImageView(_device, &view, nullptr, &shared.view);
    }

    if (result != VK_SUCCESS)
    {
        LOG_ERROR("EVOLUTION-593: Vulkan doesn't take the shared {}x{} texture, format {}: {}", width, height, (int) format,
                  magic_enum::enum_name(result));
        FreeShared(shared);
        return false;
    }

    shared.format = format;
    shared.width = width;
    shared.height = height;
    LOG_DEBUG("shared {}x{}, format {}", width, height, (int) format);
    return true;
}

void EvoVkBridge::FreeShared(Shared& shared)
{
    if (shared.view != VK_NULL_HANDLE)
        vkDestroyImageView(_device, shared.view, nullptr);
    if (shared.image != VK_NULL_HANDLE)
        vkDestroyImage(_device, shared.image, nullptr);
    if (shared.memory != VK_NULL_HANDLE)
        vkFreeMemory(_device, shared.memory, nullptr);

    shared = {};
}

bool EvoVkBridge::MakeSlot(Slot& slot, const VkSwapchainCreateInfoKHR& info)
{
    // What the game may ask of the images of a swapchain and has to be said when making them
    VkImageFormatListCreateInfo formats { VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO };
    for (auto next = (const VkBaseInStructure*) info.pNext; next != nullptr; next = next->pNext)
    {
        if (next->sType == VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO)
        {
            formats = *(const VkImageFormatListCreateInfo*) next;
            formats.pNext = nullptr;
        }
    }

    VkImageCreateInfo image { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, formats.viewFormatCount > 0 ? &formats : nullptr };
    if (info.flags & VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR)
        image.flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
    image.imageType = VK_IMAGE_TYPE_2D;
    image.format = info.imageFormat;
    image.extent = { info.imageExtent.width, info.imageExtent.height, 1 };
    image.mipLevels = 1;
    image.arrayLayers = info.imageArrayLayers;
    image.samples = VK_SAMPLE_COUNT_1_BIT;
    image.tiling = VK_IMAGE_TILING_OPTIMAL;
    image.usage = info.imageUsage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    image.sharingMode = info.imageSharingMode;
    image.queueFamilyIndexCount = info.queueFamilyIndexCount;
    image.pQueueFamilyIndices = info.pQueueFamilyIndices;

    auto result = vkCreateImage(_device, &image, nullptr, &slot.image);
    if (result == VK_SUCCESS)
    {
        VkMemoryRequirements needs {};
        vkGetImageMemoryRequirements(_device, slot.image, &needs);

        VkMemoryDedicatedAllocateInfo dedicated { VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO };
        dedicated.image = slot.image;
        VkMemoryAllocateInfo allocate { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &dedicated };
        allocate.allocationSize = needs.size;
        allocate.memoryTypeIndex = LocalMemory(_physicalDevice, needs.memoryTypeBits);

        result = allocate.memoryTypeIndex == UINT32_MAX ? VK_ERROR_OUT_OF_DEVICE_MEMORY
                                                        : vkAllocateMemory(_device, &allocate, nullptr, &slot.memory);
        if (result == VK_SUCCESS)
            result = vkBindImageMemory(_device, slot.image, slot.memory, 0);
    }

    if (result == VK_SUCCESS)
    {
        VkFenceCreateInfo fence { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT };
        result = vkCreateFence(_device, &fence, nullptr, &slot.copied);
    }

    if (result != VK_SUCCESS)
    {
        LOG_ERROR("EVOLUTION-593: can't make the game's images: {}", magic_enum::enum_name(result));
        return false;
    }

    const auto format = WithoutSrgb(info.imageFormat);
    const auto spare = std::ranges::find_if(_spares, [&](const Shared& one)
                                            { return one.format == format && one.width == info.imageExtent.width &&
                                                     one.height == info.imageExtent.height; });
    if (spare != _spares.end())
    {
        slot.shared = std::move(*spare);
        _spares.erase(spare);
    }

    return MakeShared(slot.shared, format, info.imageExtent.width, info.imageExtent.height, false);
}

void EvoVkBridge::FreeSlot(Slot& slot)
{
    if (slot.pool != VK_NULL_HANDLE)
        vkDestroyCommandPool(_device, slot.pool, nullptr); // its command buffer too
    if (slot.copied != VK_NULL_HANDLE)
        vkDestroyFence(_device, slot.copied, nullptr);
    if (slot.image != VK_NULL_HANDLE)
        vkDestroyImage(_device, slot.image, nullptr);
    if (slot.memory != VK_NULL_HANDLE)
        vkFreeMemory(_device, slot.memory, nullptr);

    // Kept for the next swapchain: once used, the driver doesn't give the memory of a shared texture back until the game
    // closes, and there are games that make another swapchain at every change of window
    if (slot.shared.image != VK_NULL_HANDLE)
        _spares.push_back(std::move(slot.shared));

    if (_spares.size() > kSpares)
    {
        FreeShared(_spares.front());
        _spares.erase(_spares.begin());
    }

    slot = {};
}

void EvoVkBridge::FreeChain(Chain& chain)
{
    for (auto& slot : chain.slots)
        FreeSlot(slot);

    chain.slots.clear();
}

bool EvoVkBridge::OpenCommands(Slot& slot, uint32_t family)
{
    if (slot.pool != VK_NULL_HANDLE && slot.family != family)
    {
        vkDestroyCommandPool(_device, slot.pool, nullptr);
        slot.pool = VK_NULL_HANDLE;
    }

    if (slot.pool == VK_NULL_HANDLE)
    {
        VkCommandPoolCreateInfo pool { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        pool.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        pool.queueFamilyIndex = family;
        if (vkCreateCommandPool(_device, &pool, nullptr, &slot.pool) != VK_SUCCESS)
            return false;

        VkCommandBufferAllocateInfo allocate { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        allocate.commandPool = slot.pool;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 1;
        if (vkAllocateCommandBuffers(_device, &allocate, &slot.commands) != VK_SUCCESS)
            return false;

        slot.family = family;
    }

    vkResetCommandPool(_device, slot.pool, 0);
    VkCommandBufferBeginInfo begin { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    return vkBeginCommandBuffer(slot.commands, &begin) == VK_SUCCESS;
}

// ---- the game's swapchain

EvoVkBridge::Chain* EvoVkBridge::Find(VkSwapchainKHR swapchain) const
{
    std::shared_lock lock(_listMutex);

    for (auto& chain : _chains)
    {
        if ((VkSwapchainKHR) chain.get() == swapchain)
            return chain.get();
    }

    return nullptr;
}

// Ours are never the driver's, the replaced ones neither. Without the big lock: it is also asked from the thread that
// shows the generated frames, while the game's present waits for it
bool EvoVkBridge::OwnsSwapchain(VkSwapchainKHR swapchain) const
{
    return swapchain != VK_NULL_HANDLE && Find(swapchain) != nullptr;
}

bool EvoVkBridge::IsRetiredSwapchain(VkSwapchainKHR swapchain) const { return OwnsSwapchain(swapchain); }

bool EvoVkBridge::CreateSwapchain(VkDevice device, const VkSwapchainCreateInfoKHR* pCreateInfo,
                                  const VkAllocationCallbacks*, VkSwapchainKHR* pSwapchain)
{
    const auto window = VulkanHooks::SurfaceWindow(pCreateInfo->surface);
    const auto format = ToDxgi(WithoutSrgb(pCreateInfo->imageFormat));

    if (device != _device || window == nullptr || !CanShow(format) || pCreateInfo->imageArrayLayers != 1 ||
        _handleProperties == nullptr || _importSemaphore == nullptr)
    {
        LOG_WARN("EVOLUTION-593: this game can't be shown through DirectX 12. Device {}, window {}, format {}, layers {}, "
                 "extensions {}", device == _device, window != nullptr, (int) pCreateInfo->imageFormat,
                 pCreateInfo->imageArrayLayers, _handleProperties != nullptr && _importSemaphore != nullptr);
        return false;
    }

    std::scoped_lock lock(_mutex);

    // Windows lets one swapchain own the window. A Vulkan one of the driver has it until the game destroys it
    if (pCreateInfo->oldSwapchain != VK_NULL_HANDLE && Find(pCreateInfo->oldSwapchain) == nullptr)
    {
        LOG_WARN("EVOLUTION-593: the window already belongs to a Vulkan swapchain");
        return false;
    }

    auto& state = State::Instance();
    state.swapchainInteropApi = SwapchainInteropApi::VulkanwDx12;

    auto chain = std::make_unique<Chain>();
    chain->window = window;
    chain->surface = pCreateInfo->surface;
    chain->format = pCreateInfo->imageFormat;
    chain->extent = pCreateInfo->imageExtent;
    chain->mode = pCreateInfo->presentMode;
    GetClientRect(window, &chain->client);
    chain->slots.resize(std::max(pCreateInfo->minImageCount, 3u));

    bool made = OpenDx12() && OpenLink(_toDx) && OpenLink(_toVk);
    for (size_t i = 0; made && i < chain->slots.size(); i++)
        made = MakeSlot(chain->slots[i], *pCreateInfo);

    WaitForEverything();
    made = made && Show(window, *pCreateInfo, format);

    if (!made)
    {
        FreeChain(*chain);
        if (_current == nullptr)
            state.swapchainInteropApi = SwapchainInteropApi::None;
        return false;
    }

    LOG_INFO("EVOLUTION-593: the game's Vulkan is shown through DirectX 12, {}x{}, format {}, images {}, mode {}",
             chain->extent.width, chain->extent.height, (int) chain->format, chain->slots.size(),
             magic_enum::enum_name(chain->mode));

    _current = chain.get();
    _swapchain = (VkSwapchainKHR) _current;
    _swapchainFormat = chain->format;
    _swapchainExtent = chain->extent;
    *pSwapchain = _swapchain;
    {
        std::unique_lock list(_listMutex);
        _chains.push_back(std::move(chain));
    }
    Follow();
    return true;
}

bool EvoVkBridge::DestroySwapchain(VkDevice, VkSwapchainKHR swapchain, const VkAllocationCallbacks*)
{
    std::scoped_lock lock(_mutex);

    auto chain = Find(swapchain);
    if (chain == nullptr)
        return false;

    WaitForEverything();
    FreeChain(*chain);

    // The DirectX 12 one stays: games destroy theirs and make another on the same window at every change
    if (chain == _current)
    {
        _current = nullptr;
        _swapchain = VK_NULL_HANDLE;
    }

    std::unique_lock list(_listMutex);
    std::erase_if(_chains, [chain](const auto& one) { return one.get() == chain; });
    return true;
}

VkResult EvoVkBridge::GetSwapchainImages(VkDevice, VkSwapchainKHR swapchain, uint32_t* pSwapchainImageCount,
                                         VkImage* pSwapchainImages)
{
    std::scoped_lock lock(_mutex);
    const auto chain = Find(swapchain);
    const auto count = (uint32_t) chain->slots.size();

    if (pSwapchainImages == nullptr)
    {
        *pSwapchainImageCount = count;
        return VK_SUCCESS;
    }

    const auto given = std::min(*pSwapchainImageCount, count);
    for (uint32_t i = 0; i < given; i++)
        pSwapchainImages[i] = chain->slots[i].image;

    *pSwapchainImageCount = given;
    return given < count ? VK_INCOMPLETE : VK_SUCCESS;
}

// A driver says it when the window has another size than the images, and there are games that only find out this way
bool EvoVkBridge::OutOfDate(const Chain& chain) const
{
    if (&chain != _current)
        return true;

    RECT now {};
    if (!GetClientRect(chain.window, &now) || EqualRect(&now, &chain.client) || now.right == 0 || now.bottom == 0)
        return false;

    VkSurfaceCapabilitiesKHR surface {};
    return vkGetPhysicalDeviceSurfaceCapabilitiesKHR(_physicalDevice, chain.surface, &surface) == VK_SUCCESS &&
           surface.currentExtent.width != 0 && surface.currentExtent.height != 0 &&
           (surface.currentExtent.width != chain.extent.width || surface.currentExtent.height != chain.extent.height);
}

VkResult EvoVkBridge::AcquireNextImage(VkDevice, VkSwapchainKHR swapchain, uint64_t timeout, VkSemaphore semaphore,
                                       VkFence fence, uint32_t* pImageIndex)
{
    std::unique_lock lock(_mutex);
    auto chain = Find(swapchain);

    if (OutOfDate(*chain))
        return VK_ERROR_OUT_OF_DATE_KHR;

    const auto index = chain->next;
    auto& slot = chain->slots[index];

    // In turns. Another thread has to present it first
    if (slot.taken)
    {
        if (timeout == 0)
            return VK_NOT_READY;

        const auto patience = std::chrono::nanoseconds(std::min(timeout, kPatience));
        if (!_given.wait_for(lock, patience, [&] { return !slot.taken; }))
            return VK_TIMEOUT;
    }

    // Keeps the game from getting more frames ahead than it has images
    const auto waited = vkWaitForFences(_device, 1, &slot.copied, VK_TRUE, timeout);
    if (waited != VK_SUCCESS)
        return waited == VK_TIMEOUT && timeout == 0 ? VK_NOT_READY : waited;

    VkSubmitInfo submit { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    submit.signalSemaphoreCount = semaphore != VK_NULL_HANDLE ? 1 : 0;
    submit.pSignalSemaphores = &semaphore;

    auto queue = _extraQueues[0].queue;
    if (queue == VK_NULL_HANDLE)
    {
        static std::once_flag told;
        std::call_once(told, [] { LOG_WARN("EVOLUTION-593: no queue of our own, using the game's"); });
        queue = _gameQueue;
    }

    if (const auto result = vkQueueSubmit(queue, 1, &submit, fence); result != VK_SUCCESS)
    {
        LOG_ERROR("EVOLUTION-593: can't give the image: {}", magic_enum::enum_name(result));
        return result;
    }

    slot.taken = true;
    chain->next = (index + 1) % (uint32_t) chain->slots.size();
    *pImageIndex = index;
    return VK_SUCCESS;
}

// ---- a frame

void EvoVkBridge::CopyInputs(VkCommandBuffer commands, int index, VkExtent2D screen, std::vector<Sent>& sent)
{
    for (auto type : { FG_ResourceType::Depth, FG_ResourceType::Velocity, FG_ResourceType::HudlessColor, FG_ResourceType::UIColor })
    {
        auto source = GetResource(type, index);
        if (!source.has_value())
            continue;

        auto& shared = _inputs[index][type];
        const bool depth = type == FG_ResourceType::Depth;
        const auto format = depth ? VK_FORMAT_R32_SFLOAT : WithoutSrgb(source->format);

        if ((depth && source->view == VK_NULL_HANDLE) || ToDxgi(format) == DXGI_FORMAT_UNKNOWN)
        {
            static bool told[ResourceTypeCOUNT] {};
            if (!std::exchange(told[type], true))
                LOG_WARN("EVOLUTION-593: {} in format {} can't be given to the generator", magic_enum::enum_name(type),
                         (int) source->format);
            continue;
        }

        // Games with a changing resolution give other sizes every now and then. One that grew gets the largest it can need, and
        // what is left over isn't used
        auto width = source->imageWidth;
        auto height = source->imageHeight;
        if ((depth || type == FG_ResourceType::Velocity) && shared.image != VK_NULL_HANDLE && shared.format == format)
        {
            if (width > shared.width || height > shared.height)
            {
                width = std::max({ width, shared.width, screen.width });
                height = std::max({ height, shared.height, screen.height });
            }
            else
            {
                width = shared.width;
                height = shared.height;
            }
        }

        if (!MakeShared(shared, format, width, height, depth))
            continue;

        if (depth)
        {
            // Depth formats aren't shared as they are, a shader reads it as a number
            if (_depthCopy == nullptr)
                _depthCopy = std::make_unique<ResourceCopy_Vk>("EvoVkDepth", _device, _physicalDevice);

            constexpr auto read = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            ImageBarrier(commands, source->image, source->format, source->layout, read);
            ImageBarrier(commands, shared.image, shared.format, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
            const bool copied = _depthCopy->Dispatch(_device, commands, source->view, shared.view,
                                                     { source->imageWidth, source->imageHeight });
            ImageBarrier(commands, source->image, source->format, read, source->layout);
            if (!copied)
                continue;
        }
        else
        {
            constexpr auto from = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            constexpr auto to = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            ImageBarrier(commands, source->image, source->format, source->layout, from, true);
            ImageBarrier(commands, shared.image, shared.format, VK_IMAGE_LAYOUT_UNDEFINED, to);

            VkImageCopy region {};
            region.srcSubresource = region.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            region.extent = { source->imageWidth, source->imageHeight, 1 };
            vkCmdCopyImage(commands, source->image, from, shared.image, to, 1, &region);

            ImageBarrier(commands, source->image, source->format, from, source->layout, true);
            ImageBarrier(commands, shared.image, shared.format, to, VK_IMAGE_LAYOUT_GENERAL);
        }

        sent.push_back({ &shared, *source });
    }
}

HRESULT EvoVkBridge::PresentDx12(Chain& chain, Slot& slot, int index, std::vector<Sent>& sent)
{
    // Everything DirectX 12 does from here on has the finished copies
    _queue->Wait(_toDx.fence.Get(), _toDx.value);

    const auto turn = _listIndex++ % kLists;
    WaitForDx12(_allocatorBusy[turn]);

    ComPtr<ID3D12Resource> target;
    if (FAILED(_shown->GetBuffer(_shown->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&target))) ||
        FAILED(_allocators[turn]->Reset()) || FAILED(_list->Reset(_allocators[turn].Get(), nullptr)))
    {
        LOG_ERROR("EVOLUTION-593: the picture isn't copied to the screen's image");
    }
    else
    {
        D3D12_RESOURCE_BARRIER barrier { D3D12_RESOURCE_BARRIER_TYPE_TRANSITION };
        barrier.Transition = { target.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_PRESENT,
                               D3D12_RESOURCE_STATE_COPY_DEST };
        _list->ResourceBarrier(1, &barrier);

        D3D12_TEXTURE_COPY_LOCATION to { target.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX };
        D3D12_TEXTURE_COPY_LOCATION from { slot.shared.resource.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX };
        _list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);

        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        _list->ResourceBarrier(1, &barrier);
        _list->Close();

        ID3D12CommandList* lists[] = { _list.Get() };
        _queue->ExecuteCommandLists(1, lists);
    }

    // Ours to release before the present, the swapchain counts who holds its images
    target.Reset();

    if (auto fg = Dx12(); fg != nullptr)
    {
        for (auto& [shared, source] : sent)
        {
            Dx12Resource resource {};
            resource.type = source.type;
            resource.resource = shared->resource.Get();
            resource.width = source.width;
            resource.height = source.height;
            resource.state = D3D12_RESOURCE_STATE_COMMON;
            resource.validity = FG_ResourceValidity::UntilPresent;
            resource.frameIndex = index;
            fg->SetResource(&resource);
        }
    }

    const bool synced = chain.mode != VK_PRESENT_MODE_IMMEDIATE_KHR && chain.mode != VK_PRESENT_MODE_MAILBOX_KHR;
    const UINT flags = _tearing && chain.mode == VK_PRESENT_MODE_IMMEDIATE_KHR ? DXGI_PRESENT_ALLOW_TEARING : 0;
    const auto result = _shown->Present(synced ? 1 : 0, flags);

    _queue->Signal(_toVk.fence.Get(), ++_toVk.value);
    _allocatorBusy[turn] = _toVk.value;
    slot.shared.readUntil = _toVk.value;
    for (auto& one : sent)
        one.shared->readUntil = _toVk.value;

    return result;
}

// Takes the semaphores of a present that isn't shown, or the game could not use them again
VkResult EvoVkBridge::Drop(VkQueue queue, const VkPresentInfoKHR* info)
{
    std::vector<VkPipelineStageFlags> stages(info->waitSemaphoreCount, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    VkSubmitInfo submit { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    submit.waitSemaphoreCount = info->waitSemaphoreCount;
    submit.pWaitSemaphores = info->pWaitSemaphores;
    submit.pWaitDstStageMask = stages.data();
    vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE);
    return VK_ERROR_OUT_OF_DATE_KHR;
}

VkResult EvoVkBridge::QueuePresent(VkQueue queue, const VkPresentInfoKHR* pPresentInfo)
{
    std::unique_lock lock(_mutex);

    auto result = VK_SUCCESS;
    auto chain = Find(pPresentInfo->pSwapchains[0]);
    auto& slot = chain->slots[pPresentInfo->pImageIndices[0]];

    if (chain != _current)
    {
        slot.taken = false;
        result = Drop(queue, pPresentInfo);
    }
    else
    {
        const auto known = _families.find(queue);
        const auto family = known != _families.end() ? known->second : _gameQueueFamily;

        vkWaitForFences(_device, 1, &slot.copied, VK_TRUE, kPatience);
        if (!OpenCommands(slot, family))
        {
            slot.taken = false;
            return VK_ERROR_OUT_OF_DEVICE_MEMORY;
        }

        constexpr auto screen = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        constexpr auto from = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        constexpr auto to = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        ImageBarrier(slot.commands, slot.image, chain->format, screen, from);
        ImageBarrier(slot.commands, slot.shared.image, slot.shared.format, VK_IMAGE_LAYOUT_UNDEFINED, to);

        VkImageCopy region {};
        region.srcSubresource = region.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        region.extent = { chain->extent.width, chain->extent.height, 1 };
        vkCmdCopyImage(slot.commands, slot.image, from, slot.shared.image, to, 1, &region);

        ImageBarrier(slot.commands, slot.image, chain->format, from, screen);
        ImageBarrier(slot.commands, slot.shared.image, slot.shared.format, to, VK_IMAGE_LAYOUT_GENERAL);

        // The frame the generator takes in this present, not always the last one the game started
        std::vector<Sent> sent;
        int index = 0;
        if (auto fg = Dx12(); fg != nullptr)
        {
            const auto frame = PresentedFrame();
            if (frame != _sentFrame)
                _number++;
            fg->SetPresentFrame(frame, true, _number);

            if (frame != _sentFrame && fg->IsActive() && !fg->IsPaused())
            {
                index = (int) (frame % BUFFER_COUNT);
                CopyInputs(slot.commands, index, chain->extent, sent);

                const auto has = [&](FG_ResourceType type)
                { return std::ranges::any_of(sent, [&](const Sent& one) { return one.source.type == type; }); };
                if (!has(FG_ResourceType::Depth) || !has(FG_ResourceType::Velocity))
                    EvoFluidez::Missing++;
            }

            _sentFrame = frame;
        }

        vkEndCommandBuffer(slot.commands);

        // DirectX 12 may still be reading what is written over
        uint64_t busy = slot.shared.readUntil;
        for (const auto& one : sent)
            busy = std::max(busy, one.shared->readUntil);

        std::vector<VkSemaphore> waits(pPresentInfo->pWaitSemaphores,
                                       pPresentInfo->pWaitSemaphores + pPresentInfo->waitSemaphoreCount);
        std::vector<uint64_t> values(waits.size(), 0);
        waits.push_back(_toVk.semaphore);
        values.push_back(busy);
        std::vector<VkPipelineStageFlags> stages(waits.size(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);

        const uint64_t done = _toDx.value + 1;
        VkTimelineSemaphoreSubmitInfo timeline { VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO };
        timeline.waitSemaphoreValueCount = (uint32_t) values.size();
        timeline.pWaitSemaphoreValues = values.data();
        timeline.signalSemaphoreValueCount = 1;
        timeline.pSignalSemaphoreValues = &done;

        VkSubmitInfo submit { VK_STRUCTURE_TYPE_SUBMIT_INFO, &timeline };
        submit.waitSemaphoreCount = (uint32_t) waits.size();
        submit.pWaitSemaphores = waits.data();
        submit.pWaitDstStageMask = stages.data();
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &slot.commands;
        submit.signalSemaphoreCount = 1;
        submit.pSignalSemaphores = &_toDx.semaphore;

        vkResetFences(_device, 1, &slot.copied);
        result = vkQueueSubmit(queue, 1, &submit, slot.copied);

        if (result != VK_SUCCESS)
        {
            LOG_ERROR("EVOLUTION-593: the picture isn't sent: {}", magic_enum::enum_name(result));
            return result;
        }

        _toDx.value = done;

        const auto shown = PresentDx12(*chain, slot, index, sent);
        slot.taken = false;

        if (shown == DXGI_ERROR_DEVICE_REMOVED || shown == DXGI_ERROR_DEVICE_RESET)
        {
            LOG_ERROR("EVOLUTION-593: DirectX 12 lost the graphics card: {:X}", (UINT) _dx->GetDeviceRemovedReason());
            result = VK_ERROR_DEVICE_LOST;
        }
        else if (OutOfDate(*chain))
        {
            result = VK_SUBOPTIMAL_KHR;
        }
    }

    // Games that ask when a present is over (VK_EXT_swapchain_maintenance1)
    for (auto next = (const VkBaseInStructure*) pPresentInfo->pNext; next != nullptr; next = next->pNext)
    {
        if (next->sType == VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_EXT)
        {
            auto fences = (const VkSwapchainPresentFenceInfoEXT*) next;
            if (fences->swapchainCount > 0 && fences->pFences[0] != VK_NULL_HANDLE)
                vkQueueSubmit(queue, 0, nullptr, fences->pFences[0]);
        }
    }

    if (pPresentInfo->pResults != nullptr)
        pPresentInfo->pResults[0] = result;

    lock.unlock();
    _given.notify_all();
    return result;
}

void EvoVkBridge::SetHdrMetadata(VkDevice, VkSwapchainKHR, const VkHdrMetadataEXT* pMetadata)
{
    std::scoped_lock lock(_mutex);
    if (_shown == nullptr || pMetadata == nullptr)
        return;

    DXGI_HDR_METADATA_HDR10 data {};
    const auto pair = [](UINT16 (&to)[2], const VkXYColorEXT& from)
    {
        to[0] = (UINT16) std::lround(from.x * 50000.0f);
        to[1] = (UINT16) std::lround(from.y * 50000.0f);
    };
    pair(data.RedPrimary, pMetadata->displayPrimaryRed);
    pair(data.GreenPrimary, pMetadata->displayPrimaryGreen);
    pair(data.BluePrimary, pMetadata->displayPrimaryBlue);
    pair(data.WhitePoint, pMetadata->whitePoint);
    data.MaxMasteringLuminance = (UINT) pMetadata->maxLuminance;
    data.MinMasteringLuminance = (UINT) (pMetadata->minLuminance * 10000.0f);
    data.MaxContentLightLevel = (UINT16) std::min(pMetadata->maxContentLightLevel, 65535.0f);
    data.MaxFrameAverageLightLevel = (UINT16) std::min(pMetadata->maxFrameAverageLightLevel, 65535.0f);
    _shown->SetHDRMetaData(DXGI_HDR_METADATA_TYPE_HDR10, sizeof(data), &data);
}
