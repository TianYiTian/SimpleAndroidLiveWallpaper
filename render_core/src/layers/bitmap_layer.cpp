#include "render_core/layers/bitmap_layer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>

#include "render_core/layer_shaders.h"
#include "render_core/vk_utils.h"

namespace render_core {

namespace {

struct alignas(16) BitmapUbo {
    float model[16];
    float projection[16];
    float compensation[2];
    float pad0[2];
    float frameColor[4];
    float frameParams[4];
    float edgeParams[4];
};

struct Vertex {
    float pos[2];
    float uv[2];
};

constexpr uint32_t kQuadVertexCount = 6;

void LoadIdentity(float* matrix) {
    std::fill(matrix, matrix + 16, 0.0f);
    matrix[0] = 1.0f;
    matrix[5] = 1.0f;
    matrix[10] = 1.0f;
    matrix[15] = 1.0f;
}

void MultiplyMatrix(float* out, const float* a, const float* b) {
    float result[16];
    for (int row = 0; row < 4; row++) {
        for (int col = 0; col < 4; col++) {
            result[col * 4 + row] =
                a[0 * 4 + row] * b[col * 4 + 0] +
                a[1 * 4 + row] * b[col * 4 + 1] +
                a[2 * 4 + row] * b[col * 4 + 2] +
                a[3 * 4 + row] * b[col * 4 + 3];
        }
    }
    std::memcpy(out, result, sizeof(result));
}

void BuildTranslationMatrix(float* out, float x, float y, float z) {
    LoadIdentity(out);
    out[12] = x;
    out[13] = y;
    out[14] = z;
}

void BuildRotationMatrix(float* out, float angleDeg, float x, float y, float z) {
    LoadIdentity(out);
    float length = std::sqrt(x * x + y * y + z * z);
    if (length < 1e-6f) {
        return;
    }
    x /= length;
    y /= length;
    z /= length;
    float radians = angleDeg * 3.1415926535f / 180.0f;
    float c = std::cos(radians);
    float s = std::sin(radians);
    float oneMinusC = 1.0f - c;

    out[0] = x * x * oneMinusC + c;
    out[4] = x * y * oneMinusC - z * s;
    out[8] = x * z * oneMinusC + y * s;

    out[1] = y * x * oneMinusC + z * s;
    out[5] = y * y * oneMinusC + c;
    out[9] = y * z * oneMinusC - x * s;

    out[2] = z * x * oneMinusC - y * s;
    out[6] = z * y * oneMinusC + x * s;
    out[10] = z * z * oneMinusC + c;
}

}  // namespace

BitmapLayer::BitmapLayer(const BitmapLayerConfig& config, BitmapTextureData textureData)
    : BaseLayer(config.baseZ, config.parallaxFactor, config.rotationFactor)
    , config_(config)
    , textureData_(std::move(textureData)) {
}

bool BitmapLayer::initialize(const RenderContext& context) {
    device_ = context.device;
    physicalDevice_ = context.physicalDevice;
    logSink_ = context.logSink;

    if (device_ == VK_NULL_HANDLE || physicalDevice_ == VK_NULL_HANDLE) {
        logSink_.Error("BitmapLayer 初始化失败：device/physicalDevice 无效");
        return false;
    }

    if (textureData_.width <= 0 || textureData_.height <= 0 ||
        textureData_.rgba.empty()) {
        logSink_.Error("BitmapLayer 初始化失败：纹理数据无效");
        return false;
    }

    size_t expectedSize = static_cast<size_t>(textureData_.width) *
        static_cast<size_t>(textureData_.height) * 4;
    if (textureData_.rgba.size() < expectedSize) {
        logSink_.Error("BitmapLayer 初始化失败：RGBA 数据长度不足");
        return false;
    }

    if (config_.left >= config_.right || config_.bottom >= config_.top) {
        logSink_.Error("BitmapLayer 初始化失败：图层范围无效");
        return false;
    }

    maxFramesInFlight_ = std::max<uint32_t>(1, config_.maxFramesInFlight);

    if (!ensureUploadContext()) {
        return false;
    }
    if (!createTexture()) {
        cleanup();
        return false;
    }
    if (!createVertexBuffers()) {
        cleanup();
        return false;
    }
    if (!createUniformBuffer()) {
        cleanup();
        return false;
    }
    if (!createDescriptorSetLayout()) {
        cleanup();
        return false;
    }
    if (!createDescriptorPool()) {
        cleanup();
        return false;
    }
    if (!allocateDescriptorSet()) {
        cleanup();
        return false;
    }
    if (!updateDescriptorSet()) {
        cleanup();
        return false;
    }

    logSink_.Info("BitmapLayer 初始化完成");
    return true;
}

bool BitmapLayer::createPipelines(
    const RenderContext&,
    VkRenderPass colorRenderPass,
    VkRenderPass brightnessRenderPass,
    VkRenderPass
) {
    if (device_ == VK_NULL_HANDLE || descriptorSetLayout_ == VK_NULL_HANDLE) {
        logSink_.Error("BitmapLayer 创建管线失败：未初始化基础资源");
        return false;
    }

    if (!createPipelineLayout()) {
        return false;
    }
    if (!createPipelinesInternal(colorRenderPass, brightnessRenderPass)) {
        return false;
    }

    logSink_.Info("BitmapLayer 管线创建完成");
    return true;
}

bool BitmapLayer::recordColorPass(
    VkCommandBuffer commandBuffer,
    const FrameContext& frame,
    const LayerRenderParams& params
) {
    if (commandBuffer == VK_NULL_HANDLE) {
        logSink_.Error("BitmapLayer recordColorPass 失败：commandBuffer 无效");
        return false;
    }
    if (colorPipeline_ == VK_NULL_HANDLE || pipelineLayout_ == VK_NULL_HANDLE) {
        logSink_.Error("BitmapLayer recordColorPass 失败：管线未创建");
        return false;
    }
    if (contentVertexBuffer_ == VK_NULL_HANDLE) {
        logSink_.Error("BitmapLayer recordColorPass 失败：顶点缓冲未创建");
        return false;
    }
    if (frame.imageIndex >= perFrameUbos_.size()) {
        logSink_.Error("BitmapLayer recordColorPass 失败：imageIndex(" +
                       std::to_string(frame.imageIndex) + ") >= perFrameUbos_.size(" +
                       std::to_string(perFrameUbos_.size()) + ")");
        return false;
    }
    if (frame.swapchainExtent.width == 0 || frame.swapchainExtent.height == 0) {
        logSink_.Error("BitmapLayer recordColorPass 失败：extent 为 0");
        return false;
    }

    PerFrameUbo& slot = perFrameUbos_[frame.imageIndex];
    if (slot.descriptorSet == VK_NULL_HANDLE) {
        logSink_.Error("BitmapLayer recordColorPass 失败：当前帧 descriptorSet 未分配 (imageIndex=" +
                       std::to_string(frame.imageIndex) + ")");
        return false;
    }

    if (!updateUbo(params, config_.frameWidth, frame.imageIndex)) {
        return false;
    }
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, colorPipeline_);
    vkCmdBindDescriptorSets(
        commandBuffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        pipelineLayout_,
        0,
        1,
        &slot.descriptorSet,
        0,
        nullptr
    );

