#include <jni.h>
#include <jni.h>
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "platform/android/android_log_sink.h"
#include "platform/android/vulkan_renderer.h"
#include "render_core/capabilities_probe.h"
#include "render_core/capability_contract.h"
#include "render_core/clamp_engine.h"
#include "render_core/debug_view.h"
#include "render_core/frame_context.h"
#include "render_core/layers/base_layer.h"
#include "render_core/layers/bitmap_layer.h"
#include "render_core/layers/lightning_layer.h"
#include "render_core/layers/rain_layer.h"
#include "render_core/pass_recorder.h"
#include "render_core/vk_utils.h"
#include "render_core/vulkan_resources.h"

namespace vulkan_shell {

namespace {

constexpr const char* kTag = "VulkanShell";
constexpr int kMaxFramesInFlight = 2;
constexpr float kMinRainRenderScale = 0.25f;

render_core::LogSink& getLogSink() {
    static render_core::LogSink sink = render_core::CreateAndroidLogSink(kTag);
    return sink;
}

std::string& getLastCapabilitySummary() {
    static std::string summary;
    return summary;
}

std::string& getLastClampSummary() {
    static std::string summary;
    return summary;
}

std::string& getLastFailureReason() {
    static std::string summary;
    return summary;
}

void setLastFailureReason(render_core::FailureReason reason, const std::string& message) {
    std::string result = render_core::FailureReasonToString(reason);
    if (!message.empty()) {
        result += ": " + message;
    }
    getLastFailureReason() = result;
}

void logInfo(const std::string& message) {
    getLogSink().Info(message);
}

void logWarn(const std::string& message) {
    getLogSink().Warn(message);
}

void logError(const std::string& message) {
    getLogSink().Error(message);
}

std::string vkResultToString(VkResult result) {
    return render_core::VkResultToString(result);
}

struct FrameSync {
    VkSemaphore imageAvailable = VK_NULL_HANDLE;
    VkSemaphore renderFinished = VK_NULL_HANDLE;
    VkFence inFlight = VK_NULL_HANDLE;
};

void transitionImageLayout(
    VkCommandBuffer cmd,
    VkImage image,
    VkImageLayout oldLayout,
    VkImageLayout newLayout,
    VkImageAspectFlags aspectMask
) {
    render_core::TransitionImageLayout(cmd, image, oldLayout, newLayout, aspectMask);
}

}  // namespace

const std::string& GetLastCapabilitySummary() {
    return getLastCapabilitySummary();
}

const std::string& GetLastClampSummary() {
    return getLastClampSummary();
}

const std::string& GetLastFailureReason() {
    return getLastFailureReason();
}

void LogInfo(const std::string& message) {
    logInfo(message);
}

void LogWarn(const std::string& message) {
    logWarn(message);
}

void LogError(const std::string& message) {
    logError(message);
}

class VulkanRenderer {
public:
    VulkanRenderer() = default;
    ~VulkanRenderer() = default;

    VulkanRenderer(const VulkanRenderer&) = delete;
    VulkanRenderer& operator=(const VulkanRenderer&) = delete;

    bool init(JNIEnv* env, jobject surfaceObject, int width, int height) {
        // 初始化时重置致命错误状态（支持重建场景）
        fatalError_ = false;
        lastFatalError_ = VK_SUCCESS;
        fatalLogged_ = false;

        if (surfaceObject == nullptr) {
            logError("init 失败：Surface 为 null");
            setLastFailureReason(render_core::FailureReason::kSwapchainUnsupported, "Surface 为 null");
            return false;
        }
        if (width <= 0 || height <= 0) {
            logWarn("init：收到的尺寸无效，将尝试从 ANativeWindow 获取实际尺寸");
        }

        window_ = ANativeWindow_fromSurface(env, surfaceObject);
        if (window_ == nullptr) {
            logError("init 失败：ANativeWindow_fromSurface 返回 null");
            setLastFailureReason(render_core::FailureReason::kSwapchainUnsupported, "ANativeWindow 无效");
            return false;
        }

        width_ = width;
        height_ = height;
        if (width_ <= 0 || height_ <= 0) {
            width_ = ANativeWindow_getWidth(window_);
            height_ = ANativeWindow_getHeight(window_);
        }

        if (!createInstance()) {
            setLastFailureReason(render_core::FailureReason::kUnknown, "创建 Vulkan 实例失败");
            return false;
        }
        if (!createSurface()) {
            setLastFailureReason(render_core::FailureReason::kSwapchainUnsupported, "创建 Surface 失败");
            return false;
        }
        if (!pickPhysicalDeviceAndQueues()) {
            setLastFailureReason(render_core::FailureReason::kUnknown, "物理设备选择失败");
            return false;
        }
        if (!evaluateCapabilities()) {
            return false;
        }
        if (!createDevice()) {
            setLastFailureReason(render_core::FailureReason::kUnknown, "创建 Vulkan 设备失败");
            return false;
        }
        if (!createCommandPool()) {
            setLastFailureReason(render_core::FailureReason::kUnknown, "创建命令池失败");
            return false;
        }
        if (!createSyncObjects()) {
            setLastFailureReason(render_core::FailureReason::kUnknown, "创建同步对象失败");
            return false;
        }
        if (!createSwapchainAndRelated()) {
            setLastFailureReason(render_core::FailureReason::kSwapchainUnsupported, "创建 Swapchain 失败");
            return false;
        }

        logInfo("init 成功：Vulkan 壳层已就绪（阶段1清屏+present）");
        return true;
    }

    void resize(int width, int height) {
        width_ = width;
        height_ = height;
        if (device_ == VK_NULL_HANDLE) {
            return;
        }
        recreateSwapchain("收到 Kotlin resize");
    }

    void setDebugView(int mode) {
        render_core::DebugView nextView = render_core::ClampDebugView(mode);
        if (debugView_ == nextView) {
            return;
        }
        debugView_ = nextView;
        logInfo(std::string("debug.view 切换为 ") + render_core::DebugViewToString(debugView_));
    }

    void setFullscreenBloomEnabled(bool enabled) {
        fullscreenBloomEnabled_.store(enabled, std::memory_order_relaxed);
    }

    /**
     * 更新重力传感器数据（线程安全）。
     */
    void updateGravity(float gx, float gy, float gz) {
        rawGravityX_.store(gx, std::memory_order_relaxed);
        rawGravityY_.store(gy, std::memory_order_relaxed);
        rawGravityZ_.store(gz, std::memory_order_relaxed);
    }

    /**
     * 清空待提交的图层配置。
     */
    void clearLayers() {
        pendingRainLayers_.clear();
        pendingLightningLayers_.clear();
        pendingBitmapLayers_.clear();
    }

    /**
     * 添加雨滴图层配置（需在 commitLayers 前调用）。
     */
    void addRainLayer(
        int maxDrops,
        float radiusMinPx,
        float radiusMaxPx,
        float speedMinPx,
        float speedMaxPx,
        float edgeSoftness,
        float stretch,
        float tailAlpha,
        float renderScale,
        float baseZ
    ) {
        render_core::RainLayerConfig config;
        config.baseZ = baseZ;
        config.maxDrops = maxDrops;
        config.radiusMinPx = radiusMinPx;
        config.radiusMaxPx = radiusMaxPx;
        config.speedMinPx = speedMinPx;
        config.speedMaxPx = speedMaxPx;
        config.edgeSoftness = edgeSoftness;
        config.stretch = stretch;
        config.tailAlpha = tailAlpha;
        config.renderScale = std::clamp(renderScale, kMinRainRenderScale, 1.0f);
        // maxFramesInFlight 将在 rebuildLayers 中根据实际交换链图像数量设置
        pendingRainLayers_.push_back(config);
    }

