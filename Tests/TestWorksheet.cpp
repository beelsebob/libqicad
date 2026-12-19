/// @file
/// Reading, writing and validating .kicad_wks worksheets.
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/Polygon.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Unrecognized.hpp"
#include "QiCad/Worksheet.hpp"
#include "QiCad/Worksheet/Coordinate.hpp"
#include "QiCad/Worksheet/GeometryItem.hpp"
#include "QiCad/Worksheet/ItemBase.hpp"
#include "QiCad/Worksheet/Setup.hpp"
#include "QiCad/Worksheet/TextItem.hpp"
#include "QiCad/Worksheet/Versions.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;
    using qicad::ErrorCode;
    using qicad::Validation;
    using qicad::worksheet::Anchor;

    constexpr std::string_view pngBase64 = "iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAIAAAD91JpzAAAADklEQVR4nGP4zwAEcAIAGvQC/v0BV80AAAAASUVORK5CYII=";
    /// The signature and header of that PNG, without its image data.
    constexpr std::string_view pngHeaderBase64 = "iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAIAAAD91Jpz";

    /// How the PNG is written: quoted chunks of 76 characters.
    std::string writtenPngData() {
        return "(data \"" + std::string(pngBase64.substr(0, 76)) + "\" \"" + std::string(pngBase64.substr(76)) + "\"";
    }

    std::string fixture(const std::string& name) {
        std::ifstream in(std::string(QICAD_TEST_DATA_DIR) + "/" + name, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    /// A current worksheet with `body` after the header.
    std::string wks(const std::string& body) {
        return "(kicad_wks (version 20231118) (generator \"pl_editor\") (generator_version \"8.0\")\n" + body + ")\n";
    }

    void expectError(const std::string& text, ErrorCode code, const std::string& fragment, int line) {
        const auto result = qicad::Worksheet::parse(text);
        if (result) {
            test::fail(__FILE__, line, "expected failure for: " + text);
            return;
        }
        if (result.error().code != code || result.error().message.find(fragment) == std::string::npos) {
            test::fail(
                __FILE__, line,
                "unexpected error " + std::string(qicad::to_string(result.error().code)) + ": " + result.error().message + " (wanted \"" + fragment + "\")");
        }
    }

#define EXPECT_ERROR(text, code, fragment) expectError(text, code, fragment, __LINE__)

    qicad::ReadResult<qicad::Worksheet> lenient(const std::string& text) {
        auto result = qicad::Worksheet::parse(text, qicad::ReadOptions{.validation = Validation::Lenient});
        REQUIRE_OK(result);
        return std::move(*result);
    }

    template <class T>
    const T& item(const qicad::Worksheet& w, std::size_t index) {
        REQUIRE(index < w.items().size());
        REQUIRE(qicad::holdsAlternative<T>(w.items()[index]));
        return qicad::get<T>(w.items()[index]);
    }

    /// The geometry of the GeometryItem at `index`.
    template <class T>
    const T& shape(const qicad::Worksheet& w, std::size_t index) {
        const auto& geometry = item<qicad::worksheet::GeometryItem>(w, index).geometry;
        REQUIRE(qicad::holdsAlternative<T>(geometry));
        return qicad::get<T>(geometry);
    }

    std::string serialize(const qicad::Worksheet& w, Validation validation = Validation::Strict) {
        const auto text = w.serialize(qicad::WriteOptions{.validation = validation});
        REQUIRE_OK(text);
        return *text;
    }

    bool contains(const std::string& text, const std::string& fragment) {
        return text.find(fragment) != std::string::npos;
    }

    class TempDirectory {
    public:
        TempDirectory() {
            _path = fs::temp_directory_path() / ("qicad_worksheet_test_" + std::to_string(counter()++));
            fs::remove_all(_path);
            fs::create_directories(_path);
        }

        ~TempDirectory() {
            std::error_code ignored;
            fs::remove_all(_path, ignored);
        }

        TempDirectory(const TempDirectory&) = delete;
        TempDirectory& operator=(const TempDirectory&) = delete;

        [[nodiscard]] const fs::path& path() const { return _path; }

    private:
        static int& counter() {
            static int value = 0;
            return value;
        }

        fs::path _path;
    };

}  // namespace

// --- reading ---------------------------------------------------------------------

TEST_CASE("worksheet: full fixture is read") {
    const auto parsed = qicad::Worksheet::parse(fixture("full.kicad_wks"));
    REQUIRE_OK(parsed);
    const auto& w = *parsed;
    CHECK(w.root() == qicad::worksheet::Root::KicadWorksheet);
    CHECK_EQ(w.version(), 20231118);
    CHECK((w.generator() == qicad::Generator{.name = "pl_editor", .version = "8.0"}));
    CHECK_EQ(w.setup().lineWidth, 0.15);
    CHECK_EQ(w.setup().textSize.x(), 1.5);
    REQUIRE(w.items().size() == 10);

    const auto& borderItem = item<qicad::worksheet::GeometryItem>(w, 0);
    const auto& border = shape<qicad::Rectangle>(w, 0);
    CHECK_EQ(borderItem.name, std::string("border"));
    CHECK(border.box.start == (qicad::Vector2d{0, 0}));
    CHECK(borderItem.anchor == Anchor::LeftTop);
    CHECK(borderItem.endAnchor == Anchor::RightBottom);
    CHECK(borderItem.repeat == std::optional<std::int64_t>(2));
    CHECK(borderItem.incrementX == std::optional<double>(2.0));

    const auto& title = item<qicad::worksheet::TextItem>(w, 5);
    CHECK_EQ(title.text.text, std::string("${TITLE}"));
    CHECK(title.text.font.face == std::optional<std::string>("KiCad Font"));
    CHECK(title.text.font.width == std::optional<double>(2.0));
    CHECK(title.text.font.thickness == std::optional<double>(0.4));
    CHECK(title.text.font.bold == std::optional<bool>(true));
    CHECK(title.text.font.italic == std::optional<bool>(true));
    REQUIRE(title.text.font.color);
    CHECK_EQ(title.text.font.color->b(), 132);
    CHECK(title.text.justification ==
          (std::optional<qicad::Justification>(qicad::Justification{qicad::HorizontalJustification::Center, qicad::VerticalJustification::Top})));
    CHECK(title.placement.angle == qicad::Angled::degrees(90.0));
    CHECK(title.maxLength == std::optional<double>(100.0));
    CHECK(title.maxHeight == std::optional<double>(5.0));
    CHECK(title.comment == std::optional<std::string>("The sheet title"));

    CHECK(item<qicad::worksheet::TextItem>(w, 6).pages == qicad::worksheet::Pages::AllButFirst);
    CHECK(!item<qicad::worksheet::TextItem>(w, 6).text.justification);  // left and centred
    const auto& row = item<qicad::worksheet::TextItem>(w, 7);
    CHECK(row.pages == qicad::worksheet::Pages::FirstOnly);
    CHECK(row.anchor == Anchor::LeftTop);
    CHECK(row.text.justification ==
          (std::optional<qicad::Justification>(qicad::Justification{qicad::HorizontalJustification::Right, qicad::VerticalJustification::Center})));
    CHECK(row.incrementLabel == std::optional<std::int64_t>(1));

    const auto& logo = shape<qicad::Polygon>(w, 8);
    REQUIRE(logo.placement);
    CHECK(logo.placement->angle == std::optional<qicad::Angled>(qicad::Angled::degrees(15.0)));
    REQUIRE(logo.contours.size() == 2);
    CHECK_EQ(logo.contours[0].points.size(), std::size_t{3});
    CHECK(logo.contours[1].points[2] == (qicad::Point2d{2, 2}));

    const auto& image = shape<qicad::Bitmap>(w, 9);
    CHECK(image.scale == std::optional<double>(2.0));
    REQUIRE(image.data.size() > 8);
    CHECK_EQ(image.data[1], std::uint8_t{'P'});
}

TEST_CASE("worksheet: canonical round trip") {
    const auto parsed = qicad::Worksheet::parse(fixture("full.kicad_wks"));
    REQUIRE_OK(parsed);
    const std::string text = serialize(*parsed);
    CHECK(text.starts_with("(kicad_wks"));
    CHECK(contains(text, "(version 20231118)"));
    // A writer identifies itself rather than repeating the file's producer.
    CHECK(contains(text, "(generator \"qicad\")"));
    CHECK(!contains(text, "pl_editor"));
    CHECK(contains(text, "(left_margin 10)"));
    CHECK(contains(text, "(justify center top)"));
    CHECK(contains(text, "(start 0 0 ltcorner)"));
    CHECK(contains(text, "(end 0 0)"));
    CHECK(contains(test::flat(text), writtenPngData()));
    CHECK(contains(test::flat(text), "bold italic"));
    const auto again = qicad::Worksheet::parse(text);
    REQUIRE_OK(again);
    CHECK(again->setup() == parsed->setup());
    CHECK(again->items() == parsed->items());
    CHECK(again->generator() == qicad::Generator::currentLibQiCad);
    CHECK_EQ(serialize(*again), text);
}

TEST_CASE("worksheet: legacy page_layout is converted") {
    const auto parsed = qicad::Worksheet::parse(fixture("legacy.kicad_wks"));
    REQUIRE_OK(parsed);
    const auto& w = *parsed;
    CHECK(w.root() == qicad::worksheet::Root::PageLayout);
    CHECK_EQ(w.version(), 0);
    CHECK_EQ(w.setup().leftMargin, 10.0);  // defaulted
    CHECK_EQ(item<qicad::worksheet::TextItem>(w, 1).text.text, std::string("Date: ${ISSUE_DATE}  Rev: ${REVISION}  %"));
    CHECK_EQ(item<qicad::worksheet::TextItem>(w, 2).text.text,
             std::string("${COMPANY} ${TITLE} ${COMMENT1} ${COMMENT9} ${#}/${##} ${FILENAME} ${LAYER} ${SHEETPATH} "
                         "${KICAD_VERSION} ${PAPER}  "));

    const auto modern = qicad::Worksheet::parse(fixture("full.kicad_wks"));
    REQUIRE_OK(modern);
    CHECK(shape<qicad::Bitmap>(w, 3).data == shape<qicad::Bitmap>(*modern, 9).data);

    const std::string text = serialize(w);
    CHECK(text.starts_with("(kicad_wks"));
    CHECK(contains(text, "(version 20231118)"));
    CHECK(contains(text, "(generator \"qicad\")"));
    CHECK(!contains(text, "pngdata"));
    CHECK(contains(test::flat(text), writtenPngData()));
    CHECK(contains(text, "\"Date: ${ISSUE_DATE}  Rev: ${REVISION}  %\""));
    // Read back as current text, the variables are not converted again.
    const auto again = qicad::Worksheet::parse(text);
    REQUIRE_OK(again);
    CHECK_EQ(item<qicad::worksheet::TextItem>(*again, 1).text.text, item<qicad::worksheet::TextItem>(w, 1).text.text);
}

TEST_CASE("worksheet: percent substitutions apply only before 20210606") {
    const std::string body = "(tbtext \"%T\" (name \"\") (pos 1 1))";
    const auto old = qicad::Worksheet::parse("(drawing_sheet (version 20210605)\n" + body + ")");
    REQUIRE_OK(old);
    CHECK(old->root() == qicad::worksheet::Root::DrawingSheet);
    CHECK_EQ(item<qicad::worksheet::TextItem>(*old, 0).text.text, std::string("${TITLE}"));
    const auto current = qicad::Worksheet::parse("(drawing_sheet (version 20210606)\n" + body + ")");
    REQUIRE_OK(current);
    CHECK_EQ(item<qicad::worksheet::TextItem>(*current, 0).text.text, std::string("%T"));
}

TEST_CASE("worksheet: legacy text conversion") {
    using qicad::worksheet::convertLegacyText;
    // Percent forms; unrecognised sequences are consumed.
    CHECK_EQ(convertLegacyText("%%D"), std::string("%D"));
    CHECK_EQ(convertLegacyText("100%"), std::string("100"));
    CHECK_EQ(convertLegacyText("a%Xb"), std::string("ab"));
    CHECK_EQ(convertLegacyText("%C"), std::string(""));
    CHECK_EQ(convertLegacyText("%Cxy"), std::string("y"));
    CHECK_EQ(convertLegacyText("%C4x"), std::string("${COMMENT5}x"));
    CHECK_EQ(convertLegacyText("[%C9]"), std::string("[]"));
    CHECK_EQ(convertLegacyText("a%Sb%Nc"), std::string("a${#}b${##}c"));
    // Overbars, converted before the percent forms.
    CHECK_EQ(convertLegacyText("~RESET~ x"), std::string("~{RESET} x"));
    CHECK_EQ(convertLegacyText("~CS here"), std::string("~{CS} here"));
    CHECK_EQ(convertLegacyText("f(~WR) {~A}"), std::string("f(~{WR}) {~{A}}"));
    CHECK_EQ(convertLegacyText("~OPEN"), std::string("~{OPEN}"));
    CHECK_EQ(convertLegacyText("a~~b"), std::string("a~b"));
    CHECK_EQ(convertLegacyText("~"), std::string("~"));
    CHECK_EQ(convertLegacyText("~{DONE} ~X~"), std::string("~{DONE} ~X~"));
    CHECK_EQ(convertLegacyText("~%T~"), std::string("~{${TITLE}}"));
}

TEST_CASE("worksheet: setup defaults and comments") {
    const auto parsed = qicad::Worksheet::parse(
        "# a comment\n(kicad_wks (version 20231118)\n"
        "# inside\n(setup (left_margin 5)\n# deeper\n)\n)\n");
    REQUIRE_OK(parsed);
    CHECK_EQ(parsed->setup().leftMargin, 5.0);
    CHECK_EQ(parsed->setup().rightMargin, 10.0);
    CHECK_EQ(parsed->setup().textSize.y(), 1.5);
    CHECK_EQ(parsed->setup().lineWidth, 0.0);
    CHECK(parsed->setup().extra.empty());
    CHECK(!parsed->generator());
    const std::string text = serialize(*parsed);
    CHECK(!contains(text, "#"));
    CHECK(contains(text, "(textsize 1.5 1.5)"));
    CHECK(contains(text, "(linewidth 0)"));
    CHECK(contains(text, "(textlinewidth 0)"));
    CHECK(contains(text, "(bottom_margin 10)"));
    CHECK(contains(text, "(generator_version \""));
}

TEST_CASE("worksheet: justification is applied in order") {
    const auto parsed =
        qicad::Worksheet::parse(wks("(tbtext \"a\" (name \"\") (pos 1 1) (justify top center))\n"
                                    "(tbtext \"b\" (name \"\") (pos 1 1) (justify left bottom))\n"
                                    "(tbtext \"c\" (name \"\") (pos 1 1) (justify center))\n"
                                    "(tbtext \"d\" (name \"\") (pos 1 1) (justify))"));
    REQUIRE_OK(parsed);
    using J = qicad::Justification;
    CHECK(item<qicad::worksheet::TextItem>(*parsed, 0).text.justification ==
          (std::optional<J>(J{qicad::HorizontalJustification::Center, qicad::VerticalJustification::Center})));
    CHECK(item<qicad::worksheet::TextItem>(*parsed, 1).text.justification ==
          (std::optional<J>(J{qicad::HorizontalJustification::Left, qicad::VerticalJustification::Bottom})));
    CHECK(!item<qicad::worksheet::TextItem>(*parsed, 3).text.justification);
    const std::string text = serialize(*parsed);
    CHECK(contains(text, "(justify center)"));
    CHECK(contains(text, "(justify bottom)"));
    CHECK(!contains(text, "(justify)"));
    CHECK(!contains(text, "(justify left"));
}

TEST_CASE("worksheet: the last page option wins") {
    const auto parsed = qicad::Worksheet::parse(wks("(line (name \"\") (start 0 0) (end 1 1) (option page1only) (option notonpage1))"));
    REQUIRE_OK(parsed);
    CHECK(item<qicad::worksheet::GeometryItem>(*parsed, 0).pages == qicad::worksheet::Pages::AllButFirst);
}

TEST_CASE("worksheet: omitted members are compatibility input") {
    const auto parsed = qicad::Worksheet::parse(wks("(line (end 1 1))\n(tbtext \"x\")\n(polygon)"));
    REQUIRE_OK(parsed);
    CHECK(item<qicad::worksheet::GeometryItem>(*parsed, 0).name.empty());
    CHECK(shape<qicad::Line>(*parsed, 0).line.start == (qicad::Vector2d{0, 0}));

    // Strict writing requires what the current writer always emits.
    const auto strict = parsed->serialize();
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::MissingRequiredField);
    CHECK(contains(strict.error().message, "(pos ...)"));
    const auto problems = parsed->validate();
    CHECK_EQ(problems.size(), std::size_t{2});  // polygon pos and contours

    // An omitted line end is written as the (0 0) it means.
    const std::string text = serialize(*parsed, Validation::Lenient);
    CHECK(contains(test::flat(text), "(line (name \"\") (start 0 0) (end 1 1))"));
}

