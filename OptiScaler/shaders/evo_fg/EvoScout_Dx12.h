#pragma once

// EVOLUTION-593: finds out how the game puts its picture together, to know where the image without the HUD is. For a few
// frames it notes every draw and dispatch that touches a texture of the size of the screen (in the order they are
// recorded) and, in one of those frames, keeps pictures of those textures while they are being drawn. Everything goes to
// <game>\EVOLUTION-593\Analisis\<date-time>\ : informe.txt and the pictures. Only works when asked from the menu.

#include <d3d12.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

class EvoScout_Dx12
{
  public:
    struct Tex
    {
        ID3D12Resource* resource = nullptr; // only compared, never used after the call
        uint32_t format = 0;
        bool uav = false;
    };

    enum Counter
    {
        HudfixInactive,   // draws while HUDFix is not looking
        HudfixActive,     // draws while it looks
        HudfixRejected,   // candidates refused by size or format
        HudfixCandidate,  // candidates that pass
        HudfixCaptured,   // captured
        ListUnknown,      // draws in a list whose bindings are not known
        TargetNone,       // draws without a render target
        TargetUnknown,    // draws to a target that is not of the size of the screen, or not known
        CounterCount
    };

    static void Request(const std::filesystem::path& root);
    static bool Active() { return _active.load(std::memory_order_relaxed); }
    static bool Busy() { return _active.load() || _finishing.load(); }
    static std::wstring Folder();

    static void Count(Counter counter)
    {
        if (Active())
            _counters[counter].fetch_add(1, std::memory_order_relaxed);
    }

    // After a draw (kind 'D' or 'I') or a dispatch ('C')
    static void Draw(ID3D12GraphicsCommandList* list, char kind, uint32_t vertices, uint32_t instances,
                     const std::vector<Tex>& targets, const std::vector<Tex>& inputs);
    // Something else worth a line: the upscaler, what the generator received
    static void Note(ID3D12GraphicsCommandList* list, const std::string& text);
    // Before the game's present: the frame ends
    static void Present();

  private:
    inline static std::atomic<bool> _active { false }, _finishing { false };
    inline static std::atomic<uint32_t> _counters[CounterCount] {};

    static void Snapshot(ID3D12GraphicsCommandList* list, const Tex& tex, uint32_t draw);
    static void Finish();
};