    /**
     * 添加闪电图层配置（需在 commitLayers 前调用）。
     */
    void addLightningLayer(
        float baseZ,
        int intensity,
        float frequency,
        float trunkWidth,
        float branchProbability,
        float lightningColorR,
        float lightningColorG,
        float lightningColorB,
        float glowIntensity,
        float turbulenceStrength,
        float branchWidthScale,
        float glowColorR,
        float glowColorG,
        float glowColorB,
        float trunkLengthScale
    ) {
        render_core::LightningLayerConfig config;
        config.baseZ = baseZ;
        config.intensity = intensity;
        config.frequency = frequency;
        config.trunkWidth = trunkWidth;
        config.branchProbability = branchProbability;
        config.lightningColor = {lightningColorR, lightningColorG, lightningColorB};
        config.glowIntensity = glowIntensity;
        config.turbulenceStrength = turbulenceStrength;
        config.branchWidthScale = branchWidthScale;
        config.glowColor = {glowColorR, glowColorG, glowColorB};
        config.trunkLengthScale = trunkLengthScale;
        pendingLightningLayers_.push_back(config);
    }

    /**
     * 添加位图图层配置（需在 commitLayers 前调用）。
     */
    void addBitmapLayer(
        const uint8_t* rgbaData,
        size_t dataLen,
        int width,
        int height,
        float left,
        float right,
        float bottom,
        float top,
        float baseZ,
        float parallaxFactor,
        float rotationFactor,
        bool enableEdgeGlow,
        int edgeMode,
        float edgeThreshold,
        float edgeGlowIntensity,
        bool highlightFrame,
        float frameWidth,
        float frameColorR,
        float frameColorG,
        float frameColorB,
        float frameGlowIntensity,
        bool frameOutside
    ) {
        PendingBitmapLayerData pending;

        // 填充配置
        pending.config.top = top;
        pending.config.bottom = bottom;
        pending.config.left = left;
        pending.config.right = right;
        pending.config.baseZ = baseZ;
        pending.config.parallaxFactor = parallaxFactor;
        pending.config.rotationFactor = rotationFactor;
        pending.config.enableEdgeGlow = enableEdgeGlow;
        pending.config.edgeMode = static_cast<render_core::EdgeMode>(edgeMode);
        pending.config.edgeThreshold = edgeThreshold;
        pending.config.edgeGlowIntensity = edgeGlowIntensity;
        pending.config.highlightFrame = highlightFrame;
        pending.config.frameWidth = frameWidth;
        pending.config.frameColor[0] = frameColorR;
        pending.config.frameColor[1] = frameColorG;
        pending.config.frameColor[2] = frameColorB;
        pending.config.frameGlowIntensity = frameGlowIntensity;
        pending.config.frameOutside = frameOutside;

        // 填充纹理数据
        pending.textureData.width = width;
        pending.textureData.height = height;
        pending.textureData.rgba.assign(rgbaData, rgbaData + dataLen);

        pendingBitmapLayers_.push_back(std::move(pending));
    }

    /**
     * 提交图层配置并在 native 侧创建/重建图层。
     *
     * 线程要求：必须在渲染线程调用，实际重建会延迟到 drawFrame 的安全点执行。
     */
    void commitLayers() {
        layersDirty_ = true;
        if (device_ == VK_NULL_HANDLE || swapchain_ == VK_NULL_HANDLE || !passRecorder_) {
            logWarn("commitLayers 延迟：渲染器尚未就绪");
            return;
        }
        logInfo("commitLayers 已标记，将在下一帧安全点重建图层");
    }

    int drawFrame() {
        if (device_ == VK_NULL_HANDLE || swapchain_ == VK_NULL_HANDLE) {
            return static_cast<int>(VK_ERROR_INITIALIZATION_FAILED);
        }

        // 检查是否已进入致命错误状态，避免在损坏的渲染器上继续操作
        if (fatalError_) {
            // 只在第一次记录日志，避免日志刷屏
            if (!fatalLogged_) {
                logError("drawFrame 跳过：渲染器已进入致命错误状态 (" +
                         vkResultToString(lastFatalError_) + ")");
                fatalLogged_ = true;
            }
            return static_cast<int>(lastFatalError_);
        }

        VkFence currentFence = frames_[currentFrame_].inFlight;
        VkResult result = vkWaitForFences(device_, 1, &currentFence, VK_TRUE, UINT64_MAX);
        if (result != VK_SUCCESS) {
            logError("vkWaitForFences 失败：" + vkResultToString(result) +
                     "，可能设备已丢失，进入致命错误状态");
            fatalError_ = true;
            lastFatalError_ = result;
            fatalLogged_ = true;
            return static_cast<int>(result);
        }

        // 安全点：在等待当前帧 fence 后检查图层重建请求
        if (layersDirty_) {
            VkResult idleResult = vkDeviceWaitIdle(device_);
            if (idleResult != VK_SUCCESS) {
                logError("vkDeviceWaitIdle 失败：" + vkResultToString(idleResult));
                fatalError_ = true;
                lastFatalError_ = idleResult;
                fatalLogged_ = true;
                return static_cast<int>(idleResult);
            }

            bool resourcesReinitialized = false;
            float desiredRainScale = computeRainRenderScale();
            if (desiredRainScale != currentRainRenderScale_) {
                render_core::RenderContext renderContext = buildRenderContext();
                renderContext.rainRenderScale = desiredRainScale;

                render_core::SwapchainInfo swapchainInfo;
                swapchainInfo.format = swapchainFormat_;
                swapchainInfo.extent = swapchainExtent_;
                swapchainInfo.renderPass = renderPass_;

                if (!resources_.Initialize(renderContext, swapchainInfo)) {
                    logError("drawFrame：雨滴离屏缩放资源重建失败");
                    layersDirty_ = false;
                    fatalError_ = true;
                    lastFatalError_ = VK_ERROR_INITIALIZATION_FAILED;
                    fatalLogged_ = true;
                    return static_cast<int>(lastFatalError_);
                }
                currentRainRenderScale_ = desiredRainScale;
                offscreenInitialized_ = false;
                passRecorder_ = std::make_unique<render_core::PassRecorder>(resources_, getLogSink());
                resourcesReinitialized = true;
            }

            render_core::RenderContext renderContext = buildRenderContext();
            if (!rebuildLayers(renderContext)) {
                logError("drawFrame：图层重建失败，将跳过本次更新");
                // 避免每帧重复等待 GPU 空闲；如需重试请再次 commitLayers
                layersDirty_ = false;
                if (resourcesReinitialized) {
                    destroyLayers();
                    passRecorder_.reset();
                    resources_.Destroy();
                    offscreenInitialized_ = false;
                    fatalError_ = true;
                    lastFatalError_ = VK_ERROR_INITIALIZATION_FAILED;
                    fatalLogged_ = true;
                    return static_cast<int>(lastFatalError_);
                }
            }
        }

        float deltaSeconds = 0.0f;
        auto now = std::chrono::steady_clock::now();
        if (hasLastFrameTime_) {
            deltaSeconds = std::chrono::duration<float>(now - lastFrameTime_).count();
        } else {
            hasLastFrameTime_ = true;
        }
        lastFrameTime_ = now;

        for (const auto& layer : layers_) {
            if (layer) {
                layer->update(deltaSeconds);
            }
        }

        uint32_t imageIndex = 0;
        result = vkAcquireNextImageKHR(
            device_,
            swapchain_,
            UINT64_MAX,
            frames_[currentFrame_].imageAvailable,
            VK_NULL_HANDLE,
            &imageIndex
        );
        if (result == VK_ERROR_OUT_OF_DATE_KHR) {
            recreateSwapchain("acquire 返回 OUT_OF_DATE");
            return static_cast<int>(result);
        }
        // 检查致命错误：设备丢失、内存耗尽、Surface 丢失等不可恢复错误
        if (result == VK_ERROR_DEVICE_LOST ||
            result == VK_ERROR_OUT_OF_DEVICE_MEMORY ||
            result == VK_ERROR_OUT_OF_HOST_MEMORY ||
            result == VK_ERROR_SURFACE_LOST_KHR) {
            logError("vkAcquireNextImageKHR 致命错误：" + vkResultToString(result) +
                     "，进入致命错误状态");
            fatalError_ = true;
            lastFatalError_ = result;
            fatalLogged_ = true;
            return static_cast<int>(result);
        }
        // SUBOPTIMAL 视为可接受，继续渲染；其他错误记录并返回
        if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
            logError("vkAcquireNextImageKHR 失败：" + vkResultToString(result));
            return static_cast<int>(result);
        }

