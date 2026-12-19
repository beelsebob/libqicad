/// @file
/// Internal: the layout of a barcode's artwork, and the bars of the linear
/// symbologies, shared by bounds, hit testing and copper shapes.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Board/BarcodeItem.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Box.hpp"

namespace qicad::detail {

    /// The parts of a barcode's artwork in its own frame (see
    /// BarcodeItem::_localBoundingBox()).
    struct BarcodeLayout {
        geo::Box2d symbol;               ///< The requested symbol rectangle.
        std::optional<geo::Box2d> text;  ///< The box of its visible text's glyphs, or a band estimating it.
        geo::Box2d knockout;             ///< Both, widened, for a knockout.
    };

    /// A barcode's visible text as drawn, in its own frame: the default
    /// stroke font, `text_height` tall and wide with a pen an eighth of that
    /// (to the nanometre), its glyphs centred across under the symbol with
    /// their top 1 mm below it.  Nothing when the text is hidden, empty or
    /// draws no glyphs; text's errors (see qicad::Text::brep) when it cannot
    /// be laid out.  In a scaled footprint, `scale` stretches the glyphs
    /// across and up, and the pen by the mean of the two.
    [[nodiscard]] Result<std::optional<geo::BRep2d>> barcodeText(const board::BarcodeItem& b, const Environment& environment,
                                                                  const Vector2d& scale = {1.0, 1.0});

    /// The layout of a barcode, with its text's glyphs' box `textBox` when
    /// they have been laid out (see barcodeText()); otherwise a band
    /// estimating them stands in.
    inline BarcodeLayout barcodeLayout(const board::BarcodeItem& b, const std::optional<geo::Box2d>& textBox = std::nullopt) {
        const Vector2d size = b.size;
        BarcodeLayout out{geo::Box2d{Point2d{-size.x() / 2.0, -size.y() / 2.0}, Point2d{size.x() / 2.0, size.y() / 2.0}}, std::nullopt, {}};
        const std::string text = b.text.value_or("");
        if (textBox) {
            out.text = *textBox;
        } else if (!b.hide.value_or(false) && !text.empty()) {
            const double height = std::max(b.textHeight.value_or(0.0), 0.0);
            const double pen = std::round(height / 8.0 * 1e6) / 1e6;  // to the nearest nanometre
            const auto characters = std::ranges::count_if(text, [](char ch) { return (static_cast<unsigned char>(ch) & 0xC0) != 0x80; });
            const double half = std::max(size.x(), static_cast<double>(characters) * (height + pen)) / 2.0;
            const double top = out.symbol.max().y() + 1.0;
            out.text = geo::Box2d{Point2d{-half, top}, Point2d{half, top + height + pen}};
        }
        geo::Box2d all = out.symbol;
        if (out.text) {
            all = {Point2d{std::min(all.start.x(), out.text->start.x()), std::min(all.start.y(), out.text->start.y())},
                   Point2d{std::max(all.end.x(), out.text->end.x()), std::max(all.end.y(), out.text->end.y())}};
        }
        const double least = std::ceil(std::min(size.x(), size.y()) * 0.10 * 10.0 - 1e-9) / 10.0;
        const Vector2d margins = b.margins.value_or(Vector2d{});
        const Vector2d grow{std::max(margins.x(), least), std::max(margins.y(), least)};
        out.knockout = geo::Box2d{all.min() - grow, all.max() + grow};
        return out;
    }

    /// One bar of a linear symbol, from `start` to `end` across it.
    struct Bar {
        double start = 0.0;
        double end = 0.0;
    };

    /// The bars of a linear symbol and its width, both measured in narrow
    /// elements (the X dimension), with no quiet zones.
    struct LinearSymbol {
        std::vector<Bar> bars;
        double width = 0.0;
    };

    /// A Code 39 character and its nine elements, bar and space by turns
    /// starting with a bar, a set bit (from the most significant of the
    /// nine) marking a wide one (ISO/IEC 16388, Table 1).
    struct Code39Character {
        char character;
        unsigned short elements;
    };

