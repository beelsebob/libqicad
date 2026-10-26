// Internal: binding helpers shared by the S-expression formats (boards and
// schematics) - value readers, member dispatch, and common forms.
#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "detail/reader.hpp"
#include "detail/sexpr.hpp"
#include "detail/unrecognized.hpp"
#include "kicad/drawing.hpp"
#include "kicad/embedded_files.hpp"

namespace kicad::detail::sx {

    using sexpr::Atom;
    using sexpr::List;
    using sexpr::Node;

    /// State shared while binding one document.
    struct BindContext {
        explicit BindContext(ParseContext& context) : pc(context) {}

        ParseContext& pc;
        /// The declared format version of the document.
        std::int64_t version = 0;
        /// Whether `tstamp` is accepted as a spelling of `uuid`.
        bool tstamp_is_uuid = true;
    };

    // --- locations and descriptions ------------------------------------------------

    inline std::string where(const std::string& path, sexpr::Position p) {
        if (p.line == 0) {
            return path;
        }
        return path + " (line " + std::to_string(p.line) + ", column " + std::to_string(p.column) + ")";
    }

    inline std::string describe(const Node& n) {
        if (n.is_comment()) {
            return "a comment";
        }
        if (n.is_list()) {
            return "a list (" + n.list().head + " ...)";
        }
        if (n.atom().quoted) {
            return "the string \"" + n.atom().value + "\"";
        }
        return "the atom " + n.atom().value;
    }

    /// Index of the first direct child list with this head, if any.
    inline std::optional<std::size_t> child_index(const List& l, std::string_view head) {
        for (std::size_t i = 0; i < l.args.size(); ++i) {
            if (l.args[i].is_list() && l.args[i].list().head == head) {
                return i;
            }
        }
        return std::nullopt;
    }

    // --- value readers -------------------------------------------------------------

    inline std::optional<double> number(BindContext& c, const Node& n, const std::string& path) {
        if (!n.is_atom() || n.atom().quoted || !sexpr::is_number(n.atom().value)) {
            c.pc.report(ErrorCode::TypeMismatch, where(path, n.position()), "expected a number, found " + describe(n));
            return std::nullopt;
        }
        std::string_view text = n.atom().value;
        if (text.front() == '+') {
            text.remove_prefix(1);
        }
        double value = 0.0;
        const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
        if (result.ec == std::errc::result_out_of_range || !std::isfinite(value)) {
            c.pc.report(ErrorCode::OutOfRange, where(path, n.position()), "number " + n.atom().value + " is not representable as a finite value");
            return std::nullopt;
        }
        if (result.ec != std::errc{} || result.ptr != text.data() + text.size()) {
            c.pc.report(ErrorCode::TypeMismatch, where(path, n.position()), "malformed number " + n.atom().value);
            return std::nullopt;
        }
        return value;
    }

    inline std::optional<std::int64_t> integer(BindContext& c, const Node& n, const std::string& path) {
        if (!n.is_atom() || n.atom().quoted || !sexpr::is_integer(n.atom().value)) {
            c.pc.report(ErrorCode::TypeMismatch, where(path, n.position()), "expected an integer, found " + describe(n));
            return std::nullopt;
        }
        std::string_view text = n.atom().value;
        if (text.front() == '+') {
            text.remove_prefix(1);
        }
        std::int64_t value = 0;
        const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
        if (result.ec != std::errc{}) {
            c.pc.report(ErrorCode::OutOfRange, where(path, n.position()), "integer " + n.atom().value + " does not fit in 64 bits");
            return std::nullopt;
        }
        return value;
    }

    /// A string-valued field: quoted string or atom.
    inline std::optional<std::string> string(BindContext& c, const Node& n, const std::string& path) {
        if (!n.is_atom()) {
            c.pc.report(ErrorCode::TypeMismatch, where(path, n.position()), "expected a string, found " + describe(n));
            return std::nullopt;
        }
        return n.atom().value;
    }

    /// A keyword from a closed set.
    template <class E>
    inline std::optional<E> keyword(BindContext& c, const Node& n, const std::string& path, std::initializer_list<std::pair<std::string_view, E>> choices) {
        if (!n.is_atom()) {
            c.pc.report(ErrorCode::TypeMismatch, where(path, n.position()), "expected a keyword, found " + describe(n));
            return std::nullopt;
        }
        for (const auto& [name, value] : choices) {
            if (n.atom().value == name) {
                return value;
            }
        }
        std::string allowed;
        for (const auto& [name, value] : choices) {
            allowed += (allowed.empty() ? "" : ", ") + std::string(name);
        }
        c.pc.report(ErrorCode::InvalidValue, where(path, n.position()), "\"" + n.atom().value + "\" is not one of: " + allowed);
        return std::nullopt;
    }