    VkDeviceSize offsets[] = {0};
    vkCmdBindVertexBuffers(commandBuffer, 0, 1, &contentVertexBuffer_, offsets);
    setViewportAndScissor(commandBuffer, frame.swapchainExtent);
    vkCmdDraw(commandBuffer, contentVertexCount_, 1, 0, 0);
    return true;
}

bool BitmapLayer::recordBrightnessPass(
    VkCommandBuffer commandBuffer,
    const FrameContext& frame,
    const LayerRenderParams& params
) {
    if (!needsBrightnessPass()) {
        return true;
    }
    if (commandBuffer == VK_NULL_HANDLE) {
        logSink_.Error("BitmapLayer recordBrightnessPass 失败：commandBuffer 无效");
        return false;
    }
    if (pipelineLayout_ == VK_NULL_HANDLE) {
        logSink_.Error("BitmapLayer recordBrightnessPass 失败：pipelineLayout 无效");
        return false;
    }
    if (contentVertexBuffer_ == VK_NULL_HANDLE) {
        logSink_.Error("BitmapLayer recordBrightnessPass 失败：顶点缓冲未创建");
        return false;
    }
    if (frame.imageIndex >= perFrameUbos_.size()) {
        logSink_.Error("BitmapLayer recordBrightnessPass 失败：imageIndex(" +
                       std::to_string(frame.imageIndex) + ") >= perFrameUbos_.size(" +
                       std::to_string(perFrameUbos_.size()) + ")");
        return false;
    }
    if (frame.swapchainExtent.width == 0 || frame.swapchainExtent.height == 0) {
        logSink_.Error("BitmapLayer recordBrightnessPass 失败：extent 为 0");
        return false;
    }

    PerFrameUbo& slot = perFrameUbos_[frame.imageIndex];
    if (slot.descriptorSet == VK_NULL_HANDLE) {
        logSink_.Error("BitmapLayer recordBrightnessPass 失败：当前帧 descriptorSet 未分配 (imageIndex=" +
                       std::to_string(frame.imageIndex) + ")");
        return false;
    }
    if (config_.enableEdgeGlow) {
        if (edgePipeline_ == VK_NULL_HANDLE) {
            logSink_.Error("BitmapLayer recordBrightnessPass 失败：edgePipeline 无效");
            return false;
        }
        if (!updateUbo(params, config_.frameWidth, frame.imageIndex)) {
            return false;
        }

        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, edgePipeline_);
        vkCmdBindDescriptorSets(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            pipelineLayout_,
            0,
            1,
            &slot.descriptorSet,
            0,
            nullptr
        );
        VkDeviceSize offsets[] = {0};
        vkCmdBindVertexBuffers(commandBuffer, 0, 1, &contentVertexBuffer_, offsets);
        setViewportAndScissor(commandBuffer, frame.swapchainExtent);
        vkCmdDraw(commandBuffer, contentVertexCount_, 1, 0, 0);
    }

    if (config_.highlightFrame) {
        if (framePipeline_ == VK_NULL_HANDLE) {
            logSink_.Error("BitmapLayer recordBrightnessPass 失败：framePipeline 无效");
            return false;
        }
        float frameWidth = config_.frameOutside ? texFrameWidth_ : config_.frameWidth;
        if (!updateUbo(params, frameWidth, frame.imageIndex)) {
            return false;
        }

        VkBuffer vertexBuffer = config_.frameOutside ? extendedVertexBuffer_ : contentVertexBuffer_;
        if (vertexBuffer == VK_NULL_HANDLE) {
            logSink_.Error("BitmapLayer recordBrightnessPass 失败：边框顶点缓冲无效");
            return false;
        }

        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, framePipeline_);
        vkCmdBindDescriptorSets(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            pipelineLayout_,
            0,
            1,
            &slot.descriptorSet,
            0,
            nullptr
        );
        VkDeviceSize offsets[] = {0};
        vkCmdBindVertexBuffers(commandBuffer, 0, 1, &vertexBuffer, offsets);
        setViewportAndScissor(commandBuffer, frame.swapchainExtent);
        vkCmdDraw(commandBuffer, config_.frameOutside ? extendedVertexCount_ : contentVertexCount_, 1, 0, 0);
    }

    return true;
}

