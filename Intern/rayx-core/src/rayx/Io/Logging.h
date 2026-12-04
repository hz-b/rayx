#pragma once

#include <optional>
#include <ostream>
#include <sstream>
#include <string>

#include "rayx/BuildConfig.h"

//////////////////////////////////////////////////////////////
// configuration -- this is all a user of rayx touches
//////////////////////////////////////////////////////////////

namespace rayx {

/**
 *  Sends rayx's diagnostics somewhere other than std::cout, or nowhere at all:
 *
 *      rayx::setLogStream(&std::cerr);  // keep stdout free for your program's own output
 *      rayx::setLogStream(&logFile);
 *      rayx::setLogStream(nullptr);     // silence rayx
 *
 *  A gui can route messages into a panel by passing an std::ostream built on its own std::streambuf.
 *
 *  The stream has to outlive the last message written to it, so set the destination back to nullptr
 *  before destroying one. Safe to call while other threads are tracing.
 *
 *  The default destination is std::cout.
 */
void RAYX_API setLogStream(std::ostream* stream);

/**
 *  Turns on rayx's verbose diagnostics, which are off by default.
 *
 *  Verbose messages describe what rayx is doing internally. They are chatty, their wording is not
 *  stable, and they are meant for a rayx developer diagnosing a problem with you. Warnings are the
 *  ones worth reacting to, see setWarnings.
 */
void RAYX_API setVerbose(bool enabled);

/// whether verbose diagnostics are currently on
bool RAYX_API verboseEnabled();

/**
 *  Turns rayx's warnings off, or back on; they are on by default.
 *
 *  A warning means rayx produced a usable result but you would likely want to change your input or
 *  expectations because of it, so turning them off hides exactly that. Do it when you surface the
 *  same information another way, or when a batch run repeats a warning you already know about.
 *  Independent of setVerbose.
 */
void RAYX_API setWarnings(bool enabled);

/// whether warnings are currently on
bool RAYX_API warningsEnabled();

}  // namespace rayx

//////////////////////////////////////////////////////////////
// writing -- internal to rayx
//////////////////////////////////////////////////////////////

namespace rayx::detail {

/**
 *  How a message is labelled in the output. There is no error level, because a failure is an
 *  exception instead, see Error.h. There is no info level either: a message is a warning only if a
 *  user would change their input or expectations because of it, and anything else rayx has to say
 *  is diagnosis, which is what verbose is for.
 */
enum class LogLevel {
    Verbose,  ///< diagnosis, for us; off unless the application called setVerbose(true)
    Warning,  ///< the user would want to know; on unless the application called setWarnings(false)
};

/// writes one whole line to the current destination, or drops it if there is none
void RAYX_API emitLogMessage(LogLevel level, const std::string& message);

/**
 *  The return value of verbose() and warn(). Never named at a call site: stream into the call and
 *  let the temporary die at the end of the statement, which is when the message is written.
 *
 *  The message is built on this object's own stream, so manipulators apply to it alone and logging
 *  never disturbs the state of the application's std::cout:
 *
 *      verbose() << "angle " << std::fixed << std::setprecision(4) << angle << " rad";
 */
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

    /**
     *  Streams in anything with an operator<<(std::ostream&, const T&), which for a rayx type lives
     *  next to that type. An inactive message does not even create its stream, so this is a single
     *  branch while verbose is off.
     */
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

/// The message itself; write messages through RAYX_VERB, which skips the call while verbose is off.
inline LogMsg verbose() { return LogMsg(LogLevel::Verbose, verboseEnabled()); }

/// The message itself; write messages through RAYX_WARN, which skips the call while warnings are off.
inline LogMsg warn() { return LogMsg(LogLevel::Warning, warningsEnabled()); }

}  // namespace rayx::detail

//////////////////////////////////////////////////////////////
// the two macros to write with
//////////////////////////////////////////////////////////////

/**
 *  Diagnosis, for us:
 *
 *      RAYX_VERB << "fetched " << count << " devices, best is " << type;
 *
 *  While verbose is off, nothing behind the macro happens: no stream, no formatting, and not even
 *  the arguments are evaluated, so an expensive message costs one relaxed atomic load. No guard of
 *  your own needed, not even for RAYX_VERB << serialize(beamline).
 *
 *  The one-shot loop is what makes the macro a statement that behaves like a function call
 *  anywhere: it writes at most once, it cannot swallow an else -- `if (x) RAYX_VERB << "a"; else
 *  b();` still binds b() to `if (x)` -- and unlike an if/else expansion it warns nowhere.
 */
#define RAYX_VERB \
    for (bool rayxLogOnce = ::rayx::verboseEnabled(); rayxLogOnce; rayxLogOnce = false) ::rayx::detail::verbose()

/**
 *  Something the user would want to change their input or expectations because of:
 *
 *      RAYX_WARN << "no gpu device was found, falling back to " << DeviceType::CpuParallel;
 *
 *  Written unless the application turned warnings off, and then skipped exactly like RAYX_VERB:
 *  the arguments are not evaluated. A warning means the call still produced a usable result; if it
 *  cannot, throw instead, see Error.h. A problem found once per ray belongs in the ray's attributes,
 *  not here: count the outcomes and warn once with the total.
 */
#define RAYX_WARN \
    for (bool rayxLogOnce = ::rayx::warningsEnabled(); rayxLogOnce; rayxLogOnce = false) ::rayx::detail::warn()