// --- strict reading ----------------------------------------------------------------

TEST_CASE("worksheet: header errors") {
    EXPECT_ERROR("(kicad_pcb (version 20231118))", ErrorCode::InvalidValue, "not a worksheet");
    EXPECT_ERROR("", ErrorCode::MissingRequiredField, "no root list");
    EXPECT_ERROR("(kicad_wks (version 20231118)) (kicad_wks (version 20231118))", ErrorCode::InvalidSyntax, "more than one root");
    EXPECT_ERROR("(kicad_wks (setup))", ErrorCode::MissingRequiredField, "(version ...)");
    EXPECT_ERROR("(drawing_sheet)", ErrorCode::MissingRequiredField, "(version ...)");
    EXPECT_ERROR("(kicad_wks (generator \"x\") (version 20231118))", ErrorCode::InvalidValue, "must immediately follow");
    EXPECT_ERROR("(kicad_wks (version 1.5))", ErrorCode::TypeMismatch, "integer");
    EXPECT_ERROR("(kicad_wks (version 20991231))", ErrorCode::UnsupportedVersion, "newer");
    EXPECT_ERROR(wks("(circle (center 0 0))"), ErrorCode::InvalidValue, "unknown record (circle");
    EXPECT_ERROR(wks("(setup (paper A4))"), ErrorCode::InvalidValue, "unknown member");
    EXPECT_ERROR("(kicad_wks (version 20231118) stray)", ErrorCode::InvalidValue, "unexpected the atom stray");
}

