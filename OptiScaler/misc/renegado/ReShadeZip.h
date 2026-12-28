#pragma once

// optiscaler-renegado: takes one file out of the zip that ReShade's setup program carries at its end.
// Portable (no Windows headers) so it can be tested on its own. Inflate: stb_image (public domain / MIT).

#include <cstdint>
#include <cstring>
#include <string>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb_image.h"

namespace RenReShadeZip
{
inline uint32_t Read(const std::string& d, size_t at, int bytes)
{
    uint32_t v = 0;
    for (int i = 0; i < bytes; ++i)
        v |= (uint32_t) (unsigned char) d[at + i] << (8 * i);
    return v;
}

inline uint32_t Crc32(const std::string& data)
{
    uint32_t c = 0xFFFFFFFFu;
    for (unsigned char b : data)
    {
        c ^= b;
        for (int k = 0; k < 8; ++k)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

inline bool SameName(const std::string& a, const char* b)
{
    if (a.size() != std::strlen(b))
        return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (((a[i] >= 'A' && a[i] <= 'Z') ? a[i] + 32 : a[i]) != ((b[i] >= 'A' && b[i] <= 'Z') ? b[i] + 32 : b[i]))
            return false;
    return true;
}

// The entry `name` of the zip appended to `file`; false when it isn't there or doesn't match its checksum
inline bool Extract(const std::string& file, const char* name, std::string& out)
{
    constexpr size_t kMaxEntry = 64u << 20;
    if (file.size() < 22)
        return false;

    for (size_t end = file.size() - 22 + 1; end-- > 0;)
    {
        if (Read(file, end, 4) != 0x06054b50)
            continue;

        const size_t count = Read(file, end + 10, 2);
        const size_t dirSize = Read(file, end + 12, 4);
        const size_t dirOffset = Read(file, end + 16, 4);
        if (dirSize > end || dirOffset > end - dirSize)
            continue;

        const size_t base = end - dirSize - dirOffset; // bytes in front of the zip: the setup program itself
        size_t at = base + dirOffset;

        for (size_t i = 0; i < count && at + 46 <= end && Read(file, at, 4) == 0x02014b50; ++i)
        {
            const uint32_t method = Read(file, at + 10, 2);
            const uint32_t crc = Read(file, at + 16, 4);
            const size_t packed = Read(file, at + 20, 4);
            const size_t size = Read(file, at + 24, 4);
            const size_t nameLength = Read(file, at + 28, 2);
            const size_t skip = nameLength + Read(file, at + 30, 2) + Read(file, at + 32, 2);
            const size_t local = base + Read(file, at + 42, 4);

            if (at + 46 + nameLength > end)
                return false;

            if (SameName(file.substr(at + 46, nameLength), name))
            {
                if (local + 30 > file.size() || Read(file, local, 4) != 0x04034b50 || size == 0 || size > kMaxEntry)
                    return false;

                const size_t data = local + 30 + Read(file, local + 26, 2) + Read(file, local + 28, 2);
                if (data > file.size() || packed > file.size() - data)
                    return false;

                if (method == 0 && packed == size)
                    out.assign(file, data, size);
                else if (method == 8)
                {
                    out.assign(size, '\0');
                    if (stbi_zlib_decode_noheader_buffer(out.data(), (int) size, file.data() + data, (int) packed) !=
                        (int) size)
                        return false;
                }
                else
                    return false;

                return Crc32(out) == crc;
            }

            at += 46 + skip;
        }
    }

    return false;
}

// A 64-bit Windows DLL, by its headers
inline bool IsX64Dll(const std::string& d)
{
    if (d.size() < 0x1000 || d[0] != 'M' || d[1] != 'Z')
        return false;
    const size_t pe = Read(d, 0x3C, 4);
    if (pe > d.size() - 24 || Read(d, pe, 4) != 0x00004550)
        return false;
    return Read(d, pe + 4, 2) == 0x8664 && (Read(d, pe + 22, 2) & 0x2000) != 0;
}
} // namespace RenReShadeZip
