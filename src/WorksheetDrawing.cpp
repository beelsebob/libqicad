/// @file
/// A worksheet drawn onto a page: see Detail/WorksheetDrawing.hpp.
#include "Detail/WorksheetDrawing.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <string>
#include <type_traits>
#include <utility>

#include "Detail/Shapes.hpp"
#include "QiCad/Worksheet/Items.hpp"

namespace qicad::detail {

    namespace {

        /// A paper size and its name, in millimetres.
        struct NamedPaper {
            std::string_view name;
            double longSide;
            double shortSide;
        };

        constexpr double inch = 25.4;

        /// ISO 216 and ANSI sizes, and the US names, in millimetres.
        constexpr std::array<NamedPaper, 14> namedPapers{{
            {"A5", 210.0, 148.0},
            {"A4", 297.0, 210.0},
            {"A3", 420.0, 297.0},
            {"A2", 594.0, 420.0},
            {"A1", 841.0, 594.0},
            {"A0", 1189.0, 841.0},
            {"A", 11.0 * inch, 8.5 * inch},
            {"B", 17.0 * inch, 11.0 * inch},
            {"C", 22.0 * inch, 17.0 * inch},
            {"D", 34.0 * inch, 22.0 * inch},
            {"E", 44.0 * inch, 34.0 * inch},
            {"USLetter", 11.0 * inch, 8.5 * inch},
            {"USLegal", 14.0 * inch, 8.5 * inch},
            {"USLedger", 17.0 * inch, 11.0 * inch},
        }};

        /// Whether `point` lies in the usable rectangle of a page of `size`.
        bool onUsablePage(const Point2d& point, const worksheet::Setup& setup, const Vector2d& size) {
            return point.x() >= setup.leftMargin && point.x() <= size.x() - setup.rightMargin && point.y() >= setup.topMargin &&
                   point.y() <= size.y() - setup.bottomMargin;
        }

        std::int64_t copies(const worksheet::ItemBase& item) {
            return std::clamp<std::int64_t>(item.repeat.value_or(1), 1, 100);
        }

        bool onPage(const worksheet::ItemBase& item, std::int64_t number) {
            if (!item.pages) {
                return true;
            }
            return *item.pages == worksheet::Pages::FirstOnly ? number == 1 : number != 1;
        }

        /// The copies of a text that are drawn on paper of `size`, each with where
        /// it is: the first always, the others when they lie in the usable page.
        std::vector<std::pair<std::int64_t, Point2d>> placedCopies(const worksheet::TextItem& text, const worksheet::Setup& setup, const Vector2d& size) {
            std::vector<std::pair<std::int64_t, Point2d>> out;
            for (std::int64_t copy = 0; copy < copies(text); ++copy) {
                const Point2d at = worksheet::resolveCoordinate(worksheet::Coordinate{text.placement.position.x(), text.placement.position.y(), text.anchor},
                                                                setup, size, copy, text.incrementX.value_or(0.0), text.incrementY.value_or(0.0));
                if (copy == 0 || onUsablePage(at, setup, size)) {
                    out.emplace_back(copy, at);
                }
            }
            return out;
        }

        geo::BRep2d::Loop polyline(const std::vector<Point2d>& points, bool closed) {
            geo::BRep2d::Loop loop;
            for (std::size_t i = 0; i + 1 < points.size(); ++i) {
                loop.edges.emplace_back(geo::Line2d{points[i], points[i + 1]});
            }
            if (closed && points.size() > 2) {
                loop.edges.emplace_back(geo::Line2d{points.back(), points.front()});
            }
            return loop;
        }

    }  // namespace

    Result<Vector2d> paperSize(const std::optional<PageSetup>& setup) {
        if (!setup) {
            return Vector2d(297.0, 210.0);
        }
        Vector2d size;
        if (const auto* custom = std::get_if<Vector2d>(&setup->size)) {
            size = *custom;
            if (!(size.x() > 0.0) || !(size.y() > 0.0)) {
                return std::unexpected(Error{ErrorCode::InvalidValue, "the paper's size is not positive"});
            }
            if (setup->portrait && size.x() > size.y()) {
                size = Vector2d(size.y(), size.x());
            }
            return size;
        }
        const std::string& name = std::get<std::string>(setup->size);
        const auto found = std::ranges::find(namedPapers, std::string_view(name), &NamedPaper::name);
        if (found == namedPapers.end()) {
            return std::unexpected(Error{ErrorCode::InvalidValue, "unknown paper size \"" + name + "\""});
        }
        return setup->portrait ? Vector2d(found->shortSide, found->longSide) : Vector2d(found->longSide, found->shortSide);
    }

    std::string paperName(const std::optional<PageSetup>& setup) {
        if (!setup) {
            return "A4";
        }
        if (const auto* name = std::get_if<std::string>(&setup->size)) {
            return *name;
        }
        return "User";
    }

