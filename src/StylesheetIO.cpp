/// @file
/// Reading and writing stylesheet files: JSON for people to edit, holding
/// only what differs from the default stylesheet (see Stylesheet.hpp).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <format>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/Files.hpp"
#include "Detail/Paths.hpp"
#include "Detail/Reader.hpp"
#include "Detail/Shapes.hpp"
#include "QiCad/Json.hpp"
#include "QiCad/Stylesheet.hpp"
#include "QiCad/Worksheet.hpp"

namespace qicad {

    namespace {

        using detail::childPath;
        using detail::indexPath;
        using detail::ParseContext;
        namespace fs = std::filesystem;

        constexpr std::int64_t formatVersion = 2;

        // --- names ---------------------------------------------------------------

        /// A value and the name a file spells it with.
        template <class E>
        struct Named {
            std::string_view name;
            E value;
        };

        constexpr Named<board::FillType> boardFills[] = {
            {"solid", board::FillType::Solid}, {"none", board::FillType::None}, {"hatch", board::FillType::Hatch},
            {"reverse_hatch", board::FillType::ReverseHatch}, {"cross_hatch", board::FillType::CrossHatch},
        };

        constexpr Named<schematic::FillType> schematicFills[] = {
            {"none", schematic::FillType::None},   {"outline", schematic::FillType::Outline},
            {"background", schematic::FillType::Background}, {"color", schematic::FillType::Color},
            {"hatch", schematic::FillType::Hatch}, {"reverse_hatch", schematic::FillType::ReverseHatch},
            {"cross_hatch", schematic::FillType::CrossHatch},
        };

        constexpr Named<schematic::LabelShape> labelShapes[] = {
            {"input", schematic::LabelShape::Input},       {"output", schematic::LabelShape::Output},
            {"bidirectional", schematic::LabelShape::Bidirectional}, {"tri_state", schematic::LabelShape::TriState},
            {"passive", schematic::LabelShape::Passive},   {"dot", schematic::LabelShape::Dot},
            {"round", schematic::LabelShape::Round},       {"diamond", schematic::LabelShape::Diamond},
            {"rectangle", schematic::LabelShape::Rectangle},
        };

        template <class E, std::size_t N>
        std::string_view nameOf(const Named<E> (&names)[N], E value) {
            for (const auto& named : names) {
                if (named.value == value) {
                    return named.name;
                }
            }
            return {};
        }

        template <class E, std::size_t N>
        std::optional<E> valueOf(const Named<E> (&names)[N], std::string_view name) {
            for (const auto& named : names) {
                if (named.name == name) {
                    return named.value;
                }
            }
            return std::nullopt;
        }

        template <class E, std::size_t N>
        std::string choices(const Named<E> (&names)[N]) {
            std::string out;
            for (const auto& named : names) {
                out += (out.empty() ? "\"" : ", \"") + std::string(named.name) + '"';
            }
            return out;
        }

        /// The style members of `Styles`, by their names in the file.
        template <class Styles>
        struct StyleMember {
            std::string_view name;
            ItemStyle Styles::* member;
        };

        constexpr StyleMember<BoardStyles> boardStyleMembers[] = {
            {"background", &BoardStyles::background},
            {"board_area", &BoardStyles::boardArea},
            {"courtyard_overlap", &BoardStyles::courtyardOverlap},
            {"drc_error", &BoardStyles::drcError},
            {"drc_warning", &BoardStyles::drcWarning},
            {"drc_exclusion", &BoardStyles::drcExclusion},
            {"worksheet_lines", &BoardStyles::worksheetLines},
            {"page_border", &BoardStyles::pageBorder},
            {"grid", &BoardStyles::grid},
            {"grid_axes", &BoardStyles::gridAxes},
            {"locked_shadow", &BoardStyles::lockedShadow},
            {"non_plated_hole", &BoardStyles::nonPlatedHole},
            {"via", &BoardStyles::via},
            {"pad_name", &BoardStyles::padName},
            {"track_net_name", &BoardStyles::trackNetName},
            {"via_net_name", &BoardStyles::viaNetName},
            {"dnp", &BoardStyles::dnp},
            {"rats_nest", &BoardStyles::ratsNest},
            {"vacuum", &BoardStyles::vacuum},
        };

        constexpr StyleMember<SchematicStyles> schematicStyleMembers[] = {
            {"background", &SchematicStyles::background},
            {"worksheet_lines", &SchematicStyles::worksheetLines},
            {"page_border", &SchematicStyles::pageBorder},
            {"grid", &SchematicStyles::grid},
            {"wire", &SchematicStyles::wire},
            {"bus", &SchematicStyles::bus},
            {"bus_entry", &SchematicStyles::busEntry},
            {"junction", &SchematicStyles::junction},
            {"bus_junction", &SchematicStyles::busJunction},
            {"no_connect", &SchematicStyles::noConnectFlag},
            {"text", &SchematicStyles::text},
            {"local_label", &SchematicStyles::localLabel},
            {"global_label", &SchematicStyles::globalLabel},
            {"hierarchical_label", &SchematicStyles::hierarchicalLabel},
            {"directive_label", &SchematicStyles::directiveLabel},
            {"body_outline", &SchematicStyles::bodyOutline},
            {"body_fill", &SchematicStyles::bodyFill},
            {"pin", &SchematicStyles::pin},
            {"pin_name", &SchematicStyles::pinName},
            {"pin_number", &SchematicStyles::pinNumber},
            {"reference", &SchematicStyles::reference},
            {"value", &SchematicStyles::value},
            {"field", &SchematicStyles::field},
            {"hidden_item", &SchematicStyles::hiddenItem},
            {"sheet_border", &SchematicStyles::sheetBorder},
            {"sheet_fill", &SchematicStyles::sheetFill},
            {"sheet_name", &SchematicStyles::sheetName},
            {"sheet_file_name", &SchematicStyles::sheetFileName},
            {"sheet_field", &SchematicStyles::sheetField},
            {"sheet_pin", &SchematicStyles::sheetPin},
            {"notes", &SchematicStyles::notes},
            {"rule_area", &SchematicStyles::ruleArea},
            {"dnp", &SchematicStyles::dnp},
            {"erc_error", &SchematicStyles::ercError},
            {"erc_warning", &SchematicStyles::ercWarning},
            {"erc_exclusion", &SchematicStyles::ercExclusion},
            {"vacuum", &SchematicStyles::vacuum},
        };

        /// The silkscreen overrides, by their names in the file, with the
        /// layer whose style each applies on top of.
        struct OverrideMember {
            std::string_view name;
            std::optional<ItemStyle> BoardStyles::* member;
            std::string_view layer;
        };

        constexpr OverrideMember overrideMembers[] = {
            {"front_reference", &BoardStyles::frontSilkscreenReference, "F.SilkS"},
            {"back_reference", &BoardStyles::backSilkscreenReference, "B.SilkS"},
            {"front_value", &BoardStyles::frontSilkscreenValue, "F.SilkS"},
            {"back_value", &BoardStyles::backSilkscreenValue, "B.SilkS"},
        };

        // --- reading -------------------------------------------------------------

        /// The members of one object, each claimed as it is read; finish()
        /// reports the rest as unknown.
        class Members {
        public:
            Members(ParseContext& ctx, const Json& object, std::string path) : _ctx(ctx), _object(object), _path(std::move(path)) {}

            /// The member `key`, if present.
            const Json* get(std::string_view key) {
                const auto found = _object.find(std::string(key));
                if (found == _object.end()) {
                    return nullptr;
                }
                _claimed.emplace(key);
                return &*found;
            }

            [[nodiscard]] const std::string& path() const noexcept { return _path; }

            [[nodiscard]] std::string pathOf(std::string_view key) const { return childPath(_path, key); }

            void finish() {
                for (const auto& [key, value] : _object.items()) {
                    if (!_claimed.contains(key)) {
                        _ctx.report(ErrorCode::InvalidValue, childPath(_path, key), "unknown member");
                    }
                }
            }

        private:
            ParseContext& _ctx;
            const Json& _object;
            std::string _path;
            std::set<std::string, std::less<>> _claimed;
        };

        /// `value` as an object's members, or none after reporting it.
        std::optional<Members> objectAt(ParseContext& ctx, const Json& value, const std::string& path) {
            if (!value.is_object()) {
                ctx.typeMismatch(path, "an object", value);
                return std::nullopt;
            }
            return std::optional<Members>(std::in_place, ctx, value, path);
        }