    /// Check that a value form has between min and max arguments, all atoms.
    inline bool arity(BindContext& c, const List& l, const std::string& path, std::size_t min, std::size_t max) {
        for (const auto& a : l.args) {
            if (!a.is_atom()) {
                c.pc.report(ErrorCode::InvalidValue, where(path, a.position()), "(" + l.head + " ...) may only contain values, found " + describe(a));
                return false;
            }
        }
        if (l.args.size() < min || l.args.size() > max) {
            const std::string expected = min == max ? std::to_string(min) : std::to_string(min) + " to " + std::to_string(max);
            c.pc.report(ErrorCode::InvalidDimensions, where(path, l.position),
                        "(" + l.head + " ...) takes " + expected + " value(s), found " + std::to_string(l.args.size()));
            return false;
        }
        return true;
    }

    inline std::optional<double> single_number(BindContext& c, const List& l, const std::string& path) {
        if (!arity(c, l, path, 1, 1)) {
            return std::nullopt;
        }
        return number(c, l.args[0], path);
    }

    inline std::optional<std::int64_t> single_integer(BindContext& c, const List& l, const std::string& path) {
        if (!arity(c, l, path, 1, 1)) {
            return std::nullopt;
        }
        return integer(c, l.args[0], path);
    }

    inline std::optional<std::string> single_string(BindContext& c, const List& l, const std::string& path) {
        if (!arity(c, l, path, 1, 1)) {
            return std::nullopt;
        }
        return string(c, l.args[0], path);
    }

    inline std::optional<StringList> string_list(BindContext& c, const List& l, const std::string& path) {
        if (!arity(c, l, path, 0, l.args.size())) {
            return std::nullopt;
        }
        StringList out;
        for (const auto& a : l.args) {
            out.push_back(a.atom().value);
        }
        return out;
    }

    inline std::optional<Uuid> single_uuid(BindContext& c, const List& l, const std::string& path) {
        auto text = single_string(c, l, path);
        if (!text) {
            return std::nullopt;
        }
        return Uuid(std::move(*text));
    }

    inline std::optional<UuidList> uuid_list(BindContext& c, const List& l, const std::string& path) {
        auto texts = string_list(c, l, path);
        if (!texts) {
            return std::nullopt;
        }
        UuidList out;
        out.reserve(texts->size());
        for (auto& text : *texts) {
            out.emplace_back(std::move(text));
        }
        return out;
    }

    inline std::optional<Point> point(BindContext& c, const List& l, const std::string& path) {
        if (!arity(c, l, path, 2, 2)) {
            return std::nullopt;
        }
        const auto x = number(c, l.args[0], path);
        const auto y = number(c, l.args[1], path);
        if (!x || !y) {
            return std::nullopt;
        }
        return Point{*x, *y};
    }

    inline std::optional<Placement> placement(BindContext& c, const List& l, const std::string& path) {
        if (!arity(c, l, path, 2, 3)) {
            return std::nullopt;
        }
        const auto x = number(c, l.args[0], path);
        const auto y = number(c, l.args[1], path);
        std::optional<double> angle;
        if (l.args.size() == 3) {
            angle = number(c, l.args[2], path);
            if (!angle) {
                return std::nullopt;
            }
        }
        if (!x || !y) {
            return std::nullopt;
        }
        return Placement{*x, *y, angle};
    }

    inline std::optional<Color> color(BindContext& c, const List& l, const std::string& path) {
        if (!arity(c, l, path, 4, 4)) {
            return std::nullopt;
        }
        const auto r = integer(c, l.args[0], path);
        const auto g = integer(c, l.args[1], path);
        const auto b = integer(c, l.args[2], path);
        const auto a = number(c, l.args[3], path);
        if (!r || !g || !b || !a) {
            return std::nullopt;
        }
        return Color{*r, *g, *b, *a};
    }

    /// `(name yes|no)`; with legacy tolerance also `(name)` and `(name true|false)`.
    inline std::optional<bool> boolean(BindContext& c, const List& l, const std::string& path, bool legacy) {
        if (legacy && l.args.empty()) {
            return true;
        }
        if (!arity(c, l, path, 1, 1)) {
            return std::nullopt;
        }
        const std::string& v = l.args[0].atom().value;
        if (v == "yes") {
            return true;
        }
        if (v == "no") {
            return false;
        }
        if (legacy && v == "true") {
            return true;
        }
        if (legacy && v == "false") {
            return false;
        }
        c.pc.report(ErrorCode::InvalidValue, where(path, l.args[0].position()), "\"" + v + "\" is not a boolean (expected yes or no)");
        return std::nullopt;
    }

    // --- member dispatch -----------------------------------------------------------

    using ListHandler = std::function<bool(const List&, const std::string&)>;

    /// Dispatches the children of one list to member handlers.  Children with
    /// no handler, and (in lenient mode) children whose handler failed, go to
    /// `extra` in their original order.
    class Members {
    public:
        Members(BindContext& c, const List& list, std::string path) : c_(c), list_(list), path_(std::move(path)) {}

