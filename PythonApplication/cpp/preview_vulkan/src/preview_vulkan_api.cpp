#include "preview_vulkan_api.h"

#include <atomic>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <string>
#include <thread>
#include <vector>

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_vulkan.h>

#ifdef VK_NO_PROTOTYPES
#undef VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>

#include "render_core/capabilities_probe.h"
#include "render_core/capability_contract.h"
#include "render_core/layers/bitmap_layer.h"
#include "render_core/layers/lightning_layer.h"
#include "render_core/layers/rain_layer.h"
#include "render_core/pass_recorder.h"
#include "render_core/render_context.h"
#include "render_core/vulkan_resources.h"

// 兼容旧版 Vulkan 头文件缺少 portability_subset 宏的情况。
#ifndef VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME
#define VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME "VK_KHR_portability_subset"
#endif

namespace {

std::mutex g_error_mutex;
std::string g_last_error;

void set_last_error(const char* message) {
    std::lock_guard<std::mutex> lock(g_error_mutex);
    if (message) {
        g_last_error = message;
    } else {
        g_last_error.clear();
    }
}

const char* get_last_error() {
    std::lock_guard<std::mutex> lock(g_error_mutex);
    return g_last_error.empty() ? "" : g_last_error.c_str();
}

const char* log_level_label(render_core::LogLevel level) {
    switch (level) {
        case render_core::LogLevel::kDebug:
            return "DEBUG";
        case render_core::LogLevel::kInfo:
            return "INFO";
        case render_core::LogLevel::kWarn:
            return "WARN";
        case render_core::LogLevel::kError:
            return "ERROR";
        default:
            return "UNKNOWN";
    }
}

void render_core_log_callback(render_core::LogLevel level, const char* message, void* user_data) {
    (void)user_data;
    if (message == nullptr) {
        return;
    }
    // 过滤过于频繁的调试日志，避免淹没其他关键信息。
    if (std::strcmp(message, "frame.pass.order Compute->Color->Brightness->BlurH->BlurV->Composite->Rain->Post") == 0 ||
        std::strcmp(message, "frame.debug.view=FINAL target=FINAL") == 0) {
        return;
    }
    fprintf(stderr, "[render_core][%s] %s\n", log_level_label(level), message);
}

struct PendingWindowState {
    bool has_geometry = false;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    bool has_visible = false;
    bool visible = true;
};

struct PendingTextureUpload {
    int texture_id = 0;
    int width = 0;
    int height = 0;
    int stride = 0;
    std::vector<uint8_t> rgba;
};

struct PreviewWindowHandle;

bool init_render_core(PreviewWindowHandle* ctx);
bool update_render_core_swapchain(PreviewWindowHandle* ctx);
bool rebuild_bitmap_layer(PreviewWindowHandle* ctx);

struct PreviewWindowHandle {
    SDL_Window* window = nullptr;

    VkInstance instance = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice physical_device = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue graphics_queue = VK_NULL_HANDLE;
    uint32_t graphics_queue_family = 0;

    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat swapchain_format = VK_FORMAT_UNDEFINED;
    VkExtent2D swapchain_extent{};
    std::vector<VkImage> swapchain_images;
    std::vector<VkImageView> swapchain_image_views;
    VkRenderPass render_pass = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> framebuffers;

    VkCommandPool command_pool = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> command_buffers;
    VkSemaphore image_available = VK_NULL_HANDLE;
    VkSemaphore render_finished = VK_NULL_HANDLE;
    VkFence in_flight = VK_NULL_HANDLE;

    std::atomic<bool> running{false};
    std::atomic<bool> swapchain_dirty{false};
    std::atomic<uint32_t> pending_frames{0};
    std::atomic<uint64_t> frame_index{0};
    std::atomic<float> gravity_x{0.0f};
    std::atomic<float> gravity_y{0.0f};
    std::atomic<float> gravity_z{1.0f};
    std::atomic<bool> dragging{false};

    render_core::LogSink log_sink;
    render_core::RenderContext render_context;
    render_core::SwapchainInfo render_swapchain;
    render_core::VulkanResources render_resources;
    std::unique_ptr<render_core::PassRecorder> pass_recorder;
    std::vector<std::unique_ptr<render_core::BitmapLayer>> bitmap_layers;
    std::vector<std::unique_ptr<render_core::LightningLayer>> lightning_layers;
    std::vector<std::unique_ptr<render_core::RainLayer>> rain_layers;
    std::unordered_map<int, render_core::BitmapTextureData> texture_cache;
    std::vector<PreviewLayerConfig> layer_configs;
    bool offscreen_initialized = false;
    bool render_core_ready = false;

    std::mutex state_mutex;
    PendingWindowState pending_state;
    std::vector<PreviewLayerConfig> pending_layers;
    bool pending_layers_dirty = false;
    std::unordered_map<int, PendingTextureUpload> pending_textures;