        std::optional<double> numberAt(ParseContext& ctx, const Json& value, const std::string& path) {
            return detail::RealParser{}(ctx, value, path);
        }

        std::optional<bool> boolAt(ParseContext& ctx, const Json& value, const std::string& path) {
            return detail::BoolParser{}(ctx, value, path);
        }

        std::optional<std::string> stringAt(ParseContext& ctx, const Json& value, const std::string& path) {
            return detail::StringParser{}(ctx, value, path);
        }

        template <class E, std::size_t N>
        std::optional<E> nameAt(ParseContext& ctx, const Json& value, const std::string& path, const Named<E> (&names)[N]) {
            const auto name = stringAt(ctx, value, path);
            if (!name) {
                return std::nullopt;
            }
            const auto found = valueOf(names, *name);
            if (!found) {
                ctx.report(ErrorCode::InvalidValue, path, "\"" + *name + "\" is not one of " + choices(names));
            }
            return found;
        }

        /// `"#RRGGBB"`, `"#RRGGBBAA"`, `"rgb(R, G, B)"` or `"rgba(R, G, B, A)"`.
        std::optional<Color4f> colourAt(ParseContext& ctx, const Json& value, const std::string& path) {
            const auto text = stringAt(ctx, value, path);
            if (!text) {
                return std::nullopt;
            }
            static const std::regex functional(R"(\s*rgba?\(\s*([0-9.]+)\s*,\s*([0-9.]+)\s*,\s*([0-9.]+)\s*(?:,\s*([0-9.]+)\s*)?\)\s*)");
            static const std::regex hex(R"(\s*#([0-9A-Fa-f]{2})([0-9A-Fa-f]{2})([0-9A-Fa-f]{2})([0-9A-Fa-f]{2})?\s*)");
            std::smatch m;
            try {
                if (std::regex_match(*text, m, functional)) {
                    const Color4f colour(std::stof(m[1].str()), std::stof(m[2].str()), std::stof(m[3].str()), m[4].matched ? std::stof(m[4].str()) : 1.0f);
                    if (colour[0] <= 255.0f && colour[1] <= 255.0f && colour[2] <= 255.0f && colour[3] <= 1.0f) {
                        return colour;
                    }
                } else if (std::regex_match(*text, m, hex)) {
                    const auto byte = [&](int i) { return static_cast<float>(std::stoi(m[static_cast<std::size_t>(i)].str(), nullptr, 16)); };
                    return Color4f(byte(1), byte(2), byte(3), m[4].matched ? byte(4) / 255.0f : 1.0f);
                }
            } catch (const std::exception&) {}
            ctx.report(ErrorCode::InvalidValue, path, "\"" + *text + "\" is not a colour (\"#RRGGBB\", \"#RRGGBBAA\" or \"rgba(R, G, B, A)\")");
            return std::nullopt;
        }

        /// Whether a style in the file may give a fill: a board's may, a
        /// schematic's not, since a schematic item says itself whether it is
        /// filled.
        enum class StyleFill { Allowed, Refused };

        /// A style: a colour, or an object of the members to change, applied
        /// on top of `base`.
        std::optional<ItemStyle> styleAt(ParseContext& ctx, const Json& value, const std::string& path, ItemStyle base,
                                         StyleFill fills = StyleFill::Allowed) {
            if (value.is_string()) {
                const auto colour = colourAt(ctx, value, path);
                if (!colour) {
                    return std::nullopt;
                }
                base.color = *colour;
                return base;
            }
            auto members = objectAt(ctx, value, path);
            if (!members) {
                return std::nullopt;
            }
            if (const Json* v = members->get("color")) {
                if (const auto colour = colourAt(ctx, *v, members->pathOf("color"))) {
                    base.color = *colour;
                }
            }
            if (const Json* v = members->get("stroke_width")) {
                if (const auto width = detail::RealParser{.min = 0.0}(ctx, *v, members->pathOf("stroke_width"))) {
                    base.strokeWidth = *width;
                }
            }
            if (fills == StyleFill::Allowed) {
                if (const Json* v = members->get("fill")) {
                    if (const auto fill = nameAt(ctx, *v, members->pathOf("fill"), boardFills)) {
                        base.fill = *fill;
                    }
                }
            }
            members->finish();
            return base;
        }

        std::optional<Point2d> pointAt(ParseContext& ctx, const Json& value, const std::string& path) {
            if (!value.is_array() || value.size() != 2) {
                ctx.typeMismatch(path, "a point [x, y]", value);
                return std::nullopt;
            }
            const auto x = numberAt(ctx, value[0], indexPath(path, 0));
            const auto y = numberAt(ctx, value[1], indexPath(path, 1));
            if (!x || !y) {
                return std::nullopt;
            }
            return Point2d(*x, *y);
        }

        /// A path: a point, then points and `{"arc": [mid, end]}`s.
        std::optional<geo::BRep2d::Loop> pathAt(ParseContext& ctx, const Json& value, const std::string& path) {
            if (!value.is_array() || value.empty()) {
                ctx.typeMismatch(path, "a path (a list of points and arcs)", value);
                return std::nullopt;
            }
            auto at = pointAt(ctx, value[0], indexPath(path, 0));
            if (!at) {
                return std::nullopt;
            }
            geo::BRep2d::Loop loop;
            for (std::size_t i = 1; i < value.size(); ++i) {
                const std::string elementPath = indexPath(path, i);
                if (value[i].is_object()) {
                    Members members(ctx, value[i], elementPath);
                    const Json* arc = members.get("arc");
                    members.finish();
                    if (!arc || !arc->is_array() || arc->size() != 2) {
                        ctx.report(ErrorCode::InvalidValue, elementPath, "an arc is {\"arc\": [[mid x, mid y], [end x, end y]]}");
                        return std::nullopt;
                    }
                    const std::string arcPath = childPath(elementPath, "arc");
                    const auto mid = pointAt(ctx, (*arc)[0], indexPath(arcPath, 0));
                    const auto end = pointAt(ctx, (*arc)[1], indexPath(arcPath, 1));
                    if (!mid || !end) {
                        return std::nullopt;
                    }
                    const auto edge = detail::arcThrough(*at, *mid, *end);
                    if (!edge) {
                        ctx.report(ErrorCode::InvalidValue, elementPath, "an arc's three points are on a line");
                        return std::nullopt;
                    }
                    loop.edges.emplace_back(*edge);
                    at = end;
                } else {
                    const auto next = pointAt(ctx, value[i], elementPath);
                    if (!next) {
                        return std::nullopt;
                    }
                    loop.edges.emplace_back(geo::Line2d{*at, *next});
                    at = next;
                }
            }
            return loop;
        }

        /// A shape's `paths`, from the shape's members.
        std::optional<geo::BRep2d> pathsAt(ParseContext& ctx, Members& members) {
            const Json* paths = members.get("paths");
            if (!paths) {
                ctx.report(ErrorCode::MissingRequiredField, members.path(), "required member \"paths\" is missing");
                return std::nullopt;
            }
            const std::string path = members.pathOf("paths");
            if (!paths->is_array()) {
                ctx.typeMismatch(path, "a list of paths", *paths);
                return std::nullopt;
            }
            geo::BRep2d shape;
            for (std::size_t i = 0; i < paths->size(); ++i) {
                auto loop = pathAt(ctx, (*paths)[i], indexPath(path, i));
                if (!loop) {
                    return std::nullopt;
                }
                shape.loops.push_back(std::move(*loop));
            }
            return shape;
        }

        /// A list of shapes, read by `shapeAt`.
        template <class ShapeAt>
        auto shapesAt(ParseContext& ctx, const Json& value, const std::string& path, ShapeAt shapeAt)
            -> std::optional<std::vector<typename std::invoke_result_t<ShapeAt, ParseContext&, const Json&, const std::string&>::value_type>> {
            using Shape = typename std::invoke_result_t<ShapeAt, ParseContext&, const Json&, const std::string&>::value_type;
            if (!value.is_array()) {
                ctx.typeMismatch(path, "a list of shapes", value);
                return std::nullopt;
            }
            std::vector<Shape> out;
            for (std::size_t i = 0; i < value.size(); ++i) {
                auto shape = shapeAt(ctx, value[i], indexPath(path, i));
                if (!shape) {
                    return std::nullopt;
                }
                out.push_back(std::move(*shape));
            }
            return out;
        }