void BitmapLayer::update(float) {
    // BitmapLayer 目前无 CPU 动画更新逻辑
}

void BitmapLayer::cleanup() {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }

    for (auto& slot : perFrameUbos_) {
        if (slot.mapped != nullptr) {
            vkUnmapMemory(device_, slot.memory);
            slot.mapped = nullptr;
        }
    }

    if (colorPipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, colorPipeline_, nullptr);
        colorPipeline_ = VK_NULL_HANDLE;
    }
    if (edgePipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, edgePipeline_, nullptr);
        edgePipeline_ = VK_NULL_HANDLE;
    }
    if (framePipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, framePipeline_, nullptr);
        framePipeline_ = VK_NULL_HANDLE;
    }
    if (pipelineLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device_, pipelineLayout_, nullptr);
        pipelineLayout_ = VK_NULL_HANDLE;
    }
    if (descriptorPool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
        descriptorPool_ = VK_NULL_HANDLE;
    }
    if (descriptorSetLayout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, descriptorSetLayout_, nullptr);
        descriptorSetLayout_ = VK_NULL_HANDLE;
    }
    for (auto& slot : perFrameUbos_) {
        if (slot.buffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(device_, slot.buffer, nullptr);
            slot.buffer = VK_NULL_HANDLE;
        }
        if (slot.memory != VK_NULL_HANDLE) {
            vkFreeMemory(device_, slot.memory, nullptr);
            slot.memory = VK_NULL_HANDLE;
        }
    }
    perFrameUbos_.clear();
    if (contentVertexBuffer_ != VK_NULL_HANDLE) {
        vkDestroyBuffer(device_, contentVertexBuffer_, nullptr);
        contentVertexBuffer_ = VK_NULL_HANDLE;
    }
    if (contentVertexMemory_ != VK_NULL_HANDLE) {
        vkFreeMemory(device_, contentVertexMemory_, nullptr);
        contentVertexMemory_ = VK_NULL_HANDLE;
    }
    if (extendedVertexBuffer_ != VK_NULL_HANDLE) {
        vkDestroyBuffer(device_, extendedVertexBuffer_, nullptr);
        extendedVertexBuffer_ = VK_NULL_HANDLE;
    }
    if (extendedVertexMemory_ != VK_NULL_HANDLE) {
        vkFreeMemory(device_, extendedVertexMemory_, nullptr);
        extendedVertexMemory_ = VK_NULL_HANDLE;
    }
    if (textureSampler_ != VK_NULL_HANDLE) {
        vkDestroySampler(device_, textureSampler_, nullptr);
        textureSampler_ = VK_NULL_HANDLE;
    }
    if (textureView_ != VK_NULL_HANDLE) {
        vkDestroyImageView(device_, textureView_, nullptr);
        textureView_ = VK_NULL_HANDLE;
    }
    if (textureImage_ != VK_NULL_HANDLE) {
        vkDestroyImage(device_, textureImage_, nullptr);
        textureImage_ = VK_NULL_HANDLE;
    }
    if (textureMemory_ != VK_NULL_HANDLE) {
        vkFreeMemory(device_, textureMemory_, nullptr);
        textureMemory_ = VK_NULL_HANDLE;
    }
    if (uploadCommandPool_ != VK_NULL_HANDLE) {
        vkDestroyCommandPool(device_, uploadCommandPool_, nullptr);
        uploadCommandPool_ = VK_NULL_HANDLE;
    }
}

bool BitmapLayer::needsBrightnessPass() const {
    return config_.enableEdgeGlow || config_.highlightFrame;
}