    std::thread render_thread;
};

void update_gravity_from_norm(PreviewWindowHandle* ctx, float nx, float ny) {
    constexpr float kGravity = 9.8f;
    float gx = (nx * 2.0f - 1.0f) * kGravity;
    float gy = -(ny * 2.0f - 1.0f) * kGravity;
    float len = std::sqrt(gx * gx + gy * gy);
    if (len > kGravity && len > 1e-5f) {
        float scale = kGravity / len;
        gx *= scale;
        gy *= scale;
    }
    float gz_sq = std::max(0.0f, kGravity * kGravity - gx * gx - gy * gy);
    float gz = std::sqrt(gz_sq);
    ctx->gravity_x.store(gx);
    ctx->gravity_y.store(gy);
    ctx->gravity_z.store(gz);
}


bool init_render_core(PreviewWindowHandle* ctx) {
    ctx->log_sink = render_core::LogSink(render_core_log_callback, nullptr);

    render_core::CapabilitiesSnapshot snapshot = render_core::ProbeCapabilities(
        ctx->physical_device,
        ctx->surface,
        ctx->log_sink
    );
    render_core::ContractRequirements requirements{};
    render_core::ContractDecision decision = render_core::EvaluateContract(
        snapshot,
        requirements,
        ctx->log_sink
    );
    if (!decision.supported) {
        std::string message = "render_core 能力评估失败：" + decision.message;
        set_last_error(message.c_str());
        return false;
    }
    if (decision.selectedBloomFormat == VK_FORMAT_UNDEFINED) {
        set_last_error("render_core 未能选择可用的 bloom 格式");
        return false;
    }

    ctx->render_context.physicalDevice = ctx->physical_device;
    ctx->render_context.device = ctx->device;
    ctx->render_context.selectedBloomFormat = decision.selectedBloomFormat;
    ctx->render_context.rainRenderScale = 1.0f;
    ctx->render_context.logSink = ctx->log_sink;

    if (!update_render_core_swapchain(ctx)) {
        return false;
    }

    ctx->pass_recorder = std::make_unique<render_core::PassRecorder>(ctx->render_resources, ctx->log_sink);
    ctx->pass_recorder->setLayers({});
    ctx->offscreen_initialized = false;

    if (!ctx->layer_configs.empty()) {
        if (!rebuild_bitmap_layer(ctx)) {
            return false;
        }
    }
    ctx->render_core_ready = true;
    return true;
}

bool update_render_core_swapchain(PreviewWindowHandle* ctx) {
    ctx->render_swapchain.format = ctx->swapchain_format;
    ctx->render_swapchain.extent = ctx->swapchain_extent;
    ctx->render_swapchain.renderPass = ctx->render_pass;

    if (!ctx->render_resources.Initialize(ctx->render_context, ctx->render_swapchain)) {
        set_last_error("render_core VulkanResources 初始化失败");
        return false;
    }

    ctx->offscreen_initialized = false;

    if (!ctx->layer_configs.empty()) {
        if (!rebuild_bitmap_layer(ctx)) {
            return false;
        }
    }

    return true;
}

bool rebuild_bitmap_layer(PreviewWindowHandle* ctx) {
    if (ctx->pass_recorder == nullptr) {
        return true;
    }

    for (auto& layer : ctx->bitmap_layers) {
        if (layer) {
            layer->cleanup();
        }
    }
    for (auto& layer : ctx->lightning_layers) {
        if (layer) {
            layer->cleanup();
        }
    }
    for (auto& layer : ctx->rain_layers) {
        if (layer) {
            layer->cleanup();
        }
    }
    ctx->bitmap_layers.clear();
    ctx->lightning_layers.clear();
    ctx->rain_layers.clear();

    float target_rain_scale = 1.0f;
    for (const auto& cfg : ctx->layer_configs) {
        if (cfg.type == PREVIEW_LAYER_RAIN) {
            target_rain_scale = std::max(target_rain_scale, cfg.renderScale);
        }
    }
    if (std::abs(target_rain_scale - ctx->render_context.rainRenderScale) > 0.001f) {
        ctx->render_context.rainRenderScale = target_rain_scale;
        if (!ctx->render_resources.Initialize(ctx->render_context, ctx->render_swapchain)) {
            set_last_error("render_core VulkanResources 初始化失败");
            return false;
        }
    }

    std::vector<render_core::BaseLayer*> layer_ptrs;
    layer_ptrs.reserve(ctx->layer_configs.size());

    float aspect_ratio = 1.0f;
    if (ctx->swapchain_extent.height > 0) {
        aspect_ratio = static_cast<float>(ctx->swapchain_extent.width) /
            static_cast<float>(ctx->swapchain_extent.height);
    }

    for (const auto& cfg : ctx->layer_configs) {
        if (cfg.type == PREVIEW_LAYER_BITMAP) {
            auto it = ctx->texture_cache.find(cfg.texture_id);
            if (it == ctx->texture_cache.end()) {
                ctx->log_sink.Warn("BitmapLayer 缺少纹理数据，texture_id=" + std::to_string(cfg.texture_id));
                continue;
            }

            render_core::BitmapLayerConfig config{};
            config.left = cfg.left;
            config.right = cfg.right;
            config.bottom = cfg.bottom;
            config.top = cfg.top;
            config.baseZ = cfg.baseZ;
            config.parallaxFactor = cfg.parallaxFactor;
            config.rotationFactor = cfg.rotationFactor;
            config.enableEdgeGlow = cfg.enableEdgeGlow != 0;
            config.edgeMode = (cfg.edgeMode == 0) ? render_core::EdgeMode::kSimple : render_core::EdgeMode::kDetailed;
            config.edgeThreshold = cfg.edgeThreshold;
            config.edgeGlowIntensity = cfg.edgeGlowIntensity;
            config.highlightFrame = cfg.highlightFrame != 0;
            config.frameWidth = cfg.frameWidth;
            config.frameColor = {cfg.frameColorR, cfg.frameColorG, cfg.frameColorB};
            config.frameGlowIntensity = cfg.frameGlowIntensity;
            config.frameOutside = cfg.frameOutside != 0;
            config.maxFramesInFlight = static_cast<uint32_t>(std::max<size_t>(1, ctx->framebuffers.size()));

            auto layer = std::make_unique<render_core::BitmapLayer>(config, it->second);
            if (!layer->initialize(ctx->render_context)) {
                ctx->log_sink.Warn("BitmapLayer 初始化失败，texture_id=" + std::to_string(cfg.texture_id));
                continue;
            }
            if (!layer->createPipelines(
                    ctx->render_context,
                    ctx->render_resources.GetColorPassRenderPass(),
                    ctx->render_resources.GetBrightnessPassRenderPass(),
                    ctx->render_resources.GetRainPassRenderPass())) {
                ctx->log_sink.Warn("BitmapLayer 创建管线失败，texture_id=" + std::to_string(cfg.texture_id));
                layer->cleanup();
                continue;
            }

            layer_ptrs.push_back(layer.get());
            ctx->bitmap_layers.push_back(std::move(layer));
            continue;
        }

        if (cfg.type == PREVIEW_LAYER_LIGHTNING) {
            render_core::LightningLayerConfig config{};
            config.baseZ = cfg.baseZ;
            config.intensity = cfg.intensity;
            config.frequency = cfg.frequency;
            config.trunkWidth = cfg.trunkWidth;
            config.branchProbability = cfg.branchProbability;
            config.lightningColor = {cfg.lightningColorR, cfg.lightningColorG, cfg.lightningColorB};
            config.glowIntensity = cfg.glowIntensity;
            config.turbulenceStrength = cfg.turbulenceStrength;
            config.branchWidthScale = cfg.branchWidthScale;
            config.glowColor = {cfg.glowColorR, cfg.glowColorG, cfg.glowColorB};
            config.trunkLengthScale = cfg.trunkLengthScale;
            config.maxFramesInFlight = static_cast<uint32_t>(std::max<size_t>(1, ctx->framebuffers.size()));

            auto layer = std::make_unique<render_core::LightningLayer>(config);
            if (!layer->initialize(ctx->render_context)) {
                ctx->log_sink.Warn("LightningLayer 初始化失败");
                continue;
            }
            layer->setAspectRatio(aspect_ratio);
            if (!layer->createPipelines(
                    ctx->render_context,
                    ctx->render_resources.GetColorPassRenderPass(),
                    ctx->render_resources.GetBrightnessPassRenderPass(),
                    ctx->render_resources.GetRainPassRenderPass())) {
                ctx->log_sink.Warn("LightningLayer 创建管线失败");
                layer->cleanup();
                continue;
            }

            layer_ptrs.push_back(layer.get());
            ctx->lightning_layers.push_back(std::move(layer));
            continue;
        }

        if (cfg.type == PREVIEW_LAYER_RAIN) {
            render_core::RainLayerConfig config{};
            config.baseZ = cfg.baseZ;
            config.maxDrops = cfg.maxDrops;
            config.radiusMinPx = cfg.radiusMinPx;
            config.radiusMaxPx = cfg.radiusMaxPx;
            config.speedMinPx = cfg.speedMinPx;
            config.speedMaxPx = cfg.speedMaxPx;
            config.edgeSoftness = cfg.edgeSoftness;
            config.renderScale = cfg.renderScale;
            config.stretch = cfg.stretch;
            config.tailAlpha = cfg.tailAlpha;
            config.maxFramesInFlight = static_cast<uint32_t>(std::max<size_t>(1, ctx->framebuffers.size()));

            auto layer = std::make_unique<render_core::RainLayer>(config);
            if (!layer->initialize(ctx->render_context)) {
                ctx->log_sink.Warn("RainLayer 初始化失败");
                continue;
            }
            if (!layer->createPipelines(
                    ctx->render_context,
                    ctx->render_resources.GetColorPassRenderPass(),
                    ctx->render_resources.GetBrightnessPassRenderPass(),
                    ctx->render_resources.GetRainPassRenderPass())) {
                ctx->log_sink.Warn("RainLayer 创建管线失败");
                layer->cleanup();
                continue;
            }

            layer_ptrs.push_back(layer.get());
            ctx->rain_layers.push_back(std::move(layer));
            continue;
        }

        ctx->log_sink.Warn("未知图层类型：" + std::to_string(cfg.type));
    }

    ctx->pass_recorder->setLayers(layer_ptrs);
    ctx->offscreen_initialized = false;
    return true;
}

void destroy_swapchain_resources(PreviewWindowHandle* ctx) {
    for (VkFramebuffer fb : ctx->framebuffers) {
        if (fb != VK_NULL_HANDLE) {
            vkDestroyFramebuffer(ctx->device, fb, nullptr);
        }
    }
    ctx->framebuffers.clear();

    if (ctx->render_pass != VK_NULL_HANDLE) {
        vkDestroyRenderPass(ctx->device, ctx->render_pass, nullptr);
        ctx->render_pass = VK_NULL_HANDLE;
    }

    for (VkImageView view : ctx->swapchain_image_views) {
        if (view != VK_NULL_HANDLE) {
            vkDestroyImageView(ctx->device, view, nullptr);
        }
    }
    ctx->swapchain_image_views.clear();

    if (ctx->swapchain != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(ctx->device, ctx->swapchain, nullptr);
        ctx->swapchain = VK_NULL_HANDLE;
    }
    ctx->swapchain_images.clear();
}

bool create_instance(PreviewWindowHandle* ctx) {
    Uint32 extension_count = 0;
    const char* const* extensions = SDL_Vulkan_GetInstanceExtensions(&extension_count);
    if (extensions == nullptr || extension_count == 0) {
        set_last_error("SDL_Vulkan_GetInstanceExtensions 失败");
        return false;
    }

    std::vector<const char*> enabled_extensions(extensions, extensions + extension_count);
#if defined(__APPLE__)
    enabled_extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
#endif

    VkApplicationInfo app_info{};
    app_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app_info.pApplicationName = "preview_vulkan";
    app_info.apiVersion = VK_API_VERSION_1_0;

    VkInstanceCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    create_info.pApplicationInfo = &app_info;
    create_info.enabledExtensionCount = static_cast<uint32_t>(enabled_extensions.size());
    create_info.ppEnabledExtensionNames = enabled_extensions.data();
#if defined(__APPLE__)
    create_info.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
#endif

    if (vkCreateInstance(&create_info, nullptr, &ctx->instance) != VK_SUCCESS) {
        set_last_error("vkCreateInstance 失败");
        return false;
    }

    return true;
}

bool create_surface(PreviewWindowHandle* ctx) {
    if (!SDL_Vulkan_CreateSurface(ctx->window, ctx->instance, nullptr, &ctx->surface)) {
        set_last_error(SDL_GetError());
        return false;
    }
    return true;
}

bool pick_physical_device(PreviewWindowHandle* ctx) {
    uint32_t device_count = 0;
    vkEnumeratePhysicalDevices(ctx->instance, &device_count, nullptr);
    if (device_count == 0) {
        set_last_error("未找到 Vulkan 物理设备");
        return false;
    }

    std::vector<VkPhysicalDevice> devices(device_count);
    vkEnumeratePhysicalDevices(ctx->instance, &device_count, devices.data());

    for (VkPhysicalDevice device : devices) {
        uint32_t queue_family_count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(device, &queue_family_count, nullptr);
        std::vector<VkQueueFamilyProperties> families(queue_family_count);
        vkGetPhysicalDeviceQueueFamilyProperties(device, &queue_family_count, families.data());

        for (uint32_t i = 0; i < queue_family_count; ++i) {
            if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0) {
                continue;
            }
            if (!SDL_Vulkan_GetPresentationSupport(ctx->instance, device, i)) {
                continue;
            }
            ctx->physical_device = device;
            ctx->graphics_queue_family = i;
            return true;
        }
    }