    inline constexpr std::array<Code39Character, 44> code39Characters{{
        {'0', 0b000110100}, {'1', 0b100100001}, {'2', 0b001100001}, {'3', 0b101100000}, {'4', 0b000110001}, {'5', 0b100110000},
        {'6', 0b001110000}, {'7', 0b000100101}, {'8', 0b100100100}, {'9', 0b001100100}, {'A', 0b100001001}, {'B', 0b001001001},
        {'C', 0b101001000}, {'D', 0b000011001}, {'E', 0b100011000}, {'F', 0b001011000}, {'G', 0b000001101}, {'H', 0b100001100},
        {'I', 0b001001100}, {'J', 0b000011100}, {'K', 0b100000011}, {'L', 0b001000011}, {'M', 0b101000010}, {'N', 0b000010011},
        {'O', 0b100010010}, {'P', 0b001010010}, {'Q', 0b000000111}, {'R', 0b100000110}, {'S', 0b001000110}, {'T', 0b000010110},
        {'U', 0b110000001}, {'V', 0b011000001}, {'W', 0b111000000}, {'X', 0b010010001}, {'Y', 0b110010000}, {'Z', 0b011010000},
        {'-', 0b010000101}, {'.', 0b110000100}, {' ', 0b011000100}, {'$', 0b010101000}, {'/', 0b010100010}, {'+', 0b010001010},
        {'%', 0b000101010}, {'*', 0b010010100},
    }};