bool BitmapLayer::createTexture() {
    VkDeviceSize imageSize = static_cast<VkDeviceSize>(textureData_.width) *
        static_cast<VkDeviceSize>(textureData_.height) * 4;

    VkBuffer stagingBuffer = VK_NULL_HANDLE;
    VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
    if (!createBuffer(
        imageSize,
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
        &stagingBuffer,
        &stagingMemory)) {
        logSink_.Error("BitmapLayer 创建纹理失败：staging buffer 创建失败");
        return false;
    }

    void* data = nullptr;
    VkResult result = vkMapMemory(device_, stagingMemory, 0, imageSize, 0, &data);
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer 创建纹理失败：vkMapMemory 失败：" + VkResultToString(result));
        vkDestroyBuffer(device_, stagingBuffer, nullptr);
        vkFreeMemory(device_, stagingMemory, nullptr);
        return false;
    }
    std::memcpy(data, textureData_.rgba.data(), static_cast<size_t>(imageSize));
    vkUnmapMemory(device_, stagingMemory);

    if (!createImage(
        static_cast<uint32_t>(textureData_.width),
        static_cast<uint32_t>(textureData_.height),
        VK_FORMAT_R8G8B8A8_UNORM,
        VK_IMAGE_TILING_OPTIMAL,
        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        &textureImage_,
        &textureMemory_)) {
        logSink_.Error("BitmapLayer 创建纹理失败：图像创建失败");
        vkDestroyBuffer(device_, stagingBuffer, nullptr);
        vkFreeMemory(device_, stagingMemory, nullptr);
        return false;
    }

    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    if (!beginSingleTimeCommands(&commandBuffer)) {
        vkDestroyBuffer(device_, stagingBuffer, nullptr);
        vkFreeMemory(device_, stagingMemory, nullptr);
        return false;
    }

    if (!transitionImageLayout(
        commandBuffer,
        textureImage_,
        VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)) {
        endSingleTimeCommands(commandBuffer);
        vkDestroyBuffer(device_, stagingBuffer, nullptr);
        vkFreeMemory(device_, stagingMemory, nullptr);
        return false;
    }

    if (!copyBufferToImage(
        commandBuffer,
        stagingBuffer,
        textureImage_,
        static_cast<uint32_t>(textureData_.width),
        static_cast<uint32_t>(textureData_.height))) {
        endSingleTimeCommands(commandBuffer);
        vkDestroyBuffer(device_, stagingBuffer, nullptr);
        vkFreeMemory(device_, stagingMemory, nullptr);
        return false;
    }

    if (!transitionImageLayout(
        commandBuffer,
        textureImage_,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)) {
        endSingleTimeCommands(commandBuffer);
        vkDestroyBuffer(device_, stagingBuffer, nullptr);
        vkFreeMemory(device_, stagingMemory, nullptr);
        return false;
    }

    if (!endSingleTimeCommands(commandBuffer)) {
        vkDestroyBuffer(device_, stagingBuffer, nullptr);
        vkFreeMemory(device_, stagingMemory, nullptr);
        return false;
    }

    vkDestroyBuffer(device_, stagingBuffer, nullptr);
    vkFreeMemory(device_, stagingMemory, nullptr);

    if (!createImageView(textureImage_, VK_FORMAT_R8G8B8A8_UNORM, &textureView_)) {
        logSink_.Error("BitmapLayer 创建纹理失败：image view 创建失败");
        return false;
    }
    if (!createSampler()) {
        logSink_.Error("BitmapLayer 创建纹理失败：sampler 创建失败");
        return false;
    }
    return true;
}

bool BitmapLayer::createVertexBuffers() {
    std::array<Vertex, kQuadVertexCount> content{};
    content[0] = {{config_.left, config_.top}, {0.0f, 0.0f}};
    content[1] = {{config_.left, config_.bottom}, {0.0f, 1.0f}};
    content[2] = {{config_.right, config_.bottom}, {1.0f, 1.0f}};
    content[3] = {{config_.left, config_.top}, {0.0f, 0.0f}};
    content[4] = {{config_.right, config_.bottom}, {1.0f, 1.0f}};
    content[5] = {{config_.right, config_.top}, {1.0f, 0.0f}};

    // 全局视口翻转后，补偿纹理 V 坐标，避免贴图倒置。
    for (auto& vertex : content) {
        vertex.uv[1] = 1.0f - vertex.uv[1];
    }

    VkDeviceSize contentSize = sizeof(content);
    if (!createBuffer(
        contentSize,
        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
        &contentVertexBuffer_,
        &contentVertexMemory_)) {
        logSink_.Error("BitmapLayer 创建顶点缓冲失败：内容缓冲创建失败");
        return false;
    }

    void* data = nullptr;
    VkResult result = vkMapMemory(device_, contentVertexMemory_, 0, contentSize, 0, &data);
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer 创建顶点缓冲失败：vkMapMemory 失败");
        return false;
    }
    std::memcpy(data, content.data(), static_cast<size_t>(contentSize));
    vkUnmapMemory(device_, contentVertexMemory_);
    contentVertexCount_ = kQuadVertexCount;

    float width = config_.right - config_.left;
    float height = config_.top - config_.bottom;
    if (width <= 0.0f || height <= 0.0f) {
        logSink_.Error("BitmapLayer 创建顶点缓冲失败：图层尺寸无效");
        return false;
    }
    float expand = config_.frameWidth;
    float texExpandX = expand / width;
    float texExpandY = expand / height;
    texFrameWidth_ = texExpandX;

    std::array<Vertex, kQuadVertexCount> extended{};
    extended[0] = {{config_.left - expand, config_.top + expand}, {-texExpandX, -texExpandY}};
    extended[1] = {{config_.left - expand, config_.bottom - expand}, {-texExpandX, 1.0f + texExpandY}};
    extended[2] = {{config_.right + expand, config_.bottom - expand}, {1.0f + texExpandX, 1.0f + texExpandY}};
    extended[3] = {{config_.left - expand, config_.top + expand}, {-texExpandX, -texExpandY}};
    extended[4] = {{config_.right + expand, config_.bottom - expand}, {1.0f + texExpandX, 1.0f + texExpandY}};
    extended[5] = {{config_.right + expand, config_.top + expand}, {1.0f + texExpandX, -texExpandY}};

    for (auto& vertex : extended) {
        vertex.uv[1] = 1.0f - vertex.uv[1];
    }

    VkDeviceSize extendedSize = sizeof(extended);
    if (!createBuffer(
        extendedSize,
        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
        &extendedVertexBuffer_,
        &extendedVertexMemory_)) {
        logSink_.Error("BitmapLayer 创建顶点缓冲失败：扩展缓冲创建失败");
        return false;
    }

    result = vkMapMemory(device_, extendedVertexMemory_, 0, extendedSize, 0, &data);
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer 创建顶点缓冲失败：vkMapMemory(扩展) 失败");
        return false;
    }
    std::memcpy(data, extended.data(), static_cast<size_t>(extendedSize));
    vkUnmapMemory(device_, extendedVertexMemory_);
    extendedVertexCount_ = kQuadVertexCount;
    return true;
}

