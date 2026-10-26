// Worksheets (`.kicad_wks`): reading, writing and the geometry and legacy
// text helpers.
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "detail/files.hpp"
#include "detail/image_resolution.hpp"
#include "detail/layout.hpp"
#include "detail/paths.hpp"
#include "detail/sexpr_bind.hpp"
#include "detail/sexpr_encode.hpp"
#include "detail/sexpr_io.hpp"
#include "detail/unrecognized.hpp"
#include "detail/writer.hpp"
#include "kicad/io.hpp"

namespace kicad {

    namespace {

        namespace fs = std::filesystem;
        using detail::keep;
        using detail::node_of;
        using detail::quoted;
        using detail::unrecognized;

        namespace sx = detail::sx;
        using sexpr::List;
        using sexpr::Node;
        using sx::describe;
        using sx::Members;
        using sx::where;

        constexpr std::array<std::pair<std::string_view, worksheet::Anchor>, 4> anchors = {{
            {"rbcorner", worksheet::Anchor::RightBottom},
            {"rtcorner", worksheet::Anchor::RightTop},
            {"lbcorner", worksheet::Anchor::LeftBottom},
            {"ltcorner", worksheet::Anchor::LeftTop},
        }};

        constexpr std::array<std::pair<std::string_view, worksheet::Pages>, 2> page_options = {{
            {"page1only", worksheet::Pages::FirstOnly},
            {"notonpage1", worksheet::Pages::AllButFirst},
        }};

        template <class E, std::size_t N>
        std::string_view spelling_of(const std::array<std::pair<std::string_view, E>, N>& table, E value) {
            for (const auto& [name, v] : table) {
                if (v == value) {
                    return name;
                }
            }
            return {};
        }

    }  // namespace

    std::string_view worksheet::to_string(worksheet::Anchor anchor) noexcept {
        return spelling_of(anchors, anchor);
    }

    std::string_view worksheet::to_string(worksheet::Pages pages) noexcept {
        return spelling_of(page_options, pages);
    }

    Worksheet Worksheet::make_new() {
        return Worksheet{};
    }

    Point worksheet::resolve_coordinate(const worksheet::Coordinate& coordinate, const worksheet::Setup& setup, const Size& page, std::int64_t copy,
                                        double increment_x, double increment_y) {
        const double x = coordinate.x + static_cast<double>(copy) * increment_x;
        const double y = coordinate.y + static_cast<double>(copy) * increment_y;
        const double left = setup.left_margin;
        const double top = setup.top_margin;
        const double right = page.width - setup.right_margin;
        const double bottom = page.height - setup.bottom_margin;
        switch (coordinate.anchor) {
            case worksheet::Anchor::LeftTop:
                return {left + x, top + y};
            case worksheet::Anchor::RightTop:
                return {right - x, top + y};
            case worksheet::Anchor::LeftBottom:
                return {left + x, bottom - y};
            case worksheet::Anchor::RightBottom:
                break;
        }
        return {right - x, bottom - y};
    }

    namespace {

        /// The paired-tilde overbar notation converted to `~{TEXT}`.
        std::string convert_overbars(std::string_view text) {
            if (text == "~" || text.find("~{") != std::string_view::npos) {
                return std::string(text);
            }
            std::string out;
            out.reserve(text.size() + 4);
            bool open = false;
            for (std::size_t i = 0; i < text.size(); ++i) {
                const char ch = text[i];
                if (ch == '~') {
                    if (i + 1 < text.size() && text[i + 1] == '~') {
                        out.push_back('~');
                        ++i;
                    } else {
                        out += open ? "}" : "~{";
                        open = !open;
                    }
                    continue;
                }
                if (open && (ch == ' ' || ch == '}' || ch == ')')) {
                    out.push_back('}');
                    open = false;
                }
                out.push_back(ch);
            }
            if (open) {
                out.push_back('}');
            }
            return out;
        }

        /// The percent substitutions converted to `${VARIABLE}` references; other
        /// percent sequences are consumed.
        std::string convert_percents(std::string_view text) {
            std::string out;
            out.reserve(text.size());
            for (std::size_t i = 0; i < text.size(); ++i) {
                if (text[i] != '%') {
                    out.push_back(text[i]);
                    continue;
                }
                if (i + 1 == text.size()) {
                    break;  // a final lone percent sign
                }
                const char key = text[++i];
                if (key == '%') {
                    out.push_back('%');
                    continue;
                }
                if (key == 'C') {
                    // Consumes the character after it; only 0..8 name a comment.
                    if (i + 1 < text.size()) {
                        const char digit = text[++i];
                        if (digit >= '0' && digit <= '8') {
                            out += "${COMMENT";
                            out.push_back(static_cast<char>(digit + 1));
                            out += "}";
                        }
                    }
                    continue;
                }
                std::string_view name;
                switch (key) {
                    case 'D':
                        name = "ISSUE_DATE";
                        break;
                    case 'R':
                        name = "REVISION";
                        break;
                    case 'K':
                        name = "KICAD_VERSION";
                        break;
                    case 'Z':
                        name = "PAPER";
                        break;
                    case 'S':
                        name = "#";
                        break;
                    case 'N':
                        name = "##";
                        break;
                    case 'F':
                        name = "FILENAME";
                        break;
                    case 'L':
                        name = "LAYER";
                        break;
                    case 'P':
                        name = "SHEETPATH";
                        break;
                    case 'Y':
                        name = "COMPANY";
                        break;
                    case 'T':
                        name = "TITLE";
                        break;
                    default:
                        break;
                }
                if (!name.empty()) {
                    out += "${";
                    out += name;
                    out += "}";
                }
            }
            return out;
        }

    }  // namespace

