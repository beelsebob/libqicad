/// @file
/// The generic S-expression layer.
#include <string>
#include <string_view>
#include <vector>

#include "Detail/SExpression.hpp"
#include "QiCad/Common.hpp"
#include "TestFramework.hpp"

namespace {

    qicad::sexpr::List onlyList(const std::string& text) {
        auto nodes = qicad::sexpr::parse(text);
        if (!nodes) {
            test::fail(__FILE__, __LINE__, "parse failed: " + nodes.error().message);
            throw test::Abort{};
        }
        for (auto& n : *nodes) {
            if (n.isList()) {
                return n.list();
            }
        }
        test::fail(__FILE__, __LINE__, "no list in: " + text);
        throw test::Abort{};
    }

    void expectSyntaxError(const std::string& text, qicad::ErrorCode code, const std::string& fragment) {
        const auto result = qicad::sexpr::parse(text);
        if (result) {
            test::fail(__FILE__, __LINE__, "expected a syntax error for: " + text);
            return;
        }
        if (result.error().code != code || result.error().message.find(fragment) == std::string::npos) {
            test::fail(
                __FILE__, __LINE__,
                "unexpected error " + std::string(qicad::to_string(result.error().code)) + ": " + result.error().message + " (wanted \"" + fragment + "\")");
        }
    }

}  // namespace

TEST_CASE("sexpr: lists, atoms, strings and positions") {
    const auto l = onlyList("(a b \"c d\" (e 1.5) (f))");
    CHECK_EQ(l.head, std::string("a"));
    REQUIRE(l.args.size() == 4U);
    CHECK(!l.args[0].atom().quoted);
    CHECK(l.args[1].atom().quoted);
    CHECK_EQ(l.args[1].atom().value, std::string("c d"));
    CHECK_EQ(l.args[2].list().head, std::string("e"));
    CHECK_EQ(l.args[2].position().column, 12U);
}

TEST_CASE("sexpr: escapes are decoded") {
    const auto l = onlyList(R"((s "q\" b\\ \a\b\f\n\r\t\v \101\0 \x41\x7 \1234"))");
    const std::string expected = std::string("q\" b\\ \a\b\f\n\r\t\v A") + std::string(1, '\0') + " A\x07 S4";
    CHECK_EQ(l.args[0].atom().value, expected);
    // Raw UTF-8 passes through.
    CHECK_EQ(onlyList("(s \"Ω µ\")").args[0].atom().value, std::string("Ω µ"));
}

TEST_CASE("sexpr: the lexical variations are off by default") {
    // The custom design-rules format turns these on; other formats keep them off.
    CHECK(!qicad::sexpr::parse("(a \"\\q\")"));
    CHECK(!qicad::sexpr::parse("(a \"\\501\")"));
    CHECK(!qicad::sexpr::parse("(a (\"x\"))"));
}

TEST_CASE("sexpr: comments are whole lines only") {
    const auto nodes = qicad::sexpr::parse("# top\n(a\n  # inside\n  b #not-a-comment)\n");
    REQUIRE(nodes.has_value());
    REQUIRE(nodes->size() == 2U);
    CHECK_EQ(nodes->at(0).comment().text, std::string(" top"));
    const auto& l = nodes->at(1).list();
    REQUIRE(l.args.size() == 3U);
    CHECK_EQ(l.args[0].comment().text, std::string(" inside"));
    CHECK_EQ(l.args[2].atom().value, std::string("#not-a-comment"));
}

TEST_CASE("sexpr: number grammar") {
    using qicad::sexpr::isNumber;
    for (const std::string_view ok : std::initializer_list<std::string_view>{"1", "+1", "-.5", ".5", "1.", "1e-3", "2E+10", "-0"}) {
        CHECK(isNumber(ok));
    }
    for (const std::string_view bad : std::initializer_list<std::string_view>{"", ".", "+", "1e", "e5", "1.2.3", "0x10", "inf", "nan", "1,5", "--1"}) {
        CHECK(!isNumber(bad));
    }
    CHECK(qicad::sexpr::is_integer("-42"));
    CHECK(!qicad::sexpr::is_integer("4.0"));
    CHECK_EQ(qicad::sexpr::formatNumber(0.1), std::string("0.1"));
    CHECK_EQ(qicad::sexpr::formatNumber(1e-7), std::string("0.0000001"));
    CHECK_EQ(qicad::sexpr::formatNumber(-0.0), std::string("0"));
    CHECK_EQ(qicad::sexpr::formatNumber(100.0), std::string("100"));
}

