#pragma once

#include <concepts>
#include <exception>
#include <source_location>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include "rayx/detail/BuildConfig.h"

namespace rayx::detail {

/// the basename of a source file path; the leading directories are the build machine's business
inline std::string_view errorFileName(const std::source_location& location) {
    const auto path = std::string_view(location.file_name());
    return path.substr(path.find_last_of("/\\") + 1);
}

}  // namespace rayx::detail

namespace rayx {

/**
 *  Base of every exception thrown out of rayx.
 *
 *      try {
 *          tracer.trace(beamline);
 *      } catch (const rayx::Error& error) {
 *          std::cerr << error.what() << '\n';
 *      }
 *
 *  Catch a derived type instead when you want to react differently: InvalidInputError means the
 *  beamline you handed in is at fault, UnimplementedError that rayx cannot do this yet, and
 *  InternalError that rayx is at fault. There is no error code to switch on, because the type is
 *  the code.
 *
 *  rayx never catches its own exceptions, so an exception reaching you always means the call it came
 *  from produced nothing. A problem rayx could work around is a warning instead, see Logging.h.
 */
class RAYX_API Error : public std::exception {
  public:
    Error() = default;

    Error(const Error& other) : m_what(other.m_what) { m_stream.copyfmt(other.m_stream); }
    Error(Error&& other) : m_what(std::move(other.m_what)) { m_stream.copyfmt(other.m_stream); }

    const char* what() const noexcept override { return m_what.c_str(); }  // must be noexcept because std::exception::what() is

    template <typename T>
    void append(const T& value) {
        m_stream.str({});  // the stream never holds the message, only how to format it
        m_stream << value;
        m_what += m_stream.view();
    }

  private:
    std::ostringstream m_stream;  // formatting state only: flags, precision, width, fill, locale
    std::string m_what;
};

/**
 *  Builds an exception's message at the throw site. The derived type is returned unchanged, so the
 *  throw is not sliced and `catch (const UnknownElementError&)` still works:
 *
 *      throw UnknownElementError() << "unknown element type " << type << " for element " << name;
 *
 *  Any type with an operator<<(std::ostream&, const T&) can be streamed in.
 */
template <typename E, typename T>
    requires std::derived_from<std::remove_cvref_t<E>, Error>
E&& operator<<(E&& error, const T& value) {
    error.append(value);
    return std::forward<E>(error);
}

/**
 *  The beamline, file or parameter handed to rayx is not usable, and the message says what is wrong
 *  with it. Show that message to whoever wrote the input; it is the one who can fix it. rayx's own
 *  source location is deliberately not part of it, because it would not help them.
 *
 *  Derive to let callers react to one specific cause, and give the type the data they would need:
 *
 *      struct MalformedRmlError : InvalidInputError {
 *          MalformedRmlError(std::string file, int line) : rmlFile(std::move(file)), rmlLine(line) {}
 *          std::string rmlFile;
 *          int rmlLine;
 *      };
 */
struct RAYX_API InvalidInputError : Error {};

/**
 *  A code path that rayx does not have yet. Neither your input nor rayx is at fault, so there is
 *  nothing to fix on either side: this version simply cannot serve the call.
 *
 *      throw UnimplementedError() << "non-sequential tracing";  // "not implemented yet: non-sequential tracing"
 *
 *  Name the feature that is missing, and the way around it where there is one. Always prefer this
 *  over a stub that returns something: a wrong result is worse than a refused call.
 */
struct RAYX_API UnimplementedError : Error {
    UnimplementedError() { *this << "not implemented yet: "; }
};

/**
 *  An invariant inside rayx broke. This is a bug in rayx and not a problem with your input, so
 *  what() carries the source location and the whole message is worth pasting into a bug report:
 *
 *      [rayx bug at Material.cpp:88] material table has 0 entries after loading
 *
 *  When deriving, write the constructor out rather than inheriting it: the default argument of an
 *  inherited constructor is evaluated at the using-declaration, which would freeze the location at
 *  your struct definition instead of the throw site.
 */
class RAYX_API InternalError : public Error {
  public:
    explicit InternalError(std::source_location location = std::source_location::current()) : m_location(location) {
        *this << "[rayx bug at " << rayx::detail::errorFileName(location) << ":" << location.line() << "] ";
    }

    /// where in rayx's source the error was thrown
    const std::source_location& where() const noexcept { return m_location; }

  private:
    std::source_location m_location;
};

}  // namespace rayx
