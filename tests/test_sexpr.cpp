// The generic S-expression layer.
#include <string>
#include <string_view>
#include <vector>

#include "detail/sexpr.hpp"
#include "kicad/kicad.hpp"
#include "test_framework.hpp"

namespace {

    kicad::sexpr::List only_list(const std::string& text) {
        auto nodes = kicad::sexpr::parse(text);
        if (!nodes) {
            test::fail(__FILE__, __LINE__, "parse failed: " + nodes.error().message);
            throw test::Abort{};
        }
        for (auto& n : *nodes) {
            if (n.is_list()) {
                return n.list();
            }
        }
        test::fail(__FILE__, __LINE__, "no list in: " + text);
        throw test::Abort{};
    }

    void expect_syntax_error(const std::string& text, kicad::ErrorCode code, const std::string& fragment) {
        const auto result = kicad::sexpr::parse(text);
        if (result) {
            test::fail(__FILE__, __LINE__, "expected a syntax error for: " + text);
            return;
        }
        if (result.error().code != code || result.error().message.find(fragment) == std::string::npos) {
            test::fail(
                __FILE__, __LINE__,
                "unexpected error " + std::string(kicad::to_string(result.error().code)) + ": " + result.error().message + " (wanted \"" + fragment + "\")");
        }
    }

}  // namespace

TEST_CASE("sexpr: lists, atoms, strings and positions") {
    const auto l = only_list("(a b \"c d\" (e 1.5) (f))");
    CHECK_EQ(l.head, std::string("a"));
    REQUIRE(l.args.size() == 4U);
    CHECK(!l.args[0].atom().quoted);
    CHECK(l.args[1].atom().quoted);
    CHECK_EQ(l.args[1].atom().value, std::string("c d"));
    CHECK_EQ(l.args[2].list().head, std::string("e"));
    CHECK_EQ(l.args[2].position().column, 12U);
}

TEST_CASE("sexpr: escapes are decoded") {
    const auto l = only_list(R"((s "q\" b\\ \a\b\f\n\r\t\v \101\0 \x41\x7 \1234"))");
    const std::string expected = std::string("q\" b\\ \a\b\f\n\r\t\v A") + std::string(1, '\0') + " A\x07 S4";
    CHECK_EQ(l.args[0].atom().value, expected);
    // Raw UTF-8 passes through.
    CHECK_EQ(only_list("(s \"Ω µ\")").args[0].atom().value, std::string("Ω µ"));
}

TEST_CASE("sexpr: the lexical variations are off by default") {
    // The custom design-rules format turns these on; other formats keep them off.
    CHECK(!kicad::sexpr::parse("(a \"\\q\")"));
    CHECK(!kicad::sexpr::parse("(a \"\\501\")"));
    CHECK(!kicad::sexpr::parse("(a (\"x\"))"));
}

TEST_CASE("sexpr: comments are whole lines only") {
    const auto nodes = kicad::sexpr::parse("# top\n(a\n  # inside\n  b #not-a-comment)\n");
    REQUIRE(nodes.has_value());
    REQUIRE(nodes->size() == 2U);
    CHECK_EQ(nodes->at(0).comment().text, std::string(" top"));
    const auto& l = nodes->at(1).list();
    REQUIRE(l.args.size() == 3U);
    CHECK_EQ(l.args[0].comment().text, std::string(" inside"));
    CHECK_EQ(l.args[2].atom().value, std::string("#not-a-comment"));
}

TEST_CASE("sexpr: number grammar") {
    using kicad::sexpr::is_number;
    for (const std::string_view ok : std::initializer_list<std::string_view>{"1", "+1", "-.5", ".5", "1.", "1e-3", "2E+10", "-0"}) {
        CHECK(is_number(ok));
    }
    for (const std::string_view bad : std::initializer_list<std::string_view>{"", ".", "+", "1e", "e5", "1.2.3", "0x10", "inf", "nan", "1,5", "--1"}) {
        CHECK(!is_number(bad));
    }
    CHECK(kicad::sexpr::is_integer("-42"));
    CHECK(!kicad::sexpr::is_integer("4.0"));
    CHECK_EQ(kicad::sexpr::format_number(0.1), std::string("0.1"));
    CHECK_EQ(kicad::sexpr::format_number(1e-7), std::string("0.0000001"));
    CHECK_EQ(kicad::sexpr::format_number(-0.0), std::string("0"));
    CHECK_EQ(kicad::sexpr::format_number(100.0), std::string("100"));
}

TEST_CASE("sexpr: syntax errors") {
    using kicad::ErrorCode;
    expect_syntax_error("(a \"open", ErrorCode::InvalidSyntax, "unterminated string");
    expect_syntax_error("(a \"x\ny\")", ErrorCode::InvalidSyntax, "raw line break");
    expect_syntax_error("(a \"\\u0041\")", ErrorCode::InvalidSyntax, "unknown escape");
    expect_syntax_error("(a \"\\x\")", ErrorCode::InvalidSyntax, "hexadecimal digit");
    expect_syntax_error("(a \"\\777\")", ErrorCode::InvalidSyntax, "one byte");
    expect_syntax_error("(a (b)", ErrorCode::InvalidSyntax, "not closed");
    expect_syntax_error("(a))", ErrorCode::InvalidSyntax, "unexpected");
    expect_syntax_error("()", ErrorCode::InvalidSyntax, "head atom");
    expect_syntax_error("(\"a\" b)", ErrorCode::InvalidSyntax, "head atom");
    expect_syntax_error("atom", ErrorCode::InvalidSyntax, "inside a list");
    expect_syntax_error("(a \"x\"y)", ErrorCode::InvalidSyntax, "separator");
    expect_syntax_error("(a \xC3\x28)", ErrorCode::InvalidEncoding, "line 1, column 4");
    // The location is reported.
    expect_syntax_error("(a\n  (b \"x\n", ErrorCode::InvalidSyntax, "line 2, column 8");
}

