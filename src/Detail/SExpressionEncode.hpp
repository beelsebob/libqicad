/// @file
/// Internal: list builders shared by the S-expression writers (boards and
/// schematics).
#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "Detail/SExpression.hpp"
#include "Detail/Unrecognized.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/EmbeddedFiles.hpp"

namespace qicad::detail::sx {

    using sexpr::Atom;
    using sexpr::List;
    using sexpr::Node;

    /// Builds lists, recording the first value that cannot be written.
    class Encoder {
    public:
        /// The first thing found that cannot be written, if any.
        [[nodiscard]] const std::optional<Error>& error() const noexcept { return _error; }

        /// Name of an enumerator; records an error for an out-of-range value.
        template <std::size_t N, class E>
        std::string pick(const std::array<std::string_view, N>& names, E value) {
            const auto index = static_cast<std::size_t>(value);
            if (index >= N) {
                fail(ErrorCode::InvalidValue, "an enumeration holds a value with no file representation");
                return std::string(names[0]);
            }
            return std::string(names[index]);
        }

        /// Appends `value` to `l`.
        void num(List& l, double value) {
            if (!std::isfinite(value)) {
                fail(ErrorCode::OutOfRange, "(" + l.head + " ...) holds a non-finite number, which cannot be written");
            }
            l.number(value);
        }

        /// `(head VALUE)`.
        List numberForm(std::string head, double value) {
            List l(std::move(head));
            num(l, value);
            return l;
        }

        /// `(head X Y)`.
        List pointForm(std::string head, const Point2d& p) {
            List l(std::move(head));
            num(l, p.x());
            num(l, p.y());
            return l;
        }

        /// `(head "VALUE")`.
        static List stringForm(std::string head, const std::string& value) {
            List l(std::move(head));
            l.string(value);
            return l;
        }

        /// `(head yes|no)`.
        static List boolForm(std::string head, bool value) {
            List l(std::move(head));
            l.symbol(value ? "yes" : "no");
            return l;
        }

        /// `(head "VALUE" ...)`.
        static List stringsForm(std::string head, const StringList& values) {
            List l(std::move(head));
            for (const auto& v : values) {
                l.string(v);
            }
            return l;
        }

        /// `(head "UUID" ...)`.
        static List uuidsForm(std::string head, const UuidList& values) {
            List l(std::move(head));
            for (const auto& v : values) {
                l.string(v.str());
            }
            return l;
        }

        /// Adds `(head V)` to `parent`, if there is a value.
        void optNumber(List& parent, std::string head, const std::optional<double>& v) {
            if (v) {
                parent.add(numberForm(std::move(head), *v));
            }
        }

        /// `(head DEGREES)`, whatever unit the angle is held in.
        void optAngle(List& parent, std::string head, const std::optional<Angled>& v) {
            if (v) {
                parent.add(numberForm(std::move(head), v->degrees()));
            }
        }

        /// Adds `(head V)` to `parent`, if there is a value.
        static void optInteger(List& parent, std::string head, const std::optional<std::int64_t>& v) {
            if (v) {
                List l(std::move(head));
                l.integer(*v);
                parent.add(std::move(l));
            }
        }

        /// `(generator NAME)` and, when known, `(generator_version VERSION)`.
        static void generator(List& l, const Generator& g) {
            l.add(stringForm("generator", g.name));
            if (g.version) {
                l.add(stringForm("generator_version", *g.version));
            }
        }

        /// Adds the generator and its version to `l`, if there is one.
        static void generator(List& l, const std::optional<Generator>& g) {
            if (g) {
                generator(l, *g);
            }
        }

        /// Adds `(head "V")` to `parent`, if there is a value.
        static void optString(List& parent, std::string head, const std::optional<std::string>& v) {
            if (v) {
                parent.add(stringForm(std::move(head), *v));
            }
        }

        /// Adds `(head yes|no)` to `parent`, if there is a value.
        static void optBool(List& parent, std::string head, const std::optional<bool>& v) {
            if (v) {
                parent.add(boolForm(std::move(head), *v));
            }
        }

        /// A plain member is written only when it differs from its default:
        /// empty for a string, false for a flag.
        static void optString(List& parent, std::string head, const std::string& v) {
            if (!v.empty()) {
                parent.add(stringForm(std::move(head), v));
            }
        }

        /// Adds `(head yes|no)` to `parent`.
        static void optBool(List& parent, std::string head, bool v) {
            if (v) {
                parent.add(boolForm(std::move(head), v));
            }
        }