bool BitmapLayer::createUniformBuffer() {
    perFrameUbos_.assign(maxFramesInFlight_, {});
    for (uint32_t i = 0; i < maxFramesInFlight_; i++) {
        if (!createBuffer(
            sizeof(BitmapUbo),
            VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            &perFrameUbos_[i].buffer,
            &perFrameUbos_[i].memory)) {
            logSink_.Error("BitmapLayer 创建 UBO 失败");
            return false;
        }

        VkResult result = vkMapMemory(
            device_,
            perFrameUbos_[i].memory,
            0,
            sizeof(BitmapUbo),
            0,
            &perFrameUbos_[i].mapped
        );
        if (result != VK_SUCCESS) {
            logSink_.Error("BitmapLayer UBO 映射失败：" + VkResultToString(result));
            return false;
        }
    }
    return true;
}

bool BitmapLayer::createDescriptorSetLayout() {
    VkDescriptorSetLayoutBinding uboBinding{};
    uboBinding.binding = 0;
    uboBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    uboBinding.descriptorCount = 1;
    uboBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutBinding samplerBinding{};
    samplerBinding.binding = 1;
    samplerBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    samplerBinding.descriptorCount = 1;
    samplerBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutBinding bindings[] = {uboBinding, samplerBinding};

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 2;
    layoutInfo.pBindings = bindings;

    VkResult result = vkCreateDescriptorSetLayout(device_, &layoutInfo, nullptr, &descriptorSetLayout_);
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer 创建 DescriptorSetLayout 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool BitmapLayer::createDescriptorPool() {
    VkDescriptorPoolSize poolSizes[2]{};
    poolSizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    poolSizes[0].descriptorCount = maxFramesInFlight_;
    poolSizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSizes[1].descriptorCount = maxFramesInFlight_;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.poolSizeCount = 2;
    poolInfo.pPoolSizes = poolSizes;
    poolInfo.maxSets = maxFramesInFlight_;

    VkResult result = vkCreateDescriptorPool(device_, &poolInfo, nullptr, &descriptorPool_);
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer 创建 DescriptorPool 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool BitmapLayer::allocateDescriptorSet() {
    std::vector<VkDescriptorSetLayout> layouts(maxFramesInFlight_, descriptorSetLayout_);
    std::vector<VkDescriptorSet> sets(maxFramesInFlight_, VK_NULL_HANDLE);

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = descriptorPool_;
    allocInfo.descriptorSetCount = maxFramesInFlight_;
    allocInfo.pSetLayouts = layouts.data();

    VkResult result = vkAllocateDescriptorSets(device_, &allocInfo, sets.data());
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer 分配 DescriptorSet 失败：" + VkResultToString(result));
        return false;
    }
    for (uint32_t i = 0; i < maxFramesInFlight_; i++) {
        perFrameUbos_[i].descriptorSet = sets[i];
    }
    return true;
}

bool BitmapLayer::updateDescriptorSet() {
    VkDescriptorImageInfo imageInfo{};
    imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    imageInfo.imageView = textureView_;
    imageInfo.sampler = textureSampler_;
    for (uint32_t i = 0; i < maxFramesInFlight_; i++) {
        VkDescriptorBufferInfo bufferInfo{};
        bufferInfo.buffer = perFrameUbos_[i].buffer;
        bufferInfo.offset = 0;
        bufferInfo.range = sizeof(BitmapUbo);

        VkWriteDescriptorSet writes[2]{};
        writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet = perFrameUbos_[i].descriptorSet;
        writes[0].dstBinding = 0;
        writes[0].descriptorCount = 1;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[0].pBufferInfo = &bufferInfo;

        writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet = perFrameUbos_[i].descriptorSet;
        writes[1].dstBinding = 1;
        writes[1].descriptorCount = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[1].pImageInfo = &imageInfo;

        vkUpdateDescriptorSets(device_, 2, writes, 0, nullptr);
    }
    return true;
}

bool BitmapLayer::createPipelineLayout() {
    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &descriptorSetLayout_;

    VkResult result = vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &pipelineLayout_);
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer 创建 PipelineLayout 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool BitmapLayer::createPipelinesInternal(VkRenderPass colorRenderPass, VkRenderPass brightnessRenderPass) {
    if (colorRenderPass == VK_NULL_HANDLE || brightnessRenderPass == VK_NULL_HANDLE) {
        logSink_.Error("BitmapLayer 创建管线失败：renderPass 无效");
        return false;
    }

    VkShaderModule vertModule = VK_NULL_HANDLE;
    VkShaderModule colorFragModule = VK_NULL_HANDLE;
    VkShaderModule edgeFragModule = VK_NULL_HANDLE;
    VkShaderModule frameFragModule = VK_NULL_HANDLE;

    if (!createShaderModule(kBitmapVertSpv, kBitmapVertSpvSize, &vertModule)) {
        return false;
    }
    if (!createShaderModule(kBitmapFragSpv, kBitmapFragSpvSize, &colorFragModule)) {
        vkDestroyShaderModule(device_, vertModule, nullptr);
        return false;
    }

    const uint32_t* edgeFragCode = (config_.edgeMode == EdgeMode::kDetailed)
        ? kBitmapEdgeDetailedFragSpv
        : kBitmapEdgeSimpleFragSpv;
    const size_t edgeFragSize = (config_.edgeMode == EdgeMode::kDetailed)
        ? kBitmapEdgeDetailedFragSpvSize
        : kBitmapEdgeSimpleFragSpvSize;

    if (!createShaderModule(edgeFragCode, edgeFragSize, &edgeFragModule)) {
        vkDestroyShaderModule(device_, vertModule, nullptr);
        vkDestroyShaderModule(device_, colorFragModule, nullptr);
        return false;
    }
    if (!createShaderModule(kBitmapFrameFragSpv, kBitmapFrameFragSpvSize, &frameFragModule)) {
        vkDestroyShaderModule(device_, vertModule, nullptr);
        vkDestroyShaderModule(device_, colorFragModule, nullptr);
        vkDestroyShaderModule(device_, edgeFragModule, nullptr);
        return false;
    }

    VkVertexInputBindingDescription binding{};
    binding.binding = 0;
    binding.stride = sizeof(Vertex);
    binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    VkVertexInputAttributeDescription attributes[2]{};
    attributes[0].binding = 0;
    attributes[0].location = 0;
    attributes[0].format = VK_FORMAT_R32G32_SFLOAT;
    attributes[0].offset = offsetof(Vertex, pos);

    attributes[1].binding = 0;
    attributes[1].location = 1;
    attributes[1].format = VK_FORMAT_R32G32_SFLOAT;
    attributes[1].offset = offsetof(Vertex, uv);

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = 1;
    vertexInput.pVertexBindingDescriptions = &binding;
    vertexInput.vertexAttributeDescriptionCount = 2;
    vertexInput.pVertexAttributeDescriptions = attributes;

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.depthClampEnable = VK_FALSE;
    rasterizer.rasterizerDiscardEnable = VK_FALSE;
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
    blendColor.colorWriteMask = VK_COLOR_COMPONENT_R_BIT |
        VK_COLOR_COMPONENT_G_BIT |
        VK_COLOR_COMPONENT_B_BIT |
        VK_COLOR_COMPONENT_A_BIT;
    blendColor.blendEnable = VK_TRUE;
    blendColor.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    blendColor.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blendColor.colorBlendOp = VK_BLEND_OP_ADD;
    blendColor.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blendColor.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blendColor.alphaBlendOp = VK_BLEND_OP_ADD;

    VkPipelineColorBlendAttachmentState blendAdditive{};
    blendAdditive.colorWriteMask = VK_COLOR_COMPONENT_R_BIT |
        VK_COLOR_COMPONENT_G_BIT |
        VK_COLOR_COMPONENT_B_BIT |
        VK_COLOR_COMPONENT_A_BIT;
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

    VkDynamicState dynamicStates[] = {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR
    };
    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = 2;
    dynamicState.pDynamicStates = dynamicStates;

    auto createPipeline = [&](VkRenderPass renderPass,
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
        pipelineInfo.layout = pipelineLayout_;
        pipelineInfo.renderPass = renderPass;
        pipelineInfo.subpass = 0;

        VkResult result = vkCreateGraphicsPipelines(
            device_,
            VK_NULL_HANDLE,
            1,
            &pipelineInfo,
            nullptr,
            outPipeline
        );
        if (result != VK_SUCCESS) {
            logSink_.Error(std::string("BitmapLayer vkCreateGraphicsPipelines 失败(") +
                           label + "): " + VkResultToString(result));
            return false;
        }
        return true;
    };

    bool ok = createPipeline(colorRenderPass, colorFragModule, &depthColor, &colorBlendColor,
                             &colorPipeline_, "color") &&
        createPipeline(brightnessRenderPass, edgeFragModule, &depthBright, &colorBlendAdd,
                       &edgePipeline_, "edge") &&
        createPipeline(brightnessRenderPass, frameFragModule, &depthBright, &colorBlendAdd,
                       &framePipeline_, "frame");

    vkDestroyShaderModule(device_, vertModule, nullptr);
    vkDestroyShaderModule(device_, colorFragModule, nullptr);
    vkDestroyShaderModule(device_, edgeFragModule, nullptr);
    vkDestroyShaderModule(device_, frameFragModule, nullptr);
    return ok;
}

bool BitmapLayer::createShaderModule(const uint32_t* code, size_t size, VkShaderModule* outModule) {
    if (code == nullptr || size == 0 || outModule == nullptr) {
        return false;
    }
    VkShaderModuleCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    createInfo.codeSize = size;
    createInfo.pCode = code;
    VkResult result = vkCreateShaderModule(device_, &createInfo, nullptr, outModule);
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer 创建 ShaderModule 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool BitmapLayer::createBuffer(
    VkDeviceSize size,
    VkBufferUsageFlags usage,
    VkMemoryPropertyFlags properties,
    VkBuffer* buffer,
    VkDeviceMemory* memory
) {
    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = size;
    bufferInfo.usage = usage;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VkResult result = vkCreateBuffer(device_, &bufferInfo, nullptr, buffer);
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer vkCreateBuffer 失败：" + VkResultToString(result));
        return false;
    }

    VkMemoryRequirements memRequirements{};
    vkGetBufferMemoryRequirements(device_, *buffer, &memRequirements);

    uint32_t memoryType = findMemoryType(memRequirements.memoryTypeBits, properties);
    if (memoryType == UINT32_MAX) {
        logSink_.Error("BitmapLayer 找不到合适的 buffer 内存类型");
        return false;
    }

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memRequirements.size;
    allocInfo.memoryTypeIndex = memoryType;

    result = vkAllocateMemory(device_, &allocInfo, nullptr, memory);
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer vkAllocateMemory 失败：" + VkResultToString(result));
        return false;
    }

    result = vkBindBufferMemory(device_, *buffer, *memory, 0);
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer vkBindBufferMemory 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool BitmapLayer::createImage(
    uint32_t width,
    uint32_t height,
    VkFormat format,
    VkImageTiling tiling,
    VkImageUsageFlags usage,
    VkMemoryPropertyFlags properties,
    VkImage* image,
    VkDeviceMemory* memory
) {
    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent.width = width;
    imageInfo.extent.height = height;
    imageInfo.extent.depth = 1;
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.format = format;
    imageInfo.tiling = tiling;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage = usage;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VkResult result = vkCreateImage(device_, &imageInfo, nullptr, image);
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer vkCreateImage 失败：" + VkResultToString(result));
        return false;
    }

    VkMemoryRequirements memRequirements{};
    vkGetImageMemoryRequirements(device_, *image, &memRequirements);

    uint32_t memoryType = findMemoryType(memRequirements.memoryTypeBits, properties);
    if (memoryType == UINT32_MAX) {
        logSink_.Error("BitmapLayer 找不到合适的 image 内存类型");
        return false;
    }

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memRequirements.size;
    allocInfo.memoryTypeIndex = memoryType;

    result = vkAllocateMemory(device_, &allocInfo, nullptr, memory);
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer vkAllocateMemory(image) 失败：" + VkResultToString(result));
        return false;
    }

    result = vkBindImageMemory(device_, *image, *memory, 0);
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer vkBindImageMemory 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool BitmapLayer::createImageView(VkImage image, VkFormat format, VkImageView* outView) {
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;

    VkResult result = vkCreateImageView(device_, &viewInfo, nullptr, outView);
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer vkCreateImageView 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool BitmapLayer::createSampler() {
    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.anisotropyEnable = VK_FALSE;
    samplerInfo.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
    samplerInfo.unnormalizedCoordinates = VK_FALSE;
    samplerInfo.compareEnable = VK_FALSE;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;

    VkResult result = vkCreateSampler(device_, &samplerInfo, nullptr, &textureSampler_);
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer vkCreateSampler 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool BitmapLayer::beginSingleTimeCommands(VkCommandBuffer* outCommandBuffer) {
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandPool = uploadCommandPool_;
    allocInfo.commandBufferCount = 1;

    VkResult result = vkAllocateCommandBuffers(device_, &allocInfo, outCommandBuffer);
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer vkAllocateCommandBuffers 失败：" + VkResultToString(result));
        return false;
    }

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    result = vkBeginCommandBuffer(*outCommandBuffer, &beginInfo);
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer vkBeginCommandBuffer 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool BitmapLayer::endSingleTimeCommands(VkCommandBuffer commandBuffer) {
    VkResult result = vkEndCommandBuffer(commandBuffer);
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer vkEndCommandBuffer 失败：" + VkResultToString(result));
        return false;
    }

    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &commandBuffer;

    result = vkQueueSubmit(graphicsQueue_, 1, &submitInfo, VK_NULL_HANDLE);
    if (result != VK_SUCCESS) {
        logSink_.Error("BitmapLayer vkQueueSubmit 失败：" + VkResultToString(result));
        return false;
    }
    vkQueueWaitIdle(graphicsQueue_);

    vkFreeCommandBuffers(device_, uploadCommandPool_, 1, &commandBuffer);
    return true;
}

bool BitmapLayer::transitionImageLayout(
    VkCommandBuffer commandBuffer,
    VkImage image,
    VkImageLayout oldLayout,
    VkImageLayout newLayout
) {
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.baseMipLevel = 0;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount = 1;

    VkPipelineStageFlags srcStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    VkPipelineStageFlags dstStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;

    if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED &&
        newLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
        barrier.srcAccessMask = 0;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        srcStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        dstStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    } else if (oldLayout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL &&
        newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        srcStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        dstStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    } else {
        logSink_.Error("BitmapLayer 不支持的图像布局转换");
        return false;
    }

    vkCmdPipelineBarrier(
        commandBuffer,
        srcStage,
        dstStage,
        0,
        0,
        nullptr,
        0,
        nullptr,
        1,
        &barrier
    );
    return true;
}

