/// @file
/// The library's logging.
#include <chrono>
#include <cstddef>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "Detail/Logger.hpp"
#include "TestFramework.hpp"

using qicad::detail::Logger;
using qicad::detail::logging::Level;
using qicad::detail::logging::Record;

namespace {

    using namespace std::chrono_literals;

    /// 2026-11-01T12:34:56.789Z.
    const std::chrono::system_clock::time_point testTime = std::chrono::sys_days{std::chrono::November / 1 / 2026} + 12h + 34min + 56s + 789ms;

    /// A record logged as given, its views copied.
    struct Captured {
        Level level;
        std::string component;
        std::chrono::system_clock::time_point time;
        std::string message;
    };

    /// Captures every record logged while it lives, at and above `level`,
    /// then puts the log back as it was found.
    class Capture {
    public:
        explicit Capture(Level level = Level::Trace) : _previousLevel(qicad::detail::logging::level()) {
            qicad::detail::logging::setLevel(level);
            qicad::detail::logging::setSink([this](const Record& record) {
                const std::scoped_lock lock(_mutex);
                _records.push_back(Captured{record.level, std::string(record.component), record.time, std::string(record.message)});
            });
        }
        Capture(const Capture&) = delete;
        Capture& operator=(const Capture&) = delete;
        ~Capture() {
            qicad::detail::logging::setSink({});
            qicad::detail::logging::setLevel(_previousLevel);
        }

        [[nodiscard]] std::vector<Captured> records() const {
            const std::scoped_lock lock(_mutex);
            return _records;
        }

    private:
        Level _previousLevel;
        mutable std::mutex _mutex;
        std::vector<Captured> _records;
    };

    std::string formatted(Level level, std::string_view component, std::string_view message, bool colour = false) {
        return qicad::detail::logging::format(Record{level, component, testTime, message}, colour);
    }

}  // namespace

TEST_CASE("logging::format gives the UTC time, the padded level, the padded component and the message") {
    CHECK_EQ(formatted(Level::Info, "zones", "filled 12 zones"), std::string("2026-11-01T12:34:56.789Z INFO  [zones]      filled 12 zones\n"));
    CHECK_EQ(formatted(Level::Trace, "zones", "x"), std::string("2026-11-01T12:34:56.789Z TRACE [zones]      x\n"));
    CHECK_EQ(formatted(Level::Debug, "zones", "x"), std::string("2026-11-01T12:34:56.789Z DEBUG [zones]      x\n"));
    CHECK_EQ(formatted(Level::Warning, "zones", "x"), std::string("2026-11-01T12:34:56.789Z WARN  [zones]      x\n"));
    CHECK_EQ(formatted(Level::Error, "zones", "x"), std::string("2026-11-01T12:34:56.789Z ERROR [zones]      x\n"));
}

TEST_CASE("logging::format pads the bracketed component to 12 characters, and no further") {
    CHECK_EQ(formatted(Level::Info, "0123456789", "x"), std::string("2026-11-01T12:34:56.789Z INFO  [0123456789] x\n"));
    CHECK_EQ(formatted(Level::Info, "component-name", "x"), std::string("2026-11-01T12:34:56.789Z INFO  [component-name] x\n"));
}

TEST_CASE("logging::format leaves an empty component's field blank") {
    CHECK_EQ(formatted(Level::Info, "", "started"), std::string("2026-11-01T12:34:56.789Z INFO               started\n"));
    CHECK_EQ(formatted(Level::Info, "", ""), std::string("2026-11-01T12:34:56.789Z INFO\n"));
}

TEST_CASE("logging::format lines up the messages of components named in up to ten characters") {
    const std::size_t column = formatted(Level::Info, "", "x").find('x');
    for (const std::string_view component : {"a", "read", "timing", "roundtrip", "0123456789"}) {
        CHECK_EQ(formatted(Level::Info, component, "x").find('x', column - 1), column);
    }
}

TEST_CASE("logging::format gives each line of a message the time, level and component") {
    CHECK_EQ(formatted(Level::Error, "read", "first\nsecond\n"),
             std::string("2026-11-01T12:34:56.789Z ERROR [read]       first\n"
                         "2026-11-01T12:34:56.789Z ERROR [read]       second\n"));
    CHECK_EQ(formatted(Level::Info, "read", "above\n\nbelow"),
             std::string("2026-11-01T12:34:56.789Z INFO  [read]       above\n"
                         "2026-11-01T12:34:56.789Z INFO  [read]\n"
                         "2026-11-01T12:34:56.789Z INFO  [read]       below\n"));
    CHECK_EQ(formatted(Level::Info, "read", ""), std::string("2026-11-01T12:34:56.789Z INFO  [read]\n"));
}

