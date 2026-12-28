#pragma once
// optiscaler-renegado: NVIDIA Neural Rendering (NGX feature 18), one to three passes, after the upscaler, Direct3D 12.
// Model parameters and colour codec follow wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass (GPL-3.0).
//
// This file knows nothing about OptiScaler: the caller hands in the NGX functions, the frame and the settings.

#include <d3d12.h>
#include <nvsdk_ngx.h>
#include <nvsdk_ngx_params.h>

#include <cstdint>
#include <functional>
#include <vector>

namespace NrNv
{
struct Ngx
{
    NVSDK_NGX_Result (*GetCapabilityParameters)(NVSDK_NGX_Parameter**) = nullptr;
    NVSDK_NGX_Result (*DestroyParameters)(NVSDK_NGX_Parameter*) = nullptr;
    NVSDK_NGX_Result (*CreateFeature)(ID3D12GraphicsCommandList*, NVSDK_NGX_Feature, NVSDK_NGX_Parameter*,
                                      NVSDK_NGX_Handle**) = nullptr;
    NVSDK_NGX_Result (*ReleaseFeature)(NVSDK_NGX_Handle*) = nullptr;
    NVSDK_NGX_Result (*EvaluateFeature)(ID3D12GraphicsCommandList*, const NVSDK_NGX_Handle*,
                                        const NVSDK_NGX_Parameter*, PFN_NVSDK_NGX_ProgressCallback) = nullptr;

    bool Complete() const
    {
        return GetCapabilityParameters && DestroyParameters && CreateFeature && ReleaseFeature && EvaluateFeature;
    }
};

constexpr unsigned int kMaxPasses = 3;

// What a model reads when it is created; each pass has its own
struct ModelSettings
{
    unsigned int preset = 0, style = 0;
    float intensity = 1.0f, structure = 1.0f, tone = 0.0f, skin = -1.0f;
    bool autoMask = true;
    bool operator==(const ModelSettings&) const = default;
};

struct Settings
{
    unsigned int passes = 1; // 1 .. kMaxPasses, each one re-reads the previous one's answer
    ModelSettings model[kMaxPasses];
    // Model resolution relative to the output (0.5 .. 1.0)
    float modelScale = 1.0f;
    // Composition, live
    float transfer = 1.0f, colour = 1.0f, paperWhite = 1.0f, maxRatio = 2.0f;
    bool compare = false; // left half without NR
    bool reuse = false;   // every other frame: no model, the last detail moved by the game's motion vectors
    bool stabilize = false; // the edit goes through a private DLSS (DLAA), for reduced model resolutions
    // Skin / environment: how much of the edit lands on each (0 .. 1), skin found by colour
    bool skinProtection = false, showSkinMask = false;
    float skinDetail = 1.0f, skinColour = 1.0f, envDetail = 1.0f, envColour = 1.0f;
    // Dark rims: 0 off .. 1
    float haloDark = 0.0f, haloBright = 0.0f, haloRadius = 2.0f;
};

struct Region
{
    unsigned int x = 0, y = 0, width = 0, height = 0;
};

struct Frame
{
    ID3D12Resource* output = nullptr; // the upscaled picture, edited in place
    ID3D12Resource* depth = nullptr;
    ID3D12Resource* motion = nullptr;
    unsigned int width = 0, height = 0; // picture size
    Region depthRegion, motionRegion;
    float mvScaleX = 1.0f, mvScaleY = 1.0f;
    bool depthInverted = false, linearHdr = true, reset = false;
    D3D12_RESOURCE_STATES outputState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    D3D12_RESOURCE_STATES depthState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES motionState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
};

enum class State
{
    Off,
    Starting,       // feature created, waiting for the GPU
    Running,
    NoDriver,       // the NGX driver functions are missing
    BadInputs,      // the game's textures can't be used
    ResourceFailed, // textures or shader could not be made
    CreateFailed,   // CreateFeature(18); code holds the NGX result
    EvaluateFailed  // code holds the NGX result
};

enum class StabState
{
    Off,
    Starting,
    Running,
    Failed // NR carries on without it
};

struct Status
{
    State state = State::Off;
    unsigned int code = 0;
    unsigned int width = 0, height = 0, modelWidth = 0, modelHeight = 0;
    uint64_t frames = 0; // frames with NR applied
    uint64_t reused = 0; // of those, frames that reused the previous detail
    unsigned int passes = 0, wantedPasses = 0; // passes that ran in the last frame
    unsigned int failedPass = 0;               // a later pass that failed (2 or 3), 0 if none; code says why
    StabState stabilizer = StabState::Off;
    unsigned int stabilizerCode = 0; // NGX result when it failed, 0 for a shader or texture
};

// The format a shader can view a typeless resource with
DXGI_FORMAT TypedFormat(DXGI_FORMAT format);

class Pass
{
  public:
    Pass() = default;
    Pass(const Pass&) = delete;
    Pass& operator=(const Pass&) = delete;

    // Call once per upscaled frame while NR is on. Leaves the picture untouched unless the model ran.
    void Run(ID3D12Device* device, ID3D12GraphicsCommandList* cmd, const Frame& frame, const Settings& settings,
             const Ngx& ngx);

    // Call once per upscaled frame while NR is off: frees the model and its textures.
    void Idle(const Ngx& ngx);

    // Frees everything at once. Only when the GPU is no longer using it (NGX shutdown).
    void Shutdown(const Ngx& ngx);

    const Status& GetStatus() const { return _status; }

  private:
    struct Retired
    {
        uint64_t frame;
        std::function<void()> free;
    };