        /// Adds `(head X Y)` to `parent`, if there is a value.
        void optPoint(List& parent, std::string head, const std::optional<Point2d>& v) {
            if (v) {
                parent.add(pointForm(std::move(head), *v));
            }
        }

        /// Adds `(uuid "V")` to `parent`, if there is a value.
        static void uuid(List& parent, const std::optional<Uuid>& v) {
            if (v) {
                parent.add(stringForm("uuid", v->str()));
            }
        }

        /// Adds `nodes` to `parent`, as they were read.
        static void extra(List& parent, const Extra& nodes) {
            for (const auto& n : nodes) {
                parent.add(nodeOf(n));
            }
        }

        /// `(at X Y [ANGLE])`.
        List placement(const geo::RigidTransform& p) {
            List l("at");
            num(l, p.position.x());
            num(l, p.position.y());
            if (p.angle != Angled(0.0, AngleUnit::Degrees)) {
                num(l, p.angle.degrees());
            }
            return l;
        }

        /// Red, green and blue as integers (rounded), and alpha in its shortest
        /// float form, so that what was read is written back unchanged.
        static List color(const Color4f& c) {
            List l("color");
            for (const float component : {c.r(), c.g(), c.b()}) {
                l.integer(std::lround(component));
            }
            l.add(sexpr::Atom::symbol(sexpr::formatNumber(c.a())));
            return l;
        }

        /// `(pts ...)`.
        List points(const std::vector<PathElement>& elements) {
            List l("pts");
            for (const auto& e : elements) {
                if (std::holds_alternative<Point2d>(e)) {
                    l.add(pointForm("xy", std::get<Point2d>(e)));
                } else if (const auto* arc = std::get_if<PathArc>(&e)) {
                    List a("arc");
                    a.add(pointForm("start", arc->start));
                    a.add(pointForm("mid", arc->mid));
                    a.add(pointForm("end", arc->end));
                    l.add(std::move(a));
                } else {
                    l.add(nodeOf(e));
                }
            }
            return l;
        }

        /// `(stroke ...)`.
        List stroke(const Stroke& s) {
            List l("stroke");
            optNumber(l, "width", s.width);
            if (s.type) {
                static constexpr std::array<std::string_view, 6> names = {"solid", "dash", "dot", "dash_dot", "dash_dot_dot", "default"};
                List t("type");
                t.symbol(pick(names, *s.type));
                l.add(std::move(t));
            }
            if (s.color) {
                l.add(color(*s.color));
            }
            extra(l, s.extra);
            return l;
        }

        /// `(head ...)` for how a line ends.
        List lineEnding(std::string head, const LineEnding& e) {
            static constexpr std::array<std::string_view, 5> styles = {"arrow", "circle", "square", "arrow_open", "none"};
            List l(std::move(head));
            l.symbol(pick(styles, e.style));
            optNumber(l, "length", e.length);
            optNumber(l, "width", e.width);
            if (e.stroke) {
                l.add(stroke(*e.stroke));
            }
            extra(l, e.extra);
            return l;
        }

        /// `(margins ...)`.
        List margins(const Margins& m) {
            List l("margins");
            num(l, m.left);
            num(l, m.top);
            num(l, m.right);
            num(l, m.bottom);
            return l;
        }

        /// `(span COLUMNS ROWS)`.
        static List span(const CellSpan& s) {
            List l("span");
            l.integer(s.columns);
            l.integer(s.rows);
            return l;
        }

        /// `(head VALUE ...)`.
        List numbers(std::string head, const std::vector<double>& values) {
            List l(std::move(head));
            for (const double v : values) {
                num(l, v);
            }
            return l;
        }

        /// `(border ...)`.
        List tableBorder(const TableBorder& b) {
            List l("border");
            optBool(l, "external", b.external);
            optBool(l, "header", b.header);
            if (b.stroke) {
                l.add(stroke(*b.stroke));
            }
            extra(l, b.extra);
            return l;
        }

        /// `(separators ...)`.
        List tableSeparators(const TableSeparators& s) {
            List l("separators");
            optBool(l, "rows", s.rows);
            optBool(l, "cols", s.cols);
            if (s.stroke) {
                l.add(stroke(*s.stroke));
            }
            extra(l, s.extra);
            return l;
        }