        if (imagesInFlight_[imageIndex] != VK_NULL_HANDLE) {
            VkFence imageFence = imagesInFlight_[imageIndex];
            VkResult waitResult = vkWaitForFences(device_, 1, &imageFence, VK_TRUE, UINT64_MAX);
            if (waitResult != VK_SUCCESS) {
                logError("等待 imageFence 失败：" + vkResultToString(waitResult) +
                         "，可能设备已丢失，进入致命错误状态");
                fatalError_ = true;
                lastFatalError_ = waitResult;
                fatalLogged_ = true;
                return static_cast<int>(waitResult);
            }
        }

        // 重置命令缓冲，准备录制新帧
        VkCommandBuffer cmd = commandBuffers_[imageIndex];
        result = vkResetCommandBuffer(cmd, 0);
        if (result != VK_SUCCESS) {
            logError("vkResetCommandBuffer 失败：" + vkResultToString(result));
            return static_cast<int>(result);
        }

        // 录制命令缓冲
        if (!recordCommandBuffer(cmd, imageIndex)) {
            logError("recordCommandBuffer 失败，终止本帧渲染");
            return static_cast<int>(VK_ERROR_INITIALIZATION_FAILED);
        }

        // 录制成功后再重置 fence，确保后续 submit 会 signal 它
        result = vkResetFences(device_, 1, &currentFence);
        if (result != VK_SUCCESS) {
            logError("vkResetFences 失败：" + vkResultToString(result));
            return static_cast<int>(result);
        }

        VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo submitInfo{};
        submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submitInfo.waitSemaphoreCount = 1;
        submitInfo.pWaitSemaphores = &frames_[currentFrame_].imageAvailable;
        submitInfo.pWaitDstStageMask = &waitStage;
        submitInfo.commandBufferCount = 1;
        submitInfo.pCommandBuffers = &cmd;
        submitInfo.signalSemaphoreCount = 1;
        submitInfo.pSignalSemaphores = &frames_[currentFrame_].renderFinished;

        result = vkQueueSubmit(graphicsQueue_, 1, &submitInfo, currentFence);
        if (result != VK_SUCCESS) {
            logError("vkQueueSubmit 失败：" + vkResultToString(result) +
                     "，fence 已 reset 但不会被 signal，进入致命错误状态");
            fatalError_ = true;
            lastFatalError_ = result;
            fatalLogged_ = true;
            return static_cast<int>(result);
        }

        // 提交成功后才绑定 fence 到 image，确保 fence 会被 signal
        imagesInFlight_[imageIndex] = currentFence;

        VkPresentInfoKHR presentInfo{};
        presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        presentInfo.waitSemaphoreCount = 1;
        presentInfo.pWaitSemaphores = &frames_[currentFrame_].renderFinished;
        presentInfo.swapchainCount = 1;
        presentInfo.pSwapchains = &swapchain_;
        presentInfo.pImageIndices = &imageIndex;

        result = vkQueuePresentKHR(presentQueue_, &presentInfo);
        if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
            recreateSwapchain("present 返回 OUT_OF_DATE/SUBOPTIMAL");
        } else if (result != VK_SUCCESS) {
            logError("vkQueuePresentKHR 失败：" + vkResultToString(result));
            return static_cast<int>(result);
        }

        currentFrame_ = (currentFrame_ + 1) % frames_.size();
        return static_cast<int>(VK_SUCCESS);
    }

    void destroy() {
        if (device_ != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(device_);
        }

        destroySwapchainRelated();

        for (auto& frame : frames_) {
            if (frame.imageAvailable != VK_NULL_HANDLE) {
                vkDestroySemaphore(device_, frame.imageAvailable, nullptr);
            }
            if (frame.renderFinished != VK_NULL_HANDLE) {
                vkDestroySemaphore(device_, frame.renderFinished, nullptr);
            }
            if (frame.inFlight != VK_NULL_HANDLE) {
                vkDestroyFence(device_, frame.inFlight, nullptr);
            }
        }
        frames_.clear();

        if (commandPool_ != VK_NULL_HANDLE) {
            vkDestroyCommandPool(device_, commandPool_, nullptr);
            commandPool_ = VK_NULL_HANDLE;
        }

        if (device_ != VK_NULL_HANDLE) {
            vkDestroyDevice(device_, nullptr);
            device_ = VK_NULL_HANDLE;
        }

        if (surface_ != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(instance_, surface_, nullptr);
            surface_ = VK_NULL_HANDLE;
        }

        if (instance_ != VK_NULL_HANDLE) {
            vkDestroyInstance(instance_, nullptr);
            instance_ = VK_NULL_HANDLE;
        }

        if (window_ != nullptr) {
            ANativeWindow_release(window_);
            window_ = nullptr;
        }

        logInfo("destroy 完成：Vulkan 资源已释放");
    }

