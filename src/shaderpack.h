#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

// Reads the shaders of an Unreal Engine 3 shader cache. The package is a series
// of LZO chunks; inside, each shader is a DXBC container stored as is or as an
// LZ4 block with a 14 byte header.

struct ShaderRef {
    uint32_t offset;      // of the stored bytes
    uint32_t stored;      // bytes stored
    uint32_t size;        // bytes of the DXBC container
    uint8_t stage;        // 0 pixel, 1 vertex, 2 geometry, 3 hull, 4 domain, 5 compute
    uint8_t compressed;
    uint8_t reserved[2];
};
struct TessSet { uint32_t vs, hs, ds; };   // indices of shaders drawn together

struct ShaderIndex {
    std::vector<ShaderRef> shaders;        // unique, in file order
    std::vector<TessSet> tess;
    std::vector<uint8_t> blobs;            // stored bytes of the unique shaders
    unsigned found = 0;                    // before removing repeated shaders
};

// Allocates out through alloc(size); returns the uncompressed size or 0.
size_t UnpackPackage(const uint8_t* d, size_t n, const std::function<uint8_t*(size_t)>& alloc);
void IndexShaders(const uint8_t* d, size_t n, ShaderIndex& out);
bool ReadShader(const uint8_t* blobs, size_t blobsSize, const ShaderRef& r, std::vector<uint8_t>& out);
const uint8_t* FindChunk(const uint8_t* dxbc, size_t n, const char* tag, uint32_t& size);
