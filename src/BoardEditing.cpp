// Changing a board through Mutable<Board>.
#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

#include "Detail/Shapes.hpp"
#include "KiCad/Board.hpp"
#include "KiCad/Board/BarcodeItem.hpp"
#include "KiCad/Board/DimensionItem.hpp"
#include "KiCad/Board/DrillItems.hpp"
#include "KiCad/Board/Footprint.hpp"
#include "KiCad/Board/FootprintInstanceItem.hpp"
#include "KiCad/Board/FootprintText.hpp"
#include "KiCad/Board/GeneratedItem.hpp"
#include "KiCad/Board/GridItem.hpp"
#include "KiCad/Board/ImageItem.hpp"
#include "KiCad/Board/Item.hpp"
#include "KiCad/Board/Items.hpp"
#include "KiCad/Board/Layers.hpp"
#include "KiCad/Board/Model3D.hpp"
#include "KiCad/Board/Pad.hpp"
#include "KiCad/Board/ReferencePointItem.hpp"
#include "KiCad/Board/ShapeItem.hpp"
#include "KiCad/Board/TableItem.hpp"
#include "KiCad/Board/TargetItem.hpp"
#include "KiCad/Board/TextItem.hpp"
#include "KiCad/Board/TrackItems.hpp"
#include "KiCad/Board/ZoneItem.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Footprint.hpp"
#include "KiCad/Geometry/Box.hpp"
#include "KiCad/Geometry/RigidTransform.hpp"
#include "KiCad/Indirect.hpp"
#include "KiCad/Item.hpp"

namespace kicad {

    namespace {

        /// The inner copper layer number of `name` ("In3.Cu" is 3), if it is one.
        std::optional<std::int64_t> innerLayerNumber(const std::string& name) {
            if (name.size() < 6 || !name.starts_with("In") || !name.ends_with(".Cu")) {
                return std::nullopt;
            }
            const std::string digits = name.substr(2, name.size() - 5);
            if (!std::ranges::all_of(digits, [](char c) { return c >= '0' && c <= '9'; })) {
                return std::nullopt;
            }
            return std::stoll(digits);
        }

        /// A flip: a reflection of the plane, and the swap of the board's sides.
        struct Flip {
            Matrix3x3d matrix;
            double axisDegrees = 90.0;
            /// Whether the axis is parallel to neither x nor y.
            bool oblique = false;
            std::int64_t innerLayers = 0;

            Flip(const Axis& axis, std::int64_t innerLayers) : matrix(axis.reflection()), axisDegrees(axis.angle().degrees()), innerLayers(innerLayers) {
                oblique = axis.direction.x() != 0.0 && axis.direction.y() != 0.0;
            }

            /// The same swap of sides, reflecting across `axis` instead.
            [[nodiscard]] Flip across(const Axis& axis) const { return {axis, innerLayers}; }

            [[nodiscard]] Point2d point(const Point2d& p) const { return transformPoint(matrix, p); }

            /// The direction `angle` points in, reflected.
            [[nodiscard]] Angled angle(const Angled& angle) const { return Angled::degrees(2.0 * axisDegrees - angle.degrees()).normalised(); }

            /// The angle of a frame whose own x axis is reversed, to match a frame
            /// at `angle` reflected: reflecting turns R(a) into R(2θ - a) with y
            /// reversed, which is R(2θ + 180 - a) with x reversed.
            [[nodiscard]] Angled mirroredAngle(const Angled& angle) const { return Angled::degrees(2.0 * axisDegrees + 180.0 - angle.degrees()).normalised(); }

            [[nodiscard]] std::string layer(const std::string& name) const {
                if (name.starts_with("F.")) {
                    return "B." + name.substr(2);
                }
                if (name.starts_with("B.")) {
                    return "F." + name.substr(2);
                }
                if (const auto number = innerLayerNumber(name); number && *number >= 1 && *number <= innerLayers) {
                    return "In" + std::to_string(innerLayers + 1 - *number) + ".Cu";
                }
                return name;
            }

            void layer(std::optional<std::string>& name) const {
                if (name) {
                    *name = layer(*name);
                }
            }

            void layers(StringList& names) const {
                for (auto& name : names) {
                    name = layer(name);
                }
            }

            void point(std::optional<Point2d>& p) const {
                if (p) {
                    *p = point(*p);
                }
            }

            void points(std::vector<PathElement>& elements) const {
                for (auto& element : elements) {
                    if (auto* p = kicad::getIf<Point2d>(&element)) {
                        *p = point(*p);
                    } else if (auto* arc = kicad::getIf<PathArc>(&element)) {
                        arc->start = point(arc->start);
                        arc->mid = point(arc->mid);
                        arc->end = point(arc->end);
                    }
                }
            }

