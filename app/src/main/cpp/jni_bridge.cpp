// TERRA AR Studio — Kotlin <-> C++20 ko'prigi. Har bir JNI kirish nuqtasi
// try-catch bilan o'ralgan: native kod hech qachon crash tashlamaydi.
#include <jni.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include "core/JobSystem.h"
#include "math/TerraMath.h"
#include "ar/ArCoreEngine.h"
#include "assets/ModelLoader.h"
#include "renderer/PbrRenderer.h"

using namespace terra;

namespace {
JavaVM* gVm = nullptr;
jobject gAppCtx = nullptr;
std::unique_ptr<JobSystem> gJobs;
std::unique_ptr<SensorThread> gSensors;
std::unique_ptr<ArCoreEngine> gAr;
std::unique_ptr<PbrRenderer> gRenderer;

std::mutex gParamsMu;
ModelParams gTargets;
Kalman1D gSmooth[5];
bool gSmoothInit = false;

int gSurfaceW = 1, gSurfaceH = 1;

JNIEnv* getEnv(bool& attached) {
    attached = false;
    JNIEnv* env = nullptr;
    if (!gVm) return nullptr;
    jint r = gVm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    if (r == JNI_EDETACHED) {
        if (gVm->AttachCurrentThread(&env, nullptr) == JNI_OK) attached = true;
        else return nullptr;
    }
    return env;
}
void dropEnv(bool attached) { if (attached && gVm) gVm->DetachCurrentThread(); }

ModelParams smoothedParams() {
    ModelParams t;
    {
        std::lock_guard<std::mutex> lk(gParamsMu);
        t = gTargets;
    }
    if (!gSmoothInit) {
        gSmooth[0].update(t.length); gSmooth[1].update(t.width);
        gSmooth[2].update(t.height); gSmooth[3].update(t.rotation);
        gSmooth[4].update(t.elevation);
        gSmoothInit = true;
    }
    ModelParams s;
    s.length = std::max(0.05f, gSmooth[0].update(t.length));
    s.width = std::max(0.05f, gSmooth[1].update(t.width));
    s.height = std::max(0.05f, gSmooth[2].update(t.height));
    s.rotation = gSmooth[3].update(t.rotation);
    s.elevation = std::max(0.0f, gSmooth[4].update(t.elevation));
    return s;
}
} // namespace