private:
    bool createInstance() {
        std::vector<const char*> extensions = {
            VK_KHR_SURFACE_EXTENSION_NAME,
            VK_KHR_ANDROID_SURFACE_EXTENSION_NAME,
        };

        VkApplicationInfo appInfo{};
        appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        appInfo.pApplicationName = "LiveWallpaperApplication";
        appInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
        appInfo.pEngineName = "VulkanShell";
        appInfo.engineVersion = VK_MAKE_VERSION(1, 0, 0);
        appInfo.apiVersion = VK_API_VERSION_1_0;

        VkInstanceCreateInfo createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        createInfo.pApplicationInfo = &appInfo;
        createInfo.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
        createInfo.ppEnabledExtensionNames = extensions.data();
        createInfo.enabledLayerCount = 0;

        VkResult result = vkCreateInstance(&createInfo, nullptr, &instance_);
        if (result != VK_SUCCESS) {
            logError("vkCreateInstance 失败：" + vkResultToString(result));
            return false;
        }
        return true;
    }

    bool createSurface() {
        if (instance_ == VK_NULL_HANDLE || window_ == nullptr) {
            logError("createSurface 失败：instance/window 无效");
            return false;
        }

        VkAndroidSurfaceCreateInfoKHR surfaceCreateInfo{};
        surfaceCreateInfo.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
        surfaceCreateInfo.window = window_;

        VkResult result = vkCreateAndroidSurfaceKHR(instance_, &surfaceCreateInfo, nullptr, &surface_);
        if (result != VK_SUCCESS) {
            logError("vkCreateAndroidSurfaceKHR 失败：" + vkResultToString(result));
            return false;
        }
        return true;
    }

    bool pickPhysicalDeviceAndQueues() {
        uint32_t deviceCount = 0;
        vkEnumeratePhysicalDevices(instance_, &deviceCount, nullptr);
        if (deviceCount == 0) {
            logError("未发现任何 Vulkan 物理设备（deviceCount=0）");
            return false;
        }

        std::vector<VkPhysicalDevice> devices(deviceCount);
        vkEnumeratePhysicalDevices(instance_, &deviceCount, devices.data());

        for (const VkPhysicalDevice& candidate : devices) {
            if (!checkDeviceExtensionSupport(candidate)) {
                continue;
            }

            uint32_t queueFamilyCount = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &queueFamilyCount, nullptr);
            std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &queueFamilyCount, queueFamilies.data());

            uint32_t foundGraphics = UINT32_MAX;
            uint32_t foundPresent = UINT32_MAX;

            for (uint32_t i = 0; i < queueFamilyCount; i++) {
                const auto& props = queueFamilies[i];
                if (props.queueCount == 0) {
                    continue;
                }
                if (props.queueFlags & VK_QUEUE_GRAPHICS_BIT) {
                    foundGraphics = i;
                }

                VkBool32 presentSupport = VK_FALSE;
                vkGetPhysicalDeviceSurfaceSupportKHR(candidate, i, surface_, &presentSupport);
                if (presentSupport == VK_TRUE) {
                    foundPresent = i;
                }

                if (foundGraphics != UINT32_MAX && foundPresent != UINT32_MAX) {
                    break;
                }
            }

            if (foundGraphics == UINT32_MAX || foundPresent == UINT32_MAX) {
                continue;
            }

            physicalDevice_ = candidate;
            graphicsQueueFamily_ = foundGraphics;
            presentQueueFamily_ = foundPresent;

            VkPhysicalDeviceProperties properties{};
            vkGetPhysicalDeviceProperties(physicalDevice_, &properties);
            logInfo("选中物理设备：" + std::string(properties.deviceName));
            return true;
        }

        logError("没有找到满足 swapchain/队列要求的物理设备");
        return false;
    }

    bool checkDeviceExtensionSupport(VkPhysicalDevice device) {
        uint32_t extensionCount = 0;
        vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionCount, nullptr);
        std::vector<VkExtensionProperties> extensions(extensionCount);
        vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionCount, extensions.data());

        bool hasSwapchain = false;
        for (const auto& ext : extensions) {
            if (std::strcmp(ext.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0) {
                hasSwapchain = true;
                break;
            }
        }
        return hasSwapchain;
    }

    bool createDevice() {
        if (physicalDevice_ == VK_NULL_HANDLE) {
            return false;
        }

        std::vector<VkDeviceQueueCreateInfo> queueCreateInfos;
        std::vector<uint32_t> uniqueQueueFamilies;
        uniqueQueueFamilies.push_back(graphicsQueueFamily_);
        if (presentQueueFamily_ != graphicsQueueFamily_) {
            uniqueQueueFamilies.push_back(presentQueueFamily_);
        }

        float queuePriority = 1.0f;
        for (uint32_t queueFamily : uniqueQueueFamilies) {
            VkDeviceQueueCreateInfo queueCreateInfo{};
            queueCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
            queueCreateInfo.queueFamilyIndex = queueFamily;
            queueCreateInfo.queueCount = 1;
            queueCreateInfo.pQueuePriorities = &queuePriority;
            queueCreateInfos.push_back(queueCreateInfo);
        }

        std::vector<const char*> deviceExtensions = {
            VK_KHR_SWAPCHAIN_EXTENSION_NAME,
        };

        VkPhysicalDeviceFeatures features{};

        VkDeviceCreateInfo createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        createInfo.queueCreateInfoCount = static_cast<uint32_t>(queueCreateInfos.size());
        createInfo.pQueueCreateInfos = queueCreateInfos.data();
        createInfo.pEnabledFeatures = &features;
        createInfo.enabledExtensionCount = static_cast<uint32_t>(deviceExtensions.size());
        createInfo.ppEnabledExtensionNames = deviceExtensions.data();
        createInfo.enabledLayerCount = 0;

        VkResult result = vkCreateDevice(physicalDevice_, &createInfo, nullptr, &device_);
        if (result != VK_SUCCESS) {
            logError("vkCreateDevice 失败：" + vkResultToString(result));
            return false;
        }

        vkGetDeviceQueue(device_, graphicsQueueFamily_, 0, &graphicsQueue_);
        vkGetDeviceQueue(device_, presentQueueFamily_, 0, &presentQueue_);
        return true;
    }

    bool createCommandPool() {
        VkCommandPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        poolInfo.queueFamilyIndex = graphicsQueueFamily_;
        poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;

        VkResult result = vkCreateCommandPool(device_, &poolInfo, nullptr, &commandPool_);
        if (result != VK_SUCCESS) {
            logError("vkCreateCommandPool 失败：" + vkResultToString(result));
            return false;
        }
        return true;
    }

    bool createSyncObjects() {
        frames_.resize(kMaxFramesInFlight);

        VkSemaphoreCreateInfo semaphoreInfo{};
        semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

        VkFenceCreateInfo fenceInfo{};
        fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

        for (auto& frame : frames_) {
            VkResult result = vkCreateSemaphore(device_, &semaphoreInfo, nullptr, &frame.imageAvailable);
            if (result != VK_SUCCESS) {
                logError("vkCreateSemaphore(imageAvailable) 失败：" + vkResultToString(result));
                return false;
            }
            result = vkCreateSemaphore(device_, &semaphoreInfo, nullptr, &frame.renderFinished);
            if (result != VK_SUCCESS) {
                logError("vkCreateSemaphore(renderFinished) 失败：" + vkResultToString(result));
                return false;
            }
            result = vkCreateFence(device_, &fenceInfo, nullptr, &frame.inFlight);
            if (result != VK_SUCCESS) {
                logError("vkCreateFence 失败：" + vkResultToString(result));
                return false;
            }
        }

        return true;
    }

    bool createSwapchainAndRelated() {
        if (!createSwapchain()) {
            return false;
        }
        if (!createImageViews()) {
            destroySwapchainRelated();
            return false;
        }
        if (!createRenderPass()) {
            destroySwapchainRelated();
            return false;
        }
        if (!createFramebuffers()) {
            destroySwapchainRelated();
            return false;
        }

        currentRainRenderScale_ = computeRainRenderScale();
        render_core::RenderContext renderContext = buildRenderContext();

        render_core::SwapchainInfo swapchainInfo;
        swapchainInfo.format = swapchainFormat_;
        swapchainInfo.extent = swapchainExtent_;
        swapchainInfo.renderPass = renderPass_;

        if (!resources_.Initialize(renderContext, swapchainInfo)) {
            destroySwapchainRelated();
            return false;
        }

        // 初始化 PassRecorder
        passRecorder_ = std::make_unique<render_core::PassRecorder>(resources_, getLogSink());

        // 在 swapchain 创建后重建图层（确保使用正确的 maxFramesInFlight）
        if (!rebuildLayers(renderContext)) {
            destroySwapchainRelated();
            return false;
        }

        offscreenInitialized_ = false;
        if (!allocateCommandBuffers()) {
            destroySwapchainRelated();
            return false;
        }
        imagesInFlight_.assign(swapchainImages_.size(), VK_NULL_HANDLE);
        return true;
    }

    bool createSwapchain() {
        VkSurfaceCapabilitiesKHR capabilities{};
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice_, surface_, &capabilities);

        uint32_t formatCount = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice_, surface_, &formatCount, nullptr);
        if (formatCount == 0) {
            logError("SurfaceFormats 为空，无法创建 swapchain");
            return false;
        }
        std::vector<VkSurfaceFormatKHR> formats(formatCount);
        vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice_, surface_, &formatCount, formats.data());

        VkSurfaceFormatKHR chosenFormat = formats[0];
        for (const auto& format : formats) {
            if (format.format == VK_FORMAT_R8G8B8A8_UNORM &&
                format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                chosenFormat = format;
                break;
            }
        }

        uint32_t presentModeCount = 0;
        vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice_, surface_, &presentModeCount, nullptr);
        std::vector<VkPresentModeKHR> presentModes(presentModeCount);
        vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice_, surface_, &presentModeCount, presentModes.data());

        VkPresentModeKHR chosenPresentMode = VK_PRESENT_MODE_FIFO_KHR;
        for (const auto& mode : presentModes) {
            if (mode == VK_PRESENT_MODE_MAILBOX_KHR) {
                chosenPresentMode = mode;
                break;
            }
        }

        VkExtent2D extent{};
        if (capabilities.currentExtent.width != UINT32_MAX) {
            extent = capabilities.currentExtent;
        } else {
            int w = width_ > 0 ? width_ : ANativeWindow_getWidth(window_);
            int h = height_ > 0 ? height_ : ANativeWindow_getHeight(window_);
            extent.width = static_cast<uint32_t>(std::clamp(
                w,
                static_cast<int>(capabilities.minImageExtent.width),
                static_cast<int>(capabilities.maxImageExtent.width)
            ));
            extent.height = static_cast<uint32_t>(std::clamp(
                h,
                static_cast<int>(capabilities.minImageExtent.height),
                static_cast<int>(capabilities.maxImageExtent.height)
            ));
        }

        uint32_t imageCount = capabilities.minImageCount + 1;
        if (capabilities.maxImageCount > 0 && imageCount > capabilities.maxImageCount) {
            imageCount = capabilities.maxImageCount;
        }

        VkSwapchainCreateInfoKHR createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        createInfo.surface = surface_;
        createInfo.minImageCount = imageCount;
        createInfo.imageFormat = chosenFormat.format;
        createInfo.imageColorSpace = chosenFormat.colorSpace;
        createInfo.imageExtent = extent;
        createInfo.imageArrayLayers = 1;
        createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;

        uint32_t queueFamilyIndices[] = {graphicsQueueFamily_, presentQueueFamily_};
        if (graphicsQueueFamily_ != presentQueueFamily_) {
            createInfo.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
            createInfo.queueFamilyIndexCount = 2;
            createInfo.pQueueFamilyIndices = queueFamilyIndices;
        } else {
            createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        }

        createInfo.preTransform = capabilities.currentTransform;
        createInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        createInfo.presentMode = chosenPresentMode;
        createInfo.clipped = VK_TRUE;
        createInfo.oldSwapchain = VK_NULL_HANDLE;

        VkResult result = vkCreateSwapchainKHR(device_, &createInfo, nullptr, &swapchain_);
        if (result != VK_SUCCESS) {
            logError("vkCreateSwapchainKHR 失败：" + vkResultToString(result));
            return false;
        }

        uint32_t actualImageCount = 0;
        vkGetSwapchainImagesKHR(device_, swapchain_, &actualImageCount, nullptr);
        swapchainImages_.resize(actualImageCount);
        vkGetSwapchainImagesKHR(device_, swapchain_, &actualImageCount, swapchainImages_.data());

        swapchainFormat_ = chosenFormat.format;
        swapchainExtent_ = extent;

        logInfo("swapchain 创建成功：images=" + std::to_string(actualImageCount) +
                " extent=" + std::to_string(extent.width) + "x" + std::to_string(extent.height));
        return true;
    }

    bool createImageViews() {
        swapchainImageViews_.resize(swapchainImages_.size());

        for (size_t i = 0; i < swapchainImages_.size(); i++) {
            VkImageViewCreateInfo createInfo{};
            createInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            createInfo.image = swapchainImages_[i];
            createInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
            createInfo.format = swapchainFormat_;
            createInfo.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
            createInfo.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
            createInfo.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
            createInfo.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;
            createInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            createInfo.subresourceRange.baseMipLevel = 0;
            createInfo.subresourceRange.levelCount = 1;
            createInfo.subresourceRange.baseArrayLayer = 0;
            createInfo.subresourceRange.layerCount = 1;

            VkResult result = vkCreateImageView(device_, &createInfo, nullptr, &swapchainImageViews_[i]);
            if (result != VK_SUCCESS) {
                logError("vkCreateImageView 失败：" + vkResultToString(result));
                return false;
            }
        }
        return true;
    }

    bool createRenderPass() {
        VkAttachmentDescription colorAttachment{};
        colorAttachment.format = swapchainFormat_;
        colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
        colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        colorAttachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

        VkAttachmentReference colorAttachmentRef{};
        colorAttachmentRef.attachment = 0;
        colorAttachmentRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &colorAttachmentRef;

        VkSubpassDependency dependency{};
        dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
        dependency.dstSubpass = 0;
        dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependency.srcAccessMask = 0;
        dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

        VkRenderPassCreateInfo renderPassInfo{};
        renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        renderPassInfo.attachmentCount = 1;
        renderPassInfo.pAttachments = &colorAttachment;
        renderPassInfo.subpassCount = 1;
        renderPassInfo.pSubpasses = &subpass;
        renderPassInfo.dependencyCount = 1;
        renderPassInfo.pDependencies = &dependency;

        VkResult result = vkCreateRenderPass(device_, &renderPassInfo, nullptr, &renderPass_);
        if (result != VK_SUCCESS) {
            logError("vkCreateRenderPass 失败：" + vkResultToString(result));
            return false;
        }
        return true;
    }

    bool createFramebuffers() {
        framebuffers_.resize(swapchainImageViews_.size());

        for (size_t i = 0; i < swapchainImageViews_.size(); i++) {
            VkImageView attachments[] = {swapchainImageViews_[i]};

            VkFramebufferCreateInfo framebufferInfo{};
            framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            framebufferInfo.renderPass = renderPass_;
            framebufferInfo.attachmentCount = 1;
            framebufferInfo.pAttachments = attachments;
            framebufferInfo.width = swapchainExtent_.width;
            framebufferInfo.height = swapchainExtent_.height;
            framebufferInfo.layers = 1;

            VkResult result = vkCreateFramebuffer(device_, &framebufferInfo, nullptr, &framebuffers_[i]);
            if (result != VK_SUCCESS) {
                logError("vkCreateFramebuffer 失败：" + vkResultToString(result));
                return false;
            }
        }
        return true;
    }

    bool allocateCommandBuffers() {
        commandBuffers_.resize(framebuffers_.size());

        VkCommandBufferAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocInfo.commandPool = commandPool_;
        allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandBufferCount = static_cast<uint32_t>(commandBuffers_.size());

        VkResult result = vkAllocateCommandBuffers(device_, &allocInfo, commandBuffers_.data());
        if (result != VK_SUCCESS) {
            logError("vkAllocateCommandBuffers 失败：" + vkResultToString(result));
            return false;
        }
        return true;
    }

    bool recordCommandBuffer(VkCommandBuffer cmd, uint32_t imageIndex) {
        VkCommandBufferBeginInfo beginInfo{};
        beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        beginInfo.flags = 0;

        // RAII 守卫：确保命令缓冲在任何失败路径都能正确结束
        struct CommandBufferEndGuard {
            VkCommandBuffer cmd;
            bool active = false;

            explicit CommandBufferEndGuard(VkCommandBuffer buffer) : cmd(buffer) {}

            void activate() { active = true; }
            void dismiss() { active = false; }

            ~CommandBufferEndGuard() {
                if (!active) return;
                vkEndCommandBuffer(cmd);
            }
        };

        CommandBufferEndGuard endGuard(cmd);

        VkResult result = vkBeginCommandBuffer(cmd, &beginInfo);
        if (result != VK_SUCCESS) {
            logError("vkBeginCommandBuffer 失败：" + vkResultToString(result));
            return false;
        }

        endGuard.activate();

        // 构建帧上下文
        render_core::FrameContext frameContext;
        frameContext.commandBuffer = cmd;
        frameContext.swapchainExtent = swapchainExtent_;
        frameContext.rainExtent.width = resources_.GetOffscreenTargets().rain.width;
        frameContext.rainExtent.height = resources_.GetOffscreenTargets().rain.height;
        frameContext.imageIndex = imageIndex;
        frameContext.frameIndex = imageIndex;  // 当前设计：资源槽位与交换链图像一一对应
        frameContext.offscreenInitialized = offscreenInitialized_;
        frameContext.debugView = debugView_;

        render_core::PassConfig passConfig;
        // 使用透明背景，让图层内容直接显示
        passConfig.colorClearR = 0.0f;
        passConfig.colorClearG = 0.0f;
        passConfig.colorClearB = 0.0f;
        passConfig.colorClearA = 0.0f;
        // 是否启用全屏亮度提取（默认关闭，避免无发光配置时出现 Bloom）
        passConfig.enableFullscreenBloom = fullscreenBloomEnabled_.load(std::memory_order_relaxed);
        // 传递重力传感器数据
        passConfig.gravityX = rawGravityX_.load(std::memory_order_relaxed);
        passConfig.gravityY = rawGravityY_.load(std::memory_order_relaxed);
        passConfig.gravityZ = rawGravityZ_.load(std::memory_order_relaxed);

        // 使用 PassRecorder 录制所有 Pass
        if (!passRecorder_->RecordFrame(
                frameContext,
                passConfig,
                framebuffers_[imageIndex],
                renderPass_)) {
            logError("recordCommandBuffer 失败：PassRecorder 录制失败");
            return false;
        }

        // 所有 Pass 成功，手动结束命令缓冲
        endGuard.dismiss();
        result = vkEndCommandBuffer(cmd);
        if (result != VK_SUCCESS) {
            logError("vkEndCommandBuffer 失败：" + vkResultToString(result));
            return false;
        }

        offscreenInitialized_ = true;
        return true;
    }

    void destroySwapchainRelated() {
        // 先销毁图层（图层依赖 PassRecorder 和 VulkanResources）
        destroyLayers();
        passRecorder_.reset();
        resources_.Destroy();
        offscreenInitialized_ = false;

        for (VkFramebuffer framebuffer : framebuffers_) {
            if (framebuffer != VK_NULL_HANDLE) {
                vkDestroyFramebuffer(device_, framebuffer, nullptr);
            }
        }
        framebuffers_.clear();

        if (renderPass_ != VK_NULL_HANDLE) {
            vkDestroyRenderPass(device_, renderPass_, nullptr);
            renderPass_ = VK_NULL_HANDLE;
        }

        for (VkImageView imageView : swapchainImageViews_) {
            if (imageView != VK_NULL_HANDLE) {
                vkDestroyImageView(device_, imageView, nullptr);
            }
        }
        swapchainImageViews_.clear();

        if (swapchain_ != VK_NULL_HANDLE) {
            vkDestroySwapchainKHR(device_, swapchain_, nullptr);
            swapchain_ = VK_NULL_HANDLE;
        }

        swapchainImages_.clear();

        if (!commandBuffers_.empty()) {
            vkFreeCommandBuffers(
                device_,
                commandPool_,
                static_cast<uint32_t>(commandBuffers_.size()),
                commandBuffers_.data()
            );
            commandBuffers_.clear();
        }

        imagesInFlight_.clear();
    }

    void recreateSwapchain(const std::string& reason) {
        if (window_ == nullptr) {
            return;
        }

        int w = width_ > 0 ? width_ : ANativeWindow_getWidth(window_);
        int h = height_ > 0 ? height_ : ANativeWindow_getHeight(window_);
        if (w <= 0 || h <= 0) {
            logWarn("recreateSwapchain 跳过：尺寸无效（可能处于过渡期） reason=" + reason);
            return;
        }

        logInfo("recreateSwapchain 开始 reason=" + reason +
                " target=" + std::to_string(w) + "x" + std::to_string(h));

        vkDeviceWaitIdle(device_);
        destroySwapchainRelated();
        if (!createSwapchainAndRelated()) {
            logError("recreateSwapchain 失败：swapchain 相关资源重建失败，后续 drawFrame 将返回错误");
        }
    }

