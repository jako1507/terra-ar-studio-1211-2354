// TERRA AR Studio — GLES 3.2 PBR renderer: kamera foni, GGX + SH HDR,
// depth occlusion, shadow map + contact shadow. ES 3.0 ga avtomatik fallback.
#pragma once
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include <GLES3/gl3.h>
#include "assets/ModelLoader.h"
#include "ar/ArCoreEngine.h"

namespace terra {

struct ModelParams {
    float length = 6.0f;   // X (metr)
    float width = 8.0f;    // Z (metr)
    float height = 5.5f;   // Y (metr)
    float rotation = 0.0f; // gradus
    float elevation = 0.0f;// metr (qavat / tom)
};

class PbrRenderer {
public:
    explicit PbrRenderer(JobSystem& jobs) : jobs_(jobs) {}
    bool initGL();
    void destroyGL();
    void resize(int w, int h) { w_ = w; h_ = h; }
    unsigned cameraTexture() const { return cameraTex_; }
    void setPendingModel(const std::shared_ptr<Model>& m);
    void drawFrame(const FrameData& fd, const ModelParams& params);
    std::string stats() const;
    void resetCpu();
private:
    struct Prog {
        GLuint id = 0;
        std::unordered_map<std::string, GLint> cache;
        GLint loc(const char* n) {
            auto it = cache.find(n);
            if (it != cache.end()) return it->second;
            GLint l = glGetUniformLocation(id, n);
            cache[n] = l;
            return l;
        }
    };
    struct GpuMesh { GLuint vao = 0, vbo = 0, ebo = 0; GLsizei count = 0; int material = 0; };
    struct GpuTex { GLuint id = 0; };

    bool makeProgram(Prog& p, const char* vs, const char* fs);
    void uploadPending();
    void releaseGpuModel();
    void drawMeshes(const FrameData& fd, const M4& model, const float* normalMat,
                    const M4& lightVP, bool blendPass, float fade);
    void setCommonUniforms(Prog& p, const FrameData& fd, const M4& lightVP, float fade);

    JobSystem& jobs_;
    int w_ = 1, h_ = 1;
    bool es32_ = true;
    bool glReady_ = false;
    unsigned cameraTex_ = 0;
    GLuint whiteTex_ = 0;
    GLuint quadVao_ = 0, quadVbo_ = 0;
    Prog bgProg_, pbrProg_, depthProg_, groundProg_;

    GLuint shadowFbo_ = 0, shadowTex_ = 0;
    static constexpr int kShadowSize = 1024;
    bool shadowOk_ = false;

    std::mutex pendingMu_;
    std::shared_ptr<Model> pending_;
    std::shared_ptr<Model> model_;
    std::vector<GpuMesh> gpuMeshes_;
    std::vector<GpuTex> gpuTex_;
    mutable std::mutex statsMu_;
    std::string statsMsg_ = "Model: yo'q";
};

} // namespace terra
