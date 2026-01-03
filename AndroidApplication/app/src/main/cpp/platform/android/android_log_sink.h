#pragma once

#include "render_core/log_sink.h"

namespace render_core {

/**
 * 创建 Android Logcat 日志输出器。
 *
 * 注意：tag 必须具有静态生命周期（例如字符串字面量）。
 */
LogSink CreateAndroidLogSink(const char* tag);

}  // namespace render_core