        Members(const Members&) = delete;
        Members& operator=(const Members&) = delete;

        void on(std::string head, ListHandler handler, bool repeatable = false) {
            lists_.push_back(ListEntry{std::move(head), std::move(handler), repeatable, 0});
        }

        /// A bare keyword atom among the members (legacy flags, via types).
        void on_atom(std::string text, std::function<void()> action) { atoms_.push_back(AtomEntry{std::move(text), std::move(action)}); }

        /// `(name yes|no)` member, plus legacy forms when `legacy` is true.
        void boolean(std::string name, std::optional<bool>& out, bool legacy) {
            on(name, [this, &out, legacy](const List& l, const std::string& path) {
                const auto v = sx::boolean(c_, l, path, legacy);
                if (v) {
                    out = *v;
                }
                return v.has_value();
            });
            if (legacy) {
                on_atom(std::move(name), [&out] { out = true; });
            }
        }

        void number(std::string name, std::optional<double>& out) {
            on(std::move(name), [this, &out](const List& l, const std::string& path) {
                out = single_number(c_, l, path);
                return out.has_value();
            });
        }

        void integer(std::string name, std::optional<std::int64_t>& out) {
            on(std::move(name), [this, &out](const List& l, const std::string& path) {
                out = single_integer(c_, l, path);
                return out.has_value();
            });
        }

        void string(std::string name, std::optional<std::string>& out) {
            on(std::move(name), [this, &out](const List& l, const std::string& path) {
                out = single_string(c_, l, path);
                return out.has_value();
            });
        }

        void strings(std::string name, std::optional<StringList>& out) {
            on(std::move(name), [this, &out](const List& l, const std::string& path) {
                out = string_list(c_, l, path);
                return out.has_value();
            });
        }

        /// `uuid` and (where the format has it) legacy `tstamp`: the last one
        /// encountered wins.
        void uuid(std::optional<Uuid>& out) {
            const auto handler = [this, &out](const List& l, const std::string& path) {
                auto v = single_uuid(c_, l, path);
                if (v) {
                    out = std::move(v);
                }
                return out.has_value();
            };
            on("uuid", handler, /*repeatable=*/true);
            if (c_.tstamp_is_uuid) {
                on("tstamp", handler, /*repeatable=*/true);
            }
        }

        void run(std::size_t first, Extra& extra) {
            run(first, [&extra](const Node& node) { extra.push_back(keep(node)); });
        }

        /// As above, handing each unclaimed (or, leniently, rejected) child to
        /// `unclaimed` in document order.
        void run(std::size_t first, const std::function<void(const Node&)>& unclaimed) {
            for (std::size_t i = first; i < list_.args.size(); ++i) {
                if (c_.pc.failed()) {
                    return;
                }
                const Node& node = list_.args[i];
                if (node.is_comment()) {
                    unclaimed(node);
                    continue;
                }
                if (node.is_atom()) {
                    const Atom& a = node.atom();
                    const auto it = std::ranges::find_if(atoms_, [&](const AtomEntry& e) { return !a.quoted && e.text == a.value; });
                    if (it != atoms_.end()) {
                        it->action();
                    } else {
                        unclaimed(node);
                    }
                    continue;
                }
                const List& child = node.list();
                const auto it = std::ranges::find_if(lists_, [&](const ListEntry& e) { return e.head == child.head; });
                if (it == lists_.end()) {
                    unclaimed(node);
                    continue;
                }
                std::string child_path = path_ + "/" + child.head;
                if (it->repeatable) {
                    child_path += "[" + std::to_string(it->count) + "]";
                }
                ++it->count;
                seen_.insert(child.head);
                if (!it->repeatable && !repeat_all_ && it->count > 1) {
                    c_.pc.report(ErrorCode::DuplicateEntry, where(child_path, child.position), "(" + child.head + " ...) may appear only once");
                    unclaimed(node);
                    continue;
                }
                if (!it->handler(child, child_path)) {
                    unclaimed(node);
                }
            }
        }

        /// Report a missing required member (call after run()).
        void require(std::string_view head) {
            if (!seen_.contains(std::string(head)) && !c_.pc.failed()) {
                c_.pc.report(ErrorCode::MissingRequiredField, where(path_, list_.position),
                             "(" + list_.head + " ...) requires a (" + std::string(head) + " ...) member");
                valid_ = false;
            }
        }

        /// Accept every member more than once: handlers run in source order, so
        /// for a value the last one wins.
        void allow_repeats() noexcept { repeat_all_ = true; }

        /// Whether a child has a handler, so that any problem with it was
        /// reported by that handler (rather than it being unknown).
        [[nodiscard]] bool handles(const Node& node) const {
            if (node.is_list()) {
                return std::ranges::any_of(lists_, [&](const ListEntry& e) { return e.head == node.list().head; });
            }
            return node.is_atom() && !node.atom().quoted && std::ranges::any_of(atoms_, [&](const AtomEntry& e) { return e.text == node.atom().value; });
        }