private:
    /**
     * 构建 RenderContext，供图层初始化使用。
     */
    render_core::RenderContext buildRenderContext() const {
        render_core::RenderContext renderContext;
        renderContext.physicalDevice = physicalDevice_;
        renderContext.device = device_;
        renderContext.selectedBloomFormat = selectedBloomFormat_;
        renderContext.rainRenderScale = currentRainRenderScale_;
        renderContext.logSink = getLogSink();
        return renderContext;
    }

    float computeRainRenderScale() const {
        if (pendingRainLayers_.empty()) {
            return 1.0f;
        }
        // 多个 RainLayer 共用同一张雨滴离屏纹理，取最小 renderScale 以避免放大产生锯齿/模糊。
        float scale = pendingRainLayers_.front().renderScale;
        for (const auto& pending : pendingRainLayers_) {
            scale = std::min(scale, pending.renderScale);
        }
        return std::clamp(scale, kMinRainRenderScale, 1.0f);
    }

    /**
     * 销毁所有已创建的图层并清理图层指针列表。
     */
    void destroyLayers() {
        for (auto& layer : layers_) {
            if (layer) {
                layer->cleanup();
            }
        }
        layers_.clear();
        layerPointers_.clear();
        if (passRecorder_) {
            passRecorder_->setLayers(layerPointers_);
        }
    }

    /**
     * 根据待提交的配置重建所有图层。
     *
     * 注意：
     * 1. 使用实际交换链图像数量设置 maxFramesInFlight
     * 2. 调用 createPipelines 时传递正确的 RenderPass（特别是 rainRenderPass）
     * 3. 使用临时容器构建新图层，成功后再替换旧图层，失败时保留旧图层
     */
    bool rebuildLayers(const render_core::RenderContext& renderContext) {
        if (!passRecorder_) {
            return false;
        }

        // 使用临时容器构建新图层，失败时不影响当前图层
        std::vector<std::unique_ptr<render_core::BaseLayer>> newLayers;
        std::vector<render_core::BaseLayer*> newLayerPointers;

        // 创建 RainLayer
        for (const auto& pending : pendingRainLayers_) {
            auto config = pending;
            // 关键：使用实际交换链图像数量，而不是固定的 kMaxFramesInFlight
            config.maxFramesInFlight = static_cast<uint32_t>(swapchainImages_.size());

            auto layer = std::make_unique<render_core::RainLayer>(config);
            if (!layer->initialize(renderContext)) {
                logError("RainLayer 初始化失败，保留旧图层");
                layer->cleanup();
                // 清理临时容器中已创建的图层
                for (auto& tempLayer : newLayers) {
                    if (tempLayer) {
                        tempLayer->cleanup();
                    }
                }
                return false;
            }

            // 关键：必须传递 rainRenderPass，RainLayer 依赖它创建管线
            if (!layer->createPipelines(
                    renderContext,
                    resources_.GetColorPassRenderPass(),
                    resources_.GetBrightnessPassRenderPass(),
                    resources_.GetRainPassRenderPass())) {
                logError("RainLayer createPipelines 失败，保留旧图层");
                layer->cleanup();
                // 清理临时容器中已创建的图层
                for (auto& tempLayer : newLayers) {
                    if (tempLayer) {
                        tempLayer->cleanup();
                    }
                }
                return false;
            }

            newLayerPointers.push_back(layer.get());
            newLayers.push_back(std::move(layer));
        }

        // 创建 BitmapLayer
        for (const auto& pending : pendingBitmapLayers_) {
            auto config = pending.config;
            // 使用实际交换链图像数量
            config.maxFramesInFlight = static_cast<uint32_t>(swapchainImages_.size());

            auto layer = std::make_unique<render_core::BitmapLayer>(config, pending.textureData);
            if (!layer->initialize(renderContext)) {
                logError("BitmapLayer 初始化失败，保留旧图层");
                layer->cleanup();
                // 清理临时容器中已创建的图层
                for (auto& tempLayer : newLayers) {
                    if (tempLayer) {
                        tempLayer->cleanup();
                    }
                }
                return false;
            }

            if (!layer->createPipelines(
                    renderContext,
                    resources_.GetColorPassRenderPass(),
                    resources_.GetBrightnessPassRenderPass())) {
                logError("BitmapLayer createPipelines 失败，保留旧图层");
                layer->cleanup();
                // 清理临时容器中已创建的图层
                for (auto& tempLayer : newLayers) {
                    if (tempLayer) {
                        tempLayer->cleanup();
                    }
                }
                return false;
            }

            newLayerPointers.push_back(layer.get());
            newLayers.push_back(std::move(layer));
        }

        // 创建 LightningLayer
        for (const auto& pending : pendingLightningLayers_) {
            auto config = pending;
            // 使用实际交换链图像数量
            config.maxFramesInFlight = static_cast<uint32_t>(swapchainImages_.size());

            auto layer = std::make_unique<render_core::LightningLayer>(config);
            if (!layer->initialize(renderContext)) {
                logError("LightningLayer 初始化失败，保留旧图层");
                layer->cleanup();
                // 清理临时容器中已创建的图层
                for (auto& tempLayer : newLayers) {
                    if (tempLayer) {
                        tempLayer->cleanup();
                    }
                }
                return false;
            }

            float aspectRatio = 1.0f;
            if (swapchainExtent_.height > 0) {
                aspectRatio = static_cast<float>(swapchainExtent_.width) /
                    static_cast<float>(swapchainExtent_.height);
            }
            layer->setAspectRatio(aspectRatio);

            if (!layer->createPipelines(
                    renderContext,
                    resources_.GetColorPassRenderPass(),
                    resources_.GetBrightnessPassRenderPass())) {
                logError("LightningLayer createPipelines 失败，保留旧图层");
                layer->cleanup();
                // 清理临时容器中已创建的图层
                for (auto& tempLayer : newLayers) {
                    if (tempLayer) {
                        tempLayer->cleanup();
                    }
                }
                return false;
            }

            newLayerPointers.push_back(layer.get());
            newLayers.push_back(std::move(layer));
        }

        // 所有新图层创建成功，销毁旧图层并替换
        destroyLayers();
        layers_ = std::move(newLayers);
        layerPointers_ = std::move(newLayerPointers);

        passRecorder_->setLayers(layerPointers_);
        layersDirty_ = false;
        logInfo("图层重建完成：共 " + std::to_string(layers_.size()) + " 个图层");
        return true;
    }

    bool evaluateCapabilities() {
        auto logSink = getLogSink();
        auto snapshot = render_core::ProbeCapabilities(physicalDevice_, surface_, logSink);

        std::string capSummary = "caps.summary device=" +
            std::string(snapshot.properties.deviceName) +
            " unifiedQueue=" + std::to_string(snapshot.unifiedQueueFamilyIndex);
        getLastCapabilitySummary() = capSummary;

        render_core::ContractRequirements requirements;
        requirements.requireUnifiedQueue = true;
        requirements.requireSurface = true;
        requirements.requireLocalSizeX256 = true;
        requirements.minColorAttachments = 2;

        auto decision = render_core::EvaluateContract(snapshot, requirements, logSink);
        if (!decision.supported) {
            selectedBloomFormat_ = VK_FORMAT_UNDEFINED;
            setLastFailureReason(decision.reason, decision.message);
            return false;
        }
        selectedBloomFormat_ = decision.selectedBloomFormat;
        getLastCapabilitySummary() = capSummary + " bloomFormat=" +
            std::to_string(static_cast<int>(decision.selectedBloomFormat));

        render_core::ClampRequest clampRequest;
        clampRequest.safetyFactor = 0.5f;
        auto clampResult = render_core::ApplyClamp(clampRequest, snapshot, decision, logSink);
        std::string clampSummary = "clamp.summary items=" +
            std::to_string(clampResult.results.size()) +
            " reason=" + std::string(render_core::FailureReasonToString(clampResult.reason));
        getLastClampSummary() = clampSummary;
        if (!clampResult.supported) {
            setLastFailureReason(clampResult.reason, clampResult.message);
            return false;
        }

        setLastFailureReason(render_core::FailureReason::kNone, "");
        return true;
    }

    ANativeWindow* window_ = nullptr;

    VkInstance instance_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;

    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;

    uint32_t graphicsQueueFamily_ = UINT32_MAX;
    uint32_t presentQueueFamily_ = UINT32_MAX;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    VkQueue presentQueue_ = VK_NULL_HANDLE;

    VkCommandPool commandPool_ = VK_NULL_HANDLE;

    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkFormat swapchainFormat_ = VK_FORMAT_UNDEFINED;
    VkExtent2D swapchainExtent_{};
    std::vector<VkImage> swapchainImages_;
    std::vector<VkImageView> swapchainImageViews_;

    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> framebuffers_;

    std::vector<VkCommandBuffer> commandBuffers_;
    std::vector<VkFence> imagesInFlight_;

    std::vector<FrameSync> frames_;
    size_t currentFrame_ = 0;

    int width_ = 0;
    int height_ = 0;

    bool offscreenInitialized_ = false;
    float currentRainRenderScale_ = 1.0f;

    // 致命错误状态：用于标记不可恢复的渲染错误（如 DEVICE_LOST、OUT_OF_MEMORY）
    // 一旦设置为 true，后续所有 drawFrame 调用将立即返回，避免级联失败
    bool fatalError_ = false;
    VkResult lastFatalError_ = VK_SUCCESS;
    // 防止致命错误状态在每帧重复刷日志，只在首次进入 fatal 状态时记录
    bool fatalLogged_ = false;

    render_core::DebugView debugView_ = render_core::DebugView::kFinal;
    VkFormat selectedBloomFormat_ = VK_FORMAT_UNDEFINED;
    render_core::VulkanResources resources_{};
    std::unique_ptr<render_core::PassRecorder> passRecorder_;

    // 图层配置与生命周期管理
    std::vector<render_core::RainLayerConfig> pendingRainLayers_;
    std::vector<render_core::LightningLayerConfig> pendingLightningLayers_;

    struct PendingBitmapLayerData {
        render_core::BitmapLayerConfig config;
        render_core::BitmapTextureData textureData;
    };
    std::vector<PendingBitmapLayerData> pendingBitmapLayers_;

    std::vector<std::unique_ptr<render_core::BaseLayer>> layers_;
    std::vector<render_core::BaseLayer*> layerPointers_;

    // 重力传感器数据（原子存储，用于跨线程安全访问）
    std::atomic<float> rawGravityX_{0.0f};
    std::atomic<float> rawGravityY_{0.0f};
    std::atomic<float> rawGravityZ_{1.0f};  // 默认指向上方
    std::atomic<bool> fullscreenBloomEnabled_{false};
    bool layersDirty_ = false;
    std::chrono::steady_clock::time_point lastFrameTime_{};
    bool hasLastFrameTime_ = false;
};

