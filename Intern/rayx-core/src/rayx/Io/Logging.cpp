#include "rayx/Io/Logging.h"

#include <atomic>
#include <cstdio>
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

/// tells stderr once per process that the log destination failed. stderr rather than std::cerr, which may be that very destination
void reportLogFailure() noexcept {
    static std::atomic<bool> reported{false};
    if (reported.exchange(true)) return;
    std::fputs("rayx: writing to the log stream failed, later messages may be lost\n", stderr);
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

void emitLogMessage(LogLevel level, std::string_view message) noexcept {
    try {
        const auto lock = std::lock_guard(logMutex());
        auto* out       = logStream();
        if (!out) return;
        *out << "[" << label(level) << "] " << message << "\n";
        // a failed stream ignores every later write without a word, so this is worth reporting too.
        // its state belongs to the application, so it is left as it is.
        if (out->fail()) reportLogFailure();
    } catch (...) {
        reportLogFailure();
    }
}

}  // namespace detail

}  // namespace rayx
