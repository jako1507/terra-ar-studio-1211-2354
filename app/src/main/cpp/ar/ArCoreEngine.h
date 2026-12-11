// TERRA AR Studio — ARCore sessiya, Anchor world-lock, Depth, HDR yorug'lik,
// NDK sensor oqimi (1000 Hz gacha) va tracking-himoya fallback.
#pragma once
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "ar/arcore_c_api.h"
#include "math/TerraMath.h"
#include "core/JobSystem.h"
#include <jni.h>

namespace terra {

class SensorThread {
public:
    struct Snapshot { Quat q; float speed = 0; float hz = 0; bool valid = false; };
    ~SensorThread() { stop(); }
    bool start();
    void stop();
    Snapshot snapshot();
private:
    void run();
    std::thread th_;
    std::atomic<bool> running_{false};
    std::mutex mu_;
    ImuFusion fusion_;
    std::atomic<float> hz_{0};
};

struct FrameData {
    bool sessionOk = false;
    bool tracking = false;
    bool imuFallback = false;
    float view[16];
    float proj[16];
    float camPos[3] = {0, 0, 0};
    float bgUv[8];
    float depthUv[8];
    unsigned depthTex = 0;
    int depthW = 0, depthH = 0;
    bool depthValid = false;
    bool lightValid = false;
    float lightDir[3] = {-0.35f, 0.88f, -0.32f};
    float lightColor[3] = {1.6f, 1.58f, 1.5f};
    float sh[27];
    float occTol = 0.015f;
    bool anchorValid = false;
    float anchorPos[3] = {0, 0, 0};
    float fade = 1.0f;
};

class ArCoreEngine {
public:
    explicit ArCoreEngine(JobSystem& jobs) : jobs_(jobs) {
        for (int i = 0; i < 27; ++i) fallbackSh_[i] = 0;
        fallbackSh_[0] = 0.55f; fallbackSh_[1] = 0.56f; fallbackSh_[2] = 0.58f;
    }
    ~ArCoreEngine() { destroySession(false); }

    bool createSession(JNIEnv* env, jobject appContext, unsigned cameraTex);
    void destroySession(bool glValid);
    void resume();
    void pause();
    void setSurface(int w, int h);
    void requestTap(float x, float y);
    void requestPlaceCenter();
    void resetAnchor();

    FrameData update(int displayRotation, const SensorThread::Snapshot& imu);
    std::string status() const;
    bool depthEnabled() const { return depthEnabled_; }
    bool hasAnchor() const { return anchor_ != nullptr; }
    float fps() const { return fps_.load(); }

private:
    void placeAt(float x, float y);
    const char* statusText(ArStatus s) const;

    JobSystem& jobs_;
    std::mutex sessionMu_;
    ArSession* session_ = nullptr;
    ArFrame* frame_ = nullptr;
    ArPose* camPose_ = nullptr;
    ArPose* sensorPose_ = nullptr;
    ArPose* anchorPose_ = nullptr;
    ArHitResultList* hitList_ = nullptr;
    ArHitResult* hit_ = nullptr;
    ArLightEstimate* light_ = nullptr;
    ArAnchor* anchor_ = nullptr;

    std::atomic<bool> wantRunning_{false};
    bool running_ = false;
    bool depthEnabled_ = false;
    int surfaceW_ = 1, surfaceH_ = 1;
    unsigned cameraTex_ = 0;

    std::atomic<bool> tapPending_{false};
    std::atomic<float> tapX_{0}, tapY_{0};
    std::atomic<bool> resetPending_{false};

    // Tracking fallback referenslari
    bool hasRef_ = false;
    M4 refCamPose_ = mIdentity();
    float lastView_[16];
    float lastProj_[16];
    Quat refSensorQ_{}, refImuQ_{};
    int64_t lastTs_ = 0;
    std::atomic<float> fps_{0};

    // Anchor world-lock
    bool anchorValid_ = false;
    V3 anchorPos_{};

    // Depth GPU resurslari
    unsigned depthTex_ = 0;
    int depthTexW_ = 0, depthTexH_ = 0;
    std::vector<uint16_t> depthCpu_;

    mutable std::mutex statusMu_;
    std::string statusMsg_ = "Boshlanmoqda...";
    std::string trackMsg_ = "Kutilmoqda";
    float fallbackSh_[27];
};

} // namespace terra
