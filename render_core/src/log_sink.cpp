#include "render_core/log_sink.h"

namespace render_core {

LogSink::LogSink(LogCallback callback, void* userData) : callback_(callback), userData_(userData) {}

void LogSink::Log(LogLevel level, const char* message) const {
    if (callback_ == nullptr || message == nullptr) {
        return;
    }
    callback_(level, message, userData_);
}

void LogSink::Log(LogLevel level, const std::string& message) const {
    Log(level, message.c_str());
}

void LogSink::Debug(const std::string& message) const {
    Log(LogLevel::kDebug, message);
}

void LogSink::Info(const std::string& message) const {
    Log(LogLevel::kInfo, message);
}

void LogSink::Warn(const std::string& message) const {
    Log(LogLevel::kWarn, message);
}

void LogSink::Error(const std::string& message) const {
    Log(LogLevel::kError, message);
}

bool LogSink::IsEnabled() const {
    return callback_ != nullptr;
}

LogSink CreateNullLogSink() {
    return LogSink();
}

}  // namespace render_core
