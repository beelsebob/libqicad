/// @file
/// Reading stroke centre lines from a font's OpenType SVG table: the table's
/// document index, just enough of XML to find a glyph's paths and their
/// presentation attributes, and SVG path data.
#include "Detail/SvgGlyphs.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>

#include "QiCad/Geometry/Matrix.hpp"

namespace qicad::detail::svg {

    namespace {

        using Point = geo::Vector<2, double>;

        bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

        bool isDigit(char c) { return c >= '0' && c <= '9'; }

        /// Reads path data's numbers and commands in turn.
        struct PathLexer {
            std::string_view d;
            std::size_t at = 0;

            void skipSeparators() {
                while (at < d.size() && (isSpace(d[at]) || d[at] == ',')) {
                    ++at;
                }
            }

            /// Whether a number comes next (after any separators).
            bool numberNext() {
                skipSeparators();
                if (at >= d.size()) {
                    return false;
                }
                const char c = d[at];
                return isDigit(c) || c == '.' || c == '-' || c == '+';
            }

            /// The next number, by the SVG grammar: so `1.5.5` is two and
            /// `1-2` is two.
            std::optional<double> number() {
                skipSeparators();
                const std::size_t start = at;
                if (at < d.size() && (d[at] == '-' || d[at] == '+')) {
                    ++at;
                }
                bool digits = false;
                while (at < d.size() && isDigit(d[at])) {
                    ++at;
                    digits = true;
                }
                if (at < d.size() && d[at] == '.') {
                    ++at;
                    while (at < d.size() && isDigit(d[at])) {
                        ++at;
                        digits = true;
                    }
                }
                if (!digits) {
                    return std::nullopt;
                }
                if (at < d.size() && (d[at] == 'e' || d[at] == 'E')) {
                    std::size_t exponent = at + 1;
                    if (exponent < d.size() && (d[exponent] == '-' || d[exponent] == '+')) {
                        ++exponent;
                    }
                    if (exponent < d.size() && isDigit(d[exponent])) {
                        at = exponent;
                        while (at < d.size() && isDigit(d[at])) {
                            ++at;
                        }
                    }
                }
                const std::string text(d.substr(start, at - start));
                return std::strtod(text.c_str(), nullptr);
            }

            std::optional<Point> point() {
                const auto x = number();
                if (!x) {
                    return std::nullopt;
                }
                const auto y = number();
                if (!y) {
                    return std::nullopt;
                }
                return Point{*x, *y};
            }
        };

        std::uint32_t readBig(std::span<const unsigned char> bytes, std::size_t at, std::size_t size) {
            std::uint32_t value = 0;
            for (std::size_t i = 0; i < size; ++i) {
                value = (value << 8) | bytes[at + i];
            }
            return value;
        }

        /// What of a path's presentation an element passes to its children.
        struct Style {
            bool fillNone = false;    ///< The initial fill is black.
            bool stroked = false;     ///< The initial stroke is none.
            double width = 1.0;
            bool transformed = false;  ///< Under a transform.
            bool inGlyph = false;
        };

        /// Applies one presentation property, as an attribute or from a
        /// `style` declaration.
        void applyProperty(Style& style, std::string_view name, std::string_view value) {
            while (!value.empty() && isSpace(value.front())) {
                value.remove_prefix(1);
            }
            while (!value.empty() && isSpace(value.back())) {
                value.remove_suffix(1);
            }
            if (name == "fill") {
                style.fillNone = value == "none";
            } else if (name == "stroke") {
                style.stroked = value != "none";
            } else if (name == "stroke-width") {
                const std::string text(value);
                char* end = nullptr;
                const double width = std::strtod(text.c_str(), &end);
                // Plain numbers (user units) only; a unit or percentage is not read.
                style.width = end != text.c_str() && *end == '\0' ? width : std::nan("");
            } else if (name == "transform") {
                style.transformed = true;
            }
        }