    /// The element widths, in modules, of the Code 128 symbol characters
    /// with values 0 to 105, bar and space by turns starting with a bar
    /// (ISO/IEC 15417, Table 1).
    inline constexpr std::array<std::array<unsigned char, 6>, 106> code128Characters{{
        {2, 1, 2, 2, 2, 2}, {2, 2, 2, 1, 2, 2}, {2, 2, 2, 2, 2, 1}, {1, 2, 1, 2, 2, 3}, {1, 2, 1, 3, 2, 2}, {1, 3, 1, 2, 2, 2}, {1, 2, 2, 2, 1, 3}, {1, 2, 2, 3, 1, 2}, {1, 3, 2, 2, 1, 2}, {2, 2, 1, 2, 1, 3},
        {2, 2, 1, 3, 1, 2}, {2, 3, 1, 2, 1, 2}, {1, 1, 2, 2, 3, 2}, {1, 2, 2, 1, 3, 2}, {1, 2, 2, 2, 3, 1}, {1, 1, 3, 2, 2, 2}, {1, 2, 3, 1, 2, 2}, {1, 2, 3, 2, 2, 1}, {2, 2, 3, 2, 1, 1}, {2, 2, 1, 1, 3, 2},
        {2, 2, 1, 2, 3, 1}, {2, 1, 3, 2, 1, 2}, {2, 2, 3, 1, 1, 2}, {3, 1, 2, 1, 3, 1}, {3, 1, 1, 2, 2, 2}, {3, 2, 1, 1, 2, 2}, {3, 2, 1, 2, 2, 1}, {3, 1, 2, 2, 1, 2}, {3, 2, 2, 1, 1, 2}, {3, 2, 2, 2, 1, 1},
        {2, 1, 2, 1, 2, 3}, {2, 1, 2, 3, 2, 1}, {2, 3, 2, 1, 2, 1}, {1, 1, 1, 3, 2, 3}, {1, 3, 1, 1, 2, 3}, {1, 3, 1, 3, 2, 1}, {1, 1, 2, 3, 1, 3}, {1, 3, 2, 1, 1, 3}, {1, 3, 2, 3, 1, 1}, {2, 1, 1, 3, 1, 3},
        {2, 3, 1, 1, 1, 3}, {2, 3, 1, 3, 1, 1}, {1, 1, 2, 1, 3, 3}, {1, 1, 2, 3, 3, 1}, {1, 3, 2, 1, 3, 1}, {1, 1, 3, 1, 2, 3}, {1, 1, 3, 3, 2, 1}, {1, 3, 3, 1, 2, 1}, {3, 1, 3, 1, 2, 1}, {2, 1, 1, 3, 3, 1},
        {2, 3, 1, 1, 3, 1}, {2, 1, 3, 1, 1, 3}, {2, 1, 3, 3, 1, 1}, {2, 1, 3, 1, 3, 1}, {3, 1, 1, 1, 2, 3}, {3, 1, 1, 3, 2, 1}, {3, 3, 1, 1, 2, 1}, {3, 1, 2, 1, 1, 3}, {3, 1, 2, 3, 1, 1}, {3, 3, 2, 1, 1, 1},
        {3, 1, 4, 1, 1, 1}, {2, 2, 1, 4, 1, 1}, {4, 3, 1, 1, 1, 1}, {1, 1, 1, 2, 2, 4}, {1, 1, 1, 4, 2, 2}, {1, 2, 1, 1, 2, 4}, {1, 2, 1, 4, 2, 1}, {1, 4, 1, 1, 2, 2}, {1, 4, 1, 2, 2, 1}, {1, 1, 2, 2, 1, 4},
        {1, 1, 2, 4, 1, 2}, {1, 2, 2, 1, 1, 4}, {1, 2, 2, 4, 1, 1}, {1, 4, 2, 1, 1, 2}, {1, 4, 2, 2, 1, 1}, {2, 4, 1, 2, 1, 1}, {2, 2, 1, 1, 1, 4}, {4, 1, 3, 1, 1, 1}, {2, 4, 1, 1, 1, 2}, {1, 3, 4, 1, 1, 1},
        {1, 1, 1, 2, 4, 2}, {1, 2, 1, 1, 4, 2}, {1, 2, 1, 2, 4, 1}, {1, 1, 4, 2, 1, 2}, {1, 2, 4, 1, 1, 2}, {1, 2, 4, 2, 1, 1}, {4, 1, 1, 2, 1, 2}, {4, 2, 1, 1, 1, 2}, {4, 2, 1, 2, 1, 1}, {2, 1, 2, 1, 4, 1},
        {2, 1, 4, 1, 2, 1}, {4, 1, 2, 1, 2, 1}, {1, 1, 1, 1, 4, 3}, {1, 1, 1, 3, 4, 1}, {1, 3, 1, 1, 4, 1}, {1, 1, 4, 1, 1, 3}, {1, 1, 4, 3, 1, 1}, {4, 1, 1, 1, 1, 3}, {4, 1, 1, 3, 1, 1}, {1, 1, 3, 1, 4, 1},
        {1, 1, 4, 1, 3, 1},
        {3, 1, 1, 1, 4, 1}, {4, 1, 1, 1, 3, 1}, {2, 1, 1, 4, 1, 2}, {2, 1, 1, 2, 1, 4}, {2, 1, 1, 2, 3, 2},
    }};

    /// The Code 128 stop character: four bars and three spaces (ISO/IEC
    /// 15417, Figure 4).
    inline constexpr std::array<unsigned char, 7> code128Stop{2, 3, 3, 1, 1, 1, 2};

