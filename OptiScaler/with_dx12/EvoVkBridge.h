#pragma once

#include "SysUtils.h"

#include <framegen/IFGFeature_Dx12.h>
#include <framegen/IFGFeature_Vk.h>
#include <shaders/resource_copy/RC_Vk.h>

#include <condition_variable>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_win32.h>
#include <wrl/client.h>

// EVOLUTION-593: Vulkan games shown through DirectX 12. The game draws in its own Vulkan images, which belong to a
// swapchain that only exists here. At its present the finished picture, depth and motion vectors are copied to textures
// both APIs share, and a DirectX 12 swapchain on the game's window shows them. That one is made as a DirectX 12 game
// would make it, so the generator, the limits, the smoother and the menu are the same ones and not a second version.
// For the Vulkan hooks this is one more frame generation output
class EvoVkBridge : public virtual IFGFeature_Vk
{
    template <typename T> using ComPtr = Microsoft::WRL::ComPtr<T>;

    // A DirectX 12 texture seen from Vulkan too
    struct Shared
    {
        VkImage image = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE; // only the ones a shader writes
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkFormat format = VK_FORMAT_UNDEFINED;
        uint32_t width = 0;
        uint32_t height = 0;
        ComPtr<ID3D12Resource> resource;
        uint64_t readUntil = 0; // DirectX 12 is done with it once its fence gets here
    };

    struct Slot
    {
        VkImage image = VK_NULL_HANDLE; // the game's
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkFence copied = VK_NULL_HANDLE; // the picture has left the game's image
        uint32_t family = UINT32_MAX;
        bool taken = false; // acquired and not presented yet
        Shared shared;
    };

    struct Chain
    {
        HWND window = nullptr;
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        VkFormat format = VK_FORMAT_UNDEFINED;
        VkExtent2D extent {};
        VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
        RECT client {}; // of the window, when it was made
        std::vector<Slot> slots;
        uint32_t next = 0;
    };

    std::mutex _mutex; // chains, slots and the acquire queue
    mutable std::shared_mutex _listMutex; // only the list of chains: asked from the present threads too
    std::condition_variable _given;
    std::vector<std::unique_ptr<Chain>> _chains; // the current one and those the game hasn't destroyed yet
    Chain* _current = nullptr;

    static constexpr size_t kSpares = 8; // two sizes, in and out of full screen
    std::vector<Shared> _spares;         // shared textures of the swapchains that are gone

    // Queue family of each queue the game may present from
    std::unordered_map<VkQueue, uint32_t> _families;
    std::vector<std::pair<uint32_t, uint32_t>> _gameQueues; // family and how many

    PFN_vkGetMemoryWin32HandlePropertiesKHR _handleProperties = nullptr;
    PFN_vkImportSemaphoreWin32HandleKHR _importSemaphore = nullptr;

    // The same fence in both APIs, one per direction
    struct Link
    {
        ComPtr<ID3D12Fence> fence;
        VkSemaphore semaphore = VK_NULL_HANDLE;
        uint64_t value = 0;
    };
    Link _toDx;
    Link _toVk;
    HANDLE _event = nullptr;

    ComPtr<ID3D12Device> _dx;
    ComPtr<ID3D12Device> _real; // the same one, or the one ReShade wraps: the generator's
    ComPtr<ID3D12CommandQueue> _queue;
    ComPtr<IDXGISwapChain4> _shown;
    HWND _shownWindow = nullptr;
    UINT _shownFlags = 0;
    DXGI_FORMAT _shownFormat = DXGI_FORMAT_UNKNOWN;
    bool _tearing = false;
    std::optional<DXGI_COLOR_SPACE_TYPE> _colorSpace;

    static constexpr uint32_t kLists = 8;
    ComPtr<ID3D12CommandAllocator> _allocators[kLists];
    uint64_t _allocatorBusy[kLists] {};
    ComPtr<ID3D12GraphicsCommandList> _list;
    uint32_t _listIndex = 0;

    Shared _inputs[BUFFER_COUNT][ResourceTypeCOUNT];
    std::unique_ptr<ResourceCopy_Vk> _depthCopy;

