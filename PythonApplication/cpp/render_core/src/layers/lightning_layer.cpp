#include "render_core/layers/lightning_layer.h"

#include <algorithm>
#include <cstring>
#include <string>

#include "render_core/lightning_shaders.h"
#include "render_core/vk_utils.h"

namespace render_core {

namespace {

struct alignas(16) LightningConfigUbo {
    float frequency;
    float trunkWidth;
    float branchWidth;
    float trunkLength;
    float branchProb;
    float turbulence;
    float compensationX;
    float compensationY;
    float branchLengthMin;
    float branchLengthMax;
    int intensity;
    int branchCountMin;
    int branchCountMax;
    int minBranchSegments;
    int maxBranchDepth;
    int padding;
};

struct alignas(16) LightningColorsUbo {
    float coreColor[4];
    float innerColor[4];
    float outerColor[4];
    float scatterColor[4];
};

struct alignas(16) BrightnessConfigUbo {
    float glowIntensity;
    float pad0;
    float pad1;
    float pad2;
    float glowColor[4];
};

struct alignas(16) ComputePushConstants {
    float time;
    float deltaTime;
    float pad0;
    float pad1;
};

struct alignas(16) GraphicsPushConstants {
    float projection[16];
    float time;
    int totalSegments;
    float baseZ;
    float pad;
};

void SetViewportAndScissor(VkCommandBuffer cmd, const VkExtent2D& extent) {
    VkViewport viewport{};
    viewport.x = 0.0f;
    viewport.y = static_cast<float>(extent.height);
    viewport.width = static_cast<float>(extent.width);
    viewport.height = -static_cast<float>(extent.height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;

    VkRect2D scissor{};
    scissor.offset = {0, 0};
    scissor.extent = extent;

    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
}

bool CreateUboBuffer(
    VkDevice device,
    VkPhysicalDevice physicalDevice,
    VkDeviceSize size,
    VkBuffer* outBuffer,
    VkDeviceMemory* outMemory,
    void** outMapped,
    const LogSink& logSink,
    const char* label
) {
    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = size;
    bufferInfo.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VkResult result = vkCreateBuffer(device, &bufferInfo, nullptr, outBuffer);
    if (result != VK_SUCCESS) {
        logSink.Error(std::string("LightningLayer vkCreateBuffer 失败(") + label + "): " +
                      VkResultToString(result));
        return false;
    }

    VkMemoryRequirements memReqs{};
    vkGetBufferMemoryRequirements(device, *outBuffer, &memReqs);

    VkPhysicalDeviceMemoryProperties memProps{};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memProps);

    uint32_t memType = UINT32_MAX;
    VkMemoryPropertyFlags props = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for (uint32_t i = 0; i < memProps.memoryTypeCount; i++) {
        if ((memReqs.memoryTypeBits & (1u << i)) &&
            (memProps.memoryTypes[i].propertyFlags & props) == props) {
            memType = i;
            break;
        }
    }
    if (memType == UINT32_MAX) {
        logSink.Error(std::string("LightningLayer 找不到合适内存类型(") + label + ")");
        vkDestroyBuffer(device, *outBuffer, nullptr);
        *outBuffer = VK_NULL_HANDLE;
        return false;
    }

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReqs.size;
    allocInfo.memoryTypeIndex = memType;

    result = vkAllocateMemory(device, &allocInfo, nullptr, outMemory);
    if (result != VK_SUCCESS) {
        logSink.Error(std::string("LightningLayer vkAllocateMemory 失败(") + label + "): " +
                      VkResultToString(result));
        vkDestroyBuffer(device, *outBuffer, nullptr);
        *outBuffer = VK_NULL_HANDLE;
        return false;
    }

    result = vkBindBufferMemory(device, *outBuffer, *outMemory, 0);
    if (result != VK_SUCCESS) {
        logSink.Error(std::string("LightningLayer vkBindBufferMemory 失败(") + label + ")");
        vkFreeMemory(device, *outMemory, nullptr);
        vkDestroyBuffer(device, *outBuffer, nullptr);
        *outBuffer = VK_NULL_HANDLE;
        *outMemory = VK_NULL_HANDLE;
        return false;
    }

    result = vkMapMemory(device, *outMemory, 0, size, 0, outMapped);
    if (result != VK_SUCCESS) {
        logSink.Error(std::string("LightningLayer vkMapMemory 失败(") + label + ")");
        vkFreeMemory(device, *outMemory, nullptr);
        vkDestroyBuffer(device, *outBuffer, nullptr);
        *outBuffer = VK_NULL_HANDLE;
        *outMemory = VK_NULL_HANDLE;
        *outMapped = nullptr;
        return false;
    }

    return true;
}

}  // namespace

LightningLayer::LightningLayer(const LightningLayerConfig& config)
    : BaseLayer(config.baseZ, 0.0f, 0.0f)
    , config_(config) {
    maxConcurrentLightning_ = std::clamp(config_.intensity, 1, 5);
    totalSegments_ = maxConcurrentLightning_ * MAX_SEGMENTS_PER_LIGHTNING;
    maxFramesInFlight_ = std::max<uint32_t>(1, config_.maxFramesInFlight);
}

bool LightningLayer::initialize(const RenderContext& context) {
    device_ = context.device;
    physicalDevice_ = context.physicalDevice;
    logSink_ = context.logSink;

    if (device_ == VK_NULL_HANDLE || physicalDevice_ == VK_NULL_HANDLE) {
        logSink_.Error("LightningLayer 初始化失败：device/physicalDevice 无效");
        return false;
    }

    computePipelineManager_.initialize(device_);
    calculateColorGradient();

    if (!createSegmentBuffer()) {
        cleanup();
        return false;
    }
    if (!createStateBuffer()) {
        cleanup();
        return false;
    }
    if (!createConfigBuffer()) {
        cleanup();
        return false;
    }
    if (!createColorBuffer()) {
        cleanup();
        return false;
    }

    updateConfigBuffer();
    updateColorBuffer();

    if (!createDescriptorSetLayout()) {
        cleanup();
        return false;
    }
    if (!createDescriptorPool()) {
        cleanup();
        return false;
    }
    if (!allocateDescriptorSets()) {
        cleanup();
        return false;
    }
    if (!updateDescriptorSets()) {
        cleanup();
        return false;
    }

    logSink_.Info("LightningLayer 初始化完成");
    return true;
}

bool LightningLayer::createPipelines(
    const RenderContext&,
    VkRenderPass colorRenderPass,
    VkRenderPass brightnessRenderPass,
    VkRenderPass
) {
    if (device_ == VK_NULL_HANDLE || descriptorSetLayout_ == VK_NULL_HANDLE) {
        logSink_.Error("LightningLayer 创建管线失败：未初始化基础资源");
        return false;
    }

    if (!createShaderModules()) {
        return false;
    }
    if (!createComputePipelineLayout()) {
        return false;
    }
    if (!createGraphicsPipelineLayout()) {
        return false;
    }
    if (!createComputePipeline()) {
        return false;
    }
    if (!createGraphicsPipelines(colorRenderPass, brightnessRenderPass)) {
        return false;
    }

    logSink_.Info("LightningLayer 管线创建完成");
    return true;
}

bool LightningLayer::recordComputePass(
    VkCommandBuffer commandBuffer,
    const FrameContext& frame
) {
    if (commandBuffer == VK_NULL_HANDLE) {
        logSink_.Error("LightningLayer recordComputePass 失败：commandBuffer 无效");
        return false;
    }
    if (computePipeline_ == VK_NULL_HANDLE || computePipelineLayout_ == VK_NULL_HANDLE) {
        logSink_.Error("LightningLayer recordComputePass 失败：管线未创建");
        return false;
    }
    if (frame.imageIndex >= perFrameUbos_.size()) {
        logSink_.Error("LightningLayer recordComputePass 失败：imageIndex 超出范围");
        return false;
    }

    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, computePipeline_);