TEST_CASE("worksheet: item member errors") {
    EXPECT_ERROR(wks("(line (name \"\") (start 0 0 middle) (end 1 1))"), ErrorCode::InvalidValue, "not a valid anchor");
    EXPECT_ERROR(wks("(line (name \"\") (start 0 x) (end 1 1))"), ErrorCode::TypeMismatch, "expected a number");
    EXPECT_ERROR(wks("(line (name \"\") (start 0 0) (end 1 1) (option allpages))"), ErrorCode::InvalidValue, "not a valid page option");
    EXPECT_ERROR(wks("(line (name \"\") (start 0 0) (end 1 1) (repeat 0))"), ErrorCode::OutOfRange, "1..100");
    EXPECT_ERROR(wks("(line (name \"\") (start 0 0) (end 1 1) (repeat 101))"), ErrorCode::OutOfRange, "1..100");
    EXPECT_ERROR(wks("(line (name \"\") (start 0 0) (end 1 1) (repeat 2.5))"), ErrorCode::TypeMismatch, "integer");
    EXPECT_ERROR(wks("(line (name \"\") (start 0 0) (end 1 1) (incrlabel 1))"), ErrorCode::InvalidValue, "unknown member");
    EXPECT_ERROR(wks("(line (name \"\") (start 0 0 \"ltcorner\") (end 1 1))"), ErrorCode::InvalidValue, "not a valid anchor");
    EXPECT_ERROR(wks("(line (name \"\") (start 0 0) (end 1 1) (option \"page1only\"))"), ErrorCode::InvalidValue, "not a valid page option");
    EXPECT_ERROR(wks("(tbtext \"x\" (name \"\") (pos 1 1) (justify \"right\"))"), ErrorCode::InvalidValue, "not a justification");
    EXPECT_ERROR(wks("(tbtext \"x\" (name \"\") (pos 1 1) (font \"bold\"))"), ErrorCode::InvalidValue, "unknown member");
    EXPECT_ERROR(wks("(polygon (name \"\") (pos 1 1) (pts (xy 0 0) (xy 1 1)))"), ErrorCode::InvalidDimensions, "at least three points");
    EXPECT_ERROR(wks("(polygon (name \"\") (pos 1 1) (pts))"), ErrorCode::InvalidDimensions, "at least three points");
    EXPECT_ERROR(wks("(tbtext \"x\" (name \"\") (pos 1 1) (font (face \"a\") (size 1)))"), ErrorCode::InvalidDimensions, "takes 2");
    EXPECT_ERROR(wks("(tbtext \"x\" (name \"\") (pos 1 1) (linewidth 0.2))"), ErrorCode::InvalidValue, "unknown member");
    EXPECT_ERROR(wks("(tbtext \"x\" (name \"\") (pos 1 1) (font (bold yes)))"), ErrorCode::InvalidValue, "unknown member");
    EXPECT_ERROR(wks("(tbtext \"x\" (name \"\") (pos 1 1) (font (color 0 0 256 1)))"), ErrorCode::OutOfRange, "0..255");
    EXPECT_ERROR(wks("(tbtext \"x\" (name \"\") (pos 1 1) (font (color 0 0 0 1.5)))"), ErrorCode::OutOfRange, "0..1");
    EXPECT_ERROR(wks("(tbtext \"x\" (name \"\") (pos 1 1) (justify mirror))"), ErrorCode::InvalidValue, "not a justification");
    EXPECT_ERROR(wks("(tbtext (name \"\") (pos 1 1))"), ErrorCode::MissingRequiredField, "the text");
    EXPECT_ERROR(wks("(polygon (name \"\") (pos 1 1) (pts (xy 0 0) (arc 1 1)))"), ErrorCode::InvalidValue, "only (xy X Y)");
}