        void applyStyleAttribute(Style& style, std::string_view declarations) {
            while (!declarations.empty()) {
                const std::size_t end = std::min(declarations.find(';'), declarations.size());
                const std::string_view declaration = declarations.substr(0, end);
                if (const std::size_t colon = declaration.find(':'); colon != std::string_view::npos) {
                    std::string_view name = declaration.substr(0, colon);
                    while (!name.empty() && isSpace(name.front())) {
                        name.remove_prefix(1);
                    }
                    while (!name.empty() && isSpace(name.back())) {
                        name.remove_suffix(1);
                    }
                    applyProperty(style, name, declaration.substr(colon + 1));
                }
                declarations.remove_prefix(std::min(end + 1, declarations.size()));
            }
        }

        /// One start or empty-element tag's name and attributes.
        struct Tag {
            std::string_view name;
            std::vector<std::pair<std::string_view, std::string_view>> attributes;
            bool closing = false;  ///< An end tag.
            bool empty = false;    ///< Ends in `/>`.
        };

        /// The tags of an XML document in turn, skipping text, comments,
        /// processing instructions, declarations and CDATA.
        struct TagReader {
            std::string_view xml;
            std::size_t at = 0;

            /// The next tag; nothing at the end, and false in `ok` when the
            /// document is malformed.
            std::optional<Tag> next(bool& ok) {
                while (true) {
                    const std::size_t open = xml.find('<', at);
                    if (open == std::string_view::npos) {
                        return std::nullopt;
                    }
                    const std::string_view rest = xml.substr(open);
                    const auto skipPast = [&](std::string_view terminator) {
                        const std::size_t end = xml.find(terminator, open);
                        if (end == std::string_view::npos) {
                            ok = false;
                            return false;
                        }
                        at = end + terminator.size();
                        return true;
                    };
                    if (rest.starts_with("<!--")) {
                        if (!skipPast("-->")) {
                            return std::nullopt;
                        }
                        continue;
                    }
                    if (rest.starts_with("<![CDATA[")) {
                        if (!skipPast("]]>")) {
                            return std::nullopt;
                        }
                        continue;
                    }
                    if (rest.starts_with("<?")) {
                        if (!skipPast("?>")) {
                            return std::nullopt;
                        }
                        continue;
                    }
                    if (rest.starts_with("<!")) {
                        if (!skipPast(">")) {
                            return std::nullopt;
                        }
                        continue;
                    }
                    return tag(open, ok);
                }
            }

            std::optional<Tag> tag(std::size_t open, bool& ok) {
                Tag out;
                std::size_t i = open + 1;
                if (i < xml.size() && xml[i] == '/') {
                    out.closing = true;
                    ++i;
                }
                const std::size_t nameStart = i;
                while (i < xml.size() && !isSpace(xml[i]) && xml[i] != '>' && xml[i] != '/') {
                    ++i;
                }
                out.name = xml.substr(nameStart, i - nameStart);
                while (true) {
                    while (i < xml.size() && isSpace(xml[i])) {
                        ++i;
                    }
                    if (i >= xml.size()) {
                        ok = false;
                        return std::nullopt;
                    }
                    if (xml[i] == '>') {
                        at = i + 1;
                        return out;
                    }
                    if (xml[i] == '/' && i + 1 < xml.size() && xml[i + 1] == '>') {
                        out.empty = true;
                        at = i + 2;
                        return out;
                    }
                    const std::size_t attributeStart = i;
                    while (i < xml.size() && xml[i] != '=' && !isSpace(xml[i]) && xml[i] != '>') {
                        ++i;
                    }
                    const std::string_view attribute = xml.substr(attributeStart, i - attributeStart);
                    while (i < xml.size() && isSpace(xml[i])) {
                        ++i;
                    }
                    if (i >= xml.size() || xml[i] != '=') {
                        ok = false;
                        return std::nullopt;
                    }
                    ++i;
                    while (i < xml.size() && isSpace(xml[i])) {
                        ++i;
                    }
                    if (i >= xml.size() || (xml[i] != '"' && xml[i] != '\'')) {
                        ok = false;
                        return std::nullopt;
                    }
                    const char quote = xml[i];
                    const std::size_t valueEnd = xml.find(quote, i + 1);
                    if (valueEnd == std::string_view::npos) {
                        ok = false;
                        return std::nullopt;
                    }
                    out.attributes.emplace_back(attribute, xml.substr(i + 1, valueEnd - i - 1));
                    i = valueEnd + 1;
                }
            }
        };

