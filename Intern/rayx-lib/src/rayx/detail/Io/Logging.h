/**
 *  @file
 *  @brief rayx's log: where its messages go, which ones are written, and the two macros to write them.
 *
 *  There are two kinds of message. Warnings tell the user something they would want to act on, and
 *  are on by default. Verbose messages tell a developer what rayx is doing, and are off by default.
 *  An application can write to the same log with RAYX_WARN and RAYX_VERB, and its messages then go
 *  to the same destination and obey the same switches as rayx's own.
 */

#pragma once

#include <ostream>
#include <sstream>
#include <string_view>

#include "rayx/detail/BuildConfig.h"

//////////////////////////////////////////////////////////////
// configuration
//////////////////////////////////////////////////////////////

namespace rayx {

/**
 *  Sends the log somewhere other than std::cout, or nowhere at all:
 *
 *      rayx::setLogStream(&std::cerr);  // keep stdout free for your program's own output
 *      rayx::setLogStream(&logFile);
 *      rayx::setLogStream(nullptr);     // silence the log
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
 *  Turns verbose messages on, or back off; they are off by default.
 *
 *  Verbose messages describe what rayx is doing internally. They are chatty, their wording is not
 *  stable, and they are meant for a developer diagnosing a problem. Warnings are the ones worth
 *  reacting to, see setLogWarningsEnabled. The two switches are independent.
 */
void RAYX_API setLogVerboseEnabled(bool enabled);

/// whether verbose messages are currently written
bool RAYX_API logVerboseEnabled();

/**
 *  Turns warnings off, or back on; they are on by default.
 *
 *  A warning means the call produced a usable result but you would likely want to change your input
 *  or expectations because of it, so turning them off hides exactly that. Do it when you surface the
 *  same information another way, or when a batch run repeats a warning you already know about.
 *  The two switches are independent.
 */
void RAYX_API setLogWarningsEnabled(bool enabled);

/// whether warnings are currently written
bool RAYX_API logWarningsEnabled();

}  // namespace rayx

//////////////////////////////////////////////////////////////
// writing
//////////////////////////////////////////////////////////////

/**
 *  A verbose message, for diagnosing:
 *
 *      RAYX_VERB << "fetched " << count << " devices, best is " << type;
 *
 *  Streams anything with an operator<<(std::ostream&, const T&). The message is written as one line
 *  at the end of the statement, and it is built on a stream of its own, so manipulators such as
 *  std::setprecision apply to it alone and never disturb the state of std::cout.
 *
 *  While verbose is off, nothing behind the macro happens: no stream, no formatting, and not even
 *  the arguments are evaluated, so an expensive message costs one relaxed atomic load. No guard of
 *  your own needed, not even for RAYX_VERB << serialize(beamline).
 *
 *  The macro is a statement that behaves like a function call anywhere, which is why it is a one-shot
 *  loop and not an if. A bare if would swallow an else that follows it: `if (x) RAYX_VERB << "a";
 *  else b();` would bind b() to the macro's if. An if with an else of its own, `if (!on) {} else`,
 *  binds correctly but makes gcc and clang warn -Wdangling-else at every `if (c) RAYX_VERB << ...;`.
 *  The loop does neither.
 */
#define RAYX_VERB \
    for (bool rayxLogOnce = ::rayx::logVerboseEnabled(); rayxLogOnce; rayxLogOnce = false) ::rayx::detail::verbose()

/**
 *  A warning, about something the user would want to change their input or expectations because of:
 *
 *      RAYX_WARN << "no gpu device was found, falling back to " << DeviceType::CpuParallel;
 *
 *  Written while warnings are on, which is the default, and otherwise skipped exactly like
 *  RAYX_VERB, arguments included. Everything said about RAYX_VERB applies.
 *
 *  A warning means the call still produced a usable result; if it cannot, throw instead, see
 *  Error.h. A problem found once per ray belongs in the ray's attributes, not here: count the
 *  outcomes and warn once with the total.
 */
#define RAYX_WARN \
    for (bool rayxLogOnce = ::rayx::logWarningsEnabled(); rayxLogOnce; rayxLogOnce = false) ::rayx::detail::warn()

//////////////////////////////////////////////////////////////
// what the macros expand to -- name them only through the macros
//////////////////////////////////////////////////////////////

namespace rayx::detail {

/**
 *  How a message is labelled in the output. There is no error level, because a failure is an
 *  exception instead, see Error.h. There is no info level either: a message is a warning only if a
 *  user would change their input or expectations because of it, and anything else is diagnosis,
 *  which is what verbose is for.
 */
enum class LogLevel {
    Verbose,  ///< diagnosis; written while setLogVerboseEnabled(true)
    Warning,  ///< the user would want to know; written unless setLogWarningsEnabled(false)
};

/**
 *  Writes one whole line to the current destination, or drops it if there is none.
 *
 *  Never throws, so that a message can be written from a destructor. When writing fails -- the
 *  destination throws, or ends up in a failed state that would swallow every later message -- a
 *  single notice goes to stderr, once per process, and the message is lost.
 */
void RAYX_API emitLogMessage(LogLevel level, std::string_view message) noexcept;

/**
 *  One message under construction. It writes itself when the temporary dies at the end of the
 *  statement, unconditionally: deciding whether to write at all is the macros' job, which is why
 *  this is reached only through them.
 */
class LogMsg {
  public:
    explicit LogMsg(LogLevel level) : m_level(level) {}

    LogMsg(const LogMsg&)            = delete;
    LogMsg& operator=(const LogMsg&) = delete;

    // view() hands out the buffer without copying, so nothing here can throw before emitLogMessage
    ~LogMsg() { emitLogMessage(m_level, m_stream.view()); }

    template <typename T>
    LogMsg& operator<<(const T& value) {
        m_stream << value;
        return *this;
    }

  private:
    LogLevel m_level;
    std::ostringstream m_stream;
};

/// a verbose message; reached only through RAYX_VERB, which has already checked logVerboseEnabled()
inline LogMsg verbose() { return LogMsg(LogLevel::Verbose); }

/// a warning; reached only through RAYX_WARN, which has already checked logWarningsEnabled()
inline LogMsg warn() { return LogMsg(LogLevel::Warning); }

}  // namespace rayx::detail
