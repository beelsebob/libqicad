// Internal: list builders shared by the S-expression writers (boards and
// schematics).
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

#include "detail/sexpr.hpp"
#include "detail/unrecognized.hpp"
#include "kicad/drawing.hpp"
#include "kicad/embedded_files.hpp"

namespace kicad::detail::sx {

    using sexpr::Atom;
    using sexpr::List;
    using sexpr::Node;

    /// Builds lists, recording the first value that cannot be written.
    class Encoder {
    public:
        [[nodiscard]] const std::optional<Error>& error() const noexcept { return error_; }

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

        void num(List& l, double value) {
            if (!std::isfinite(value)) {
                fail(ErrorCode::OutOfRange, "(" + l.head + " ...) holds a non-finite number, which cannot be written");
            }
            l.number(value);
        }

        List number_form(std::string head, double value) {
            List l(std::move(head));
            num(l, value);
            return l;
        }

        List point_form(std::string head, const Point& p) {
            List l(std::move(head));
            num(l, p.x);
            num(l, p.y);
            return l;
        }

        static List string_form(std::string head, const std::string& value) {
            List l(std::move(head));
            l.string(value);
            return l;
        }

        static List bool_form(std::string head, bool value) {
            List l(std::move(head));
            l.symbol(value ? "yes" : "no");
            return l;
        }

        static List strings_form(std::string head, const StringList& values) {
            List l(std::move(head));
            for (const auto& v : values) {
                l.string(v);
            }
            return l;
        }

        static List uuids_form(std::string head, const UuidList& values) {
            List l(std::move(head));
            for (const auto& v : values) {
                l.string(v.str());
            }
            return l;
        }

        void opt_number(List& parent, std::string head, const std::optional<double>& v) {
            if (v) {
                parent.add(number_form(std::move(head), *v));
            }
        }

        static void opt_integer(List& parent, std::string head, const std::optional<std::int64_t>& v) {
            if (v) {
                List l(std::move(head));
                l.integer(*v);
                parent.add(std::move(l));
            }
        }

        static void opt_string(List& parent, std::string head, const std::optional<std::string>& v) {
            if (v) {
                parent.add(string_form(std::move(head), *v));
            }
        }

        static void opt_bool(List& parent, std::string head, const std::optional<bool>& v) {
            if (v) {
                parent.add(bool_form(std::move(head), *v));
            }
        }

        void opt_point(List& parent, std::string head, const std::optional<Point>& v) {
            if (v) {
                parent.add(point_form(std::move(head), *v));
            }
        }

        static void uuid(List& parent, const std::optional<Uuid>& v) {
            if (v) {
                parent.add(string_form("uuid", v->str()));
            }
        }

        static void extra(List& parent, const Extra& nodes) {
            for (const auto& n : nodes) {
                parent.add(node_of(n));
            }
        }

        List placement(const Placement& p) {
            List l("at");
            num(l, p.x);
            num(l, p.y);
            if (p.angle) {
                num(l, *p.angle);
            }
            return l;
        }

        List color(const Color& c) {
            List l("color");
            l.integer(c.r);
            l.integer(c.g);
            l.integer(c.b);
            num(l, c.a);
            return l;
        }

        List pts(const std::vector<PathElement>& elements) {
            List l("pts");
            for (const auto& e : elements) {
                if (std::holds_alternative<Point>(e)) {
                    l.add(point_form("xy", std::get<Point>(e)));
                } else if (const auto* arc = std::get_if<PathArc>(&e)) {
                    List a("arc");
                    a.add(point_form("start", arc->start));
                    a.add(point_form("mid", arc->mid));
                    a.add(point_form("end", arc->end));
                    l.add(std::move(a));
                } else {
                    l.add(node_of(e));
                }
            }
            return l;
        }