        /// The centre lines of the element with id `id` in `document`.
        std::optional<CentreLines> glyphInDocument(std::string_view document, const std::string& id) {
            TagReader reader{document};
            std::vector<Style> stack{Style{}};
            CentreLines out;
            std::optional<double> width;
            bool found = false;
            bool ok = true;
            while (const auto tag = reader.next(ok)) {
                if (tag->closing) {
                    if (stack.size() <= 1) {
                        return std::nullopt;
                    }
                    stack.pop_back();
                    continue;
                }
                Style style = stack.back();
                std::string_view d;
                bool hasD = false;
                for (const auto& [name, value] : tag->attributes) {
                    if (name == "id" && value == id) {
                        style.inGlyph = true;
                        found = true;
                    } else if (name == "style") {
                        applyStyleAttribute(style, value);
                    } else if (name == "d") {
                        d = value;
                        hasD = true;
                    } else {
                        applyProperty(style, name, value);
                    }
                }
                if (style.inGlyph) {
                    static constexpr std::string_view containers[] = {"g", "svg", "defs", "title", "desc", "metadata"};
                    const bool container = std::ranges::find(containers, tag->name) != std::end(containers);
                    if (tag->name == "path") {
                        if (!hasD || style.transformed || !style.fillNone || !style.stroked || !(style.width > 0.0)) {
                            return std::nullopt;
                        }
                        if (width && *width != style.width) {
                            return std::nullopt;
                        }
                        width = style.width;
                        auto paths = parsePath(d);
                        if (!paths) {
                            return std::nullopt;
                        }
                        for (auto& path : *paths) {
                            out.paths.push_back(std::move(path));
                        }
                    } else if (!container || (tag->name == "g" && style.transformed)) {
                        return std::nullopt;  // drawn some other way
                    }
                }
                if (!tag->empty) {
                    stack.push_back(style);
                }
            }
            if (!ok || !found || !width) {
                return std::nullopt;
            }
            out.width = *width;
            // SVG has y down; font units have it up.
            const geo::Matrix<3, 3, double> flip = geo::scaleMatrix(Point{1.0, -1.0});
            for (auto& path : out.paths) {
                for (auto& edge : path.edges) {
                    edge = std::visit([&](const auto& e) -> geo::BRep2d::Edge { return e.transformed(flip); }, edge);
                }
            }
            return out;
        }

    }  // namespace

