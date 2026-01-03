#include "render_core/compute_pipeline_manager.h"

namespace render_core {

ComputePipelineManager::~ComputePipelineManager() {
    cleanup();
}

void ComputePipelineManager::initialize(VkDevice device, VkPipelineCache pipelineCache) {
    if (device_ != VK_NULL_HANDLE && device_ != device) {
        cleanup();
    }
    device_ = device;
    pipelineCache_ = pipelineCache;
}

VkPipeline ComputePipelineManager::createPipeline(
    VkPipelineLayout layout,
    VkShaderModule shaderModule,
    const char* entryPoint
) {
    if (device_ == VK_NULL_HANDLE || layout == VK_NULL_HANDLE || shaderModule == VK_NULL_HANDLE ||
        entryPoint == nullptr || entryPoint[0] == '\0') {
        return VK_NULL_HANDLE;
    }

    VkPipelineShaderStageCreateInfo stageInfo{};
    stageInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stageInfo.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    stageInfo.module = shaderModule;
    stageInfo.pName = entryPoint;

    VkComputePipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipelineInfo.stage = stageInfo;
    pipelineInfo.layout = layout;

    VkPipeline pipeline = VK_NULL_HANDLE;
    VkResult result = vkCreateComputePipelines(
        device_,
        pipelineCache_,
        1,
        &pipelineInfo,
        nullptr,
        &pipeline
    );

    if (result != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }

    pipelines_.push_back(pipeline);
    return pipeline;
}

void ComputePipelineManager::cleanup() {
    if (device_ != VK_NULL_HANDLE) {
        for (VkPipeline pipeline : pipelines_) {
            if (pipeline != VK_NULL_HANDLE) {
                vkDestroyPipeline(device_, pipeline, nullptr);
            }
        }
    }
    pipelines_.clear();
    device_ = VK_NULL_HANDLE;
    pipelineCache_ = VK_NULL_HANDLE;
}

}  // namespace render_core
