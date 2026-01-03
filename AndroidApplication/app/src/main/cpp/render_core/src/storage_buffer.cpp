#include "render_core/storage_buffer.h"

namespace render_core {

StorageBuffer::~StorageBuffer() {
    cleanup();
}

StorageBuffer::StorageBuffer(StorageBuffer&& other) noexcept
    : device_(other.device_)
    , physicalDevice_(other.physicalDevice_)
    , buffer_(other.buffer_)
    , memory_(other.memory_)
    , size_(other.size_)
    , mappedPtr_(other.mappedPtr_)
    , isHostVisible_(other.isHostVisible_)
    , isHostCoherent_(other.isHostCoherent_) {
    other.device_ = VK_NULL_HANDLE;
    other.physicalDevice_ = VK_NULL_HANDLE;
    other.buffer_ = VK_NULL_HANDLE;
    other.memory_ = VK_NULL_HANDLE;
    other.size_ = 0;
    other.mappedPtr_ = nullptr;
    other.isHostVisible_ = false;
    other.isHostCoherent_ = false;
}

StorageBuffer& StorageBuffer::operator=(StorageBuffer&& other) noexcept {
    if (this != &other) {
        cleanup();
        device_ = other.device_;
        physicalDevice_ = other.physicalDevice_;
        buffer_ = other.buffer_;
        memory_ = other.memory_;
        size_ = other.size_;
        mappedPtr_ = other.mappedPtr_;
        isHostVisible_ = other.isHostVisible_;
        isHostCoherent_ = other.isHostCoherent_;

        other.device_ = VK_NULL_HANDLE;
        other.physicalDevice_ = VK_NULL_HANDLE;
        other.buffer_ = VK_NULL_HANDLE;
        other.memory_ = VK_NULL_HANDLE;
        other.size_ = 0;
        other.mappedPtr_ = nullptr;
        other.isHostVisible_ = false;
        other.isHostCoherent_ = false;
    }
    return *this;
}

bool StorageBuffer::create(
    VkDevice device,
    VkPhysicalDevice physicalDevice,
    VkDeviceSize size,
    VkBufferUsageFlags usage,
    VkMemoryPropertyFlags properties
) {
    // 参数校验
    if (device == VK_NULL_HANDLE || physicalDevice == VK_NULL_HANDLE || size == 0) {
        return false;
    }

    if (buffer_ != VK_NULL_HANDLE) {
        cleanup();
    }

    device_ = device;
    physicalDevice_ = physicalDevice;
    size_ = size;

    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = size;
    bufferInfo.usage = usage | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VkResult result = vkCreateBuffer(device_, &bufferInfo, nullptr, &buffer_);
    if (result != VK_SUCCESS) {
        return false;
    }

    VkMemoryRequirements memRequirements{};
    vkGetBufferMemoryRequirements(device_, buffer_, &memRequirements);

    uint32_t memoryType = findMemoryType(memRequirements.memoryTypeBits, properties);
    if (memoryType == UINT32_MAX) {
        vkDestroyBuffer(device_, buffer_, nullptr);
        buffer_ = VK_NULL_HANDLE;
        return false;
    }

    // 检查内存属性
    VkPhysicalDeviceMemoryProperties memProperties{};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &memProperties);
    VkMemoryPropertyFlags actualProperties = memProperties.memoryTypes[memoryType].propertyFlags;
    isHostVisible_ = (actualProperties & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0;
    isHostCoherent_ = (actualProperties & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memRequirements.size;
    allocInfo.memoryTypeIndex = memoryType;

    result = vkAllocateMemory(device_, &allocInfo, nullptr, &memory_);
    if (result != VK_SUCCESS) {
        vkDestroyBuffer(device_, buffer_, nullptr);
        buffer_ = VK_NULL_HANDLE;
        return false;
    }

    result = vkBindBufferMemory(device_, buffer_, memory_, 0);
    if (result != VK_SUCCESS) {
        vkFreeMemory(device_, memory_, nullptr);
        vkDestroyBuffer(device_, buffer_, nullptr);
        buffer_ = VK_NULL_HANDLE;
        memory_ = VK_NULL_HANDLE;
        return false;
    }

    return true;
}

void* StorageBuffer::map() {
    if (!isHostVisible_ || buffer_ == VK_NULL_HANDLE) {
        return nullptr;
    }
    if (mappedPtr_ != nullptr) {
        return mappedPtr_;
    }

    VkResult result = vkMapMemory(device_, memory_, 0, size_, 0, &mappedPtr_);
    if (result != VK_SUCCESS) {
        mappedPtr_ = nullptr;
        return nullptr;
    }
    return mappedPtr_;
}

void StorageBuffer::unmap() {
    if (mappedPtr_ != nullptr && device_ != VK_NULL_HANDLE && memory_ != VK_NULL_HANDLE) {
        vkUnmapMemory(device_, memory_);
        mappedPtr_ = nullptr;
    }
}

void StorageBuffer::flush(VkDeviceSize offset, VkDeviceSize flushSize) {
    // 仅对非一致性内存且已映射状态有效
    if (!isHostVisible_ || isHostCoherent_ || mappedPtr_ == nullptr ||
        device_ == VK_NULL_HANDLE || memory_ == VK_NULL_HANDLE) {
        return;
    }

    VkMappedMemoryRange range{};
    range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    range.memory = memory_;
    range.offset = offset;
    range.size = (flushSize == VK_WHOLE_SIZE) ? size_ : flushSize;
    vkFlushMappedMemoryRanges(device_, 1, &range);
}

void StorageBuffer::invalidate(VkDeviceSize offset, VkDeviceSize invalidateSize) {
    // 仅对非一致性内存且已映射状态有效
    if (!isHostVisible_ || isHostCoherent_ || mappedPtr_ == nullptr ||
        device_ == VK_NULL_HANDLE || memory_ == VK_NULL_HANDLE) {
        return;
    }

    VkMappedMemoryRange range{};
    range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    range.memory = memory_;
    range.offset = offset;
    range.size = (invalidateSize == VK_WHOLE_SIZE) ? size_ : invalidateSize;
    vkInvalidateMappedMemoryRanges(device_, 1, &range);
}

void StorageBuffer::cleanup() {
    if (mappedPtr_ != nullptr) {
        unmap();
    }
    if (buffer_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkDestroyBuffer(device_, buffer_, nullptr);
        buffer_ = VK_NULL_HANDLE;
    }
    if (memory_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkFreeMemory(device_, memory_, nullptr);
        memory_ = VK_NULL_HANDLE;
    }
    device_ = VK_NULL_HANDLE;
    physicalDevice_ = VK_NULL_HANDLE;
    size_ = 0;
    isHostVisible_ = false;
    isHostCoherent_ = false;
}

uint32_t StorageBuffer::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) {
    VkPhysicalDeviceMemoryProperties memProperties{};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &memProperties);

    for (uint32_t i = 0; i < memProperties.memoryTypeCount; i++) {
        if ((typeFilter & (1u << i)) != 0 &&
            (memProperties.memoryTypes[i].propertyFlags & properties) == properties) {
            return i;
        }
    }
    return UINT32_MAX;
}

}  // namespace render_core