TEST_CASE("sexpr: write escapes and round-trips") {
    kicad::sexpr::List l("s");
    l.string("q\" \\ \n \r \t Ω");
    l.string(std::string("bad\xFFutf8"));
    l.symbol("sym");
    l.number(0.25);
    const auto text = kicad::sexpr::write({kicad::sexpr::Node(l)});
    REQUIRE_OK(text);
    CHECK(text->find("\"q\\\" \\\\ \\n \\r \t Ω\"") != std::string::npos);
    CHECK(text->find("bad\\xffutf8") != std::string::npos);
    const auto reread = kicad::sexpr::parse(*text);
    REQUIRE_OK(reread);
    CHECK(reread->at(0).list() == l);
}

TEST_CASE("sexpr: writer layout keeps comments and never starts a line with an atom") {
    const std::string source =
        "# c1\n(root (a 1 2) (b (c (d \"a long string that forces wrapping of this list onto lines\")) #x)\n"
        "  # c2\n  tail)\n";
    const auto nodes = kicad::sexpr::parse(source);
    REQUIRE_OK(nodes);
    const auto text = kicad::sexpr::write(*nodes, kicad::sexpr::WriteStyle{.indent = 2, .line_width = 40});
    REQUIRE_OK(text);
    const auto reread = kicad::sexpr::parse(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == *nodes);
    CHECK(text->find("\n  # c2\n") != std::string::npos);
    // The "#x" atom must stay off the start of a line.
    CHECK(text->find("\n#x") == std::string::npos);
    CHECK(text->find("\n  #x") == std::string::npos);
}

TEST_CASE("sexpr: writer layout is structurally readable") {
    const auto write = [](std::string_view source, kicad::sexpr::WriteStyle style = {}) {
        const auto nodes = kicad::sexpr::parse(source);
        REQUIRE_OK(nodes);
        const auto text = kicad::sexpr::write(*nodes, style);
        REQUIRE_OK(text);
        const auto reread = kicad::sexpr::parse(*text);
        REQUIRE_OK(reread);
        CHECK(*reread == *nodes);
        return *text;
    };
    // Leaves stay on one line; each child list gets its own line, however
    // short the whole would be, and the atoms before the first child list
    // stay on the head line.
    CHECK_EQ(write("(property \"Value\" \"10k\" (at 1 2 0) (effects (font (size 1 1)) (hide yes)))"), std::string("(property \"Value\" \"10k\"\n"
                                                                                                                  "  (at 1 2 0)\n"
                                                                                                                  "  (effects\n"
                                                                                                                  "    (font\n"
                                                                                                                  "      (size 1 1)\n"
                                                                                                                  "    )\n"
                                                                                                                  "    (hide yes)\n"
                                                                                                                  "  )\n"
                                                                                                                  ")\n"));
    // Geometry points are one per line; flags after a child list too.
    CHECK_EQ(write("(pts (xy 0 0) (xy 1 0))"), std::string("(pts\n  (xy 0 0)\n  (xy 1 0)\n)\n"));
    CHECK_EQ(write("(font (size 1 1) bold italic)"), std::string("(font\n  (size 1 1)\n  bold\n  italic\n)\n"));
    // A leaf too wide for a line has one atom per line (encoded chunks, long
    // lists of references); a single atom is never broken from its head.
    const std::string chunk(60, 'A');
    CHECK_EQ(write("(data \"" + chunk + "\" \"" + chunk + "\")"), "(data\n  \"" + chunk + "\"\n  \"" + chunk + "\"\n)\n");
    const std::string long_text(120, 'x');
    CHECK_EQ(write("(text \"" + long_text + "\")"), "(text \"" + long_text + "\")\n");
    // Compact output is still one line per top-level node.
    CHECK_EQ(write("(a (b 1) (c (d 2)))", kicad::sexpr::WriteStyle{.indent = -1}), std::string("(a (b 1) (c (d 2)))\n"));
}

TEST_CASE("sexpr: writer rejects unrepresentable atoms") {
    kicad::sexpr::List l("s");
    l.symbol("has space");
    const auto text = kicad::sexpr::write({kicad::sexpr::Node(l)});
    REQUIRE(!text);
    CHECK(text.error().code == kicad::ErrorCode::InvalidValue);
    kicad::sexpr::List bad_comment("s");
    bad_comment.add(kicad::sexpr::Comment{"two\nlines", {}});
    CHECK(!kicad::sexpr::write({kicad::sexpr::Node(bad_comment)}).has_value());
}
