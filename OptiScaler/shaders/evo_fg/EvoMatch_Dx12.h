#pragma once

// EVOLUTION-593: is the image without the HUD that the game hands over really this frame's? Some come with another colour,
// from another moment or black, and then the generator would take the whole picture for HUD and show it still. A few lines
// of both images are compared on the CPU, some frames later (nobody waits for them); while they don't match, the generator
// works with the presented image alone, as if there were no HUD-less one.

#include <d3d12.h>
#include <d3dx/d3dx12.h>
#include <DirectXPackedVector.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

class EvoMatch_Dx12
{
  public:
    // Both images readable as copy sources. True while the HUD-less image can be trusted
    bool Check(ID3D12Device* device, ID3D12GraphicsCommandList* cmdList, ID3D12Resource* hudless, ID3D12Resource* present)
    {
        if (_frame++ % kEvery != 0)
            return _good;

        const auto desc = present->GetDesc();
        const int kind = Kind(desc.Format);
        if (kind == 0) // a format not known here: as before, trusted
            return _good = true;

        Slot& slot = _slots[_next];
        _next = (_next + 1) % kSlots;
        if (slot.used && slot.width == desc.Width && slot.format == desc.Format) // written kSlots * kEvery frames ago
            Judge(slot, kind);

        const UINT rowBytes = (UINT) (desc.Width * (kind == 3 ? 8 : 4));
        const UINT pitch = (rowBytes + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1) & ~(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1);
        const UINT step = (pitch + D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1) & ~(D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1);
        slot.used = false;
        if (slot.buffer == nullptr || slot.step != step)
        {
            DeferredRelease::Release(slot.buffer);
            slot.buffer = nullptr;
            const auto heap = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_READBACK);
            const auto size = CD3DX12_RESOURCE_DESC::Buffer((UINT64) step * kRows * 2);
            if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &size, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                       IID_PPV_ARGS(&slot.buffer))))
                return _good;
            slot.buffer->SetName(L"EvoFg_Match");
        }
        slot.step = step, slot.width = desc.Width, slot.format = desc.Format;

        for (UINT r = 0; r < kRows * 2; r++)
        {
            const UINT y = (UINT) ((r / 2 * 2 + 1) * (UINT64) desc.Height / (kRows * 2));
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT foot {};
            foot.Offset = (UINT64) step * r;
            foot.Footprint = { desc.Format, (UINT) desc.Width, 1, 1, pitch };
            const CD3DX12_TEXTURE_COPY_LOCATION to(slot.buffer, foot), from(r % 2 == 0 ? hudless : present, 0);
            const D3D12_BOX box { 0, y, 0, (UINT) desc.Width, y + 1, 1 };
            cmdList->CopyTextureRegion(&to, 0, 0, 0, &from, &box);
        }
        slot.used = true;
        return _good;
    }

    float Share() const { return _share; } // how much of the picture differed the last time

    ~EvoMatch_Dx12()
    {
        for (auto& slot : _slots)
            DeferredRelease::Release(slot.buffer);
    }

  private:
    static constexpr UINT kEvery = 8, kSlots = 2, kRows = 16;

    struct Slot
    {
        ID3D12Resource* buffer = nullptr;
        UINT step = 0;
        UINT64 width = 0;
        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
        bool used = false;
    };

    Slot _slots[kSlots];
    UINT _next = 0, _votes = 0;
    uint64_t _frame = 0;
    float _share = 0.0f;
    bool _good = true;

    static int Kind(DXGI_FORMAT format)
    {
        switch (format)
        {
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
            return 1;
        case DXGI_FORMAT_R10G10B10A2_UNORM:
            return 2;
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
            return 3;
        default:
            return 0;
        }
    }

    static bool Differs(const uint8_t* a, const uint8_t* b, int kind)
    {
        for (int k = 0; k < 3; k++)
        {
            if (kind == 1 && std::abs(a[k] - b[k]) > 9)
                return true;
            if (kind == 2)
            {
                const int x = (*(const uint32_t*) a >> (10 * k)) & 1023, y = (*(const uint32_t*) b >> (10 * k)) & 1023;
                if (std::abs(x - y) > 36)
                    return true;
            }
            if (kind == 3)
            {
                const float x = DirectX::PackedVector::XMConvertHalfToFloat(((const uint16_t*) a)[k]);
                const float y = DirectX::PackedVector::XMConvertHalfToFloat(((const uint16_t*) b)[k]);
                if (std::fabs(x - y) > 0.02f + 0.08f * std::max(std::fabs(x), std::fabs(y)))
                    return true;
            }
        }
        return false;
    }

    void Judge(const Slot& slot, int kind)
    {
        uint8_t* data = nullptr;
        if (FAILED(slot.buffer->Map(0, nullptr, (void**) &data)) || data == nullptr)
            return;
        const UINT size = kind == 3 ? 8 : 4;
        UINT different = 0, all = 0;
        for (UINT r = 0; r < kRows; r++)
        {
            const uint8_t *a = data + (size_t) slot.step * r * 2, *b = a + slot.step;
            for (UINT64 x = 0; x < slot.width; x += 3, all++)
                different += Differs(a + x * size, b + x * size, kind);
        }
        const D3D12_RANGE nothing { 0, 0 };
        slot.buffer->Unmap(0, &nothing);

        _share = (float) different / (float) std::max(all, 1u);
        const bool good = _share < (_good ? 0.35f : 0.25f); // the HUD never covers that much, except in menus
        _votes = good != _good ? _votes + 1 : 0;
        if (_votes < 2) // two in a row, a flash does not count
            return;
        _votes = 0;
        _good = good;
        LOG_INFO("EVOLUTION-593 FG: the image without the HUD {} the one on screen ({:.0f}% differs){}", good ? "matches" : "does not match",
                 _share * 100.0f, good ? ", used" : ", not used");
    }
};