    set_last_error("未找到可用的 Vulkan 设备/队列族");
    return false;
}

bool create_device(PreviewWindowHandle* ctx) {
    float priority = 1.0f;
    VkDeviceQueueCreateInfo queue_info{};
    queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queue_info.queueFamilyIndex = ctx->graphics_queue_family;
    queue_info.queueCount = 1;
    queue_info.pQueuePriorities = &priority;

    std::vector<const char*> extensions;
    extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);

#if defined(__APPLE__)
    uint32_t ext_count = 0;
    vkEnumerateDeviceExtensionProperties(ctx->physical_device, nullptr, &ext_count, nullptr);
    std::vector<VkExtensionProperties> ext_props(ext_count);
    vkEnumerateDeviceExtensionProperties(ctx->physical_device, nullptr, &ext_count, ext_props.data());
    for (const auto& ext : ext_props) {
        if (std::string(ext.extensionName) == VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME) {
            extensions.push_back(VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME);
            break;
        }
    }
#endif

    VkDeviceCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    create_info.queueCreateInfoCount = 1;
    create_info.pQueueCreateInfos = &queue_info;
    create_info.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    create_info.ppEnabledExtensionNames = extensions.data();

    if (vkCreateDevice(ctx->physical_device, &create_info, nullptr, &ctx->device) != VK_SUCCESS) {
        set_last_error("vkCreateDevice 失败");
        return false;
    }

    vkGetDeviceQueue(ctx->device, ctx->graphics_queue_family, 0, &ctx->graphics_queue);
    return true;
}

