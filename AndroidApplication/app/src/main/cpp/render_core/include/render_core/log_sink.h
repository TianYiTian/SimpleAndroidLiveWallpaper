#pragma once

#include <string>

namespace render_core {

/**
 * Render Core 日志级别。
 */
enum class LogLevel {
    kDebug,
    kInfo,
    kWarn,
    kError,
};

/**
 * Render Core 日志回调。
 *
 * @param level 日志级别
 * @param message 日志内容（UTF-8，且不为 null）
 * @param userData 用户透传指针
 */
using LogCallback = void (*)(LogLevel level, const char* message, void* userData);

/**
 * Render Core 日志输出器。
 *
 * 说明：Render Core 只依赖该接口，不直接依赖平台日志实现。
 */
class LogSink {
public:
    LogSink() = default;
    LogSink(LogCallback callback, void* userData);

    void Log(LogLevel level, const char* message) const;
    void Log(LogLevel level, const std::string& message) const;

    void Debug(const std::string& message) const;
    void Info(const std::string& message) const;
    void Warn(const std::string& message) const;
    void Error(const std::string& message) const;

    bool IsEnabled() const;

private:
    LogCallback callback_ = nullptr;
    void* userData_ = nullptr;
};

/**
 * 创建一个空日志输出器（不做任何输出）。
 */
LogSink CreateNullLogSink();

}  // namespace render_core
