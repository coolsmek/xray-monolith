#pragma once

// Lightweight CPU BC1 (DXT1) encoder + DDS writer for Vulkan screenshots,
// save-game thumbnails (SM_FOR_GAMESAVE), and Lua TakeScreenshot exports.

// Encodes BGRA8 (0xAARRGGBB little-endian) pixels into opaque 4-color BC1 blocks
// (8 bytes per 4x4 block).
void vk_EncodeBC1(const u32* bgra, u32 width, u32 height, xr_vector<u8>& outBlocks);

// Writes a standard 128-byte DDS header + BC1 (DXT1) block payload to fs.
bool vk_WriteDDS_BC1(IWriter* fs, const u32* bgra, u32 width, u32 height);

// Writes a standard 128-byte DDS header + uncompressed A8R8G8B8 (BGRA8) payload to fs.
bool vk_WriteDDS_BGRA8(IWriter* fs, const u32* bgra, u32 width, u32 height);