TEST_CASE("worksheet: bitmap data errors") {
    const std::string head = "(bitmap (name \"\") (pos 1 1) (scale 1) ";
    EXPECT_ERROR(wks(head + "(data abc))"), ErrorCode::InvalidValue, "not valid base64");
    EXPECT_ERROR(wks(head + "(data AAAA))"), ErrorCode::InvalidValue, "decodes completely");
    // A valid header is not enough: the whole image must decode.
    EXPECT_ERROR(wks(head + "(data " + std::string(pngHeaderBase64) + "))"), ErrorCode::InvalidValue, "decodes completely");
    EXPECT_ERROR(wks(head + "(data))"), ErrorCode::InvalidValue, "empty");
    EXPECT_ERROR(wks(head + ")"), ErrorCode::MissingRequiredField, "no image data");
    const std::string old = "(kicad_wks (version 20230606) " + head;
    EXPECT_ERROR(old + "(pngdata (data \"8 9 A\"))))", ErrorCode::InvalidValue, "odd number");
    EXPECT_ERROR(old + "(pngdata (data \"8G\"))))", ErrorCode::InvalidValue, "hexadecimal digit");
    EXPECT_ERROR(old + "(pngdata (bytes \"89\"))))", ErrorCode::InvalidValue, "only (data ...)");

    // Base64 chunks are concatenated, quoted or not.
    const std::string split = std::string(pngBase64.substr(0, 20)) + " \"" + std::string(pngBase64.substr(20)) + "\"";
    const auto parsed = qicad::Worksheet::parse(wks(head + "(data " + split + "))"));
    REQUIRE_OK(parsed);
    CHECK(!shape<qicad::Bitmap>(*parsed, 0).data.empty());
}

