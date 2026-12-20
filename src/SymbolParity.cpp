/// @file
/// Whether a cached symbol matches its library's: see Detail/SymbolParity.hpp
/// and `docs/Electrical Rule Checking.md` (Symbol library parity).
#include "Detail/SymbolParity.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/SchematicText.hpp"
#include "QiCad/Schematic/ShapeItem.hpp"
#include "QiCad/SymbolLibrary.hpp"

namespace qicad::detail {

    namespace {

        using schematic::LibraryPin;
        using schematic::Property;
        using schematic::SymbolBody;
        using I = std::int64_t;

        /// The defaults of what a file leaves out (Schematic File Format):
        /// text sizes, pin length and pin-name offset.
        constexpr double defaultTextSize = 1.27;
        constexpr double defaultPinLength = 2.54;
        constexpr double defaultPinNameOffset = 0.508;

        /// How far apart shape coordinates (in schematic units) and angles (in
        /// tenths of a degree) may be.
        constexpr I coordinateTolerance = 2;
        constexpr I angleTolerance = 2;

        char asciiLower(char c) {
            return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
        }

        /// Millimetres in schematic units (100 nm), to the nearest, halves away from zero.
        I units(double millimetres) {
            return std::llround(millimetres * 10000.0);
        }

        /// Degrees in tenths of a degree, to the nearest.
        I tenths(double degrees) {
            return std::llround(degrees * 10.0);
        }

        /// The comparison switches, each at its default when unset.
        struct Switches {
            bool missingFields = true;
            bool extraFields = false;
            bool fieldTexts = true;
            bool fieldVisibilities = false;
            bool fieldStyles = false;
            bool fieldPositions = false;
            bool pinVisibilities = false;
            bool alternates = true;
            bool excludeFromBoard = true;
            bool excludeFromBom = false;
            bool excludeFromPositionFiles = true;
        };

        Switches switchesOf(const project::SymbolComparison& options) {
            Switches out;
            out.missingFields = options.missingFields.value_or(out.missingFields);
            out.extraFields = options.extraFields.value_or(out.extraFields);
            out.fieldTexts = options.fieldTexts.value_or(out.fieldTexts);
            out.fieldVisibilities = options.fieldVisibilities.value_or(out.fieldVisibilities);
            out.fieldStyles = options.fieldStyles.value_or(out.fieldStyles);
            out.fieldPositions = options.fieldPositions.value_or(out.fieldPositions);
            out.pinVisibilities = options.pinNameNumberVisibilities.value_or(out.pinVisibilities);
            out.alternates = options.pinAlternateFunctionDefinitions.value_or(out.alternates);
            out.excludeFromBoard = options.excludeFromBoardFlags.value_or(out.excludeFromBoard);
            out.excludeFromBom = options.excludeFromBomFlags.value_or(out.excludeFromBom);
            out.excludeFromPositionFiles = options.excludeFromPositionFileFlags.value_or(out.excludeFromPositionFiles);
            // `dnp_flags`: a library symbol has no DNP flag to compare.
            return out;
        }

        /// Each body of `definition` with its unit and style (0 and 0 for a name
        /// that gives none).
        template <class F>
        void forEachBody(const Symbol& definition, F&& visit) {
            for (const auto& item : definition.items()) {
                if (const auto* body = std::get_if<SymbolBody>(&item)) {
                    const auto unitAndStyle = schematic::bodyUnitAndStyle(definition, *body);
                    visit(*body, unitAndStyle ? unitAndStyle->first : I{0}, unitAndStyle ? unitAndStyle->second : I{0});
                }
            }
        }

        /// The value of `definition`'s property `name`, if it has it.
        std::optional<std::string> propertyText(const Symbol& definition, std::string_view name) {
            for (const auto& item : definition.items()) {
                if (const auto* property = std::get_if<Property>(&item); property && property->name == name) {
                    return property->text.text;
                }
            }
            return std::nullopt;
        }

        /// Footprint filters: whitespace-separated, each with its brace escapes decoded.
        std::vector<std::string> filters(const std::string& text) {
            std::vector<std::string> out;
            std::istringstream in(text);
            for (std::string word; in >> word;) {
                out.push_back(decodedBraceEscapes(word));
            }
            return out;
        }

        // --- the symbol's own attributes -------------------------------------------------

        I unitCount(const Symbol& definition) {
            I out = 1;
            forEachBody(definition, [&](const SymbolBody&, I unit, I) { out = std::max(out, unit); });
            return out;
        }

        std::map<I, std::string> unitNames(const Symbol& definition) {
            std::map<I, std::string> out;
            forEachBody(definition, [&](const SymbolBody& body, I unit, I) {
                if (body.unitName) {
                    out.emplace(unit, *body.unitName);
                }
            });
            return out;
        }

