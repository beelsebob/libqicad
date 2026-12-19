/// @file
/// Internal: binding helpers shared by the S-expression formats (boards and
/// schematics) - value readers, member dispatch, and common forms.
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

#include "Detail/Reader.hpp"
#include "Detail/SExpression.hpp"
#include "Detail/Unrecognized.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/EmbeddedFiles.hpp"

namespace qicad::detail::sx {

    using sexpr::Atom;
    using sexpr::List;
    using sexpr::Node;

    /// State shared while binding one document.
    struct BindContext {
        /// A context that reports to `context`.
        explicit BindContext(ParseContext& context) : pc(context) {}

        ParseContext& pc;
        /// The declared format version of the document.
        std::int64_t version = 0;
        /// Whether `tstamp` is accepted as a spelling of `uuid`.
        bool tstampIsUuid = true;
    };

    /// @name Locations and descriptions
    /// @{

    /// `path`, with the line and column `p` after it.
    inline std::string where(const std::string& path, sexpr::Position p) {
        if (p.line == 0) {
            return path;
        }
        return path + " (line " + std::to_string(p.line) + ", column " + std::to_string(p.column) + ")";
    }

    /// What `n` is, as an error names it.
    inline std::string describe(const Node& n) {
        if (n.isComment()) {
            return "a comment";
        }
        if (n.isList()) {
            return "a list (" + n.list().head + " ...)";
        }
        if (n.atom().quoted) {
            return "the string \"" + n.atom().value + "\"";
        }
        return "the atom " + n.atom().value;
    }

    /// Index of the first direct child list with this head, if any.
    inline std::optional<std::size_t> childIndex(const List& l, std::string_view head) {
        for (std::size_t i = 0; i < l.args.size(); ++i) {
            if (l.args[i].isList() && l.args[i].list().head == head) {
                return i;
            }
        }
        return std::nullopt;
    }
    /// @}

    /// @name Value readers
    /// @{