        std::optional<schematic::ShapeItem> schematicShapeAt(ParseContext& ctx, const Json& value, const std::string& path) {
            auto members = objectAt(ctx, value, path);
            if (!members) {
                return std::nullopt;
            }
            schematic::ShapeItem item;
            auto shape = pathsAt(ctx, *members);
            if (!shape) {
                return std::nullopt;
            }
            item.shape = std::move(*shape);
            if (const Json* v = members->get("stroke_width")) {
                const auto width = detail::RealParser{.min = 0.0}(ctx, *v, members->pathOf("stroke_width"));
                if (!width) {
                    return std::nullopt;
                }
                item.stroke.emplace();
                item.stroke->width = *width;
            }
            if (const Json* v = members->get("fill")) {
                const auto fill = nameAt(ctx, *v, members->pathOf("fill"), schematicFills);
                if (!fill) {
                    return std::nullopt;
                }
                item.fill.emplace();
                item.fill->type = *fill;
            }
            members->finish();
            return item;
        }

        std::optional<geo::BRep2d> markerShapeAt(ParseContext& ctx, const Json& value, const std::string& path) {
            auto members = objectAt(ctx, value, path);
            if (!members) {
                return std::nullopt;
            }
            auto shape = pathsAt(ctx, *members);
            members->finish();
            return shape;
        }

        std::optional<LayerSpecifier> layerAt(ParseContext& ctx, const Json& value, const std::string& path) {
            if (value.is_string()) {
                return LayerSpecifier(value.get<std::string>());
            }
            if (value.is_number_integer() && value.get<std::int64_t>() >= 0) {
                return LayerSpecifier(static_cast<std::size_t>(value.get<std::int64_t>()));
            }
            ctx.typeMismatch(path, "a layer name or a layer ID", value);
            return std::nullopt;
        }

        std::optional<LayerStyle> layerGroupAt(ParseContext& ctx, const Json& value, const std::string& path) {
            auto members = objectAt(ctx, value, path);
            if (!members) {
                return std::nullopt;
            }
            LayerStyle group;
            const Json* layers = members->get("layers");
            if (!layers || !layers->is_array() || layers->empty()) {
                ctx.report(ErrorCode::MissingRequiredField, path, "a layer group needs a non-empty list of \"layers\"");
                return std::nullopt;
            }
            for (std::size_t i = 0; i < layers->size(); ++i) {
                auto layer = layerAt(ctx, (*layers)[i], indexPath(members->pathOf("layers"), i));
                if (!layer) {
                    return std::nullopt;
                }
                group.layers.push_back(std::move(*layer));
            }
            if (const Json* v = members->get("primary")) {
                const auto primary = layerAt(ctx, *v, members->pathOf("primary"));
                if (!primary) {
                    return std::nullopt;
                }
                const auto found = std::find(group.layers.begin(), group.layers.end(), *primary);
                if (found == group.layers.end()) {
                    ctx.report(ErrorCode::InvalidValue, members->pathOf("primary"), "the primary layer is not one of the group's layers");
                    return std::nullopt;
                }
                group.primaryLayer = static_cast<std::size_t>(found - group.layers.begin());
            }
            members->finish();
            return group;
        }

        std::optional<geo::Matrix3x3d> transformAt(ParseContext& ctx, const Json& value, const std::string& path) {
            if (!value.is_array() || value.size() != 3) {
                ctx.typeMismatch(path, "three rows of three numbers", value);
                return std::nullopt;
            }
            geo::Matrix3x3d matrix;
            for (std::size_t y = 0; y < 3; ++y) {
                const std::string rowPath = indexPath(path, y);
                if (!value[y].is_array() || value[y].size() != 3) {
                    ctx.typeMismatch(rowPath, "a row of three numbers", value[y]);
                    return std::nullopt;
                }
                for (std::size_t x = 0; x < 3; ++x) {
                    const auto element = numberAt(ctx, value[y][x], indexPath(rowPath, x));
                    if (!element) {
                        return std::nullopt;
                    }
                    matrix[x, y] = *element;
                }
            }
            return matrix;
        }

        /// `drawing.transform` and `drawing.variant` from `members`, as both
        /// documents' drawing settings give them.
        template <class Settings>
        void readPlacement(ParseContext& ctx, Members& members, Settings& drawing) {
            if (const Json* v = members.get("transform")) {
                if (const auto matrix = transformAt(ctx, *v, members.pathOf("transform"))) {
                    drawing.transform = *matrix;
                }
            }
            if (const Json* v = members.get("variant")) {
                if (v->is_null()) {
                    drawing.variant.reset();
                } else if (auto name = stringAt(ctx, *v, members.pathOf("variant"))) {
                    drawing.variant = std::move(*name);
                }
            }
        }

        void readDrawing(ParseContext& ctx, const Json& value, const std::string& path, DrawingSettings& drawing) {
            auto members = objectAt(ctx, value, path);
            if (!members) {
                return;
            }
            const auto flag = [&](std::string_view key, bool& out) {
                if (const Json* v = members->get(key)) {
                    if (const auto b = boolAt(ctx, *v, members->pathOf(key))) {
                        out = *b;
                    }
                }
            };
            flag("refill_zones", drawing.refillZones);
            if (const Json* v = members->get("layer_groups")) {
                if (auto groups = shapesAt(ctx, *v, members->pathOf("layer_groups"), layerGroupAt)) {
                    drawing.layers = std::move(*groups);
                }
            }
            readPlacement(ctx, *members, drawing);
            flag("trim_silkscreen_to_solder_mask", drawing.trimSilkscreenToSolderMask);
            flag("net_colours", drawing.netColours);
            flag("rats_nest", drawing.ratsNest);
            flag("worksheet", drawing.worksheet);
            members->finish();
        }

        void readSchematicDrawing(ParseContext& ctx, const Json& value, const std::string& path, SchematicDrawingSettings& drawing) {
            auto members = objectAt(ctx, value, path);
            if (!members) {
                return;
            }
            if (const Json* v = members->get("item_colours")) {
                if (const auto b = boolAt(ctx, *v, members->pathOf("item_colours"))) {
                    drawing.itemColours = *b;
                }
            }
            if (const Json* v = members->get("font")) {
                if (auto name = stringAt(ctx, *v, members->pathOf("font"))) {
                    drawing.font = std::move(*name);
                }
            }
            if (const Json* v = members->get("hop_overs")) {
                if (const auto b = boolAt(ctx, *v, members->pathOf("hop_overs"))) {
                    drawing.hopOvers = *b;
                }
            }
            if (const Json* v = members->get("worksheet")) {
                if (const auto b = boolAt(ctx, *v, members->pathOf("worksheet"))) {
                    drawing.worksheet = *b;
                }
            }
            if (const Json* v = members->get("kicad_quirks")) {
                const std::string quirksPath = members->pathOf("kicad_quirks");
                if (!v->is_array()) {
                    ctx.typeMismatch(quirksPath, "a list of quirk names", *v);
                } else {
                    std::set<schematic::KiCadQuirk> quirks;
                    for (std::size_t i = 0; i < v->size(); ++i) {
                        const auto name = stringAt(ctx, (*v)[i], indexPath(quirksPath, i));
                        if (!name) {
                            continue;
                        }
                        if (const auto quirk = schematic::kicadQuirk(*name)) {
                            quirks.insert(*quirk);
                        } else {
                            ctx.report(ErrorCode::InvalidValue, indexPath(quirksPath, i), std::format("{} is not one of KiCad's schematic quirks", *name));
                        }
                    }
                    drawing.kicadQuirks = std::move(quirks);
                }
            }
            readPlacement(ctx, *members, drawing);
            members->finish();
        }

        /// The styles named in `value` by `table`, each on top of its current one.
        template <class Styles, std::size_t N>
        void readStyles(ParseContext& ctx, const Json& value, const std::string& path, const StyleMember<Styles> (&table)[N], Styles& styles,
                        StyleFill fills) {
            auto members = objectAt(ctx, value, path);
            if (!members) {
                return;
            }
            for (const auto& [name, member] : table) {
                if (const Json* style = members->get(name)) {
                    if (auto read = styleAt(ctx, *style, members->pathOf(name), styles.*member, fills)) {
                        styles.*member = *read;
                    }
                }
            }
            members->finish();
        }

