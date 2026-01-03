#pragma once

#include <cstdint>
#include <string>

#include <vulkan/vulkan.h>

#include "render_core/capabilities_probe.h"
#include "render_core/log_sink.h"

namespace render_core {

/**
 * 能力合同失败原因。
 */
enum class FailureReason {
    kNone = 0,
    kNoUnifiedQueue,
    kMrtNotSupported,
    kComputeWorkgroupUnsupported,
    kStorageBufferRangeTooSmall,
    kDescriptorLimitTooSmall,
    kNoSupportedBloomFormat,
    kSwapchainUnsupported,
    kUnknown,
};

/**
 * 能力合同评估要求。
 */
struct ContractRequirements {
    bool requireUnifiedQueue = true;
    bool requireSurface = true;
    bool requireLocalSizeX256 = true;

    uint32_t minColorAttachments = 2;
    uint64_t minStorageBufferRange = 0;

    uint32_t minPerStageDescriptorStorageBuffers = 0;
    uint32_t minDescriptorSetStorageBuffers = 0;
    uint32_t minBoundDescriptorSets = 0;
};

/**
 * 能力合同评估结果。
 */
struct ContractDecision {
    bool supported = false;
    FailureReason reason = FailureReason::kUnknown;
    std::string message;

    int32_t unifiedQueueFamilyIndex = -1;
    VkFormat selectedBloomFormat = VK_FORMAT_UNDEFINED;
};

/**
 * 失败原因转为字符串。
 */
const char* FailureReasonToString(FailureReason reason);

/**
 * 评估能力合同。
 */
ContractDecision EvaluateContract(
    const CapabilitiesSnapshot& snapshot,
    const ContractRequirements& requirements,
    const LogSink& logSink
);

}  // namespace render_core