TEST_CASE("worksheet: bitmap compatibility input") {
    const auto full = qicad::Worksheet::parse(fixture("full.kicad_wks"));
    REQUIRE_OK(full);
    const auto& png = shape<qicad::Bitmap>(*full, 9).data;
    std::string hex;
    for (const auto byte : png) {
        static constexpr std::string_view digits = "0123456789ABCDEF";
        hex += std::string{digits[byte >> 4U], digits[byte & 15U], ' '};
    }
    // pngdata at any version, a later image record replacing an earlier one,
    // a historical bitmap linewidth (dropped) and a missing scale.
    const auto parsed =
        qicad::Worksheet::parse(wks("(bitmap (name \"\") (pos 1 1) (linewidth 0.3) (data AAAA)\n"
                                    "(pngdata (data \"" +
                                    hex + "\")))"));
    REQUIRE(!parsed);  // the first record is not an image
    const auto later = qicad::Worksheet::parse(wks("(bitmap (linewidth 0.3) (data " + std::string(pngHeaderBase64) + "X=) (pngdata (data \"" + hex + "\")))"));
    REQUIRE(!later);  // not valid base64
    const auto good =
        qicad::Worksheet::parse(wks("(bitmap (name \"\") (pos 1 1) (linewidth 0.3) (data " + std::string(pngBase64) + ") (pngdata (data \"" + hex + "\")))"));
    REQUIRE_OK(good);
    const auto& bitmap = shape<qicad::Bitmap>(*good, 0);
    CHECK(bitmap.data == png);
    CHECK(!bitmap.scale);
    CHECK(item<qicad::worksheet::GeometryItem>(*good, 0).extra.empty());
    const std::string text = serialize(*good, Validation::Lenient);
    CHECK(!contains(text, "linewidth 0.3"));
    CHECK(!contains(text, "pngdata"));
    // Strict writing requires the scale (absent means 1).
    CHECK(!good->serialize());
}

#ifdef QICAD_TEST_JPEG
TEST_CASE("worksheet: JPEG bitmaps are compatible input") {
    const auto parsed = qicad::Worksheet::parse(fixture("jpeg.kicad_wks"));
    REQUIRE_OK(parsed);
    const auto& bitmap = shape<qicad::Bitmap>(*parsed, 0);
    CHECK_EQ(bitmap.data[0], std::uint8_t{0xFF});
    CHECK_EQ(bitmap.data[1], std::uint8_t{0xD8});
    // Strict writing preserves the encoded bytes rather than transcoding them.
    const std::string text = serialize(*parsed);
    CHECK(contains(test::flat(text), "(data \"/9j/4AAQSkZJRgABAQAASABIAAD/"));
    const auto again = qicad::Worksheet::parse(text);
    REQUIRE_OK(again);
    CHECK(shape<qicad::Bitmap>(*again, 0).data == bitmap.data);

    // A truncated JPEG does not decode completely, although its header reads.
    auto truncated = parsed->content();
    auto& data = qicad::get<qicad::Bitmap>(qicad::get<qicad::worksheet::GeometryItem>(truncated.items[0]).geometry).data;
    data.resize(data.size() / 2);
    const auto refused = qicad::Worksheet(truncated).serialize(qicad::WriteOptions{.validation = Validation::Lenient});
    REQUIRE(!refused);
    CHECK(contains(refused.error().message, "decodes completely"));
}
#endif