        void readPcbPrototypes(ParseContext& ctx, const Json& value, const std::string& path, BoardStyles& pcb) {
            auto members = objectAt(ctx, value, path);
            if (!members) {
                return;
            }
            if (const Json* v = members->get("dnp_marker")) {
                if (auto shapes = shapesAt(ctx, *v, members->pathOf("dnp_marker"), markerShapeAt)) {
                    pcb.dnpMarker = std::move(*shapes);
                }
            }
            members->finish();
        }

        void readSchematicPrototypes(ParseContext& ctx, const Json& value, const std::string& path, SchematicStyles& schematic) {
            auto members = objectAt(ctx, value, path);
            if (!members) {
                return;
            }
            if (const Json* v = members->get("no_connect")) {
                if (auto shapes = shapesAt(ctx, *v, members->pathOf("no_connect"), schematicShapeAt)) {
                    schematic.noConnect = std::move(*shapes);
                }
            }
            if (const Json* v = members->get("sheet_pins")) {
                if (auto pins = objectAt(ctx, *v, members->pathOf("sheet_pins"))) {
                    for (const auto& named : labelShapes) {
                        if (const Json* shapes = pins->get(named.name)) {
                            if (shapes->is_null()) {
                                schematic.sheetPins.erase(named.value);
                            } else if (auto read = shapesAt(ctx, *shapes, pins->pathOf(named.name), schematicShapeAt)) {
                                schematic.sheetPins[named.value] = std::move(*read);
                            }
                        }
                    }
                    pins->finish();
                }
            }
            members->finish();
        }

        void readPcb(ParseContext& ctx, const Json& value, const std::string& path, BoardStyles& pcb) {
            auto members = objectAt(ctx, value, path);
            if (!members) {
                return;
            }
            if (const Json* v = members->get("layers")) {
                if (auto layers = objectAt(ctx, *v, members->pathOf("layers"))) {
                    for (const auto& [name, style] : v->items()) {
                        const Json* entry = layers->get(name);
                        if (entry->is_null()) {
                            pcb.layers.erase(name);
                        } else if (auto read = styleAt(ctx, *entry, layers->pathOf(name), pcb.layerStyle(name))) {
                            pcb.layers[name] = *read;
                        }
                    }
                }
            }
            if (const Json* v = members->get("other_layer")) {
                if (auto read = styleAt(ctx, *v, members->pathOf("other_layer"), pcb.otherLayer)) {
                    pcb.otherLayer = *read;
                }
            }
            if (const Json* v = members->get("styles")) {
                readStyles(ctx, *v, members->pathOf("styles"), boardStyleMembers, pcb, StyleFill::Allowed);
            }
            if (const Json* v = members->get("silkscreen")) {
                if (auto overrides = objectAt(ctx, *v, members->pathOf("silkscreen"))) {
                    for (const auto& [name, member, layer] : overrideMembers) {
                        if (const Json* style = overrides->get(name)) {
                            if (style->is_null()) {
                                (pcb.*member).reset();
                            } else if (auto read = styleAt(ctx, *style, overrides->pathOf(name), pcb.layerStyle(std::string(layer)))) {
                                pcb.*member = *read;
                            }
                        }
                    }
                    overrides->finish();
                }
            }
            if (const Json* v = members->get("drawing")) {
                readDrawing(ctx, *v, members->pathOf("drawing"), pcb.drawing);
            }
            if (const Json* v = members->get("prototypes")) {
                readPcbPrototypes(ctx, *v, members->pathOf("prototypes"), pcb);
            }
            members->finish();
        }

        // --- 3D materials ----------------------------------------------------------

        /// The parts of a board's 3D model, by their names in the file, and
        /// whether the stackup gives their thickness.
        struct MaterialMember {
            std::string_view name;
            Material3d BoardMaterials::* member;
            bool stackupThickness;
        };

        constexpr MaterialMember materialMembers[] = {
            {"substrate", &BoardMaterials::substrate, true},
            {"copper", &BoardMaterials::copper, true},
            {"prepreg", &BoardMaterials::prepreg, true},
            {"via_fill", &BoardMaterials::viaFill, true},
            {"mask_front", &BoardMaterials::maskFront, false},
            {"mask_back", &BoardMaterials::maskBack, false},
            {"copper_surface", &BoardMaterials::copperSurface, false},
            {"solder", &BoardMaterials::solder, false},
            {"silkscreen", &BoardMaterials::silkscreen, false},
        };

        /// An image file's name, taken from `base` when relative.
        std::optional<TextureMap> textureAt(ParseContext& ctx, const Json& value, const std::string& path, const fs::path& base) {
            const auto name = stringAt(ctx, value, path);
            if (!name) {
                return std::nullopt;
            }
            if (name->empty()) {
                ctx.report(ErrorCode::InvalidValue, path, "an image file's name is empty");
                return std::nullopt;
            }
            const fs::path file(*name);
            return TextureMap{file.is_absolute() || base.empty() ? file : base / file};
        }

        /// Whether `text` is written as a colour rather than a file's name.
        bool looksLikeColour(std::string_view text) {
            while (!text.empty() && text.front() == ' ') {
                text.remove_prefix(1);
            }
            return text.starts_with('#') || text.starts_with("rgb(") || text.starts_with("rgba(");
        }

        /// A colour, or an image file's name.
        std::optional<ColourSource> colourSourceAt(ParseContext& ctx, const Json& value, const std::string& path, const fs::path& base) {
            if (value.is_string() && !looksLikeColour(value.get<std::string>())) {
                if (auto texture = textureAt(ctx, value, path, base)) {
                    return ColourSource(std::move(*texture));
                }
                return std::nullopt;
            }
            if (const auto colour = colourAt(ctx, value, path)) {
                return ColourSource(*colour);
            }
            return std::nullopt;
        }

        /// A number, or an image file's name.
        std::optional<ValueSource> valueSourceAt(ParseContext& ctx, const Json& value, const std::string& path, const fs::path& base) {
            if (value.is_string()) {
                if (auto texture = textureAt(ctx, value, path, base)) {
                    return ValueSource(std::move(*texture));
                }
                return std::nullopt;
            }
            if (const auto number = numberAt(ctx, value, path)) {
                return ValueSource(*number);
            }
            return std::nullopt;
        }