bool choose_swapchain_format(
    const std::vector<VkSurfaceFormatKHR>& formats,
    VkSurfaceFormatKHR* out_format
) {
    if (formats.empty()) {
        return false;
    }
    for (const auto& format : formats) {
        if (format.format == VK_FORMAT_B8G8R8A8_SRGB &&
            format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            *out_format = format;
            return true;
        }
    }
    *out_format = formats[0];
    return true;
}

VkPresentModeKHR choose_present_mode(const std::vector<VkPresentModeKHR>& modes) {
    for (VkPresentModeKHR mode : modes) {
        if (mode == VK_PRESENT_MODE_MAILBOX_KHR) {
            return mode;
        }
    }
    return VK_PRESENT_MODE_FIFO_KHR;
}

VkExtent2D choose_extent(PreviewWindowHandle* ctx, const VkSurfaceCapabilitiesKHR& caps) {
    if (caps.currentExtent.width != UINT32_MAX) {
        return caps.currentExtent;
    }

    int width = 640;
    int height = 480;
    {
        std::lock_guard<std::mutex> lock(ctx->state_mutex);
        width = ctx->pending_state.width > 0 ? ctx->pending_state.width : width;
        height = ctx->pending_state.height > 0 ? ctx->pending_state.height : height;
    }

    VkExtent2D extent{};
    extent.width = static_cast<uint32_t>(width);
    extent.height = static_cast<uint32_t>(height);

    extent.width = std::max(caps.minImageExtent.width, std::min(caps.maxImageExtent.width, extent.width));
    extent.height = std::max(caps.minImageExtent.height, std::min(caps.maxImageExtent.height, extent.height));
    return extent;
}

bool create_swapchain(PreviewWindowHandle* ctx) {
    VkSurfaceCapabilitiesKHR caps{};
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(ctx->physical_device, ctx->surface, &caps);

    uint32_t format_count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(ctx->physical_device, ctx->surface, &format_count, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(format_count);
    vkGetPhysicalDeviceSurfaceFormatsKHR(ctx->physical_device, ctx->surface, &format_count, formats.data());

    uint32_t present_count = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(ctx->physical_device, ctx->surface, &present_count, nullptr);
    std::vector<VkPresentModeKHR> present_modes(present_count);
    vkGetPhysicalDeviceSurfacePresentModesKHR(ctx->physical_device, ctx->surface, &present_count, present_modes.data());

    VkSurfaceFormatKHR surface_format{};
    if (!choose_swapchain_format(formats, &surface_format)) {
        set_last_error("未找到可用的 SurfaceFormat");
        return false;
    }

    VkPresentModeKHR present_mode = choose_present_mode(present_modes);
    VkExtent2D extent = choose_extent(ctx, caps);

    uint32_t image_count = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && image_count > caps.maxImageCount) {
        image_count = caps.maxImageCount;
    }

    VkSwapchainCreateInfoKHR create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    create_info.surface = ctx->surface;
    create_info.minImageCount = image_count;
    create_info.imageFormat = surface_format.format;
    create_info.imageColorSpace = surface_format.colorSpace;
    create_info.imageExtent = extent;
    create_info.imageArrayLayers = 1;
    create_info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    create_info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    create_info.preTransform = caps.currentTransform;
    create_info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    create_info.presentMode = present_mode;
    create_info.clipped = VK_TRUE;

    if (vkCreateSwapchainKHR(ctx->device, &create_info, nullptr, &ctx->swapchain) != VK_SUCCESS) {
        set_last_error("vkCreateSwapchainKHR 失败");
        return false;
    }

    ctx->swapchain_format = surface_format.format;
    ctx->swapchain_extent = extent;

    uint32_t swapchain_image_count = 0;
    vkGetSwapchainImagesKHR(ctx->device, ctx->swapchain, &swapchain_image_count, nullptr);
    ctx->swapchain_images.resize(swapchain_image_count);
    vkGetSwapchainImagesKHR(ctx->device, ctx->swapchain, &swapchain_image_count, ctx->swapchain_images.data());

    ctx->swapchain_image_views.resize(ctx->swapchain_images.size());
    for (size_t i = 0; i < ctx->swapchain_images.size(); ++i) {
        VkImageViewCreateInfo view_info{};
        view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view_info.image = ctx->swapchain_images[i];
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = ctx->swapchain_format;
        view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        view_info.subresourceRange.baseMipLevel = 0;
        view_info.subresourceRange.levelCount = 1;
        view_info.subresourceRange.baseArrayLayer = 0;
        view_info.subresourceRange.layerCount = 1;

        if (vkCreateImageView(ctx->device, &view_info, nullptr, &ctx->swapchain_image_views[i]) != VK_SUCCESS) {
            set_last_error("vkCreateImageView 失败");
            return false;
        }
    }

    return true;
}

bool create_render_pass(PreviewWindowHandle* ctx) {
    VkAttachmentDescription color_attachment{};
    color_attachment.format = ctx->swapchain_format;
    color_attachment.samples = VK_SAMPLE_COUNT_1_BIT;
    color_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color_attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color_attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    color_attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    color_attachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    VkAttachmentReference color_ref{};
    color_ref.attachment = 0;
    color_ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &color_ref;

    VkSubpassDependency dependency{};
    dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    dependency.dstSubpass = 0;
    dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

    VkRenderPassCreateInfo render_pass_info{};
    render_pass_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    render_pass_info.attachmentCount = 1;
    render_pass_info.pAttachments = &color_attachment;
    render_pass_info.subpassCount = 1;
    render_pass_info.pSubpasses = &subpass;
    render_pass_info.dependencyCount = 1;
    render_pass_info.pDependencies = &dependency;

    if (vkCreateRenderPass(ctx->device, &render_pass_info, nullptr, &ctx->render_pass) != VK_SUCCESS) {
        set_last_error("vkCreateRenderPass 失败");
        return false;
    }
    return true;
}