VulkanRenderer* CreateRenderer() {
    return new VulkanRenderer();
}

void DestroyRenderer(VulkanRenderer* renderer) {
    if (renderer == nullptr) {
        return;
    }
    renderer->destroy();
    delete renderer;
}

bool InitializeRenderer(VulkanRenderer* renderer,
                        JNIEnv* env,
                        jobject surfaceObject,
                        int width,
                        int height) {
    if (renderer == nullptr) {
        return false;
    }
    return renderer->init(env, surfaceObject, width, height);
}

void ResizeRenderer(VulkanRenderer* renderer, int width, int height) {
    if (renderer == nullptr) {
        return;
    }
    renderer->resize(width, height);
}

int DrawFrameRenderer(VulkanRenderer* renderer) {
    if (renderer == nullptr) {
        return static_cast<int>(VK_ERROR_INITIALIZATION_FAILED);
    }
    return renderer->drawFrame();
}

void SetDebugViewRenderer(VulkanRenderer* renderer, int mode) {
    if (renderer == nullptr) {
        return;
    }
    renderer->setDebugView(mode);
}

void SetFullscreenBloomEnabledRenderer(VulkanRenderer* renderer, bool enabled) {
    if (renderer == nullptr) {
        return;
    }
    renderer->setFullscreenBloomEnabled(enabled);
}