        /// Whether it has a De Morgan alternate, and its other styles' names: as
        /// declared, else (an old file) whether it has a style-2 body.
        std::pair<bool, StringList> bodyStyles(const Symbol& definition) {
            if (definition.bodyStyles()) {
                return {definition.bodyStyles()->demorgan, definition.bodyStyles()->names};
            }
            bool alternate = false;
            forEachBody(definition, [&](const SymbolBody&, I, I style) { alternate = alternate || style == 2; });
            return {alternate, {}};
        }

        bool sameAttributes(const Symbol& a, const Symbol& b, const Switches& on) {
            const auto offset = [](const Symbol& s) {
                return units(s.pinNames() && s.pinNames()->offset ? *s.pinNames()->offset : defaultPinNameOffset);
            };
            // The unit lock: whether there is a `ki_locked`, whatever its text.
            const auto locked = [](const Symbol& s) {
                return propertyText(s, "ki_locked").has_value();
            };
            if (a.power() != b.power() || unitCount(a) != unitCount(b) || offset(a) != offset(b) || locked(a) != locked(b)) {
                return false;
            }
            if (filters(propertyText(a, "ki_fp_filters").value_or("")) != filters(propertyText(b, "ki_fp_filters").value_or("")) ||
                propertyText(a, "ki_keywords").value_or("") != propertyText(b, "ki_keywords").value_or("")) {
                return false;
            }
            if (a.pinMaps().value_or(schematic::SymbolPinMaps{}) != b.pinMaps().value_or(schematic::SymbolPinMaps{}) ||
                a.associatedFootprints().value_or(schematic::AssociatedFootprints{}) != b.associatedFootprints().value_or(schematic::AssociatedFootprints{})) {
                return false;
            }
            if (unitNames(a) != unitNames(b) || bodyStyles(a) != bodyStyles(b)) {
                return false;
            }
            if (on.pinVisibilities) {
                const auto names = [](const Symbol& s) {
                    return s.pinNames() && s.pinNames()->hide.value_or(false);
                };
                const auto numbers = [](const Symbol& s) {
                    return s.pinNumbers() && s.pinNumbers()->hide.value_or(false);
                };
                if (names(a) != names(b) || numbers(a) != numbers(b)) {
                    return false;
                }
            }
            if (on.excludeFromBoard && a.onBoard().value_or(true) != b.onBoard().value_or(true)) {
                return false;
            }
            if (on.excludeFromBom && a.inBom().value_or(true) != b.inBom().value_or(true)) {
                return false;
            }
            if (on.excludeFromPositionFiles && a.inPositionFiles().value_or(true) != b.inPositionFiles().value_or(true)) {
                return false;
            }
            return true;
        }

        // --- shapes ----------------------------------------------------------------------

        /// A shape as it is compared: its body, privacy and position exactly,
        /// then what must match exactly, its coordinates to within two units
        /// and its angles to within two tenths of a degree.
        struct Shape {
            I unit = 0;
            I style = 0;
            bool isPrivate = false;
            I x = 0;
            I y = 0;
            int kind = 0;
            std::vector<I> exact;
            std::vector<I> near;
            std::vector<I> angles;
        };

        int within(const std::vector<I>& a, const std::vector<I>& b, I tolerance) {
            if (a.size() != b.size()) {
                return a.size() < b.size() ? -1 : 1;
            }
            for (std::size_t i = 0; i < a.size(); ++i) {
                if (std::abs(a[i] - b[i]) > tolerance) {
                    return a[i] < b[i] ? -1 : 1;
                }
            }
            return 0;
        }

        /// The order of shapes' privacy, position and content (not their bodies).
        int compareContent(const Shape& a, const Shape& b) {
            if (const auto order = std::tie(a.isPrivate, a.x, a.y, a.kind, a.exact) <=> std::tie(b.isPrivate, b.x, b.y, b.kind, b.exact); order != 0) {
                return order < 0 ? -1 : 1;
            }
            if (const int order = within(a.near, b.near, coordinateTolerance); order != 0) {
                return order;
            }
            return within(a.angles, b.angles, angleTolerance);
        }

        bool shapeBefore(const Shape& a, const Shape& b) {
            if (a.unit != b.unit || a.style != b.style) {
                return std::tie(a.unit, a.style) < std::tie(b.unit, b.style);
            }
            return compareContent(a, b) < 0;
        }

        void addPoint(std::vector<I>& to, const Point2d& point) {
            to.push_back(units(point.x()));
            to.push_back(units(point.y()));
        }