extern "C" {

JNIEXPORT void JNICALL
Java_com_terra_arstudio_MainActivity_nativeInit(JNIEnv* env, jobject, jobject appContext) {
    try {
        env->GetJavaVM(&gVm);
        if (gAppCtx) env->DeleteGlobalRef(gAppCtx);
        gAppCtx = env->NewGlobalRef(appContext);
        gJobs = std::make_unique<JobSystem>();
        gSensors = std::make_unique<SensorThread>();
        gAr = std::make_unique<ArCoreEngine>(*gJobs);
        gRenderer = std::make_unique<PbrRenderer>(*gJobs);
        gSensors->start();
        gRenderer->setPendingModel(ModelLoader::buildDemoHouse(*gJobs));
        TLOGI("TERRA engine ishga tushdi");
    } catch (...) { TLOGE("nativeInit xato"); }
}

JNIEXPORT void JNICALL
Java_com_terra_arstudio_MainActivity_nativeOnResume(JNIEnv*, jobject) {
    try { if (gAr) gAr->resume(); } catch (...) { TLOGE("resume xato"); }
}

JNIEXPORT void JNICALL
Java_com_terra_arstudio_MainActivity_nativeOnPause(JNIEnv*, jobject) {
    try { if (gAr) gAr->pause(); } catch (...) { TLOGE("pause xato"); }
}

JNIEXPORT void JNICALL
Java_com_terra_arstudio_MainActivity_nativeOnSurfaceCreated(JNIEnv*, jobject) {
    try {
        if (!gRenderer || !gAr) return;
        if (!gRenderer->initGL()) return;
        bool attached = false;
        JNIEnv* env = getEnv(attached);
        if (env && gAppCtx) gAr->createSession(env, gAppCtx, gRenderer->cameraTexture());
        dropEnv(attached);
    } catch (...) { TLOGE("surfaceCreated xato"); }
}

JNIEXPORT void JNICALL
Java_com_terra_arstudio_MainActivity_nativeOnSurfaceChanged(JNIEnv*, jobject, jint w, jint h) {
    try {
        gSurfaceW = w; gSurfaceH = h;
        if (gRenderer) gRenderer->resize(w, h);
        if (gAr) gAr->setSurface(w, h);
    } catch (...) { TLOGE("surfaceChanged xato"); }
}

JNIEXPORT void JNICALL
Java_com_terra_arstudio_MainActivity_nativeOnDrawFrame(JNIEnv*, jobject, jint rotation) {
    try {
        if (!gRenderer || !gAr || !gSensors) return;
        auto imu = gSensors->snapshot();
        FrameData fd = gAr->update(rotation, imu);
        gRenderer->drawFrame(fd, smoothedParams());
    } catch (const std::exception& e) { TLOGE("draw xato: %s", e.what()); }
    catch (...) { TLOGE("draw noma'lum xato"); }
}

JNIEXPORT void JNICALL
Java_com_terra_arstudio_MainActivity_nativeOnTap(JNIEnv*, jobject, jfloat x, jfloat y) {
    try { if (gAr) gAr->requestTap(x, y); } catch (...) {}
}

JNIEXPORT void JNICALL
Java_com_terra_arstudio_MainActivity_nativePlaceCenter(JNIEnv*, jobject) {
    try { if (gAr) gAr->requestPlaceCenter(); } catch (...) {}
}

JNIEXPORT void JNICALL
Java_com_terra_arstudio_MainActivity_nativeResetAnchor(JNIEnv*, jobject) {
    try { if (gAr) gAr->resetAnchor(); } catch (...) {}
}

JNIEXPORT jstring JNICALL
Java_com_terra_arstudio_MainActivity_nativeLoadModel(JNIEnv* env, jobject, jobject buffer, jstring jname) {
    std::string result;
    try {
        if (!gJobs || !gRenderer) return env->NewStringUTF("Engine tayyor emas");
        const uint8_t* data = reinterpret_cast<const uint8_t*>(env->GetDirectBufferAddress(buffer));
        jlong cap = env->GetDirectBufferCapacity(buffer);
        if (!data || cap <= 0) return env->NewStringUTF("Buffer noto'g'ri");
        const char* cn = env->GetStringUTFChars(jname, nullptr);
        std::string name = cn ? cn : "model";
        env->ReleaseStringUTFChars(jname, cn);
        LoadResult r = ModelLoader::loadFromMemory(data, size_t(cap), name, *gJobs);
        if (r.model) {
            gRenderer->setPendingModel(r.model);
            result = "Yuklandi: " + name;
            if (!r.model->note.empty()) result += " (" + r.model->note + ")";
        } else {
            result = "Xato: " + r.error;
        }
    } catch (const std::exception& e) {
        result = std::string("Xato: ") + e.what();
    } catch (...) {
        result = "Xato: noma'lum";
    }
    return env->NewStringUTF(result.c_str());
}

JNIEXPORT void JNICALL
Java_com_terra_arstudio_MainActivity_nativeSetParams(JNIEnv*, jobject,
        jfloat length, jfloat width, jfloat height, jfloat rotation, jfloat elevation) {
    try {
        std::lock_guard<std::mutex> lk(gParamsMu);
        gTargets.length = length;
        gTargets.width = width;
        gTargets.height = height;
        gTargets.rotation = rotation;
        gTargets.elevation = elevation;
    } catch (...) {}
}

JNIEXPORT jstring JNICALL
Java_com_terra_arstudio_MainActivity_nativeGetStatus(JNIEnv* env, jobject) {
    std::ostringstream os;
    try {
        float fps = gAr ? gAr->fps() : 0;
        auto imu = gSensors ? gSensors->snapshot() : SensorThread::Snapshot{};
        std::string st = gAr ? gAr->status() : "Engine yo'q|";
        auto sep = st.find('|');
        std::string msg = st.substr(0, sep);
        std::string track = sep == std::string::npos ? "" : st.substr(sep + 1);
        os << int(fps + 0.5f) << " FPS | " << track
           << " | Depth " << (gAr && gAr->depthEnabled() ? "ON" : "OFF")
           << " | IMU " << int(imu.hz) << " Hz"
           << " | Anchor " << (gAr && gAr->hasAnchor() ? "LOCK" : "—")
           << " | " << (gJobs ? gJobs->workerCount() : 0) << " thread\n"
           << msg << "\n"
           << (gRenderer ? gRenderer->stats() : "");
    } catch (...) {
        os << "Holat o'qilmadi";
    }
    return env->NewStringUTF(os.str().c_str());
}

JNIEXPORT void JNICALL
Java_com_terra_arstudio_MainActivity_nativeDestroyGL(JNIEnv*, jobject) {
    try {
        if (gAr) gAr->destroySession(true);
        if (gRenderer) gRenderer->destroyGL();
    } catch (...) { TLOGE("destroyGL xato"); }
}

JNIEXPORT void JNICALL
Java_com_terra_arstudio_MainActivity_nativeDestroy(JNIEnv* env, jobject) {
    try {
        if (gSensors) gSensors->stop();
        if (gAr) gAr->destroySession(false);
        if (gRenderer) gRenderer->resetCpu();
        gRenderer.reset();
        gAr.reset();
        gSensors.reset();
        gJobs.reset();
        if (gAppCtx) { env->DeleteGlobalRef(gAppCtx); gAppCtx = nullptr; }
        TLOGI("TERRA engine to'xtatildi");
    } catch (...) { TLOGE("destroy xato"); }
}

} // extern "C"