    /// The Code 128 symbol character values of `text` (ISO/IEC 15417), its
    /// Start, data and symbol check characters (Annex A.1), without the
    /// Stop character.  Start, code set and Shift characters follow the
    /// rules of Annex E; a byte from 128 is an FNC4 and the byte less 128
    /// (Annex E, note 3, applied to each such byte alone).
    inline std::vector<int> code128Values(std::string_view text) {
        constexpr int shift = 98;
        constexpr int codeC = 99;
        constexpr int startA = 103;
        enum class Set { A, B, C };
        const auto base = [&](std::size_t i) { return static_cast<unsigned char>(text[i]) & 0x7F; };
        const auto digit = [&](std::size_t i) { return i < text.size() && text[i] >= '0' && text[i] <= '9'; };
        const auto control = [&](std::size_t i) { return base(i) < 32; };
        const auto lower = [&](std::size_t i) { return base(i) >= 96; };
        const auto digitsFrom = [&](std::size_t i) {
            std::size_t n = 0;
            while (digit(i + n)) {
                ++n;
            }
            return n;
        };
        // Rules 1c and 1d: A when a control character comes before any
        // lower case one, else B.
        const auto setFor = [&](std::size_t from) {
            for (std::size_t i = from; i < text.size(); ++i) {
                if (control(i)) {
                    return Set::A;
                }
                if (lower(i)) {
                    return Set::B;
                }
            }
            return Set::B;
        };
        // Whether, after `i`, a character of the kind `wanted` comes before
        // another of the kind `stop` (rules 4a and 5a).
        const auto before = [&](std::size_t i, auto wanted, auto stop) {
            for (std::size_t k = i + 1; k < text.size(); ++k) {
                if (wanted(k)) {
                    return true;
                }
                if (stop(k)) {
                    return false;
                }
            }
            return false;
        };
        const auto value = [&](Set set, std::size_t i) {
            const int c = base(i);
            return set == Set::A && c < 32 ? c + 64 : c - 32;
        };

        std::vector<int> out;
        Set set = Set::B;
        const std::size_t leading = digitsFrom(0);
        if ((leading == 2 && text.size() == 2) || leading >= 4) {
            set = Set::C;
        } else {
            set = setFor(0);
        }
        out.push_back(startA + static_cast<int>(set));
        std::size_t i = 0;
        while (i < text.size()) {
            if (set == Set::C) {
                if (digitsFrom(i) >= 2) {
                    out.push_back((text[i] - '0') * 10 + (text[i + 1] - '0'));
                    i += 2;
                    continue;
                }
                // Rules 2 and 6: an odd last digit or other data leaves C.
                set = setFor(i);
                out.push_back(set == Set::A ? 101 : 100);
                continue;
            }
            // Rule 3: four or more digits go into C, an odd count after the
            // first of them.
            if (const std::size_t run = digitsFrom(i); run >= 4) {
                if (run % 2 == 1) {
                    out.push_back(value(set, i));
                    ++i;
                }
                out.push_back(codeC);
                set = Set::C;
                continue;
            }
            const bool extended = static_cast<unsigned char>(text[i]) >= 128;
            const bool fits = set == Set::A ? !lower(i) : !control(i);
            if (fits) {
                if (extended) {
                    out.push_back(set == Set::A ? 101 : 100);  // FNC4
                }
                out.push_back(value(set, i));
                ++i;
                continue;
            }
            // Rules 4 and 5: Shift for one character, or change set.
            const Set other = set == Set::A ? Set::B : Set::A;
            const bool once = set == Set::B ? before(i, lower, control) : before(i, control, lower);
            if (once) {
                if (extended) {
                    out.push_back(set == Set::A ? 101 : 100);  // FNC4, then the Shift
                }
                out.push_back(shift);
                out.push_back(value(other, i));
                ++i;
                continue;
            }
            out.push_back(other == Set::A ? 101 : 100);
            set = other;
        }
        // The symbol check character: the Start weighted 1, then each
        // character by its position.
        int sum = out.front();
        for (std::size_t k = 1; k < out.size(); ++k) {
            sum += out[k] * static_cast<int>(k);
        }
        out.push_back(sum % 103);
        return out;
    }

    /// The Code 128 symbol of `text`: the characters of code128Values() and
    /// the Stop character, with no quiet zones.  Nothing for empty text,
    /// which a symbol must hold some of.
    inline std::optional<LinearSymbol> code128(std::string_view text) {
        if (text.empty()) {
            return std::nullopt;
        }
        LinearSymbol out;
        double at = 0.0;
        const auto elements = [&](std::span<const unsigned char> widths) {
            for (std::size_t e = 0; e < widths.size(); ++e) {
                if (e % 2 == 0) {
                    out.bars.push_back({at, at + widths[e]});
                }
                at += widths[e];
            }
        };
        for (const int v : code128Values(text)) {
            elements(code128Characters[static_cast<std::size_t>(v)]);
        }
        elements(code128Stop);
        out.width = at;
        return out;
    }