        Shape shapeOf(const schematic::ShapeItem& item, I unit, I style) {
            Shape out;
            out.unit = unit;
            out.style = style;
            out.isPrivate = item.isPrivate;
            Point2d position;
            std::visit(
                [&](const auto& g) {
                    using G = std::decay_t<decltype(g)>;
                    if constexpr (std::is_same_v<G, geo::BRep2d>) {
                        out.kind = 0;
                        std::vector<Point2d> points;
                        for (const auto& loop : g.loops) {
                            for (const auto& edge : loop.edges) {
                                points.push_back(geo::BRep2d::startPoint(edge));
                                if (const auto* arc = std::get_if<geo::Arc2d>(&edge)) {
                                    points.push_back(arc->midPoint());
                                }
                            }
                            if (!loop.edges.empty()) {
                                points.push_back(geo::BRep2d::endPoint(loop.edges.back()));
                            }
                        }
                        position = points.empty() ? Point2d{} : points.front();
                        out.exact.push_back(static_cast<I>(points.size()));
                        for (std::size_t i = 1; i < points.size(); ++i) {
                            addPoint(out.near, points[i]);
                        }
                    } else if constexpr (std::is_same_v<G, geo::Arc2d>) {
                        out.kind = 1;
                        position = g.center;
                        addPoint(out.near, g.startPoint());
                        addPoint(out.near, g.midPoint());
                        addPoint(out.near, g.endPoint());
                    } else if constexpr (std::is_same_v<G, geo::Circle2d>) {
                        out.kind = 2;
                        position = g.center;
                        out.near.push_back(units(g.radius));
                    } else if constexpr (std::is_same_v<G, geo::Box2d>) {
                        out.kind = 3;
                        position = g.start;
                        out.exact.push_back(0);
                        addPoint(out.near, g.end);
                    } else if constexpr (std::is_same_v<G, geo::RoundBox2d>) {
                        out.kind = 3;
                        position = g.box.start;
                        out.exact.push_back(units(g.radius));
                        addPoint(out.near, g.box.end);
                    } else if constexpr (std::is_same_v<G, geo::Bezier2d>) {
                        out.kind = 4;
                        position = g.start;
                        addPoint(out.near, g.control1);
                        addPoint(out.near, g.control2);
                        addPoint(out.near, g.end);
                    } else if constexpr (std::is_same_v<G, geo::Ellipse2d>) {
                        out.kind = 5;
                        position = g.center;
                        addPoint(out.near, g.radii);
                        out.angles.push_back(tenths(g.rotation.degrees()));
                    } else if constexpr (std::is_same_v<G, geo::EllipseArc2d>) {
                        out.kind = 6;
                        position = g.center;
                        addPoint(out.near, g.radii);
                        out.angles.push_back(tenths(g.rotation.degrees()));
                        out.angles.push_back(tenths(g.start.degrees()));
                        out.angles.push_back(tenths(g.end().degrees()));
                    }
                },
                item.shape);
            out.x = units(position.x());
            out.y = units(position.y());
            // No stroke has width 0; a stroke without a width, the default one.
            out.near.push_back(units(item.stroke ? item.stroke->width.value_or(defaultShapeStrokeWidth) : 0.0));
            out.exact.push_back(static_cast<I>(item.stroke && item.stroke->type ? *item.stroke->type : StrokeType::Default));
            out.exact.push_back(item.fill && item.fill->type ? static_cast<I>(*item.fill->type) : 0);
            // Its line endings are not compared.
            return out;
        }

        /// `definition`'s shapes, sorted, without repeats.
        std::vector<Shape> shapes(const Symbol& definition) {
            std::vector<Shape> out;
            forEachBody(definition, [&](const SymbolBody& body, I unit, I style) {
                for (const auto& element : body.items) {
                    if (const auto* shape = std::get_if<schematic::ShapeItemPtr>(&element)) {
                        out.push_back(shapeOf(**shape, unit, style));
                    }
                }
            });
            std::ranges::stable_sort(out, shapeBefore);
            const auto repeats = std::ranges::unique(out, [](const Shape& a, const Shape& b) { return !shapeBefore(a, b) && !shapeBefore(b, a); });
            out.erase(repeats.begin(), repeats.end());
            return out;
        }

        bool sameShapes(const Symbol& a, const Symbol& b) {
            const auto first = shapes(a);
            const auto second = shapes(b);
            if (first.size() != second.size()) {
                return false;
            }
            for (std::size_t i = 0; i < first.size(); ++i) {
                if (compareContent(first[i], second[i]) != 0) {
                    return false;
                }
            }
            return true;
        }

