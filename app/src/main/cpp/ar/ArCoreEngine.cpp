#include "ar/ArCoreEngine.h"
#include <android/sensor.h>
#include <android/looper.h>
#include <GLES3/gl3.h>
#include <cstring>
#include <chrono>

namespace terra {

// ---------------- SensorThread: gyro+accel maksimal chastotada ----------------
bool SensorThread::start() {
    if (running_.exchange(true)) return true;
    th_ = std::thread([this] { run(); });
    return true;
}
void SensorThread::stop() {
    if (!running_.exchange(false)) return;
    if (th_.joinable()) th_.join();
}
SensorThread::Snapshot SensorThread::snapshot() {
    std::lock_guard<std::mutex> lk(mu_);
    return {fusion_.q, fusion_.speed, hz_.load(), fusion_.valid};
}
void SensorThread::run() {
    ALooper* looper = ALooper_prepare(0);
    ASensorManager* mgr = ASensorManager_getInstanceForPackage("com.terra.arstudio");
    if (!mgr || !looper) { TLOGE("SensorManager mavjud emas"); running_.store(false); return; }
    const ASensor* gyro = ASensorManager_getDefaultSensor(mgr, ASENSOR_TYPE_GYROSCOPE);
    const ASensor* accel = ASensorManager_getDefaultSensor(mgr, ASENSOR_TYPE_ACCELEROMETER);
    if (!gyro || !accel) { TLOGE("Gyro/Accel topilmadi"); running_.store(false); return; }
    ASensorEventQueue* queue = ASensorManager_createEventQueue(mgr, looper, 1, nullptr, nullptr);
    if (!queue) { running_.store(false); return; }
    ASensorEventQueue_enableSensor(queue, gyro);
    ASensorEventQueue_enableSensor(queue, accel);
    // 1000 Hz = 1000 us; sensor minDelay bundan katta bo'lsa — o'z maksimumi
    int gyroDelay = std::max(1000, ASensor_getMinDelay(gyro));
    int accelDelay = std::max(1000, ASensor_getMinDelay(accel));
    ASensorEventQueue_setEventRate(queue, gyro, gyroDelay);
    ASensorEventQueue_setEventRate(queue, accel, accelDelay);
    TLOGI("Sensor oqimi: gyro %d us, accel %d us", gyroDelay, accelDelay);

    float g[3] = {0, 0, 0}, a[3] = {0, 9.81f, 0};
    int64_t lastGyroTs = 0;
    int rateCount = 0;
    auto rateStart = std::chrono::steady_clock::now();
    ASensorEvent events[128];
    while (running_.load()) {
        ALooper_pollOnce(2, nullptr, nullptr, nullptr);
        ssize_t n;
        while ((n = ASensorEventQueue_getEvents(queue, events, 128)) > 0) {
            for (ssize_t i = 0; i < n; ++i) {
                const ASensorEvent& e = events[i];
                if (e.type == ASENSOR_TYPE_ACCELEROMETER) {
                    a[0] = e.data[0]; a[1] = e.data[1]; a[2] = e.data[2];
                } else if (e.type == ASENSOR_TYPE_GYROSCOPE) {
                    g[0] = e.data[0]; g[1] = e.data[1]; g[2] = e.data[2];
                    float dt = lastGyroTs ? float(e.timestamp - lastGyroTs) * 1e-9f : 0.001f;
                    lastGyroTs = e.timestamp;
                    std::lock_guard<std::mutex> lk(mu_);
                    fusion_.update(g, a, dt);
                    ++rateCount;
                }
            }
        }
        auto now = std::chrono::steady_clock::now();
        float sec = std::chrono::duration<float>(now - rateStart).count();
        if (sec >= 1.0f) { hz_.store(float(rateCount) / sec); rateCount = 0; rateStart = now; }
    }
    ASensorEventQueue_disableSensor(queue, gyro);
    ASensorEventQueue_disableSensor(queue, accel);
    ASensorManager_destroyEventQueue(mgr, queue);
}

// ---------------- ArCoreEngine ----------------
const char* ArCoreEngine::statusText(ArStatus s) const {
    switch (s) {
        case AR_SUCCESS: return "OK";
        case AR_ERROR_CAMERA_PERMISSION_NOT_GRANTED: return "Kamera ruxsati berilmagan";
        case AR_ERROR_CAMERA_NOT_AVAILABLE: return "Kamera band";
        case AR_UNAVAILABLE_ARCORE_NOT_INSTALLED: return "ARCore (Google Play Services for AR) o'rnatilmagan";
        case AR_UNAVAILABLE_DEVICE_NOT_COMPATIBLE: return "Qurilma ARCore bilan mos emas";
        case AR_UNAVAILABLE_APK_TOO_OLD: return "ARCore APK juda eski — yangilang";
        case AR_UNAVAILABLE_SDK_TOO_OLD: return "ARCore APK bu SDK ni qo'llamaydi";
        case AR_UNAVAILABLE_USER_DECLINED_INSTALLATION: return "ARCore o'rnatish rad etildi";
        case AR_ERROR_SESSION_UNSUPPORTED: return "Sessiya qo'llab-quvvatlanmaydi";
        case AR_ERROR_MISSING_GL_CONTEXT: return "GL kontekst yo'q";
        case AR_ERROR_TEXTURE_NOT_SET: return "Kamera teksturasi sozlanmagan";
        default: return "ARCore xatosi";
    }
}

bool ArCoreEngine::createSession(JNIEnv* env, jobject appContext, unsigned cameraTex) {
    std::lock_guard<std::mutex> lk(sessionMu_);
    if (session_) return true;
    cameraTex_ = cameraTex;
    ArStatus st = ArSession_create(env, appContext, &session_);
    if (st != AR_SUCCESS || !session_) {
        std::lock_guard<std::mutex> sl(statusMu_);
        statusMsg_ = statusText(st);
        TLOGE("ArSession_create: %d", int(st));
        return false;
    }
    int32_t depthOk = 0;
    ArSession_isDepthModeSupported(session_, AR_DEPTH_MODE_AUTOMATIC, &depthOk);
    depthEnabled_ = depthOk != 0;

    ArConfig* config = nullptr;
    ArConfig_create(session_, &config);
    ArConfig_setDepthMode(session_, config, depthEnabled_ ? AR_DEPTH_MODE_AUTOMATIC : AR_DEPTH_MODE_DISABLED);
    ArConfig_setLightEstimationMode(session_, config, AR_LIGHT_ESTIMATION_MODE_ENVIRONMENTAL_HDR);
    ArConfig_setPlaneFindingMode(session_, config, AR_PLANE_FINDING_MODE_HORIZONTAL_AND_VERTICAL);
    ArConfig_setUpdateMode(session_, config, AR_UPDATE_MODE_BLOCKING);
    ArConfig_setFocusMode(session_, config, AR_FOCUS_MODE_FIXED);
    st = ArSession_configure(session_, config);
    if (st != AR_SUCCESS && depthEnabled_) {
        // Depth bilan konfiguratsiya o'tmasa — depthsiz qayta urinamiz
        depthEnabled_ = false;
        ArConfig_setDepthMode(session_, config, AR_DEPTH_MODE_DISABLED);
        st = ArSession_configure(session_, config);
    }
    ArConfig_destroy(config);
    if (st != AR_SUCCESS) {
        std::lock_guard<std::mutex> sl(statusMu_);
        statusMsg_ = statusText(st);
        ArSession_destroy(session_); session_ = nullptr;
        return false;
    }
    ArSession_setCameraTextureName(session_, cameraTex_);
    ArFrame_create(session_, &frame_);
    ArPose_create(session_, nullptr, &camPose_);
    ArPose_create(session_, nullptr, &sensorPose_);
    ArPose_create(session_, nullptr, &anchorPose_);
    ArHitResultList_create(session_, &hitList_);
    ArHitResult_create(session_, &hit_);
    ArLightEstimate_create(session_, &light_);
    {
        std::lock_guard<std::mutex> sl(statusMu_);
        statusMsg_ = "Sessiya tayyor";
    }
    if (wantRunning_.load()) {
        ArStatus rs = ArSession_resume(session_);
        running_ = rs == AR_SUCCESS;
        if (!running_) {
            std::lock_guard<std::mutex> sl(statusMu_);
            statusMsg_ = statusText(rs);
        }
    }
    TLOGI("ARCore sessiya yaratildi (depth=%d)", int(depthEnabled_));
    return true;
}

void ArCoreEngine::destroySession(bool glValid) {
    std::lock_guard<std::mutex> lk(sessionMu_);
    if (!session_) return;
    if (running_) { ArSession_pause(session_); running_ = false; }
    if (anchor_) { ArAnchor_detach(session_, anchor_); ArAnchor_release(anchor_); anchor_ = nullptr; }
    anchorValid_ = false;
    if (light_) { ArLightEstimate_destroy(light_); light_ = nullptr; }
    if (hit_) { ArHitResult_destroy(hit_); hit_ = nullptr; }
    if (hitList_) { ArHitResultList_destroy(hitList_); hitList_ = nullptr; }
    if (anchorPose_) { ArPose_destroy(anchorPose_); anchorPose_ = nullptr; }
    if (sensorPose_) { ArPose_destroy(sensorPose_); sensorPose_ = nullptr; }
    if (camPose_) { ArPose_destroy(camPose_); camPose_ = nullptr; }
    if (frame_) { ArFrame_destroy(frame_); frame_ = nullptr; }
    if (glValid && depthTex_) { glDeleteTextures(1, &depthTex_); }
    depthTex_ = 0; depthTexW_ = depthTexH_ = 0;
    ArSession_destroy(session_);
    session_ = nullptr;
    hasRef_ = false;
}

void ArCoreEngine::resume() {
    wantRunning_.store(true);
    std::lock_guard<std::mutex> lk(sessionMu_);
    if (session_ && !running_) {
        ArStatus st = ArSession_resume(session_);
        running_ = st == AR_SUCCESS;
        std::lock_guard<std::mutex> sl(statusMu_);
        statusMsg_ = running_ ? "Skanerlang va ekranga bosing" : statusText(st);
    }
}
void ArCoreEngine::pause() {
    wantRunning_.store(false);
    std::lock_guard<std::mutex> lk(sessionMu_);
    if (session_ && running_) { ArSession_pause(session_); running_ = false; }
}
void ArCoreEngine::setSurface(int w, int h) { surfaceW_ = std::max(1, w); surfaceH_ = std::max(1, h); }
void ArCoreEngine::requestTap(float x, float y) { tapX_.store(x); tapY_.store(y); tapPending_.store(true); }
void ArCoreEngine::requestPlaceCenter() { requestTap(float(surfaceW_) * 0.5f, float(surfaceH_) * 0.55f); }
void ArCoreEngine::resetAnchor() { resetPending_.store(true); }

void ArCoreEngine::placeAt(float x, float y) {
    if (!session_ || !frame_) return;
    ArFrame_hitTest(session_, frame_, x, y, hitList_);
    int32_t n = 0;
    ArHitResultList_getSize(session_, hitList_, &n);
    for (int32_t i = 0; i < n; ++i) {
        ArHitResultList_getItem(session_, hitList_, i, hit_);
        ArTrackable* tr = nullptr;
        ArHitResult_acquireTrackable(session_, hit_, &tr);
        ArTrackableType type = AR_TRACKABLE_NOT_VALID;
        if (tr) ArTrackable_getType(session_, tr, &type);
        bool good = type == AR_TRACKABLE_PLANE || type == AR_TRACKABLE_DEPTH_POINT || type == AR_TRACKABLE_POINT;
        if (tr) ArTrackable_release(tr);
        if (!good) continue;
        ArAnchor* newAnchor = nullptr;
        ArStatus st = ArHitResult_acquireNewAnchor(session_, hit_, &newAnchor);
        if (st == AR_SUCCESS && newAnchor) {
            if (anchor_) { ArAnchor_detach(session_, anchor_); ArAnchor_release(anchor_); }
            anchor_ = newAnchor;
            ArAnchor_getPose(session_, anchor_, anchorPose_);
            float m[16];
            ArPose_getMatrix(session_, anchorPose_, m);
            anchorPos_ = {m[12], m[13], m[14]};
            anchorValid_ = true;
            std::lock_guard<std::mutex> sl(statusMu_);
            statusMsg_ = "Uy joylashtirildi — World Lock faol";
        }
        return;
    }
    std::lock_guard<std::mutex> sl(statusMu_);
    statusMsg_ = "Sirt topilmadi — telefonni sekin harakatlantiring";
}

FrameData ArCoreEngine::update(int displayRotation, const SensorThread::Snapshot& imu) {
    FrameData fd;
    std::memcpy(fd.view, mIdentity().m, 64);
    std::memcpy(fd.proj, mIdentity().m, 64);
    std::memcpy(fd.sh, fallbackSh_, sizeof(fallbackSh_));
    std::lock_guard<std::mutex> lk(sessionMu_);
    if (!session_ || !running_ || !frame_) return fd;

    if (resetPending_.exchange(false) && anchor_) {
        ArAnchor_detach(session_, anchor_);
        ArAnchor_release(anchor_);
        anchor_ = nullptr; anchorValid_ = false;
        std::lock_guard<std::mutex> sl(statusMu_);
        statusMsg_ = "Anchor o'chirildi — qayta joylang";
    }

    ArSession_setDisplayGeometry(session_, displayRotation, surfaceW_, surfaceH_);
    ArStatus st = ArSession_update(session_, frame_);
    if (st != AR_SUCCESS) {
        std::lock_guard<std::mutex> sl(statusMu_);
        statusMsg_ = statusText(st);
        if (hasRef_) {
            std::memcpy(fd.view, lastView_, 64);
            std::memcpy(fd.proj, lastProj_, 64);
            fd.sessionOk = true;
            fd.anchorValid = anchorValid_;
            fd.anchorPos[0] = anchorPos_.x; fd.anchorPos[1] = anchorPos_.y; fd.anchorPos[2] = anchorPos_.z;
        }
        return fd;
    }
    fd.sessionOk = true;

    int64_t ts = 0;
    ArFrame_getTimestamp(session_, frame_, &ts);
    if (lastTs_ > 0 && ts > lastTs_) {
        float dt = float(ts - lastTs_) * 1e-9f;
        if (dt > 1e-4f) {
            float inst = 1.0f / dt;
            float old = fps_.load();
            fps_.store(old > 0 ? old * 0.9f + inst * 0.1f : inst);
        }
    }
    lastTs_ = ts;

    ArCamera* camera = nullptr;
    ArFrame_acquireCamera(session_, frame_, &camera);
    ArTrackingState tsState = AR_TRACKING_STATE_PAUSED;
    ArCamera_getTrackingState(session_, camera, &tsState);
    fd.tracking = tsState == AR_TRACKING_STATE_TRACKING;

    if (fd.tracking) {
        ArCamera_getViewMatrix(session_, camera, fd.view);
        ArCamera_getProjectionMatrix(session_, camera, 0.05f, 120.0f, fd.proj);
        ArCamera_getPose(session_, camera, camPose_);
        float pm[16];
        ArPose_getMatrix(session_, camPose_, pm);
        fd.camPos[0] = pm[12]; fd.camPos[1] = pm[13]; fd.camPos[2] = pm[14];
        std::memcpy(lastView_, fd.view, 64);
        std::memcpy(lastProj_, fd.proj, 64);
        std::memcpy(refCamPose_.m, pm, 64);
        ArFrame_getAndroidSensorPose(session_, frame_, sensorPose_);
        float sm[16];
        ArPose_getMatrix(session_, sensorPose_, sm);
        M4 sm4{}; std::memcpy(sm4.m, sm, 64);
        refSensorQ_ = qFromM4(sm4);
        refImuQ_ = imu.q;
        hasRef_ = true;
        {
            std::lock_guard<std::mutex> sl(statusMu_);
            trackMsg_ = "TRACKING";
        }
    } else {
        ArTrackingFailureReason reason = AR_TRACKING_FAILURE_REASON_NONE;
        ArCamera_getTrackingFailureReason(session_, camera, &reason);
        const char* rtxt = "Tracking pauza";
        switch (reason) {
            case AR_TRACKING_FAILURE_REASON_INSUFFICIENT_LIGHT: rtxt = "Yorug'lik yetarli emas"; break;
            case AR_TRACKING_FAILURE_REASON_EXCESSIVE_MOTION: rtxt = "Juda tez harakat — sekinroq"; break;
            case AR_TRACKING_FAILURE_REASON_INSUFFICIENT_FEATURES: rtxt = "Sirt detallari kam"; break;
            case AR_TRACKING_FAILURE_REASON_CAMERA_UNAVAILABLE: rtxt = "Kamera band"; break;
            case AR_TRACKING_FAILURE_REASON_BAD_STATE: rtxt = "Ichki holat xatosi"; break;
            default: break;
        }
        {
            std::lock_guard<std::mutex> sl(statusMu_);
            trackMsg_ = rtxt;
        }
        // IMU-only fallback: pozitsiya muzlatiladi, orientatsiya 1000Hz fusion'dan
        if (hasRef_) {
            Quat dq = qMul(refSensorQ_, qMul(qMul(imu.q, qConj(refImuQ_)), qConj(refSensorQ_)));
            M4 rot = mFromQuatPos(qNorm(dq), {0, 0, 0});
            M4 newCam = mMul(rot, refCamPose_);
            newCam.m[12] = refCamPose_.m[12];
            newCam.m[13] = refCamPose_.m[13];
            newCam.m[14] = refCamPose_.m[14];
            M4 v = mRigidInverse(newCam);
            std::memcpy(fd.view, v.m, 64);
            std::memcpy(fd.proj, lastProj_, 64);
            fd.camPos[0] = newCam.m[12]; fd.camPos[1] = newCam.m[13]; fd.camPos[2] = newCam.m[14];
            fd.imuFallback = true;
            fd.fade = 0.88f;
        }
    }

    // Environmental HDR yorug'lik
    ArFrame_getLightEstimate(session_, frame_, light_);
    ArLightEstimateState ls = AR_LIGHT_ESTIMATE_STATE_NOT_VALID;
    ArLightEstimate_getState(session_, light_, &ls);
    if (ls == AR_LIGHT_ESTIMATE_STATE_VALID) {
        ArLightEstimate_getEnvironmentalHdrMainLightDirection(session_, light_, fd.lightDir);
        ArLightEstimate_getEnvironmentalHdrMainLightIntensity(session_, light_, fd.lightColor);
        ArLightEstimate_getEnvironmentalHdrAmbientSphericalHarmonics(session_, light_, fd.sh);
        fd.lightValid = true;
    }

    // Background + depth UV quad (NDC burchaklar -> texture-normalized)
    static const float ndc[8] = {-1, -1, 1, -1, -1, 1, 1, 1};
    ArFrame_transformCoordinates2d(session_, frame_,
        AR_COORDINATES_2D_OPENGL_NORMALIZED_DEVICE_COORDINATES, 4, ndc,
        AR_COORDINATES_2D_TEXTURE_NORMALIZED, fd.bgUv);
    std::memcpy(fd.depthUv, fd.bgUv, sizeof(fd.bgUv));

    // Depth API: 16-bit mm + confidence -> NEON -> RG16F
    if (fd.tracking && depthEnabled_) {
        ArImage* depth = nullptr;
        if (ArFrame_acquireDepthImage16Bits(session_, frame_, &depth) == AR_SUCCESS && depth) {
            int32_t w = 0, h = 0, stride = 0, len = 0;
            const uint8_t* data = nullptr;
            ArImage_getWidth(session_, depth, &w);
            ArImage_getHeight(session_, depth, &h);
            ArImage_getPlaneRowStride(session_, depth, 0, &stride);
            ArImage_getPlaneData(session_, depth, 0, &data, &len);
            if (w > 0 && h > 0 && w <= 1024 && h <= 1024 && data && stride >= w * 2 && len >= stride * h) {
                ArImage* conf = nullptr;
                const uint8_t* confData = nullptr;
                int32_t cw = 0, ch = 0, cstride = 0, clen = 0;
                bool haveConf = ArFrame_acquireRawDepthConfidenceImage(session_, frame_, &conf) == AR_SUCCESS && conf;
                if (haveConf) {
                    ArImage_getWidth(session_, conf, &cw);
                    ArImage_getHeight(session_, conf, &ch);
                    ArImage_getPlaneRowStride(session_, conf, 0, &cstride);
                    ArImage_getPlaneData(session_, conf, 0, &confData, &clen);
                    if (cw != w || ch != h || cstride < w || clen < cstride * h || !confData) { haveConf = false; }
                }
                depthCpu_.resize(size_t(w) * size_t(h) * 2);
                const uint8_t* dptr = data;
                const uint8_t* cptr = haveConf ? confData : nullptr;
                uint16_t* dst = depthCpu_.data();
                int hh = h, ww = w, ss = stride, cs = cstride;
                jobs_.parallelFor(size_t(hh), 16, [&](size_t b, size_t e) {
                    for (size_t y = b; y < e; ++y) {
                        const uint16_t* srcRow = reinterpret_cast<const uint16_t*>(dptr + y * size_t(ss));
                        const uint8_t* confRow = cptr ? cptr + y * size_t(cs) : nullptr;
                        depthRowToRG16F(srcRow, confRow, ww, dst + y * size_t(ww) * 2);
                    }
                });
                if (haveConf) ArImage_release(conf);
                if (!depthTex_) glGenTextures(1, &depthTex_);
                glBindTexture(GL_TEXTURE_2D, depthTex_);
                if (w != depthTexW_ || h != depthTexH_) {
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RG16F, w, h, 0, GL_RG, GL_HALF_FLOAT, depthCpu_.data());
                    depthTexW_ = w; depthTexH_ = h;
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                } else {
                    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RG, GL_HALF_FLOAT, depthCpu_.data());
                }
                glBindTexture(GL_TEXTURE_2D, 0);
                fd.depthTex = depthTex_;
                fd.depthW = w; fd.depthH = h;
                fd.depthValid = true;
                // Tez burilishda depth kechikadi — occlusion chegarasi kengaytiriladi
                fd.occTol = clampf(0.015f + imu.speed * 0.012f, 0.015f, 0.06f);
            }
            ArImage_release(depth);
        }
    }

    // Tap -> hit-test -> anchor (world lock)
    if (tapPending_.exchange(false) && fd.tracking)
        placeAt(tapX_.load(), tapY_.load());

    if (anchor_) {
        ArTrackingState as = AR_TRACKING_STATE_PAUSED;
        ArAnchor_getTrackingState(session_, anchor_, &as);
        if (as == AR_TRACKING_STATE_TRACKING) {
            ArAnchor_getPose(session_, anchor_, anchorPose_);
            float am[16];
            ArPose_getMatrix(session_, anchorPose_, am);
            anchorPos_ = {am[12], am[13], am[14]};
            anchorValid_ = true;
        } else if (as == AR_TRACKING_STATE_STOPPED) {
            ArAnchor_release(anchor_);
            anchor_ = nullptr;
            anchorValid_ = false;
            std::lock_guard<std::mutex> sl(statusMu_);
            statusMsg_ = "Anchor yo'qoldi — qayta joylang";
        }
        // PAUSED: oxirgi yaxshi pose muzlatiladi (siljish yo'q)
    }
    fd.anchorValid = anchorValid_;
    fd.anchorPos[0] = anchorPos_.x; fd.anchorPos[1] = anchorPos_.y; fd.anchorPos[2] = anchorPos_.z;

    ArCamera_release(camera);
    return fd;
}

std::string ArCoreEngine::status() const {
    std::lock_guard<std::mutex> sl(statusMu_);
    return statusMsg_ + "|" + trackMsg_;
}

} // namespace terra