        void readMaterial(ParseContext& ctx, const Json& value, const std::string& path, const fs::path& base, bool stackupThickness,
                          Material3d& material) {
            auto members = objectAt(ctx, value, path);
            if (!members) {
                return;
            }
            static constexpr std::string_view pbrKeys[] = {"albedo", "height", "roughness", "metallic", "metalic"};
            static constexpr std::string_view phongKeys[] = {"ambient", "diffuse", "specular", "specularPower"};
            const auto has = [&](std::string_view key) { return value.contains(std::string(key)); };
            const bool pbr = std::ranges::any_of(pbrKeys, has);
            const bool phong = std::ranges::any_of(phongKeys, has);
            if (pbr && phong) {
                ctx.report(ErrorCode::InvalidValue, path,
                           "a material is either PBR (albedo, height, roughness, metallic) or Blinn-Phong (ambient, diffuse, specular, specularPower)");
            } else if (pbr && !std::holds_alternative<PbrAppearance>(material.appearance)) {
                material.appearance = PbrAppearance{};
            } else if (phong && !std::holds_alternative<PhongAppearance>(material.appearance)) {
                material.appearance = PhongAppearance{};
            }
            const auto colourMember = [&](std::string_view key, ColourSource& out) {
                if (const Json* v = members->get(key)) {
                    if (auto read = colourSourceAt(ctx, *v, members->pathOf(key), base)) {
                        out = std::move(*read);
                    }
                }
            };
            const auto valueMember = [&](std::string_view key, ValueSource& out) {
                if (const Json* v = members->get(key)) {
                    if (auto read = valueSourceAt(ctx, *v, members->pathOf(key), base)) {
                        out = std::move(*read);
                    }
                }
            };
            const auto normalMember = [&](std::optional<TextureMap>& out) {
                if (const Json* v = members->get("normal")) {
                    if (v->is_null()) {
                        out.reset();
                    } else if (auto read = textureAt(ctx, *v, members->pathOf("normal"), base)) {
                        out = std::move(*read);
                    }
                }
            };
            bool colourGiven = false;
            if (auto* appearance = std::get_if<PbrAppearance>(&material.appearance); appearance && !phong) {
                colourGiven = has("albedo");
                colourMember("albedo", appearance->albedo);
                normalMember(appearance->normal);
                valueMember("height", appearance->height);
                valueMember("roughness", appearance->roughness);
                valueMember("metallic", appearance->metallic);
                valueMember("metalic", appearance->metallic);
            } else if (auto* blinnPhong = std::get_if<PhongAppearance>(&material.appearance); blinnPhong && !pbr) {
                colourGiven = has("diffuse");
                colourMember("ambient", blinnPhong->ambient);
                colourMember("diffuse", blinnPhong->diffuse);
                colourMember("specular", blinnPhong->specular);
                normalMember(blinnPhong->normal);
                if (const Json* v = members->get("specularPower")) {
                    if (const auto power = detail::RealParser{.min = 0.0}(ctx, *v, members->pathOf("specularPower"))) {
                        blinnPhong->specularPower = *power;
                    }
                }
            }
            if (colourGiven) {
                material.stackupColour = false;
            }
            if (const Json* v = members->get("stackup_colour")) {
                if (const auto flag = boolAt(ctx, *v, members->pathOf("stackup_colour"))) {
                    material.stackupColour = *flag;
                }
            }
            if (const Json* v = members->get("material")) {
                if (v->is_null()) {
                    material.material.reset();
                } else if (auto name = stringAt(ctx, *v, members->pathOf("material"))) {
                    material.material = std::move(*name);
                }
            }
            if (const Json* v = members->get("density")) {
                if (v->is_null()) {
                    material.density.reset();
                } else if (const auto density = detail::RealParser{.min = 0.0}(ctx, *v, members->pathOf("density"))) {
                    material.density = *density;
                }
            }
            if (const Json* v = members->get("thickness")) {
                if (stackupThickness) {
                    ctx.report(ErrorCode::InvalidValue, members->pathOf("thickness"), "the board's stackup gives this part's thickness");
                } else if (const auto thickness = detail::RealParser{.min = 0.0}(ctx, *v, members->pathOf("thickness"))) {
                    material.thickness = *thickness;
                }
            }
            if (const Json* v = members->get("surface")) {
                if (v->is_null()) {
                    material.surface.reset();
                } else if (auto fields = objectAt(ctx, *v, members->pathOf("surface"))) {
                    SurfaceTexture surface = material.surface.value_or(SurfaceTexture{});
                    if (const Json* p = fields->get("pattern")) {
                        if (const auto name = stringAt(ctx, *p, fields->pathOf("pattern"))) {
                            if (*name == "noise") {
                                surface.pattern = SurfaceTexture::Pattern::Noise;
                            } else if (*name == "weave") {
                                surface.pattern = SurfaceTexture::Pattern::Weave;
                            } else {
                                ctx.report(ErrorCode::InvalidValue, fields->pathOf("pattern"), "a surface's pattern is \"noise\" or \"weave\"");
                            }
                        }
                    }
                    if (const Json* f = fields->get("feature_size")) {
                        if (const auto size = detail::RealParser{.min = 0.0}(ctx, *f, fields->pathOf("feature_size"))) {
                            if (*size > 0.0) {
                                surface.featureSize = *size;
                            } else {
                                ctx.report(ErrorCode::InvalidValue, fields->pathOf("feature_size"), "a surface's features must be more than 0 across");
                            }
                        }
                    }
                    if (const Json* h = fields->get("bump_height")) {
                        if (const auto height = detail::RealParser{.min = 0.0}(ctx, *h, fields->pathOf("bump_height"))) {
                            surface.bumpHeight = *height;
                        }
                    }
                    if (const Json* r = fields->get("roughness_variation")) {
                        if (const auto variation = detail::RealParser{.min = 0.0, .max = 1.0}(ctx, *r, fields->pathOf("roughness_variation"))) {
                            surface.roughnessVariation = *variation;
                        }
                    }
                    fields->finish();
                    material.surface = surface;
                }
            }
            if (const Json* v = members->get("texture_size")) {
                if (v->is_null()) {
                    material.textureSize.reset();
                } else if (const auto size = detail::RealParser{.min = 0.0}(ctx, *v, members->pathOf("texture_size"))) {
                    if (*size > 0.0) {
                        material.textureSize = *size;
                    } else {
                        ctx.report(ErrorCode::InvalidValue, members->pathOf("texture_size"), "an image's size must be more than 0");
                    }
                }
            }
            members->finish();
        }

        /// The settings of SolderReflow, by their names in the file, with
        /// their ranges (`least` excluded where `open`).
        struct ReflowMember {
            std::string_view name;
            double SolderReflow::* member;
            double least;
            bool open;
            double most;
        };

        constexpr ReflowMember reflowMembers[] = {
            {"metal_fraction", &SolderReflow::metalFraction, 0.0, true, 1.0},
            {"transfer", &SolderReflow::transfer, 0.0, false, 1.0},
            {"surface_tension", &SolderReflow::surfaceTension, 0.0, true, 100.0},
            {"liquid_density", &SolderReflow::liquidDensity, 0.0, false, 100.0},
            {"contact_angle", &SolderReflow::contactAngle, 0.0, false, 89.0},
        };

        void readReflow(ParseContext& ctx, const Json& value, const std::string& path, SolderReflow& reflow) {
            auto members = objectAt(ctx, value, path);
            if (!members) {
                return;
            }
            for (const auto& [name, member, least, open, most] : reflowMembers) {
                if (const Json* v = members->get(name)) {
                    const std::string at = members->pathOf(name);
                    if (const auto read = detail::RealParser{.min = least, .max = most}(ctx, *v, at)) {
                        if (open && !(*read > least)) {
                            ctx.report(ErrorCode::OutOfRange, at, std::format("number {} is out of range (must be more than {})", *read, least));
                        } else {
                            reflow.*member = *read;
                        }
                    }
                }
            }
            members->finish();
        }

        void readMaterials(ParseContext& ctx, const Json& value, const std::string& path, const fs::path& base, BoardMaterials& materials) {
            auto members = objectAt(ctx, value, path);
            if (!members) {
                return;
            }
            for (const auto& [name, member, stackupThickness] : materialMembers) {
                if (const Json* v = members->get(name)) {
                    readMaterial(ctx, *v, members->pathOf(name), base, stackupThickness, materials.*member);
                }
            }
            if (const Json* v = members->get("paste_margin")) {
                if (const auto read = detail::RealParser{.min = -1.0, .max = 1.0}(ctx, *v, members->pathOf("paste_margin"))) {
                    materials.pasteMargin = *read;
                }
            }
            if (const Json* v = members->get("reflow")) {
                readReflow(ctx, *v, members->pathOf("reflow"), materials.reflow);
            }
            members->finish();
        }

        void readSchematic(ParseContext& ctx, const Json& value, const std::string& path, SchematicStyles& schematic) {
            auto members = objectAt(ctx, value, path);
            if (!members) {
                return;
            }
            if (const Json* v = members->get("styles")) {
                readStyles(ctx, *v, members->pathOf("styles"), schematicStyleMembers, schematic, StyleFill::Refused);
            }
            if (const Json* v = members->get("drawing")) {
                readSchematicDrawing(ctx, *v, members->pathOf("drawing"), schematic.drawing);
            }
            if (const Json* v = members->get("prototypes")) {
                readSchematicPrototypes(ctx, *v, members->pathOf("prototypes"), schematic);
            }
            members->finish();
        }

        void readWorksheet(ParseContext& ctx, const Json& value, const std::string& path, const fs::path& base, const ReadOptions& options,
                           Stylesheet& sheet) {
            auto members = objectAt(ctx, value, path);
            if (!members) {
                return;
            }
            const Json* file = members->get("file");
            const Json* text = members->get("kicad_wks");
            members->finish();
            if ((file == nullptr) == (text == nullptr)) {
                ctx.report(ErrorCode::InvalidValue, path, "a worksheet is either {\"file\": PATH} or {\"kicad_wks\": TEXT}");
                return;
            }
            Result<ReadResult<Worksheet>> worksheet = std::unexpected(Error{});
            if (file) {
                const auto name = stringAt(ctx, *file, members->pathOf("file"));
                if (!name) {
                    return;
                }
                const fs::path filePath(*name);
                worksheet = Worksheet::read(filePath.is_absolute() ? filePath : base / filePath, options);
            } else {
                const auto contents = stringAt(ctx, *text, members->pathOf("kicad_wks"));
                if (!contents) {
                    return;
                }
                worksheet = Worksheet::parse(*contents, options);
            }
            if (!worksheet) {
                ctx.report(worksheet.error().code, path, worksheet.error().message);
                return;
            }
            for (const auto& diagnostic : worksheet->diagnostics) {
                ctx.report(diagnostic.code, path, diagnostic.message);
            }
            sheet.worksheet = worksheet->value.content();
        }