bool create_framebuffers(PreviewWindowHandle* ctx) {
    ctx->framebuffers.resize(ctx->swapchain_image_views.size());
    for (size_t i = 0; i < ctx->swapchain_image_views.size(); ++i) {
        VkImageView attachments[] = {ctx->swapchain_image_views[i]};

        VkFramebufferCreateInfo framebuffer_info{};
        framebuffer_info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        framebuffer_info.renderPass = ctx->render_pass;
        framebuffer_info.attachmentCount = 1;
        framebuffer_info.pAttachments = attachments;
        framebuffer_info.width = ctx->swapchain_extent.width;
        framebuffer_info.height = ctx->swapchain_extent.height;
        framebuffer_info.layers = 1;

        if (vkCreateFramebuffer(ctx->device, &framebuffer_info, nullptr, &ctx->framebuffers[i]) != VK_SUCCESS) {
            set_last_error("vkCreateFramebuffer 失败");
            return false;
        }
    }
    return true;
}

bool create_command_pool(PreviewWindowHandle* ctx) {
    VkCommandPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_info.queueFamilyIndex = ctx->graphics_queue_family;
    pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;

    if (vkCreateCommandPool(ctx->device, &pool_info, nullptr, &ctx->command_pool) != VK_SUCCESS) {
        set_last_error("vkCreateCommandPool 失败");
        return false;
    }
    return true;
}

bool create_command_buffers(PreviewWindowHandle* ctx) {
    if (!ctx->command_buffers.empty()) {
        vkFreeCommandBuffers(
            ctx->device,
            ctx->command_pool,
            static_cast<uint32_t>(ctx->command_buffers.size()),
            ctx->command_buffers.data()
        );
        ctx->command_buffers.clear();
    }
    ctx->command_buffers.resize(ctx->framebuffers.size());

    VkCommandBufferAllocateInfo alloc_info{};
    alloc_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    alloc_info.commandPool = ctx->command_pool;
    alloc_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc_info.commandBufferCount = static_cast<uint32_t>(ctx->command_buffers.size());

    if (vkAllocateCommandBuffers(ctx->device, &alloc_info, ctx->command_buffers.data()) != VK_SUCCESS) {
        set_last_error("vkAllocateCommandBuffers 失败");
        return false;
    }
    return true;
}

bool record_render_core_frame(
    PreviewWindowHandle* ctx,
    size_t index,
    uint64_t frame_id,
    float clear_r,
    float clear_g,
    float clear_b
) {
    (void)frame_id;
    if (!ctx->render_core_ready || ctx->pass_recorder == nullptr) {
        set_last_error("render_core 尚未初始化");
        return false;
    }

    VkCommandBuffer cmd = ctx->command_buffers[index];

    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    if (vkBeginCommandBuffer(cmd, &begin_info) != VK_SUCCESS) {
        set_last_error("vkBeginCommandBuffer 失败");
        return false;
    }

    render_core::FrameContext frame{};
    frame.commandBuffer = cmd;
    frame.swapchainExtent = ctx->swapchain_extent;
    frame.rainExtent.width = std::max(1u, static_cast<uint32_t>(
        static_cast<float>(ctx->swapchain_extent.width) * ctx->render_context.rainRenderScale
    ));
    frame.rainExtent.height = std::max(1u, static_cast<uint32_t>(
        static_cast<float>(ctx->swapchain_extent.height) * ctx->render_context.rainRenderScale
    ));
    frame.imageIndex = static_cast<uint32_t>(index);
    frame.frameIndex = static_cast<uint32_t>(index);
    frame.offscreenInitialized = ctx->offscreen_initialized;
    frame.debugView = render_core::DebugView::kFinal;

    render_core::PassConfig config{};
    config.colorClearR = 0.0f;
    config.colorClearG = 0.0f;
    config.colorClearB = 0.0f;
    config.colorClearA = 0.0f;
    config.enableFullscreenBloom = false;
    config.gravityX = ctx->gravity_x.load();
    config.gravityY = ctx->gravity_y.load();
    config.gravityZ = ctx->gravity_z.load();

    bool recorded = ctx->pass_recorder->RecordFrame(
        frame,
        config,
        ctx->framebuffers[index],
        ctx->render_pass
    );
    if (!recorded) {
        set_last_error("render_core RecordFrame 失败");
        return false;
    }

    if (vkEndCommandBuffer(cmd) != VK_SUCCESS) {
        set_last_error("vkEndCommandBuffer 失败");
        return false;
    }

    ctx->offscreen_initialized = true;
    return true;
}

void update_layers(PreviewWindowHandle* ctx, float delta_seconds) {
    for (auto& layer : ctx->bitmap_layers) {
        if (layer) {
            layer->update(delta_seconds);
        }
    }
    for (auto& layer : ctx->lightning_layers) {
        if (layer) {
            layer->update(delta_seconds);
        }
    }
    for (auto& layer : ctx->rain_layers) {
        if (layer) {
            layer->update(delta_seconds);
        }
    }
}

float get_display_refresh_rate(SDL_Window* window) {
    if (window == nullptr) {
        return 60.0f;
    }

    SDL_DisplayID display_id = SDL_GetDisplayForWindow(window);
    if (display_id == 0) {
        return 60.0f;
    }

    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(display_id);
    if (mode == nullptr) {
        return 60.0f;
    }

    if (mode->refresh_rate > 1.0f) {
        return mode->refresh_rate;
    }
    if (mode->refresh_rate_numerator > 0 && mode->refresh_rate_denominator > 0) {
        return static_cast<float>(mode->refresh_rate_numerator) /
            static_cast<float>(mode->refresh_rate_denominator);
    }
    return 60.0f;
}

bool apply_pending_texture(PreviewWindowHandle* ctx) {
    std::vector<PreviewLayerConfig> pending_layers;
    bool layers_dirty = false;
    std::unordered_map<int, PendingTextureUpload> pending_textures;

    {
        std::lock_guard<std::mutex> lock(ctx->state_mutex);
        if (ctx->pending_layers_dirty) {
            pending_layers = std::move(ctx->pending_layers);
            ctx->pending_layers.clear();
            ctx->pending_layers_dirty = false;
            layers_dirty = true;
        }
        if (!ctx->pending_textures.empty()) {
            pending_textures = std::move(ctx->pending_textures);
            ctx->pending_textures.clear();
        }
    }

    bool need_rebuild = false;

    if (layers_dirty) {
        ctx->layer_configs = std::move(pending_layers);
        need_rebuild = true;
    }

    if (!pending_textures.empty()) {
        for (auto& entry : pending_textures) {
            render_core::BitmapTextureData data;
            data.width = entry.second.width;
            data.height = entry.second.height;
            data.rgba = std::move(entry.second.rgba);
            ctx->texture_cache[entry.first] = std::move(data);
        }
        need_rebuild = need_rebuild || !ctx->layer_configs.empty();
    }

    if (!need_rebuild) {
        return true;
    }

    if (!ctx->render_core_ready) {
        set_last_error("render_core 尚未初始化，无法更新图层");
        return false;
    }

    vkDeviceWaitIdle(ctx->device);
    if (!rebuild_bitmap_layer(ctx)) {
        return false;
    }

    return true;
}

