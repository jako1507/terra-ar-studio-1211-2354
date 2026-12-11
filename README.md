# TERRA AR Studio

Professional 3D AR arxitektura ilovasi: Kotlin Material 3 (Glassmorphism) UI + 100% C++20 NDK dvigatel.

## Imkoniyatlar
- **JobSystem** — `hardware_concurrency` asosidagi thread-pool, `parallelFor` (normallar, AABB, depth konvertatsiya).
- **1000 Hz Sensor Fusion** — NDK `ASensorManager` (gyro+accel, `HIGH_SAMPLING_RATE_SENSORS`), Mahony complementary filtri + Kalman-1D silliqlash. Tracking yoʻqolganda IMU-only fallback — uy joyidan siljimaydi.
- **World Locking** — ARCore hit-test → Anchor; `TrackingState` himoyasi (PAUSED → oxirgi pose muzlatiladi, STOPPED → qayta joylash).
- **Depth Occlusion** — `ArFrame_acquireDepthImage16Bits` + confidence, NEON bilan RG16F teksturaga, fragment shaderda real vaqt toʻsilib qolish (odam uy oldidan oʻtsa uy koʻrinmaydi).
- **Environmental HDR** — asosiy quyosh yoʻnalishi/intensivligi + 9×3 Spherical Harmonics ambient, GGX PBR, ACES tonemap.
- **Contact Shadows** — 1024² shadow map (sampler2DShadow, 3×3 PCF) + poydevor ostida yumshoq soya; balandlik oshganda soya yumshaydi.
- **Crash-proof yuklovchi** — GLB / glTF (embedded) / OBJ; JSON parser depth-limit, bounds-check, 200 MB limit, try-catch, RAII GL tozalash. Teksturalar `AImageDecoder` (API 30+), aks holda fallback rang.

## Qurish
1. **Bulut**: repoga push qiling → GitHub Actions `build.yml` avtomatik APK yigʻadi (Artifacts boʻlimidan oling).
2. **Lokal**: Android Studio (Ladybug+) yoki `gradle :app:assembleDebug` (JDK 17, NDK 26.3.11579264, CMake 3.22.1).

ARCore C kutubxonasi `com.google.ar:core:1.45.0` AAR ichidagi `jni/` dan rasmiy `hello_ar_c` namunasi uslubida ekstraktsiya qilinadi; `app/src/main/cpp/ar/arcore_c_api.h` — SDK 1.45 C ABI bilan mos minimal deklaratsiyalar.

## Ishlatish
Ilovani oching → kamerani sekin harakatlantirib sirtni skanerlang → ekranga bosing (yoki "Joylash") → uy paydo boʻladi. "Model" tugmasi bilan `.glb/.gltf/.obj` tanlang. Slayderlar: Uzunlik/Eni/Balandlik (metr), Burilish (gradus), Qavat/Balandlik (metr — 2-qavat yoki tomga koʻtarish).