        Result<ReadResult<Stylesheet>> parseStylesheet(std::string_view text, const ReadOptions& options, const fs::path& base) {
            ParseContext ctx(options.validation);
            auto document = detail::parseJsonText(text, ctx);
            if (!document) {
                return std::unexpected(document.error());
            }
            Stylesheet sheet;
            if (auto members = objectAt(ctx, *document, "")) {
                if (const Json* v = members->get("version")) {
                    const auto version = detail::IntegerParser{.min = 1}(ctx, *v, members->pathOf("version"));
                    if (version && *version > formatVersion) {
                        ctx.refuse(ErrorCode::UnsupportedVersion, members->pathOf("version"),
                                   std::format("version {} is newer than this library reads ({})", *version, formatVersion));
                    } else if (version && *version < formatVersion) {
                        ctx.refuse(ErrorCode::UnsupportedVersion, members->pathOf("version"),
                                   std::format("version {} is no longer read; version {} moves a board's members into \"pcb\"", *version,
                                               formatVersion));
                    }
                }
                if (const Json* v = members->get("worksheet")) {
                    readWorksheet(ctx, *v, members->pathOf("worksheet"), base, options, sheet);
                }
                if (const Json* v = members->get("pcb")) {
                    readPcb(ctx, *v, members->pathOf("pcb"), sheet.pcb);
                }
                if (const Json* v = members->get("schematic")) {
                    readSchematic(ctx, *v, members->pathOf("schematic"), sheet.schematic);
                }
                if (const Json* v = members->get("3d")) {
                    readMaterials(ctx, *v, members->pathOf("3d"), base, sheet.materials);
                }
                members->finish();
            }
            if (ctx.failed()) {
                return std::unexpected(*ctx.fatal());
            }
            return ReadResult<Stylesheet>{std::move(sheet), ctx.takeDiagnostics()};
        }

        // --- writing -------------------------------------------------------------

        /// A number as JSON, without the noise of binary fractions where a
        /// shorter decimal reads back the same.
        OrderedJson number(double value) {
            if (value == std::trunc(value) && std::abs(value) < 1e15) {
                return static_cast<std::int64_t>(value);
            }
            return value;
        }

        std::string colourText(const Color4f& colour) {
            const auto whole = [](float v) { return v == std::trunc(v); };
            if (colour[3] == 1.0f && whole(colour[0]) && whole(colour[1]) && whole(colour[2])) {
                return std::format("#{:02x}{:02x}{:02x}", static_cast<int>(colour[0]), static_cast<int>(colour[1]), static_cast<int>(colour[2]));
            }
            return std::format("rgba({}, {}, {}, {})", colour[0], colour[1], colour[2], colour[3]);
        }

        /// `style` as it differs from `base`: a colour alone when only that
        /// does, else an object of the members that do.
        OrderedJson styleJson(const ItemStyle& style, const ItemStyle& base) {
            if (style.strokeWidth == base.strokeWidth && style.fill == base.fill) {
                return colourText(style.color);
            }
            OrderedJson out = OrderedJson::object();
            if (style.color != base.color) {
                out["color"] = colourText(style.color);
            }
            if (style.strokeWidth != base.strokeWidth) {
                out["stroke_width"] = number(style.strokeWidth);
            }
            if (style.fill != base.fill) {
                out["fill"] = nameOf(boardFills, style.fill);
            }
            return out;
        }

        OrderedJson pointJson(const Point2d& p) {
            return OrderedJson::array({number(p.x()), number(p.y())});
        }

        /// `shape`'s loops as paths; an error for an edge that is no line or
        /// circular arc.
        Result<OrderedJson> pathsJson(const geo::BRep2d& shape, std::string_view what) {
            OrderedJson paths = OrderedJson::array();
            for (const auto& loop : shape.loops) {
                OrderedJson path = OrderedJson::array();
                if (!loop.edges.empty()) {
                    path.push_back(pointJson(geo::BRep2d::startPoint(loop.edges.front())));
                }
                for (const auto& edge : loop.edges) {
                    if (const auto* line = std::get_if<geo::Line2d>(&edge)) {
                        path.push_back(pointJson(line->end));
                    } else if (const auto* arc = std::get_if<geo::Arc2d>(&edge)) {
                        path.push_back(OrderedJson{{"arc", OrderedJson::array({pointJson(arc->midPoint()), pointJson(arc->endPoint())})}});
                    } else {
                        return std::unexpected(Error{ErrorCode::InvalidArgument, std::string(what) + ": only lines and circular arcs can be written"});
                    }
                }
                paths.push_back(std::move(path));
            }
            return paths;
        }

        Result<OrderedJson> schematicShapesJson(const std::vector<schematic::ShapeItem>& items, std::string_view what) {
            OrderedJson out = OrderedJson::array();
            for (const auto& item : items) {
                const auto* shape = std::get_if<geo::BRep2d>(&item.shape);
                // What the file can say about a shape, to check nothing else is set.
                schematic::ShapeItem expressible;
                if (shape) {
                    expressible.shape = *shape;
                }
                if (item.stroke) {
                    expressible.stroke.emplace();
                    expressible.stroke->width = item.stroke->width;
                }
                if (item.fill) {
                    expressible.fill.emplace();
                    expressible.fill->type = item.fill->type;
                }
                if (!shape || !(expressible == item) || (item.stroke && !item.stroke->width) || (item.fill && !item.fill->type)) {
                    return std::unexpected(Error{ErrorCode::InvalidArgument,
                                                 std::string(what) + ": only paths with a stroke width and a fill type can be written"});
                }
                auto paths = pathsJson(*shape, what);
                if (!paths) {
                    return std::unexpected(paths.error());
                }
                OrderedJson entry{{"paths", std::move(*paths)}};
                if (item.stroke) {
                    entry["stroke_width"] = number(*item.stroke->width);
                }
                if (item.fill) {
                    entry["fill"] = nameOf(schematicFills, *item.fill->type);
                }
                out.push_back(std::move(entry));
            }
            return out;
        }

        OrderedJson layerJson(const LayerSpecifier& layer) {
            return std::visit([](const auto& l) { return OrderedJson(l); }, layer);
        }

        /// The styles in `table` that differ from `defaults`'.
        template <class Styles, std::size_t N>
        OrderedJson stylesJson(const StyleMember<Styles> (&table)[N], const Styles& styles, const Styles& defaults) {
            OrderedJson out = OrderedJson::object();
            for (const auto& [name, member] : table) {
                if (!(styles.*member == defaults.*member)) {
                    out[std::string(name)] = styleJson(styles.*member, defaults.*member);
                }
            }
            return out;
        }

        /// `drawing.transform` and `drawing.variant` as they differ from `defaults`'.
        template <class Settings>
        void placementJson(const Settings& drawing, const Settings& defaults, OrderedJson& out) {
            if (drawing.transform != defaults.transform) {
                OrderedJson rows = OrderedJson::array();
                for (std::size_t y = 0; y < 3; ++y) {
                    OrderedJson row = OrderedJson::array();
                    for (std::size_t x = 0; x < 3; ++x) {
                        row.push_back(number(drawing.transform[x, y]));
                    }
                    rows.push_back(std::move(row));
                }
                out["transform"] = std::move(rows);
            }
            if (drawing.variant != defaults.variant) {
                out["variant"] = drawing.variant ? OrderedJson(*drawing.variant) : OrderedJson(nullptr);
            }
        }

