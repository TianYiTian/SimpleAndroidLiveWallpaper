#pragma once

#include <vulkan/vulkan.h>

namespace render_core {

/**
 * Storage Buffer 封装类。
 *
 * 提供 Vulkan SSBO 的创建、内存管理和映射操作。
 * 支持 DEVICE_LOCAL（高性能）和 HOST_VISIBLE（可映射）两种内存模式。
 */
class StorageBuffer {
public:
    StorageBuffer() = default;
    ~StorageBuffer();

    StorageBuffer(const StorageBuffer&) = delete;
    StorageBuffer& operator=(const StorageBuffer&) = delete;

    StorageBuffer(StorageBuffer&& other) noexcept;
    StorageBuffer& operator=(StorageBuffer&& other) noexcept;

    /**
     * 创建 Storage Buffer。
     *
     * @param device Vulkan 逻辑设备
     * @param physicalDevice Vulkan 物理设备
     * @param size 缓冲区大小（字节）
     * @param usage 额外的 usage 标志（自动添加 VK_BUFFER_USAGE_STORAGE_BUFFER_BIT）
     * @param properties 内存属性标志
     * @return 是否创建成功
     */
    bool create(
        VkDevice device,
        VkPhysicalDevice physicalDevice,
        VkDeviceSize size,
        VkBufferUsageFlags usage,
        VkMemoryPropertyFlags properties
    );

    /**
     * 映射缓冲区内存。
     * 仅对 HOST_VISIBLE 内存有效。
     *
     * @return 映射后的内存指针，失败返回 nullptr
     */
    void* map();

    /**
     * 取消映射。
     */
    void unmap();

    /**
     * 刷新映射内存到设备。
     * 仅对非 HOST_COHERENT 内存需要调用。
     *
     * @param offset 偏移量
     * @param size 大小（VK_WHOLE_SIZE 表示整个缓冲区）
     */
    void flush(VkDeviceSize offset = 0, VkDeviceSize size = VK_WHOLE_SIZE);

    /**
     * 使设备写入对 Host 可见。
     * 仅对非 HOST_COHERENT 内存需要调用。
     *
     * @param offset 偏移量
     * @param size 大小（VK_WHOLE_SIZE 表示整个缓冲区）
     */
    void invalidate(VkDeviceSize offset = 0, VkDeviceSize size = VK_WHOLE_SIZE);

    /**
     * 释放缓冲区资源。
     */
    void cleanup();

    // 访问器
    VkBuffer buffer() const { return buffer_; }
    VkDeviceSize size() const { return size_; }
    bool isHostVisible() const { return isHostVisible_; }
    bool isHostCoherent() const { return isHostCoherent_; }
    bool isValid() const { return buffer_ != VK_NULL_HANDLE; }

private:
    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties);

    VkDevice device_ = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkBuffer buffer_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
    VkDeviceSize size_ = 0;
    void* mappedPtr_ = nullptr;
    bool isHostVisible_ = false;
    bool isHostCoherent_ = false;
};

}  // namespace render_core