        [[nodiscard]] bool valid() const noexcept { return valid_ && !c_.pc.failed(); }

        void invalidate() noexcept { valid_ = false; }

        [[nodiscard]] const std::string& path() const noexcept { return path_; }

    private:
        struct ListEntry {
            std::string head;
            ListHandler handler;
            bool repeatable;
            std::size_t count;
        };

        struct AtomEntry {
            std::string text;
            std::function<void()> action;
        };

        BindContext& c_;
        const List& list_;
        std::string path_;
        std::vector<ListEntry> lists_;
        std::vector<AtomEntry> atoms_;
        std::set<std::string> seen_;
        bool repeat_all_ = false;
        bool valid_ = true;
    };

    /// Report a bad positional argument and return false.
    inline bool positional(BindContext& c, const List& l, const std::string& path, std::size_t index, std::string_view what) {
        if (l.args.size() <= index || !l.args[index].is_atom()) {
            const auto pos = l.args.size() > index ? l.args[index].position() : l.position;
            c.pc.report(ErrorCode::MissingRequiredField, where(path, pos),
                        "(" + l.head + " ...) requires " + std::string(what) + " as argument " + std::to_string(index + 1));
            return false;
        }
        return true;
    }

    /// `(arc (start X Y) (mid X Y) (end X Y))` with exactly those three points;
    /// std::nullopt for any other record (which is then kept as it is).
    inline std::optional<PathArc> path_arc(const List& l) {
        if (l.head != "arc" || l.args.size() != 3) {
            return std::nullopt;
        }
        const auto coordinate = [](const Node& n) -> std::optional<double> {
            if (!n.is_atom() || n.atom().quoted || !sexpr::is_number(n.atom().value)) {
                return std::nullopt;
            }
            std::string_view text = n.atom().value;
            if (text.front() == '+') {
                text.remove_prefix(1);
            }
            double value = 0.0;
            const auto r = std::from_chars(text.data(), text.data() + text.size(), value);
            if (r.ec != std::errc{} || r.ptr != text.data() + text.size() || !std::isfinite(value)) {
                return std::nullopt;
            }
            return value;
        };
        const auto at = [&](std::size_t i, std::string_view head) -> std::optional<Point> {
            const Node& n = l.args[i];
            if (!n.is_list() || n.list().head != head || n.list().args.size() != 2) {
                return std::nullopt;
            }
            const auto x = coordinate(n.list().args[0]);
            const auto y = coordinate(n.list().args[1]);
            if (!x || !y) {
                return std::nullopt;
            }
            return Point{*x, *y};
        };
        const auto start = at(0, "start");
        const auto mid = at(1, "mid");
        const auto end = at(2, "end");
        if (!start || !mid || !end) {
            return std::nullopt;
        }
        return PathArc{*start, *mid, *end};
    }

    inline std::optional<std::vector<PathElement>> pts(BindContext& c, const List& l, const std::string& path) {
        std::vector<PathElement> out;
        std::size_t index = 0;
        for (const auto& a : l.args) {
            if (a.is_atom()) {
                c.pc.report(ErrorCode::InvalidValue, where(path, a.position()), "(pts ...) contains point records, found " + describe(a));
                return std::nullopt;
            }
            if (a.is_list() && a.list().head == "xy") {
                auto p = point(c, a.list(), path + "/xy[" + std::to_string(index++) + "]");
                if (!p) {
                    return std::nullopt;
                }
                out.emplace_back(*p);
            } else if (auto arc = a.is_list() ? path_arc(a.list()) : std::nullopt) {
                out.emplace_back(*arc);
            } else {
                out.push_back(kept_as<PathElement>(a));  // other outline records and comments, kept
            }
        }
        return out;
    }

    inline std::optional<Stroke> stroke(BindContext& c, const List& l, const std::string& path) {
        Stroke s;
        Members m(c, l, path);
        m.number("width", s.width);
        m.on("type", [&](const List& t, const std::string& p) {
            if (!arity(c, t, p, 1, 1)) {
                return false;
            }
            s.type = keyword<StrokeType>(c, t.args[0], p,
                                         {{"solid", StrokeType::Solid},
                                          {"dash", StrokeType::Dash},
                                          {"dot", StrokeType::Dot},
                                          {"dash_dot", StrokeType::DashDot},
                                          {"dash_dot_dot", StrokeType::DashDotDot},
                                          {"default", StrokeType::Default}});
            return s.type.has_value();
        });
        m.on("color", [&](const List& t, const std::string& p) {
            s.color = color(c, t, p);
            return s.color.has_value();
        });
        m.run(0, s.extra);
        if (!m.valid()) {
            return std::nullopt;
        }
        return s;
    }

