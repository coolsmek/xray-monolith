#include "stdafx.h"
#include "vk_BC1Encoder.h"
#include <algorithm>
#include <cstring>

namespace
{
struct DDSPixelFormat
{
    u32 dwSize;
    u32 dwFlags;
    u32 dwFourCC;
    u32 dwRGBBitCount;
    u32 dwRBitMask;
    u32 dwGBitMask;
    u32 dwBBitMask;
    u32 dwABitMask;
};

struct DDSHeader
{
    u32            dwSize;
    u32            dwFlags;
    u32            dwHeight;
    u32            dwWidth;
    u32            dwPitchOrLinearSize;
    u32            dwDepth;
    u32            dwMipMapCount;
    u32            dwReserved1[11];
    DDSPixelFormat ddspf;
    u32            dwCaps;
    u32            dwCaps2;
    u32            dwCaps3;
    u32            dwCaps4;
    u32            dwReserved2;
};

constexpr u32 kDDSMagic           = 0x20534444u; // "DDS "
constexpr u32 kFourCC_DXT1        = 0x31545844u; // "DXT1"
constexpr u32 kDDSD_CAPS          = 0x00000001u;
constexpr u32 kDDSD_HEIGHT        = 0x00000002u;
constexpr u32 kDDSD_WIDTH         = 0x00000004u;
constexpr u32 kDDSD_PITCH         = 0x00000008u;
constexpr u32 kDDSD_PIXELFORMAT   = 0x00001000u;
constexpr u32 kDDSD_LINEARSIZE    = 0x00080000u;
constexpr u32 kDDPF_ALPHAPIXELS   = 0x00000001u;
constexpr u32 kDDPF_FOURCC        = 0x00000004u;
constexpr u32 kDDPF_RGB           = 0x00000040u;
constexpr u32 kDDSCAPS_TEXTURE    = 0x00001000u;

static inline u16 PackRGB565(int r, int g, int b)
{
    r = std::clamp(r, 0, 255);
    g = std::clamp(g, 0, 255);
    b = std::clamp(b, 0, 255);
    return (u16)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static inline void UnpackRGB565(u16 c, int& r, int& g, int& b)
{
    int r5 = (c >> 11) & 31;
    int g6 = (c >> 5)  & 63;
    int b5 =  c        & 31;
    r = (r5 << 3) | (r5 >> 2);
    g = (g6 << 2) | (g6 >> 4);
    b = (b5 << 3) | (b5 >> 2);
}

static void EncodeBC1Block(const u32 block[16], u8 out[8])
{
    int minR = 255, minG = 255, minB = 255;
    int maxR = 0,   maxG = 0,   maxB = 0;

    int pxR[16], pxG[16], pxB[16];
    for (int i = 0; i < 16; ++i)
    {
        const u32 p = block[i];
        const int b = (int)(p & 0xFFu);
        const int g = (int)((p >> 8) & 0xFFu);
        const int r = (int)((p >> 16) & 0xFFu);
        pxR[i] = r; pxG[i] = g; pxB[i] = b;
        if (r < minR) minR = r;
        if (g < minG) minG = g;
        if (b < minB) minB = b;
        if (r > maxR) maxR = r;
        if (g > maxG) maxG = g;
        if (b > maxB) maxB = b;
    }

    // Inset bounding box slightly (1/16) to improve RMS error on smooth gradients
    const int insetR = (maxR - minR) >> 4;
    const int insetG = (maxG - minG) >> 4;
    const int insetB = (maxB - minB) >> 4;
    minR = std::min(255, minR + insetR);
    minG = std::min(255, minG + insetG);
    minB = std::min(255, minB + insetB);
    maxR = std::max(0,   maxR - insetR);
    maxG = std::max(0,   maxG - insetG);
    maxB = std::max(0,   maxB - insetB);

    // Pick diagonal endpoints along the dominant correlation axis
    int c0R = maxR, c0G = maxG, c0B = maxB;
    int c1R = minR, c1G = minG, c1B = minB;

    u16 c0 = PackRGB565(c0R, c0G, c0B);
    u16 c1 = PackRGB565(c1R, c1G, c1B);

    if (c0 < c1)
        std::swap(c0, c1);

    u32 indices = 0;
    if (c0 != c1)
    {
        int palR[4], palG[4], palB[4];
        UnpackRGB565(c0, palR[0], palG[0], palB[0]);
        UnpackRGB565(c1, palR[1], palG[1], palB[1]);
        palR[2] = (2 * palR[0] + palR[1] + 1) / 3;
        palG[2] = (2 * palG[0] + palG[1] + 1) / 3;
        palB[2] = (2 * palB[0] + palB[1] + 1) / 3;
        palR[3] = (palR[0] + 2 * palR[1] + 1) / 3;
        palG[3] = (palG[0] + 2 * palG[1] + 1) / 3;
        palB[3] = (palB[0] + 2 * palB[1] + 1) / 3;

        for (int i = 0; i < 16; ++i)
        {
            int bestIdx = 0;
            int bestErr = INT_MAX;
            for (int k = 0; k < 4; ++k)
            {
                const int dr = pxR[i] - palR[k];
                const int dg = pxG[i] - palG[k];
                const int db = pxB[i] - palB[k];
                const int err = dr * dr + dg * dg + db * db;
                if (err < bestErr)
                {
                    bestErr = err;
                    bestIdx = k;
                }
            }
            indices |= (u32(bestIdx) << (2 * i));
        }
    }

    out[0] = (u8)(c0 & 0xFFu);
    out[1] = (u8)((c0 >> 8) & 0xFFu);
    out[2] = (u8)(c1 & 0xFFu);
    out[3] = (u8)((c1 >> 8) & 0xFFu);
    out[4] = (u8)(indices & 0xFFu);
    out[5] = (u8)((indices >> 8) & 0xFFu);
    out[6] = (u8)((indices >> 16) & 0xFFu);
    out[7] = (u8)((indices >> 24) & 0xFFu);
}
} // namespace

void vk_EncodeBC1(const u32* bgra, u32 width, u32 height, xr_vector<u8>& outBlocks)
{
    const u32 bw = (width  + 3) / 4;
    const u32 bh = (height + 3) / 4;
    outBlocks.resize((size_t)bw * (size_t)bh * 8);

    u8* dst = outBlocks.data();
    u32 block[16];

    for (u32 by = 0; by < bh; ++by)
    {
        for (u32 bx = 0; bx < bw; ++bx)
        {
            for (u32 dy = 0; dy < 4; ++dy)
            {
                const u32 sy = std::min(by * 4 + dy, height - 1);
                const u32* row = bgra + (size_t)sy * width;
                for (u32 dx = 0; dx < 4; ++dx)
                {
                    const u32 sx = std::min(bx * 4 + dx, width - 1);
                    block[dy * 4 + dx] = row[sx];
                }
            }
            EncodeBC1Block(block, dst);
            dst += 8;
        }
    }
}

bool vk_WriteDDS_BC1(IWriter* fs, const u32* bgra, u32 width, u32 height)
{
    if (!fs || !bgra || width == 0 || height == 0)
        return false;

    xr_vector<u8> blocks;
    vk_EncodeBC1(bgra, width, height, blocks);

    DDSHeader hdr{};
    hdr.dwSize              = sizeof(DDSHeader);
    hdr.dwFlags             = kDDSD_CAPS | kDDSD_HEIGHT | kDDSD_WIDTH | kDDSD_PIXELFORMAT | kDDSD_LINEARSIZE;
    hdr.dwHeight            = height;
    hdr.dwWidth             = width;
    hdr.dwPitchOrLinearSize = (u32)blocks.size();
    hdr.dwMipMapCount       = 1;
    hdr.ddspf.dwSize        = sizeof(DDSPixelFormat);
    hdr.ddspf.dwFlags       = kDDPF_FOURCC;
    hdr.ddspf.dwFourCC      = kFourCC_DXT1;
    hdr.dwCaps              = kDDSCAPS_TEXTURE;

    const u32 magic = kDDSMagic;
    fs->w(&magic, sizeof(magic));
    fs->w(&hdr, sizeof(hdr));
    fs->w(blocks.data(), (u32)blocks.size());
    return true;
}

bool vk_WriteDDS_BGRA8(IWriter* fs, const u32* bgra, u32 width, u32 height)
{
    if (!fs || !bgra || width == 0 || height == 0)
        return false;

    DDSHeader hdr{};
    hdr.dwSize              = sizeof(DDSHeader);
    hdr.dwFlags             = kDDSD_CAPS | kDDSD_HEIGHT | kDDSD_WIDTH | kDDSD_PIXELFORMAT | kDDSD_PITCH;
    hdr.dwHeight            = height;
    hdr.dwWidth             = width;
    hdr.dwPitchOrLinearSize = width * 4;
    hdr.dwMipMapCount       = 1;
    hdr.ddspf.dwSize        = sizeof(DDSPixelFormat);
    hdr.ddspf.dwFlags       = kDDPF_RGB | kDDPF_ALPHAPIXELS;
    hdr.ddspf.dwRGBBitCount = 32;
    hdr.ddspf.dwRBitMask    = 0x00FF0000u;
    hdr.ddspf.dwGBitMask    = 0x0000FF00u;
    hdr.ddspf.dwBBitMask    = 0x000000FFu;
    hdr.ddspf.dwABitMask    = 0xFF000000u;
    hdr.dwCaps              = kDDSCAPS_TEXTURE;

    const u32 magic = kDDSMagic;
    fs->w(&magic, sizeof(magic));
    fs->w(&hdr, sizeof(hdr));
    fs->w(bgra, width * height * 4);
    return true;
}