    std::string worksheet::convert_legacy_text(std::string_view text) {
        return convert_percents(convert_overbars(text));
    }

    // --- binding ---------------------------------------------------------------------

    namespace {

        /// A copy of a list without comments, at any depth: comments are not
        /// worksheet data.
        List without_comments(const List& list) {
            List out(list.head);
            out.position = list.position;
            for (const auto& arg : list.args) {
                if (arg.is_comment()) {
                    continue;
                }
                out.args.push_back(arg.is_list() ? Node(without_comments(arg.list())) : arg);
            }
            return out;
        }

        class Binder {
        public:
            explicit Binder(detail::ParseContext& pc) : pc_(pc), c_(pc) {}

            Result<Worksheet> document(const std::vector<Node>& nodes) {
                const List* found = nullptr;
                for (const auto& node : nodes) {
                    if (node.is_comment()) {
                        continue;
                    }
                    if (node.is_atom()) {
                        return std::unexpected(Error{
                            ErrorCode::InvalidSyntax, where("(document)", node.position()) + ": unexpected " + describe(node) + " outside the root list"});
                    }
                    if (found) {
                        return std::unexpected(
                            Error{ErrorCode::InvalidSyntax, where("(document)", node.position()) + ": the document has more than one root list"});
                    }
                    found = &node.list();
                }
                if (!found) {
                    return std::unexpected(Error{ErrorCode::MissingRequiredField, "(document): the document has no root list"});
                }
                Worksheet out;
                if (found->head == "kicad_wks") {
                    out.root = worksheet::Root::KicadWks;
                } else if (found->head == "drawing_sheet") {
                    out.root = worksheet::Root::DrawingSheet;
                } else if (found->head == "page_layout") {
                    out.root = worksheet::Root::PageLayout;
                } else {
                    return std::unexpected(Error{
                        ErrorCode::InvalidValue,
                        where("(document)", found->position) + ": (" + found->head + " ...) is not a worksheet; expected (kicad_wks ...)"});
                }
                const List root = without_comments(*found);
                root_ = root.head;
                bind_root(root, out);
                if (pc_.failed()) {
                    return std::unexpected(*pc_.fatal());
                }
                return out;
            }

        private:
            // --- root ----------------------------------------------------------------------

            /// The declared version: the first child must be a version record, and
            /// of several the last one wins.
            void bind_version(const List& root, Worksheet& out) {
                const bool versioned = out.root != worksheet::Root::PageLayout;
                out.version = versioned ? worksheet::versions::current : 0;
                bool found = false;
                for (std::size_t i = 0; i < root.args.size() && !pc_.failed(); ++i) {
                    const Node& node = root.args[i];
                    if (!node.is_list() || node.list().head != "version") {
                        continue;
                    }
                    const List& v = node.list();
                    const std::string path = root_ + "/version";
                    if (!found && i != 0) {
                        pc_.report(ErrorCode::InvalidValue, where(path, v.position), "(version ...) must immediately follow " + root_);
                    }
                    found = true;
                    if (const auto version = sx::single_integer(c_, v, path)) {
                        out.version = *version;
                    }
                }
                if (!found && versioned) {
                    pc_.report(ErrorCode::MissingRequiredField, where(root_, root.position), "(" + root_ + " ...) requires a (version ...) record");
                }
                if (out.version > worksheet::versions::current) {
                    pc_.report(ErrorCode::UnsupportedVersion, root_ + "/version",
                               "format version " + std::to_string(out.version) + " is newer than the newest supported version " +
                                   std::to_string(worksheet::versions::current));
                }
                c_.version = out.version;
            }

