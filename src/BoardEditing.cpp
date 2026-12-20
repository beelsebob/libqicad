/// @file
/// Changing a board through Mutable<Board>.
#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <numbers>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

#include "Detail/BoardImages.hpp"
#include "Detail/Shapes.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/BarcodeItem.hpp"
#include "QiCad/Board/DimensionItem.hpp"
#include "QiCad/Board/DrillItems.hpp"
#include "QiCad/Board/Footprint.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/FootprintText.hpp"
#include "QiCad/Board/GeneratedItem.hpp"
#include "QiCad/Board/GridItem.hpp"
#include "QiCad/Board/ImageItem.hpp"
#include "QiCad/Board/Item.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/Layers.hpp"
#include "QiCad/Board/Model3D.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Board/ReferencePointItem.hpp"
#include "QiCad/Board/ShapeItem.hpp"
#include "QiCad/Board/StackupTableItem.hpp"
#include "QiCad/Board/TableItem.hpp"
#include "QiCad/Board/TargetItem.hpp"
#include "QiCad/Board/TextItem.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Item.hpp"

namespace qicad {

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
            Axis axis;
            Matrix3x3d matrix;
            double axisDegrees = 90.0;
            /// Whether the axis is parallel to neither x nor y.
            bool oblique = false;
            std::int64_t innerLayers = 0;

            Flip(const Axis& theAxis, std::int64_t theInnerLayers)
            : axis(theAxis), matrix(theAxis.reflection()), axisDegrees(-theAxis.angle().degrees()), innerLayers(theInnerLayers) {
                oblique = axis.direction.x() != 0.0 && axis.direction.y() != 0.0;
            }

            /// The same swap of sides, reflecting across `axis` instead.
            [[nodiscard]] Flip across(const Axis& other) const { return {other, innerLayers}; }

            /// This reflection as seen from `frame`'s own coordinates: reflecting
            /// a frame's contents by it reflects them on the board by this one,
            /// with the frame left where it is.
            [[nodiscard]] Flip inFrame(const geo::RigidTransform& frame) const {
                const Vector2d direction = transformPoint(geo::placementRotationMatrix(-frame.angle), axis.direction);
                return across(Axis{transformPoint(frame.inverseMatrix(), axis.point), direction});
            }