bool BitmapLayer::copyBufferToImage(
    VkCommandBuffer commandBuffer,
    VkBuffer buffer,
    VkImage image,
    uint32_t width,
    uint32_t height
) {
    VkBufferImageCopy region{};
    region.bufferOffset = 0;
    region.bufferRowLength = 0;
    region.bufferImageHeight = 0;
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.mipLevel = 0;
    region.imageSubresource.baseArrayLayer = 0;
    region.imageSubresource.layerCount = 1;
    region.imageOffset = {0, 0, 0};
    region.imageExtent = {width, height, 1};

    vkCmdCopyBufferToImage(
        commandBuffer,
        buffer,
        image,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1,
        &region
    );
    return true;
}

bool BitmapLayer::ensureUploadContext() {
    if (graphicsQueueFamilyIndex_ == UINT32_MAX) {
        uint32_t queueFamilyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice_, &queueFamilyCount, nullptr);
        if (queueFamilyCount == 0) {
            logSink_.Error("BitmapLayer 初始化失败：未找到队列族");
            return false;
        }
        std::vector<VkQueueFamilyProperties> props(queueFamilyCount);
        vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice_, &queueFamilyCount, props.data());
        for (uint32_t i = 0; i < queueFamilyCount; i++) {
            if (props[i].queueCount == 0) {
                continue;
            }
            if (props[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
                graphicsQueueFamilyIndex_ = i;
                break;
            }
        }
        if (graphicsQueueFamilyIndex_ == UINT32_MAX) {
            logSink_.Error("BitmapLayer 初始化失败：未找到 Graphics 队列族");
            return false;
        }
    }

    if (graphicsQueue_ == VK_NULL_HANDLE) {
        vkGetDeviceQueue(device_, graphicsQueueFamilyIndex_, 0, &graphicsQueue_);
        if (graphicsQueue_ == VK_NULL_HANDLE) {
            logSink_.Error("BitmapLayer 初始化失败：获取 Graphics 队列失败");
            return false;
        }
    }

    if (uploadCommandPool_ == VK_NULL_HANDLE) {
        VkCommandPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        poolInfo.queueFamilyIndex = graphicsQueueFamilyIndex_;
        poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;

        VkResult result = vkCreateCommandPool(device_, &poolInfo, nullptr, &uploadCommandPool_);
        if (result != VK_SUCCESS) {
            logSink_.Error("BitmapLayer 创建 CommandPool 失败：" + VkResultToString(result));
            return false;
        }
    }

    return true;
}