            void bind_root(const List& root, Worksheet& out) {
                // The version decides how items are read, so it is settled first.
                bind_version(root, out);
                std::size_t item_index = 0;
                std::size_t setup_index = 0;
                for (std::size_t i = 0; i < root.args.size() && !pc_.failed(); ++i) {
                    const Node& node = root.args[i];
                    if (node.is_atom()) {
                        pc_.report(ErrorCode::InvalidValue, where(root_, node.position()), "unexpected " + describe(node) + " in (" + root_ + " ...)");
                        out.items.push_back(unrecognized(node));
                        continue;
                    }
                    const List& l = node.list();
                    if (l.head == "version") {
                        continue;
                    }
                    if (l.head == "generator" || l.head == "generator_version") {
                        if (auto v = sx::single_string(c_, l, root_ + "/" + l.head)) {
                            (l.head == "generator" ? out.generator : out.generator_version) = std::move(*v);
                        }
                        continue;
                    }
                    if (l.head == "setup") {
                        // Applied in order on top of the settings so far.
                        setup(l, root_ + "/setup[" + std::to_string(setup_index++) + "]", out.setup);
                        continue;
                    }
                    const std::string path = root_ + "/" + l.head + "[" + std::to_string(item_index) + "]";
                    std::optional<worksheet::Item> item;
                    if (l.head == "line") {
                        item = segment<worksheet::Line>(l, path);
                    } else if (l.head == "rect") {
                        item = segment<worksheet::Rect>(l, path);
                    } else if (l.head == "polygon") {
                        item = polygon(l, path);
                    } else if (l.head == "bitmap") {
                        item = bitmap(l, path);
                    } else if (l.head == "tbtext") {
                        item = text(l, path);
                    } else {
                        pc_.report(ErrorCode::InvalidValue, where(root_, l.position),
                                   "unknown record (" + l.head + " ...); expected setup, line, rect, polygon, bitmap or tbtext");
                        out.items.push_back(unrecognized(node));
                        continue;
                    }
                    ++item_index;
                    if (item) {
                        out.items.push_back(std::move(*item));
                    } else {
                        out.items.push_back(unrecognized(node));  // kept verbatim (lenient)
                    }
                }
            }

            // --- members ---------------------------------------------------------------------

            /// Run the member handlers, keeping unclaimed children in `extra` and
            /// reporting the unknown ones.
            void run(Members& m, std::size_t first, Extra& extra, const std::string& owner) {
                m.run(first, [&](const Node& n) {
                    if (!m.handles(n)) {
                        pc_.report(ErrorCode::InvalidValue, where(m.path(), n.position()), "unknown member " + describe(n) + " in (" + owner + " ...)");
                    }
                    extra.push_back(keep(n));
                });
            }

            // Value members.  A later valid value replaces an earlier one; an invalid
            // one leaves it as it was.

            template <class T>
            void number(Members& m, std::string head, T& out) {
                m.on(std::move(head), [this, &out](const List& l, const std::string& path) {
                    const auto v = sx::single_number(c_, l, path);
                    if (v) {
                        out = *v;
                    }
                    return v.has_value();
                });
            }

            void integer(Members& m, std::string head, std::optional<std::int64_t>& out) {
                m.on(std::move(head), [this, &out](const List& l, const std::string& path) {
                    const auto v = sx::single_integer(c_, l, path);
                    if (v) {
                        out = *v;
                    }
                    return v.has_value();
                });
            }

            template <class T>
            void string(Members& m, std::string head, T& out) {
                m.on(std::move(head), [this, &out](const List& l, const std::string& path) {
                    auto v = sx::single_string(c_, l, path);
                    if (v) {
                        out = std::move(*v);
                    }
                    return v.has_value();
                });
            }

            void size(Members& m, std::string head, auto& out) {
                m.on(std::move(head), [this, &out](const List& l, const std::string& path) {
                    const auto v = sx::point(c_, l, path);
                    if (v) {
                        out = Size{v->x, v->y};
                    }
                    return v.has_value();
                });
            }

            std::optional<worksheet::Coordinate> coordinate(const List& l, const std::string& path) {
                if (!sx::arity(c_, l, path, 2, 3)) {
                    return std::nullopt;
                }
                const auto x = sx::number(c_, l.args[0], path);
                const auto y = sx::number(c_, l.args[1], path);
                if (!x || !y) {
                    return std::nullopt;
                }
                worksheet::Coordinate out{*x, *y, worksheet::Anchor::RightBottom};
                if (l.args.size() == 3) {
                    const auto anchor = keyword(l.args[2], path, anchors, "anchor");
                    if (!anchor) {
                        return std::nullopt;
                    }
                    out.anchor = *anchor;
                }
                return out;
            }

            void coordinate_member(Members& m, std::string head, std::optional<worksheet::Coordinate>& out) {
                m.on(std::move(head), [this, &out](const List& l, const std::string& path) {
                    const auto v = coordinate(l, path);
                    if (v) {
                        out = *v;
                    }
                    return v.has_value();
                });
            }

            /// A grammar keyword: an unquoted atom from `table`.
            template <class E, std::size_t N>
            std::optional<E> keyword(const Node& n, const std::string& path, const std::array<std::pair<std::string_view, E>, N>& table,
                                     std::string_view what) {
                if (n.is_atom() && !n.atom().quoted) {
                    for (const auto& [name, value] : table) {
                        if (n.atom().value == name) {
                            return value;
                        }
                    }
                }
                std::string allowed;
                for (const auto& [name, value] : table) {
                    allowed += (allowed.empty() ? "" : ", ") + std::string(name);
                }
                pc_.report(ErrorCode::InvalidValue, where(path, n.position()),
                           describe(n) + " is not a valid " + std::string(what) + " (expected " + allowed + ", unquoted)");
                return std::nullopt;
            }

