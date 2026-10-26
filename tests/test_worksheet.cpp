// Reading, writing and validating .kicad_wks worksheets.
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <variant>
#include <vector>

#include "kicad/kicad.hpp"
#include "test_framework.hpp"

namespace {

namespace fs = std::filesystem;
using kicad::ErrorCode;
using kicad::Validation;
using kicad::WorksheetAnchor;

constexpr std::string_view png_base64 =
    "iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAIAAAD91JpzAAAADklEQVR4nGP4zwAEcAIAGvQC/v0BV80AAAAASUVORK5CYII=";
/// The signature and header of that PNG, without its image data.
constexpr std::string_view png_header_base64 = "iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAIAAAD91Jpz";

/// How the PNG is written: quoted chunks of 76 characters.
std::string written_png_data() {
    return "(data \"" + std::string(png_base64.substr(0, 76)) + "\" \"" + std::string(png_base64.substr(76)) + "\"";
}

std::string fixture(const std::string& name) {
    std::ifstream in(std::string(KICAD_RW_TEST_DATA_DIR) + "/" + name, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/// A current worksheet with `body` after the header.
std::string wks(const std::string& body) {
    return "(kicad_wks (version 20231118) (generator \"pl_editor\") (generator_version \"8.0\")\n" + body + ")\n";
}

void expect_error(const std::string& text, ErrorCode code, const std::string& fragment, int line) {
    const auto result = kicad::parse_worksheet(text);
    if (result) {
        test::fail(__FILE__, line, "expected failure for: " + text);
        return;
    }
    if (result.error().code != code || result.error().message.find(fragment) == std::string::npos) {
        test::fail(__FILE__, line,
                   "unexpected error " + std::string(kicad::to_string(result.error().code)) + ": " +
                       result.error().message + " (wanted \"" + fragment + "\")");
    }
}
#define EXPECT_ERROR(text, code, fragment) expect_error(text, code, fragment, __LINE__)

kicad::ReadResult<kicad::Worksheet> lenient(const std::string& text) {
    auto result = kicad::parse_worksheet(text, kicad::ReadOptions{.validation = Validation::Lenient});
    REQUIRE_OK(result);
    return std::move(*result);
}

template <class T>
const T& item(const kicad::Worksheet& w, std::size_t index) {
    REQUIRE(index < w.items.size());
    REQUIRE(std::holds_alternative<T>(w.items[index]));
    return std::get<T>(w.items[index]);
}

std::string serialize(const kicad::Worksheet& w, Validation validation = Validation::Strict) {
    const auto text = kicad::serialize_worksheet(w, kicad::WriteOptions{.validation = validation});
    REQUIRE_OK(text);
    return *text;
}

bool contains(const std::string& text, const std::string& fragment) { return text.find(fragment) != std::string::npos; }

class TempDirectory {
public:
    TempDirectory() {
        path_ = fs::temp_directory_path() / ("kicad_rw_worksheet_test_" + std::to_string(counter()++));
        fs::remove_all(path_);
        fs::create_directories(path_);
    }
    ~TempDirectory() {
        std::error_code ignored;
        fs::remove_all(path_, ignored);
    }
    TempDirectory(const TempDirectory&) = delete;
    TempDirectory& operator=(const TempDirectory&) = delete;
    [[nodiscard]] const fs::path& path() const { return path_; }

private:
    static int& counter() {
        static int value = 0;
        return value;
    }
    fs::path path_;
};

} // namespace

// --- reading ---------------------------------------------------------------------

TEST_CASE("worksheet: full fixture is read") {
    const auto parsed = kicad::parse_worksheet(fixture("full.kicad_wks"));
    REQUIRE_OK(parsed);
    const auto& w = *parsed;
    CHECK(w.root == kicad::WorksheetRoot::KicadWks);
    CHECK_EQ(w.version, 20231118);
    CHECK(w.generator == std::optional<std::string>("pl_editor"));
    CHECK(w.generator_version == std::optional<std::string>("8.0"));
    CHECK_EQ(w.setup.line_width, 0.15);
    CHECK_EQ(w.setup.text_size.width, 1.5);
    REQUIRE(w.items.size() == 10);

    const auto& border = item<kicad::WorksheetRect>(w, 0);
    CHECK_EQ(border.name, std::string("border"));
    REQUIRE(border.start && border.end);
    CHECK(border.start->anchor == WorksheetAnchor::LeftTop);
    CHECK(border.end->anchor == WorksheetAnchor::RightBottom);
    CHECK(border.repeat == std::optional<std::int64_t>(2));
    CHECK(border.increment_x == std::optional<double>(2.0));

    const auto& title = item<kicad::WorksheetText>(w, 5);
    CHECK_EQ(title.text, std::string("${TITLE}"));
    CHECK(title.font.face == std::optional<std::string>("KiCad Font"));
    REQUIRE(title.font.size);
    CHECK_EQ(title.font.size->width, 2.0);
    CHECK(title.font.line_width == std::optional<double>(0.4));
    CHECK(title.font.bold);
    CHECK(title.font.italic);
    REQUIRE(title.font.color);
    CHECK_EQ(title.font.color->b, 132);
    CHECK(title.horizontal == kicad::HorizontalJustify::Center);
    CHECK(title.vertical == kicad::VerticalJustify::Top);
    CHECK(title.rotation == std::optional<double>(90.0));
    CHECK(title.max_length == std::optional<double>(100.0));
    CHECK(title.max_height == std::optional<double>(5.0));
    CHECK(title.comment == std::optional<std::string>("The sheet title"));

    CHECK(item<kicad::WorksheetText>(w, 6).pages == kicad::WorksheetPages::AllButFirst);
    const auto& row = item<kicad::WorksheetText>(w, 7);
    CHECK(row.pages == kicad::WorksheetPages::FirstOnly);
    CHECK(row.horizontal == kicad::HorizontalJustify::Right);
    CHECK(row.vertical == kicad::VerticalJustify::Center);
    CHECK(row.increment_label == std::optional<std::int64_t>(1));

    const auto& logo = item<kicad::WorksheetPolygon>(w, 8);
    CHECK(logo.rotation == std::optional<double>(15.0));
    REQUIRE(logo.contours.size() == 2);
    CHECK_EQ(logo.contours[0].size(), std::size_t{3});
    CHECK(logo.contours[1][2] == (kicad::Point{2, 2}));

    const auto& image = item<kicad::WorksheetBitmap>(w, 9);
    CHECK(image.scale == std::optional<double>(2.0));
    REQUIRE(image.data.size() > 8);
    CHECK_EQ(image.data[1], std::uint8_t{'P'});
}

TEST_CASE("worksheet: canonical round trip") {
    const auto parsed = kicad::parse_worksheet(fixture("full.kicad_wks"));
    REQUIRE_OK(parsed);
    const std::string text = serialize(*parsed);
    CHECK(text.starts_with("(kicad_wks"));
    CHECK(contains(text, "(version 20231118)"));
    // A writer identifies itself rather than repeating the file's producer.
    CHECK(contains(text, "(generator \"kicad_rw\")"));
    CHECK(!contains(text, "pl_editor"));
    CHECK(contains(text, "(left_margin 10)"));
    CHECK(contains(text, "(justify center top)"));
    CHECK(contains(text, "(start 0 0 ltcorner)"));
    CHECK(contains(text, "(end 0 0)"));
    CHECK(contains(test::flat(text), written_png_data()));
    CHECK(contains(test::flat(text), "bold italic"));
    const auto again = kicad::parse_worksheet(text);
    REQUIRE_OK(again);
    CHECK(again->setup == parsed->setup);
    CHECK(again->items == parsed->items);
    CHECK(again->generator == std::optional<std::string>("kicad_rw"));
    CHECK_EQ(serialize(*again), text);
}

TEST_CASE("worksheet: legacy page_layout is converted") {
    const auto parsed = kicad::parse_worksheet(fixture("legacy.kicad_wks"));
    REQUIRE_OK(parsed);
    const auto& w = *parsed;
    CHECK(w.root == kicad::WorksheetRoot::PageLayout);
    CHECK_EQ(w.version, 0);
    CHECK_EQ(w.setup.left_margin, 10.0); // defaulted
    CHECK_EQ(item<kicad::WorksheetText>(w, 1).text, std::string("Date: ${ISSUE_DATE}  Rev: ${REVISION}  %"));
    CHECK_EQ(item<kicad::WorksheetText>(w, 2).text,
             std::string("${COMPANY} ${TITLE} ${COMMENT1} ${COMMENT9} ${#}/${##} ${FILENAME} ${LAYER} ${SHEETPATH} "
                         "${KICAD_VERSION} ${PAPER}  "));

    const auto modern = kicad::parse_worksheet(fixture("full.kicad_wks"));
    REQUIRE_OK(modern);
    CHECK(item<kicad::WorksheetBitmap>(w, 3).data == item<kicad::WorksheetBitmap>(*modern, 9).data);

    const std::string text = serialize(w);
    CHECK(text.starts_with("(kicad_wks"));
    CHECK(contains(text, "(version 20231118)"));
    CHECK(contains(text, "(generator \"kicad_rw\")"));
    CHECK(!contains(text, "pngdata"));
    CHECK(contains(test::flat(text), written_png_data()));
    CHECK(contains(text, "\"Date: ${ISSUE_DATE}  Rev: ${REVISION}  %\""));
    // Read back as current text, the variables are not converted again.
    const auto again = kicad::parse_worksheet(text);
    REQUIRE_OK(again);
    CHECK_EQ(item<kicad::WorksheetText>(*again, 1).text, item<kicad::WorksheetText>(w, 1).text);
}

TEST_CASE("worksheet: percent substitutions apply only before 20210606") {
    const std::string body = "(tbtext \"%T\" (name \"\") (pos 1 1))";
    const auto old = kicad::parse_worksheet("(drawing_sheet (version 20210605)\n" + body + ")");
    REQUIRE_OK(old);
    CHECK(old->root == kicad::WorksheetRoot::DrawingSheet);
    CHECK_EQ(item<kicad::WorksheetText>(*old, 0).text, std::string("${TITLE}"));
    const auto current = kicad::parse_worksheet("(drawing_sheet (version 20210606)\n" + body + ")");
    REQUIRE_OK(current);
    CHECK_EQ(item<kicad::WorksheetText>(*current, 0).text, std::string("%T"));
}

TEST_CASE("worksheet: legacy text conversion") {
    using kicad::convert_legacy_worksheet_text;
    // Percent forms; unrecognised sequences are consumed.
    CHECK_EQ(convert_legacy_worksheet_text("%%D"), std::string("%D"));
    CHECK_EQ(convert_legacy_worksheet_text("100%"), std::string("100"));
    CHECK_EQ(convert_legacy_worksheet_text("a%Xb"), std::string("ab"));
    CHECK_EQ(convert_legacy_worksheet_text("%C"), std::string(""));
    CHECK_EQ(convert_legacy_worksheet_text("%Cxy"), std::string("y"));
    CHECK_EQ(convert_legacy_worksheet_text("%C4x"), std::string("${COMMENT5}x"));
    CHECK_EQ(convert_legacy_worksheet_text("[%C9]"), std::string("[]"));
    CHECK_EQ(convert_legacy_worksheet_text("a%Sb%Nc"), std::string("a${#}b${##}c"));
    // Overbars, converted before the percent forms.
    CHECK_EQ(convert_legacy_worksheet_text("~RESET~ x"), std::string("~{RESET} x"));
    CHECK_EQ(convert_legacy_worksheet_text("~CS here"), std::string("~{CS} here"));
    CHECK_EQ(convert_legacy_worksheet_text("f(~WR) {~A}"), std::string("f(~{WR}) {~{A}}"));
    CHECK_EQ(convert_legacy_worksheet_text("~OPEN"), std::string("~{OPEN}"));
    CHECK_EQ(convert_legacy_worksheet_text("a~~b"), std::string("a~b"));
    CHECK_EQ(convert_legacy_worksheet_text("~"), std::string("~"));
    CHECK_EQ(convert_legacy_worksheet_text("~{DONE} ~X~"), std::string("~{DONE} ~X~"));
    CHECK_EQ(convert_legacy_worksheet_text("~%T~"), std::string("~{${TITLE}}"));
}

TEST_CASE("worksheet: setup defaults and comments") {
    const auto parsed = kicad::parse_worksheet("# a comment\n(kicad_wks (version 20231118)\n"
                                               "# inside\n(setup (left_margin 5)\n# deeper\n)\n)\n");
    REQUIRE_OK(parsed);
    CHECK_EQ(parsed->setup.left_margin, 5.0);
    CHECK_EQ(parsed->setup.right_margin, 10.0);
    CHECK_EQ(parsed->setup.text_size.height, 1.5);
    CHECK_EQ(parsed->setup.line_width, 0.0);
    CHECK(parsed->setup.extra.empty());
    CHECK(!parsed->generator);
    const std::string text = serialize(*parsed);
    CHECK(!contains(text, "#"));
    CHECK(contains(text, "(textsize 1.5 1.5)"));
    CHECK(contains(text, "(linewidth 0)"));
    CHECK(contains(text, "(textlinewidth 0)"));
    CHECK(contains(text, "(bottom_margin 10)"));
    CHECK(contains(text, "(generator_version \""));
}

TEST_CASE("worksheet: justification is applied in order") {
    const auto parsed = kicad::parse_worksheet(
        wks("(tbtext \"a\" (name \"\") (pos 1 1) (justify top center))\n"
            "(tbtext \"b\" (name \"\") (pos 1 1) (justify left bottom))\n"
            "(tbtext \"c\" (name \"\") (pos 1 1) (justify center))\n"
            "(tbtext \"d\" (name \"\") (pos 1 1) (justify))"));
    REQUIRE_OK(parsed);
    const auto& a = item<kicad::WorksheetText>(*parsed, 0);
    CHECK(a.horizontal == kicad::HorizontalJustify::Center);
    CHECK(a.vertical == kicad::VerticalJustify::Center);
    const auto& b = item<kicad::WorksheetText>(*parsed, 1);
    CHECK(b.horizontal == kicad::HorizontalJustify::Left);
    CHECK(b.vertical == kicad::VerticalJustify::Bottom);
    const std::string text = serialize(*parsed);
    CHECK(contains(text, "(justify center)"));
    CHECK(contains(text, "(justify bottom)"));
    CHECK(!contains(text, "(justify)"));
    CHECK(!contains(text, "(justify left"));
}

TEST_CASE("worksheet: the last page option wins") {
    const auto parsed =
        kicad::parse_worksheet(wks("(line (name \"\") (start 0 0) (end 1 1) (option page1only) (option notonpage1))"));
    REQUIRE_OK(parsed);
    CHECK(item<kicad::WorksheetLine>(*parsed, 0).pages == kicad::WorksheetPages::AllButFirst);
}

TEST_CASE("worksheet: omitted members are compatibility input") {
    const auto parsed = kicad::parse_worksheet(wks("(line (end 1 1))\n(tbtext \"x\")\n(polygon)"));
    REQUIRE_OK(parsed);
    const auto& line = item<kicad::WorksheetLine>(*parsed, 0);
    CHECK(line.name.empty());
    CHECK(!line.start);

    // Strict writing requires what the current writer always emits.
    const auto strict = kicad::serialize_worksheet(*parsed);
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::MissingRequiredField);
    CHECK(contains(strict.error().message, "(start ...)"));
    const auto problems = kicad::validate_worksheet(*parsed);
    CHECK_EQ(problems.size(), std::size_t{4}); // start, text pos, polygon pos and contours

    const std::string text = serialize(*parsed, Validation::Lenient);
    CHECK(contains(test::flat(text), "(line (name \"\") (end 1 1))"));
}

// --- strict reading ----------------------------------------------------------------

TEST_CASE("worksheet: header errors") {
    EXPECT_ERROR("(kicad_pcb (version 20231118))", ErrorCode::InvalidValue, "not a worksheet");
    EXPECT_ERROR("", ErrorCode::MissingRequiredField, "no root list");
    EXPECT_ERROR("(kicad_wks (version 20231118)) (kicad_wks (version 20231118))", ErrorCode::InvalidSyntax,
                 "more than one root");
    EXPECT_ERROR("(kicad_wks (setup))", ErrorCode::MissingRequiredField, "(version ...)");
    EXPECT_ERROR("(drawing_sheet)", ErrorCode::MissingRequiredField, "(version ...)");
    EXPECT_ERROR("(kicad_wks (generator \"x\") (version 20231118))", ErrorCode::InvalidValue,
                 "must immediately follow");
    EXPECT_ERROR("(kicad_wks (version 1.5))", ErrorCode::TypeMismatch, "integer");
    EXPECT_ERROR("(kicad_wks (version 20991231))", ErrorCode::UnsupportedVersion, "newer");
    EXPECT_ERROR(wks("(circle (center 0 0))"), ErrorCode::InvalidValue, "unknown record (circle");
    EXPECT_ERROR(wks("(setup (paper A4))"), ErrorCode::InvalidValue, "unknown member");
    EXPECT_ERROR("(kicad_wks (version 20231118) stray)", ErrorCode::InvalidValue, "unexpected the atom stray");
}

TEST_CASE("worksheet: item member errors") {
    EXPECT_ERROR(wks("(line (name \"\") (start 0 0 middle) (end 1 1))"), ErrorCode::InvalidValue,
                 "not a valid anchor");
    EXPECT_ERROR(wks("(line (name \"\") (start 0 x) (end 1 1))"), ErrorCode::TypeMismatch, "expected a number");
    EXPECT_ERROR(wks("(line (name \"\") (start 0 0) (end 1 1) (option allpages))"), ErrorCode::InvalidValue,
                 "not a valid page option");
    EXPECT_ERROR(wks("(line (name \"\") (start 0 0) (end 1 1) (repeat 0))"), ErrorCode::OutOfRange, "1..100");
    EXPECT_ERROR(wks("(line (name \"\") (start 0 0) (end 1 1) (repeat 101))"), ErrorCode::OutOfRange, "1..100");
    EXPECT_ERROR(wks("(line (name \"\") (start 0 0) (end 1 1) (repeat 2.5))"), ErrorCode::TypeMismatch, "integer");
    EXPECT_ERROR(wks("(line (name \"\") (start 0 0) (end 1 1) (incrlabel 1))"), ErrorCode::InvalidValue,
                 "unknown member");
    EXPECT_ERROR(wks("(line (name \"\") (start 0 0 \"ltcorner\") (end 1 1))"), ErrorCode::InvalidValue,
                 "not a valid anchor");
    EXPECT_ERROR(wks("(line (name \"\") (start 0 0) (end 1 1) (option \"page1only\"))"), ErrorCode::InvalidValue,
                 "not a valid page option");
    EXPECT_ERROR(wks("(tbtext \"x\" (name \"\") (pos 1 1) (justify \"right\"))"), ErrorCode::InvalidValue,
                 "not a justification");
    EXPECT_ERROR(wks("(tbtext \"x\" (name \"\") (pos 1 1) (font \"bold\"))"), ErrorCode::InvalidValue,
                 "unknown member");
    EXPECT_ERROR(wks("(polygon (name \"\") (pos 1 1) (pts (xy 0 0) (xy 1 1)))"), ErrorCode::InvalidDimensions,
                 "at least three points");
    EXPECT_ERROR(wks("(polygon (name \"\") (pos 1 1) (pts))"), ErrorCode::InvalidDimensions,
                 "at least three points");
    EXPECT_ERROR(wks("(tbtext \"x\" (name \"\") (pos 1 1) (font (face \"a\") (size 1)))"), ErrorCode::InvalidDimensions,
                 "takes 2");
    EXPECT_ERROR(wks("(tbtext \"x\" (name \"\") (pos 1 1) (linewidth 0.2))"), ErrorCode::InvalidValue,
                 "unknown member");
    EXPECT_ERROR(wks("(tbtext \"x\" (name \"\") (pos 1 1) (font (bold yes)))"), ErrorCode::InvalidValue,
                 "unknown member");
    EXPECT_ERROR(wks("(tbtext \"x\" (name \"\") (pos 1 1) (font (color 0 0 256 1)))"), ErrorCode::OutOfRange,
                 "0..255");
    EXPECT_ERROR(wks("(tbtext \"x\" (name \"\") (pos 1 1) (font (color 0 0 0 1.5)))"), ErrorCode::OutOfRange,
                 "0..1");
    EXPECT_ERROR(wks("(tbtext \"x\" (name \"\") (pos 1 1) (justify mirror))"), ErrorCode::InvalidValue,
                 "not a justification");
    EXPECT_ERROR(wks("(tbtext (name \"\") (pos 1 1))"), ErrorCode::MissingRequiredField, "the text");
    EXPECT_ERROR(wks("(polygon (name \"\") (pos 1 1) (pts (xy 0 0) (arc 1 1)))"), ErrorCode::InvalidValue,
                 "only (xy X Y)");
}

TEST_CASE("worksheet: bitmap data errors") {
    const std::string head = "(bitmap (name \"\") (pos 1 1) (scale 1) ";
    EXPECT_ERROR(wks(head + "(data abc))"), ErrorCode::InvalidValue, "not valid base64");
    EXPECT_ERROR(wks(head + "(data AAAA))"), ErrorCode::InvalidValue, "decodes completely");
    // A valid header is not enough: the whole image must decode.
    EXPECT_ERROR(wks(head + "(data " + std::string(png_header_base64) + "))"), ErrorCode::InvalidValue,
                 "decodes completely");
    EXPECT_ERROR(wks(head + "(data))"), ErrorCode::InvalidValue, "empty");
    EXPECT_ERROR(wks(head + ")"), ErrorCode::MissingRequiredField, "no image data");
    const std::string old = "(kicad_wks (version 20230606) " + head;
    EXPECT_ERROR(old + "(pngdata (data \"8 9 A\"))))", ErrorCode::InvalidValue, "odd number");
    EXPECT_ERROR(old + "(pngdata (data \"8G\"))))", ErrorCode::InvalidValue, "hexadecimal digit");
    EXPECT_ERROR(old + "(pngdata (bytes \"89\"))))", ErrorCode::InvalidValue, "only (data ...)");

    // Base64 chunks are concatenated, quoted or not.
    const std::string split = std::string(png_base64.substr(0, 20)) + " \"" + std::string(png_base64.substr(20)) + "\"";
    const auto parsed = kicad::parse_worksheet(wks(head + "(data " + split + "))"));
    REQUIRE_OK(parsed);
    CHECK(!item<kicad::WorksheetBitmap>(*parsed, 0).data.empty());
}

TEST_CASE("worksheet: bitmap compatibility input") {
    const auto full = kicad::parse_worksheet(fixture("full.kicad_wks"));
    REQUIRE_OK(full);
    const auto& png = item<kicad::WorksheetBitmap>(*full, 9).data;
    std::string hex;
    for (const auto byte : png) {
        static constexpr std::string_view digits = "0123456789ABCDEF";
        hex += std::string{digits[byte >> 4U], digits[byte & 15U], ' '};
    }
    // pngdata at any version, a later image record replacing an earlier one,
    // a historical bitmap linewidth (dropped) and a missing scale.
    const auto parsed = kicad::parse_worksheet(wks("(bitmap (name \"\") (pos 1 1) (linewidth 0.3) (data AAAA)\n"
                                                   "(pngdata (data \"" + hex + "\")))"));
    REQUIRE(!parsed); // the first record is not an image
    const auto later = kicad::parse_worksheet(wks("(bitmap (linewidth 0.3) (data " + std::string(png_header_base64) +
                                                  "X=) (pngdata (data \"" + hex + "\")))"));
    REQUIRE(!later); // not valid base64
    const auto good = kicad::parse_worksheet(wks("(bitmap (name \"\") (pos 1 1) (linewidth 0.3) (data " +
                                                 std::string(png_base64) + ") (pngdata (data \"" + hex + "\")))"));
    REQUIRE_OK(good);
    const auto& bitmap = item<kicad::WorksheetBitmap>(*good, 0);
    CHECK(bitmap.data == png);
    CHECK(!bitmap.scale);
    CHECK(bitmap.extra.empty());
    const std::string text = serialize(*good, Validation::Lenient);
    CHECK(!contains(text, "linewidth 0.3"));
    CHECK(!contains(text, "pngdata"));
    // Strict writing requires the scale (absent means 1).
    CHECK(!kicad::serialize_worksheet(*good));
}

#ifdef KICAD_RW_TEST_JPEG
TEST_CASE("worksheet: JPEG bitmaps are compatible input") {
    const auto parsed = kicad::parse_worksheet(fixture("jpeg.kicad_wks"));
    REQUIRE_OK(parsed);
    const auto& bitmap = item<kicad::WorksheetBitmap>(*parsed, 0);
    CHECK_EQ(bitmap.data[0], std::uint8_t{0xFF});
    CHECK_EQ(bitmap.data[1], std::uint8_t{0xD8});
    // Strict writing preserves the encoded bytes rather than transcoding them.
    const std::string text = serialize(*parsed);
    CHECK(contains(test::flat(text), "(data \"/9j/4AAQSkZJRgABAQAASABIAAD/"));
    const auto again = kicad::parse_worksheet(text);
    REQUIRE_OK(again);
    CHECK(item<kicad::WorksheetBitmap>(*again, 0).data == bitmap.data);

    // A truncated JPEG does not decode completely, although its header reads.
    kicad::Worksheet truncated = *parsed;
    auto& data = std::get<kicad::WorksheetBitmap>(truncated.items[0]).data;
    data.resize(data.size() / 2);
    const auto refused = kicad::serialize_worksheet(truncated, kicad::WriteOptions{.validation = Validation::Lenient});
    REQUIRE(!refused);
    CHECK(contains(refused.error().message, "decodes completely"));
}
#endif

TEST_CASE("worksheet: repeated members: the last one wins") {
    const auto parsed = kicad::parse_worksheet(
        "(kicad_wks (version 20210101) (generator \"a\") (version 20231118) (generator \"b\")\n"
        "(setup (left_margin 5) (left_margin 6) (textsize 2 2))\n"
        "(line (name \"one\") (name \"two\") (start 0 0) (start 1 1 ltcorner) (end 2 2) (repeat 3) (repeat 4))\n"
        "(tbtext \"%T\" (pos 1 1) (font (size 1 1) bold) (font (size 3 3) (linewidth 0.2) bold italic)\n"
        "  (justify right) (justify top) (rotate 10) (rotate 20))\n"
        "(setup (right_margin 7) (left_margin 8)))");
    REQUIRE_OK(parsed);
    const auto& w = *parsed;
    CHECK_EQ(w.version, 20231118);
    CHECK(w.generator == std::optional<std::string>("b"));
    // Setup records anywhere apply in order, setting by setting.
    CHECK_EQ(w.setup.left_margin, 8.0);
    CHECK_EQ(w.setup.right_margin, 7.0);
    CHECK_EQ(w.setup.text_size.width, 2.0);
    const auto& line = item<kicad::WorksheetLine>(w, 0);
    CHECK_EQ(line.name, std::string("two"));
    CHECK(line.start == (kicad::WorksheetCoordinate{1, 1, WorksheetAnchor::LeftTop}));
    CHECK(line.repeat == std::optional<std::int64_t>(4));
    const auto& text = item<kicad::WorksheetText>(w, 1);
    CHECK_EQ(text.text, std::string("%T")); // the last version is the current one
    CHECK(text.font.size == (std::optional<kicad::Size>(kicad::Size{3, 3})));
    CHECK(text.font.line_width == std::optional<double>(0.2));
    CHECK(text.font.bold);
    CHECK(text.font.italic);
    CHECK(text.horizontal == kicad::HorizontalJustify::Right);
    CHECK(text.vertical == kicad::VerticalJustify::Top);
    CHECK(text.rotation == std::optional<double>(20.0));
    const std::string out = serialize(w);
    CHECK(contains(out, "(left_margin 8)"));
    CHECK(contains(out, "(justify right top)"));
    CHECK_EQ(out.find("(setup"), out.rfind("(setup"));
    CHECK(out.find("(setup") < out.find("(line"));
}

// --- lenient reading -----------------------------------------------------------------

TEST_CASE("worksheet: lenient reading keeps what it cannot interpret") {
    const auto result = lenient(wks("(circle (center 0 0))\n"
                                    "(line (name \"\") (start 0 0) (end 1 1) (repeat 500) (style dashed))\n"
                                    "(tbtext \"x\" (name \"\") (pos 1 1) (font (color 0 0 999 1)))"));
    CHECK_EQ(result.diagnostics.size(), std::size_t{4});
    const auto& w = result.value;
    REQUIRE(w.items.size() == 3);
    CHECK(std::holds_alternative<kicad::sexpr::Node>(w.items[0]));
    const auto& line = item<kicad::WorksheetLine>(w, 1);
    CHECK(line.repeat == std::optional<std::int64_t>(100)); // clamped
    REQUIRE(line.extra.size() == 1);
    CHECK(line.extra[0].list().head == "style");
    const auto& text = item<kicad::WorksheetText>(w, 2);
    CHECK(!text.font.color);
    CHECK_EQ(text.font.extra.size(), std::size_t{1});

    // Kept material is written back leniently and refused strictly.
    const std::string written = serialize(w, Validation::Lenient);
    CHECK(contains(test::flat(written), "(circle (center 0 0))"));
    CHECK(contains(written, "(style dashed)"));
    CHECK(contains(written, "(color 0 0 999 1)"));
    CHECK(!kicad::serialize_worksheet(w));
}

TEST_CASE("worksheet: future versions are read leniently but not rewritten") {
    const auto result = lenient("(kicad_wks (version 20991231) (generator \"pl_editor\"))");
    REQUIRE(result.diagnostics.size() == 1);
    CHECK(result.diagnostics[0].code == ErrorCode::UnsupportedVersion);
    CHECK_EQ(result.value.version, 20991231);
    const auto refused = kicad::serialize_worksheet(result.value);
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::UnsupportedVersion);
    const auto allowed =
        kicad::serialize_worksheet(result.value, kicad::WriteOptions{.allow_version_downgrade = true});
    REQUIRE_OK(allowed);
    CHECK(contains(*allowed, "(version 20231118)"));
}

