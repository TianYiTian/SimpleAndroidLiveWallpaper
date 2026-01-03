#pragma once

#include <vector>
#include <vulkan/vulkan.h>

namespace render_core {

/**
 * Compute Pipeline 管理器。
 *
 * 简化 Compute Pipeline 的创建和生命周期管理。
 *
 * 线程安全：该类非线程安全，调用方需自行保证同步。
 * 所有权契约：由本管理器创建的管线统一在 cleanup/析构时销毁，
 *           调用方不要自行 vkDestroyPipeline。
 * 生命周期：调用 cleanup/析构前需确保 VkDevice 仍有效且管线不再被 GPU 使用。
 */
class ComputePipelineManager {
public:
    ComputePipelineManager() = default;
    ~ComputePipelineManager();

    ComputePipelineManager(const ComputePipelineManager&) = delete;
    ComputePipelineManager& operator=(const ComputePipelineManager&) = delete;

    /**
     * 初始化管理器。
     *
     * @param device Vulkan 逻辑设备
     * @param pipelineCache 管线缓存（可为 VK_NULL_HANDLE）
     */
    void initialize(VkDevice device, VkPipelineCache pipelineCache = VK_NULL_HANDLE);

    /**
     * 创建 Compute Pipeline。
     *
     * @param layout 管线布局
     * @param shaderModule 计算着色器模块
     * @param entryPoint 着色器入口点名称（默认 "main"）
     * @return 创建的管线句柄，失败返回 VK_NULL_HANDLE
     */
    VkPipeline createPipeline(
        VkPipelineLayout layout,
        VkShaderModule shaderModule,
        const char* entryPoint = "main"
    );

    /**
     * 释放所有已创建的管线。
     */
    void cleanup();

    /**
     * 获取设备句柄。
     */
    VkDevice device() const { return device_; }

private:
    VkDevice device_ = VK_NULL_HANDLE;
    VkPipelineCache pipelineCache_ = VK_NULL_HANDLE;
    std::vector<VkPipeline> pipelines_;
};

}  // namespace render_core