            void common(Members& m, worksheet::ItemBase& item) {
                m.allow_repeats();
                string(m, "name", item.name);
                string(m, "comment", item.comment);
                m.on("option", [this, &item](const List& l, const std::string& path) {
                    if (!sx::arity(c_, l, path, 1, 1)) {
                        return false;
                    }
                    const auto pages = keyword(l.args[0], path, page_options, "page option");
                    if (pages) {
                        item.pages = *pages;
                    }
                    return pages.has_value();
                });
                m.on("repeat", [this, &item](const List& l, const std::string& path) {
                    auto count = sx::single_integer(c_, l, path);
                    if (!count) {
                        return false;
                    }
                    if (*count < 1 || *count > 100) {
                        pc_.report(ErrorCode::OutOfRange, where(path, l.position), "repeat count " + std::to_string(*count) + " is not in the range 1..100");
                        if (pc_.failed()) {
                            return false;
                        }
                        count = std::clamp<std::int64_t>(*count, 1, 100);
                    }
                    item.repeat = count;
                    return true;
                });
                number(m, "incrx", item.increment_x);
                number(m, "incry", item.increment_y);
            }

            template <class T>
            std::optional<T> segment(const List& l, const std::string& path) {
                T item;
                Members m(c_, l, path);
                common(m, item);
                coordinate_member(m, "start", item.start);
                coordinate_member(m, "end", item.end);
                number(m, "linewidth", item.line_width);
                run(m, 0, item.extra, l.head);
                if (!m.valid()) {
                    return std::nullopt;
                }
                return item;
            }

            std::optional<Color> color(const List& l, const std::string& path) {
                const auto c = sx::color(c_, l, path);
                if (!c) {
                    return std::nullopt;
                }
                for (const auto component : {c->r, c->g, c->b}) {
                    if (component < 0 || component > 255) {
                        pc_.report(ErrorCode::OutOfRange, where(path, l.position),
                                   "colour component " + std::to_string(component) + " is not in the range 0..255");
                        return std::nullopt;
                    }
                }
                if (c->a < 0.0 || c->a > 1.0) {
                    pc_.report(ErrorCode::OutOfRange, where(path, l.position), "opacity " + sexpr::format_number(c->a) + " is not in the range 0..1");
                    return std::nullopt;
                }
                return c;
            }

            /// A `(font ...)` record, applied on top of `f`.
            void font(const List& l, const std::string& path, worksheet::Font& f) {
                Members m(c_, l, path);
                m.allow_repeats();
                string(m, "face", f.face);
                size(m, "size", f.size);
                number(m, "linewidth", f.line_width);
                m.on_atom("bold", [&f] { f.bold = true; });
                m.on_atom("italic", [&f] { f.italic = true; });
                m.on("color", [this, &f](const List& s, const std::string& at) {
                    const auto v = color(s, at);
                    if (v) {
                        f.color = *v;
                    }
                    return v.has_value();
                });
                run(m, 0, f.extra, "font");
            }

            /// A `(justify ...)` record, applied in order on top of the text's
            /// alignment: `center` centres both axes.
            bool justify(const List& l, const std::string& path, worksheet::Text& t) {
                if (!sx::arity(c_, l, path, 0, l.args.size())) {
                    return false;
                }
                auto horizontal = t.horizontal;
                auto vertical = t.vertical;
                for (const auto& a : l.args) {
                    const std::string& v = a.atom().value;
                    if (a.atom().quoted) {
                        // A quoted word is a string, not a keyword: an error below.
                    } else if (v == "left") {
                        horizontal = HorizontalJustify::Left;
                        continue;
                    } else if (v == "right") {
                        horizontal = HorizontalJustify::Right;
                        continue;
                    } else if (v == "center") {
                        horizontal = HorizontalJustify::Center;
                        vertical = VerticalJustify::Center;
                        continue;
                    } else if (v == "top") {
                        vertical = VerticalJustify::Top;
                        continue;
                    } else if (v == "bottom") {
                        vertical = VerticalJustify::Bottom;
                        continue;
                    }
                    pc_.report(ErrorCode::InvalidValue, where(path, a.position()),
                               describe(a) + " is not a justification (expected left, center, right, top or bottom, unquoted)");
                    return false;
                }
                t.horizontal = horizontal;
                t.vertical = vertical;
                return true;
            }

            std::optional<worksheet::Text> text(const List& l, const std::string& path) {
                if (!sx::positional(c_, l, path, 0, "the text")) {
                    return std::nullopt;
                }
                worksheet::Text t;
                t.text = l.args[0].atom().value;
                if (c_.version < worksheet::versions::first_versioned) {
                    t.text = worksheet::convert_legacy_text(t.text);
                }
                Members m(c_, l, path);
                common(m, t);
                coordinate_member(m, "pos", t.pos);
                m.on("font", [this, &t](const List& f, const std::string& at) {
                    font(f, at, t.font);
                    return true;
                });
                m.on("justify", [this, &t](const List& j, const std::string& at) { return justify(j, at, t); });
                number(m, "rotate", t.rotation);
                number(m, "maxlen", t.max_length);
                number(m, "maxheight", t.max_height);
                integer(m, "incrlabel", t.increment_label);
                run(m, 1, t.extra, "tbtext");
                if (!m.valid()) {
                    return std::nullopt;
                }
                return t;
            }