bool create_sync_objects(PreviewWindowHandle* ctx) {
    VkSemaphoreCreateInfo sem_info{};
    sem_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

    VkFenceCreateInfo fence_info{};
    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    if (vkCreateSemaphore(ctx->device, &sem_info, nullptr, &ctx->image_available) != VK_SUCCESS) {
        set_last_error("vkCreateSemaphore 失败");
        return false;
    }
    if (vkCreateSemaphore(ctx->device, &sem_info, nullptr, &ctx->render_finished) != VK_SUCCESS) {
        set_last_error("vkCreateSemaphore 失败");
        return false;
    }
    if (vkCreateFence(ctx->device, &fence_info, nullptr, &ctx->in_flight) != VK_SUCCESS) {
        set_last_error("vkCreateFence 失败");
        return false;
    }
    return true;
}

bool recreate_swapchain(PreviewWindowHandle* ctx) {
    vkDeviceWaitIdle(ctx->device);
    destroy_swapchain_resources(ctx);

    if (!create_swapchain(ctx)) {
        return false;
    }
    if (!create_render_pass(ctx)) {
        return false;
    }
    if (!create_framebuffers(ctx)) {
        return false;
    }
    if (!create_command_buffers(ctx)) {
        return false;
    }
    if (ctx->render_core_ready) {
        if (!update_render_core_swapchain(ctx)) {
            return false;
        }
    }

    return true;
}

void cleanup(PreviewWindowHandle* ctx) {
    if (ctx == nullptr) {
        return;
    }

    if (ctx->device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(ctx->device);
    }

    if (ctx->render_core_ready) {
        for (auto& layer : ctx->bitmap_layers) {
            if (layer) {
                layer->cleanup();
            }
        }
        for (auto& layer : ctx->lightning_layers) {
            if (layer) {
                layer->cleanup();
            }
        }
        for (auto& layer : ctx->rain_layers) {
            if (layer) {
                layer->cleanup();
            }
        }
        ctx->bitmap_layers.clear();
        ctx->lightning_layers.clear();
        ctx->rain_layers.clear();
        ctx->render_resources.Destroy();
        ctx->pass_recorder.reset();
        ctx->texture_cache.clear();
        ctx->render_core_ready = false;
        ctx->offscreen_initialized = false;
    }

    if (ctx->device != VK_NULL_HANDLE) {
        if (ctx->in_flight != VK_NULL_HANDLE) {
            vkDestroyFence(ctx->device, ctx->in_flight, nullptr);
            ctx->in_flight = VK_NULL_HANDLE;
        }
        if (ctx->render_finished != VK_NULL_HANDLE) {
            vkDestroySemaphore(ctx->device, ctx->render_finished, nullptr);
            ctx->render_finished = VK_NULL_HANDLE;
        }
        if (ctx->image_available != VK_NULL_HANDLE) {
            vkDestroySemaphore(ctx->device, ctx->image_available, nullptr);
            ctx->image_available = VK_NULL_HANDLE;
        }
    }

    destroy_swapchain_resources(ctx);

    if (ctx->device != VK_NULL_HANDLE && ctx->command_pool != VK_NULL_HANDLE) {
        vkDestroyCommandPool(ctx->device, ctx->command_pool, nullptr);
        ctx->command_pool = VK_NULL_HANDLE;
    }

    if (ctx->device != VK_NULL_HANDLE) {
        vkDestroyDevice(ctx->device, nullptr);
        ctx->device = VK_NULL_HANDLE;
    }

    if (ctx->surface != VK_NULL_HANDLE) {
        SDL_Vulkan_DestroySurface(ctx->instance, ctx->surface, nullptr);
        ctx->surface = VK_NULL_HANDLE;
    }

    if (ctx->instance != VK_NULL_HANDLE) {
        vkDestroyInstance(ctx->instance, nullptr);
        ctx->instance = VK_NULL_HANDLE;
    }

    if (ctx->window) {
        SDL_DestroyWindow(ctx->window);
        ctx->window = nullptr;
    }

    SDL_Quit();
}