TEST_CASE("worksheet: repeated members: the last one wins") {
    const auto parsed = qicad::Worksheet::parse(
        "(kicad_wks (version 20210101) (generator \"a\") (version 20231118) (generator \"b\")\n"
        "(setup (left_margin 5) (left_margin 6) (textsize 2 2))\n"
        "(line (name \"one\") (name \"two\") (start 0 0) (start 1 1 ltcorner) (end 2 2) (repeat 3) (repeat 4))\n"
        "(tbtext \"%T\" (pos 1 1) (font (size 1 1) bold) (font (size 3 3) (linewidth 0.2) bold italic)\n"
        "  (justify right) (justify top) (rotate 10) (rotate 20))\n"
        "(setup (right_margin 7) (left_margin 8)))");
    REQUIRE_OK(parsed);
    const auto& w = *parsed;
    CHECK_EQ(w.version(), 20231118);
    CHECK((w.generator() == qicad::Generator{.name = "b", .version = std::nullopt}));
    // Setup records anywhere apply in order, setting by setting.
    CHECK_EQ(w.setup().leftMargin, 8.0);
    CHECK_EQ(w.setup().rightMargin, 7.0);
    CHECK_EQ(w.setup().textSize.x(), 2.0);
    const auto& line = item<qicad::worksheet::GeometryItem>(w, 0);
    CHECK_EQ(line.name, std::string("two"));
    CHECK(shape<qicad::Line>(w, 0).line.start == (qicad::Vector2d{1, 1}));
    CHECK(line.anchor == Anchor::LeftTop);
    CHECK(line.repeat == std::optional<std::int64_t>(4));
    const auto& text = item<qicad::worksheet::TextItem>(w, 1).text;
    CHECK_EQ(text.text, std::string("%T"));  // the last version is the current one
    CHECK(text.font.width == std::optional<double>(3.0));
    CHECK(text.font.height == std::optional<double>(3.0));
    CHECK(text.font.thickness == std::optional<double>(0.2));
    CHECK(text.font.bold == std::optional<bool>(true));
    CHECK(text.font.italic == std::optional<bool>(true));
    CHECK(text.justification ==
          (std::optional<qicad::Justification>(qicad::Justification{qicad::HorizontalJustification::Right, qicad::VerticalJustification::Top})));
    CHECK(item<qicad::worksheet::TextItem>(w, 1).placement.angle == qicad::Angled::degrees(20.0));
    const std::string out = serialize(w);
    CHECK(contains(out, "(left_margin 8)"));
    CHECK(contains(out, "(justify right top)"));
    CHECK_EQ(out.find("(setup"), out.rfind("(setup"));
    CHECK(out.find("(setup") < out.find("(line"));
}

// --- lenient reading -----------------------------------------------------------------

TEST_CASE("worksheet: lenient reading keeps what it cannot interpret") {
    const auto result =
        lenient(wks("(circle (center 0 0))\n"
                    "(line (name \"\") (start 0 0) (end 1 1) (repeat 500) (style dashed))\n"
                    "(tbtext \"x\" (name \"\") (pos 1 1) (font (color 0 0 999 1)))"));
    CHECK_EQ(result.diagnostics.size(), std::size_t{4});
    const auto& w = result.value;
    REQUIRE(w.items().size() == 3);
    CHECK(qicad::holdsAlternative<qicad::Unrecognized>(w.items()[0]));
    const auto& line = item<qicad::worksheet::GeometryItem>(w, 1);
    CHECK(line.repeat == std::optional<std::int64_t>(100));  // clamped
    REQUIRE(line.extra.size() == 1);
    CHECK(qicad::get<qicad::Unrecognized>(line.extra[0]).name() == "style");
    const auto& text = item<qicad::worksheet::TextItem>(w, 2).text;
    CHECK(!text.font.color);
    CHECK_EQ(text.font.extra.size(), std::size_t{1});

    // Kept material is written back leniently and refused strictly.
    const std::string written = serialize(w, Validation::Lenient);
    CHECK(contains(test::flat(written), "(circle (center 0 0))"));
    CHECK(contains(written, "(style dashed)"));
    CHECK(contains(written, "(color 0 0 999 1)"));
    CHECK(!w.serialize());
}

TEST_CASE("worksheet: future versions are read leniently but not rewritten") {
    const auto result = lenient("(kicad_wks (version 20991231) (generator \"pl_editor\"))");
    REQUIRE(result.diagnostics.size() == 1);
    CHECK(result.diagnostics[0].code == ErrorCode::UnsupportedVersion);
    CHECK_EQ(result.value.version(), 20991231);
    const auto refused = result.value.serialize();
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::UnsupportedVersion);
    const auto allowed = result.value.serialize(qicad::WriteOptions{.allowVersionDowngrade = true});
    REQUIRE_OK(allowed);
    CHECK(contains(*allowed, "(version 20231118)"));
}