void ClearLayersRenderer(VulkanRenderer* renderer) {
    if (renderer == nullptr) {
        return;
    }
    renderer->clearLayers();
}

void AddRainLayerRenderer(
    VulkanRenderer* renderer,
    int maxDrops,
    float radiusMinPx,
    float radiusMaxPx,
    float speedMinPx,
    float speedMaxPx,
    float edgeSoftness,
    float stretch,
    float tailAlpha,
    float renderScale,
    float baseZ
) {
    if (renderer == nullptr) {
        return;
    }
    renderer->addRainLayer(
        maxDrops,
        radiusMinPx,
        radiusMaxPx,
        speedMinPx,
        speedMaxPx,
        edgeSoftness,
        stretch,
        tailAlpha,
        renderScale,
        baseZ
    );
}

void AddLightningLayerRenderer(
    VulkanRenderer* renderer,
    float baseZ,
    int intensity,
    float frequency,
    float trunkWidth,
    float branchProbability,
    float lightningColorR,
    float lightningColorG,
    float lightningColorB,
    float glowIntensity,
    float turbulenceStrength,
    float branchWidthScale,
    float glowColorR,
    float glowColorG,
    float glowColorB,
    float trunkLengthScale
) {
    if (renderer == nullptr) {
        return;
    }
    renderer->addLightningLayer(
        baseZ,
        intensity,
        frequency,
        trunkWidth,
        branchProbability,
        lightningColorR,
        lightningColorG,
        lightningColorB,
        glowIntensity,
        turbulenceStrength,
        branchWidthScale,
        glowColorR,
        glowColorG,
        glowColorB,
        trunkLengthScale
    );
}