    /// `n` as a number; none, and reported, when it is none.
    inline std::optional<double> number(BindContext& c, const Node& n, const std::string& path) {
        if (!n.isAtom() || n.atom().quoted || !sexpr::isNumber(n.atom().value)) {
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

    /// `n` as an integer; none, and reported, when it is none.
    inline std::optional<std::int64_t> integer(BindContext& c, const Node& n, const std::string& path) {
        if (!n.isAtom() || n.atom().quoted || !sexpr::is_integer(n.atom().value)) {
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
        if (!n.isAtom()) {
            c.pc.report(ErrorCode::TypeMismatch, where(path, n.position()), "expected a string, found " + describe(n));
            return std::nullopt;
        }
        return n.atom().value;
    }

    /// A keyword from a closed set.
    template <class E>
    inline std::optional<E> keyword(BindContext& c, const Node& n, const std::string& path, std::initializer_list<std::pair<std::string_view, E>> choices) {
        if (!n.isAtom()) {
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
            if (!a.isAtom()) {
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

    /// The one number `l` holds; none, and reported, when it holds anything else.
    inline std::optional<double> singleNumber(BindContext& c, const List& l, const std::string& path) {
        if (!arity(c, l, path, 1, 1)) {
            return std::nullopt;
        }
        return number(c, l.args[0], path);
    }

    /// The one integer `l` holds; none, and reported, when it holds anything else.
    inline std::optional<std::int64_t> singleInteger(BindContext& c, const List& l, const std::string& path) {
        if (!arity(c, l, path, 1, 1)) {
            return std::nullopt;
        }
        return integer(c, l.args[0], path);
    }

    /// The one string `l` holds; none, and reported, when it holds anything else.
    inline std::optional<std::string> singleString(BindContext& c, const List& l, const std::string& path) {
        if (!arity(c, l, path, 1, 1)) {
            return std::nullopt;
        }
        return string(c, l.args[0], path);
    }

    /// The strings `l` holds; none, and reported, when it holds anything else.
    inline std::optional<StringList> stringList(BindContext& c, const List& l, const std::string& path) {
        if (!arity(c, l, path, 0, l.args.size())) {
            return std::nullopt;
        }
        StringList out;
        for (const auto& a : l.args) {
            out.push_back(a.atom().value);
        }
        return out;
    }

    /// The one UUID `l` holds; none, and reported, when it holds anything else.
    inline std::optional<Uuid> singleUuid(BindContext& c, const List& l, const std::string& path) {
        auto text = singleString(c, l, path);
        if (!text) {
            return std::nullopt;
        }
        return Uuid(std::move(*text));
    }

    /// The UUIDs `l` holds; none, and reported, when it holds anything else.
    inline std::optional<UuidList> uuidList(BindContext& c, const List& l, const std::string& path) {
        auto texts = stringList(c, l, path);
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

    /// `l` as a point, `(HEAD X Y)`; none, and reported, when it is none.
    inline std::optional<Point2d> point(BindContext& c, const List& l, const std::string& path) {
        if (!arity(c, l, path, 2, 2)) {
            return std::nullopt;
        }
        const auto x = number(c, l.args[0], path);
        const auto y = number(c, l.args[1], path);
        if (!x || !y) {
            return std::nullopt;
        }
        return Point2d{*x, *y};
    }

    /// `(at X Y [ANGLE])`, the angle being held in `unit`.
    inline std::optional<geo::RigidTransform> placement(BindContext& c, const List& l, const std::string& path, AngleUnit unit = AngleUnit::Degrees) {
        if (!arity(c, l, path, 2, 3)) {
            return std::nullopt;
        }
        const auto x = number(c, l.args[0], path);
        const auto y = number(c, l.args[1], path);
        Angled angle(0.0, AngleUnit::Degrees);
        if (l.args.size() == 3) {
            const auto value = number(c, l.args[2], path);
            if (!value) {
                return std::nullopt;
            }
            angle = Angled(*value, unit);
        }
        if (!x || !y) {
            return std::nullopt;
        }
        return geo::RigidTransform{{*x, *y}, angle};
    }

    /// `l` as a colour, `(color R G B A)`; none, and reported, when it is none.
    inline std::optional<Color4f> color(BindContext& c, const List& l, const std::string& path) {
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
        return Color4f(static_cast<float>(*r), static_cast<float>(*g), static_cast<float>(*b), static_cast<float>(*a));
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
    /// @}

    /// @name Member dispatch
    /// @{

    using ListHandler = std::function<bool(const List&, const std::string&)>;

    /// Dispatches the children of one list to member handlers.  Children with
    /// no handler, and (in lenient mode) children whose handler failed, go to
    /// `extra` in their original order.
    /// Store a `(generator NAME)` or `(generator_version VERSION)` value in
    /// `out`, creating it when the document has named neither yet.
    inline void generatorMember(std::optional<Generator>& out, std::string_view head, std::string value) {
        if (!out) {
            out.emplace();
        }
        (head == "generator" ? out->name : out->version.emplace()) = std::move(value);
    }

    /// Store a parsed value in `out`; whether there was one (parsing succeeded).
    template <class T>
    bool assign(T& out, std::optional<T> parsed) {
        if (!parsed) {
            return false;
        }
        out = std::move(*parsed);
        return true;
    }

    /// Reads the members of a list, each by what was set for its head.
    class Members {
    public:
        /// A reader of the members of `list`, found at `path`.
        Members(BindContext& c, const List& list, std::string path) : _c(c), _list(list), _path(std::move(path)) {}

        Members(const Members&) = delete;
        Members& operator=(const Members&) = delete;

        /// Sets what reads the lists whose head is `head`, which may occur twice only if `repeatable`.
        void on(std::string head, ListHandler handler, bool repeatable = false) {
            _lists.push_back(ListEntry{std::move(head), std::move(handler), repeatable, 0});
        }

        /// A bare keyword atom among the members (legacy flags, via types).
        void onAtom(std::string text, std::function<void()> action) { _atoms.push_back(AtomEntry{std::move(text), std::move(action)}); }

        /// `(name yes|no)` member, plus legacy forms when `legacy` is true.
        void boolean(std::string name, std::optional<bool>& out, bool legacy) {
            on(name, [this, &out, legacy](const List& l, const std::string& path) {
                const auto v = sx::boolean(_c, l, path, legacy);
                if (v) {
                    out = *v;
                }
                return v.has_value();
            });
            if (legacy) {
                onAtom(std::move(name), [&out] { out = true; });
            }
        }

        /// As above, into a plain flag: an absent member leaves `out` as it is.
        void boolean(std::string name, bool& out, bool legacy) {
            on(name, [this, &out, legacy](const List& l, const std::string& path) {
                const auto v = sx::boolean(_c, l, path, legacy);
                if (v) {
                    out = *v;
                }
                return v.has_value();
            });
            if (legacy) {
                onAtom(std::move(name), [&out] { out = true; });
            }
        }

        /// Reads the member `(name NUMBER)` into `out`.
        void number(std::string name, std::optional<double>& out) {
            on(std::move(name), [this, &out](const List& l, const std::string& path) {
                out = singleNumber(_c, l, path);
                return out.has_value();
            });
        }

        /// As above, into a plain number: an absent member leaves `out` as it is.
        void number(std::string name, double& out) {
            on(std::move(name), [this, &out](const List& l, const std::string& path) {
                const auto v = singleNumber(_c, l, path);
                if (v) {
                    out = *v;
                }
                return v.has_value();
            });
        }

        /// `(name DEGREES)`.
        void angle(std::string name, std::optional<Angled>& out) {
            on(std::move(name), [this, &out](const List& l, const std::string& path) {
                const auto v = singleNumber(_c, l, path);
                if (v) {
                    out = Angled::degrees(*v);
                }
                return v.has_value();
            });
        }

        /// Reads the member `(name INTEGER)` into `out`.
        void integer(std::string name, std::optional<std::int64_t>& out) {
            on(std::move(name), [this, &out](const List& l, const std::string& path) {
                out = singleInteger(_c, l, path);
                return out.has_value();
            });
        }

        /// Reads the member `(name STRING)` into `out`.
        void string(std::string name, std::optional<std::string>& out) {
            on(std::move(name), [this, &out](const List& l, const std::string& path) {
                out = singleString(_c, l, path);
                return out.has_value();
            });
        }

        /// As above, into a plain string: an absent member leaves `out` as it is.
        void string(std::string name, std::string& out) {
            on(std::move(name), [this, &out](const List& l, const std::string& path) {
                auto v = singleString(_c, l, path);
                if (v) {
                    out = std::move(*v);
                }
                return v.has_value();
            });
        }

        /// Reads the member `(name STRING ...)` into `out`.
        void strings(std::string name, std::optional<StringList>& out) {
            on(std::move(name), [this, &out](const List& l, const std::string& path) {
                out = stringList(_c, l, path);
                return out.has_value();
            });
        }

        /// `generator` and `generator_version`.
        void generator(std::optional<Generator>& out) {
            for (const char* head : {"generator", "generator_version"}) {
                on(head, [this, &out, head](const List& l, const std::string& path) {
                    auto value = singleString(_c, l, path);
                    if (value) {
                        generatorMember(out, head, std::move(*value));
                    }
                    return value.has_value();
                });
            }
        }

        /// Reads the member `(name STRING ...)` into `out`.
        void strings(std::string name, StringList& out) {
            on(std::move(name), [this, &out](const List& l, const std::string& path) { return assign(out, stringList(_c, l, path)); });
        }

        /// `uuid` and (where the format has it) legacy `tstamp`: the last one
        /// encountered wins.
        void uuid(std::optional<Uuid>& out) {
            const auto handler = [this, &out](const List& l, const std::string& path) {
                auto v = singleUuid(_c, l, path);
                if (v) {
                    out = std::move(v);
                }
                return out.has_value();
            };
            on("uuid", handler, /*repeatable=*/true);
            if (_c.tstampIsUuid) {
                on("tstamp", handler, /*repeatable=*/true);
            }
        }

        /// Reads the members from the one at `first` on, keeping in `extra` those nothing was set for.
        void run(std::size_t first, Extra& extra) {
            run(first, [&extra](const Node& node) { extra.push_back(keep(node)); });
        }

        /// As above, handing each unclaimed (or, leniently, rejected) child to
        /// `unclaimed` in document order.
        void run(std::size_t first, const std::function<void(const Node&)>& unclaimed) {
            for (std::size_t i = first; i < _list.args.size(); ++i) {
                if (_c.pc.failed()) {
                    return;
                }
                const Node& node = _list.args[i];
                if (node.isComment()) {
                    unclaimed(node);
                    continue;
                }
                if (node.isAtom()) {
                    const Atom& a = node.atom();
                    const auto it = std::ranges::find_if(_atoms, [&](const AtomEntry& e) { return !a.quoted && e.text == a.value; });
                    if (it != _atoms.end()) {
                        it->action();
                    } else {
                        unclaimed(node);
                    }
                    continue;
                }
                const List& child = node.list();
                const auto it = std::ranges::find_if(_lists, [&](const ListEntry& e) { return e.head == child.head; });
                if (it == _lists.end()) {
                    unclaimed(node);
                    continue;
                }
                std::string childPath = _path + "/" + child.head;
                if (it->repeatable) {
                    childPath += "[" + std::to_string(it->count) + "]";
                }
                ++it->count;
                _seen.insert(child.head);
                if (!it->repeatable && !_repeatAll && it->count > 1) {
                    _c.pc.report(ErrorCode::DuplicateEntry, where(childPath, child.position), "(" + child.head + " ...) may appear only once");
                    unclaimed(node);
                    continue;
                }
                if (!it->handler(child, childPath)) {
                    unclaimed(node);
                }
            }
        }

        /// Report a missing required member (call after run()).
        void require(std::string_view head) {
            if (!_seen.contains(std::string(head)) && !_c.pc.failed()) {
                _c.pc.report(ErrorCode::MissingRequiredField, where(_path, _list.position),
                             "(" + _list.head + " ...) requires a (" + std::string(head) + " ...) member");
                _valid = false;
            }
        }

        /// Accept every member more than once: handlers run in source order, so
        /// for a value the last one wins.
        void allowRepeats() noexcept { _repeatAll = true; }

        /// Whether a child has a handler, so that any problem with it was
        /// reported by that handler (rather than it being unknown).
        [[nodiscard]] bool handles(const Node& node) const {
            if (node.isList()) {
                return std::ranges::any_of(_lists, [&](const ListEntry& e) { return e.head == node.list().head; });
            }
            return node.isAtom() && !node.atom().quoted && std::ranges::any_of(_atoms, [&](const AtomEntry& e) { return e.text == node.atom().value; });
        }

        /// Whether the list can be kept as what it was read as.
        [[nodiscard]] bool valid() const noexcept { return _valid && !_c.pc.failed(); }

        /// Makes the list one that could not be read.
        void invalidate() noexcept { _valid = false; }

        /// Where the list is.
        [[nodiscard]] const std::string& path() const noexcept { return _path; }

    private:
        /// What reads the lists with one head.
        struct ListEntry {
            std::string head;
            ListHandler handler;
            bool repeatable;
            std::size_t count;
        };

        /// What to do for an atom.
        struct AtomEntry {
            std::string text;
            std::function<void()> action;
        };

        BindContext& _c;
        const List& _list;
        std::string _path;
        std::vector<ListEntry> _lists;
        std::vector<AtomEntry> _atoms;
        std::set<std::string> _seen;
        bool _repeatAll = false;
        bool _valid = true;
    };

    /// Report a bad positional argument and return false.
    inline bool positional(BindContext& c, const List& l, const std::string& path, std::size_t index, std::string_view what) {
        if (l.args.size() <= index || !l.args[index].isAtom()) {
            const auto position = l.args.size() > index ? l.args[index].position() : l.position;
            c.pc.report(ErrorCode::MissingRequiredField, where(path, position),
                        "(" + l.head + " ...) requires " + std::string(what) + " as argument " + std::to_string(index + 1));
            return false;
        }
        return true;
    }

    /// `(arc (start X Y) (mid X Y) (end X Y))` with exactly those three points;
    /// std::nullopt for any other record (which is then kept as it is).
    inline std::optional<PathArc> pathArc(const List& l) {
        if (l.head != "arc" || l.args.size() != 3) {
            return std::nullopt;
        }
        const auto coordinate = [](const Node& n) -> std::optional<double> {
            if (!n.isAtom() || n.atom().quoted || !sexpr::isNumber(n.atom().value)) {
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
        const auto at = [&](std::size_t i, std::string_view head) -> std::optional<Point2d> {
            const Node& n = l.args[i];
            if (!n.isList() || n.list().head != head || n.list().args.size() != 2) {
                return std::nullopt;
            }
            const auto x = coordinate(n.list().args[0]);
            const auto y = coordinate(n.list().args[1]);
            if (!x || !y) {
                return std::nullopt;
            }
            return Point2d{*x, *y};
        };
        const auto start = at(0, "start");
        const auto mid = at(1, "mid");
        const auto end = at(2, "end");
        if (!start || !mid || !end) {
            return std::nullopt;
        }
        return PathArc{*start, *mid, *end};
    }

    /// `l` as a path, `(pts ...)`; none, and reported, when it is none.
    inline std::optional<std::vector<PathElement>> points(BindContext& c, const List& l, const std::string& path) {
        std::vector<PathElement> out;
        std::size_t index = 0;
        for (const auto& a : l.args) {
            if (a.isAtom()) {
                c.pc.report(ErrorCode::InvalidValue, where(path, a.position()), "(pts ...) contains point records, found " + describe(a));
                return std::nullopt;
            }
            if (a.isList() && a.list().head == "xy") {
                auto p = point(c, a.list(), path + "/xy[" + std::to_string(index++) + "]");
                if (!p) {
                    return std::nullopt;
                }
                out.emplace_back(*p);
            } else if (auto arc = a.isList() ? pathArc(a.list()) : std::nullopt) {
                out.emplace_back(*arc);
            } else {
                out.push_back(keptAs<PathElement>(a));  // other outline records and comments, kept
            }
        }
        return out;
    }

    /// `l` as a Stroke; none, and reported, when it is none.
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

    /// `l` as a Font; none, and reported, when it is none.
    inline std::optional<Font> font(BindContext& c, const List& l, const std::string& path) {
        Font f;
        Members m(c, l, path);
        m.on("size", [&](const List& s, const std::string& p) {
            const auto size = point(c, s, p);
            if (size) {
                f.height = size->x();
                f.width = size->y();
            }
            return size.has_value();
        });
        m.string("face", f.face);
        m.number("line_spacing", f.lineSpacing);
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

    /// `l` as a Justification; none, and reported, when it is none.
    inline std::optional<Justification> justify(BindContext& c, const List& l, const std::string& path) {
        if (!arity(c, l, path, 0, l.args.size())) {
            return std::nullopt;
        }
        Justification j;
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
                j.horizontal = v == "left" ? HorizontalJustification::Left : HorizontalJustification::Right;
            } else if (v == "top" || v == "bottom") {
                if (conflict(vertical, "vertical")) {
                    return std::nullopt;
                }
                j.vertical = v == "top" ? VerticalJustification::Top : VerticalJustification::Bottom;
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

    /// `(effects ...)`, read into `text` (its font and justification, and with
    /// `schematic` the schematic and symbol-library members `hide` and `href`)
    /// and `extra` (the other members).  `bareHide`: a bare `hide` atom means
    /// hidden.  Nothing is changed when the record is invalid.
    inline bool effects(BindContext& c, const List& l, const std::string& path, Text& text, Extra& extra, bool schematic = false, bool bareHide = false) {
        Font f;
        std::optional<Justification> justification;
        std::optional<bool> hide;
        std::optional<std::string> hyperlink;
        Extra rest;
        Members m(c, l, path);
        if (schematic) {
            m.boolean("hide", hide, /*legacy=*/false);
            if (bareHide) {
                m.onAtom("hide", [&hide] { hide = true; });
            }
            m.string("href", hyperlink);
        }
        m.on("font", [&](const List& v, const std::string& p) {
            auto parsed = font(c, v, p);
            if (parsed) {
                f = std::move(*parsed);
            }
            return parsed.has_value();
        });
        m.on("justify", [&](const List& j, const std::string& p) {
            justification = justify(c, j, p);
            return justification.has_value();
        });
        m.run(0, rest);
        m.require("font");
        if (!m.valid()) {
            return false;
        }
        text.font = std::move(f);
        text.justification = justification;
        if (schematic) {
            text.hidden = hide;
            text.hyperlink = std::move(hyperlink);
        }
        extra = std::move(rest);
        return true;
    }

    /// `(start_shape|end_shape STYLE [(length L)] [(width W)] [(stroke ...)])`
    inline std::optional<LineEnding> lineEnding(BindContext& c, const List& l, const std::string& path) {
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

    /// `presenceLocked`: whether `(locked)` without a value means true.  If not,
    /// the legacy positional `locked` atom immediately after the name is still
    /// accepted.
    inline std::optional<GroupItem> group(BindContext& c, const List& l, const std::string& path, bool presenceLocked = true) {
        if (!positional(c, l, path, 0, "a group name")) {
            return std::nullopt;
        }
        GroupItem g;
        g.name = l.args[0].atom().value;
        std::size_t first = 1;
        if (!presenceLocked && l.args.size() > 1 && l.args[1].isAtom() && !l.args[1].atom().quoted && l.args[1].atom().value == "locked") {
            g.locked = true;
            first = 2;
        }
        if (!presenceLocked) {
            // The bare flag is valid only right after the name.
            for (std::size_t i = first; i < l.args.size(); ++i) {
                const Node& a = l.args[i];
                if (a.isAtom() && !a.atom().quoted && a.atom().value == "locked") {
                    c.pc.report(ErrorCode::InvalidValue, where(path, a.position()), "a bare locked is valid only immediately after the group name");
                    return std::nullopt;
                }
            }
        }
        Members m(c, l, path);
        m.uuid(g.uuid);
        m.boolean("locked", g.locked, presenceLocked);
        m.string("lib_id", g.libraryId);
        m.on("members", [&](const List& v, const std::string& at) {
            auto list = uuidList(c, v, at);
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
    inline void customProperties(BindContext& c, Members& m, CustomProperties& out) {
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

    /// `l` as a PageSetup; none, and reported, when it is none.
    inline std::optional<PageSetup> pageSetup(BindContext& c, const List& l, const std::string& path) {
        if (!arity(c, l, path, 1, 4)) {
            return std::nullopt;
        }
        PageSetup p;
        const std::string& name = l.args[0].atom().value;
        p.size = name;
        std::size_t next = 1;
        if (name == "User") {
            if (l.args.size() < 3) {
                c.pc.report(ErrorCode::InvalidDimensions, where(path, l.position), "a User paper size requires a width and a height");
                return std::nullopt;
            }
            const std::optional<double> width = number(c, l.args[1], path);
            const std::optional<double> height = number(c, l.args[2], path);
            if (!width || !height) {
                return std::nullopt;
            }
            p.size = Vector2d{*width, *height};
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

    /// `l` as a TitleBlock; none, and reported, when it is none.
    inline std::optional<TitleBlock> titleBlock(BindContext& c, const List& l, const std::string& path) {
        TitleBlock t;
        Members m(c, l, path);
        m.string("title", t.title);
        m.string("date", t.date);
        m.string("rev", t.revision);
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
    /// @}

    /// @name Shared forms of text boxes and tables
    /// @{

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
    inline std::optional<CellSpan> cellSpan(BindContext& c, const List& l, const std::string& path) {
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

    /// `l` as a TableBorder; none, and reported, when it is none.
    inline std::optional<TableBorder> tableBorder(BindContext& c, const List& l, const std::string& path) {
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

    /// `l` as TableSeparators; none, and reported, when it is none.
    inline std::optional<TableSeparators> tableSeparators(BindContext& c, const List& l, const std::string& path) {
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
    /// @}

    /// @name Embedded files
    /// @{

    /// Whether `text` is base64.
    inline bool isBase64(std::string_view text) {
        return !text.empty() && std::ranges::all_of(text, [](char ch) {
            return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '+' || ch == '/' || ch == '=';
        });
    }

    /// The type of embedded file `text` names, if it names one.
    inline std::optional<EmbeddedFileType> embeddedFileType(std::string_view text) {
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
    inline bool supportedFile(const List& l) {
        if (l.head != "file") {
            return false;
        }
        const auto name = childIndex(l, "name");
        const auto type = childIndex(l, "type");
        if (!name || !type) {
            return false;
        }
        const List& t = l.args[*type].list();
        return t.args.size() == 1 && t.args[0].isAtom() && embeddedFileType(t.args[0].atom().value);
    }

    /// `(data | CHUNK... |)`: the chunks between the literal vertical bars.  A
    /// bar is its own atom from 20240620; earlier text may join it to a chunk.
    inline std::optional<StringList> embeddedData(BindContext& c, const List& l, const std::string& path) {
        std::vector<std::string> tokens;
        for (const auto& a : l.args) {
            if (!a.isAtom() || a.atom().quoted) {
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
            if (!isBase64(tokens[i])) {
                c.pc.report(ErrorCode::InvalidValue, where(path, l.position), "embedded file data chunk \"" + tokens[i] + "\" is not base64");
                return std::nullopt;
            }
            chunks.push_back(std::move(tokens[i]));
        }
        return chunks;
    }

    /// `l` as an EmbeddedFile; none, and reported, when it is none.
    inline std::optional<EmbeddedFile> embeddedFile(BindContext& c, const List& l, const std::string& path) {
        EmbeddedFile f;
        Members m(c, l, path);
        m.on("name", [&](const List& v, const std::string& at) {
            auto name = singleString(c, v, at);
            if (name) {
                f.name = std::move(*name);
            }
            return name.has_value();
        });
        m.on("type", [&](const List& v, const std::string&) {
            f.type = *embeddedFileType(v.args[0].atom().value);  // checked by supportedFile()
            return true;
        });
        m.on("data", [&](const List& v, const std::string& at) {
            f.data = embeddedData(c, v, at);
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
    inline std::optional<std::vector<EmbeddedFileEntry>> embeddedFiles(BindContext& c, const List& l, const std::string& path) {
        std::vector<EmbeddedFileEntry> out;
        std::size_t index = 0;
        for (const auto& n : l.args) {
            if (c.pc.failed()) {
                return std::nullopt;
            }
            if (!n.isList() || !supportedFile(n.list())) {
                out.push_back(keptAs<EmbeddedFileEntry>(n));  // unsupported records and comments, kept
                continue;
            }
            auto file = embeddedFile(c, n.list(), path + "/file[" + std::to_string(index++) + "]");
            if (file) {
                out.emplace_back(std::move(*file));
            } else if (!c.pc.failed()) {
                out.push_back(keptAs<EmbeddedFileEntry>(n));  // kept (lenient)
            }
        }
        return out;
    }

    /// Reject `|` in unquoted atoms from the version where it delimits atoms
    /// (`from` 0: a format where it always does).  A lone `|` is the delimiter
    /// itself, as around embedded-file data, and is accepted.
    inline void checkBars(BindContext& c, const List& l, const std::string& path, std::int64_t from) {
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
            if (a.isAtom() && !a.atom().quoted) {
                check(a.atom().value, a.position());
            } else if (a.isList()) {
                checkBars(c, a.list(), path, from);
            }
        }
    }

    /// Split unquoted atoms at `|`, which is a token of its own (even when it
    /// touches other text) in formats where it delimits atoms: `|abc|` becomes
    /// `|`, `abc`, `|`.  A list head containing `|` is reported.
    inline void splitBars(BindContext& c, List& l, const std::string& path) {
        if (l.head != "|" && l.head.find('|') != std::string::npos) {
            c.pc.report(ErrorCode::InvalidSyntax, where(path, l.position), "\"" + l.head + "\": '|' is a token of its own and cannot begin a list");
            return;
        }
        std::vector<Node> out;
        out.reserve(l.args.size());
        for (auto& a : l.args) {
            if (a.isList()) {
                List& child = std::get<List>(a.value);
                splitBars(c, child, path + "/" + child.head);
            }
            if (!a.isAtom() || a.atom().quoted || a.atom().value == "|" || a.atom().value.find('|') == std::string::npos) {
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
    /// inside `allowedParent` (`jumper_pad_groups` in footprints,
    /// `jumper_pin_groups` in symbols), in documents parsed with
    /// allowHeadlessLists.
    inline void checkHeadless(BindContext& c, const List& l, const std::string& path, std::string_view allowedParent = "jumper_pad_groups") {
        for (const auto& a : l.args) {
            if (c.pc.failed() || !a.isList()) {
                continue;
            }
            const List& child = a.list();
            if (child.head.empty() && l.head != allowedParent) {
                c.pc.report(ErrorCode::InvalidSyntax, where(path, child.position), "a list must begin with a head atom");
                continue;
            }
            checkHeadless(c, child, path + "/" + (child.head.empty() ? std::string("()") : child.head), allowedParent);
        }
    }

    /// The list `(HEAD X Y)` for `p`, as if read at `position`.
    inline List pointList(std::string head, const Point2d& p, sexpr::Position position) {
        List l(std::move(head));
        l.number(p.x());
        l.number(p.y());
        l.position = position;
        return l;
    }
    /// @}

}  // namespace qicad::detail::sx