    VkDescriptorSet descriptorSet = perFrameUbos_[frame.imageIndex].descriptorSet;
    vkCmdBindDescriptorSets(
        commandBuffer,
        VK_PIPELINE_BIND_POINT_COMPUTE,
        computePipelineLayout_,
        1, 1, &descriptorSet,  // set = 1 匹配着色器声明
        0, nullptr
    );

    updatePushConstants(commandBuffer, true);

    uint32_t groups = (totalSegments_ > 0)
        ? static_cast<uint32_t>((totalSegments_ + WORK_GROUP_SIZE - 1) / WORK_GROUP_SIZE)
        : 0;
    if (groups > 0) {
        vkCmdDispatch(commandBuffer, groups, 1, 1);
    }

    insertComputeToGraphicsBarrier(commandBuffer);
    return true;
}

bool LightningLayer::recordColorPass(
    VkCommandBuffer commandBuffer,
    const FrameContext& frame,
    const LayerRenderParams& params
) {
    if (commandBuffer == VK_NULL_HANDLE) {
        logSink_.Error("LightningLayer recordColorPass 失败：commandBuffer 无效");
        return false;
    }
    if (colorPipeline_ == VK_NULL_HANDLE || graphicsPipelineLayout_ == VK_NULL_HANDLE) {
        logSink_.Error("LightningLayer recordColorPass 失败：管线未创建");
        return false;
    }
    if (frame.imageIndex >= perFrameUbos_.size()) {
        logSink_.Error("LightningLayer recordColorPass 失败：imageIndex 超出范围");
        return false;
    }
    if (frame.swapchainExtent.width == 0 || frame.swapchainExtent.height == 0) {
        return true;
    }
    if (totalSegments_ <= 0) {
        return true;
    }

    GraphicsPushConstants push{};
    std::memcpy(push.projection, params.projectionMatrix.data(), sizeof(push.projection));
    push.time = accumulatedTime_;
    push.totalSegments = totalSegments_;
    push.baseZ = baseZ();

    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, colorPipeline_);

    VkDescriptorSet descriptorSet = perFrameUbos_[frame.imageIndex].descriptorSet;
    vkCmdBindDescriptorSets(
        commandBuffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        graphicsPipelineLayout_,
        1, 1, &descriptorSet,  // set = 1 匹配着色器声明
        0, nullptr
    );

    vkCmdPushConstants(
        commandBuffer,
        graphicsPipelineLayout_,
        VK_SHADER_STAGE_VERTEX_BIT,
        0,
        sizeof(push),
        &push
    );

    SetViewportAndScissor(commandBuffer, frame.swapchainExtent);
    vkCmdDraw(commandBuffer, static_cast<uint32_t>(totalSegments_) * 6u, 1, 0, 0);
    return true;
}

