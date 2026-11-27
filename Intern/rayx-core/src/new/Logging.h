#pragma once

#include <optional>
#include <ostream>
#include <sstream>
#include <string>

//////////////////////////////////////////////////////////////
// configuration -- this is all a user of rayx touches
//////////////////////////////////////////////////////////////

namespace rayx::api {

/// Sends rayx's diagnostics somewhere other than std::cout, or nowhere at all:
///
///     rayx::setLogStream(&std::cerr);  // keep stdout free for your program's own output
///     rayx::setLogStream(&logFile);
///     rayx::setLogStream(nullptr);     // silence rayx
///
/// A gui can route messages into a panel by passing an std::ostream built on its own std::streambuf.
///
/// The stream has to outlive the last message written to it, so set the destination back to nullptr
/// before destroying one. Safe to call while other threads are tracing.
void RAYX_API setLogStream(std::ostream* stream);

/// Turns on rayx's verbose diagnostics, which are off by default.
///
/// Verbose messages describe what rayx is doing internally. They are chatty, their wording is not
/// stable, and they are meant for a rayx developer diagnosing a problem with you. Warnings are
/// always on and are the ones worth reacting to.
void RAYX_API setVerbose(bool enabled);

/// whether verbose diagnostics are currently on
bool RAYX_API verboseEnabled();

}  // namespace rayx::api

//////////////////////////////////////////////////////////////
// writing -- internal to rayx
//////////////////////////////////////////////////////////////

namespace rayx::detail {

/// How a message is labelled in the output. There is no error level, because a failure is an
/// exception instead, see Error.h. There is no info level either: a message is a warning only if a
/// user would change their input or expectations because of it, and anything else rayx has to say
/// is diagnosis, which is what verbose is for.
enum class LogLevel {
    Verbose,  ///< diagnosis, for us; off unless the application called setVerbose(true)
    Warning,  ///< the user would want to know; always on
};

/// writes one whole line to the current destination, or drops it if there is none
void RAYX_API emitLogMessage(LogLevel level, const std::string& message);

/// The return value of verbose() and warn(). Never named at a call site: stream into the call and
/// let the temporary die at the end of the statement, which is when the message is written.
///
/// The message is built on this object's own stream, so manipulators apply to it alone and logging
/// never disturbs the state of the application's std::cout:
///
///     verbose() << "angle " << std::fixed << std::setprecision(4) << angle << " rad";
class LogMsg {
  public:
    LogMsg(LogLevel level, bool active) : m_level(level), m_active(active) {}

    LogMsg(const LogMsg&)            = delete;
    LogMsg& operator=(const LogMsg&) = delete;

    ~LogMsg() {
        if (!m_stream) return;
        try {
            emitLogMessage(m_level, m_stream->str());
        } catch (...) {  // a destructor that reports must never take the process with it
        }
    }

    /// Streams in anything with an operator<<(std::ostream&, const T&), which for a rayx type lives
    /// next to that type. An inactive message does not even create its stream, so this is a single
    /// branch while verbose is off.
    template <typename T>
    LogMsg& operator<<(const T& value) {
        if (!m_active) return *this;
        if (!m_stream) m_stream.emplace();
        *m_stream << value;
        return *this;
    }

  private:
    LogLevel m_level;
    bool m_active;
    std::optional<std::ostringstream> m_stream;
};

/// Diagnosis, for us. Formats nothing while verbose is off:
///
///     verbose() << "fetched " << count << " devices, best is " << type;
///
/// The arguments are still evaluated, because that is how function arguments work, so an expensive
/// one needs a guard at the one call site that has it:
///
///     if (api::verboseEnabled()) verbose() << serialize(beamline);
inline LogMsg verbose() { return LogMsg(LogLevel::Verbose, api::verboseEnabled()); }

/// Something the user would want to change their input or expectations because of:
///
///     warn() << "no gpu device was found, falling back to " << DeviceType::CpuParallel;
///
/// A warning means the call still produced a usable result. If it cannot, throw instead, see
/// Error.h. A problem found once per ray belongs in the ray's attributes, not here: count the
/// outcomes and warn once with the total.
inline LogMsg warn() { return LogMsg(LogLevel::Warning, true); }

}  // namespace rayx::detail