            std::optional<worksheet::Polygon> polygon(const List& l, const std::string& path) {
                worksheet::Polygon p;
                Members m(c_, l, path);
                common(m, p);
                coordinate_member(m, "pos", p.pos);
                number(m, "rotate", p.rotation);
                number(m, "linewidth", p.line_width);
                m.on("pts", [this, &p](const List& pts, const std::string& at) {
                    std::vector<Point> contour;
                    for (std::size_t i = 0; i < pts.args.size(); ++i) {
                        const Node& a = pts.args[i];
                        if (!a.is_list() || a.list().head != "xy") {
                            pc_.report(ErrorCode::InvalidValue, where(at, a.position()), "(pts ...) contains only (xy X Y) points, found " + describe(a));
                            return false;
                        }
                        const auto point = sx::point(c_, a.list(), at + "/xy[" + std::to_string(i) + "]");
                        if (!point) {
                            return false;
                        }
                        contour.push_back(*point);
                    }
                    if (contour.size() < 3) {
                        pc_.report(ErrorCode::InvalidDimensions, where(at, pts.position),
                                   "a polygon contour needs at least three points, found " + std::to_string(contour.size()));
                        return false;
                    }
                    p.contours.push_back(std::move(contour));
                    return true;
                });
                run(m, 0, p.extra, "polygon");
                if (!m.valid()) {
                    return std::nullopt;
                }
                return p;
            }

            /// Store image bytes that decode completely; others are reported (and,
            /// leniently, still kept).  A later image replaces an earlier one.
            bool set_image(worksheet::Bitmap& b, std::vector<std::uint8_t> bytes, const List& l, const std::string& path) {
                if (!detail::decode_image(bytes)) {
                    pc_.report(ErrorCode::InvalidValue, where(path, l.position),
                               bytes.empty() ? std::string("the image data is empty")
                                             : std::string("the image data is not a PNG or JPEG image that decodes completely"));
                    if (pc_.failed()) {
                        return false;
                    }
                }
                b.data = std::move(bytes);
                return true;
            }

            std::optional<worksheet::Bitmap> bitmap(const List& l, const std::string& path) {
                worksheet::Bitmap b;
                Members m(c_, l, path);
                common(m, b);
                coordinate_member(m, "pos", b.pos);
                number(m, "scale", b.scale);
                // Historical input with no effect: checked, then dropped.
                m.on("linewidth", [this](const List& w, const std::string& at) { return sx::single_number(c_, w, at).has_value(); });
                m.on("data", [&](const List& d, const std::string& at) {
                    std::string text;
                    for (const auto& a : d.args) {
                        if (!a.is_atom()) {
                            pc_.report(ErrorCode::InvalidValue, where(at, a.position()), "(data ...) holds base64 chunks, found " + describe(a));
                            return false;
                        }
                        text += a.atom().value;
                    }
                    auto bytes = detail::decode_base64(text);
                    if (!bytes) {
                        pc_.report(ErrorCode::InvalidValue, where(at, d.position), "the image data is not valid base64");
                        return false;
                    }
                    return set_image(b, std::vector<std::uint8_t>(bytes->begin(), bytes->end()), d, at);
                });
                m.on("pngdata", [&](const List& d, const std::string& at) {
                    auto bytes = hex_image(d, at);
                    return bytes && set_image(b, std::move(*bytes), d, at);
                });
                run(m, 0, b.extra, "bitmap");
                if (!m.valid()) {
                    return std::nullopt;
                }
                if (!sx::child_index(l, "data") && !sx::child_index(l, "pngdata")) {
                    pc_.report(ErrorCode::MissingRequiredField, where(path, l.position), "the bitmap has no image data");
                    if (pc_.failed()) {
                        return std::nullopt;
                    }
                }
                return b;
            }

            /// `(pngdata (data HEX-BYTE-TEXT ...) ...)`: the bytes of every data
            /// record in order, hexadecimal digit pairs with whitespace ignored.
            std::optional<std::vector<std::uint8_t>> hex_image(const List& l, const std::string& path) {
                std::vector<std::uint8_t> out;
                for (std::size_t i = 0; i < l.args.size(); ++i) {
                    const Node& record = l.args[i];
                    const std::string at = path + "/data[" + std::to_string(i) + "]";
                    if (!record.is_list() || record.list().head != "data") {
                        pc_.report(ErrorCode::InvalidValue, where(path, record.position()),
                                   "(pngdata ...) contains only (data ...) records, found " + describe(record));
                        return std::nullopt;
                    }
                    const List& data = record.list();
                    if (!sx::arity(c_, data, at, 0, data.args.size())) {
                        return std::nullopt;
                    }
                    std::string digits;
                    for (const auto& a : data.args) {
                        for (const char ch : a.atom().value) {
                            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
                                continue;
                            }
                            if (!std::isxdigit(static_cast<unsigned char>(ch))) {
                                pc_.report(ErrorCode::InvalidValue, where(at, a.position()), "image data contains a character that is not a hexadecimal digit");
                                return std::nullopt;
                            }
                            digits.push_back(ch);
                        }
                    }
                    if (digits.size() % 2 != 0) {
                        pc_.report(ErrorCode::InvalidValue, where(at, data.position), "image data has an odd number of hexadecimal digits");
                        return std::nullopt;
                    }
                    for (std::size_t j = 0; j < digits.size(); j += 2) {
                        unsigned value = 0;
                        std::from_chars(digits.data() + j, digits.data() + j + 2, value, 16);
                        out.push_back(static_cast<std::uint8_t>(value));
                    }
                }
                return out;
            }