bool LightningLayer::recordBrightnessPass(
    VkCommandBuffer commandBuffer,
    const FrameContext& frame,
    const LayerRenderParams& params
) {
    if (commandBuffer == VK_NULL_HANDLE) {
        logSink_.Error("LightningLayer recordBrightnessPass 失败：commandBuffer 无效");
        return false;
    }
    if (brightnessPipeline_ == VK_NULL_HANDLE || graphicsPipelineLayout_ == VK_NULL_HANDLE) {
        logSink_.Error("LightningLayer recordBrightnessPass 失败：管线未创建");
        return false;
    }
    if (frame.imageIndex >= perFrameUbos_.size()) {
        logSink_.Error("LightningLayer recordBrightnessPass 失败：imageIndex 超出范围");
        return false;
    }
    if (frame.swapchainExtent.width == 0 || frame.swapchainExtent.height == 0) {
        return true;
    }
    if (totalSegments_ <= 0) {
        return true;
    }

    GraphicsPushConstants push{};
    std::memcpy(push.projection, params.projectionMatrix.data(), sizeof(push.projection));
    push.time = accumulatedTime_;
    push.totalSegments = totalSegments_;
    push.baseZ = baseZ();

    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, brightnessPipeline_);

    VkDescriptorSet descriptorSet = perFrameUbos_[frame.imageIndex].descriptorSet;
    vkCmdBindDescriptorSets(
        commandBuffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        graphicsPipelineLayout_,
        1, 1, &descriptorSet,  // set = 1 匹配着色器声明
        0, nullptr
    );

    vkCmdPushConstants(
        commandBuffer,
        graphicsPipelineLayout_,
        VK_SHADER_STAGE_VERTEX_BIT,
        0,
        sizeof(push),
        &push
    );

    SetViewportAndScissor(commandBuffer, frame.swapchainExtent);
    vkCmdDraw(commandBuffer, static_cast<uint32_t>(totalSegments_) * 6u, 1, 0, 0);
    return true;
}

void LightningLayer::update(float deltaSeconds) {
    deltaTime_ = std::clamp(deltaSeconds, 0.0f, 0.05f);
    accumulatedTime_ += deltaTime_;
}

void LightningLayer::cleanup() {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }

    for (auto& slot : perFrameUbos_) {
        if (slot.configMapped) {
            vkUnmapMemory(device_, slot.configMemory);
            slot.configMapped = nullptr;
        }
        if (slot.colorMapped) {
            vkUnmapMemory(device_, slot.colorMemory);
            slot.colorMapped = nullptr;
        }
        if (slot.brightnessConfigMapped) {
            vkUnmapMemory(device_, slot.brightnessConfigMemory);
            slot.brightnessConfigMapped = nullptr;
        }
    }

    if (colorPipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, colorPipeline_, nullptr);
        colorPipeline_ = VK_NULL_HANDLE;
    }
    if (brightnessPipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, brightnessPipeline_, nullptr);
        brightnessPipeline_ = VK_NULL_HANDLE;
    }
    if (graphicsPipelineLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device_, graphicsPipelineLayout_, nullptr);
        graphicsPipelineLayout_ = VK_NULL_HANDLE;
    }
    if (computePipelineLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device_, computePipelineLayout_, nullptr);
        computePipelineLayout_ = VK_NULL_HANDLE;
    }
    if (descriptorPool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
        descriptorPool_ = VK_NULL_HANDLE;
    }
    if (descriptorSetLayout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, descriptorSetLayout_, nullptr);
        descriptorSetLayout_ = VK_NULL_HANDLE;
    }
    if (emptyDescriptorSetLayout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, emptyDescriptorSetLayout_, nullptr);
        emptyDescriptorSetLayout_ = VK_NULL_HANDLE;
    }

    if (computeShaderModule_ != VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_, computeShaderModule_, nullptr);
        computeShaderModule_ = VK_NULL_HANDLE;
    }
    if (colorVertShaderModule_ != VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_, colorVertShaderModule_, nullptr);
        colorVertShaderModule_ = VK_NULL_HANDLE;
    }
    if (colorFragShaderModule_ != VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_, colorFragShaderModule_, nullptr);
        colorFragShaderModule_ = VK_NULL_HANDLE;
    }
    if (brightVertShaderModule_ != VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_, brightVertShaderModule_, nullptr);
        brightVertShaderModule_ = VK_NULL_HANDLE;
    }
    if (brightFragShaderModule_ != VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_, brightFragShaderModule_, nullptr);
        brightFragShaderModule_ = VK_NULL_HANDLE;
    }

    for (auto& slot : perFrameUbos_) {
        if (slot.configBuffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(device_, slot.configBuffer, nullptr);
        }
        if (slot.configMemory != VK_NULL_HANDLE) {
            vkFreeMemory(device_, slot.configMemory, nullptr);
        }
        if (slot.colorBuffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(device_, slot.colorBuffer, nullptr);
        }
        if (slot.colorMemory != VK_NULL_HANDLE) {
            vkFreeMemory(device_, slot.colorMemory, nullptr);
        }
        if (slot.brightnessConfigBuffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(device_, slot.brightnessConfigBuffer, nullptr);
        }
        if (slot.brightnessConfigMemory != VK_NULL_HANDLE) {
            vkFreeMemory(device_, slot.brightnessConfigMemory, nullptr);
        }
    }
    perFrameUbos_.clear();

    segmentBuffer_.cleanup();
    stateBuffer_.cleanup();

    computePipelineManager_.cleanup();
    computePipeline_ = VK_NULL_HANDLE;

    device_ = VK_NULL_HANDLE;
    physicalDevice_ = VK_NULL_HANDLE;
}

