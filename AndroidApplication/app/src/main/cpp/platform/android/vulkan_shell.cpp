#include <jni.h>

#include "platform/android/vulkan_renderer.h"

namespace {

jlong asJLong(vulkan_shell::VulkanRenderer* ptr) {
    return reinterpret_cast<jlong>(ptr);
}

vulkan_shell::VulkanRenderer* fromJLong(jlong handle) {
    return reinterpret_cast<vulkan_shell::VulkanRenderer*>(handle);
}

}  // namespace

extern "C" jint JNI_OnLoad(JavaVM* vm, void*) {
    JNIEnv* env = nullptr;
    if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) {
        return JNI_ERR;
    }
    vulkan_shell::LogInfo("native so 已加载（阶段1：Android Vulkan 壳层）");
    return JNI_VERSION_1_6;
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_tyt_livewallpaperapplication_vulkan_VulkanNative_nativeGetNativeVersion(
    JNIEnv* env,
    jobject /*thiz*/
) {
    return env->NewStringUTF("vulkan_shell/1.0-stage1");
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_tyt_livewallpaperapplication_vulkan_VulkanNative_nativeGetLastCapabilitySummary(
    JNIEnv* env,
    jobject /*thiz*/
) {
    return env->NewStringUTF(vulkan_shell::GetLastCapabilitySummary().c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_tyt_livewallpaperapplication_vulkan_VulkanNative_nativeGetLastClampSummary(
    JNIEnv* env,
    jobject /*thiz*/
) {
    return env->NewStringUTF(vulkan_shell::GetLastClampSummary().c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_tyt_livewallpaperapplication_vulkan_VulkanNative_nativeGetLastFailureReason(
    JNIEnv* env,
    jobject /*thiz*/
) {
    return env->NewStringUTF(vulkan_shell::GetLastFailureReason().c_str());
}

extern "C" JNIEXPORT jlong JNICALL
Java_com_tyt_livewallpaperapplication_vulkan_VulkanNative_nativeCreate(
    JNIEnv* env,
    jobject /*thiz*/,
    jobject surfaceObject,
    jint width,
    jint height
) {
    auto* renderer = vulkan_shell::CreateRenderer();
    if (!vulkan_shell::InitializeRenderer(
            renderer,
            env,
            surfaceObject,
            static_cast<int>(width),
            static_cast<int>(height))) {
        vulkan_shell::DestroyRenderer(renderer);
        return 0;
    }
    return asJLong(renderer);
}

extern "C" JNIEXPORT void JNICALL
Java_com_tyt_livewallpaperapplication_vulkan_VulkanNative_nativeResize(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jlong handle,
    jint width,
    jint height
) {
    auto* renderer = fromJLong(handle);
    vulkan_shell::ResizeRenderer(renderer, static_cast<int>(width), static_cast<int>(height));
}

extern "C" JNIEXPORT void JNICALL
Java_com_tyt_livewallpaperapplication_vulkan_VulkanNative_nativeSetDebugView(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jlong handle,
    jint mode
) {
    auto* renderer = fromJLong(handle);
    vulkan_shell::SetDebugViewRenderer(renderer, static_cast<int>(mode));
}

extern "C" JNIEXPORT void JNICALL
Java_com_tyt_livewallpaperapplication_vulkan_VulkanNative_nativeSetFullscreenBloomEnabled(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jlong handle,
    jboolean enabled
) {
    auto* renderer = fromJLong(handle);
    vulkan_shell::SetFullscreenBloomEnabledRenderer(renderer, static_cast<bool>(enabled));
}

extern "C" JNIEXPORT jint JNICALL
Java_com_tyt_livewallpaperapplication_vulkan_VulkanNative_nativeDrawFrame(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jlong handle
) {
    auto* renderer = fromJLong(handle);
    return static_cast<jint>(vulkan_shell::DrawFrameRenderer(renderer));
}

extern "C" JNIEXPORT void JNICALL
Java_com_tyt_livewallpaperapplication_vulkan_VulkanNative_nativeClearLayers(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jlong handle
) {
    auto* renderer = fromJLong(handle);
    vulkan_shell::ClearLayersRenderer(renderer);
}

extern "C" JNIEXPORT void JNICALL
Java_com_tyt_livewallpaperapplication_vulkan_VulkanNative_nativeAddRainLayer(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jlong handle,
    jint maxDrops,
    jfloat radiusMinPx,
    jfloat radiusMaxPx,
    jfloat speedMinPx,
    jfloat speedMaxPx,
    jfloat edgeSoftness,
    jfloat stretch,
    jfloat tailAlpha,
    jfloat renderScale,
    jfloat baseZ
) {
    auto* renderer = fromJLong(handle);
    vulkan_shell::AddRainLayerRenderer(
        renderer,
        static_cast<int>(maxDrops),
        static_cast<float>(radiusMinPx),
        static_cast<float>(radiusMaxPx),
        static_cast<float>(speedMinPx),
        static_cast<float>(speedMaxPx),
        static_cast<float>(edgeSoftness),
        static_cast<float>(stretch),
        static_cast<float>(tailAlpha),
        static_cast<float>(renderScale),
        static_cast<float>(baseZ)
    );
}

extern "C" JNIEXPORT void JNICALL
Java_com_tyt_livewallpaperapplication_vulkan_VulkanNative_nativeAddLightningLayer(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jlong handle,
    jfloat baseZ,
    jint intensity,
    jfloat frequency,
    jfloat trunkWidth,
    jfloat branchProbability,
    jfloat lightningColorR,
    jfloat lightningColorG,
    jfloat lightningColorB,
    jfloat glowIntensity,
    jfloat turbulenceStrength,
    jfloat branchWidthScale,
    jfloat glowColorR,
    jfloat glowColorG,
    jfloat glowColorB,
    jfloat trunkLengthScale
) {
    auto* renderer = fromJLong(handle);
    vulkan_shell::AddLightningLayerRenderer(
        renderer,
        static_cast<float>(baseZ),
        static_cast<int>(intensity),
        static_cast<float>(frequency),
        static_cast<float>(trunkWidth),
        static_cast<float>(branchProbability),
        static_cast<float>(lightningColorR),
        static_cast<float>(lightningColorG),
        static_cast<float>(lightningColorB),
        static_cast<float>(glowIntensity),
        static_cast<float>(turbulenceStrength),
        static_cast<float>(branchWidthScale),
        static_cast<float>(glowColorR),
        static_cast<float>(glowColorG),
        static_cast<float>(glowColorB),
        static_cast<float>(trunkLengthScale)
    );
}

extern "C" JNIEXPORT void JNICALL
Java_com_tyt_livewallpaperapplication_vulkan_VulkanNative_nativeAddBitmapLayer(
    JNIEnv* env,
    jobject /*thiz*/,
    jlong handle,
    jbyteArray rgbaData,
    jint width,
    jint height,
    jfloat left,
    jfloat right,
    jfloat bottom,
    jfloat top,
    jfloat baseZ,
    jfloat parallaxFactor,
    jfloat rotationFactor,
    jboolean enableEdgeGlow,
    jint edgeMode,
    jfloat edgeThreshold,
    jfloat edgeGlowIntensity,
    jboolean highlightFrame,
    jfloat frameWidth,
    jfloat frameColorR,
    jfloat frameColorG,
    jfloat frameColorB,
    jfloat frameGlowIntensity,
    jboolean frameOutside
) {
    auto* renderer = fromJLong(handle);

    // 获取 RGBA 数据
    jsize dataLen = env->GetArrayLength(rgbaData);
    jbyte* dataPtr = env->GetByteArrayElements(rgbaData, nullptr);

    if (dataPtr == nullptr) {
        vulkan_shell::LogError("nativeAddBitmapLayer: 无法获取 RGBA 数据");
        return;
    }

    vulkan_shell::AddBitmapLayerRenderer(
        renderer,
        reinterpret_cast<const uint8_t*>(dataPtr),
        static_cast<size_t>(dataLen),
        static_cast<int>(width),
        static_cast<int>(height),
        static_cast<float>(left),
        static_cast<float>(right),
        static_cast<float>(bottom),
        static_cast<float>(top),
        static_cast<float>(baseZ),
        static_cast<float>(parallaxFactor),
        static_cast<float>(rotationFactor),
        static_cast<bool>(enableEdgeGlow),
        static_cast<int>(edgeMode),
        static_cast<float>(edgeThreshold),
        static_cast<float>(edgeGlowIntensity),
        static_cast<bool>(highlightFrame),
        static_cast<float>(frameWidth),
        static_cast<float>(frameColorR),
        static_cast<float>(frameColorG),
        static_cast<float>(frameColorB),
        static_cast<float>(frameGlowIntensity),
        static_cast<bool>(frameOutside)
    );

    env->ReleaseByteArrayElements(rgbaData, dataPtr, JNI_ABORT);
}

extern "C" JNIEXPORT void JNICALL
Java_com_tyt_livewallpaperapplication_vulkan_VulkanNative_nativeCommitLayers(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jlong handle
) {
    auto* renderer = fromJLong(handle);
    vulkan_shell::CommitLayersRenderer(renderer);
}

extern "C" JNIEXPORT void JNICALL
Java_com_tyt_livewallpaperapplication_vulkan_VulkanNative_nativeUpdateGravity(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jlong handle,
    jfloat gx,
    jfloat gy,
    jfloat gz
) {
    auto* renderer = fromJLong(handle);
    vulkan_shell::UpdateGravityRenderer(
        renderer,
        static_cast<float>(gx),
        static_cast<float>(gy),
        static_cast<float>(gz)
    );
}

extern "C" JNIEXPORT void JNICALL
Java_com_tyt_livewallpaperapplication_vulkan_VulkanNative_nativeDestroy(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jlong handle
) {
    auto* renderer = fromJLong(handle);
    vulkan_shell::DestroyRenderer(renderer);
}