    bool OpenDx12();
    bool OpenLink(Link& link);
    void CloseLink(Link& link);
    bool Show(HWND window, const VkSwapchainCreateInfoKHR& info, DXGI_FORMAT format);
    bool MakeShared(Shared& shared, VkFormat format, uint32_t width, uint32_t height, bool written);
    void FreeShared(Shared& shared);
    bool MakeSlot(Slot& slot, const VkSwapchainCreateInfoKHR& info);
    void FreeSlot(Slot& slot);
    void FreeChain(Chain& chain);
    bool OpenCommands(Slot& slot, uint32_t family);
    Chain* Find(VkSwapchainKHR swapchain) const;
    bool WaitForDx12(uint64_t value);
    void WaitForEverything();
    bool OutOfDate(const Chain& chain) const;

    // Records the copy of what the generator needs of its next frame. What it could copy goes in sent
    struct Sent
    {
        Shared* shared;
        VkFGResource source;
    };
    void CopyInputs(VkCommandBuffer commands, int index, VkExtent2D screen, std::vector<Sent>& sent);
    HRESULT PresentDx12(Chain& chain, Slot& slot, int index, std::vector<Sent>& sent);
    VkResult Drop(VkQueue queue, const VkPresentInfoKHR* info);
    // Which frame each command buffer with an upscale is of. Games may record the next frame before they present this one, so
    // a present shows the last one sent to the graphics card and not the last one started
    static inline std::atomic<EvoVkBridge*> _noting { nullptr };
    std::mutex _recordMutex;
    struct Use // of the upscaler
    {
        UINT64 frame;
        uint64_t size; // pixels it makes
    };
    std::unordered_map<VkCommandBuffer, std::vector<Use>> _recorded;
    std::vector<Use> _arrived; // sent since the last present
    UINT64 _seen = 0;          // the last one sent, shown or not
    UINT64 _number = 0;        // of the frame shown
    UINT64 _newest = 0;
    UINT64 _submitted = 0;
    UINT64 _sentFrame = 0;
    UINT64 PresentedFrame();

    void Follow(); // the generator's state, for who asks it here

    IFGFeature_Dx12* Dx12() const;

  public:
    // The running one, nullptr when the game isn't shown through it
    static EvoVkBridge* Current();

    // The generator the frame's numbers go to
    IFGFeature* Generator();

    // After the generator started a frame
    void FollowNewFrame(VkCommandBuffer commands, uint64_t size);

    // From the hooks of the game's submits
    static void Submitted(VkCommandBuffer commands);
    static void Executed(VkCommandBuffer primary, VkCommandBuffer secondary);

    // Before the game's device goes
    void ReleaseDevice(VkDevice device);

    // IFGFeature
    const char* Name() override final { return "EVOLUTION-593 (Vulkan)"; }
    feature_version Version() override final { return { 2, 0, 0 }; }
    bool Present() override final { return false; }
    void Activate() override final { Follow(); }
    void Deactivate() override final { _isActive = false; }
    void DestroyFGContext() override final {}
    bool ReleaseSwapchain(HWND) override final { return true; }
    bool Shutdown() override final { return true; }
    bool SetInterpolatedFrameCount(UINT) override final { return true; }

    // IFGFeature_Vk
    bool OwnsSwapchain(VkSwapchainKHR swapchain) const override final;
    bool IsRetiredSwapchain(VkSwapchainKHR swapchain) const override final;
    void PrepareDevice(VkPhysicalDevice physicalDevice, VkDeviceCreateInfo& createInfo) override final;
    void OnDeviceCreated(VkDevice device) override final;
    bool CreateSwapchain(VkDevice device, const VkSwapchainCreateInfoKHR* pCreateInfo,
                         const VkAllocationCallbacks* pAllocator, VkSwapchainKHR* pSwapchain) override final;
    bool DestroySwapchain(VkDevice device, VkSwapchainKHR swapchain,
                          const VkAllocationCallbacks* pAllocator) override final;
    VkResult GetSwapchainImages(VkDevice device, VkSwapchainKHR swapchain, uint32_t* pSwapchainImageCount,
                                VkImage* pSwapchainImages) override final;
    VkResult AcquireNextImage(VkDevice device, VkSwapchainKHR swapchain, uint64_t timeout, VkSemaphore semaphore,
                              VkFence fence, uint32_t* pImageIndex) override final;
    VkResult QueuePresent(VkQueue queue, const VkPresentInfoKHR* pPresentInfo) override final;
    void SetHdrMetadata(VkDevice device, VkSwapchainKHR swapchain, const VkHdrMetadataEXT* pMetadata) override final;
    void EvaluateState(FG_Constants& fgConstants) override final;

    EvoVkBridge();
    ~EvoVkBridge();
};