            /// Text is mirrored, so its frame turns as one with x reversed.
            void text(Text& t) const {
                t.placement.position = point(t.placement.position);
                const Angled turned = mirroredAngle(t.placement.angle.value_or(Angled{}));
                if (t.placement.angle || turned.degrees() != 0.0) {
                    t.placement.angle = turned;
                }
                Justification justification = t.justification.value_or(Justification{});
                justification.mirror = !justification.mirror;
                t.justification = justification;
            }
        };

        /// The four corners of the box from `start` to `end`.
        std::vector<PathElement> corners(const Point2d& start, const Point2d& end) {
            return {start, Point2d{end.x(), start.y()}, end, Point2d{start.x(), end.y()}};
        }

        /// A text box or table cell.  One without corner points is given them
        /// when its sides would no longer be parallel to the axes.
        template <class B>
        void flipBox(B& box, const Flip& flip) {
            if (flip.oblique && box.points.empty() && box.end) {
                box.points = corners(box.text.placement.position, *box.end);
            }
            flip.text(box.text);
            flip.point(box.end);
            flip.points(box.points);
            flip.layer(box.layer);
        }

        /// `arc` reflected: its center moves and it sweeps the other way.
        geometry::Arc2d flipped(const geometry::Arc2d& arc, const Flip& flip) {
            return {flip.point(arc.center), arc.radius, flip.angle(arc.start), Angled::degrees(-arc.sweep.degrees())};
        }

        /// Reflecting an ellipse's frame reverses its parameter, so the arc
        /// from s to e becomes the arc from -e to -s.
        geometry::EllipseArc2d flipped(const geometry::EllipseArc2d& arc, const Flip& flip) {
            return {flip.point(arc.center), arc.radii, flip.angle(arc.rotation), Angled::degrees(-arc.end().degrees()), arc.sweep};
        }

        void flipShape(geometry::BRep2d& shape, const Flip& flip) {
            for (auto& loop : shape.loops) {
                for (auto& edge : loop.edges) {
                    kicad::visit(
                        [&](auto& e) {
                            using E = std::decay_t<decltype(e)>;
                            if constexpr (std::is_same_v<E, geometry::Arc2d> || std::is_same_v<E, geometry::EllipseArc2d>) {
                                e = flipped(e, flip);
                            } else {
                                e = e.transformed(flip.matrix);
                            }
                        },
                        edge);
                }
            }
        }

        void flipItem(board::ShapeItem& g, const Flip& flip) {
            // A square-cornered rectangle stays axis-aligned only across a
            // horizontal or vertical axis; across any other it becomes a polygon.
            if (const auto* round = kicad::getIf<geometry::RoundBox2d>(&g.shape); round && flip.oblique && round->radius == 0.0) {
                g.shape = round->box;
            }
            if (const auto* box = kicad::getIf<geometry::Box2d>(&g.shape); box && flip.oblique) {
                g.shape = geometry::BRep2d{{detail::pathLoop(corners(box->start, box->end))}};
            }
            kicad::visit(
                [&](auto& shape) {
                    using T = std::decay_t<decltype(shape)>;
                    if constexpr (std::is_same_v<T, geometry::Line2d> || std::is_same_v<T, geometry::Box2d>) {
                        shape = {flip.point(shape.start), flip.point(shape.end)};
                    } else if constexpr (std::is_same_v<T, geometry::RoundBox2d>) {
                        shape.box = {flip.point(shape.box.start), flip.point(shape.box.end)};
                    } else if constexpr (std::is_same_v<T, geometry::Circle2d>) {
                        shape.center = flip.point(shape.center);
                    } else if constexpr (std::is_same_v<T, geometry::Arc2d> || std::is_same_v<T, geometry::EllipseArc2d>) {
                        shape = flipped(shape, flip);
                    } else if constexpr (std::is_same_v<T, geometry::BRep2d>) {
                        flipShape(shape, flip);
                    } else if constexpr (std::is_same_v<T, geometry::Bezier2d>) {
                        shape = shape.transformed(flip.matrix);
                    } else {
                        shape.center = flip.point(shape.center);
                        shape.rotation = flip.angle(shape.rotation);
                    }
                },
                g.shape);
            flip.layer(g.layer);
        }

        void flipItem(board::TextItem& t, const Flip& flip) {
            flip.text(t.text);
            flip.layer(t.layer);
        }

        void flipItem(board::TextBoxItem& t, const Flip& flip) {
            flipBox(t, flip);
        }

        void flipItem(board::TableItem& t, const Flip& flip) {
            for (auto& cell : t.cells) {
                flipBox(cell, flip);
            }
            flip.layer(t.layer);
        }

        void flipItem(board::ImageItem& i, const Flip& flip) {
            flip.point(i.at);
            flip.layer(i.layer);
        }