        // --- pins ------------------------------------------------------------------------

        /// A pin, and the unit and body style it is of.
        struct Pin {
            I unit = 0;
            I style = 0;
            const LibraryPin* pin = nullptr;

            [[nodiscard]] std::string number() const { return pin->number ? pin->number->text.text : std::string(); }
        };

        std::vector<Pin> pins(const Symbol& definition) {
            std::vector<Pin> out;
            forEachBody(definition, [&](const SymbolBody& body, I unit, I style) {
                for (const auto& element : body.items) {
                    if (const auto* pin = std::get_if<LibraryPin>(&element)) {
                        out.push_back({unit, style, pin});
                    }
                }
            });
            return out;
        }

        /// A pin text's size, in schematic units.
        std::pair<I, I> textSize(const std::optional<schematic::PinText>& text) {
            if (!text) {
                return {units(defaultTextSize), units(defaultTextSize)};
            }
            const double height = text->text.font.height.value_or(text->text.font.width.value_or(defaultTextSize));
            return {units(height), units(text->text.font.width.value_or(height))};
        }

        bool samePin(const LibraryPin& a, const LibraryPin& b, const Switches& on) {
            const auto placement = [](const LibraryPin& pin) {
                const geo::RigidTransform at = pin.at.value_or(geo::RigidTransform{});
                return std::tuple(units(at.position.x()), units(at.position.y()), tenths(at.angle.degrees()));
            };
            if (placement(a) != placement(b) || units(a.length.value_or(defaultPinLength)) != units(b.length.value_or(defaultPinLength)) ||
                a.style != b.style || a.type != b.type || a.numberDisplay != b.numberDisplay || a.stackIconOnName != b.stackIconOnName ||
                textSize(a.number) != textSize(b.number) || textSize(a.name) != textSize(b.name)) {
                return false;
            }
            if (on.pinVisibilities && a.hide.value_or(false) != b.hide.value_or(false)) {
                return false;
            }
            if (on.alternates) {
                const auto byName = [](const LibraryPin& pin) {
                    std::map<std::string, std::pair<schematic::PinElectricalType, schematic::PinGraphicStyle>> out;
                    for (const auto& alternate : pin.alternates) {
                        out.insert_or_assign(alternate.name, std::pair(alternate.type, alternate.style));
                    }
                    return out;
                };
                if (byName(a) != byName(b)) {
                    return false;
                }
            }
            return true;
        }

        /// Whether each of `first`'s pins has one in `second` it matches: the
        /// first there of its number, in a compatible unit and style (0 being
        /// either).
        bool pinsFound(const std::vector<Pin>& first, const std::vector<Pin>& second, const Switches& on) {
            for (const Pin& pin : first) {
                const std::string number = pin.number();
                const auto match = std::ranges::find_if(second, [&](const Pin& other) {
                    return other.number() == number && (pin.unit == 0 || other.unit == 0 || pin.unit == other.unit) &&
                           (pin.style == 0 || other.style == 0 || pin.style == other.style);
                });
                if (match == second.end() || !samePin(*pin.pin, *match->pin, on)) {
                    return false;
                }
            }
            return true;
        }

        // --- fields ----------------------------------------------------------------------

        /// `definition`'s fields by name (withEffectiveFields()).  Keywords,
        /// footprint filters and the unit lock are its own attributes, not fields.
        std::map<std::string, Property> fields(const Symbol& definition) {
            std::map<std::string, Property> out;
            for (const auto& item : withEffectiveFields(definition).items()) {
                const auto* property = std::get_if<Property>(&item);
                if (property != nullptr && property->name != "ki_keywords" && property->name != "ki_fp_filters" && property->name != "ki_locked") {
                    out.emplace(property->name, *property);
                }
            }
            return out;
        }

        /// Font identities: no face, `Default Font` and `KiCad Font` are the stroke font.
        std::string faceOf(const Font& font) {
            const std::string face = font.face.value_or("");
            return face == "Default Font" || face == "KiCad Font" ? std::string() : face;
        }