        Result<OrderedJson> pcbJson(const BoardStyles& pcb, const BoardStyles& defaults) {
            OrderedJson out = OrderedJson::object();

            OrderedJson layers = OrderedJson::object();
            for (const auto& [name, style] : pcb.layers) {
                const auto found = defaults.layers.find(name);
                if (found == defaults.layers.end()) {
                    layers[name] = styleJson(style, defaults.otherLayer);
                } else if (!(found->second == style)) {
                    layers[name] = styleJson(style, found->second);
                }
            }
            for (const auto& [name, style] : defaults.layers) {
                if (!pcb.layers.contains(name)) {
                    layers[name] = nullptr;
                }
            }
            if (!layers.empty()) {
                out["layers"] = std::move(layers);
            }
            if (!(pcb.otherLayer == defaults.otherLayer)) {
                out["other_layer"] = styleJson(pcb.otherLayer, defaults.otherLayer);
            }

            if (OrderedJson styles = stylesJson(boardStyleMembers, pcb, defaults); !styles.empty()) {
                out["styles"] = std::move(styles);
            }

            OrderedJson overrides = OrderedJson::object();
            for (const auto& [name, member, layer] : overrideMembers) {
                if (pcb.*member != defaults.*member) {
                    overrides[std::string(name)] = pcb.*member ? styleJson(*(pcb.*member), pcb.layerStyle(std::string(layer))) : OrderedJson(nullptr);
                }
            }
            if (!overrides.empty()) {
                out["silkscreen"] = std::move(overrides);
            }

            const DrawingSettings& drawing = pcb.drawing;
            const DrawingSettings& defaultDrawing = defaults.drawing;
            OrderedJson settings = OrderedJson::object();
            if (drawing.refillZones != defaultDrawing.refillZones) {
                settings["refill_zones"] = drawing.refillZones;
            }
            if (drawing.layers != defaultDrawing.layers) {
                OrderedJson groups = OrderedJson::array();
                for (const auto& group : drawing.layers) {
                    if (group.layers.empty() || group.primaryLayer >= group.layers.size()) {
                        return std::unexpected(Error{ErrorCode::InvalidArgument, "a layer group's primary layer is not one of its layers"});
                    }
                    OrderedJson layerList = OrderedJson::array();
                    for (const auto& layer : group.layers) {
                        layerList.push_back(layerJson(layer));
                    }
                    OrderedJson entry{{"layers", std::move(layerList)}};
                    // The primary as written: the first of its equals in the list.
                    const auto first = std::find(group.layers.begin(), group.layers.end(), group.layers[group.primaryLayer]);
                    if (static_cast<std::size_t>(first - group.layers.begin()) != group.primaryLayer) {
                        return std::unexpected(Error{ErrorCode::InvalidArgument, "a layer group's primary layer is listed earlier in the group too"});
                    }
                    if (group.primaryLayer != 0) {
                        entry["primary"] = layerJson(group.layers[group.primaryLayer]);
                    }
                    groups.push_back(std::move(entry));
                }
                settings["layer_groups"] = std::move(groups);
            }
            placementJson(drawing, defaultDrawing, settings);
            if (drawing.trimSilkscreenToSolderMask != defaultDrawing.trimSilkscreenToSolderMask) {
                settings["trim_silkscreen_to_solder_mask"] = drawing.trimSilkscreenToSolderMask;
            }
            if (drawing.netColours != defaultDrawing.netColours) {
                settings["net_colours"] = drawing.netColours;
            }
            if (drawing.ratsNest != defaultDrawing.ratsNest) {
                settings["rats_nest"] = drawing.ratsNest;
            }
            if (drawing.worksheet != defaultDrawing.worksheet) {
                settings["worksheet"] = drawing.worksheet;
            }
            if (!settings.empty()) {
                out["drawing"] = std::move(settings);
            }

            if (pcb.dnpMarker != defaults.dnpMarker) {
                OrderedJson shapes = OrderedJson::array();
                for (const auto& shape : pcb.dnpMarker) {
                    auto paths = pathsJson(shape, "the DNP marker");
                    if (!paths) {
                        return std::unexpected(paths.error());
                    }
                    shapes.push_back(OrderedJson{{"paths", std::move(*paths)}});
                }
                out["prototypes"] = OrderedJson{{"dnp_marker", std::move(shapes)}};
            }
            return out;
        }

        OrderedJson colourSourceJson(const ColourSource& source) {
            if (const auto* texture = std::get_if<TextureMap>(&source)) {
                return texture->file.generic_string();
            }
            return colourText(std::get<Color4f>(source));
        }

        OrderedJson valueSourceJson(const ValueSource& source) {
            if (const auto* texture = std::get_if<TextureMap>(&source)) {
                return texture->file.generic_string();
            }
            return number(std::get<double>(source));
        }

        /// `material` as it differs from `base`.
        OrderedJson materialJson(const Material3d& material, const Material3d& base) {
            OrderedJson out = OrderedJson::object();
            bool colourWritten = false;
            if (const auto* pbr = std::get_if<PbrAppearance>(&material.appearance)) {
                const auto* own = std::get_if<PbrAppearance>(&base.appearance);
                const PbrAppearance defaults = own ? *own : PbrAppearance{};
                // A change of kind is told by a member of the kind's own.
                if (!(pbr->albedo == defaults.albedo) || !own) {
                    out["albedo"] = colourSourceJson(pbr->albedo);
                    colourWritten = true;
                }
                if (pbr->normal != defaults.normal) {
                    out["normal"] = pbr->normal ? OrderedJson(pbr->normal->file.generic_string()) : OrderedJson(nullptr);
                }
                if (!(pbr->height == defaults.height)) {
                    out["height"] = valueSourceJson(pbr->height);
                }
                if (!(pbr->roughness == defaults.roughness)) {
                    out["roughness"] = valueSourceJson(pbr->roughness);
                }
                if (!(pbr->metallic == defaults.metallic)) {
                    out["metallic"] = valueSourceJson(pbr->metallic);
                }
            } else {
                const auto& phong = std::get<PhongAppearance>(material.appearance);
                const auto* own = std::get_if<PhongAppearance>(&base.appearance);
                const PhongAppearance defaults = own ? *own : PhongAppearance{};
                if (!(phong.ambient == defaults.ambient)) {
                    out["ambient"] = colourSourceJson(phong.ambient);
                }
                if (!(phong.diffuse == defaults.diffuse)) {
                    out["diffuse"] = colourSourceJson(phong.diffuse);
                    colourWritten = true;
                }
                if (!(phong.specular == defaults.specular)) {
                    out["specular"] = colourSourceJson(phong.specular);
                }
                if (phong.normal != defaults.normal) {
                    out["normal"] = phong.normal ? OrderedJson(phong.normal->file.generic_string()) : OrderedJson(nullptr);
                }
                if (phong.specularPower != defaults.specularPower || !own) {
                    out["specularPower"] = number(phong.specularPower);
                }
            }
            if (material.stackupColour != (colourWritten ? false : base.stackupColour)) {
                out["stackup_colour"] = material.stackupColour;
            }
            if (material.material != base.material) {
                out["material"] = material.material ? OrderedJson(*material.material) : OrderedJson(nullptr);
            }
            if (material.density != base.density) {
                out["density"] = material.density ? number(*material.density) : OrderedJson(nullptr);
            }
            if (material.thickness != base.thickness && material.thickness) {
                out["thickness"] = number(*material.thickness);
            }
            if (material.textureSize != base.textureSize) {
                out["texture_size"] = material.textureSize ? number(*material.textureSize) : OrderedJson(nullptr);
            }
            if (material.surface != base.surface) {
                if (!material.surface) {
                    out["surface"] = nullptr;
                } else {
                    const SurfaceTexture& surface = *material.surface;
                    OrderedJson fields = OrderedJson::object();
                    fields["pattern"] = surface.pattern == SurfaceTexture::Pattern::Weave ? "weave" : "noise";
                    fields["feature_size"] = number(surface.featureSize);
                    fields["bump_height"] = number(surface.bumpHeight);
                    fields["roughness_variation"] = number(surface.roughnessVariation);
                    out["surface"] = std::move(fields);
                }
            }
            return out;
        }

        OrderedJson materialsJson(const BoardMaterials& materials, const BoardMaterials& defaults) {
            OrderedJson out = OrderedJson::object();
            for (const auto& [name, member, stackupThickness] : materialMembers) {
                if (!(materials.*member == defaults.*member)) {
                    out[std::string(name)] = materialJson(materials.*member, defaults.*member);
                }
            }
            if (materials.pasteMargin != defaults.pasteMargin) {
                out["paste_margin"] = number(materials.pasteMargin);
            }
            OrderedJson reflow = OrderedJson::object();
            for (const auto& [name, member, least, open, most] : reflowMembers) {
                if (materials.reflow.*member != defaults.reflow.*member) {
                    reflow[std::string(name)] = number(materials.reflow.*member);
                }
            }
            if (!reflow.empty()) {
                out["reflow"] = std::move(reflow);
            }
            return out;
        }