    // One model per pass, with its own history
    struct Slot
    {
        NVSDK_NGX_Parameter* params = nullptr;
        NVSDK_NGX_Handle* feature = nullptr;
        ModelSettings created, pending;
        unsigned int pendingFrames = 0;
        uint64_t createdAt = 0;
        unsigned int code = 0;
        bool reset = true;
        bool failed = false;
    };

    // What a reused frame needs from the one before it
    struct History
    {
        ID3D12Resource* detail[2] = {};      // model answer minus input; one read, one written, in turns
        ID3D12Resource* colourDepth[2] = {}; // the input it belongs to, and its depth
        ID3D12Resource* motion = nullptr;    // a reused frame's movement, for the model's next run
        ID3D12Resource* composed = nullptr;  // movement over two frames
        ID3D12Resource* estimate = nullptr;  // moved detail and how far it is trusted
        unsigned int current = 0;
        bool valid = false;  // the last frame saved its detail
        bool reused = false; // the last frame was a reused one (and saved its movement)
    };

    // The private DLSS that steadies the model's edit, and its textures (all at model resolution)
    struct Stabilizer
    {
        NVSDK_NGX_Parameter* params = nullptr;
        NVSDK_NGX_Handle* feature = nullptr;
        ID3D12Resource* carrier = nullptr; // the edit around 0.5
        ID3D12Resource* steady = nullptr;  // what DLSS made of it
        ID3D12Resource* depth = nullptr;
        ID3D12Resource* motion = nullptr;
        ID3D12Resource* answer = nullptr;  // input plus the steadied edit
        uint64_t createdAt = 0, ranAt = 0;
        bool depthInverted = false;
    };

    bool EnsureStabilizerShaders(ID3D12Device* device);
    bool CreateStabilizer(ID3D12GraphicsCommandList* cmd, const Frame& frame, const Ngx& ngx);
    void RetireStabilizer(const Ngx& ngx);
    void FailStabilizer(unsigned int code, const Ngx& ngx);
    ID3D12Resource* Stabilize(ID3D12Device* device, ID3D12GraphicsCommandList* cmd, const Frame& frame,
                              ID3D12Resource* input, ID3D12Resource* answer, ID3D12Resource* depth,
                              ID3D12Resource* motion, bool mayCreate, const Ngx& ngx);

    bool EnsureReuse(ID3D12Device* device, ID3D12Resource* motion);
    void RetireReuse();
    void Retire(ID3D12Resource*& texture);
    void Bind(ID3D12GraphicsCommandList* cmd, ID3D12PipelineState* pipeline, const void* constants,
              ID3D12Resource* const* reads, ID3D12Resource* target, ID3D12Resource* second, unsigned int width,
              unsigned int height);

    bool EnsureShader(ID3D12Device* device);
    bool EnsureTextures(const Frame& frame, unsigned int modelWidth, unsigned int modelHeight);
    void RetireFeature(Slot& slot, const Ngx& ngx);
    void RetireAllFeatures(const Ngx& ngx);
    bool CreateModel(Slot& slot, ID3D12GraphicsCommandList* cmd, const ModelSettings& settings, const Ngx& ngx);
    NVSDK_NGX_Result Evaluate(Slot& slot, ID3D12GraphicsCommandList* cmd, const Frame& frame, ID3D12Resource* input,
                              ID3D12Resource* depth, ID3D12Resource* motion, const Ngx& ngx);
    void RetireTextures();
    void Collect(bool everything);
    bool Dispatch(ID3D12GraphicsCommandList* cmd, const void* constants, ID3D12Resource* source,
                  ID3D12Resource* model, ID3D12Resource* original, ID3D12Resource* target, ID3D12Resource* keep,
                  unsigned int width, unsigned int height);
    ID3D12Resource* CreateTexture(DXGI_FORMAT format, unsigned int width, unsigned int height,
                                  D3D12_RESOURCE_STATES state, D3D12_RESOURCE_FLAGS flags);
    ID3D12Resource* ReadableGuide(ID3D12GraphicsCommandList* cmd, ID3D12Resource* source, D3D12_RESOURCE_STATES state,
                                  ID3D12Resource*& clone);

    ID3D12Device* _device = nullptr;
    ID3D12RootSignature* _rootSignature = nullptr;
    ID3D12PipelineState* _pipeline = nullptr;
    ID3D12PipelineState* _reusePipeline = nullptr; // made only when reuse is first used
    bool _reuseFailed = false;
    History _history;
    Stabilizer _stab;
    ID3D12PipelineState* _stabPipelines[3] = {}; // guides, encode, decode
    bool _stabFailed = false;
    ID3D12DescriptorHeap* _heap = nullptr;
    ID3D12Resource* _constants = nullptr;
    unsigned char* _constantsMapped = nullptr;
    unsigned int _descriptorSize = 0;
    unsigned int _slot = 0;
    bool _shaderFailed = false;

    ID3D12Resource* _proxy = nullptr;    // the picture as the model sees it
    ID3D12Resource* _original = nullptr; // the picture as the upscaler left it
    ID3D12Resource* _small = nullptr;    // proxy at model resolution
    ID3D12Resource* _answer = nullptr;   // what the model returned
    ID3D12Resource* _between = nullptr;  // a pass's answer, made ready for the next pass
    ID3D12Resource* _depthClone = nullptr;
    ID3D12Resource* _motionClone = nullptr;
    unsigned int _width = 0, _height = 0, _modelWidth = 0, _modelHeight = 0;

    Slot _slots[kMaxPasses];

    uint64_t _frame = 0;
    std::vector<Retired> _retired;
    Status _status;
};
} // namespace NrNv