    /// The modulo 43 symbol check character of `characters`, each a data
    /// character of the basic set (ISO/IEC 16388, Annex A.1): the
    /// character whose value in Table A.1 is the sum of theirs modulo 43.
    inline char code39Check(std::string_view characters) {
        // Table A.1, in order of value.
        constexpr std::string_view values = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-. $/+%";
        std::size_t sum = 0;
        for (const char ch : characters) {
            sum += values.find(ch);
        }
        return values[sum % 43];
    }

    /// The Code 39 characters standing for the ASCII character `c` in the
    /// full ASCII mode (ISO/IEC 16388, Table A.2): one, or a pair led by
    /// `$`, `%`, `/` or `+`.  DEL is `%T`, the first of its four.
    inline std::string code39FullAscii(unsigned char c) {
        const auto pair = [](char lead, int from, int offset) { return std::string{lead, static_cast<char>(from + offset)}; };
        if (c == 0) {
            return "%U";
        }
        if (c <= 26) {
            return pair('$', 'A', c - 1);
        }
        if (c <= 31) {
            return pair('%', 'A', c - 27);
        }
        if (c == ' ' || c == '-' || c == '.' || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z')) {
            return std::string(1, static_cast<char>(c));
        }
        if (c <= ',') {
            return pair('/', 'A', c - '!');
        }
        if (c == '/') {
            return "/O";
        }
        if (c == ':') {
            return "/Z";
        }
        if (c <= '?') {
            return pair('%', 'F', c - ';');
        }
        if (c == '@') {
            return "%V";
        }
        if (c <= '_') {
            return pair('%', 'K', c - '[');
        }
        if (c == '`') {
            return "%W";
        }
        if (c <= 'z') {
            return pair('+', 'A', c - 'a');
        }
        return pair('%', 'P', c - '{');  // `{|}~` and DEL
    }

    /// The Code 39 symbol of `text`: the start character, each character of
    /// `text`, then the stop character (both `*`), separated by gaps one
    /// narrow element wide, a wide element `ratio` narrow ones wide, with
    /// the modulo 43 symbol check character of Annex A.1 (code39Check())
    /// before the stop character.  Text with a character outside the basic
    /// set (digits, capitals, space and `-.$/+%`), `*` among them, is
    /// encoded whole in the full ASCII mode (code39FullAscii()); nothing
    /// when a byte is beyond ASCII.
    inline std::optional<LinearSymbol> code39(std::string_view text, double ratio) {
        const auto patternOf = [](char ch) -> std::optional<unsigned short> {
            const auto found = std::ranges::find(code39Characters, ch, &Code39Character::character);
            return found == code39Characters.end() ? std::nullopt : std::optional(found->elements);
        };
        std::string encoded(text);
        if (std::ranges::any_of(text, [&](char ch) { return ch == '*' || !patternOf(ch); })) {
            encoded.clear();
            for (const char ch : text) {
                if (static_cast<unsigned char>(ch) >= 128) {
                    return std::nullopt;
                }
                encoded += code39FullAscii(static_cast<unsigned char>(ch));
            }
        }
        encoded += code39Check(encoded);
        std::vector<unsigned short> characters;
        const unsigned short startStop = *patternOf('*');
        characters.push_back(startStop);
        for (const char ch : encoded) {
            characters.push_back(*patternOf(ch));
        }
        characters.push_back(startStop);
        LinearSymbol out;
        double at = 0.0;
        for (std::size_t c = 0; c < characters.size(); ++c) {
            if (c > 0) {
                at += 1.0;  // the intercharacter gap
            }
            for (int element = 0; element < 9; ++element) {
                const double width = (characters[c] >> (8 - element)) & 1 ? ratio : 1.0;
                if (element % 2 == 0) {
                    out.bars.push_back({at, at + width});
                }
                at += width;
            }
        }
        out.width = at;
        return out;
    }

}  // namespace qicad::detail
