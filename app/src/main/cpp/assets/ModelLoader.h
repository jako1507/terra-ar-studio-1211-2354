// TERRA AR Studio — crash-proof .glb / .gltf / .obj yuklovchi.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "math/TerraMath.h"
#include "core/JobSystem.h"

namespace terra {

struct Vertex {
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
};

struct Material {
    float baseColor[4] = {0.82f, 0.80f, 0.78f, 1.0f};
    float emissive[3] = {0, 0, 0};
    float metallic = 0.0f;
    float roughness = 0.85f;
    int texture = -1;          // TextureData indeksi, -1 = yo'q
    int alphaMode = 0;         // 0 OPAQUE, 1 MASK, 2 BLEND
    float alphaCutoff = 0.5f;
    bool doubleSided = false;
};

struct TextureData {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    int wrapS = 0x2901, wrapT = 0x2901;   // GL_REPEAT
    int minFilter = 0x2703;               // GL_LINEAR_MIPMAP_LINEAR
    int magFilter = 0x2601;               // GL_LINEAR
};

struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    int material = 0;
};

struct Model {
    std::string name;
    std::vector<Mesh> meshes;
    std::vector<Material> materials;
    std::vector<TextureData> textures;
    V3 minB{0, 0, 0}, maxB{0, 0, 0};
    size_t triCount = 0;
    std::string note;
};

struct LoadResult {
    std::shared_ptr<Model> model;
    std::string error;   // bo'sh = muvaffaqiyat
};

class ModelLoader {
public:
    static constexpr size_t kMaxFileBytes = 200ull * 1024 * 1024;
    static LoadResult loadFromMemory(const uint8_t* data, size_t size, const std::string& name, JobSystem& jobs);
    static std::shared_ptr<Model> buildDemoHouse(JobSystem& jobs);
};

} // namespace terra
