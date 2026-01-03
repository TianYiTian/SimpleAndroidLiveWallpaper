#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "render_core/capabilities_probe.h"
#include "render_core/capability_contract.h"
#include "render_core/log_sink.h"

namespace render_core {

/**
 * 单项裁剪请求。
 */
struct ClampItem {
    std::string name;
    uint32_t requested = 0;
    uint32_t minimum = 0;
    uint32_t targetProfileMax = 0;
    uint32_t strideBytes = 0;
};

/**
 * 单项裁剪结果。
 */
struct ClampItemResult {
    std::string name;
    uint32_t requested = 0;
    uint32_t minimum = 0;
    uint32_t maxAllowed = 0;
    uint32_t actual = 0;
    bool clamped = false;
    bool belowMinimum = false;
};

/**
 * 裁剪请求集合。
 */
struct ClampRequest {
    std::vector<ClampItem> items;
    float safetyFactor = 0.5f;
};

/**
 * 裁剪结果集合。
 */
struct ClampResult {
    bool supported = false;
    FailureReason reason = FailureReason::kUnknown;
    std::string message;
    std::vector<ClampItemResult> results;
};

/**
 * 执行 requested/min 裁剪。
 */
ClampResult ApplyClamp(
    const ClampRequest& request,
    const CapabilitiesSnapshot& snapshot,
    const ContractDecision& decision,
    const LogSink& logSink
);

}  // namespace render_core