            /// As inFrame(), for a frame whose origin moves to its reflection
            /// (with its angle kept): the reflection of directions alone.
            [[nodiscard]] Flip directionsInFrame(const geo::RigidTransform& frame) const {
                return across(Axis{Point2d{}, transformPoint(geo::placementRotationMatrix(-frame.angle), axis.direction)});
            }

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
                    if (auto* p = qicad::getIf<Point2d>(&element)) {
                        *p = point(*p);
                    } else if (auto* arc = qicad::getIf<PathArc>(&element)) {
                        arc->start = point(arc->start);
                        arc->mid = point(arc->mid);
                        arc->end = point(arc->end);
                    }
                }
            }

            /// A frame reflected, with its own x axis reversed (see
            /// mirroredAngle()): its contents are then mirrored across their own
            /// y axis.
            template <class T>
            [[nodiscard]] T position(T position) const {
                position.position = point(position.position);
                position.angle = mirroredAngle(position.angle);
                return position;
            }

            /// A frame reflected, with its own y axis reversed: its contents are
            /// then mirrored across their own x axis.
            [[nodiscard]] geo::RigidTransform reflected(geo::RigidTransform position) const {
                position.position = point(position.position);
                position.angle = angle(position.angle);
                return position;
            }

            /// A frame whose origin is reflected, and which keeps its angle.
            [[nodiscard]] geo::RigidTransform moved(geo::RigidTransform position) const {
                position.position = point(position.position);
                return position;
            }

            /// Text is mirrored, so its frame turns as one with x reversed.
            /// Justification that is the default again is left out, so
            /// flipping twice gives back what was read.
            void text(Text& t) const {
                Justification justification = t.justification.value_or(Justification{});
                justification.mirror = !justification.mirror;
                t.justification = justification == Justification{} ? std::nullopt : std::optional(justification);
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
                box.points = corners(box.position().position, *box.end);
            }
            box.setPosition(flip.position(box.position()));
            flip.text(box.text);
            flip.point(box.end);
            flip.points(box.points);
            box.layer() = flip.layer(box.layer());
        }

        /// `arc` reflected: its center moves and it sweeps the other way.
        geo::Arc2d flipped(const geo::Arc2d& arc, const Flip& flip) {
            return {flip.point(arc.center), arc.radius, flip.angle(arc.start), Angled::degrees(-arc.sweep.degrees())};
        }

        /// Reflecting an ellipse's frame reverses its parameter, so the arc
        /// from s to e becomes the arc from -e to -s.
        geo::EllipseArc2d flipped(const geo::EllipseArc2d& arc, const Flip& flip) {
            return {flip.point(arc.center), arc.radii, flip.angle(arc.rotation), Angled::degrees(-arc.end().degrees()), arc.sweep};
        }

        void flipShape(geo::BRep2d& shape, const Flip& flip) {
            for (auto& loop : shape.loops) {
                for (auto& edge : loop.edges) {
                    qicad::visit(
                        [&](auto& e) {
                            using E = std::decay_t<decltype(e)>;
                            if constexpr (std::is_same_v<E, geo::Arc2d> || std::is_same_v<E, geo::EllipseArc2d>) {
                                e = flipped(e, flip);
                            } else {
                                e = e.transformed(flip.matrix);
                            }
                        },
                        edge);
                }
            }
        }

        /// The shape is reflected in its own frame, which stays where it is.
        void flipItem(board::ShapeItem& g, const Flip& board) {
            const Flip flip = board.inFrame(g.position());
            // A square-cornered rectangle stays axis-aligned only across a
            // horizontal or vertical axis; across any other it becomes a polygon.
            if (const auto* round = qicad::getIf<geo::RoundBox2d>(&g.shape); round && flip.oblique && round->radius == 0.0) {
                // Copied first, as assigning to the shape ends the box it is in.
                const geo::Box2d square = round->box;
                g.shape = square;
            }
            if (const auto* box = qicad::getIf<geo::Box2d>(&g.shape); box && flip.oblique) {
                g.shape = geo::BRep2d{{detail::pathLoop(corners(box->start, box->end))}};
            }
            qicad::visit(
                [&](auto& shape) {
                    using T = std::decay_t<decltype(shape)>;
                    if constexpr (std::is_same_v<T, geo::Line2d> || std::is_same_v<T, geo::Box2d>) {
                        shape = {flip.point(shape.start), flip.point(shape.end)};
                    } else if constexpr (std::is_same_v<T, geo::RoundBox2d>) {
                        shape.box = {flip.point(shape.box.start), flip.point(shape.box.end)};
                    } else if constexpr (std::is_same_v<T, geo::Circle2d>) {
                        // Its frame is turned to keep its end on the local x
                        // axis, where the outline starts.
                        const Matrix3x3d placement = g.position().matrix();
                        const Point2d center = geo::transformPoint(placement, flip.point(shape.center));
                        const Vector2d radius = geo::transformPoint(placement, flip.point(shape.center + Vector2d{shape.radius, 0.0})) - center;
                        g.setPosition(geo::RigidTransform(center, geo::Angled::degrees(std::atan2(-radius.y(), radius.x()) * 180.0 / std::numbers::pi)));
                        shape.center = {};
                    } else if constexpr (std::is_same_v<T, geo::Arc2d> || std::is_same_v<T, geo::EllipseArc2d>) {
                        shape = flipped(shape, flip);
                    } else if constexpr (std::is_same_v<T, geo::BRep2d>) {
                        flipShape(shape, flip);
                    } else if constexpr (std::is_same_v<T, geo::Bezier2d>) {
                        shape = shape.transformed(flip.matrix);
                    } else {
                        shape.center = flip.point(shape.center);
                        shape.rotation = flip.angle(shape.rotation);
                    }
                },
                g.shape);
            g.layer() = board.layer(g.layer());
            board.layer(g.maskLayer);
        }

        void flipItem(board::TextItem& t, const Flip& flip) {
            t.setPosition(flip.position(t.position()));
            flip.text(t.text);
            t.layer() = flip.layer(t.layer());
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
            // Reversing columns is reversing rows and half a turn: KiCad does the
            // first for an image of its own, flipped left to right.
            const bool columns = flip.axis.direction.x() == 0.0;
            geo::RigidTransform position = flip.reflected(i.position());
            if (columns) {
                position.angle = (-i.position().angle).normalised();
            }
            i.setPosition(position);
            // A picture that cannot be decoded stays as it is.
            (void)detail::changePixels(i, columns ? detail::PixelChange::ReverseColumns : detail::PixelChange::ReverseRows);
            i.layer() = flip.layer(i.layer());
        }

        void flipItem(board::DimensionItem& d, const Flip& flip) {
            flip.points(d.points);
            if (d.type == board::DimensionType::Aligned && d.height) {
                *d.height = -*d.height;
            }
            if (d.text) {
                flipItem(*d.text, flip);
            }
            d.layer = flip.layer(d.layer);
        }

        void flipItem(board::TargetItem& t, const Flip& flip) {
            t.setPosition(flip.moved(t.position()));
            t.layer() = flip.layer(t.layer());
        }

        void flipItem(board::GeneratedItem& g, const Flip& flip) {
            g.layer = flip.layer(g.layer);
        }

        void flipItem(board::BarcodeItem& b, const Flip& flip) {
            b.setPosition(flip.reflected(b.position()));
            b.layer() = flip.layer(b.layer());
        }

        void flipItem(board::GridItem& g, const Flip& flip) {
            g.setPosition(flip.moved(g.position()));
        }

        void flipItem(board::DrillMapItem& d, const Flip& flip) {
            d.layer() = flip.layer(d.layer());
        }

        /// The start moves; the end, relative to it, turns with the reflection.
        void flipItem(board::SegmentItem& s, const Flip& flip) {
            s.end = flip.directionsInFrame(s.position()).point(s.end);
            s.setPosition(flip.moved(s.position()));
            s.layer() = flip.layer(s.layer());
            flip.layer(s.maskLayer);
        }

        /// The mid point moves; the arc, relative to it, is reflected about it.
        void flipItem(board::TrackArcItem& a, const Flip& flip) {
            a.arc = flipped(a.arc, flip.directionsInFrame(a.position()));
            a.setPosition(flip.moved(a.position()));
            a.layer() = flip.layer(a.layer());
            flip.layer(a.maskLayer);
        }

        /// The outlines are reflected in the zone's own frame, which stays
        /// where it is.
        void flipItem(board::ZoneItem& z, const Flip& board) {
            const Flip flip = board.inFrame(z.position());
            flip.layers(z.layers);
            for (auto& polygon : z.polygons) {
                flipShape(polygon.shape, flip);
            }
            // The hatch and thieving orientations and the hatch positions are
            // stored values that a flip leaves as they are.
            for (auto& p : z.layerProperties) {
                p.layer = flip.layer(p.layer);
            }
        }

        void flipItem(board::ReferencePointItem& r, const Flip& flip) {
            r.setPosition(flip.moved(r.position()));
            r.layer() = flip.layer(r.layer());
        }

        void flipItem(board::TextAttributes& t, const Flip& flip) {
            flip.text(t.text);
            flip.layer(t.layer);
        }

        void flipItem(board::FootprintText& t, const Flip& flip) {
            t.position = flip.position(t.position);
            flipItem(t.attributes, flip);
        }

        void flipItem(board::FootprintProperty& p, const Flip& flip) {
            p.position = flip.position(p.position);
            flipItem(p.attributes, flip);
        }

        void flipItem(board::ExtrudedBody& b, const Flip& flip) {
            flip.layer(b.layer);
        }

        void flipPrimitives(std::vector<board::PadPrimitive>& primitives, const Flip& flip) {
            for (auto& primitive : primitives) {
                if (auto* g = qicad::getIf<board::ShapeItem>(&primitive)) {
                    flipItem(*g, flip);
                } else if (auto* v = qicad::getIf<board::PadThermalVector>(&primitive)) {
                    v->start = flip.point(v->start);
                    v->end = flip.point(v->end);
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
            v.setPosition(flip.moved(v.position()));
            if (v.layers) {
                v.layers = board::ViaLayers{flip.layer(v.layers->end), flip.layer(v.layers->start)};
            }
            flipSpan(v.backdrill, flip);
            flipSpan(v.tertiaryDrill, flip);
            std::swap(v.frontPostMachining, v.backPostMachining);
            flip.layers(v.zoneLayerConnections);
            if (v.padstack) {
                // The back diameter becomes the front one, held in `size`, and
                // the front one the back's record.
                const std::optional<double> front = v.diameter("F.Cu");
                const std::optional<double> back = v.diameter("B.Cu");
                std::erase_if(v.padstack->layers, [](const board::ViaPadstackLayer& l) { return l.name == "F.Cu" || l.name == "B.Cu"; });
                for (auto& layer : v.padstack->layers) {
                    layer.name = flip.layer(layer.name);
                }
                v.size = back;
                if (front) {
                    v.padstack->layers.push_back(board::ViaPadstackLayer{"B.Cu", *front});
                }
            }
            for (auto* protection : {&v.tenting, &v.covering, &v.plugging}) {
                if (*protection) {
                    std::swap((*protection)->front, (*protection)->back);
                }
            }
        }

        /// The pad's own shape is mirrored across its x axis, which reflecting
        /// its frame leaves it with.
        void flipItem(board::PadItem& p, const Flip& flip) {
            const Flip local = flip.across(Axis::X);
            p.setPosition(flip.reflected(p.position()));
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

        /// Its frame is reflected with its own y axis reversed, so that its
        /// angle stays the one seen from the front (`docs/Footprint File
        /// Format.md`: 180° less it across a vertical line, its negative across
        /// a horizontal one), and its children are mirrored across its own x
        /// axis.
        void flipItem(board::FootprintInstanceItem& f, const Flip& flip) {
            f.setPosition(flip.reflected(f.position()));
            if (f.unresolvedFrame) {
                f.unresolvedFrame->position = flip.point(f.unresolvedFrame->position);
                f.unresolvedFrame->angle = flip.angle(f.unresolvedFrame->angle);
            }
            f.layer() = flip.layer(f.layer());
            flip.layers(f.footprint.privateLayers);
            const Flip local = flip.across(Axis::X);
            for (auto& child : f.footprint.items) {
                qicad::visit(
                    [&](auto& c) {
                        if constexpr (requires { flipItem(c, local); }) {
                            flipItem(c, local);
                        }
                    },
                    child);
            }
        }

        /// The smallest box containing `a` and `b`.
        geo::Box2d unite(const geo::Box2d& a, const geo::Box2d& b) {
            return {
                Point2d{std::min(a.min().x(), b.min().x()), std::min(a.min().y(), b.min().y())},
                Point2d{std::max(a.max().x(), b.max().x()), std::max(a.max().y(), b.max().y())}};
        }

        /// The box around the parts of `item` this library can bound.
        std::optional<geo::Box2d> bounds(const board::Item& item, const Environment& environment) {
            return qicad::visit(
                [&](const auto& i) -> std::optional<geo::Box2d> {
                    using T = std::remove_cvref_t<decltype(i)>;
                    if constexpr (std::derived_from<T, qicad::Item>) {
                        auto box = i.boundingBox(environment);
                        return box ? std::optional(*box) : std::nullopt;
                    } else if constexpr (std::is_same_v<T, board::DimensionItem>) {
                        std::optional<geo::Box2d> box;
                        for (const auto& element : i.points) {
                            if (const auto* p = qicad::getIf<Point2d>(&element)) {
                                box = box ? unite(*box, {*p, *p}) : geo::Box2d{*p, *p};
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

    board::Item detail::withoutZoneFills(board::Item item) {
        if (auto* footprint = qicad::getIf<board::FootprintInstanceItem>(&item)) {
            footprint->footprint.zoneFills.clear();
        }
        return item;
    }

    const board::FootprintInstanceItem& Mutable<Board>::placeFootprint(const Footprint& footprint, geo::RigidTransform position) {
        board::FootprintInstanceItem placed(geo::SimilarityTransform(position.position, position.angle, Point2d{1.0, 1.0}), "F.Cu");
        placed.footprint = footprint.content();
        placed.uuid() = newUuid();
        return qicad::get<board::FootprintInstanceItem>(element(&board::Content::items, addItem(std::move(placed))));
    }

    void Mutable<Board>::flipItems(std::span<board::Item> items, Axis axis) {
        const auto inner = std::ranges::count_if(document().layers(), [](const board::LayerDefinition& l) { return innerLayerNumber(l.name).has_value(); });
        const Flip flip(axis, inner);
        for (auto& item : items) {
            qicad::visit(
                [&](auto& i) {
                    if constexpr (requires { flipItem(i, flip); }) {
                        flipItem(i, flip);
                    }
                },
                item);
            const ItemId id = qicad::visit(
                [](const auto& i) {
                    if constexpr (std::derived_from<std::remove_cvref_t<decltype(i)>, qicad::Item>) {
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
        std::optional<geo::Box2d> box;
        for (const auto& item : items) {
            if (const auto b = bounds(item, environment)) {
                box = box ? unite(*box, *b) : *b;
            }
        }
        flipItems(items, box ? Axis::vertical((box->min() + box->max()) * 0.5) : Axis::Y);
    }

}  // namespace qicad