TEST_CASE("worksheet: undecodable image bytes are kept leniently but never written") {
    const auto result = lenient(wks("(bitmap (name \"\") (pos 1 1) (scale 1) (data AAAA))"));
    CHECK_EQ(result.diagnostics.size(), std::size_t{1});
    const auto& bitmap = shape<qicad::Bitmap>(result.value, 0);
    CHECK_EQ(bitmap.data.size(), std::size_t{3});
    const auto written = result.value.serialize(qicad::WriteOptions{.validation = Validation::Lenient});
    REQUIRE(!written);
    CHECK(contains(written.error().message, "decodes completely"));

    qicad::Worksheet empty = qicad::Worksheet();
    qicad::Bitmap none;
    none.position = qicad::Vector2d{1, 1};
    none.scale = 1.0;
    qicad::worksheet::GeometryItem noneItem;
    noneItem.geometry = none;
    REQUIRE_OK(empty.transaction("Edit", [&](auto& m) { m.addItem(noneItem); }));
    const auto refused = empty.serialize(qicad::WriteOptions{.validation = Validation::Lenient});
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::MissingRequiredField);
}

// --- writing ---------------------------------------------------------------------------

TEST_CASE("worksheet: a new worksheet is written canonically") {
    qicad::Worksheet w = qicad::Worksheet();
    qicad::worksheet::TextItem t;
    t.text.text = "Line one\nLine \"two\"";
    t.placement.position = qicad::Vector2d{5, 6};
    t.anchor = Anchor::LeftTop;
    t.text.font.width = 2;
    t.text.font.height = 1;
    REQUIRE_OK(w.transaction("Edit", [&](auto& m) { m.addItem(t); }));
    qicad::worksheet::GeometryItem l;
    l.name = "edge";
    l.geometry = qicad::Line{.line = {qicad::Vector2d{0, 0}, qicad::Vector2d{1.25, -3}}};
    l.endAnchor = Anchor::RightTop;
    l.repeat = 3;
    l.incrementY = 0.5;
    l.comment = "note";
    REQUIRE_OK(w.transaction("Edit", [&](auto& m) { m.addItem(l); }));
    const std::string text = serialize(w);
    CHECK(contains(text, "(generator \"qicad\")"));
    CHECK(contains(test::flat(text), "(tbtext \"Line one\\nLine \\\"two\\\"\" (name \"\") (pos 5 6 ltcorner) (font (size 2 1)))"));
    CHECK(contains(test::flat(text), "(line (name \"edge\") (start 0 0) (end 1.25 -3 rtcorner) (repeat 3) (incry 0.5) (comment \"note\"))"));
    const auto again = qicad::Worksheet::parse(text);
    REQUIRE_OK(again);
    CHECK(item<qicad::worksheet::TextItem>(*again, 0) == t);
    CHECK(item<qicad::worksheet::GeometryItem>(*again, 1) == l);
}

TEST_CASE("worksheet: a polygon's position and rotation are its placement") {
    qicad::Worksheet w = qicad::Worksheet();
    qicad::worksheet::GeometryItem p;
    p.geometry = qicad::Polygon{
        .placement = qicad::geo::RigidTransform{{3, 4}, qicad::Angled::degrees(30.0)}, .contours = {qicad::geo::Polygon2d{{{0, 0}, {1, 0}, {1, 1}}}}};
    p.anchor = Anchor::LeftBottom;
    REQUIRE_OK(w.transaction("Edit", [&](auto& m) { m.addItem(p); }));
    const std::string text = serialize(w);
    CHECK(contains(test::flat(text), "(polygon (name \"\") (pos 3 4 lbcorner) (rotate 30) (pts (xy 0 0) (xy 1 0) (xy 1 1)))"));
    const auto again = qicad::Worksheet::parse(text);
    REQUIRE_OK(again);
    CHECK(item<qicad::worksheet::GeometryItem>(*again, 0) == p);

    // A rotation without a position is placed at the omitted position.
    const auto unplaced = qicad::Worksheet::parse(wks("(polygon (rotate 10) (pts (xy 0 0) (xy 1 0) (xy 1 1)))"));
    REQUIRE_OK(unplaced);
    CHECK(shape<qicad::Polygon>(*unplaced, 0).placement ==
          (std::optional<qicad::geo::RigidTransform>(qicad::geo::RigidTransform{{0, 0}, qicad::Angled::degrees(10.0)})));
    const auto rotatedFirst = qicad::Worksheet::parse(wks("(polygon (rotate 10) (pos 1 2 rtcorner) (pts (xy 0 0) (xy 1 0) (xy 1 1)))"));
    REQUIRE_OK(rotatedFirst);
    CHECK(shape<qicad::Polygon>(*rotatedFirst, 0).placement ==
          (std::optional<qicad::geo::RigidTransform>(qicad::geo::RigidTransform{{1, 2}, qicad::Angled::degrees(10.0)})));
    CHECK(item<qicad::worksheet::GeometryItem>(*rotatedFirst, 0).anchor == Anchor::RightTop);
}

TEST_CASE("worksheet: line widths") {
    const auto parsed =
        qicad::Worksheet::parse(wks("(line (name \"\") (start 0 0) (end 1 1) (linewidth 0.2))\n"
                                    "(polygon (name \"\") (pos 1 1) (linewidth 0.3) (pts (xy 0 0) (xy 1 0) (xy 1 1)))"));
    REQUIRE_OK(parsed);
    CHECK(shape<qicad::Line>(*parsed, 0).lineWidth == std::optional<double>(0.2));
    CHECK(shape<qicad::Polygon>(*parsed, 1).lineWidth == std::optional<double>(0.3));
    const std::string text = serialize(*parsed);
    CHECK(contains(test::flat(text), "(line (name \"\") (start 0 0) (end 1 1) (linewidth 0.2))"));
    CHECK(contains(test::flat(text), "(polygon (name \"\") (pos 1 1) (linewidth 0.3) (pts"));
}

