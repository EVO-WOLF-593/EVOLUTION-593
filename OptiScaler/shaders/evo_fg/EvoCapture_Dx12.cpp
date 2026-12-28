#include "pch.h"
#include "EvoCapture_Dx12.h"

#include <chrono>
#include <cstring>
#include <ctime>
#include <fstream>

#include <menu/menu_common.h>
#include <misc/DeferredRelease.h>

std::atomic<int> EvoCapture_Dx12::_armed { 0 };
std::atomic<int> EvoCapture_Dx12::_wanted { 0 };
std::atomic<int> EvoCapture_Dx12::_remaining { 0 };
std::atomic<int> EvoCapture_Dx12::_written { 0 };
std::atomic<int> EvoCapture_Dx12::_queued { 0 };
std::atomic<int> EvoCapture_Dx12::_next { 0 };
std::mutex EvoCapture_Dx12::_lock;
std::filesystem::path EvoCapture_Dx12::_folder;
std::deque<std::pair<std::filesystem::path, std::vector<uint8_t>>> EvoCapture_Dx12::_queue;
std::condition_variable EvoCapture_Dx12::_wake;

void EvoCapture_Dx12::Request(int frames, const std::filesystem::path& root)
{
    if (Busy() || frames <= 0)
        return;

    const std::time_t now = std::time(nullptr);
    std::tm local {};
    localtime_s(&local, &now);
    wchar_t name[64];
    wcsftime(name, 64, L"%Y-%m-%d_%H-%M-%S", &local);

    std::error_code ec;
    const auto folder = root / name;
    std::filesystem::create_directories(folder, ec);
    if (ec)
    {
        LOG_ERROR("EVOLUTION-593 bench: can't create {}", folder.string());
        return;
    }

    {
        std::lock_guard<std::mutex> guard(_lock);
        _folder = folder;
        static bool started = false; // one for all the recordings, it lives as long as the game
        if (!started)
            std::thread(Writer).detach();
        started = true;
    }

    _written = 0;
    _next = 0;
    _wanted = frames;
    _armed = frames;
    LOG_INFO("EVOLUTION-593 bench: will record {} frames into {}", frames, folder.string());
}

std::wstring EvoCapture_Dx12::Folder()
{
    std::lock_guard<std::mutex> guard(_lock);
    return _folder.wstring();
}

void EvoCapture_Dx12::Writer()
{
    for (;;)
    {
        std::pair<std::filesystem::path, std::vector<uint8_t>> item;
        {
            std::unique_lock<std::mutex> guard(_lock);
            _wake.wait(guard, [] { return !_queue.empty(); });
            item = std::move(_queue.front());
            _queue.pop_front();
        }

        std::ofstream out(item.first, std::ios::binary | std::ios::trunc);
        out.write((const char*) item.second.data(), (std::streamsize) item.second.size());
        if (!out.good())
            LOG_ERROR("EVOLUTION-593 bench: can't write {}", item.first.string());
        const bool last = ++_written == _wanted.load();
        _queued--;
        if (last)
            MessageBeep(MB_ICONASTERISK);
    }
}

