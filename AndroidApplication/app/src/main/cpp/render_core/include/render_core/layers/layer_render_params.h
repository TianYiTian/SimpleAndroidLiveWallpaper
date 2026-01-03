#pragma once

#include <array>
#include <cstdint>

namespace render_core {

/**
 * 图层渲染参数。
 *
 * 由平台层/渲染器在每帧构建，用于驱动图层的变换与视差。
 */
struct LayerRenderParams {
    // 投影矩阵（列主序，4x4），默认为单位矩阵
    std::array<float, 16> projectionMatrix{
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };

    // 视差偏移
    float offsetX = 0.0f;
    float offsetY = 0.0f;

    // 旋转角度（度）
    float rotationAngle = 0.0f;

    // 旋转轴向量
    std::array<float, 3> rotationAxis{0.0f, 0.0f, 1.0f};

    // 当前帧索引（用于多帧资源轮转）
    uint32_t frameIndex = 0;
};

}  // namespace render_core
