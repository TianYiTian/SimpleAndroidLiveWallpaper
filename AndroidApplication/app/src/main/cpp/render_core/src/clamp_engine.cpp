#include "render_core/clamp_engine.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace render_core {

namespace {

uint32_t SafeMultiply(uint32_t value, float factor) {
    if (factor <= 0.0f) {
        return 0;
    }
    double result = static_cast<double>(value) * static_cast<double>(factor);
    if (result < 0.0) {
        return 0;
    }
    if (result > static_cast<double>(std::numeric_limits<uint32_t>::max())) {
        return std::numeric_limits<uint32_t>::max();
    }
    return static_cast<uint32_t>(std::floor(result));
}

uint32_t ComputeDeviceMax(uint64_t maxStorageBufferRange, const ClampItem& item, float safetyFactor) {
    if (item.strideBytes == 0) {
        return 0;
    }
    uint64_t rawMax = maxStorageBufferRange / item.strideBytes;
    uint32_t clamped = rawMax > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max())
        ? std::numeric_limits<uint32_t>::max()
        : static_cast<uint32_t>(rawMax);
    return SafeMultiply(clamped, safetyFactor);
}

}  // namespace

ClampResult ApplyClamp(
    const ClampRequest& request,
    const CapabilitiesSnapshot& snapshot,
    const ContractDecision& decision,
    const LogSink& logSink
) {
    ClampResult result;
    result.supported = false;
    result.reason = FailureReason::kUnknown;

    if (!decision.supported) {
        result.reason = decision.reason;
        result.message = "能力合同未通过，无法执行裁剪";
        return result;
    }

    bool hasFailure = false;
    for (const auto& item : request.items) {
        ClampItemResult itemResult;
        itemResult.name = item.name;
        itemResult.requested = item.requested;
        itemResult.minimum = item.minimum;

        uint32_t deviceMax = ComputeDeviceMax(snapshot.limits.maxStorageBufferRange, item, request.safetyFactor);
        uint32_t targetMax = item.targetProfileMax > 0 ? item.targetProfileMax : deviceMax;
        itemResult.maxAllowed = std::min(deviceMax, targetMax);

        if (itemResult.maxAllowed == 0) {
            itemResult.actual = 0;
        } else {
            itemResult.actual = std::min(item.requested, itemResult.maxAllowed);
        }

        itemResult.clamped = itemResult.actual < item.requested;
        itemResult.belowMinimum = itemResult.actual < item.minimum;

        if (itemResult.belowMinimum && !hasFailure) {
            hasFailure = true;
            result.reason = FailureReason::kStorageBufferRangeTooSmall;
            result.message = "requested/min 裁剪后低于最低要求";
        }

        result.results.push_back(itemResult);

        if (logSink.IsEnabled()) {
            std::ostringstream oss;
            oss << "clamp.item name=" << itemResult.name
                << " requested=" << itemResult.requested
                << " min=" << itemResult.minimum
                << " maxAllowed=" << itemResult.maxAllowed
                << " actual=" << itemResult.actual
                << " clamped=" << (itemResult.clamped ? 1 : 0)
                << " belowMin=" << (itemResult.belowMinimum ? 1 : 0);
            logSink.Info(oss.str());
        }
    }

    if (!hasFailure) {
        result.supported = true;
        result.reason = FailureReason::kNone;
        result.message = "requested/min 裁剪完成";
    }

    return result;
}

}  // namespace render_core
