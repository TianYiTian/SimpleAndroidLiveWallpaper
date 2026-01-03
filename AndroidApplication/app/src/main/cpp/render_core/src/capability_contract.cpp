#include "render_core/capability_contract.h"

#include <sstream>

namespace render_core {

namespace {

const char* FormatToString(VkFormat format) {
    switch (format) {
        case VK_FORMAT_R16G16B16A16_SFLOAT:
            return "R16G16B16A16_SFLOAT";
        case VK_FORMAT_B10G11R11_UFLOAT_PACK32:
            return "B10G11R11_UFLOAT_PACK32";
        case VK_FORMAT_R8G8B8A8_UNORM:
            return "R8G8B8A8_UNORM";
        case VK_FORMAT_B8G8R8A8_UNORM:
            return "B8G8R8A8_UNORM";
        default:
            return "UNKNOWN";
    }
}

VkFormat SelectBloomFormat(const CapabilitiesSnapshot& snapshot) {
    const VkFormat candidates[] = {
        VK_FORMAT_R16G16B16A16_SFLOAT,
        VK_FORMAT_B10G11R11_UFLOAT_PACK32,
        VK_FORMAT_R8G8B8A8_UNORM,
    };

    for (VkFormat candidate : candidates) {
        for (const auto& support : snapshot.formatSupports) {
            if (support.format != candidate) {
                continue;
            }
            if (support.supportsColorAttachment && support.supportsSampledImage) {
                return candidate;
            }
        }
    }
    return VK_FORMAT_UNDEFINED;
}

}  // namespace

const char* FailureReasonToString(FailureReason reason) {
    switch (reason) {
        case FailureReason::kNone:
            return "NONE";
        case FailureReason::kNoUnifiedQueue:
            return "NO_QUEUE_GRAPHICS_COMPUTE_PRESENT";
        case FailureReason::kMrtNotSupported:
            return "MRT_NOT_SUPPORTED";
        case FailureReason::kComputeWorkgroupUnsupported:
            return "COMPUTE_WORKGROUP_UNSUPPORTED";
        case FailureReason::kStorageBufferRangeTooSmall:
            return "STORAGE_BUFFER_RANGE_TOO_SMALL";
        case FailureReason::kDescriptorLimitTooSmall:
            return "DESCRIPTOR_LIMIT_TOO_SMALL";
        case FailureReason::kNoSupportedBloomFormat:
            return "NO_SUPPORTED_BLOOM_FORMAT";
        case FailureReason::kSwapchainUnsupported:
            return "SWAPCHAIN_UNSUPPORTED";
        case FailureReason::kUnknown:
        default:
            return "UNKNOWN";
    }
}

ContractDecision EvaluateContract(
    const CapabilitiesSnapshot& snapshot,
    const ContractRequirements& requirements,
    const LogSink& logSink
) {
    ContractDecision decision;
    decision.supported = false;
    decision.reason = FailureReason::kUnknown;

    if (requirements.requireSurface) {
        if (!snapshot.hasSurface || snapshot.surfaceFormats.empty() || snapshot.presentModes.empty()) {
            decision.reason = FailureReason::kSwapchainUnsupported;
            decision.message = "缺少可用的 swapchain 能力";
            if (logSink.IsEnabled()) {
                logSink.Error("VulkanCaps contract failed: swapchain unsupported");
            }
            return decision;
        }
    }

    if (requirements.requireUnifiedQueue && !snapshot.hasUnifiedQueue) {
        decision.reason = FailureReason::kNoUnifiedQueue;
        decision.message = "未找到同时支持 GRAPHICS+COMPUTE+PRESENT 的队列族";
        if (logSink.IsEnabled()) {
            logSink.Error("VulkanCaps contract failed: unified queue missing");
        }
        return decision;
    }

    if (snapshot.limits.maxColorAttachments < requirements.minColorAttachments) {
        decision.reason = FailureReason::kMrtNotSupported;
        decision.message = "maxColorAttachments 不满足 MRT 最低要求";
        if (logSink.IsEnabled()) {
            logSink.Error("VulkanCaps contract failed: MRT not supported");
        }
        return decision;
    }

    if (requirements.requireLocalSizeX256 && !snapshot.supportsLocalSizeX256) {
        decision.reason = FailureReason::kComputeWorkgroupUnsupported;
        decision.message = "Compute workgroup 规格不满足 local_size_x=256";
        if (logSink.IsEnabled()) {
            logSink.Error("VulkanCaps contract failed: compute workgroup unsupported");
        }
        return decision;
    }

    if (requirements.minStorageBufferRange > 0 &&
        snapshot.limits.maxStorageBufferRange < requirements.minStorageBufferRange) {
        decision.reason = FailureReason::kStorageBufferRangeTooSmall;
        decision.message = "maxStorageBufferRange 不满足最低需求";
        if (logSink.IsEnabled()) {
            logSink.Error("VulkanCaps contract failed: storage buffer range too small");
        }
        return decision;
    }

    if ((requirements.minPerStageDescriptorStorageBuffers > 0 &&
         snapshot.limits.maxPerStageDescriptorStorageBuffers <
             requirements.minPerStageDescriptorStorageBuffers) ||
        (requirements.minDescriptorSetStorageBuffers > 0 &&
         snapshot.limits.maxDescriptorSetStorageBuffers <
             requirements.minDescriptorSetStorageBuffers) ||
        (requirements.minBoundDescriptorSets > 0 &&
         snapshot.limits.maxBoundDescriptorSets < requirements.minBoundDescriptorSets)) {
        decision.reason = FailureReason::kDescriptorLimitTooSmall;
        decision.message = "descriptor storage buffer 相关上限不足";
        if (logSink.IsEnabled()) {
            logSink.Error("VulkanCaps contract failed: descriptor limit too small");
        }
        return decision;
    }

    VkFormat bloomFormat = SelectBloomFormat(snapshot);
    if (bloomFormat == VK_FORMAT_UNDEFINED) {
        decision.reason = FailureReason::kNoSupportedBloomFormat;
        decision.message = "未找到支持 COLOR_ATTACHMENT + SAMPLED_IMAGE 的 bloom 中间格式";
        if (logSink.IsEnabled()) {
            logSink.Error("VulkanCaps contract failed: no supported bloom format");
        }
        return decision;
    }

    decision.supported = true;
    decision.reason = FailureReason::kNone;
    decision.unifiedQueueFamilyIndex = snapshot.unifiedQueueFamilyIndex;
    decision.selectedBloomFormat = bloomFormat;

    if (logSink.IsEnabled()) {
        std::ostringstream oss;
        oss << "VulkanCaps contract ok"
            << " unifiedQueueIndex=" << decision.unifiedQueueFamilyIndex
            << " bloomFormat=" << FormatToString(decision.selectedBloomFormat);
        logSink.Info(oss.str());
    }

    return decision;
}

}  // namespace render_core