TEST_CASE("worksheet: text members a worksheet cannot hold") {
    qicad::worksheet::TextItem t;
    t.text.text = "x";
    t.text.font.height = 3;
    const auto written = [&](const qicad::worksheet::TextItem& item, Validation validation) {
        qicad::Worksheet w = qicad::Worksheet();
        REQUIRE_OK(w.transaction("Edit", [&](auto& m) { m.addItem(item); }));
        return w.serialize(qicad::WriteOptions{.validation = validation});
    };
    // A missing font size component comes from the setup, leniently only.
    CHECK(!written(t, Validation::Strict));
    const auto lenientSize = written(t, Validation::Lenient);
    REQUIRE_OK(lenientSize);
    CHECK(contains(test::flat(*lenientSize), "(font (size 1.5 3))"));

    t.text.font.width = 2;
    REQUIRE_OK(written(t, Validation::Strict));
    for (const auto& change : std::vector<std::function<void(qicad::worksheet::TextItem&)>>{
             [](auto& v) { v.text.hidden = true; }, [](auto& v) { v.text.hyperlink = "https://example.com"; }, [](auto& v) { v.text.font.lineSpacing = 1.2; },
             [](auto& v) { v.text.justification = qicad::Justification{qicad::HorizontalJustification::Left, qicad::VerticalJustification::Center, true}; }}) {
        auto odd = t;
        change(odd);
        const auto strict = written(odd, Validation::Strict);
        REQUIRE(!strict);
        CHECK(strict.error().code == ErrorCode::InvalidValue);
        const auto dropped = written(odd, Validation::Lenient);
        REQUIRE_OK(dropped);
        CHECK(contains(test::flat(*dropped), "(tbtext \"x\" (name \"\") (pos 0 0) (font (size 2 3)))"));
    }
}

TEST_CASE("worksheet: strict writing refuses out-of-range values") {
    qicad::Worksheet w = qicad::Worksheet();
    qicad::worksheet::GeometryItem r;
    r.geometry = qicad::Rectangle{};
    r.repeat = 0;
    REQUIRE_OK(w.transaction("Edit", [&](auto& m) { m.addItem(r); }));
    const auto strict = w.serialize();
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::OutOfRange);
    CHECK(contains(serialize(w, Validation::Lenient), "(repeat 0)"));
    CHECK_EQ(w.validate().size(), std::size_t{1});

    qicad::Worksheet comment = qicad::Worksheet();
    {
        auto setup = comment.setup();
        setup.extra.emplace_back(qicad::Comment{" note"});
        REQUIRE_OK(comment.transaction("Edit", [&](auto& m) { m.setSetup(setup); }));
    }
    CHECK(!comment.serialize(qicad::WriteOptions{.validation = Validation::Lenient}));
}

// --- geometry ---------------------------------------------------------------------------

TEST_CASE("worksheet: coordinates resolve against the margins") {
    qicad::worksheet::Setup setup;
    setup.leftMargin = 10;
    setup.topMargin = 20;
    setup.rightMargin = 30;
    setup.bottomMargin = 40;
    const qicad::Vector2d page{297, 210};
    using qicad::Point2d;
    using C = qicad::worksheet::Coordinate;
    CHECK(qicad::worksheet::resolveCoordinate(C{1, 2, Anchor::LeftTop}, setup, page) == (Point2d{11, 22}));
    CHECK(qicad::worksheet::resolveCoordinate(C{1, 2, Anchor::RightTop}, setup, page) == (Point2d{266, 22}));
    CHECK(qicad::worksheet::resolveCoordinate(C{1, 2, Anchor::LeftBottom}, setup, page) == (Point2d{11, 168}));
    CHECK(qicad::worksheet::resolveCoordinate(C{1, 2}, setup, page) == (Point2d{266, 168}));
    CHECK(qicad::worksheet::resolveCoordinate(C{1, 2}, setup, page, 3, 2, 1) == (Point2d{260, 165}));
}

// --- files ---------------------------------------------------------------------------------

TEST_CASE("worksheet: files") {
    const TempDirectory directory;
    const auto source = qicad::Worksheet::read(fs::path(QICAD_TEST_DATA_DIR) / "full.kicad_wks");
    REQUIRE_OK(source);
    const fs::path out = directory.path() / "copy.kicad_wks";
    REQUIRE_OK(source->write(out));
    const auto copy = qicad::Worksheet::read(out);
    REQUIRE_OK(copy);
    CHECK(copy->items() == source->items());
    CHECK(copy->setup() == source->setup());

    const auto wrong = source->write(directory.path() / "copy.kicad_sch");
    REQUIRE(!wrong);
    CHECK(wrong.error().code == ErrorCode::InvalidFileName);
    CHECK(!qicad::Worksheet::read(directory.path() / "missing.kicad_wks"));

    // A file declaring a newer version is not overwritten by default.
    const fs::path newer = directory.path() / "newer.kicad_wks";
    std::ofstream(newer) << "(kicad_wks (version 20991231))\n";
    const auto refused = source->write(newer);
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::UnsupportedVersion);
    REQUIRE_OK(source->write(newer, qicad::WriteOptions{.allowVersionDowngrade = true}));
}
