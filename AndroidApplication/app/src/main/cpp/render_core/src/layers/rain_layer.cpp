#include "render_core/layers/rain_layer.h"

#include <algorithm>
#include <cstring>
#include <string>

#include "render_core/rain_shaders.h"
#include "render_core/vk_utils.h"

namespace render_core {

namespace {

struct alignas(16) RainPushConstants {
    float edgeSoftness;
    float stretch;
    float tailAlpha;
    int totalDrops;
};

constexpr float kMaxDeltaSeconds = 0.05f;
constexpr float kDriftStrength = 40.0f;

}  // namespace

RainLayer::RainLayer(const RainLayerConfig& config)
    : BaseLayer(config.baseZ, 0.0f, 0.0f)
    , config_(config)
    , rng_(std::random_device{}()) {
    maxDrops_ = std::max(1, config_.maxDrops);
    maxFramesInFlight_ = std::max<uint32_t>(1, config_.maxFramesInFlight);
}

bool RainLayer::initialize(const RenderContext& context) {
    device_ = context.device;
    physicalDevice_ = context.physicalDevice;
    logSink_ = context.logSink;

    if (device_ == VK_NULL_HANDLE || physicalDevice_ == VK_NULL_HANDLE) {
        logSink_.Error("RainLayer 初始化失败：device/physicalDevice 无效");
        return false;
    }
    if (config_.radiusMinPx <= 0.0f || config_.radiusMaxPx <= 0.0f ||
        config_.radiusMinPx > config_.radiusMaxPx) {
        logSink_.Error("RainLayer 初始化失败：半径范围无效");
        return false;
    }
    if (config_.speedMinPx <= 0.0f || config_.speedMaxPx <= 0.0f ||
        config_.speedMinPx > config_.speedMaxPx) {
        logSink_.Error("RainLayer 初始化失败：速度范围无效");
        return false;
    }

    if (!createDropBuffer()) {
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

    logSink_.Info("RainLayer 初始化完成");
    return true;
}

bool RainLayer::createPipelines(
    const RenderContext&,
    VkRenderPass,
    VkRenderPass,
    VkRenderPass rainRenderPass
) {
    if (device_ == VK_NULL_HANDLE || descriptorSetLayout_ == VK_NULL_HANDLE) {
        logSink_.Error("RainLayer 创建管线失败：未初始化基础资源");
        return false;
    }
    if (rainRenderPass == VK_NULL_HANDLE) {
        logSink_.Error("RainLayer 创建管线失败：rainRenderPass 无效");
        return false;
    }

    if (!createShaderModules()) {
        return false;
    }
    if (!createPipelineLayout()) {
        return false;
    }
    if (!createPipeline(rainRenderPass)) {
        return false;
    }

    logSink_.Info("RainLayer 管线创建完成");
    return true;
}

bool RainLayer::recordColorPass(
    VkCommandBuffer,
    const FrameContext&,
    const LayerRenderParams&
) {
    return true;
}

bool RainLayer::recordBrightnessPass(
    VkCommandBuffer,
    const FrameContext&,
    const LayerRenderParams&
) {
    return true;
}

bool RainLayer::recordRainPass(VkCommandBuffer commandBuffer, const FrameContext& frame) {
    if (commandBuffer == VK_NULL_HANDLE) {
        logSink_.Error("RainLayer recordRainPass 失败：commandBuffer 无效");
        return false;
    }
    if (rainPipeline_ == VK_NULL_HANDLE || pipelineLayout_ == VK_NULL_HANDLE) {
        logSink_.Error("RainLayer recordRainPass 失败：管线未创建");
        return false;
    }
    if (frame.imageIndex >= descriptorSets_.size() || frame.imageIndex >= dropBuffers_.size()) {
        logSink_.Error("RainLayer recordRainPass 失败：imageIndex 超出范围");
        return false;
    }
    VkDescriptorSet descriptorSet = descriptorSets_[frame.imageIndex];
    StorageBuffer& dropBuffer = dropBuffers_[frame.imageIndex];
    if (descriptorSet == VK_NULL_HANDLE || !dropBuffer.isValid()) {
        logSink_.Error("RainLayer recordRainPass 失败：资源未就绪");
        return false;
    }
    VkExtent2D extent = frame.rainExtent;
    if (extent.width == 0 || extent.height == 0) {
        extent = frame.swapchainExtent;
    }
    if (extent.width == 0 || extent.height == 0) {
        return true;
    }

    ensureExtent(extent);
    if (drops_.empty()) {
        return true;
    }

    uploadDrops(frame.imageIndex);

    RainPushConstants push{};
    push.edgeSoftness = std::clamp(config_.edgeSoftness, 0.0f, 1.0f);
    push.stretch = std::max(0.0f, config_.stretch);
    push.tailAlpha = std::clamp(config_.tailAlpha, 0.0f, 1.0f);
    push.totalDrops = static_cast<int>(drops_.size());

    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, rainPipeline_);
    vkCmdBindDescriptorSets(
        commandBuffer,
        VK_PIPELINE_BIND_POINT_GRAPHICS,
        pipelineLayout_,
        1, 1, &descriptorSet,
        0, nullptr
    );
    vkCmdPushConstants(
        commandBuffer,
        pipelineLayout_,
        VK_SHADER_STAGE_VERTEX_BIT,
        0,
        sizeof(push),
        &push
    );

    setViewportAndScissor(commandBuffer, extent);
    vkCmdDraw(commandBuffer, 6, static_cast<uint32_t>(drops_.size()), 0, 0);
    return true;
}

void RainLayer::update(float deltaSeconds) {
    float delta = std::clamp(deltaSeconds, 0.0f, kMaxDeltaSeconds);
    if (delta <= 0.0f) {
        return;
    }
    if (currentExtent_.width == 0 || currentExtent_.height == 0) {
        return;
    }
    updateDrops(delta);
}

void RainLayer::cleanup() {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }

    for (size_t i = 0; i < dropBuffers_.size(); i++) {
        if (i < mappedDrops_.size() && mappedDrops_[i]) {
            dropBuffers_[i].unmap();
            mappedDrops_[i] = nullptr;
        }
        dropBuffers_[i].cleanup();
    }
    dropBuffers_.clear();
    mappedDrops_.clear();
    descriptorSets_.clear();

    if (rainPipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, rainPipeline_, nullptr);
        rainPipeline_ = VK_NULL_HANDLE;
    }
    if (pipelineLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device_, pipelineLayout_, nullptr);
        pipelineLayout_ = VK_NULL_HANDLE;
    }
    if (vertShaderModule_ != VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_, vertShaderModule_, nullptr);
        vertShaderModule_ = VK_NULL_HANDLE;
    }
    if (fragShaderModule_ != VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_, fragShaderModule_, nullptr);
        fragShaderModule_ = VK_NULL_HANDLE;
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

    device_ = VK_NULL_HANDLE;
    physicalDevice_ = VK_NULL_HANDLE;
}

bool RainLayer::createDropBuffer() {
    VkDeviceSize bufferSize = sizeof(RainDropGpu) * static_cast<size_t>(maxDrops_);
    dropBuffers_.clear();
    dropBuffers_.resize(maxFramesInFlight_);
    mappedDrops_.assign(maxFramesInFlight_, nullptr);
    for (uint32_t i = 0; i < maxFramesInFlight_; i++) {
        if (!dropBuffers_[i].create(
                device_,
                physicalDevice_,
                bufferSize,
                0,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {
            logSink_.Error("RainLayer 创建 DropBuffer 失败");
            return false;
        }
        mappedDrops_[i] = static_cast<RainDropGpu*>(dropBuffers_[i].map());
        if (!mappedDrops_[i]) {
            logSink_.Error("RainLayer DropBuffer 映射失败");
            return false;
        }
        std::memset(mappedDrops_[i], 0, static_cast<size_t>(bufferSize));
    }
    return true;
}

bool RainLayer::createDescriptorSetLayout() {
    VkDescriptorSetLayoutCreateInfo emptyLayoutInfo{};
    emptyLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    emptyLayoutInfo.bindingCount = 0;
    emptyLayoutInfo.pBindings = nullptr;

    VkResult result = vkCreateDescriptorSetLayout(device_, &emptyLayoutInfo, nullptr,
                                                 &emptyDescriptorSetLayout_);
    if (result != VK_SUCCESS) {
        logSink_.Error("RainLayer 创建空 DescriptorSetLayout 失败：" + VkResultToString(result));
        return false;
    }

    VkDescriptorSetLayoutBinding binding{};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 1;
    layoutInfo.pBindings = &binding;

    result = vkCreateDescriptorSetLayout(device_, &layoutInfo, nullptr, &descriptorSetLayout_);
    if (result != VK_SUCCESS) {
        logSink_.Error("RainLayer 创建 DescriptorSetLayout 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool RainLayer::createDescriptorPool() {
    VkDescriptorPoolSize poolSize{};
    poolSize.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    poolSize.descriptorCount = maxFramesInFlight_;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &poolSize;
    poolInfo.maxSets = maxFramesInFlight_;

    VkResult result = vkCreateDescriptorPool(device_, &poolInfo, nullptr, &descriptorPool_);
    if (result != VK_SUCCESS) {
        logSink_.Error("RainLayer 创建 DescriptorPool 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool RainLayer::allocateDescriptorSet() {
    std::vector<VkDescriptorSetLayout> layouts(maxFramesInFlight_, descriptorSetLayout_);
    descriptorSets_.assign(maxFramesInFlight_, VK_NULL_HANDLE);

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = descriptorPool_;
    allocInfo.descriptorSetCount = maxFramesInFlight_;
    allocInfo.pSetLayouts = layouts.data();

    VkResult result = vkAllocateDescriptorSets(device_, &allocInfo, descriptorSets_.data());
    if (result != VK_SUCCESS) {
        logSink_.Error("RainLayer 分配 DescriptorSet 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool RainLayer::updateDescriptorSet() {
    for (uint32_t i = 0; i < maxFramesInFlight_; i++) {
        if (!dropBuffers_[i].isValid()) {
            logSink_.Error("RainLayer 更新 DescriptorSet 失败：DropBuffer 未就绪");
            return false;
        }
        VkDescriptorBufferInfo bufferInfo{};
        bufferInfo.buffer = dropBuffers_[i].buffer();
        bufferInfo.offset = 0;
        bufferInfo.range = dropBuffers_[i].size();

        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = descriptorSets_[i];
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &bufferInfo;

        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
    }
    return true;
}

bool RainLayer::createPipelineLayout() {
    VkDescriptorSetLayout layouts[2] = {emptyDescriptorSetLayout_, descriptorSetLayout_};

    VkPushConstantRange range{};
    range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    range.offset = 0;
    range.size = sizeof(RainPushConstants);

    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 2;
    layoutInfo.pSetLayouts = layouts;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &range;

    VkResult result = vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &pipelineLayout_);
    if (result != VK_SUCCESS) {
        logSink_.Error("RainLayer 创建 PipelineLayout 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool RainLayer::createPipeline(VkRenderPass rainRenderPass) {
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

    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable = VK_FALSE;
    depthStencil.depthWriteEnable = VK_FALSE;
    depthStencil.depthCompareOp = VK_COMPARE_OP_ALWAYS;

    VkPipelineColorBlendAttachmentState colorBlendAttachment{};
    colorBlendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    colorBlendAttachment.blendEnable = VK_FALSE;

    VkPipelineColorBlendStateCreateInfo colorBlend{};
    colorBlend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlend.attachmentCount = 1;
    colorBlend.pAttachments = &colorBlendAttachment;

    VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = 2;
    dynamicState.pDynamicStates = dynamicStates;

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertShaderModule_;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragShaderModule_;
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
    pipelineInfo.pDepthStencilState = &depthStencil;
    pipelineInfo.pColorBlendState = &colorBlend;
    pipelineInfo.pDynamicState = &dynamicState;
    pipelineInfo.layout = pipelineLayout_;
    pipelineInfo.renderPass = rainRenderPass;
    pipelineInfo.subpass = 0;

    VkResult result = vkCreateGraphicsPipelines(
        device_, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &rainPipeline_
    );
    if (result != VK_SUCCESS) {
        logSink_.Error("RainLayer vkCreateGraphicsPipelines 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

bool RainLayer::createShaderModules() {
    if (vertShaderModule_ != VK_NULL_HANDLE && fragShaderModule_ != VK_NULL_HANDLE) {
        return true;
    }
    if (vertShaderModule_ == VK_NULL_HANDLE) {
        if (!createShaderModule(kRainVertSpv, kRainVertSpvSize, &vertShaderModule_)) {
            return false;
        }
    }
    if (fragShaderModule_ == VK_NULL_HANDLE) {
        if (!createShaderModule(kRainFragSpv, kRainFragSpvSize, &fragShaderModule_)) {
            return false;
        }
    }
    return true;
}

bool RainLayer::createShaderModule(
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
        logSink_.Error("RainLayer 创建 ShaderModule 失败：" + VkResultToString(result));
        return false;
    }
    return true;
}

void RainLayer::ensureExtent(const VkExtent2D& extent) {
    if (extent.width == 0 || extent.height == 0) {
        return;
    }
    if (extent.width == currentExtent_.width && extent.height == currentExtent_.height) {
        return;
    }
    currentExtent_ = extent;
    respawnDrops();
}

void RainLayer::respawnDrops() {
    drops_.clear();
    drops_.reserve(static_cast<size_t>(maxDrops_));
    for (int i = 0; i < maxDrops_; i++) {
        drops_.push_back(makeRandomDrop(true));
    }
}

RainLayer::DropState RainLayer::makeRandomDrop(bool spawnFromTop) {
    float width = static_cast<float>(currentExtent_.width);
    float height = static_cast<float>(currentExtent_.height);

    DropState drop{};
    drop.radius = randRange(config_.radiusMinPx, config_.radiusMaxPx);
    drop.x = randRange(0.0f, width);
    if (spawnFromTop) {
        drop.y = randRange(height * 0.5f, height);
    } else {
        drop.y = randRange(0.0f, height);
    }
    drop.speed = randRange(config_.speedMinPx, config_.speedMaxPx);
    return drop;
}

void RainLayer::updateDrops(float deltaSeconds) {
    float width = static_cast<float>(currentExtent_.width);
    float height = static_cast<float>(currentExtent_.height);

    for (auto& drop : drops_) {
        drop.y -= drop.speed * deltaSeconds;
        drop.x += randRange(-0.5f, 0.5f) * deltaSeconds * kDriftStrength;

        if (drop.y < -drop.radius || drop.x < -drop.radius || drop.x > width + drop.radius) {
            DropState respawn = makeRandomDrop(false);
            respawn.y = height + respawn.radius;
            drop = respawn;
        }
    }
}

void RainLayer::uploadDrops(uint32_t frameIndex) {
    if (frameIndex >= dropBuffers_.size() || frameIndex >= mappedDrops_.size()) {
        logSink_.Error("RainLayer 上传雨滴失败：frameIndex 超出范围");
        return;
    }
    StorageBuffer& dropBuffer = dropBuffers_[frameIndex];
    RainDropGpu* mappedDrops = mappedDrops_[frameIndex];
    if (!mappedDrops) {
        mappedDrops = static_cast<RainDropGpu*>(dropBuffer.map());
        if (!mappedDrops) {
            logSink_.Error("RainLayer 上传雨滴失败：DropBuffer 未映射");
            return;
        }
        mappedDrops_[frameIndex] = mappedDrops;
    }

    float width = static_cast<float>(currentExtent_.width);
    float height = static_cast<float>(currentExtent_.height);
    if (width <= 0.0f || height <= 0.0f) {
        return;
    }

    for (size_t i = 0; i < drops_.size(); i++) {
        const DropState& drop = drops_[i];
        float ndcX = drop.x / width * 2.0f - 1.0f;
        float ndcY = drop.y / height * 2.0f - 1.0f;
        float radiusX = drop.radius / width * 2.0f;
        float radiusY = drop.radius / height * 2.0f;
        mappedDrops[i] = {ndcX, ndcY, radiusX, radiusY};
    }

    if (!dropBuffer.isHostCoherent()) {
        dropBuffer.flush(0, dropBuffer.size());
    }
}

float RainLayer::randRange(float minValue, float maxValue) {
    std::uniform_real_distribution<float> dist(minValue, maxValue);
    return dist(rng_);
}

void RainLayer::setViewportAndScissor(
    VkCommandBuffer commandBuffer,
    const VkExtent2D& extent
) const {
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