            /// A `(setup ...)` record, applied on top of `s`.
            void setup(const List& l, const std::string& path, worksheet::Setup& s) {
                Members m(c_, l, path);
                m.allow_repeats();
                size(m, "textsize", s.text_size);
                number(m, "linewidth", s.line_width);
                number(m, "textlinewidth", s.text_line_width);
                number(m, "left_margin", s.left_margin);
                number(m, "right_margin", s.right_margin);
                number(m, "top_margin", s.top_margin);
                number(m, "bottom_margin", s.bottom_margin);
                run(m, 0, s.extra, "setup");
            }

            detail::ParseContext& pc_;
            sx::BindContext c_;
            std::string root_;
        };

        Result<ReadResult<Worksheet>> bind_worksheet(const std::vector<Node>& document, const ReadOptions& options) {
            detail::ParseContext pc(options.validation);
            auto bound = Binder(pc).document(document);
            if (!bound) {
                return std::unexpected(std::move(bound.error()));
            }
            return ReadResult<Worksheet>{std::move(*bound), pc.take_diagnostics()};
        }

        template <class T>
        Result<T> strip_diagnostics(Result<ReadResult<T>> result) {
            if (!result) {
                return std::unexpected(std::move(result.error()));
            }
            return std::move(result->value);
        }

    }  // namespace

    Result<ReadResult<Worksheet>> worksheet_from_sexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options) {
        return bind_worksheet(document, options);
    }

    Result<ReadResult<Worksheet>> parse_worksheet(std::string_view text, const ReadOptions& options) {
        if (text.starts_with("\xEF\xBB\xBF")) {
            text.remove_prefix(3);  // UTF-8 byte-order mark
        }
        auto document = sexpr::parse(text);
        if (!document) {
            return std::unexpected(document.error());
        }
        return bind_worksheet(*document, options);
    }

    Result<Worksheet> parse_worksheet(std::string_view text) {
        return strip_diagnostics(parse_worksheet(text, ReadOptions{}));
    }

    Result<ReadResult<Worksheet>> read_worksheet(const std::filesystem::path& path, const ReadOptions& options) {
        if (path.extension() != ".kicad_wks") {
            return std::unexpected(Error{ErrorCode::InvalidFileName, quoted(path) + ": file name must end in \".kicad_wks\""});
        }
        auto text = detail::read_file(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = parse_worksheet(*text, options);
        if (!result) {
            return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
        }
        return result;
    }

    Result<Worksheet> read_worksheet(const std::filesystem::path& path) {
        return strip_diagnostics(read_worksheet(path, ReadOptions{}));
    }

    // --- writing ---------------------------------------------------------------------

    namespace {

        /// Base64 chunk length in written `(data ...)` records.
        constexpr std::size_t base64_chunk = 76;

        class WksEncoder : public sx::Encoder {
        public:
            explicit WksEncoder(std::vector<Error>& violations) : violations_(violations) {}

            Result<std::vector<Node>> document(const Worksheet& w) {
                List root("kicad_wks");
                root.add(List("version").integer(worksheet::versions::current));
                // A writer identifies itself, whoever produced the file read.
                root.add(string_form("generator", "kicad_rw"));
                root.add(string_form("generator_version", KICAD_RW_VERSION));
                root.add(setup(w.setup));
                std::size_t index = 0;
                for (const auto& item : w.items) {
                    std::visit(
                        [&](const auto& v) {
                            using T = std::decay_t<decltype(v)>;
                            if constexpr (std::is_same_v<T, Unrecognized>) {
                                root.add(node_of(v));
                            } else {
                                const std::string path = "kicad_wks/item[" + std::to_string(index) + "]";
                                if constexpr (std::is_same_v<T, worksheet::Line>) {
                                    root.add(segment("line", v, path));
                                } else if constexpr (std::is_same_v<T, worksheet::Rect>) {
                                    root.add(segment("rect", v, path));
                                } else if constexpr (std::is_same_v<T, worksheet::Polygon>) {
                                    root.add(polygon(v, path));
                                } else if constexpr (std::is_same_v<T, worksheet::Bitmap>) {
                                    root.add(bitmap(v, path));
                                } else {
                                    root.add(text(v, path));
                                }
                            }
                        },
                        item);
                    ++index;
                }
                if (error_) {
                    return std::unexpected(*error_);
                }
                return std::vector<Node>{root};
            }

        private:
            void violation(const std::string& path, const std::string& detail) {
                violations_.push_back(Error{ErrorCode::MissingRequiredField, path + ": " + detail});
            }

            /// Kept material: written back as it is, except comments, which a
            /// worksheet writer must not create.
            void extras(List& l, const Extra& extra, const std::string& path) {
                for (const auto& n : extra) {
                    if (std::holds_alternative<Comment>(n)) {
                        fail(ErrorCode::InvalidValue, path + ": a comment cannot be written to a worksheet");
                    }
                    l.add(node_of(n));
                }
            }

            List coordinate(std::string head, const worksheet::Coordinate& c) {
                List l(std::move(head));
                num(l, c.x);
                num(l, c.y);
                if (c.anchor != worksheet::Anchor::RightBottom) {
                    l.symbol(std::string(to_string(c.anchor)));
                }
                return l;
            }

            void required(List& l, std::string head, const std::optional<worksheet::Coordinate>& c, const std::string& path) {
                if (c) {
                    l.add(coordinate(head, *c));
                } else {
                    violation(path, "(" + l.head + " ...) requires a (" + head + " ...) member");
                }
            }

            /// The shared members after the item-specific ones.
            void tail(List& l, const worksheet::ItemBase& b, const std::optional<std::int64_t>& increment_label, const std::string& path) {
                opt_integer(l, "repeat", b.repeat);
                opt_number(l, "incrx", b.increment_x);
                opt_number(l, "incry", b.increment_y);
                opt_integer(l, "incrlabel", increment_label);
                if (b.pages) {
                    List o("option");
                    o.symbol(std::string(to_string(*b.pages)));
                    l.add(std::move(o));
                }
                opt_string(l, "comment", b.comment);
                extras(l, b.extra, path);
            }

            List setup(const worksheet::Setup& s) {
                List l("setup");
                List size("textsize");
                num(size, s.text_size.width);
                num(size, s.text_size.height);
                l.add(std::move(size));
                l.add(number_form("linewidth", s.line_width));
                l.add(number_form("textlinewidth", s.text_line_width));
                l.add(number_form("left_margin", s.left_margin));
                l.add(number_form("right_margin", s.right_margin));
                l.add(number_form("top_margin", s.top_margin));
                l.add(number_form("bottom_margin", s.bottom_margin));
                extras(l, s.extra, "kicad_wks/setup");
                return l;
            }

            template <class T>
            List segment(std::string head, const T& item, const std::string& path) {
                List l(std::move(head));
                l.add(string_form("name", item.name));
                required(l, "start", item.start, path);
                required(l, "end", item.end, path);
                opt_number(l, "linewidth", item.line_width);
                tail(l, item, std::nullopt, path);
                return l;
            }

            List font(const worksheet::Font& f, const std::string& path) {
                List l("font");
                opt_string(l, "face", f.face);
                if (f.size) {
                    List size("size");
                    num(size, f.size->width);
                    num(size, f.size->height);
                    l.add(std::move(size));
                }
                opt_number(l, "linewidth", f.line_width);
                if (f.bold) {
                    l.symbol("bold");
                }
                if (f.italic) {
                    l.symbol("italic");
                }
                if (f.color) {
                    l.add(color(*f.color));
                }
                extras(l, f.extra, path + "/font");
                return l;
            }

            List text(const worksheet::Text& t, const std::string& path) {
                List l("tbtext");
                l.string(t.text);
                l.add(string_form("name", t.name));
                required(l, "pos", t.pos, path);
                if (!t.font.empty()) {
                    l.add(font(t.font, path));
                }
                if (t.horizontal != HorizontalJustify::Left || t.vertical != VerticalJustify::Center) {
                    List j("justify");
                    // `center` centres both axes, so the vertical alignment follows it.
                    if (t.horizontal == HorizontalJustify::Center) {
                        j.symbol("center");
                    } else if (t.horizontal == HorizontalJustify::Right) {
                        j.symbol("right");
                    }
                    if (t.vertical == VerticalJustify::Top) {
                        j.symbol("top");
                    } else if (t.vertical == VerticalJustify::Bottom) {
                        j.symbol("bottom");
                    }
                    l.add(std::move(j));
                }
                opt_number(l, "rotate", t.rotation);
                opt_number(l, "maxlen", t.max_length);
                opt_number(l, "maxheight", t.max_height);
                tail(l, t, t.increment_label, path);
                return l;
            }

            List polygon(const worksheet::Polygon& p, const std::string& path) {
                List l("polygon");
                l.add(string_form("name", p.name));
                required(l, "pos", p.pos, path);
                opt_number(l, "rotate", p.rotation);
                opt_number(l, "linewidth", p.line_width);
                if (p.contours.empty()) {
                    violation(path, "(polygon ...) requires at least one (pts ...) contour");
                }
                for (const auto& contour : p.contours) {
                    List pts("pts");
                    for (const auto& point : contour) {
                        pts.add(point_form("xy", point));
                    }
                    l.add(std::move(pts));
                }
                tail(l, p, std::nullopt, path);
                return l;
            }

            List bitmap(const worksheet::Bitmap& b, const std::string& path) {
                List l("bitmap");
                l.add(string_form("name", b.name));
                required(l, "pos", b.pos, path);
                if (b.scale) {
                    l.add(number_form("scale", *b.scale));
                } else {
                    violation(path, "(bitmap ...) requires a (scale ...) member");
                }
                // The encoded bytes are preserved as they are, whatever their format.
                if (b.data.empty()) {
                    fail(ErrorCode::MissingRequiredField, path + ": a bitmap without image data cannot be written");
                } else if (!detail::decode_image(b.data)) {
                    fail(ErrorCode::InvalidValue, path + ": the bitmap's image data is not a PNG or JPEG image that decodes completely");
                }
                const std::string encoded = detail::encode_base64(b.data);
                List data("data");
                for (std::size_t i = 0; i < encoded.size(); i += base64_chunk) {
                    data.string(encoded.substr(i, base64_chunk));
                }
                l.add(std::move(data));
                tail(l, b, std::nullopt, path);
                return l;
            }

            std::vector<Error>& violations_;
        };

        std::optional<Error> version_problem(std::int64_t version, bool allow_downgrade) {
            if (version > worksheet::versions::current && !allow_downgrade) {
                return Error{
                    ErrorCode::UnsupportedVersion, "kicad_wks/version: format version " + std::to_string(version) +
                                                       " is newer than the newest supported version " + std::to_string(worksheet::versions::current) +
                                                       "; writing would discard information"};
            }
            return std::nullopt;
        }

    }  // namespace

    Result<std::vector<sexpr::Node>> worksheet_to_sexpr(const Worksheet& worksheet, const WriteOptions& options) {
        if (auto error = detail::check_write_options(options)) {
            return std::unexpected(*error);
        }
        if (auto error = version_problem(worksheet.version, options.allow_version_downgrade)) {
            return std::unexpected(*error);
        }
        std::vector<Error> violations;
        auto nodes = WksEncoder(violations).document(worksheet);
        if (!nodes) {
            return std::unexpected(nodes.error());
        }
        if (options.validation == Validation::Strict) {
            if (!violations.empty()) {
                return std::unexpected(violations.front());
            }
            if (auto bound = bind_worksheet(*nodes, ReadOptions{}); !bound) {
                return std::unexpected(bound.error());
            }
        }
        return nodes;
    }

    Result<std::string> serialize_worksheet(const Worksheet& worksheet, const WriteOptions& options) {
        auto nodes = worksheet_to_sexpr(worksheet, options);
        if (!nodes) {
            return std::unexpected(nodes.error());
        }
        return sexpr::write(*nodes, sexpr::WriteStyle{.indent = options.indent});
    }

    Result<void> write_worksheet(const std::filesystem::path& path, const Worksheet& worksheet, const WriteOptions& options) {
        if (path.extension() != ".kicad_wks") {
            return std::unexpected(Error{ErrorCode::InvalidFileName, quoted(path) + ": file name must end in \".kicad_wks\""});
        }
        auto text = serialize_worksheet(worksheet, options);
        if (!text) {
            return std::unexpected(text.error());
        }
        const auto existing_version = [](const fs::path& p) -> std::optional<std::int64_t> {
            const auto existing = read_worksheet(p, ReadOptions{.validation = Validation::Lenient});
            return existing ? std::optional(existing->value.version) : std::nullopt;
        };
        if (auto error = detail::existing_version_problem(path, "worksheet", "format", worksheet::versions::current, options.allow_version_downgrade,
                                                          existing_version)) {
            return std::unexpected(*error);
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written =
            detail::layout::preserving_text(path, std::move(*text), options, detail::layout::sexpr_syntax(),
                                            detail::layout::lenient_reader([](std::string_view t, const ReadOptions& o) { return parse_worksheet(t, o); }));
        return detail::write_file_atomically(path, written);
    }

    std::vector<Error> validate_worksheet(const Worksheet& worksheet) {
        std::vector<Error> problems;
        if (auto error = version_problem(worksheet.version, false)) {
            problems.push_back(*error);
        }
        std::vector<Error> violations;
        auto nodes = WksEncoder(violations).document(worksheet);
        if (!nodes) {
            problems.push_back(nodes.error());
            return problems;
        }
        problems.insert(problems.end(), violations.begin(), violations.end());
        if (auto bound = bind_worksheet(*nodes, ReadOptions{.validation = Validation::Lenient})) {
            problems.insert(problems.end(), bound->diagnostics.begin(), bound->diagnostics.end());
        } else {
            problems.push_back(bound.error());
        }
        if (auto text = sexpr::write(*nodes); !text) {
            problems.push_back(text.error());
        }
        return problems;
    }

}  // namespace kicad