    inline std::optional<Font> font(BindContext& c, const List& l, const std::string& path) {
        Font f;
        Members m(c, l, path);
        m.on("size", [&](const List& s, const std::string& p) {
            const auto size = point(c, s, p);
            if (size) {
                f.height = size->x;
                f.width = size->y;
            }
            return size.has_value();
        });
        m.string("face", f.face);
        m.number("line_spacing", f.line_spacing);
        m.number("thickness", f.thickness);
        m.boolean("bold", f.bold, /*legacy=*/true);
        m.boolean("italic", f.italic, /*legacy=*/true);
        m.on("color", [&](const List& s, const std::string& p) {
            f.color = color(c, s, p);
            return f.color.has_value();
        });
        m.run(0, f.extra);
        if (!m.valid()) {
            return std::nullopt;
        }
        return f;
    }

    inline std::optional<Justify> justify(BindContext& c, const List& l, const std::string& path) {
        if (!arity(c, l, path, 0, l.args.size())) {
            return std::nullopt;
        }
        Justify j;
        bool horizontal = false;
        bool vertical = false;
        for (const auto& a : l.args) {
            const std::string& v = a.atom().value;
            const auto conflict = [&](bool& seen, std::string_view axis) {
                if (seen) {
                    c.pc.report(ErrorCode::InvalidValue, where(path, a.position()), "more than one " + std::string(axis) + " justification");
                    return true;
                }
                seen = true;
                return false;
            };
            if (v == "left" || v == "right") {
                if (conflict(horizontal, "horizontal")) {
                    return std::nullopt;
                }
                j.horizontal = v == "left" ? HorizontalJustify::Left : HorizontalJustify::Right;
            } else if (v == "top" || v == "bottom") {
                if (conflict(vertical, "vertical")) {
                    return std::nullopt;
                }
                j.vertical = v == "top" ? VerticalJustify::Top : VerticalJustify::Bottom;
            } else if (v == "mirror") {
                j.mirror = true;
            } else {
                c.pc.report(ErrorCode::InvalidValue, where(path, a.position()),
                            "\"" + v + "\" is not a justification (expected left, right, top, bottom or mirror)");
                return std::nullopt;
            }
        }
        return j;
    }

    /// `schematic`: also type the schematic and symbol-library members `hide`
    /// and `href`; `bare_hide`: a bare `hide` atom means hidden.
    inline std::optional<Effects> effects(BindContext& c, const List& l, const std::string& path, bool schematic = false, bool bare_hide = false) {
        Effects e;
        Members m(c, l, path);
        if (schematic) {
            m.boolean("hide", e.hide, /*legacy=*/false);
            if (bare_hide) {
                m.on_atom("hide", [&e] { e.hide = true; });
            }
            m.string("href", e.hyperlink);
        }
        m.on("font", [&](const List& f, const std::string& p) {
            auto v = font(c, f, p);
            if (v) {
                e.font = std::move(*v);
            }
            return v.has_value();
        });
        m.on("justify", [&](const List& j, const std::string& p) {
            e.justify = justify(c, j, p);
            return e.justify.has_value();
        });
        m.run(0, e.extra);
        m.require("font");
        if (!m.valid()) {
            return std::nullopt;
        }
        return e;
    }

    /// `(start_shape|end_shape STYLE [(length L)] [(width W)] [(stroke ...)])`
    inline std::optional<LineEnding> line_ending(BindContext& c, const List& l, const std::string& path) {
        if (!positional(c, l, path, 0, "a line-ending style")) {
            return std::nullopt;
        }
        LineEnding e;
        const auto style = keyword<LineEndingStyle>(c, l.args[0], path,
                                                    {{"arrow", LineEndingStyle::Arrow},
                                                     {"circle", LineEndingStyle::Circle},
                                                     {"square", LineEndingStyle::Square},
                                                     {"arrow_open", LineEndingStyle::ArrowOpen},
                                                     {"none", LineEndingStyle::None}});
        if (!style) {
            return std::nullopt;
        }
        e.style = *style;
        Members m(c, l, path);
        m.number("length", e.length);
        m.number("width", e.width);
        m.on("stroke", [&](const List& v, const std::string& at) {
            e.stroke = stroke(c, v, at);
            return e.stroke.has_value();
        });
        m.run(1, e.extra);
        if (!m.valid()) {
            return std::nullopt;
        }
        return e;
    }