        List stroke(const Stroke& s) {
            List l("stroke");
            opt_number(l, "width", s.width);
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

        List line_ending(std::string head, const LineEnding& e) {
            static constexpr std::array<std::string_view, 5> styles = {"arrow", "circle", "square", "arrow_open", "none"};
            List l(std::move(head));
            l.symbol(pick(styles, e.style));
            opt_number(l, "length", e.length);
            opt_number(l, "width", e.width);
            if (e.stroke) {
                l.add(stroke(*e.stroke));
            }
            extra(l, e.extra);
            return l;
        }

        List margins(const Margins& m) {
            List l("margins");
            num(l, m.left);
            num(l, m.top);
            num(l, m.right);
            num(l, m.bottom);
            return l;
        }

        static List span(const CellSpan& s) {
            List l("span");
            l.integer(s.columns);
            l.integer(s.rows);
            return l;
        }

        List numbers(std::string head, const std::vector<double>& values) {
            List l(std::move(head));
            for (const double v : values) {
                num(l, v);
            }
            return l;
        }

        List table_border(const TableBorder& b) {
            List l("border");
            opt_bool(l, "external", b.external);
            opt_bool(l, "header", b.header);
            if (b.stroke) {
                l.add(stroke(*b.stroke));
            }
            extra(l, b.extra);
            return l;
        }

        List table_separators(const TableSeparators& s) {
            List l("separators");
            opt_bool(l, "rows", s.rows);
            opt_bool(l, "cols", s.cols);
            if (s.stroke) {
                l.add(stroke(*s.stroke));
            }
            extra(l, s.extra);
            return l;
        }

        List embedded_files(const std::vector<EmbeddedFileEntry>& files) {
            static constexpr std::array<std::string_view, 5> types = {"datasheet", "font", "model", "worksheet", "other"};
            List l("embedded_files");
            for (const auto& entry : files) {
                if (is_kept(entry)) {
                    l.add(node_of(entry));
                    continue;
                }
                const auto& f = std::get<EmbeddedFile>(entry);
                List file("file");
                file.add(string_form("name", f.name));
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
                opt_string(file, "checksum", f.checksum);
                extra(file, f.extra);
                l.add(std::move(file));
            }
            return l;
        }

        List font(const Font& f) {
            List l("font");
            opt_string(l, "face", f.face);
            if (f.height || f.width) {
                List size("size");
                num(size, f.height.value_or(0.0));
                num(size, f.width.value_or(0.0));
                l.add(std::move(size));
            }
            opt_number(l, "line_spacing", f.line_spacing);
            opt_number(l, "thickness", f.thickness);
            opt_bool(l, "bold", f.bold);
            opt_bool(l, "italic", f.italic);
            if (f.color) {
                l.add(color(*f.color));
            }
            extra(l, f.extra);
            return l;
        }

        List effects(const Effects& e) {
            List l("effects");
            l.add(font(e.font));
            if (e.justify) {
                List j("justify");
                if (e.justify->horizontal == HorizontalJustify::Left) {
                    j.symbol("left");
                } else if (e.justify->horizontal == HorizontalJustify::Right) {
                    j.symbol("right");
                }
                if (e.justify->vertical == VerticalJustify::Top) {
                    j.symbol("top");
                } else if (e.justify->vertical == VerticalJustify::Bottom) {
                    j.symbol("bottom");
                }
                if (e.justify->mirror) {
                    j.symbol("mirror");
                }
                l.add(std::move(j));
            }
            opt_bool(l, "hide", e.hide);
            opt_string(l, "href", e.hyperlink);
            extra(l, e.extra);
            return l;
        }

        static void custom(List& l, const CustomProperties& props) {
            for (const auto& p : props) {
                List c("custom_property");
                c.string(p.name);
                c.string(p.value);
                l.add(std::move(c));
            }
        }

        static List group(const Group& g) {
            List l("group");
            l.string(g.name);
            uuid(l, g.uuid);
            opt_bool(l, "locked", g.locked);
            opt_string(l, "lib_id", g.lib_id);
            extra(l, g.extra);
            l.add(uuids_form("members", g.members));
            return l;
        }

        List paper(const Paper& p) {
            List l("paper");
            if (p.name == "User") {
                l.symbol("User");
                num(l, p.width.value_or(0.0));
                num(l, p.height.value_or(0.0));
            } else {
                l.string(p.name);
            }
            if (p.portrait) {
                l.symbol("portrait");
            }
            return l;
        }

        static List title_block(const TitleBlock& t) {
            List tb("title_block");
            opt_string(tb, "title", t.title);
            opt_string(tb, "date", t.date);
            opt_string(tb, "rev", t.rev);
            opt_string(tb, "company", t.company);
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
        void fail(ErrorCode code, std::string detail) {
            if (!error_) {
                error_ = Error{code, std::move(detail)};
            }
        }

        std::optional<Error> error_;
    };

}  // namespace kicad::detail::sx