    std::optional<std::vector<geo::BRep2d::Loop>> parsePath(std::string_view d) {
        PathLexer lexer{d};
        std::vector<geo::BRep2d::Loop> out;
        geo::BRep2d::Loop loop;
        Point current;
        Point start;
        Point lastControl;          // the last cubic's (or quadratic's) second control point
        char lastCommand = 0;
        bool open = false;          // a subpath has begun
        bool drew = false;          // and has a drawing command

        const auto finish = [&] {
            if (open && drew && loop.edges.empty()) {
                loop.edges.emplace_back(geo::Line2d{start, start});
            }
            if (!loop.edges.empty()) {
                out.push_back(std::move(loop));
            }
            loop = {};
            open = false;
            drew = false;
        };
        const auto begin = [&] {
            if (!open) {
                open = true;
                start = current;
            }
            drew = true;
        };
        const auto lineTo = [&](const Point& p) {
            begin();
            if (p != current) {
                loop.edges.emplace_back(geo::Line2d{current, p});
            }
            current = p;
        };
        const auto cubicTo = [&](const Point& c1, const Point& c2, const Point& p) {
            begin();
            loop.edges.emplace_back(geo::Bezier2d{current, c1, c2, p});
            lastControl = c2;
            current = p;
        };

        char command = 0;
        while (true) {
            lexer.skipSeparators();
            if (lexer.at >= d.size()) {
                break;
            }
            const char c = d[lexer.at];
            if (std::isalpha(static_cast<unsigned char>(c))) {
                command = c;
                ++lexer.at;
            } else if (command == 0 || command == 'Z' || command == 'z') {
                return std::nullopt;  // numbers with no command
            }
            const bool relative = std::islower(static_cast<unsigned char>(command)) != 0;
            const Point base = relative ? current : Point{};
            const auto at = [&](const Point& p) {
                return relative ? current + p : p;
            };
            switch (std::toupper(static_cast<unsigned char>(command))) {
                case 'M': {
                    const auto p = lexer.point();
                    if (!p) {
                        return std::nullopt;
                    }
                    finish();
                    current = base + *p;
                    open = true;
                    start = current;
                    // Further pairs are lines.
                    command = relative ? 'l' : 'L';
                    break;
                }
                case 'L': {
                    const auto p = lexer.point();
                    if (!p) {
                        return std::nullopt;
                    }
                    lineTo(at(*p));
                    break;
                }
                case 'H': {
                    const auto x = lexer.number();
                    if (!x) {
                        return std::nullopt;
                    }
                    lineTo({relative ? current.x() + *x : *x, current.y()});
                    break;
                }
                case 'V': {
                    const auto y = lexer.number();
                    if (!y) {
                        return std::nullopt;
                    }
                    lineTo({current.x(), relative ? current.y() + *y : *y});
                    break;
                }
                case 'C': {
                    const auto c1 = lexer.point();
                    const auto c2 = c1 ? lexer.point() : std::nullopt;
                    const auto p = c2 ? lexer.point() : std::nullopt;
                    if (!p) {
                        return std::nullopt;
                    }
                    cubicTo(at(*c1), at(*c2), at(*p));
                    break;
                }
                case 'S': {
                    const auto c2 = lexer.point();
                    const auto p = c2 ? lexer.point() : std::nullopt;
                    if (!p) {
                        return std::nullopt;
                    }
                    const bool follows = std::toupper(static_cast<unsigned char>(lastCommand)) == 'C' ||
                                         std::toupper(static_cast<unsigned char>(lastCommand)) == 'S';
                    const Point c1 = follows ? current * 2.0 - lastControl : current;
                    cubicTo(c1, at(*c2), at(*p));
                    break;
                }
                case 'Q':
                case 'T': {
                    const bool smooth = std::toupper(static_cast<unsigned char>(command)) == 'T';
                    std::optional<Point> control;
                    if (!smooth) {
                        const auto q = lexer.point();
                        if (!q) {
                            return std::nullopt;
                        }
                        control = at(*q);
                    } else {
                        const char last = static_cast<char>(std::toupper(static_cast<unsigned char>(lastCommand)));
                        control = last == 'Q' || last == 'T' ? current * 2.0 - lastControl : current;
                    }
                    const auto p = lexer.point();
                    if (!p) {
                        return std::nullopt;
                    }
                    const Point end = at(*p);
                    const Point from = current;
                    cubicTo(from + (*control - from) * (2.0 / 3.0), end + (*control - end) * (2.0 / 3.0), end);
                    lastControl = *control;  // the quadratic's, for a following T
                    break;
                }
                case 'Z': {
                    if (open) {
                        drew = true;
                        if (current != start) {
                            loop.edges.emplace_back(geo::Line2d{current, start});
                        }
                    }
                    current = start;
                    finish();
                    break;
                }
                default:
                    return std::nullopt;  // elliptical arcs, and anything unknown
            }
            lastCommand = command;
        }
        finish();
        return out;
    }

    std::optional<CentreLines> centreLines(std::span<const unsigned char> table, unsigned glyph) {
        if (table.size() < 10 || readBig(table, 0, 2) != 0) {
            return std::nullopt;
        }
        const std::size_t list = readBig(table, 2, 4);
        if (list + 2 > table.size()) {
            return std::nullopt;
        }
        const std::size_t count = readBig(table, list, 2);
        if (list + 2 + count * 12 > table.size()) {
            return std::nullopt;
        }
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t record = list + 2 + i * 12;
            const unsigned first = readBig(table, record, 2);
            const unsigned last = readBig(table, record + 2, 2);
            if (glyph < first || glyph > last) {
                continue;
            }
            const std::size_t offset = list + readBig(table, record + 4, 4);
            const std::size_t length = readBig(table, record + 8, 4);
            if (offset > table.size() || length > table.size() - offset) {
                return std::nullopt;
            }
            const auto bytes = table.subspan(offset, length);
            if (bytes.size() >= 2 && bytes[0] == 0x1F && bytes[1] == 0x8B) {
                return std::nullopt;  // gzip-compressed
            }
            const std::string_view document(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            return glyphInDocument(document, "glyph" + std::to_string(glyph));
        }
        return std::nullopt;
    }

}  // namespace qicad::detail::svg