    /// `presence_locked`: whether `(locked)` without a value means true.  If not,
    /// the legacy positional `locked` atom immediately after the name is still
    /// accepted.
    inline std::optional<Group> group(BindContext& c, const List& l, const std::string& path, bool presence_locked = true) {
        if (!positional(c, l, path, 0, "a group name")) {
            return std::nullopt;
        }
        Group g;
        g.name = l.args[0].atom().value;
        std::size_t first = 1;
        if (!presence_locked && l.args.size() > 1 && l.args[1].is_atom() && !l.args[1].atom().quoted && l.args[1].atom().value == "locked") {
            g.locked = true;
            first = 2;
        }
        if (!presence_locked) {
            // The bare flag is valid only right after the name.
            for (std::size_t i = first; i < l.args.size(); ++i) {
                const Node& a = l.args[i];
                if (a.is_atom() && !a.atom().quoted && a.atom().value == "locked") {
                    c.pc.report(ErrorCode::InvalidValue, where(path, a.position()), "a bare locked is valid only immediately after the group name");
                    return std::nullopt;
                }
            }
        }
        Members m(c, l, path);
        m.uuid(g.uuid);
        m.boolean("locked", g.locked, presence_locked);
        m.string("lib_id", g.lib_id);
        m.on("members", [&](const List& v, const std::string& at) {
            auto list = uuid_list(c, v, at);
            if (list) {
                g.members = std::move(*list);
            }
            return list.has_value();
        });
        m.run(first, g.extra);
        if (!m.valid()) {
            return std::nullopt;
        }
        return g;
    }

    /// Repeatable `(custom_property NAME VALUE)` members.
    inline void custom_properties(BindContext& c, Members& m, CustomProperties& out) {
        m.on(
            "custom_property",
            [&c, &out](const List& l, const std::string& at) {
                if (!arity(c, l, at, 2, 2)) {
                    return false;
                }
                out.push_back(CustomProperty{l.args[0].atom().value, l.args[1].atom().value});
                return true;
            },
            /*repeatable=*/true);
    }

    inline std::optional<Paper> paper(BindContext& c, const List& l, const std::string& path) {
        if (!arity(c, l, path, 1, 4)) {
            return std::nullopt;
        }
        Paper p;
        p.name = l.args[0].atom().value;
        std::size_t next = 1;
        if (p.name == "User") {
            if (l.args.size() < 3) {
                c.pc.report(ErrorCode::InvalidDimensions, where(path, l.position), "a User paper size requires a width and a height");
                return std::nullopt;
            }
            p.width = number(c, l.args[1], path);
            p.height = number(c, l.args[2], path);
            if (!p.width || !p.height) {
                return std::nullopt;
            }
            next = 3;
        }
        if (next < l.args.size()) {
            if (l.args[next].atom().quoted || l.args[next].atom().value != "portrait" || next + 1 != l.args.size()) {
                c.pc.report(ErrorCode::InvalidValue, where(path, l.args[next].position()),
                            "unexpected " + describe(l.args[next]) + " (only an optional portrait may follow)");
                return std::nullopt;
            }
            p.portrait = true;
        }
        return p;
    }

    inline std::optional<TitleBlock> title_block(BindContext& c, const List& l, const std::string& path) {
        TitleBlock t;
        Members m(c, l, path);
        m.string("title", t.title);
        m.string("date", t.date);
        m.string("rev", t.rev);
        m.string("company", t.company);
        m.on(
            "comment",
            [&](const List& v, const std::string& at) {
                if (!arity(c, v, at, 2, 2)) {
                    return false;
                }
                const auto index = integer(c, v.args[0], at);
                if (!index) {
                    return false;
                }
                if (*index < 1 || *index > 9) {
                    c.pc.report(ErrorCode::OutOfRange, where(at, v.position), "comment index " + std::to_string(*index) + " is not in the range 1..9");
                    return false;
                }
                if (!t.comments.emplace(*index, v.args[1].atom().value).second) {
                    c.pc.report(ErrorCode::DuplicateEntry, where(at, v.position), "comment " + std::to_string(*index) + " is given more than once");
                    return false;
                }
                return true;
            },
            /*repeatable=*/true);
        m.run(0, t.extra);
        if (!m.valid()) {
            return std::nullopt;
        }
        return t;
    }

    // --- shared forms of text boxes and tables -------------------------------------

    /// `(margins LEFT TOP RIGHT BOTTOM)`
    inline std::optional<Margins> margins(BindContext& c, const List& l, const std::string& path) {
        if (!arity(c, l, path, 4, 4)) {
            return std::nullopt;
        }
        std::array<double, 4> values{};
        for (std::size_t i = 0; i < 4; ++i) {
            const auto n = number(c, l.args[i], path);
            if (!n) {
                return std::nullopt;
            }
            values[i] = *n;
        }
        return Margins{values[0], values[1], values[2], values[3]};
    }

    /// `(span COLUMNS ROWS)`
    inline std::optional<CellSpan> cell_span(BindContext& c, const List& l, const std::string& path) {
        if (!arity(c, l, path, 2, 2)) {
            return std::nullopt;
        }
        const auto cols = integer(c, l.args[0], path);
        const auto rows = integer(c, l.args[1], path);
        if (!cols || !rows) {
            return std::nullopt;
        }
        return CellSpan{*cols, *rows};
    }