void LightningLayer::setAspectRatio(float aspectRatio) {
    compensationX_ = (aspectRatio > 0.0f) ? aspectRatio : 1.0f;
    compensationY_ = 1.0f;
    updateConfigBuffer();
}

bool LightningLayer::createShaderModules() {
    // 检查所有模块是否已创建
    if (computeShaderModule_ != VK_NULL_HANDLE &&
        colorVertShaderModule_ != VK_NULL_HANDLE &&
        colorFragShaderModule_ != VK_NULL_HANDLE &&
        brightVertShaderModule_ != VK_NULL_HANDLE &&
        brightFragShaderModule_ != VK_NULL_HANDLE) {
        return true;
    }

    if (computeShaderModule_ == VK_NULL_HANDLE) {
        if (!createShaderModule(
                reinterpret_cast<const uint32_t*>(kLightningCompSpv),
                kLightningCompSpvSize,
                &computeShaderModule_)) {
            return false;
        }
    }
    if (colorVertShaderModule_ == VK_NULL_HANDLE) {
        if (!createShaderModule(
                reinterpret_cast<const uint32_t*>(kLightningColorVertSpv),
                kLightningColorVertSpvSize,
                &colorVertShaderModule_)) {
            return false;
        }
    }
    if (colorFragShaderModule_ == VK_NULL_HANDLE) {
        if (!createShaderModule(
                reinterpret_cast<const uint32_t*>(kLightningColorFragSpv),
                kLightningColorFragSpvSize,
                &colorFragShaderModule_)) {
            return false;
        }
    }
    if (brightVertShaderModule_ == VK_NULL_HANDLE) {
        if (!createShaderModule(
                reinterpret_cast<const uint32_t*>(kLightningBrightnessVertSpv),
                kLightningBrightnessVertSpvSize,
                &brightVertShaderModule_)) {
            return false;
        }
    }
    if (brightFragShaderModule_ == VK_NULL_HANDLE) {
        if (!createShaderModule(
                reinterpret_cast<const uint32_t*>(kLightningBrightnessFragSpv),
                kLightningBrightnessFragSpvSize,
                &brightFragShaderModule_)) {
            return false;
        }
    }
    return true;
}