        Result<OrderedJson> schematicJson(const SchematicStyles& schematic, const SchematicStyles& defaults) {
            OrderedJson out = OrderedJson::object();
            for (const auto& [name, member] : schematicStyleMembers) {
                if ((schematic.*member).fill != (defaults.*member).fill) {
                    return std::unexpected(Error{ErrorCode::InvalidArgument, "a schematic style's fill cannot be written: " + std::string(name)});
                }
            }
            if (OrderedJson styles = stylesJson(schematicStyleMembers, schematic, defaults); !styles.empty()) {
                out["styles"] = std::move(styles);
            }

            OrderedJson settings = OrderedJson::object();
            if (schematic.drawing.itemColours != defaults.drawing.itemColours) {
                settings["item_colours"] = schematic.drawing.itemColours;
            }
            if (schematic.drawing.font != defaults.drawing.font) {
                settings["font"] = schematic.drawing.font;
            }
            if (schematic.drawing.hopOvers != defaults.drawing.hopOvers) {
                settings["hop_overs"] = schematic.drawing.hopOvers;
            }
            if (schematic.drawing.worksheet != defaults.drawing.worksheet) {
                settings["worksheet"] = schematic.drawing.worksheet;
            }
            if (schematic.drawing.kicadQuirks != defaults.drawing.kicadQuirks) {
                OrderedJson quirks = OrderedJson::array();
                for (const schematic::KiCadQuirk quirk : schematic.drawing.kicadQuirks) {
                    quirks.push_back(std::string(schematic::to_string(quirk)));
                }
                settings["kicad_quirks"] = std::move(quirks);
            }
            placementJson(schematic.drawing, defaults.drawing, settings);
            if (!settings.empty()) {
                out["drawing"] = std::move(settings);
            }

            OrderedJson prototypes = OrderedJson::object();
            if (schematic.noConnect != defaults.noConnect) {
                auto shapes = schematicShapesJson(schematic.noConnect, "the no-connect prototype");
                if (!shapes) {
                    return std::unexpected(shapes.error());
                }
                prototypes["no_connect"] = std::move(*shapes);
            }
            if (schematic.sheetPins != defaults.sheetPins) {
                OrderedJson pins = OrderedJson::object();
                for (const auto& [shape, items] : schematic.sheetPins) {
                    auto shapes = schematicShapesJson(items, "a sheet pin prototype");
                    if (!shapes) {
                        return std::unexpected(shapes.error());
                    }
                    pins[std::string(nameOf(labelShapes, shape))] = std::move(*shapes);
                }
                for (const auto& [shape, items] : defaults.sheetPins) {
                    if (!schematic.sheetPins.contains(shape)) {
                        pins[std::string(nameOf(labelShapes, shape))] = nullptr;
                    }
                }
                prototypes["sheet_pins"] = std::move(pins);
            }
            if (!prototypes.empty()) {
                out["prototypes"] = std::move(prototypes);
            }
            return out;
        }

        Result<OrderedJson> stylesheetJson(const Stylesheet& sheet) {
            const Stylesheet defaults;
            OrderedJson out = OrderedJson::object();
            out["version"] = formatVersion;

            if (!(sheet.worksheet == defaults.worksheet)) {
                auto text = Worksheet(sheet.worksheet).serialize();
                if (!text) {
                    return std::unexpected(text.error());
                }
                out["worksheet"] = OrderedJson{{"kicad_wks", std::move(*text)}};
            }
            auto pcb = pcbJson(sheet.pcb, defaults.pcb);
            if (!pcb) {
                return std::unexpected(pcb.error());
            }
            if (!pcb->empty()) {
                out["pcb"] = std::move(*pcb);
            }
            auto schematic = schematicJson(sheet.schematic, defaults.schematic);
            if (!schematic) {
                return std::unexpected(schematic.error());
            }
            if (!schematic->empty()) {
                out["schematic"] = std::move(*schematic);
            }
            if (auto materials = materialsJson(sheet.materials, defaults.materials); !materials.empty()) {
                out["3d"] = std::move(materials);
            }
            return out;
        }

        /// `value` on one line, with a space after each comma and colon.
        std::string oneLine(const OrderedJson& value) {
            if (value.is_array()) {
                std::string out = "[";
                for (const auto& element : value) {
                    out += (out.size() == 1 ? "" : ", ") + oneLine(element);
                }
                return out + "]";
            }
            if (value.is_object()) {
                std::string out = "{";
                for (const auto& [key, member] : value.items()) {
                    out += (out.size() == 1 ? "" : ", ") + OrderedJson(key).dump(-1, ' ', false, OrderedJson::error_handler_t::strict) + ": " + oneLine(member);
                }
                return out + "}";
            }
            return value.dump(-1, ' ', /*ensure_ascii=*/false, OrderedJson::error_handler_t::strict);
        }

        /// `value` laid out for reading, its lines indented by `column` and its
        /// first line starting `lead` columns in: an array or object that fits
        /// on that line within `width` columns stays there, unless it is an
        /// object holding another object; the rest have a line for each
        /// element.
        std::string laidOut(const OrderedJson& value, int indent, int column, std::size_t lead, std::size_t width) {
            const std::string flat = oneLine(value);
            const bool nested = value.is_object() && std::any_of(value.begin(), value.end(), [](const OrderedJson& v) { return v.is_object(); });
            if (!value.is_structured() || value.empty() || (!nested && lead + flat.size() <= width)) {
                return flat;
            }
            const std::string inner(static_cast<std::size_t>(column + indent), ' ');
            std::string out = value.is_array() ? "[\n" : "{\n";
            bool first = true;
            for (const auto& [key, member] : value.items()) {
                out += (first ? "" : ",\n") + inner;
                first = false;
                if (value.is_object()) {
                    const std::string name = OrderedJson(key).dump(-1, ' ', false, OrderedJson::error_handler_t::strict) + ": ";
                    out += name + laidOut(member, indent, column + indent, inner.size() + name.size(), width);
                } else {
                    out += laidOut(member, indent, column + indent, inner.size(), width);
                }
            }
            return out + '\n' + std::string(static_cast<std::size_t>(column), ' ') + (value.is_array() ? "]" : "}");
        }

    }  // namespace

    Result<ReadResult<Stylesheet>> Stylesheet::parse(std::string_view text, const ReadOptions& options) {
        return parseStylesheet(text, options, fs::current_path());
    }

    Result<Stylesheet> Stylesheet::parse(std::string_view text) {
        auto result = parse(text, ReadOptions{});
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return std::move(result->value);
    }

    Result<ReadResult<Stylesheet>> Stylesheet::read(const std::filesystem::path& path, const ReadOptions& options) {
        auto text = detail::readFile(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = parseStylesheet(*text, options, path.parent_path());
        if (!result) {
            return std::unexpected(Error{result.error().code, detail::quoted(path) + ": " + result.error().message});
        }
        return result;
    }

    Result<Stylesheet> Stylesheet::read(const std::filesystem::path& path) {
        auto result = read(path, ReadOptions{});
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return std::move(result->value);
    }

    Result<std::string> Stylesheet::serialize(const WriteOptions& options) const {
        if (options.indent < -1 || options.indent > 16) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "WriteOptions::indent must be -1 (compact) or in the range 0..16"});
        }
        auto document = stylesheetJson(*this);
        if (!document) {
            return std::unexpected(document.error());
        }
        // Lines of at most 100 columns; the root always has a line for each
        // member, ready for more.
        constexpr std::size_t width = 100;
        try {
            std::string text = options.indent < 0 ? oneLine(*document) : laidOut(*document, options.indent, 0, width + 1, width);
            text.push_back('\n');
            return text;
        } catch (const OrderedJson::exception& e) {
            return std::unexpected(Error{ErrorCode::InvalidEncoding, e.what()});
        }
    }

    Result<void> Stylesheet::write(const std::filesystem::path& path, const WriteOptions& options) const {
        auto text = serialize(options);
        if (!text) {
            return std::unexpected(text.error());
        }
        return detail::writeFileAtomically(path, *text);
    }

}  // namespace qicad