    /// `(NAME NUMBER...)`, such as `column_widths`.
    inline std::optional<std::vector<double>> numbers(BindContext& c, const List& l, const std::string& path) {
        std::vector<double> values;
        for (const auto& a : l.args) {
            const auto n = number(c, a, path);
            if (!n) {
                return std::nullopt;
            }
            values.push_back(*n);
        }
        return values;
    }

    inline std::optional<TableBorder> table_border(BindContext& c, const List& l, const std::string& path) {
        TableBorder b;
        Members m(c, l, path);
        m.boolean("external", b.external, /*legacy=*/false);
        m.boolean("header", b.header, /*legacy=*/false);
        m.on("stroke", [&](const List& v, const std::string& at) {
            b.stroke = stroke(c, v, at);
            return b.stroke.has_value();
        });
        m.run(0, b.extra);
        if (!m.valid()) {
            return std::nullopt;
        }
        return b;
    }

    inline std::optional<TableSeparators> table_separators(BindContext& c, const List& l, const std::string& path) {
        TableSeparators s;
        Members m(c, l, path);
        m.boolean("rows", s.rows, /*legacy=*/false);
        m.boolean("cols", s.cols, /*legacy=*/false);
        m.on("stroke", [&](const List& v, const std::string& at) {
            s.stroke = stroke(c, v, at);
            return s.stroke.has_value();
        });
        m.run(0, s.extra);
        if (!m.valid()) {
            return std::nullopt;
        }
        return s;
    }

    // --- embedded files --------------------------------------------------------------

    inline bool is_base64(std::string_view text) {
        return !text.empty() && std::ranges::all_of(text, [](char ch) {
            return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '+' || ch == '/' || ch == '=';
        });
    }

    inline std::optional<EmbeddedFileType> embedded_file_type(std::string_view text) {
        if (text == "datasheet")
            return EmbeddedFileType::Datasheet;
        if (text == "font")
            return EmbeddedFileType::Font;
        if (text == "model")
            return EmbeddedFileType::Model;
        if (text == "worksheet")
            return EmbeddedFileType::Worksheet;
        if (text == "other")
            return EmbeddedFileType::Other;
        return std::nullopt;
    }

    /// A file record this library types: one with a name and a known type.
    /// Anything else is preserved byte-for-byte.
    inline bool supported_file(const List& l) {
        if (l.head != "file") {
            return false;
        }
        const auto name = child_index(l, "name");
        const auto type = child_index(l, "type");
        if (!name || !type) {
            return false;
        }
        const List& t = l.args[*type].list();
        return t.args.size() == 1 && t.args[0].is_atom() && embedded_file_type(t.args[0].atom().value);
    }

    /// `(data | CHUNK... |)`: the chunks between the literal vertical bars.  A
    /// bar is its own atom from 20240620; earlier text may join it to a chunk.
    inline std::optional<StringList> embedded_data(BindContext& c, const List& l, const std::string& path) {
        std::vector<std::string> tokens;
        for (const auto& a : l.args) {
            if (!a.is_atom() || a.atom().quoted) {
                c.pc.report(ErrorCode::InvalidValue, where(path, a.position()), "embedded file data is unquoted base64 between | atoms, found " + describe(a));
                return std::nullopt;
            }
            std::string_view text = a.atom().value;
            while (!text.empty()) {
                const auto bar = text.find('|');
                if (bar != 0) {
                    tokens.emplace_back(text.substr(0, bar));
                }
                if (bar == std::string_view::npos) {
                    break;
                }
                tokens.emplace_back("|");
                text.remove_prefix(bar + 1);
            }
        }
        if (tokens.size() < 2 || tokens.front() != "|" || tokens.back() != "|") {
            c.pc.report(ErrorCode::InvalidValue, where(path, l.position), "embedded file data must be delimited by | atoms: (data | CHUNK... |)");
            return std::nullopt;
        }
        StringList chunks;
        for (std::size_t i = 1; i + 1 < tokens.size(); ++i) {
            if (!is_base64(tokens[i])) {
                c.pc.report(ErrorCode::InvalidValue, where(path, l.position), "embedded file data chunk \"" + tokens[i] + "\" is not base64");
                return std::nullopt;
            }
            chunks.push_back(std::move(tokens[i]));
        }
        return chunks;
    }

    inline std::optional<EmbeddedFile> embedded_file(BindContext& c, const List& l, const std::string& path) {
        EmbeddedFile f;
        Members m(c, l, path);
        m.on("name", [&](const List& v, const std::string& at) {
            auto name = single_string(c, v, at);
            if (name) {
                f.name = std::move(*name);
            }
            return name.has_value();
        });
        m.on("type", [&](const List& v, const std::string&) {
            f.type = *embedded_file_type(v.args[0].atom().value);  // checked by supported_file()
            return true;
        });
        m.on("data", [&](const List& v, const std::string& at) {
            f.data = embedded_data(c, v, at);
            return f.data.has_value();
        });
        m.string("checksum", f.checksum);
        m.run(0, f.extra);
        if (!m.valid()) {
            return std::nullopt;
        }
        return f;
    }

