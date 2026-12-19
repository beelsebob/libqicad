/// @file
/// The log's format, configuration and output.
#include "Detail/Logger.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace qicad::detail {

    namespace {

        std::atomic<logging::Level> minimumLevel{logging::Level::Info};
        std::atomic<logging::Colour> colourSetting{logging::Colour::Automatic};

        /// Guards the sink, and serialises output so that lines never interleave.
        std::mutex outputMutex;
        logging::Sink sink;

        constexpr std::string_view reset = "\x1b[0m";
        constexpr std::string_view timeColour = "\x1b[2m";        ///< dim
        constexpr std::string_view componentColour = "\x1b[36m";  ///< cyan

        /// The width the level's label is padded to: that of the longest.
        constexpr std::size_t labelWidth = 5;

        /// The least width of the bracketed component, so that the messages of
        /// components named in up to ten characters line up.
        constexpr std::size_t componentWidth = 12;

        /// How a level is shown: its label, and the escape code of its colour.
        struct LevelStyle {
            std::string_view label;
            std::string_view colour;
        };

        LevelStyle levelStyle(logging::Level level) noexcept {
            switch (level) {
                case logging::Level::Trace:
                    return {"TRACE", "\x1b[90m"};  // grey
                case logging::Level::Debug:
                    return {"DEBUG", "\x1b[34m"};  // blue
                case logging::Level::Info:
                    return {"INFO", "\x1b[32m"};  // green
                case logging::Level::Warning:
                    return {"WARN", "\x1b[33m"};  // yellow
                case logging::Level::Error:
                    return {"ERROR", "\x1b[1;31m"};  // bold red
                case logging::Level::Off:
                    return {"OFF", ""};
            }
            return {"", ""};
        }

        void appendColoured(std::string& out, std::string_view text, std::string_view colour, bool coloured) {
            if (coloured && !colour.empty() && !text.empty()) {
                out += colour;
                out += text;
                out += reset;
            } else {
                out += text;
            }
        }

        /// logging::wantsColour(stderr), worked out once, on first use.
        bool standardErrorWantsColour() {
            static const bool wantsColour = logging::wantsColour(stderr);
            return wantsColour;
        }

        bool colourStandardError() {
            switch (colourSetting.load(std::memory_order_relaxed)) {
                case logging::Colour::Always:
                    return true;
                case logging::Colour::Never:
                    return false;
                case logging::Colour::Automatic:
                    break;
            }
            return standardErrorWantsColour();
        }

    }  // namespace

    std::string_view logging::to_string(Level level) noexcept {
        switch (level) {
            case Level::Trace:
                return "trace";
            case Level::Debug:
                return "debug";
            case Level::Info:
                return "info";
            case Level::Warning:
                return "warning";
            case Level::Error:
                return "error";
            case Level::Off:
                return "off";
        }
        return "";
    }

    std::optional<logging::Level> logging::parseLevel(std::string_view name) noexcept {
        std::string lower(name);
        std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lower == "warn") {
            return Level::Warning;
        }
        for (const Level level : {Level::Trace, Level::Debug, Level::Info, Level::Warning, Level::Error, Level::Off}) {
            if (lower == to_string(level)) {
                return level;
            }
        }
        return std::nullopt;
    }

    std::string logging::format(const Record& record, bool colour) {
        const LevelStyle style = levelStyle(record.level);
        std::string header;
        appendColoured(header, std::format("{:%FT%T}Z", std::chrono::floor<std::chrono::milliseconds>(record.time)), timeColour, colour);
        header += ' ';
        appendColoured(header, style.label, style.colour, colour);
        header.append(labelWidth - std::min(labelWidth, style.label.size()), ' ');
        header += ' ';
        const std::string component = record.component.empty() ? std::string() : std::format("[{}]", record.component);
        appendColoured(header, component, componentColour, colour);
        header.append(componentWidth - std::min(componentWidth, component.size()), ' ');
        // A line with no message ends where the header's last field does.
        const std::string_view bareHeader = std::string_view(header).substr(0, header.find_last_not_of(' ') + 1);

        std::string_view message = record.message;
        if (message.ends_with('\n')) {
            message.remove_suffix(1);
        }
        std::string out;
        for (std::size_t start = 0;;) {
            const std::size_t end = std::min(message.find('\n', start), message.size());
            const std::string_view line = message.substr(start, end - start);
            if (line.empty()) {
                out += bareHeader;
            } else {
                out += header;
                out += ' ';
                out += line;
            }
            out += '\n';
            if (end == message.size()) {
                break;
            }
            start = end + 1;
        }
        return out;
    }

    logging::Level logging::level() noexcept { return minimumLevel.load(std::memory_order_relaxed); }

    void logging::setLevel(Level level) noexcept { minimumLevel.store(level, std::memory_order_relaxed); }

    bool logging::enabled(Level level) noexcept { return level != Level::Off && level >= logging::level(); }

    bool logging::wantsColour(std::FILE* stream) {
        const char* noColour = std::getenv("NO_COLOR");
        if (noColour && *noColour) {
            return false;
        }
        const char* terminal = std::getenv("TERM");
        if (terminal && std::string_view(terminal) == "dumb") {
            return false;
        }
#ifdef _WIN32
        return _isatty(_fileno(stream)) != 0;
#else
        return isatty(fileno(stream)) != 0;
#endif
    }

    void logging::setColour(Colour colour) noexcept { colourSetting.store(colour, std::memory_order_relaxed); }

    void logging::setSink(Sink newSink) {
        const std::scoped_lock lock(outputMutex);
        sink = std::move(newSink);
    }

    void logging::write(Level level, std::string_view component, std::string_view message) {
        if (!enabled(level)) {
            return;
        }
        // Timed under the lock, so that the lines come out in the order of their times.
        const std::scoped_lock lock(outputMutex);
        const Record record{level, component, std::chrono::system_clock::now(), message};
        if (sink) {
            sink(record);
            return;
        }
        const std::string lines = format(record, colourStandardError());
        std::fwrite(lines.data(), 1, lines.size(), stderr);
        std::fflush(stderr);
    }

}  // namespace qicad::detail