TEST_CASE("logging::format colours the time, level and component, padding outside the colour") {
    CHECK_EQ(formatted(Level::Info, "zones", "filled", true),
             std::string("\x1b[2m2026-11-01T12:34:56.789Z\x1b[0m \x1b[32mINFO\x1b[0m  \x1b[36m[zones]\x1b[0m      filled\n"));
    CHECK_EQ(formatted(Level::Error, "", "failed", true),
             std::string("\x1b[2m2026-11-01T12:34:56.789Z\x1b[0m \x1b[1;31mERROR\x1b[0m              failed\n"));
    CHECK(formatted(Level::Trace, "a", "b", true).find("\x1b[90mTRACE\x1b[0m") != std::string::npos);
    CHECK(formatted(Level::Debug, "a", "b", true).find("\x1b[34mDEBUG\x1b[0m") != std::string::npos);
    CHECK(formatted(Level::Warning, "a", "b", true).find("\x1b[33mWARN\x1b[0m") != std::string::npos);
}

TEST_CASE("logging::parseLevel reads to_string's names in any case, and warn") {
    for (const Level level : {Level::Trace, Level::Debug, Level::Info, Level::Warning, Level::Error, Level::Off}) {
        CHECK(qicad::detail::logging::parseLevel(qicad::detail::logging::to_string(level)) == level);
    }
    CHECK(qicad::detail::logging::parseLevel("WARN") == Level::Warning);
    CHECK(qicad::detail::logging::parseLevel("Debug") == Level::Debug);
    CHECK(qicad::detail::logging::parseLevel("verbose") == std::nullopt);
    CHECK(qicad::detail::logging::parseLevel("") == std::nullopt);
}

TEST_CASE("Logger formats its messages and logs them from its component, timed now") {
    const Capture capture;
    const Logger logger("zones");
    CHECK_EQ(logger.component(), std::string("zones"));
    const auto before = std::chrono::system_clock::now();
    logger.info("filled {} zones in {:.1f} ms", 12, 3.14159);
    const auto after = std::chrono::system_clock::now();

    const std::vector<Captured> records = capture.records();
    REQUIRE(records.size() == 1);
    CHECK(records[0].level == Level::Info);
    CHECK_EQ(records[0].component, std::string("zones"));
    CHECK_EQ(records[0].message, std::string("filled 12 zones in 3.1 ms"));
    CHECK(records[0].time >= before && records[0].time <= after);
}

TEST_CASE("Logger logs at each level") {
    const Capture capture;
    const Logger logger("levels");
    logger.trace("t");
    logger.debug("d");
    logger.info("i");
    logger.warning("w");
    logger.error("e");
    logger.log(Level::Warning, "{}", "l");

    const std::vector<Captured> records = capture.records();
    REQUIRE(records.size() == 6);
    const std::vector<Level> levels{Level::Trace, Level::Debug, Level::Info, Level::Warning, Level::Error, Level::Warning};
    for (std::size_t i = 0; i < records.size(); ++i) {
        CHECK(records[i].level == levels[i]);
    }
    CHECK_EQ(records[5].message, std::string("l"));
}

TEST_CASE("logging drops messages below the minimum level, and every message when off") {
    const Logger logger("filter");
    {
        const Capture capture(Level::Warning);
        CHECK(!qicad::detail::logging::enabled(Level::Info));
        CHECK(qicad::detail::logging::enabled(Level::Warning));
        logger.debug("dropped");
        logger.info("dropped");
        logger.warning("kept");
        logger.error("kept");
        CHECK_EQ(capture.records().size(), std::size_t{2});
    }
    {
        const Capture capture(Level::Off);
        CHECK(!qicad::detail::logging::enabled(Level::Error));
        logger.error("dropped");
        qicad::detail::logging::write(Level::Off, "filter", "dropped");
        CHECK(capture.records().empty());
    }
    CHECK(qicad::detail::logging::level() == Level::Info);
}

TEST_CASE("logging::write sends whole records from several threads at once") {
    const Capture capture;
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([t] {
            const Logger logger("thread " + std::to_string(t));
            for (int i = 0; i < 100; ++i) {
                logger.info("message {}", i);
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }

    const std::vector<Captured> records = capture.records();
    CHECK_EQ(records.size(), std::size_t{400});
    for (std::size_t i = 1; i < records.size(); ++i) {
        CHECK(records[i - 1].time <= records[i].time);
    }
}
