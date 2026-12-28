#pragma once

// EVOLUTION-593 test bench: records what the frame generator sees, frame after frame, for the offline bench
// (tools/banco). Each frame becomes one file, frame_NNNNN.evo, in <game>\EVOLUTION-593\Banco\<date-time>\:
//
//   "EVO1"                         magic
//   uint32 version (1), uint32 imageCount
//   uint64 frameId
//   float  mvScaleX, mvScaleY, mvAreaW, mvAreaH, depthAreaW, depthAreaH
//   uint32 invertedDepth, hasHudless
//   then per image: char tag[4] ("PRES", "BASE", "MOTN", "DPTH"), uint32 width, height, dxgiFormat, rowBytes,
//                   followed by height rows of rowBytes bytes (tightly packed)
//
// The GPU copies into readback buffers inside the generator's command list; a slot is read back several frames later
// (the copy is long done by then) and written to disk by a thread of its own, so the game never waits for the disk.

#include <d3d12.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class EvoCapture_Dx12
{
  public:
    struct Image
    {
        char tag[4];
        ID3D12Resource* resource = nullptr;
        D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    };

    struct Meta
    {
        uint64_t frameId = 0;
        float mvScaleX = 1, mvScaleY = 1, mvAreaW = 0, mvAreaH = 0, depthAreaW = 0, depthAreaH = 0;
        bool invertedDepth = false, hasHudless = false;
    };

    // From the menu: record 'frames' frames into a new folder under 'root', from three seconds after the menu is closed (a
    // sound tells when it begins, another when all is on the disk): nobody can move the game with the menu open
    static void Request(int frames, const std::filesystem::path& root);
    static int Remaining() { return _remaining.load(); }
    static int Written() { return _written.load(); }
    static bool Waiting() { return _armed.load() > 0; }
    static bool Busy() { return _armed.load() > 0 || _remaining.load() > 0 || _queued.load() > 0; }
    static std::wstring Folder();

    // From the generator, once per generated frame: copies this frame's images if a recording is on, and reads back
    // the slots that are old enough
    void Frame(ID3D12Device* device, ID3D12GraphicsCommandList* cmdList, const Image* images, uint32_t count, const Meta& meta);

    ~EvoCapture_Dx12();

  private:
    static constexpr int kSlots = 8;
    static constexpr int kReadAfter = 6; // frames between the copy and the read back

    struct Part
    {
        char tag[4];
        uint32_t width = 0, height = 0, format = 0, rows = 0;
        uint64_t offset = 0, rowPitch = 0, rowBytes = 0;
    };

    struct Slot
    {
        ID3D12Resource* buffer = nullptr;
        uint64_t size = 0;
        std::vector<Part> parts;
        Meta meta;
        int age = -1; // -1: free
        int index = 0;
    };

    Slot _slots[kSlots];

    void ReadBack(Slot& slot);

    // Shared with the menu and the writing thread
    static std::atomic<int> _armed; // frames asked for, waiting for the menu to be closed
    static std::atomic<int> _wanted;
    static std::atomic<int> _remaining, _written, _queued, _next;
    static std::mutex _lock;
    static std::filesystem::path _folder;
    static std::deque<std::pair<std::filesystem::path, std::vector<uint8_t>>> _queue;
    static std::condition_variable _wake;
    static void Writer();
};