    std::string incrementLabel(std::string_view text, std::int64_t step) {
        if (text.empty() || step == 0) {
            return std::string(text);
        }
        const auto isDigit = [](char c) { return c >= '0' && c <= '9'; };
        const char last = text.back();
        if (isDigit(last)) {
            std::size_t start = text.size();
            while (start > 0 && isDigit(text[start - 1])) {
                --start;
            }
            // A run too long for a number is left as it is.
            std::int64_t number = 0;
            const auto [end, error] = std::from_chars(text.data() + start, text.data() + text.size(), number);
            if (error != std::errc{} || end != text.data() + text.size()) {
                return std::string(text);
            }
            return std::string(text.substr(0, start)) + std::to_string(number + step);
        }
        const bool upper = last >= 'A' && last <= 'Z';
        const bool lower = last >= 'a' && last <= 'z';
        if (!upper && !lower) {
            return std::string(text);
        }
        const std::int64_t first = upper ? 'A' : 'a';
        const std::int64_t moved = static_cast<std::int64_t>(last) - first + step;
        if (moved < 0 || moved > 25) {
            return std::string(text);
        }
        std::string out(text);
        out.back() = static_cast<char>(first + moved);
        return out;
    }

    Font worksheetTextFont(const worksheet::TextItem& text, const worksheet::Setup& setup, double minimumPen) {
        Font font = text.text.font;
        font.height = font.height.value_or(setup.textSize.y());
        font.width = font.width.value_or(setup.textSize.x());
        if (!font.thickness && setup.textLineWidth > 0.0) {
            font.thickness = setup.textLineWidth;
        }
        if (font.thickness && *font.thickness > 0.0 && minimumPen > 0.0) {
            font.thickness = std::max(*font.thickness, minimumPen);
        }
        return font;
    }

    WorksheetPainter::WorksheetPainter(const worksheet::Content& worksheet, const ItemStyle& lines, const Environment& environment, ImageSet& images)
        : _worksheet(worksheet), _lines(lines), _environment(environment), _images(images) {}