        /// `(embedded_files ...)`.
        List embeddedFiles(const std::vector<EmbeddedFileEntry>& files) {
            static constexpr std::array<std::string_view, 5> types = {"datasheet", "font", "model", "worksheet", "other"};
            List l("embedded_files");
            for (const auto& entry : files) {
                if (isKept(entry)) {
                    l.add(nodeOf(entry));
                    continue;
                }
                const auto& f = std::get<EmbeddedFile>(entry);
                List file("file");
                file.add(stringForm("name", f.name));
                List type("type");
                type.symbol(pick(types, f.type));
                file.add(std::move(type));
                if (f.data) {
                    List data("data");
                    data.symbol("|");
                    for (const auto& chunk : *f.data) {
                        data.symbol(chunk);
                    }
                    data.symbol("|");
                    file.add(std::move(data));
                }
                optString(file, "checksum", f.checksum);
                extra(file, f.extra);
                l.add(std::move(file));
            }
            return l;
        }

        /// `(font ...)`.
        List font(const Font& f) {
            List l("font");
            optString(l, "face", f.face);
            if (f.height || f.width) {
                List size("size");
                num(size, f.height.value_or(0.0));
                num(size, f.width.value_or(0.0));
                l.add(std::move(size));
            }
            optNumber(l, "line_spacing", f.lineSpacing);
            optNumber(l, "thickness", f.thickness);
            optBool(l, "bold", f.bold);
            optBool(l, "italic", f.italic);
            if (f.color) {
                l.add(color(*f.color));
            }
            extra(l, f.extra);
            return l;
        }

        /// `(effects ...)` for `text` and the other members `effectsExtra`, if
        /// anything in it is set.  `schematic`: also write `hide` and `href`.
        void optEffects(List& l, const Text& text, const Extra& effectsExtra, bool schematic) {
            const bool typed = schematic && (text.hidden || text.hyperlink);
            if (text.font == Font{} && !text.justification && !typed && effectsExtra.empty()) {
                return;
            }
            List e("effects");
            e.add(font(text.font));
            if (text.justification) {
                List j("justify");
                if (text.justification->horizontal == HorizontalJustification::Left) {
                    j.symbol("left");
                } else if (text.justification->horizontal == HorizontalJustification::Right) {
                    j.symbol("right");
                }
                if (text.justification->vertical == VerticalJustification::Top) {
                    j.symbol("top");
                } else if (text.justification->vertical == VerticalJustification::Bottom) {
                    j.symbol("bottom");
                }
                if (text.justification->mirror) {
                    j.symbol("mirror");
                }
                e.add(std::move(j));
            }
            if (schematic) {
                optBool(e, "hide", text.hidden);
                optString(e, "href", text.hyperlink);
            }
            extra(e, effectsExtra);
            l.add(std::move(e));
        }

        /// Adds `props` to `l`.
        static void custom(List& l, const CustomProperties& props) {
            for (const auto& p : props) {
                List c("custom_property");
                c.string(p.name);
                c.string(p.value);
                l.add(std::move(c));
            }
        }

        /// `(group ...)`.
        static List group(const GroupItem& g) {
            List l("group");
            l.string(g.name);
            uuid(l, g.uuid);
            optBool(l, "locked", g.locked);
            optString(l, "lib_id", g.libraryId);
            extra(l, g.extra);
            l.add(uuidsForm("members", g.members));
            return l;
        }

        /// `(paper ...)`.
        List pageSetup(const PageSetup& p) {
            List l("paper");
            if (const auto* size = std::get_if<Vector2d>(&p.size)) {
                l.symbol("User");
                num(l, size->x());
                num(l, size->y());
            } else {
                l.string(std::get<std::string>(p.size));
            }
            if (p.portrait) {
                l.symbol("portrait");
            }
            return l;
        }

        /// `(title_block ...)`.
        static List titleBlock(const TitleBlock& t) {
            List tb("title_block");
            optString(tb, "title", t.title);
            optString(tb, "date", t.date);
            optString(tb, "rev", t.revision);
            optString(tb, "company", t.company);
            for (const auto& [index, text] : t.comments) {
                List c("comment");
                c.integer(index);
                c.string(text);
                tb.add(std::move(c));
            }
            extra(tb, t.extra);
            return tb;
        }

    protected:
        /// Records that something cannot be written, unless something was already.
        void fail(ErrorCode code, std::string detail) {
            if (!_error) {
                _error = Error{code, std::move(detail)};
            }
        }

        std::optional<Error> _error;
    };

}  // namespace qicad::detail::sx