void AddBitmapLayerRenderer(
    VulkanRenderer* renderer,
    const uint8_t* rgbaData,
    size_t dataLen,
    int width,
    int height,
    float left,
    float right,
    float bottom,
    float top,
    float baseZ,
    float parallaxFactor,
    float rotationFactor,
    bool enableEdgeGlow,
    int edgeMode,
    float edgeThreshold,
    float edgeGlowIntensity,
    bool highlightFrame,
    float frameWidth,
    float frameColorR,
    float frameColorG,
    float frameColorB,
    float frameGlowIntensity,
    bool frameOutside
) {
    if (renderer == nullptr) {
        return;
    }
    renderer->addBitmapLayer(
        rgbaData,
        dataLen,
        width,
        height,
        left,
        right,
        bottom,
        top,
        baseZ,
        parallaxFactor,
        rotationFactor,
        enableEdgeGlow,
        edgeMode,
        edgeThreshold,
        edgeGlowIntensity,
        highlightFrame,
        frameWidth,
        frameColorR,
        frameColorG,
        frameColorB,
        frameGlowIntensity,
        frameOutside
    );
}

void CommitLayersRenderer(VulkanRenderer* renderer) {
    if (renderer == nullptr) {
        return;
    }
    renderer->commitLayers();
}

void UpdateGravityRenderer(VulkanRenderer* renderer, float gx, float gy, float gz) {
    if (renderer == nullptr) {
        return;
    }
    renderer->updateGravity(gx, gy, gz);
}

}  // namespace vulkan_shell