    Result<std::vector<DrawnPage::Operation>> WorksheetPainter::draw(const WorksheetPage& page) {
        const worksheet::Setup& setup = _worksheet.setup;
        std::vector<DrawnPage::Operation> out;
        std::optional<Color4f> current;
        const auto colour = [&](const Color4f& color) {
            if (current != color) {
                out.emplace_back(DrawnPage::SetColour{color});
                current = color;
            }
        };
        const auto lineWidth = [&](const std::optional<double>& own) {
            const double width = own.value_or(setup.lineWidth);
            return std::max(width > 0.0 ? width : _lines.strokeWidth, page.minimumPen);
        };

        for (const auto& item : _worksheet.items) {
            if (const auto* geometryItem = std::get_if<worksheet::GeometryItemPtr>(&item)) {
                const worksheet::GeometryItem& shape = **geometryItem;
                if (!onPage(shape, page.number)) {
                    continue;
                }
                const auto resolve = [&](const Point2d& point, worksheet::Anchor corner, std::int64_t copy) {
                    return worksheet::resolveCoordinate(worksheet::Coordinate{point.x(), point.y(), corner}, setup, page.size, copy,
                                                        shape.incrementX.value_or(0.0), shape.incrementY.value_or(0.0));
                };
                for (std::int64_t copy = 0; copy < copies(shape); ++copy) {
                    const auto drawn = [&](std::initializer_list<Point2d> positions) {
                        return copy == 0 || std::ranges::all_of(positions, [&](const Point2d& p) { return onUsablePage(p, setup, page.size); });
                    };
                    Result<void> done = std::visit(
                        [&](const auto& geometry) -> Result<void> {
                            using G = std::decay_t<decltype(geometry)>;
                            if constexpr (std::is_same_v<G, Line>) {
                                const Point2d a = resolve(geometry.line.start, shape.anchor, copy);
                                const Point2d b = resolve(geometry.line.end, shape.endAnchor, copy);
                                if (drawn({a, b})) {
                                    colour(_lines.color);
                                    out.emplace_back(DrawnPage::Stroke{geo::BRep2d{{polyline({a, b}, false)}}, lineWidth(geometry.lineWidth)});
                                }
                            } else if constexpr (std::is_same_v<G, Rectangle>) {
                                const Point2d a = resolve(geometry.box.start, shape.anchor, copy);
                                const Point2d b = resolve(geometry.box.end, shape.endAnchor, copy);
                                if (drawn({a, b})) {
                                    colour(_lines.color);
                                    out.emplace_back(DrawnPage::Stroke{
                                        geo::BRep2d{{polyline({a, Point2d(b.x(), a.y()), b, Point2d(a.x(), b.y())}, true)}}, lineWidth(geometry.lineWidth)});
                                }
                            } else if constexpr (std::is_same_v<G, Polygon>) {
                                const geo::RigidTransform placement = geometry.placement.value_or(geo::RigidTransform{});
                                const geo::RigidTransform placed{resolve(placement.position, shape.anchor, copy), placement.angle};
                                if (!drawn({placed.position})) {
                                    return {};
                                }
                                const geo::Matrix3x3d matrix = placed.matrix();
                                geo::BRep2d region;
                                for (const auto& contour : geometry.contours) {
                                    std::vector<Point2d> points;
                                    for (const auto& point : contour.points) {
                                        points.push_back(geo::transformPoint(matrix, point));
                                    }
                                    if (points.size() > 2) {
                                        region.loops.push_back(polyline(points, true));
                                    }
                                }
                                if (region.loops.empty()) {
                                    return {};
                                }
                                colour(_lines.color);
                                out.emplace_back(DrawnPage::Fill{region});
                                if (const double width = geometry.lineWidth.value_or(0.0); width > 0.0) {
                                    out.emplace_back(DrawnPage::Stroke{std::move(region), std::max(width, page.minimumPen)});
                                }
                            } else {
                                const Point2d at = resolve(geometry.position.value_or(Point2d{}), shape.anchor, copy);
                                if (!drawn({at})) {
                                    return {};
                                }
                                const auto index = _images.add(geometry.data);
                                if (!index) {
                                    return std::unexpected(Error{ErrorCode::InvalidValue, "a worksheet bitmap cannot be decoded"});
                                }
                                out.emplace_back(placedImage(_images, *index, at, geometry.scale.value_or(1.0)));
                            }
                            return {};
                        },
                        shape.geometry);
                    if (!done) {
                        return std::unexpected(done.error());
                    }
                }
            } else if (const auto* textItem = std::get_if<worksheet::TextItemPtr>(&item)) {
                const worksheet::TextItem& text = **textItem;
                if (!onPage(text, page.number)) {
                    continue;
                }
                for (const auto& [copy, at] : placedCopies(text, setup, page.size)) {
                    qicad::Text shown = text.text;
                    shown.markup = false;
                    shown.text = page.expand(copy == 0 ? std::string_view(text.text.text)
                                                       : std::string_view(incrementLabel(text.text.text, copy * text.incrementLabel.value_or(1))));
                    if (shown.text.empty()) {
                        continue;
                    }
                    shown.font = worksheetTextFont(text, setup, page.minimumPen);
                    shown.justification = shown.justification.value_or(Justification{HorizontalJustification::Left, VerticalJustification::Center});
                    const double maxLength = text.maxLength.value_or(0.0);
                    const double maxHeight = text.maxHeight.value_or(0.0);
                    if (maxLength > 0.0 || maxHeight > 0.0) {
                        const auto size = shown.font.measureText(shown.text, _environment.fontPaths, _environment.useSystemFonts);
                        if (!size) {
                            return std::unexpected(size.error());
                        }
                        if (maxLength > 0.0 && size->x() > maxLength) {
                            *shown.font.width *= maxLength / size->x();
                        }
                        if (maxHeight > 0.0 && size->y() > maxHeight) {
                            *shown.font.height *= maxHeight / size->y();
                        }
                    }
                    auto glyphs = shown.brep(_environment.fontPaths, _environment.useSystemFonts);
                    if (!glyphs) {
                        return std::unexpected(glyphs.error());
                    }
                    if (glyphs->loops.empty()) {
                        continue;
                    }
                    colour(shown.font.color.value_or(_lines.color));
                    const geo::Matrix3x3d placed = geo::RigidTransform{at, text.placement.angle}.matrix();
                    out.emplace_back(DrawnPage::Fill{glyphs->transformed(placed)});
                    // Searchable lines over the glyphs.
                    auto lines = textLines(shown, _environment.fontPaths, _environment.useSystemFonts);
                    if (!lines) {
                        return std::unexpected(lines.error());
                    }
                    for (auto& line : *lines) {
                        out.emplace_back(DrawnPage::Text{std::move(line.text), placed * line.matrix, std::move(line.advances)});
                    }
                }
            }
        }
        return out;
    }

    std::vector<WorksheetText> worksheetTexts(const worksheet::Content& worksheet, const Vector2d& size, std::int64_t number) {
        std::vector<WorksheetText> out;
        for (std::size_t index = 0; index < worksheet.items.size(); ++index) {
            const auto* textItem = std::get_if<worksheet::TextItemPtr>(&worksheet.items[index]);
            if (textItem == nullptr || !onPage(**textItem, number)) {
                continue;
            }
            const worksheet::TextItem& text = **textItem;
            for (const auto& [copy, at] : placedCopies(text, worksheet.setup, size)) {
                out.push_back({index, copy, copy == 0 ? text.text.text : incrementLabel(text.text.text, copy * text.incrementLabel.value_or(1)), at});
            }
        }
        return out;
    }

}  // namespace qicad::detail