bool LightningLayer::createShaderModule(
    const uint32_t* code,
    size_t size,
    VkShaderModule* outModule
) {
    if (!code || size == 0 || !outModule) {
        return false;
    }

    VkShaderModuleCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    createInfo.codeSize = size;
    createInfo.pCode = code;

    VkResult result = vkCreateShaderModule(device_, &createInfo, nullptr, outModule);
    if (result != VK_SUCCESS) {
        logSink_.Error("LightningLayer 创建 ShaderModule 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool LightningLayer::createSegmentBuffer() {
    if (totalSegments_ <= 0) {
        logSink_.Error("LightningLayer 创建 SegmentBuffer 失败：totalSegments 无效");
        return false;
    }

    VkDeviceSize bufferSize = static_cast<VkDeviceSize>(totalSegments_) * SEGMENT_STRIDE;
    if (!segmentBuffer_.create(
            device_,
            physicalDevice_,
            bufferSize,
            0,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {
        logSink_.Error("LightningLayer 创建 SegmentBuffer 失败");
        return false;
    }

    float* data = static_cast<float*>(segmentBuffer_.map());
    if (!data) {
        logSink_.Error("LightningLayer SegmentBuffer 映射失败");
        return false;
    }

    const size_t floatsPerSegment = SEGMENT_STRIDE / sizeof(float);
    for (int i = 0; i < totalSegments_; i++) {
        float* seg = data + static_cast<size_t>(i) * floatsPerSegment;
        std::memset(seg, 0, SEGMENT_STRIDE);
        seg[4] = -1.0f;  // 标记为未激活
    }
    segmentBuffer_.unmap();
    return true;
}

bool LightningLayer::createStateBuffer() {
    VkDeviceSize bufferSize = 16 * sizeof(float);
    if (!stateBuffer_.create(
            device_,
            physicalDevice_,
            bufferSize,
            0,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {
        logSink_.Error("LightningLayer 创建 StateBuffer 失败");
        return false;
    }

    void* data = stateBuffer_.map();
    if (!data) {
        logSink_.Error("LightningLayer StateBuffer 映射失败");
        return false;
    }
    std::memset(data, 0, static_cast<size_t>(bufferSize));
    stateBuffer_.unmap();
    return true;
}

bool LightningLayer::createConfigBuffer() {
    perFrameUbos_.assign(maxFramesInFlight_, {});
    for (uint32_t i = 0; i < maxFramesInFlight_; i++) {
        if (!CreateUboBuffer(
                device_,
                physicalDevice_,
                sizeof(LightningConfigUbo),
                &perFrameUbos_[i].configBuffer,
                &perFrameUbos_[i].configMemory,
                &perFrameUbos_[i].configMapped,
                logSink_,
                "config")) {
            return false;
        }
    }
    return true;
}

bool LightningLayer::createColorBuffer() {
    for (uint32_t i = 0; i < maxFramesInFlight_; i++) {
        if (!CreateUboBuffer(
                device_,
                physicalDevice_,
                sizeof(LightningColorsUbo),
                &perFrameUbos_[i].colorBuffer,
                &perFrameUbos_[i].colorMemory,
                &perFrameUbos_[i].colorMapped,
                logSink_,
                "colors")) {
            return false;
        }

        if (!CreateUboBuffer(
                device_,
                physicalDevice_,
                sizeof(BrightnessConfigUbo),
                &perFrameUbos_[i].brightnessConfigBuffer,
                &perFrameUbos_[i].brightnessConfigMemory,
                &perFrameUbos_[i].brightnessConfigMapped,
                logSink_,
                "brightness")) {
            return false;
        }
    }
    return true;
}

bool LightningLayer::createDescriptorSetLayout() {
    // 着色器使用 set = 1，因此需要创建空的 set 0 和实际的 set 1
    // 先创建空的 set 0 占位符
    VkDescriptorSetLayoutCreateInfo emptyLayoutInfo{};
    emptyLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    emptyLayoutInfo.bindingCount = 0;
    emptyLayoutInfo.pBindings = nullptr;

    VkResult result = vkCreateDescriptorSetLayout(device_, &emptyLayoutInfo, nullptr, &emptyDescriptorSetLayout_);
    if (result != VK_SUCCESS) {
        logSink_.Error("LightningLayer 创建空 DescriptorSetLayout 失败：" + VkResultToString(result));
        return false;
    }

    // 创建 set 1 的实际布局
    VkDescriptorSetLayoutBinding bindings[5]{};

    // binding 0: segment SSBO (compute + vertex)
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_VERTEX_BIT;

    // binding 1: state SSBO (compute only)
    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // binding 2: config UBO (compute)
    bindings[2].binding = 2;
    bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[2].descriptorCount = 1;
    bindings[2].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    // binding 3: colors UBO (fragment)
    bindings[3].binding = 3;
    bindings[3].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[3].descriptorCount = 1;
    bindings[3].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    // binding 4: brightness config UBO (fragment)
    bindings[4].binding = 4;
    bindings[4].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[4].descriptorCount = 1;
    bindings[4].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 5;
    layoutInfo.pBindings = bindings;

    result = vkCreateDescriptorSetLayout(device_, &layoutInfo, nullptr, &descriptorSetLayout_);
    if (result != VK_SUCCESS) {
        logSink_.Error("LightningLayer 创建 DescriptorSetLayout 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool LightningLayer::createDescriptorPool() {
    VkDescriptorPoolSize poolSizes[2]{};
    poolSizes[0].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    poolSizes[0].descriptorCount = maxFramesInFlight_ * 2;
    poolSizes[1].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    poolSizes[1].descriptorCount = maxFramesInFlight_ * 3;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.poolSizeCount = 2;
    poolInfo.pPoolSizes = poolSizes;
    poolInfo.maxSets = maxFramesInFlight_;

    VkResult result = vkCreateDescriptorPool(device_, &poolInfo, nullptr, &descriptorPool_);
    if (result != VK_SUCCESS) {
        logSink_.Error("LightningLayer 创建 DescriptorPool 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool LightningLayer::allocateDescriptorSets() {
    std::vector<VkDescriptorSetLayout> layouts(maxFramesInFlight_, descriptorSetLayout_);
    std::vector<VkDescriptorSet> sets(maxFramesInFlight_, VK_NULL_HANDLE);

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = descriptorPool_;
    allocInfo.descriptorSetCount = maxFramesInFlight_;
    allocInfo.pSetLayouts = layouts.data();

    VkResult result = vkAllocateDescriptorSets(device_, &allocInfo, sets.data());
    if (result != VK_SUCCESS) {
        logSink_.Error("LightningLayer 分配 DescriptorSet 失败：" + VkResultToString(result));
        return false;
    }

    for (uint32_t i = 0; i < maxFramesInFlight_; i++) {
        perFrameUbos_[i].descriptorSet = sets[i];
    }
    return true;
}

bool LightningLayer::updateDescriptorSets() {
    if (!segmentBuffer_.isValid() || !stateBuffer_.isValid()) {
        logSink_.Error("LightningLayer 更新 DescriptorSet 失败：SSBO 未就绪");
        return false;
    }

    VkDescriptorBufferInfo segmentInfo{};
    segmentInfo.buffer = segmentBuffer_.buffer();
    segmentInfo.offset = 0;
    segmentInfo.range = segmentBuffer_.size();

    VkDescriptorBufferInfo stateInfo{};
    stateInfo.buffer = stateBuffer_.buffer();
    stateInfo.offset = 0;
    stateInfo.range = stateBuffer_.size();

    for (uint32_t i = 0; i < maxFramesInFlight_; i++) {
        VkDescriptorBufferInfo configInfo{};
        configInfo.buffer = perFrameUbos_[i].configBuffer;
        configInfo.offset = 0;
        configInfo.range = sizeof(LightningConfigUbo);

        VkDescriptorBufferInfo colorInfo{};
        colorInfo.buffer = perFrameUbos_[i].colorBuffer;
        colorInfo.offset = 0;
        colorInfo.range = sizeof(LightningColorsUbo);

        VkDescriptorBufferInfo brightnessInfo{};
        brightnessInfo.buffer = perFrameUbos_[i].brightnessConfigBuffer;
        brightnessInfo.offset = 0;
        brightnessInfo.range = sizeof(BrightnessConfigUbo);

        VkWriteDescriptorSet writes[5]{};

        writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet = perFrameUbos_[i].descriptorSet;
        writes[0].dstBinding = 0;
        writes[0].descriptorCount = 1;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[0].pBufferInfo = &segmentInfo;

        writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet = perFrameUbos_[i].descriptorSet;
        writes[1].dstBinding = 1;
        writes[1].descriptorCount = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[1].pBufferInfo = &stateInfo;

        writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[2].dstSet = perFrameUbos_[i].descriptorSet;
        writes[2].dstBinding = 2;
        writes[2].descriptorCount = 1;
        writes[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[2].pBufferInfo = &configInfo;

        writes[3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[3].dstSet = perFrameUbos_[i].descriptorSet;
        writes[3].dstBinding = 3;
        writes[3].descriptorCount = 1;
        writes[3].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[3].pBufferInfo = &colorInfo;

        writes[4].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[4].dstSet = perFrameUbos_[i].descriptorSet;
        writes[4].dstBinding = 4;
        writes[4].descriptorCount = 1;
        writes[4].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[4].pBufferInfo = &brightnessInfo;

        vkUpdateDescriptorSets(device_, 5, writes, 0, nullptr);
    }
    return true;
}

bool LightningLayer::createComputePipelineLayout() {
    // 着色器使用 set = 1，所以需要两个 set layouts: [0]=empty, [1]=actual
    VkDescriptorSetLayout layouts[2] = {emptyDescriptorSetLayout_, descriptorSetLayout_};

    VkPushConstantRange range{};
    range.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    range.offset = 0;
    range.size = sizeof(ComputePushConstants);

    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 2;
    layoutInfo.pSetLayouts = layouts;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &range;

    VkResult result = vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &computePipelineLayout_);
    if (result != VK_SUCCESS) {
        logSink_.Error("LightningLayer 创建 ComputePipelineLayout 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool LightningLayer::createGraphicsPipelineLayout() {
    // 着色器使用 set = 1，所以需要两个 set layouts: [0]=empty, [1]=actual
    VkDescriptorSetLayout layouts[2] = {emptyDescriptorSetLayout_, descriptorSetLayout_};

    VkPushConstantRange range{};
    range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    range.offset = 0;
    range.size = sizeof(GraphicsPushConstants);

    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 2;
    layoutInfo.pSetLayouts = layouts;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &range;

    VkResult result = vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &graphicsPipelineLayout_);
    if (result != VK_SUCCESS) {
        logSink_.Error("LightningLayer 创建 GraphicsPipelineLayout 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool LightningLayer::createComputePipeline() {
    computePipeline_ = computePipelineManager_.createPipeline(
        computePipelineLayout_,
        computeShaderModule_
    );
    if (computePipeline_ == VK_NULL_HANDLE) {
        logSink_.Error("LightningLayer 创建 ComputePipeline 失败");
        return false;
    }
    return true;
}

bool LightningLayer::createGraphicsPipelines(
    VkRenderPass colorRenderPass,
    VkRenderPass brightnessRenderPass
) {
    if (colorRenderPass == VK_NULL_HANDLE || brightnessRenderPass == VK_NULL_HANDLE) {
        logSink_.Error("LightningLayer 创建 GraphicsPipeline 失败：renderPass 无效");
        return false;
    }

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f;
    rasterizer.cullMode = VK_CULL_MODE_NONE;
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo depthColor{};
    depthColor.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthColor.depthTestEnable = VK_TRUE;
    depthColor.depthWriteEnable = VK_TRUE;
    depthColor.depthCompareOp = VK_COMPARE_OP_LESS;

    VkPipelineDepthStencilStateCreateInfo depthBright{};
    depthBright.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthBright.depthTestEnable = VK_TRUE;
    depthBright.depthWriteEnable = VK_FALSE;
    depthBright.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

    VkPipelineColorBlendAttachmentState blendColor{};
    blendColor.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    blendColor.blendEnable = VK_TRUE;
    blendColor.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    blendColor.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blendColor.colorBlendOp = VK_BLEND_OP_ADD;
    blendColor.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blendColor.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blendColor.alphaBlendOp = VK_BLEND_OP_ADD;

    VkPipelineColorBlendAttachmentState blendAdditive{};
    blendAdditive.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                   VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    blendAdditive.blendEnable = VK_TRUE;
    blendAdditive.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    blendAdditive.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
    blendAdditive.colorBlendOp = VK_BLEND_OP_ADD;
    blendAdditive.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blendAdditive.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blendAdditive.alphaBlendOp = VK_BLEND_OP_ADD;

    VkPipelineColorBlendStateCreateInfo colorBlendColor{};
    colorBlendColor.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlendColor.attachmentCount = 1;
    colorBlendColor.pAttachments = &blendColor;

    VkPipelineColorBlendStateCreateInfo colorBlendAdd{};
    colorBlendAdd.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlendAdd.attachmentCount = 1;
    colorBlendAdd.pAttachments = &blendAdditive;

    VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = 2;
    dynamicState.pDynamicStates = dynamicStates;

    auto createPipeline = [&](VkRenderPass renderPass,
                              VkShaderModule vertModule,
                              VkShaderModule fragModule,
                              VkPipelineDepthStencilStateCreateInfo* depthState,
                              VkPipelineColorBlendStateCreateInfo* blendState,
                              VkPipeline* outPipeline,
                              const char* label) -> bool {
        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vertModule;
        stages[0].pName = "main";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fragModule;
        stages[1].pName = "main";

        VkGraphicsPipelineCreateInfo pipelineInfo{};
        pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        pipelineInfo.stageCount = 2;
        pipelineInfo.pStages = stages;
        pipelineInfo.pVertexInputState = &vertexInput;
        pipelineInfo.pInputAssemblyState = &inputAssembly;
        pipelineInfo.pViewportState = &viewportState;
        pipelineInfo.pRasterizationState = &rasterizer;
        pipelineInfo.pMultisampleState = &multisampling;
        pipelineInfo.pDepthStencilState = depthState;
        pipelineInfo.pColorBlendState = blendState;
        pipelineInfo.pDynamicState = &dynamicState;
        pipelineInfo.layout = graphicsPipelineLayout_;
        pipelineInfo.renderPass = renderPass;
        pipelineInfo.subpass = 0;

        VkResult result = vkCreateGraphicsPipelines(
            device_, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, outPipeline
        );
        if (result != VK_SUCCESS) {
            logSink_.Error(std::string("LightningLayer vkCreateGraphicsPipelines 失败(") +
                           label + "): " + VkResultToString(result));
            return false;
        }
        return true;
    };

    return createPipeline(colorRenderPass, colorVertShaderModule_, colorFragShaderModule_,
                          &depthColor, &colorBlendColor, &colorPipeline_, "color") &&
           createPipeline(brightnessRenderPass, brightVertShaderModule_, brightFragShaderModule_,
                          &depthBright, &colorBlendAdd, &brightnessPipeline_, "brightness");
}

uint32_t LightningLayer::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) {
    VkPhysicalDeviceMemoryProperties memProps{};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &memProps);

    for (uint32_t i = 0; i < memProps.memoryTypeCount; i++) {
        if ((typeFilter & (1u << i)) &&
            (memProps.memoryTypes[i].propertyFlags & properties) == properties) {
            return i;
        }
    }
    return UINT32_MAX;
}

void LightningLayer::updateConfigBuffer() {
    if (perFrameUbos_.empty()) {
        return;
    }

    LightningConfigUbo ubo{};
    ubo.frequency = config_.frequency;
    ubo.trunkWidth = config_.trunkWidth;
    ubo.branchWidth = config_.trunkWidth * config_.branchWidthScale;
    ubo.trunkLength = config_.trunkLengthScale;
    ubo.branchProb = config_.branchProbability;
    ubo.turbulence = config_.turbulenceStrength;
    ubo.compensationX = compensationX_;
    ubo.compensationY = compensationY_;
    ubo.branchLengthMin = config_.branchLengthMin;
    ubo.branchLengthMax = config_.branchLengthMax;
    ubo.intensity = maxConcurrentLightning_;
    ubo.branchCountMin = config_.branchCountMin;
    ubo.branchCountMax = config_.branchCountMax;
    ubo.minBranchSegments = config_.minBranchSegments;
    ubo.maxBranchDepth = config_.maxBranchDepth;

    for (auto& slot : perFrameUbos_) {
        if (slot.configMapped) {
            std::memcpy(slot.configMapped, &ubo, sizeof(ubo));
        }
    }
}

void LightningLayer::updateColorBuffer() {
    if (perFrameUbos_.empty()) {
        return;
    }

    LightningColorsUbo colors{};
    std::memcpy(colors.coreColor, coreColor_.data(), sizeof(colors.coreColor));
    std::memcpy(colors.innerColor, innerColor_.data(), sizeof(colors.innerColor));
    std::memcpy(colors.outerColor, outerColor_.data(), sizeof(colors.outerColor));
    std::memcpy(colors.scatterColor, scatterColor_.data(), sizeof(colors.scatterColor));

    BrightnessConfigUbo brightness{};
    brightness.glowIntensity = config_.glowIntensity;
    brightness.glowColor[0] = config_.glowColor[0];
    brightness.glowColor[1] = config_.glowColor[1];
    brightness.glowColor[2] = config_.glowColor[2];

    for (auto& slot : perFrameUbos_) {
        if (slot.colorMapped) {
            std::memcpy(slot.colorMapped, &colors, sizeof(colors));
        }
        if (slot.brightnessConfigMapped) {
            std::memcpy(slot.brightnessConfigMapped, &brightness, sizeof(brightness));
        }
    }
}

void LightningLayer::calculateColorGradient() {
    auto clamp01 = [](float v) { return std::clamp(v, 0.0f, 1.0f); };

    coreColor_ = {1.0f, 0.99f, 1.0f, 0.0f};

    innerColor_ = {
        clamp01(0.7f + config_.lightningColor[0] * 0.3f),
        clamp01(0.69f + config_.lightningColor[1] * 0.3f),
        clamp01(0.7f + config_.lightningColor[2] * 0.3f),
        0.0f
    };

    outerColor_ = {
        clamp01(config_.lightningColor[0]),
        clamp01(config_.lightningColor[1]),
        clamp01(config_.lightningColor[2] * 1.2f),
        0.0f
    };

    scatterColor_ = {
        clamp01(config_.glowColor[0] * 0.6f),
        clamp01(config_.glowColor[1] * 0.5f),
        clamp01(config_.glowColor[2] * 0.7f),
        0.0f
    };
}

void LightningLayer::updatePushConstants(VkCommandBuffer cmd, bool isCompute) {
    if (!isCompute || cmd == VK_NULL_HANDLE || computePipelineLayout_ == VK_NULL_HANDLE) {
        return;
    }

    ComputePushConstants push{};
    push.time = accumulatedTime_;
    push.deltaTime = deltaTime_;

    vkCmdPushConstants(
        cmd,
        computePipelineLayout_,
        VK_SHADER_STAGE_COMPUTE_BIT,
        0,
        sizeof(push),
        &push
    );
}

void LightningLayer::insertComputeToGraphicsBarrier(VkCommandBuffer cmd) {
    if (cmd == VK_NULL_HANDLE) {
        return;
    }

    VkBufferMemoryBarrier barriers[2]{};
    uint32_t count = 0;

    if (segmentBuffer_.isValid()) {
        barriers[count].sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        barriers[count].srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        barriers[count].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        barriers[count].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barriers[count].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barriers[count].buffer = segmentBuffer_.buffer();
        barriers[count].offset = 0;
        barriers[count].size = VK_WHOLE_SIZE;
        count++;
    }

    if (stateBuffer_.isValid()) {
        barriers[count].sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        barriers[count].srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        barriers[count].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        barriers[count].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barriers[count].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barriers[count].buffer = stateBuffer_.buffer();
        barriers[count].offset = 0;
        barriers[count].size = VK_WHOLE_SIZE;
        count++;
    }

    if (count == 0) {
        return;
    }

    vkCmdPipelineBarrier(
        cmd,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0,
        0, nullptr,
        count, barriers,
        0, nullptr
    );
}

}  // namespace render_core