TEST_CASE("worksheet: undecodable image bytes are kept leniently but never written") {
    const auto result = lenient(wks("(bitmap (name \"\") (pos 1 1) (scale 1) (data AAAA))"));
    CHECK_EQ(result.diagnostics.size(), std::size_t{1});
    const auto& bitmap = item<kicad::WorksheetBitmap>(result.value, 0);
    CHECK_EQ(bitmap.data.size(), std::size_t{3});
    const auto written =
        kicad::serialize_worksheet(result.value, kicad::WriteOptions{.validation = Validation::Lenient});
    REQUIRE(!written);
    CHECK(contains(written.error().message, "decodes completely"));

    kicad::Worksheet empty = kicad::Worksheet::make_new();
    kicad::WorksheetBitmap none;
    none.pos = kicad::WorksheetCoordinate{1, 1};
    none.scale = 1.0;
    empty.items.emplace_back(none);
    const auto refused = kicad::serialize_worksheet(empty, kicad::WriteOptions{.validation = Validation::Lenient});
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::MissingRequiredField);
}

// --- writing ---------------------------------------------------------------------------

TEST_CASE("worksheet: a new worksheet is written canonically") {
    kicad::Worksheet w = kicad::Worksheet::make_new();
    kicad::WorksheetText t;
    t.text = "Line one\nLine \"two\"";
    t.pos = kicad::WorksheetCoordinate{5, 6, WorksheetAnchor::LeftTop};
    t.font.size = kicad::Size{2, 1};
    w.items.emplace_back(t);
    kicad::WorksheetLine l;
    l.name = "edge";
    l.start = kicad::WorksheetCoordinate{0, 0};
    l.end = kicad::WorksheetCoordinate{1.25, -3, WorksheetAnchor::RightTop};
    l.repeat = 3;
    l.increment_y = 0.5;
    l.comment = "note";
    w.items.emplace_back(l);
    const std::string text = serialize(w);
    CHECK(contains(text, "(generator \"kicad_rw\")"));
    CHECK(contains(test::flat(text),
                   "(tbtext \"Line one\\nLine \\\"two\\\"\" (name \"\") (pos 5 6 ltcorner) (font (size 2 1)))"));
    CHECK(contains(test::flat(text),
                   "(line (name \"edge\") (start 0 0) (end 1.25 -3 rtcorner) (repeat 3) (incry 0.5) (comment \"note\"))"));
    const auto again = kicad::parse_worksheet(text);
    REQUIRE_OK(again);
    CHECK(item<kicad::WorksheetText>(*again, 0) == t);
    CHECK(item<kicad::WorksheetLine>(*again, 1) == l);
}