        void flipItem(board::DimensionItem& d, const Flip& flip) {
            flip.points(d.points);
            if (d.type == board::DimensionType::Aligned && d.height) {
                *d.height = -*d.height;
            }
            if (d.text) {
                flipItem(*d.text, flip);
            }
            flip.layer(d.layer);
        }

        void flipItem(board::TargetItem& t, const Flip& flip) {
            flip.point(t.at);
            flip.layer(t.layer);
        }

        void flipItem(board::GeneratedItem& g, const Flip& flip) {
            flip.layer(g.layer);
        }

        void flipItem(board::BarcodeItem& b, const Flip& flip) {
            if (b.at) {
                b.at->position = flip.point(b.at->position);
                if (b.at->angle) {
                    b.at->angle = flip.angle(*b.at->angle);
                }
            }
            flip.layer(b.layer);
        }

        void flipItem(board::GridItem& g, const Flip& flip) {
            flip.point(g.at);
        }

        void flipItem(board::DrillMapItem& d, const Flip& flip) {
            flip.layer(d.layer);
        }

        void flipItem(board::SegmentItem& s, const Flip& flip) {
            s.start = flip.point(s.start);
            s.end = flip.point(s.end);
            flip.layer(s.layer);
        }

        void flipItem(board::TrackArcItem& a, const Flip& flip) {
            a.start = flip.point(a.start);
            a.mid = flip.point(a.mid);
            a.end = flip.point(a.end);
            flip.layer(a.layer);
        }

        void flipItem(board::ZoneItem& z, const Flip& flip) {
            flip.layers(z.layers);
            for (auto& polygon : z.polygons) {
                flipShape(polygon.shape, flip);
            }
            for (auto& polygon : z.filledPolygons) {
                flipShape(polygon.shape, flip);
                if (!polygon.layer.empty()) {
                    polygon.layer = flip.layer(polygon.layer);
                }
            }
        }

        void flipItem(board::ReferencePointItem& r, const Flip& flip) {
            r.at = flip.point(r.at);
            flip.layer(r.layer);
        }

        void flipItem(board::TextAttributes& t, const Flip& flip) {
            flip.text(t.text);
            flip.layer(t.layer);
        }

        void flipItem(board::FootprintText& t, const Flip& flip) {
            flipItem(t.attributes, flip);
        }

        void flipItem(board::FootprintProperty& p, const Flip& flip) {
            flipItem(p.attributes, flip);
        }

        void flipItem(board::ExtrudedBody& b, const Flip& flip) {
            flip.layer(b.layer);
        }

        void flipPrimitives(std::vector<board::PadPrimitive>& primitives, const Flip& flip) {
            for (auto& primitive : primitives) {
                if (auto* g = kicad::getIf<board::ShapeItem>(&primitive)) {
                    flipItem(*g, flip);
                }
            }
        }

        void flipChamfer(std::optional<board::ChamferCorners>& chamfer) {
            if (chamfer) {
                std::swap(chamfer->topLeft, chamfer->bottomLeft);
                std::swap(chamfer->topRight, chamfer->bottomRight);
            }
        }

        void flipDelta(std::optional<Point2d>& delta) {
            if (delta) {
                delta->y() = -delta->y();
            }
        }

        void flipSpan(std::optional<board::LayerSpanDrill>& drill, const Flip& flip) {
            if (drill) {
                flip.layer(drill->startLayer);
                flip.layer(drill->endLayer);
            }
        }

        /// The span's ends swap too, so it still runs from front to back.
        void flipItem(board::ViaItem& v, const Flip& flip) {
            v.at = flip.point(v.at);
            if (v.layers) {
                v.layers = board::ViaLayers{flip.layer(v.layers->end), flip.layer(v.layers->start)};
            }
            flipSpan(v.backdrill, flip);
            flipSpan(v.tertiaryDrill, flip);
            for (auto* protection : {&v.tenting, &v.covering, &v.plugging}) {
                if (*protection) {
                    std::swap((*protection)->front, (*protection)->back);
                }
            }
        }

        /// The pad's own shape is mirrored across its x axis, which reflecting
        /// its frame leaves it with.
        void flipItem(board::Pad& p, const Flip& flip) {
            const Flip local = flip.across(Axis::X);
            if (p.at) {
                p.at->position = flip.point(p.at->position);
                const Angled turned = flip.angle(p.at->angle.value_or(Angled{}));
                if (p.at->angle || turned.degrees() != 0.0) {
                    p.at->angle = turned;
                }
            }
            if (p.drill) {
                local.point(p.drill->offset);
            }
            flip.layers(p.layers);
            flip.layers(p.zoneLayerConnections);
            flipDelta(p.rectangleDelta);
            flipChamfer(p.chamfer);
            if (p.thermalBridgeAngle) {
                p.thermalBridgeAngle = local.angle(*p.thermalBridgeAngle);
            }
            flipSpan(p.backdrill, flip);
            flipSpan(p.tertiaryDrill, flip);
            std::swap(p.frontPostMachining, p.backPostMachining);
            flipPrimitives(p.primitives, local);
            if (p.padstack) {
                for (auto& layer : p.padstack->layers) {
                    layer.name = flip.layer(layer.name);
                    local.point(layer.offset);
                    flipDelta(layer.rectangleDelta);
                    flipChamfer(layer.chamfer);
                    if (layer.thermalBridgeAngle) {
                        layer.thermalBridgeAngle = local.angle(*layer.thermalBridgeAngle);
                    }
                    flipPrimitives(layer.primitives, local);
                }
            }
        }