TEST_CASE("sexpr: syntax errors") {
    using qicad::ErrorCode;
    expectSyntaxError("(a \"open", ErrorCode::InvalidSyntax, "unterminated string");
    expectSyntaxError("(a \"x\ny\")", ErrorCode::InvalidSyntax, "raw line break");
    expectSyntaxError("(a \"\\u0041\")", ErrorCode::InvalidSyntax, "unknown escape");
    expectSyntaxError("(a \"\\x\")", ErrorCode::InvalidSyntax, "hexadecimal digit");
    expectSyntaxError("(a \"\\777\")", ErrorCode::InvalidSyntax, "one byte");
    expectSyntaxError("(a (b)", ErrorCode::InvalidSyntax, "not closed");
    expectSyntaxError("(a))", ErrorCode::InvalidSyntax, "unexpected");
    expectSyntaxError("()", ErrorCode::InvalidSyntax, "head atom");
    expectSyntaxError("(\"a\" b)", ErrorCode::InvalidSyntax, "head atom");
    expectSyntaxError("atom", ErrorCode::InvalidSyntax, "inside a list");
    expectSyntaxError("(a \"x\"y)", ErrorCode::InvalidSyntax, "separator");
    expectSyntaxError("(a \xC3\x28)", ErrorCode::InvalidEncoding, "line 1, column 4");
    // The location is reported.
    expectSyntaxError("(a\n  (b \"x\n", ErrorCode::InvalidSyntax, "line 2, column 8");
}

TEST_CASE("sexpr: write escapes and round-trips") {
    qicad::sexpr::List l("s");
    l.string("q\" \\ \n \r \t Ω");
    l.string(std::string("bad\xFFutf8"));
    l.symbol("sym");
    l.number(0.25);
    const auto text = qicad::sexpr::write({qicad::sexpr::Node(l)});
    REQUIRE_OK(text);
    CHECK(text->find("\"q\\\" \\\\ \\n \\r \t Ω\"") != std::string::npos);
    CHECK(text->find("bad\\xffutf8") != std::string::npos);
    const auto reread = qicad::sexpr::parse(*text);
    REQUIRE_OK(reread);
    CHECK(reread->at(0).list() == l);
}

TEST_CASE("sexpr: writer layout keeps comments and never starts a line with an atom") {
    const std::string source =
        "# c1\n(root (a 1 2) (b (c (d \"a long string that forces wrapping of this list onto lines\")) #x)\n"
        "  # c2\n  tail)\n";
    const auto nodes = qicad::sexpr::parse(source);
    REQUIRE_OK(nodes);
    const auto text = qicad::sexpr::write(*nodes, qicad::sexpr::WriteStyle{.indent = 2, .lineWidth = 40});
    REQUIRE_OK(text);
    const auto reread = qicad::sexpr::parse(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == *nodes);
    CHECK(text->find("\n  # c2\n") != std::string::npos);
    // The "#x" atom must stay off the start of a line.
    CHECK(text->find("\n#x") == std::string::npos);
    CHECK(text->find("\n  #x") == std::string::npos);
}

TEST_CASE("sexpr: writer layout is structurally readable") {
    const auto write = [](std::string_view source, qicad::sexpr::WriteStyle style = {}) {
        const auto nodes = qicad::sexpr::parse(source);
        REQUIRE_OK(nodes);
        const auto text = qicad::sexpr::write(*nodes, style);
        REQUIRE_OK(text);
        const auto reread = qicad::sexpr::parse(*text);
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
    const std::string longText(120, 'x');
    CHECK_EQ(write("(text \"" + longText + "\")"), "(text \"" + longText + "\")\n");
    // Compact output is still one line per top-level node.
    CHECK_EQ(write("(a (b 1) (c (d 2)))", qicad::sexpr::WriteStyle{.indent = -1}), std::string("(a (b 1) (c (d 2)))\n"));
}

TEST_CASE("sexpr: writer rejects unrepresentable atoms") {
    qicad::sexpr::List l("s");
    l.symbol("has space");
    const auto text = qicad::sexpr::write({qicad::sexpr::Node(l)});
    REQUIRE(!text);
    CHECK(text.error().code == qicad::ErrorCode::InvalidValue);
    qicad::sexpr::List badComment("s");
    badComment.add(qicad::sexpr::Comment{"two\nlines", {}});
    CHECK(!qicad::sexpr::write({qicad::sexpr::Node(badComment)}).has_value());
}