TEST_CASE("worksheet: strict writing refuses out-of-range values") {
    kicad::Worksheet w = kicad::Worksheet::make_new();
    kicad::WorksheetRect r;
    r.start = kicad::WorksheetCoordinate{};
    r.end = kicad::WorksheetCoordinate{};
    r.repeat = 0;
    w.items.emplace_back(r);
    const auto strict = kicad::serialize_worksheet(w);
    REQUIRE(!strict);
    CHECK(strict.error().code == ErrorCode::OutOfRange);
    CHECK(contains(serialize(w, Validation::Lenient), "(repeat 0)"));
    CHECK_EQ(kicad::validate_worksheet(w).size(), std::size_t{1});

    kicad::Worksheet comment = kicad::Worksheet::make_new();
    comment.items.emplace_back(kicad::sexpr::Node(kicad::sexpr::Comment{" note", {}}));
    CHECK(!kicad::serialize_worksheet(comment, kicad::WriteOptions{.validation = Validation::Lenient}));
}

// --- geometry ---------------------------------------------------------------------------

TEST_CASE("worksheet: coordinates resolve against the margins") {
    kicad::WorksheetSetup setup;
    setup.left_margin = 10;
    setup.top_margin = 20;
    setup.right_margin = 30;
    setup.bottom_margin = 40;
    const kicad::Size page{297, 210};
    using kicad::Point;
    using C = kicad::WorksheetCoordinate;
    CHECK(kicad::resolve_worksheet_coordinate(C{1, 2, WorksheetAnchor::LeftTop}, setup, page) == (Point{11, 22}));
    CHECK(kicad::resolve_worksheet_coordinate(C{1, 2, WorksheetAnchor::RightTop}, setup, page) == (Point{266, 22}));
    CHECK(kicad::resolve_worksheet_coordinate(C{1, 2, WorksheetAnchor::LeftBottom}, setup, page) == (Point{11, 168}));
    CHECK(kicad::resolve_worksheet_coordinate(C{1, 2}, setup, page) == (Point{266, 168}));
    CHECK(kicad::resolve_worksheet_coordinate(C{1, 2}, setup, page, 3, 2, 1) == (Point{260, 165}));
}

// --- files ---------------------------------------------------------------------------------

TEST_CASE("worksheet: files") {
    const TempDirectory dir;
    const auto source = kicad::read_worksheet(fs::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_wks");
    REQUIRE_OK(source);
    const fs::path out = dir.path() / "copy.kicad_wks";
    REQUIRE_OK(kicad::write_worksheet(out, *source));
    const auto copy = kicad::read_worksheet(out);
    REQUIRE_OK(copy);
    CHECK(copy->items == source->items);
    CHECK(copy->setup == source->setup);

    const auto wrong = kicad::write_worksheet(dir.path() / "copy.kicad_sch", *source);
    REQUIRE(!wrong);
    CHECK(wrong.error().code == ErrorCode::InvalidFileName);
    CHECK(!kicad::read_worksheet(dir.path() / "missing.kicad_wks"));

    // A file declaring a newer version is not overwritten by default.
    const fs::path newer = dir.path() / "newer.kicad_wks";
    std::ofstream(newer) << "(kicad_wks (version 20991231))\n";
    const auto refused = kicad::write_worksheet(newer, *source);
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::UnsupportedVersion);
    REQUIRE_OK(kicad::write_worksheet(newer, *source, kicad::WriteOptions{.allow_version_downgrade = true}));
}