        /// The frame is reflected and its x axis reversed, so the children are
        /// mirrored across their own y axis.
        void flipFrame(board::FootprintTransform& frame, const Flip& flip) {
            frame.translate = flip.point(frame.translate);
            frame.rotate = flip.mirroredAngle(frame.rotate);
        }

        void flipItem(board::FootprintInstanceItem& f, const Flip& flip) {
            board::FootprintTransform frame = f.transform.value_or(board::FootprintTransform{});
            flipFrame(frame, flip);
            f.transform = frame;
            if (f.unresolvedFrame) {
                flipFrame(*f.unresolvedFrame, flip);
            }
            flip.layer(f.layer);
            flip.layers(f.footprint.privateLayers);
            const Flip local = flip.across(Axis::Y);
            for (auto& child : f.footprint.items) {
                kicad::visit(
                    [&](auto& c) {
                        if constexpr (requires { flipItem(c, local); }) {
                            flipItem(c, local);
                        }
                    },
                    child);
            }
        }

        /// The smallest box containing `a` and `b`.
        geometry::Box2d unite(const geometry::Box2d& a, const geometry::Box2d& b) {
            return {
                Point2d{std::min(a.min().x(), b.min().x()), std::min(a.min().y(), b.min().y())},
                Point2d{std::max(a.max().x(), b.max().x()), std::max(a.max().y(), b.max().y())}};
        }

        /// The box around the parts of `item` this library can bound.
        std::optional<geometry::Box2d> bounds(const board::Item& item, const Environment& environment) {
            return kicad::visit(
                [&](const auto& i) -> std::optional<geometry::Box2d> {
                    using T = std::remove_cvref_t<decltype(i)>;
                    if constexpr (std::derived_from<T, kicad::Item>) {
                        auto box = i.boundingBox(environment);
                        return box ? std::optional(*box) : std::nullopt;
                    } else if constexpr (std::is_same_v<T, board::DimensionItem>) {
                        std::optional<geometry::Box2d> box;
                        for (const auto& element : i.points) {
                            if (const auto* p = kicad::getIf<Point2d>(&element)) {
                                box = box ? unite(*box, {*p, *p}) : geometry::Box2d{*p, *p};
                            }
                        }
                        return box;
                    } else {
                        return std::nullopt;
                    }
                },
                item);
        }

    }  // namespace

    const board::FootprintInstanceItem& Mutable<Board>::placeFootprint(const Footprint& footprint, geometry::RigidTransform position) {
        board::FootprintInstanceItem placed;
        placed.footprint = footprint.content();
        placed.layer = "F.Cu";
        placed.uuid = newUuid();
        placed.transform = board::FootprintTransform{position.position, position.angle.value_or(Angled::degrees(0)), Point2d{1.0, 1.0}};
        return kicad::get<board::FootprintInstanceItem>(element(&board::Content::items, addItem(std::move(placed))));
    }

    void Mutable<Board>::flipItems(std::span<board::Item> items, Axis axis) {
        const auto inner = std::ranges::count_if(document().layers(), [](const board::LayerDefinition& l) { return innerLayerNumber(l.name).has_value(); });
        const Flip flip(axis, inner);
        for (auto& item : items) {
            kicad::visit(
                [&](auto& i) {
                    if constexpr (requires { flipItem(i, flip); }) {
                        flipItem(i, flip);
                    }
                },
                item);
            const ItemId id = kicad::visit(
                [](const auto& i) {
                    if constexpr (std::derived_from<std::remove_cvref_t<decltype(i)>, kicad::Item>) {
                        return i.id;
                    } else {
                        return ItemId{};
                    }
                },
                item);
            if (id != ItemId{}) {
                (void)replaceItem(id, item);
            }
        }
    }

    void Mutable<Board>::flipItems(std::span<board::Item> items) {
        const Environment environment;
        std::optional<geometry::Box2d> box;
        for (const auto& item : items) {
            if (const auto b = bounds(item, environment)) {
                box = box ? unite(*box, *b) : *b;
            }
        }
        flipItems(items, box ? Axis::vertical((box->min() + box->max()) * 0.5) : Axis::Y);
    }

}  // namespace kicad