        bool sameField(const Property& a, const Property& b, const Switches& on) {
            if (a.isPrivate != b.isPrivate) {
                return false;
            }
            if (on.fieldTexts && a.name != "Reference" && a.text.text != b.text.text) {
                return false;
            }
            if (on.fieldVisibilities) {
                const auto hidden = [](const Property& p) {
                    return p.hide.value_or(false) || p.text.hidden.value_or(false);
                };
                if (hidden(a) != hidden(b) || a.showName.value_or(false) != b.showName.value_or(false)) {
                    return false;
                }
            }
            if (on.fieldPositions &&
                (units(a.position.position.x()) != units(b.position.position.x()) || units(a.position.position.y()) != units(b.position.position.y()))) {
                return false;
            }
            if (on.fieldStyles) {
                const auto style = [](const Property& p) {
                    const Font& font = p.text.font;
                    const double height = font.height.value_or(font.width.value_or(defaultTextSize));
                    const Justification justify = p.text.justification.value_or(Justification{});
                    return std::tuple(faceOf(font), units(height), units(font.width.value_or(height)), units(font.thickness.value_or(0.0)),
                                      tenths(p.position.angle.degrees()), units(font.lineSpacing.value_or(1.0)), justify.horizontal, justify.vertical,
                                      justify.mirror, font.italic.value_or(false), font.bold.value_or(false), font.color);
                };
                if (style(a) != style(b)) {
                    return false;
                }
            }
            return true;
        }

        /// The library's definition is the first, as KiCad compares them: so
        /// `extra_fields` governs a field only it has, and `missing_fields` one
        /// only the cached definition has.
        bool sameFields(const Symbol& library, const Symbol& cached, const Switches& on) {
            const auto first = fields(library);
            const auto second = fields(cached);
            for (const auto& [name, field] : first) {
                const auto other = second.find(name);
                if (other == second.end()) {
                    if (on.extraFields) {
                        return false;
                    }
                } else if (!sameField(field, other->second, on)) {
                    return false;
                }
            }
            if (on.missingFields) {
                for (const auto& [name, field] : second) {
                    if (!first.contains(name)) {
                        return false;
                    }
                }
            }
            return true;
        }

    }  // namespace

    Symbol withEffectiveFields(const Symbol& definition) {
        constexpr std::array<std::string_view, 5> mandatory{"Reference", "Value", "Footprint", "Datasheet", "Description"};
        constexpr std::size_t description = 4;
        const auto mandatoryIndex = [&](std::string_view name) -> std::optional<std::size_t> {
            for (std::size_t i = 0; i < mandatory.size(); ++i) {
                if (std::ranges::equal(name, mandatory[i], [](char a, char b) { return asciiLower(a) == asciiLower(b); })) {
                    return i;
                }
            }
            return std::nullopt;
        };
        const auto defaultField = [&](std::size_t index) {
            Property field;
            field.name = std::string(mandatory[index]);
            field.text.font.height = defaultTextSize;
            field.text.font.width = defaultTextSize;
            if (index >= 2) {
                field.hide = true;
            }
            return field;
        };
        Symbol out = definition;
        std::vector<schematic::SymbolItem> items;
        items.reserve(out.items().size() + mandatory.size());
        std::array<std::optional<std::size_t>, mandatory.size()> at{};
        for (auto& item : out.items()) {
            auto* property = std::get_if<Property>(&item);
            const auto index = property ? mandatoryIndex(property->name) : std::nullopt;
            if (index) {
                property->name = std::string(mandatory[*index]);
                if (at[*index]) {
                    items[*at[*index]] = std::move(item);
                } else {
                    at[*index] = items.size();
                    items.push_back(std::move(item));
                }
            } else if (property && property->name == "ki_description") {
                if (at[description]) {
                    std::get<Property>(items[*at[description]]).text.text = property->text.text;
                } else {
                    Property field = defaultField(description);
                    field.text.text = property->text.text;
                    at[description] = items.size();
                    items.push_back(std::move(field));
                }
            } else {
                items.push_back(std::move(item));
            }
        }
        // Those it lacks, before its first field (else its first body).
        auto first = std::ranges::find_if(items, [](const schematic::SymbolItem& item) { return std::holds_alternative<Property>(item); });
        if (first == items.end()) {
            first = std::ranges::find_if(items, [](const schematic::SymbolItem& item) { return std::holds_alternative<SymbolBody>(item); });
        }
        std::vector<schematic::SymbolItem> lacking;
        for (std::size_t i = 0; i < mandatory.size(); ++i) {
            if (!at[i]) {
                lacking.emplace_back(defaultField(i));
            }
        }
        items.insert(first, std::make_move_iterator(lacking.begin()), std::make_move_iterator(lacking.end()));
        out.items() = std::move(items);
        return out;
    }

    bool matchesLibrary(const Symbol& library, const Symbol& cached, const project::SymbolComparison& options) {
        const Switches on = switchesOf(options);
        if (!sameAttributes(library, cached, on) || !sameShapes(library, cached)) {
            return false;
        }
        const auto first = pins(library);
        const auto second = pins(cached);
        return pinsFound(first, second, on) && pinsFound(second, first, on) && sameFields(library, cached, on);
    }

}  // namespace qicad::detail
