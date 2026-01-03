#include "platform/android/android_log_sink.h"

#include <android/log.h>

namespace render_core {

namespace {

int ToAndroidPriority(LogLevel level) {
    switch (level) {
        case LogLevel::kDebug:
            return ANDROID_LOG_DEBUG;
        case LogLevel::kInfo:
            return ANDROID_LOG_INFO;
        case LogLevel::kWarn:
            return ANDROID_LOG_WARN;
        case LogLevel::kError:
            return ANDROID_LOG_ERROR;
        default:
            return ANDROID_LOG_INFO;
    }
}

void AndroidLogCallback(LogLevel level, const char* message, void* userData) {
    const char* tag = userData != nullptr ? static_cast<const char*>(userData) : "RenderCore";
    __android_log_print(ToAndroidPriority(level), tag, "%s", message);
}

}  // namespace

LogSink CreateAndroidLogSink(const char* tag) {
    const char* safeTag = (tag != nullptr && tag[0] != '\0') ? tag : "RenderCore";
    return LogSink(AndroidLogCallback, const_cast<char*>(safeTag));
}

}  // namespace render_core
