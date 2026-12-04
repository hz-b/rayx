#include "rayx/Io/Logging.h"

#include <atomic>
#include <iostream>
#include <mutex>

namespace rayx {

namespace {

/**
 *  Process wide, because a log destination is a property of the application rather than of a
 *  beamline or a tracer. The mutex is held across the write, which is what makes every message
 *  arrive as one whole line even when several threads trace at once.
 */
std::mutex& logMutex() {
    static std::mutex mutex;
    return mutex;
}

std::ostream*& logStream() {
    static std::ostream* stream = &std::cout;
    return stream;
}

std::atomic<bool>& verboseFlag() {
    static std::atomic<bool> flag{false};
    return flag;
}

std::atomic<bool>& warningsFlag() {
    static std::atomic<bool> flag{true};
    return flag;
}

const char* label(detail::LogLevel level) {
    switch (level) {
        case detail::LogLevel::Verbose:
            return "verb";
        case detail::LogLevel::Warning:
            return "warn";
    }
    return "?";
}

}  // namespace

void setLogStream(std::ostream* stream) {
    const auto lock = std::lock_guard(logMutex());
    logStream()     = stream;
}

void setLogVerboseEnabled(bool enabled) { verboseFlag().store(enabled, std::memory_order_relaxed); }

bool logVerboseEnabled() { return verboseFlag().load(std::memory_order_relaxed); }

void setLogWarningsEnabled(bool enabled) { warningsFlag().store(enabled, std::memory_order_relaxed); }

bool logWarningsEnabled() { return warningsFlag().load(std::memory_order_relaxed); }

namespace detail {

void emitLogMessage(LogLevel level, const std::string& message) {
    const auto lock = std::lock_guard(logMutex());
    if (auto* out = logStream()) *out << "[" << label(level) << "] " << message << "\n";
}

}  // namespace detail

}  // namespace rayx