void render_loop(PreviewWindowHandle* ctx) {
    if (ctx == nullptr) {
        return;
    }

    ctx->running = true;
    auto last_update_time = std::chrono::steady_clock::now();
    while (ctx->running.load()) {
        auto frame_start = std::chrono::steady_clock::now();
        if (ctx->swapchain_dirty.exchange(false)) {
            if (!recreate_swapchain(ctx)) {
                ctx->running = false;
                break;
            }
        }

        if (!apply_pending_texture(ctx)) {
            ctx->running = false;
            break;
        }

        float delta_seconds = std::chrono::duration<float>(frame_start - last_update_time).count();
        last_update_time = frame_start;
        update_layers(ctx, delta_seconds);

        if (vkWaitForFences(ctx->device, 1, &ctx->in_flight, VK_TRUE, UINT64_MAX) != VK_SUCCESS) {
            set_last_error("vkWaitForFences 失败");
            ctx->running = false;
            break;
        }
        if (vkResetFences(ctx->device, 1, &ctx->in_flight) != VK_SUCCESS) {
            set_last_error("vkResetFences 失败");
            ctx->running = false;
            break;
        }

        uint32_t image_index = 0;
        VkResult acquire_result = vkAcquireNextImageKHR(
            ctx->device,
            ctx->swapchain,
            UINT64_MAX,
            ctx->image_available,
            VK_NULL_HANDLE,
            &image_index
        );
        if (acquire_result == VK_ERROR_OUT_OF_DATE_KHR) {
            ctx->swapchain_dirty = true;
            continue;
        }
        if (acquire_result != VK_SUCCESS && acquire_result != VK_SUBOPTIMAL_KHR) {
            set_last_error("vkAcquireNextImageKHR 失败");
            ctx->running = false;
            break;
        }

        if (vkResetCommandBuffer(ctx->command_buffers[image_index], 0) != VK_SUCCESS) {
            set_last_error("vkResetCommandBuffer 失败");
            ctx->running = false;
            break;
        }

        uint64_t frame_id = ctx->frame_index.fetch_add(1);
        if (!record_render_core_frame(ctx, image_index, frame_id, 0.0f, 0.0f, 0.0f)) {
            ctx->running = false;
            break;
        }

        VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo submit_info{};
        submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit_info.waitSemaphoreCount = 1;
        submit_info.pWaitSemaphores = &ctx->image_available;
        submit_info.pWaitDstStageMask = &wait_stage;
        submit_info.commandBufferCount = 1;
        submit_info.pCommandBuffers = &ctx->command_buffers[image_index];
        submit_info.signalSemaphoreCount = 1;
        submit_info.pSignalSemaphores = &ctx->render_finished;

        if (vkQueueSubmit(ctx->graphics_queue, 1, &submit_info, ctx->in_flight) != VK_SUCCESS) {
            set_last_error("vkQueueSubmit 失败");
            ctx->running = false;
            break;
        }

        VkPresentInfoKHR present_info{};
        present_info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        present_info.waitSemaphoreCount = 1;
        present_info.pWaitSemaphores = &ctx->render_finished;
        present_info.swapchainCount = 1;
        present_info.pSwapchains = &ctx->swapchain;
        present_info.pImageIndices = &image_index;

        VkResult present_result = vkQueuePresentKHR(ctx->graphics_queue, &present_info);
        if (present_result == VK_ERROR_OUT_OF_DATE_KHR || present_result == VK_SUBOPTIMAL_KHR) {
            ctx->swapchain_dirty = true;
        } else if (present_result != VK_SUCCESS) {
            set_last_error("vkQueuePresentKHR 失败");
            ctx->running = false;
            break;
        }

        float refresh_rate = get_display_refresh_rate(ctx->window);
        if (refresh_rate < 1.0f) {
            refresh_rate = 60.0f;
        }
        auto frame_budget = std::chrono::duration<float>(1.0f / refresh_rate);
        auto frame_end = std::chrono::steady_clock::now();
        auto elapsed = frame_end - frame_start;
        if (elapsed < frame_budget) {
            std::this_thread::sleep_for(frame_budget - elapsed);
        }
    }
}

}  // namespace

extern "C" {

const char* preview_get_last_error() {
    return get_last_error();
}

void* preview_create(int width, int height) {
    SDL_SetMainReady();
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        set_last_error(SDL_GetError());
        return nullptr;
    }

    SDL_Window* window = SDL_CreateWindow(
        "预览",
        width,
        height,
        SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE
    );
    if (window == nullptr) {
        set_last_error(SDL_GetError());
        SDL_Quit();
        return nullptr;
    }

    auto* ctx = new PreviewWindowHandle();
    ctx->window = window;
    ctx->pending_state.width = width;
    ctx->pending_state.height = height;

    if (!create_instance(ctx) || !create_surface(ctx) || !pick_physical_device(ctx) || !create_device(ctx)) {
        cleanup(ctx);
        delete ctx;
        return nullptr;
    }

    if (!create_swapchain(ctx) || !create_render_pass(ctx) || !create_framebuffers(ctx) ||
        !create_command_pool(ctx) || !create_command_buffers(ctx) || !create_sync_objects(ctx)) {
        cleanup(ctx);
        delete ctx;
        return nullptr;
    }

    if (!init_render_core(ctx)) {
        cleanup(ctx);
        delete ctx;
        return nullptr;
    }

    ctx->pending_frames = 1;
    ctx->render_thread = std::thread(render_loop, ctx);

    set_last_error(nullptr);
    return ctx;
}

void preview_destroy(void* handle) {
    auto* ctx = static_cast<PreviewWindowHandle*>(handle);
    if (ctx == nullptr) {
        set_last_error("preview_destroy 句柄为空");
        return;
    }

    ctx->running = false;
    if (ctx->render_thread.joinable()) {
        ctx->render_thread.join();
    }

    cleanup(ctx);
    delete ctx;
    set_last_error(nullptr);
}

void preview_set_visible(void* handle, bool visible) {
    auto* ctx = static_cast<PreviewWindowHandle*>(handle);
    if (ctx == nullptr) {
        set_last_error("preview_set_visible 句柄为空");
        return;
    }

    std::lock_guard<std::mutex> lock(ctx->state_mutex);
    ctx->pending_state.has_visible = true;
    ctx->pending_state.visible = visible;
    set_last_error(nullptr);
}

void preview_set_geometry(void* handle, int x, int y, int width, int height) {
    auto* ctx = static_cast<PreviewWindowHandle*>(handle);
    if (ctx == nullptr) {
        set_last_error("preview_set_geometry 句柄为空");
        return;
    }

    std::lock_guard<std::mutex> lock(ctx->state_mutex);
    ctx->pending_state.has_geometry = true;
    ctx->pending_state.x = x;
    ctx->pending_state.y = y;
    ctx->pending_state.width = width;
    ctx->pending_state.height = height;
    set_last_error(nullptr);
}

void preview_set_config_json(void* handle, const char* json) {
    (void)handle;
    (void)json;
    set_last_error("preview_set_config_json 尚未实现");
}

void preview_set_bitmap_layers(
    void* handle,
    const PreviewBitmapLayerConfig* layers,
    int count
) {
    auto* ctx = static_cast<PreviewWindowHandle*>(handle);
    if (ctx == nullptr) {
        set_last_error("preview_set_bitmap_layers 句柄为空");
        return;
    }
    if (count < 0) {
        set_last_error("preview_set_bitmap_layers count 无效");
        return;
    }

    std::vector<PreviewLayerConfig> configs;
    if (layers != nullptr && count > 0) {
        configs.reserve(static_cast<size_t>(count));
        for (int i = 0; i < count; ++i) {
            PreviewLayerConfig cfg{};
            cfg.type = PREVIEW_LAYER_BITMAP;
            cfg.texture_id = layers[i].texture_id;
            cfg.left = layers[i].left;
            cfg.right = layers[i].right;
            cfg.bottom = layers[i].bottom;
            cfg.top = layers[i].top;
            cfg.baseZ = layers[i].baseZ;
            cfg.parallaxFactor = layers[i].parallaxFactor;
            cfg.rotationFactor = layers[i].rotationFactor;
            cfg.enableEdgeGlow = layers[i].enableEdgeGlow;
            cfg.edgeMode = layers[i].edgeMode;
            cfg.edgeThreshold = layers[i].edgeThreshold;
            cfg.edgeGlowIntensity = layers[i].edgeGlowIntensity;
            cfg.highlightFrame = layers[i].highlightFrame;
            cfg.frameWidth = layers[i].frameWidth;
            cfg.frameColorR = layers[i].frameColorR;
            cfg.frameColorG = layers[i].frameColorG;
            cfg.frameColorB = layers[i].frameColorB;
            cfg.frameGlowIntensity = layers[i].frameGlowIntensity;
            cfg.frameOutside = layers[i].frameOutside;
            configs.push_back(cfg);
        }
    }

    {
        std::lock_guard<std::mutex> lock(ctx->state_mutex);
        ctx->pending_layers = std::move(configs);
        ctx->pending_layers_dirty = true;
    }

    ctx->pending_frames.fetch_add(1);
    set_last_error(nullptr);
}