uint32_t BitmapLayer::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) {
    VkPhysicalDeviceMemoryProperties memProperties{};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &memProperties);
    for (uint32_t i = 0; i < memProperties.memoryTypeCount; i++) {
        if ((typeFilter & (1u << i)) &&
            (memProperties.memoryTypes[i].propertyFlags & properties) == properties) {
            return i;
        }
    }
    return UINT32_MAX;
}

bool BitmapLayer::updateUbo(const LayerRenderParams& params, float frameWidthOverride, uint32_t frameIndex) {
    if (frameIndex >= perFrameUbos_.size() || perFrameUbos_[frameIndex].mapped == nullptr) {
        logSink_.Error("BitmapLayer UBO 未映射");
        return false;
    }

    float layerOffsetX = params.offsetX * parallaxFactor();
    float layerOffsetY = params.offsetY * parallaxFactor();
    float actualAngle = rotationFactor() > 0.001f
        ? params.rotationAngle * rotationFactor()
        : 0.0f;

    BitmapUbo ubo{};
    buildModelMatrix(ubo.model, params, layerOffsetX, layerOffsetY, actualAngle);
    std::memcpy(ubo.projection, params.projectionMatrix.data(), sizeof(ubo.projection));

    float compX = 1.0f;
    float compY = 1.0f;
    if (std::abs(params.projectionMatrix[0]) > 1e-6f) {
        compX = 1.0f / params.projectionMatrix[0];
    }
    if (std::abs(params.projectionMatrix[5]) > 1e-6f) {
        compY = 1.0f / params.projectionMatrix[5];
    }
    ubo.compensation[0] = compX;
    ubo.compensation[1] = compY;

    ubo.frameColor[0] = config_.frameColor[0];
    ubo.frameColor[1] = config_.frameColor[1];
    ubo.frameColor[2] = config_.frameColor[2];
    ubo.frameColor[3] = 1.0f;

    ubo.frameParams[0] = frameWidthOverride;
    ubo.frameParams[1] = config_.frameGlowIntensity;
    ubo.frameParams[2] = config_.frameOutside ? 1.0f : 0.0f;
    ubo.frameParams[3] = config_.highlightFrame ? 1.0f : 0.0f;

    ubo.edgeParams[0] = config_.edgeThreshold;
    ubo.edgeParams[1] = config_.edgeGlowIntensity;
    ubo.edgeParams[2] = (config_.edgeMode == EdgeMode::kDetailed) ? 1.0f : 0.0f;
    ubo.edgeParams[3] = config_.enableEdgeGlow ? 1.0f : 0.0f;

    std::memcpy(perFrameUbos_[frameIndex].mapped, &ubo, sizeof(ubo));
    return true;
}

void BitmapLayer::buildModelMatrix(
    float* outMatrix,
    const LayerRenderParams& params,
    float offsetX,
    float offsetY,
    float rotationAngle
) const {
    float translate[16];
    float rotate[16];
    BuildTranslationMatrix(translate, offsetX, offsetY, baseZ());
    BuildRotationMatrix(rotate, rotationAngle,
                        params.rotationAxis[0],
                        params.rotationAxis[1],
                        params.rotationAxis[2]);
    MultiplyMatrix(outMatrix, translate, rotate);
}

void BitmapLayer::setViewportAndScissor(VkCommandBuffer commandBuffer, const VkExtent2D& extent) const {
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

    vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
    vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
}

}  // namespace render_core
