/// @file
/// Internal: logging in one format everywhere, a line per message, to standard
/// error or to a sink of the program's choosing.
///
///   2026-11-01T12:34:56.789Z INFO  [zones]      filled 12 zones
///
/// Each line gives the time the message was logged (UTC, to the millisecond),
/// its level and the component that logged it, each padded so that the
/// messages line up (unless a component's name is over ten characters long),
/// and the message.  On a terminal the time, level and component are
/// coloured.
#pragma once

#include <cstdio>
#include <chrono>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace qicad::detail {

    namespace logging {

        /// How much a message matters, least first.
        enum class Level {
            Trace,    ///< Step-by-step detail, for following what the code does.
            Debug,    ///< Detail that helps when looking into a problem.
            Info,     ///< Progress worth reporting ordinarily.
            Warning,  ///< Something unexpected that the program carries on past.
            Error,    ///< A failure.
            Off,      ///< Not a message's level: as the minimum level, silences the log.
        };

        /// The level's name: "trace", "debug", "info", "warning", "error" or "off".
        [[nodiscard]] std::string_view to_string(Level level) noexcept;

        /// The level that to_string() names `name`, in any case, or "warn" for
        /// Warning; none for any other name.
        [[nodiscard]] std::optional<Level> parseLevel(std::string_view name) noexcept;

        /// When the standard-error log is coloured.
        enum class Colour {
            Automatic,  ///< When standard error is a terminal, NO_COLOR is unset or empty, and TERM is not "dumb".
            Always,     ///< Always, with ANSI escapes.
            Never,      ///< Never.
        };

        /// A message as logged.
        struct Record {
            Level level = Level::Info;
            /// The part of the program that logged it, or empty.
            std::string_view component;
            std::chrono::system_clock::time_point time;
            std::string_view message;
        };

        /// `record` as the log's lines, each ending in a newline, coloured with
        /// ANSI escapes if `colour`.  Each line of the message (less one final
        /// newline) is a line of the log, starting with the time, level and
        /// component, so that every line has the same form.  The component is
        /// bracketed and padded to 12 characters, or left blank when empty.
        [[nodiscard]] std::string format(const Record& record, bool colour);

        /// Receives every record at or above the minimum level, in place of
        /// standard error.  It is called for one record at a time, on the
        /// thread that logged it, and must not log itself.
        using Sink = std::function<void(const Record& record)>;

        /// The least level logged; Info unless set.
        [[nodiscard]] Level level() noexcept;

        /// Logs messages of `level` and above, or none with Level::Off.
        void setLevel(Level level) noexcept;

        /// Whether a message of `level` would be logged.
        [[nodiscard]] bool enabled(Level level) noexcept;

        /// Whether `stream` should be coloured, as Colour::Automatic decides it: it is
        /// a terminal, NO_COLOR is unset or empty, and TERM is not "dumb".
        [[nodiscard]] bool wantsColour(std::FILE* stream);

        /// Colours the standard-error log as `colour` says; Automatic unless set.
        void setColour(Colour colour) noexcept;

        /// Sends records to `sink`, or to standard error when it is empty (as
        /// it is unless set).
        void setSink(Sink sink);

        /// Logs `message` from `component` at `level`, timed now, if `level`
        /// is enabled.  Lines logged on several threads at once are never
        /// interleaved.
        void write(Level level, std::string_view component, std::string_view message);

    }  // namespace logging

    /// Logs the messages of one component of a program, formatted with
    /// std::format, to the log that detail::logging configures.  A message
    /// below the minimum level is not formatted.
    ///
    ///     const detail::Logger logger("zones");
    ///     logger.info("filled {} zones in {:.1f} ms", count, milliseconds);
    class Logger {
    public:
        /// A logger for the part of the library called `component`.
        explicit Logger(std::string component) : _component(std::move(component)) {}

        /// The component named on each line this logs.
        [[nodiscard]] const std::string& component() const noexcept { return _component; }

        /// Records a message at `level`, formatted only if some sink takes it.
        template <class... Args>
        void log(logging::Level level, std::format_string<Args...> format, Args&&... arguments) const {
            if (logging::enabled(level)) {
                logging::write(level, _component, std::format(format, std::forward<Args>(arguments)...));
            }
        }

        /// Records a message at Level::Trace.
        template <class... Args>
        void trace(std::format_string<Args...> format, Args&&... arguments) const {
            log(logging::Level::Trace, format, std::forward<Args>(arguments)...);
        }

        /// Records a message at Level::Debug.
        template <class... Args>
        void debug(std::format_string<Args...> format, Args&&... arguments) const {
            log(logging::Level::Debug, format, std::forward<Args>(arguments)...);
        }

        /// Records a message at Level::Info.
        template <class... Args>
        void info(std::format_string<Args...> format, Args&&... arguments) const {
            log(logging::Level::Info, format, std::forward<Args>(arguments)...);
        }

        /// Records a message at Level::Warning.
        template <class... Args>
        void warning(std::format_string<Args...> format, Args&&... arguments) const {
            log(logging::Level::Warning, format, std::forward<Args>(arguments)...);
        }

        /// Records a message at Level::Error.
        template <class... Args>
        void error(std::format_string<Args...> format, Args&&... arguments) const {
            log(logging::Level::Error, format, std::forward<Args>(arguments)...);
        }

    private:
        std::string _component;
    };

}  // namespace qicad::detail
