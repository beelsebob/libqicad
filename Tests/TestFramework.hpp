/// @file
/// Minimal self-contained unit-test harness.
#pragma once

#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace test {

    struct Case {
        std::string name;
        std::function<void()> body;
    };

    inline std::vector<Case>& registry() {
        static std::vector<Case> cases;
        return cases;
    }

    struct Registrar {
        Registrar(std::string name, std::function<void()> body) { registry().push_back(Case{std::move(name), std::move(body)}); }
    };

    /// Thrown by REQUIRE to abort the current test.
    struct Abort {};

    inline int& failures() {
        static int count = 0;
        return count;
    }

    inline void fail(std::string_view file, int line, std::string_view message) {
        ++failures();
        std::cerr << "    " << file << ":" << line << ": " << message << '\n';
    }

    /// S-expression text with its layout flattened, to look for structure in
    /// written text whatever its line breaks: each whitespace run outside quoted
    /// strings becomes one space, and none is kept after `(`, before `)` or at
    /// either end.
    inline std::string flat(std::string_view text) {
        std::string out;
        bool quoted = false;
        bool space = false;
        for (std::size_t i = 0; i < text.size(); ++i) {
            const char c = text[i];
            if (!quoted && (c == ' ' || c == '\t' || c == '\n' || c == '\r')) {
                space = true;
                continue;
            }
            if (space && !out.empty() && out.back() != '(' && c != ')') {
                out.push_back(' ');
            }
            space = false;
            out.push_back(c);
            if (quoted && c == '\\' && i + 1 < text.size()) {
                out.push_back(text[++i]);
            } else if (c == '"') {
                quoted = !quoted;
            }
        }
        return out;
    }

}  // namespace test

#define TEST_CONCAT_INNER(a, b) a##b
#define TEST_CONCAT(a, b) TEST_CONCAT_INNER(a, b)

#define TEST_CASE(name)                                                                                           \
    static void TEST_CONCAT(test_body_, __LINE__)();                                                              \
    static const test::Registrar TEST_CONCAT(test_registrar_, __LINE__)(name, TEST_CONCAT(test_body_, __LINE__)); \
    static void TEST_CONCAT(test_body_, __LINE__)()

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            test::fail(__FILE__, __LINE__, "CHECK(" #cond ") failed"); \
        }                                                              \
    } while (false)

#define REQUIRE(cond)                                                    \
    do {                                                                 \
        if (!(cond)) {                                                   \
            test::fail(__FILE__, __LINE__, "REQUIRE(" #cond ") failed"); \
            throw test::Abort{};                                         \
        }                                                                \
    } while (false)

#define CHECK_EQ(a, b)                                      \
    do {                                                    \
        const auto test_a_ = (a);                           \
        const auto test_b_ = (b);                           \
        if (!(test_a_ == test_b_)) {                        \
            std::ostringstream test_os_;                    \
            test_os_ << "CHECK_EQ(" #a ", " #b ") failed";  \
            test::fail(__FILE__, __LINE__, test_os_.str()); \
        }                                                   \
    } while (false)

/// Require that a std::expected holds a value, printing its error otherwise.
#define REQUIRE_OK(expr)                                                                                                                                      \
    do {                                                                                                                                                      \
        const auto& test_r_ = (expr);                                                                                                                         \
        if (!test_r_) {                                                                                                                                       \
            test::fail(__FILE__, __LINE__,                                                                                                                    \
                       std::string("REQUIRE_OK(" #expr ") failed: ") + std::string(qicad::to_string(test_r_.error().code)) + ": " + test_r_.error().message); \
            throw test::Abort{};                                                                                                                              \
        }                                                                                                                                                     \
    } while (false)