    /// `(embedded_files (file ...)...)`: a record without a name or of an unknown
    /// type, and comments, are kept as they are.
    inline std::optional<std::vector<EmbeddedFileEntry>> embedded_files(BindContext& c, const List& l, const std::string& path) {
        std::vector<EmbeddedFileEntry> out;
        std::size_t index = 0;
        for (const auto& n : l.args) {
            if (c.pc.failed()) {
                return std::nullopt;
            }
            if (!n.is_list() || !supported_file(n.list())) {
                out.push_back(kept_as<EmbeddedFileEntry>(n));  // unsupported records and comments, kept
                continue;
            }
            auto file = embedded_file(c, n.list(), path + "/file[" + std::to_string(index++) + "]");
            if (file) {
                out.emplace_back(std::move(*file));
            } else if (!c.pc.failed()) {
                out.push_back(kept_as<EmbeddedFileEntry>(n));  // kept (lenient)
            }
        }
        return out;
    }

    /// Reject `|` in unquoted atoms from the version where it delimits atoms
    /// (`from` 0: a format where it always does).  A lone `|` is the delimiter
    /// itself, as around embedded-file data, and is accepted.
    inline void check_bars(BindContext& c, const List& l, const std::string& path, std::int64_t from) {
        const auto check = [&](const std::string& text, sexpr::Position p) {
            if (text != "|" && text.find('|') != std::string::npos) {
                c.pc.report(ErrorCode::InvalidSyntax, where(path, p),
                            "\"" + text + "\": '|' is not allowed in an unquoted atom" +
                                (from == 0 ? std::string() : " from format version " + std::to_string(from)) + "; quote the string");
            }
        };
        check(l.head, l.position);
        for (const auto& a : l.args) {
            if (c.pc.failed()) {
                return;
            }
            if (a.is_atom() && !a.atom().quoted) {
                check(a.atom().value, a.position());
            } else if (a.is_list()) {
                check_bars(c, a.list(), path, from);
            }
        }
    }

    /// Split unquoted atoms at `|`, which is a token of its own (even when it
    /// touches other text) in formats where it delimits atoms: `|abc|` becomes
    /// `|`, `abc`, `|`.  A list head containing `|` is reported.
    inline void split_bars(BindContext& c, List& l, const std::string& path) {
        if (l.head != "|" && l.head.find('|') != std::string::npos) {
            c.pc.report(ErrorCode::InvalidSyntax, where(path, l.position), "\"" + l.head + "\": '|' is a token of its own and cannot begin a list");
            return;
        }
        std::vector<Node> out;
        out.reserve(l.args.size());
        for (auto& a : l.args) {
            if (a.is_list()) {
                List& child = std::get<List>(a.value);
                split_bars(c, child, path + "/" + child.head);
            }
            if (!a.is_atom() || a.atom().quoted || a.atom().value == "|" || a.atom().value.find('|') == std::string::npos) {
                out.push_back(std::move(a));
                continue;
            }
            const Atom& atom = a.atom();
            std::string_view text = atom.value;
            while (!text.empty()) {
                const auto bar = text.find('|');
                if (bar != 0) {
                    out.emplace_back(Atom{std::string(text.substr(0, bar)), false, atom.position});
                }
                if (bar == std::string_view::npos) {
                    break;
                }
                out.emplace_back(Atom{"|", false, atom.position});
                text.remove_prefix(bar + 1);
            }
        }
        l.args = std::move(out);
    }

    /// Refuse lists without a head keyword, except the number groups directly
    /// inside `allowed_parent` (`jumper_pad_groups` in footprints,
    /// `jumper_pin_groups` in symbols), in documents parsed with
    /// allow_headless_lists.
    inline void check_headless(BindContext& c, const List& l, const std::string& path, std::string_view allowed_parent = "jumper_pad_groups") {
        for (const auto& a : l.args) {
            if (c.pc.failed() || !a.is_list()) {
                continue;
            }
            const List& child = a.list();
            if (child.head.empty() && l.head != allowed_parent) {
                c.pc.report(ErrorCode::InvalidSyntax, where(path, child.position), "a list must begin with a head atom");
                continue;
            }
            check_headless(c, child, path + "/" + (child.head.empty() ? std::string("()") : child.head), allowed_parent);
        }
    }

    inline List point_list(std::string head, const Point& p, sexpr::Position position) {
        List l(std::move(head));
        l.number(p.x);
        l.number(p.y);
        l.position = position;
        return l;
    }

}  // namespace kicad::detail::sx
