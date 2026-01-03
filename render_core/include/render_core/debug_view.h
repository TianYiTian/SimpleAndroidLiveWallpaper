#pragma once

namespace render_core {

/**
 * 调试视图模式枚举。
 * 用于在渲染管线的不同阶段进行可视化调试。
 */
enum class DebugView {
    kFinal = 0,       // 最终合成输出
    kColor = 1,       // Color Pass 原始输出
    kBrightness = 2,  // Brightness 提取结果
    kBlur = 3,        // Blur 模糊结果
    kComposite = 4    // Composite 合成结果（含 Bloom）
};

inline const char* DebugViewToString(DebugView view) {
    switch (view) {
        case DebugView::kColor:
            return "COLOR";
        case DebugView::kBrightness:
            return "BRIGHTNESS";
        case DebugView::kBlur:
            return "BLUR";
        case DebugView::kComposite:
            return "COMPOSITE";
        case DebugView::kFinal:
        default:
            return "FINAL";
    }
}

inline DebugView ClampDebugView(int mode) {
    switch (mode) {
        case 1:
            return DebugView::kColor;
        case 2:
            return DebugView::kBrightness;
        case 3:
            return DebugView::kBlur;
        case 4:
            return DebugView::kComposite;
        case 0:
        default:
            return DebugView::kFinal;
    }
}

}  // namespace render_core