void preview_set_layers(
    void* handle,
    const PreviewLayerConfig* layers,
    int count
) {
    auto* ctx = static_cast<PreviewWindowHandle*>(handle);
    if (ctx == nullptr) {
        set_last_error("preview_set_layers 句柄为空");
        return;
    }
    if (count < 0) {
        set_last_error("preview_set_layers count 无效");
        return;
    }

    std::vector<PreviewLayerConfig> configs;
    if (layers != nullptr && count > 0) {
        configs.assign(layers, layers + count);
    }

    {
        std::lock_guard<std::mutex> lock(ctx->state_mutex);
        ctx->pending_layers = std::move(configs);
        ctx->pending_layers_dirty = true;
    }

    ctx->pending_frames.fetch_add(1);
    set_last_error(nullptr);
}

void preview_pump_events(void* handle) {
    auto* ctx = static_cast<PreviewWindowHandle*>(handle);
    if (ctx == nullptr) {
        set_last_error("preview_pump_events 句柄为空");
        return;
    }

    SDL_Event event;
    const Uint32 window_id = SDL_GetWindowID(ctx->window);
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
            ctx->running = false;
            break;
        }
        if (event.type == SDL_EVENT_WINDOW_RESIZED) {
            ctx->swapchain_dirty = true;
            ctx->pending_frames.fetch_add(1);
        }
        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
            if (event.button.button == SDL_BUTTON_LEFT && event.button.windowID == window_id) {
                ctx->dragging.store(true);
                int w = 0;
                int h = 0;
                SDL_GetWindowSize(ctx->window, &w, &h);
                if (w > 0 && h > 0) {
                    float nx = static_cast<float>(event.button.x) / static_cast<float>(w);
                    float ny = static_cast<float>(event.button.y) / static_cast<float>(h);
                    update_gravity_from_norm(ctx, nx, ny);
                    ctx->pending_frames.fetch_add(1);
                }
            }
        } else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
            if (event.button.button == SDL_BUTTON_LEFT && event.button.windowID == window_id) {
                ctx->dragging.store(false);
            }
        } else if (event.type == SDL_EVENT_MOUSE_MOTION) {
            if (ctx->dragging.load() && event.motion.windowID == window_id) {
                int w = 0;
                int h = 0;
                SDL_GetWindowSize(ctx->window, &w, &h);
                if (w > 0 && h > 0) {
                    float nx = static_cast<float>(event.motion.x) / static_cast<float>(w);
                    float ny = static_cast<float>(event.motion.y) / static_cast<float>(h);
                    update_gravity_from_norm(ctx, nx, ny);
                    ctx->pending_frames.fetch_add(1);
                }
            }
        }
    }

    PendingWindowState pending;
    {
        std::lock_guard<std::mutex> lock(ctx->state_mutex);
        pending = ctx->pending_state;
        ctx->pending_state.has_geometry = false;
        ctx->pending_state.has_visible = false;
    }

    if (pending.has_geometry && ctx->window) {
        SDL_SetWindowPosition(ctx->window, pending.x, pending.y);
        SDL_SetWindowSize(ctx->window, pending.width, pending.height);
        ctx->swapchain_dirty = true;
        ctx->pending_frames.fetch_add(1);
    }
    if (pending.has_visible && ctx->window) {
        if (pending.visible) {
            SDL_ShowWindow(ctx->window);
            ctx->pending_frames.fetch_add(1);
        } else {
            SDL_HideWindow(ctx->window);
        }
    }

    set_last_error(nullptr);
}

void preview_update_texture_rgba(
    void* handle,
    int texture_id,
    const void* data,
    int width,
    int height,
    int stride
) {
    auto* ctx = static_cast<PreviewWindowHandle*>(handle);
    if (ctx == nullptr) {
        set_last_error("preview_update_texture_rgba 句柄为空");
        return;
    }
    if (data == nullptr) {
        set_last_error("preview_update_texture_rgba 数据为空");
        return;
    }
    if (width <= 0 || height <= 0) {
        set_last_error("preview_update_texture_rgba 尺寸无效");
        return;
    }

    const int bytes_per_row = width * 4;
    int src_stride = stride > 0 ? stride : bytes_per_row;
    if (src_stride < bytes_per_row) {
        set_last_error("preview_update_texture_rgba stride 小于 width*4");
        return;
    }

    std::vector<uint8_t> rgba;
    rgba.resize(static_cast<size_t>(bytes_per_row) * static_cast<size_t>(height));

    const auto* src = static_cast<const uint8_t*>(data);
    for (int y = 0; y < height; ++y) {
        int src_y = height - 1 - y;
        const uint8_t* row = src + static_cast<size_t>(src_y) * static_cast<size_t>(src_stride);
        std::memcpy(
            rgba.data() + static_cast<size_t>(y) * static_cast<size_t>(bytes_per_row),
            row,
            static_cast<size_t>(bytes_per_row)
        );
    }

    PendingTextureUpload pending;
    pending.texture_id = texture_id;
    pending.width = width;
    pending.height = height;
    pending.stride = bytes_per_row;
    pending.rgba = std::move(rgba);

    {
        std::lock_guard<std::mutex> lock(ctx->state_mutex);
        ctx->pending_textures[texture_id] = std::move(pending);
    }

    ctx->pending_frames.fetch_add(1);
    set_last_error(nullptr);
}

void preview_request_update(void* handle) {
    auto* ctx = static_cast<PreviewWindowHandle*>(handle);
    if (ctx == nullptr) {
        set_last_error("preview_request_update 句柄为空");
        return;
    }

    uint32_t current = ctx->pending_frames.load();
    while (current < 2 && !ctx->pending_frames.compare_exchange_weak(current, current + 1)) {
        // 继续尝试，避免竞争导致丢帧。
    }
    set_last_error(nullptr);
}

}  // extern "C"