void EvoCapture_Dx12::Frame(ID3D12Device* device, ID3D12GraphicsCommandList* cmdList, const Image* images, uint32_t count,
                             const Meta& meta)
{
    // Slots old enough are read back first, so their buffers can take this frame
    for (auto& slot : _slots)
    {
        if (slot.age < 0)
            continue;
        if (++slot.age > kReadAfter)
            ReadBack(slot);
    }

    if (_armed.load() > 0)
    {
        static std::chrono::steady_clock::time_point closed {};
        const auto now = std::chrono::steady_clock::now();
        if (MenuCommon::IsVisible() || closed == std::chrono::steady_clock::time_point {})
            closed = now;
        if (now - closed >= std::chrono::seconds(3))
        {
            closed = {};
            _remaining = _armed.exchange(0);
            MessageBeep(MB_OK);
            LOG_INFO("EVOLUTION-593 bench: recording now");
        }
    }

    if (_remaining.load() <= 0 || device == nullptr || cmdList == nullptr)
        return;

    Slot* free = nullptr;
    for (auto& slot : _slots)
        if (slot.age < 0)
        {
            free = &slot;
            break;
        }
    if (free == nullptr)
        return; // all slots still in flight: this frame is skipped, the next one is taken

    // Where each image goes in the readback buffer
    std::vector<Part> parts;
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints;
    uint64_t total = 0;
    for (uint32_t i = 0; i < count; i++)
    {
        if (images[i].resource == nullptr)
            continue;
        const auto desc = images[i].resource->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint {};
        UINT rows = 0;
        UINT64 rowBytes = 0, size = 0;
        device->GetCopyableFootprints(&desc, 0, 1, total, &footprint, &rows, &rowBytes, &size);
        Part part {};
        std::memcpy(part.tag, images[i].tag, 4);
        part.width = (uint32_t) desc.Width;
        part.height = desc.Height;
        part.format = (uint32_t) desc.Format;
        part.rows = rows;
        part.offset = footprint.Offset;
        part.rowPitch = footprint.Footprint.RowPitch;
        part.rowBytes = rowBytes;
        parts.push_back(part);
        footprints.push_back(footprint);
        total = (footprint.Offset + size + 511) & ~511ull;
    }

    // The slot's buffer grows when needed
    if (free->buffer == nullptr || free->size < total)
    {
        DeferredRelease::Release(free->buffer);
        free->buffer = nullptr;
        D3D12_HEAP_PROPERTIES heap {};
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC desc {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = total;
        desc.Height = 1;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                   IID_PPV_ARGS(&free->buffer))))
        {
            LOG_ERROR("EVOLUTION-593 bench: can't create a readback buffer of {} bytes", total);
            _remaining = 0;
            return;
        }
        free->buffer->SetName(L"EvoCapture_Readback");
        free->size = total;
    }

    size_t p = 0;
    for (uint32_t i = 0; i < count; i++)
    {
        if (images[i].resource == nullptr)
            continue;
        const auto& image = images[i];
        D3D12_RESOURCE_BARRIER barrier {};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = image.resource;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = image.state;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        if (image.state != D3D12_RESOURCE_STATE_COPY_SOURCE)
            cmdList->ResourceBarrier(1, &barrier);

        D3D12_TEXTURE_COPY_LOCATION dst {}, src {};
        dst.pResource = free->buffer;
        dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst.PlacedFootprint = footprints[p];
        src.pResource = image.resource;
        src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        src.SubresourceIndex = 0;
        cmdList->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);

        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        if (image.state != D3D12_RESOURCE_STATE_COPY_SOURCE)
            cmdList->ResourceBarrier(1, &barrier);
        p++;
    }

    free->parts = std::move(parts);
    free->meta = meta;
    free->age = 0;
    free->index = _next++;
    _remaining--;
}

void EvoCapture_Dx12::ReadBack(Slot& slot)
{
    slot.age = -1;
    void* mapped = nullptr;
    D3D12_RANGE range { 0, (SIZE_T) slot.size };
    if (slot.buffer == nullptr || FAILED(slot.buffer->Map(0, &range, &mapped)) || mapped == nullptr)
        return;

    std::vector<uint8_t> file;
    const auto put = [&](const void* data, size_t size)
    {
        const auto at = file.size();
        file.resize(at + size);
        std::memcpy(file.data() + at, data, size);
    };
    const auto put32 = [&](uint32_t v) { put(&v, 4); };
    const auto putF = [&](float v) { put(&v, 4); };

    put("EVO1", 4);
    put32(1);
    put32((uint32_t) slot.parts.size());
    put(&slot.meta.frameId, 8);
    putF(slot.meta.mvScaleX);
    putF(slot.meta.mvScaleY);
    putF(slot.meta.mvAreaW);
    putF(slot.meta.mvAreaH);
    putF(slot.meta.depthAreaW);
    putF(slot.meta.depthAreaH);
    put32(slot.meta.invertedDepth ? 1 : 0);
    put32(slot.meta.hasHudless ? 1 : 0);

    for (const auto& part : slot.parts)
    {
        put(part.tag, 4);
        put32(part.width);
        put32(part.height);
        put32(part.format);
        put32((uint32_t) part.rowBytes);
        const uint8_t* base = (const uint8_t*) mapped + part.offset;
        for (uint32_t row = 0; row < part.rows; row++)
            put(base + row * part.rowPitch, (size_t) part.rowBytes);
    }

    D3D12_RANGE none { 0, 0 };
    slot.buffer->Unmap(0, &none);

    wchar_t name[32];
    swprintf(name, 32, L"frame_%05d.evo", slot.index);
    {
        std::lock_guard<std::mutex> guard(_lock);
        _queue.emplace_back(_folder / name, std::move(file));
        _queued++;
    }
    _wake.notify_one();
}

EvoCapture_Dx12::~EvoCapture_Dx12()
{
    for (auto& slot : _slots)
        DeferredRelease::Release(slot.buffer);
}
