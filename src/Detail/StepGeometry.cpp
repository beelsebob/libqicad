/// @file
/// Reading the shapes of ISO 10303-21 exchange structures: the product
/// structure of ISO 10303-44 (PRODUCT_DEFINITION, NEXT_ASSEMBLY_USAGE_OCCURRENCE)
/// and the shape representations of ISO 10303-41 and -43 that place one
/// product's shape in another's (CONTEXT_DEPENDENT_SHAPE_REPRESENTATION,
/// REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION, MAPPED_ITEM); the geometry
/// and topology of ISO 10303-42 that boundary representations are made of
/// (MANIFOLD_SOLID_BREP, BREP_WITH_VOIDS, SHELL_BASED_SURFACE_MODEL, their
/// shells, faces, loops, edges and vertices, and the curves and surfaces under
/// them); the colours of ISO 10303-46 (STYLED_ITEM and its styles); and the
/// units of ISO 10303-41.
#include "Detail/StepGeometry.hpp"

#include "Detail/Unicode.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <map>
#include <numbers>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace qicad::detail::step {

    namespace {

        /// How deep references are followed through instances that name
        /// others of their kind (oriented shells and edges, trimmed curves…).
        constexpr int deepest = 16;
        /// How close two vertices are to be one (millimetres), for whether a
        /// loop's edges follow on from each other.
        constexpr double sameVertex = 1e-6;

        std::optional<double> real(const Value& value) {
            const Value* v = &value;
            if (v->kind == Value::Kind::Typed && v->items.size() == 1) {
                v = &v->items.front();
            }
            if (v->kind != Value::Kind::Simple || v->text.empty()) {
                return std::nullopt;
            }
            std::string_view text = v->text;
            if (text.front() == '+') {
                text.remove_prefix(1);
            }
            double out = 0.0;
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out);
            if (error != std::errc{} || end != text.data() + text.size()) {
                return std::nullopt;
            }
            return out;
        }

        std::optional<std::size_t> reference(const Value& value) {
            return value.kind == Value::Kind::Reference ? std::optional<std::size_t>(value.reference) : std::nullopt;
        }

        /// `.T.` or `.F.` (`.U.` for neither).
        std::optional<bool> logical(const Value& value) {
            if (value.text == ".T.") {
                return true;
            }
            if (value.text == ".F.") {
                return false;
            }
            return std::nullopt;
        }

        /// A string parameter's text, as UTF-8.  Its quotes are taken off, doubled
        /// quotes and backslashes made single, and ISO 10303-21's escapes
        /// decoded (`\X2\` UTF-16 and `\X4\` UCS-4 to `\X0\`, `\X\hh` and
        /// `\S\c` ISO 8859-1, `\P?\` passed over; others kept as written).
        /// The format allows nothing but printable ASCII between them; bytes
        /// past it some files hold anyway are kept where they are UTF-8, and
        /// otherwise taken as ISO 8859-1 (validUtf8()).
        std::string text(const Value& value) {
            std::string_view t = value.text;
            if (t.size() < 2 || t.front() != '\'' || t.back() != '\'') {
                return {};
            }
            t = t.substr(1, t.size() - 2);
            std::string out;
            std::string raw;  // written as it is, made valid UTF-8 as a whole
            const auto flush = [&] {
                out += validUtf8(raw);
                raw.clear();
            };
            const auto hex = [&](std::size_t at, std::size_t digits) -> std::optional<char32_t> {
                if (at + digits > t.size()) {
                    return std::nullopt;
                }
                std::uint32_t v = 0;
                const auto [end, error] = std::from_chars(t.data() + at, t.data() + at + digits, v, 16);
                if (error != std::errc{} || end != t.data() + at + digits) {
                    return std::nullopt;
                }
                return static_cast<char32_t>(v);
            };
            std::size_t i = 0;
            while (i < t.size()) {
                const std::string_view rest = t.substr(i);
                if (rest.starts_with("''")) {
                    raw += '\'';
                    i += 2;
                } else if (rest.starts_with("\\\\")) {
                    raw += '\\';
                    i += 2;
                } else if (rest.starts_with("\\X2\\") || rest.starts_with("\\X4\\")) {
                    const std::size_t digits = rest[2] == '2' ? 4 : 8;
                    std::size_t at = i + 4;
                    std::u32string codes;
                    while (at < t.size() && !t.substr(at).starts_with("\\X0\\")) {
                        const auto code = hex(at, digits);
                        if (!code) {
                            break;
                        }
                        codes += *code;
                        at += digits;
                    }
                    if (!t.substr(at).starts_with("\\X0\\")) {
                        raw += t[i++];  // not an escape after all
                        continue;
                    }
                    flush();
                    for (std::size_t k = 0; k < codes.size(); ++k) {
                        char32_t code = codes[k];
                        // A UTF-16 surrogate pair.
                        if (digits == 4 && code >= 0xD800 && code < 0xDC00 && k + 1 < codes.size() && codes[k + 1] >= 0xDC00 && codes[k + 1] < 0xE000) {
                            code = 0x10000 + ((code - 0xD800) << 10) + (codes[k + 1] - 0xDC00);
                            ++k;
                        }
                        appendUtf8(out, code);
                    }
                    i = at + 4;
                } else if (rest.starts_with("\\X\\") && hex(i + 3, 2)) {
                    flush();
                    appendUtf8(out, *hex(i + 3, 2));
                    i += 5;
                } else if (rest.starts_with("\\S\\") && rest.size() > 3) {
                    flush();
                    appendUtf8(out, static_cast<char32_t>(static_cast<unsigned char>(rest[3]) + 0x80));
                    i += 4;
                } else if (rest.size() >= 4 && rest[0] == '\\' && rest[1] == 'P' && rest[3] == '\\') {
                    i += 4;
                } else {
                    raw += t[i++];
                }
            }
            flush();
            return out;
        }

        Vector3d normalised(const Vector3d& v) {
            const double length = v.magnitude();
            return length > 0.0 ? v / length : v;
        }

        /// The frame `frame` stands for as a matrix taking its coordinates to its parent's.
        Matrix4x4d matrixOf(const Frame& frame) {
            Matrix4x4d out = Matrix4x4d::identity();
            for (std::size_t row = 0; row < 3; ++row) {
                out[0][row] = frame.x[row];
                out[1][row] = frame.y[row];
                out[2][row] = frame.z[row];
                out[3][row] = frame.origin[row];
            }
            return out;
        }

        /// The inverse of matrixOf(frame).
        Matrix4x4d inverseOf(const Frame& frame) {
            Matrix4x4d out = Matrix4x4d::identity();
            const std::array<const Vector3d*, 3> axes{&frame.x, &frame.y, &frame.z};
            for (std::size_t row = 0; row < 3; ++row) {
                for (std::size_t column = 0; column < 3; ++column) {
                    out[column][row] = (*axes[row])[column];
                }
                out[3][row] = -axes[row]->dot(frame.origin);
            }
            return out;
        }

        /// The colours of ISO 10303-46's draughting_pre_defined_colour.
        std::optional<Rgb> predefinedColour(std::string_view name) {
            static constexpr std::array<std::pair<std::string_view, std::array<double, 3>>, 8> colours{{
                {"red", {1.0, 0.0, 0.0}},
                {"green", {0.0, 1.0, 0.0}},
                {"blue", {0.0, 0.0, 1.0}},
                {"yellow", {1.0, 1.0, 0.0}},
                {"magenta", {1.0, 0.0, 1.0}},
                {"cyan", {0.0, 1.0, 1.0}},
                {"black", {0.0, 0.0, 0.0}},
                {"white", {1.0, 1.0, 1.0}},
            }};
            for (const auto& [known, rgb] : colours) {
                if (known == name) {
                    return Rgb{rgb[0], rgb[1], rgb[2]};
                }
            }
            return std::nullopt;
        }

        /// Makes the geometry of a file's entities.
        class Reader {
        public:
            explicit Reader(const Source& source) : _source(source), _parsed(source.entities().size()) {}

            Geometry read() {
                index();
                for (const Source::Root& root : _source.roots()) {
                    if (const auto shape = shapeOfDefinition(root.definition, 0)) {
                        _out.roots.push_back(*shape);
                    }
                }
                turnEdges();
                return std::move(_out);
            }

        private:
            // --- instances ------------------------------------------------------------

            /// The records of instance `#id`, or none when it is not defined or
            /// cannot be read.
            const std::vector<Record>* recordsOf(std::size_t id) {
                const auto index = _source.indexOf(id);
                if (!index) {
                    return nullptr;
                }
                auto& slot = _parsed[*index];
                if (!slot) {
                    auto parts = records(_source.entities()[*index].text);
                    slot = parts ? std::move(*parts) : std::vector<Record>{};
                }
                return slot->empty() ? nullptr : &*slot;
            }

            /// Instance `#id`'s record named `name`: the whole of a simple one so
            /// named, or that part of a complex one.
            const Record* recordNamed(std::size_t id, std::string_view name) {
                const auto* parts = recordsOf(id);
                if (!parts) {
                    return nullptr;
                }
                for (const Record& record : *parts) {
                    if (record.name == name) {
                        return &record;
                    }
                }
                return nullptr;
            }

            /// Instance `#id`'s record when it is simple.
            const Record* simple(std::size_t id) {
                const auto* parts = recordsOf(id);
                return parts && parts->size() == 1 ? &parts->front() : nullptr;
            }

            /// The keyword of a simple instance `#id`, empty for a complex one
            /// or one not defined.
            std::string_view typeOfId(std::size_t id) const {
                const auto index = _source.indexOf(id);
                return index ? typeOf(_source.entities()[*index].text) : std::string_view{};
            }

            void problem(std::string text) {
                if (_problemSet.insert(text).second) {
                    _out.problems.push_back(std::move(text));
                }
            }

            static const Value* parameter(const Record& record, std::size_t at) { return at < record.parameters.size() ? &record.parameters[at] : nullptr; }

            static std::optional<std::size_t> referenceAt(const Record& record, std::size_t at) {
                const Value* v = parameter(record, at);
                return v ? reference(*v) : std::nullopt;
            }

            static std::optional<double> realAt(const Record& record, std::size_t at) {
                const Value* v = parameter(record, at);
                return v ? real(*v) : std::nullopt;
            }

            static std::vector<std::size_t> referencesAt(const Record& record, std::size_t at) {
                std::vector<std::size_t> out;
                const Value* v = parameter(record, at);
                if (v && v->kind == Value::Kind::List) {
                    for (const Value& item : v->items) {
                        if (item.kind == Value::Kind::Reference) {
                            out.push_back(item.reference);
                        }
                    }
                }
                return out;
            }

            // --- the file's structure -------------------------------------------------

            /// Finds the instances that tie products and shapes together, and the
            /// colours of items.
            void index() {
                for (const Source::Entity& entity : _source.entities()) {
                    const std::string_view type = typeOf(entity.text);
                    if (type.empty()) {
                        const auto* parts = recordsOf(entity.id);
                        if (!parts) {
                            continue;
                        }
                        const Record* relationship = nullptr;
                        const Record* transformation = nullptr;
                        const Record* styled = nullptr;
                        for (const Record& record : *parts) {
                            if (record.name == "REPRESENTATION_RELATIONSHIP") {
                                relationship = &record;
                            } else if (record.name == "REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION") {
                                transformation = &record;
                            } else if (record.name == "STYLED_ITEM") {
                                styled = &record;
                            }
                        }
                        if (relationship && !transformation) {
                            addSameShape(*relationship);
                        }
                        if (styled) {
                            const bool overriding = std::ranges::any_of(*parts, [](const Record& r) { return r.name == "OVER_RIDING_STYLED_ITEM"; });
                            addStyle(*styled, overriding);
                        }
                        continue;
                    }
                    if (type == "PRODUCT_DEFINITION_SHAPE") {
                        if (const Record* record = simple(entity.id)) {
                            if (const auto definition = referenceAt(*record, 2)) {
                                _definitionOfShape.emplace(entity.id, *definition);
                            }
                        }
                    } else if (type == "SHAPE_DEFINITION_REPRESENTATION") {
                        if (const Record* record = simple(entity.id)) {
                            const auto shape = referenceAt(*record, 0);
                            const auto representation = referenceAt(*record, 1);
                            if (shape && representation) {
                                _represented.emplace_back(*shape, *representation);
                            }
                        }
                    } else if (type == "NEXT_ASSEMBLY_USAGE_OCCURRENCE") {
                        if (const Record* record = simple(entity.id)) {
                            const auto relating = referenceAt(*record, 3);
                            const auto related = referenceAt(*record, 4);
                            if (relating && related) {
                                _usages[*relating].push_back(entity.id);
                            }
                        }
                    } else if (type == "CONTEXT_DEPENDENT_SHAPE_REPRESENTATION") {
                        if (const Record* record = simple(entity.id)) {
                            const auto relation = referenceAt(*record, 0);
                            const auto shape = referenceAt(*record, 1);
                            if (relation && shape) {
                                _contextShapes.emplace_back(*shape, *relation);
                            }
                        }
                    } else if (type == "SHAPE_REPRESENTATION_RELATIONSHIP" || type == "REPRESENTATION_RELATIONSHIP") {
                        if (const Record* record = simple(entity.id)) {
                            addSameShape(*record);
                        }
                    } else if (type == "STYLED_ITEM" || type == "OVER_RIDING_STYLED_ITEM") {
                        if (const Record* record = simple(entity.id)) {
                            addStyle(*record, type == "OVER_RIDING_STYLED_ITEM");
                        }
                    }
                }
                // Each product's representations, and each occurrence's placement.
                for (const auto& [shape, representation] : _represented) {
                    if (const auto found = _definitionOfShape.find(shape); found != _definitionOfShape.end()) {
                        _representationsOf[found->second].push_back(representation);
                    }
                }
                for (const auto& [shape, relation] : _contextShapes) {
                    if (const auto found = _definitionOfShape.find(shape); found != _definitionOfShape.end()) {
                        _placementOf.emplace(found->second, relation);
                    }
                }
            }

            /// A representation relationship without a transformation: the two
            /// representations are of one shape.
            void addSameShape(const Record& record) {
                const auto first = referenceAt(record, 2);
                const auto second = referenceAt(record, 3);
                if (first && second && *first != *second) {
                    _sameShape[*first].push_back(*second);
                    _sameShape[*second].push_back(*first);
                }
            }

            // --- colours ----------------------------------------------------------------

            void addStyle(const Record& record, bool overriding) {
                const auto item = referenceAt(record, 2);
                if (!item) {
                    return;
                }
                std::optional<Colour> colour;
                for (const std::size_t assignment : referencesAt(record, 1)) {
                    colour = colourOfAssignment(assignment);
                    if (colour) {
                        break;
                    }
                }
                if (!colour) {
                    return;
                }
                const int priority = overriding ? 1 : 0;
                auto [found, added] = _colours.try_emplace(*item, priority, *colour);
                if (!added && priority >= found->second.first) {
                    found->second = {priority, *colour};
                }
            }

            /// The surface colour a PRESENTATION_STYLE_ASSIGNMENT gives, if any.
            std::optional<Colour> colourOfAssignment(std::size_t id) {
                const Record* record = simple(id);
                if (!record || (record->name != "PRESENTATION_STYLE_ASSIGNMENT" && record->name != "PRESENTATION_STYLE_BY_CONTEXT")) {
                    return std::nullopt;
                }
                std::optional<Colour> fallback;
                for (const std::size_t style : referencesAt(*record, 0)) {
                    const Record* usage = simple(style);
                    if (!usage || usage->name != "SURFACE_STYLE_USAGE") {
                        continue;
                    }
                    const Value* side = parameter(*usage, 0);
                    const auto sideStyle = referenceAt(*usage, 1);
                    if (!sideStyle) {
                        continue;
                    }
                    auto colour = colourOfSide(*sideStyle);
                    if (colour && side && side->text != ".NEGATIVE.") {
                        return colour;
                    }
                    if (colour && !fallback) {
                        fallback = colour;
                    }
                }
                return fallback;
            }

            /// The colour of a SURFACE_SIDE_STYLE: its fill's, else its
            /// rendering's, with the rendering's transparency.
            std::optional<Colour> colourOfSide(std::size_t id) {
                const Record* record = simple(id);
                if (!record || record->name != "SURFACE_SIDE_STYLE") {
                    return std::nullopt;
                }
                std::optional<Rgb> fill;
                std::optional<Rgb> rendered;
                double transparency = 0.0;
                for (const std::size_t element : referencesAt(*record, 1)) {
                    const Record* style = simple(element);
                    if (!style) {
                        continue;
                    }
                    if (style->name == "SURFACE_STYLE_FILL_AREA") {
                        if (const auto area = referenceAt(*style, 0)) {
                            if (const Record* fillStyle = simple(*area); fillStyle && fillStyle->name == "FILL_AREA_STYLE") {
                                for (const std::size_t fillColour : referencesAt(*fillStyle, 1)) {
                                    const Record* colour = simple(fillColour);
                                    if (colour && colour->name == "FILL_AREA_STYLE_COLOUR" && !fill) {
                                        if (const auto c = referenceAt(*colour, 1)) {
                                            fill = rgbOf(*c);
                                        }
                                    }
                                }
                            }
                        }
                    } else if (style->name == "SURFACE_STYLE_RENDERING" || style->name == "SURFACE_STYLE_RENDERING_WITH_PROPERTIES") {
                        if (const auto c = referenceAt(*style, 1)) {
                            rendered = rgbOf(*c);
                        }
                        if (style->name == "SURFACE_STYLE_RENDERING_WITH_PROPERTIES") {
                            for (const std::size_t property : referencesAt(*style, 2)) {
                                const Record* transparent = simple(property);
                                if (transparent && transparent->name == "SURFACE_STYLE_TRANSPARENT") {
                                    transparency = std::clamp(realAt(*transparent, 0).value_or(0.0), 0.0, 1.0);
                                }
                            }
                        }
                    }
                }
                if (!fill && !rendered) {
                    return std::nullopt;
                }
                return Colour{fill.value_or(rendered.value_or(Rgb{})), transparency};
            }

            std::optional<Rgb> rgbOf(std::size_t id) {
                if (const Record* rgb = recordNamed(id, "COLOUR_RGB"); rgb && rgb->parameters.size() >= 4) {
                    const auto r = realAt(*rgb, 1);
                    const auto g = realAt(*rgb, 2);
                    const auto b = realAt(*rgb, 3);
                    if (r && g && b) {
                        return Rgb{std::clamp(*r, 0.0, 1.0), std::clamp(*g, 0.0, 1.0), std::clamp(*b, 0.0, 1.0)};
                    }
                }
                if (const Record* named = recordNamed(id, "DRAUGHTING_PRE_DEFINED_COLOUR"); named && !named->parameters.empty()) {
                    return predefinedColour(text(named->parameters[0]));
                }
                return std::nullopt;
            }

            std::optional<Colour> colourOf(std::size_t item) const {
                const auto found = _colours.find(item);
                return found == _colours.end() ? std::nullopt : std::optional<Colour>(found->second.second);
            }

            // --- units ------------------------------------------------------------------

            /// The units of a file's lengths and angles, in millimetres and radians.
            struct Units {
                double length = 1.0;
                double angle = 1.0;

                auto operator<=>(const Units&) const = default;
            };

            /// The units of representation context `#context`: millimetres and
            /// radians unless it says otherwise.
            Units unitsOf(std::size_t context) {
                if (const auto found = _units.find(context); found != _units.end()) {
                    return found->second;
                }
                Units out;
                bool known = false;
                for (const Source::Context& c : _source.contexts()) {
                    if (c.context == context) {
                        known = true;
                        if (c.millimetres) {
                            out.length = *c.millimetres;
                        } else {
                            problem("has a length unit this library does not know, taken for millimetres");
                        }
                    }
                }
                if (const Record* assigned = recordNamed(context, "GLOBAL_UNIT_ASSIGNED_CONTEXT"); assigned && known) {
                    for (const std::size_t unit : referencesAt(*assigned, 0)) {
                        if (recordNamed(unit, "PLANE_ANGLE_UNIT")) {
                            if (const auto radians = radiansOf(unit, 0)) {
                                out.angle = *radians;
                            }
                        }
                    }
                }
                _units.emplace(context, out);
                return out;
            }

            /// Plane angle unit `#unit` in radians.
            std::optional<double> radiansOf(std::size_t unit, int depth) {
                if (depth > deepest) {
                    return std::nullopt;
                }
                if (const Record* si = recordNamed(unit, "SI_UNIT"); si && si->parameters.size() == 2) {
                    return si->parameters[1].text == ".RADIAN." && si->parameters[0].text == "$" ? std::optional(1.0) : std::nullopt;
                }
                if (const Record* converted = recordNamed(unit, "CONVERSION_BASED_UNIT"); converted && converted->parameters.size() == 2) {
                    const auto measure = referenceAt(*converted, 1);
                    const Record* withUnit = measure ? simple(*measure) : nullptr;
                    if (!withUnit || withUnit->parameters.size() != 2) {
                        return std::nullopt;
                    }
                    const auto value = realAt(*withUnit, 0);
                    const auto base = referenceAt(*withUnit, 1);
                    const auto baseRadians = base ? radiansOf(*base, depth + 1) : std::nullopt;
                    if (value && baseRadians) {
                        return *value * *baseRadians;
                    }
                }
                return std::nullopt;
            }

            // --- shapes -----------------------------------------------------------------

            /// The representations of product definition `#definition`, with
            /// those the file says are of the same shape.
            std::vector<std::size_t> representationsOfDefinition(std::size_t definition) {
                std::vector<std::size_t> out;
                std::set<std::size_t> seen;
                std::vector<std::size_t> pending;
                if (const auto found = _representationsOf.find(definition); found != _representationsOf.end()) {
                    pending = found->second;
                }
                while (!pending.empty()) {
                    const std::size_t representation = pending.back();
                    pending.pop_back();
                    if (!seen.insert(representation).second) {
                        continue;
                    }
                    out.push_back(representation);
                    if (const auto same = _sameShape.find(representation); same != _sameShape.end()) {
                        pending.insert(pending.end(), same->second.begin(), same->second.end());
                    }
                }
                std::ranges::sort(out);
                return out;
            }

            std::optional<std::size_t> shapeOfDefinition(std::size_t definition, int depth) {
                if (const auto found = _shapeOfDefinition.find(definition); found != _shapeOfDefinition.end()) {
                    return found->second;
                }
                if (depth > deepest || _visiting.contains(definition)) {
                    problem("has an assembly that contains itself, which is left out where it does");
                    return std::nullopt;
                }
                _visiting.insert(definition);
                const std::size_t index = _out.shapes.size();
                _out.shapes.emplace_back();
                _shapeOfDefinition.emplace(definition, index);
                const std::vector<std::size_t> representations = representationsOfDefinition(definition);
                if (const Record* record = recordNamed(definition, "PRODUCT_DEFINITION")) {
                    _out.shapes[index].name = productName(*record);
                }
                std::set<std::size_t> mapped;
                for (const std::size_t representation : representations) {
                    addItems(representation, index, depth, mapped);
                }
                if (const auto usages = _usages.find(definition); usages != _usages.end()) {
                    for (const std::size_t usage : usages->second) {
                        addUsage(usage, index, representations, mapped, depth);
                    }
                }
                _visiting.erase(definition);
                return index;
            }

            /// The name of the product a PRODUCT_DEFINITION defines.
            std::string productName(const Record& definition) {
                const auto formation = referenceAt(definition, 2);
                const Record* formationRecord = formation ? simple(*formation) : nullptr;
                const auto product = formationRecord ? referenceAt(*formationRecord, 2) : std::nullopt;
                const Record* productRecord = product ? recordNamed(*product, "PRODUCT") : nullptr;
                if (!productRecord || productRecord->parameters.size() < 2) {
                    return {};
                }
                std::string name = text(productRecord->parameters[1]);
                return name.empty() ? text(productRecord->parameters[0]) : name;
            }

            /// The occurrence `#usage` of a product in shape `parent`, placed as its
            /// CONTEXT_DEPENDENT_SHAPE_REPRESENTATION says (or by a MAPPED_ITEM
            /// already added).
            void addUsage(std::size_t usage, std::size_t parent, const std::vector<std::size_t>& parentRepresentations,
                          const std::set<std::size_t>& mapped, int depth) {
                const Record* record = simple(usage);
                const auto related = record ? referenceAt(*record, 4) : std::nullopt;
                if (!related) {
                    return;
                }
                const std::vector<std::size_t> childRepresentations = representationsOfDefinition(*related);
                if (std::ranges::any_of(childRepresentations, [&](std::size_t r) { return mapped.contains(r); })) {
                    return;  // placed by a MAPPED_ITEM
                }
                const auto child = shapeOfDefinition(*related, depth + 1);
                if (!child) {
                    return;
                }
                std::string name = record->parameters.size() > 1 ? text(record->parameters[1]) : std::string();
                if (name.empty() && record->parameters.size() > 5) {
                    name = text(record->parameters[5]);
                }
                Matrix4x4d placement = Matrix4x4d::identity();
                const auto relation = _placementOf.find(usage);
                bool placed = false;
                if (relation != _placementOf.end()) {
                    const Record* relationship = recordNamed(relation->second, "REPRESENTATION_RELATIONSHIP");
                    const Record* transformed = recordNamed(relation->second, "REPRESENTATION_RELATIONSHIP_WITH_TRANSFORMATION");
                    if (relationship && transformed) {
                        const auto first = referenceAt(*relationship, 2);
                        const auto second = referenceAt(*relationship, 3);
                        const auto transformation = referenceAt(*transformed, 0);
                        const auto isChild = [&](std::optional<std::size_t> r) { return r && std::ranges::binary_search(childRepresentations, *r); };
                        const auto isParent = [&](std::optional<std::size_t> r) { return r && std::ranges::binary_search(parentRepresentations, *r); };
                        if (first && second && transformation) {
                            // The first representation's the child's, as ISO
                            // 10303-44 has it; some files put them the other way.
                            const bool childFirst = isChild(first) || (!isChild(second) && !isParent(first));
                            if (auto matrix = transformationOf(*transformation, childFirst ? *first : *second, childFirst ? *second : *first, childFirst)) {
                                placement = *matrix;
                                placed = true;
                            }
                        }
                    }
                }
                if (!placed) {
                    problem("places a part where the file gives no placement this library can follow, at its parent's origin");
                }
                _out.shapes[parent].children.push_back(Geometry::Child{*child, placement, std::move(name)});
            }

            /// The matrix of the transformation `#id` (an ITEM_DEFINED_TRANSFORMATION)
            /// taking representation `child`'s coordinates to `parent`'s: from
            /// its first item to its second when `childFirst`, else back.
            std::optional<Matrix4x4d> transformationOf(std::size_t id, std::size_t child, std::size_t parent, bool childFirst) {
                const Record* record = recordNamed(id, "ITEM_DEFINED_TRANSFORMATION");
                if (!record) {
                    return std::nullopt;
                }
                const auto first = referenceAt(*record, 2);
                const auto second = referenceAt(*record, 3);
                if (!first || !second) {
                    return std::nullopt;
                }
                const auto from = frameOf(childFirst ? *first : *second, unitsOfRepresentation(child).length);
                const auto to = frameOf(childFirst ? *second : *first, unitsOfRepresentation(parent).length);
                if (!from || !to) {
                    return std::nullopt;
                }
                return matrixOf(*to) * inverseOf(*from);
            }

            Units unitsOfRepresentation(std::size_t representation) {
                const auto* parts = recordsOf(representation);
                if (parts) {
                    for (const Record& record : *parts) {
                        if (const auto context = referenceAt(record, 2); context && record.parameters.size() == 3) {
                            return unitsOf(*context);
                        }
                    }
                }
                return {};
            }

            /// The items of representation `#representation` in shape `shape`: its
            /// bodies, and the shapes MAPPED_ITEMs place in it (each such
            /// representation added to `mapped`).
            void addItems(std::size_t representation, std::size_t shape, int depth, std::set<std::size_t>& mapped) {
                const auto* parts = recordsOf(representation);
                if (!parts) {
                    return;
                }
                const Record* record = nullptr;
                for (const Record& r : *parts) {
                    if (r.parameters.size() == 3 && r.parameters[1].kind == Value::Kind::List) {
                        record = &r;
                    }
                }
                if (!record) {
                    return;
                }
                const Units units = unitsOfRepresentation(representation);
                for (const std::size_t item : referencesAt(*record, 1)) {
                    const std::string_view type = typeOfId(item);
                    if (type == "MANIFOLD_SOLID_BREP" || type == "BREP_WITH_VOIDS" || type == "SHELL_BASED_SURFACE_MODEL" || type == "FACETED_BREP") {
                        if (const auto body = bodyOf(item, units)) {
                            _out.shapes[shape].bodies.push_back(*body);
                        }
                    } else if (type == "MAPPED_ITEM") {
                        const Record* mappedItem = simple(item);
                        const auto source = mappedItem ? referenceAt(*mappedItem, 1) : std::nullopt;
                        const auto target = mappedItem ? referenceAt(*mappedItem, 2) : std::nullopt;
                        const Record* map = source ? simple(*source) : nullptr;
                        const auto origin = map ? referenceAt(*map, 0) : std::nullopt;
                        const auto mappedRepresentation = map ? referenceAt(*map, 1) : std::nullopt;
                        if (!target || !origin || !mappedRepresentation) {
                            problem("has a MAPPED_ITEM this library cannot follow, which is left out");
                            continue;
                        }
                        const auto child = shapeOfRepresentation(*mappedRepresentation, depth + 1);
                        const auto from = frameOf(*origin, unitsOfRepresentation(*mappedRepresentation).length);
                        const auto to = frameOf(*target, units.length);
                        if (!child || !from || !to) {
                            problem("has a MAPPED_ITEM this library cannot follow, which is left out");
                            continue;
                        }
                        mapped.insert(*mappedRepresentation);
                        for (const std::size_t same : _sameShape[*mappedRepresentation]) {
                            mapped.insert(same);
                        }
                        _out.shapes[shape].children.push_back(Geometry::Child{*child, matrixOf(*to) * inverseOf(*from), text(mappedItem->parameters[0])});
                    } else if (!ignoredItem(type)) {
                        problem(std::format("holds a {}, which this library cannot mesh, so it is left out", type.empty() ? "complex item" : type));
                    }
                }
            }

            /// Whether a representation item of type `type` is one with no
            /// surface to mesh: a placement, a point, a curve or a set of them.
            static bool ignoredItem(std::string_view type) {
                for (const std::string_view part : {"PLACEMENT", "POINT", "CURVE", "GEOMETRIC_SET", "DIRECTION", "LINE", "CIRCLE", "ELLIPSE", "VECTOR"}) {
                    if (type.find(part) != std::string_view::npos) {
                        return true;
                    }
                }
                return type == "PCURVE" || type == "DESCRIPTIVE_REPRESENTATION_ITEM" || type == "VALUE_REPRESENTATION_ITEM" ||
                       type == "MEASURE_REPRESENTATION_ITEM";
            }

            /// The shape of a representation a MAPPED_ITEM places: its items,
            /// with those of the representations of the same shape.
            std::optional<std::size_t> shapeOfRepresentation(std::size_t representation, int depth) {
                if (const auto found = _shapeOfRepresentation.find(representation); found != _shapeOfRepresentation.end()) {
                    return found->second;
                }
                if (depth > deepest || _visitingRepresentations.contains(representation)) {
                    problem("has an assembly that contains itself, which is left out where it does");
                    return std::nullopt;
                }
                _visitingRepresentations.insert(representation);
                const std::size_t index = _out.shapes.size();
                _out.shapes.emplace_back();
                _shapeOfRepresentation.emplace(representation, index);
                std::set<std::size_t> mapped;
                std::set<std::size_t> seen{representation};
                std::vector<std::size_t> pending{representation};
                while (!pending.empty()) {
                    const std::size_t r = pending.back();
                    pending.pop_back();
                    addItems(r, index, depth, mapped);
                    for (const std::size_t same : _sameShape[r]) {
                        if (seen.insert(same).second) {
                            pending.push_back(same);
                        }
                    }
                }
                _visitingRepresentations.erase(representation);
                return index;
            }

            // --- bodies -----------------------------------------------------------------

            std::optional<std::size_t> bodyOf(std::size_t id, const Units& units) {
                Cache& cache = cacheFor(units);
                if (const auto found = cache.bodies.find(id); found != cache.bodies.end()) {
                    return found->second;
                }
                const Record* record = simple(id);
                if (!record) {
                    return std::nullopt;
                }
                if (record->name == "FACETED_BREP") {
                    problem("holds a FACETED_BREP, which this library cannot mesh, so it is left out");
                    return std::nullopt;
                }
                Geometry::Body body;
                body.id = id;
                body.name = record->parameters.empty() ? std::string() : text(record->parameters[0]);
                body.colour = colourOf(id);
                if (record->name == "SHELL_BASED_SURFACE_MODEL") {
                    for (const std::size_t shell : referencesAt(*record, 1)) {
                        if (auto read = shellOf(shell, units, false, 0)) {
                            body.shells.push_back(std::move(*read));
                        }
                    }
                } else {
                    if (const auto outer = referenceAt(*record, 1)) {
                        if (auto read = shellOf(*outer, units, false, 0)) {
                            body.shells.push_back(std::move(*read));
                        }
                    }
                    if (record->name == "BREP_WITH_VOIDS") {
                        for (const std::size_t shell : referencesAt(*record, 2)) {
                            if (auto read = shellOf(shell, units, false, 0)) {
                                body.shells.push_back(std::move(*read));
                            }
                        }
                    }
                }
                if (body.shells.empty()) {
                    problem(std::format("holds a {} with no shell this library can follow, which is left out", record->name));
                    return std::nullopt;
                }
                const std::size_t index = _out.bodies.size();
                _out.bodies.push_back(std::move(body));
                cache.bodies.emplace(id, index);
                return index;
            }

            std::optional<Geometry::Shell> shellOf(std::size_t id, const Units& units, bool reversed, int depth) {
                const Record* record = simple(id);
                if (!record || depth > deepest) {
                    return std::nullopt;
                }
                if (record->name == "ORIENTED_CLOSED_SHELL" || record->name == "ORIENTED_OPEN_SHELL") {
                    const auto element = referenceAt(*record, 2);
                    const auto orientation = record->parameters.size() > 3 ? logical(record->parameters[3]) : std::nullopt;
                    if (!element) {
                        return std::nullopt;
                    }
                    return shellOf(*element, units, reversed != !orientation.value_or(true), depth + 1);
                }
                if (record->name != "CLOSED_SHELL" && record->name != "OPEN_SHELL") {
                    problem(std::format("has a shell of type {}, which this library cannot mesh, so it is left out", record->name));
                    return std::nullopt;
                }
                Geometry::Shell shell;
                shell.reversed = reversed;
                shell.closed = record->name == "CLOSED_SHELL";
                const std::optional<Colour> shellColour = colourOf(id);
                for (const std::size_t face : referencesAt(*record, 1)) {
                    if (const auto index = faceOf(face, units, false, 0)) {
                        if (!_out.faces[*index].colour && shellColour) {
                            _out.faces[*index].colour = shellColour;
                        }
                        shell.faces.push_back(*index);
                    }
                }
                return shell;
            }

            std::optional<std::size_t> faceOf(std::size_t id, const Units& units, bool flipped, int depth) {
                Cache& cache = cacheFor(units);
                const std::pair<std::size_t, bool> key{id, flipped};
                if (const auto found = cache.faces.find(key); found != cache.faces.end()) {
                    return found->second;
                }
                const Record* record = simple(id);
                if (!record || depth > deepest) {
                    return std::nullopt;
                }
                if (record->name == "ORIENTED_FACE") {
                    const auto element = referenceAt(*record, 2);
                    const auto orientation = record->parameters.size() > 3 ? logical(record->parameters[3]) : std::nullopt;
                    if (!element) {
                        return std::nullopt;
                    }
                    auto out = faceOf(*element, units, flipped != !orientation.value_or(true), depth + 1);
                    if (out) {
                        if (const auto colour = colourOf(id)) {
                            _out.faces[*out].colour = colour;
                        }
                    }
                    return out;
                }
                if (record->name != "ADVANCED_FACE" && record->name != "FACE_SURFACE") {
                    problem(std::format("has a face of type {}, which this library cannot mesh, so it is left out", record->name));
                    return std::nullopt;
                }
                Geometry::Face face;
                face.id = id;
                face.colour = colourOf(id);
                face.sameSense = record->parameters.size() > 3 ? logical(record->parameters[3]).value_or(true) : true;
                if (const auto surface = referenceAt(*record, 2)) {
                    face.surface = surfaceOf(*surface, units, face.problem);
                }
                for (const std::size_t bound : referencesAt(*record, 1)) {
                    const Record* boundRecord = simple(bound);
                    if (!boundRecord || (boundRecord->name != "FACE_BOUND" && boundRecord->name != "FACE_OUTER_BOUND")) {
                        face.problem = "has a face bounded by something other than a FACE_BOUND";
                        continue;
                    }
                    const auto loop = referenceAt(*boundRecord, 1);
                    const bool orientation = boundRecord->parameters.size() > 2 ? logical(boundRecord->parameters[2]).value_or(true) : true;
                    const Record* loopRecord = loop ? simple(*loop) : nullptr;
                    if (!loopRecord) {
                        continue;
                    }
                    if (loopRecord->name == "VERTEX_LOOP") {
                        continue;  // a point: the face's surface comes to it of itself
                    }
                    if (loopRecord->name != "EDGE_LOOP") {
                        face.problem = std::format("has a face bounded by a {}", loopRecord->name);
                        continue;
                    }
                    std::vector<Geometry::Use> uses;
                    for (const std::size_t oriented : referencesAt(*loopRecord, 1)) {
                        if (auto use = useOf(oriented, units, 0)) {
                            uses.push_back(*use);
                        } else {
                            face.problem = "has a face with an edge this library cannot follow";
                        }
                    }
                    if (!orientation) {
                        std::ranges::reverse(uses);
                        for (Geometry::Use& use : uses) {
                            use.forward = !use.forward;
                        }
                    }
                    if (!uses.empty()) {
                        face.loops.push_back(std::move(uses));
                    }
                }
                if (flipped) {
                    face.sameSense = !face.sameSense;
                    for (auto& loop : face.loops) {
                        std::ranges::reverse(loop);
                        for (Geometry::Use& use : loop) {
                            use.forward = !use.forward;
                        }
                    }
                }
                const std::size_t index = _out.faces.size();
                _out.faces.push_back(std::move(face));
                cache.faces.emplace(key, index);
                return index;
            }

            /// Edges whose start and end the file has the wrong way round, so
            /// that a loop's edges do not follow on from each other, turned
            /// round (on a circle, or another curve that closes, the other arc
            /// between the two): for each loop that does not follow on, the
            /// edges whose turning makes it do (those where it breaks, either
            /// starting with its first edge or with that one turned), as
            /// leaves most loops of all following on.  Each edge stays used
            /// once each way, where it was.
            void turnEdges() {
                const auto startOf = [&](const Geometry::Use& use) {
                    const Geometry::Edge& edge = _out.edges[use.edge];
                    return use.forward ? edge.start : edge.end;
                };
                const auto endOf = [&](const Geometry::Use& use) {
                    const Geometry::Edge& edge = _out.edges[use.edge];
                    return use.forward ? edge.end : edge.start;
                };
                const auto same = [&](std::size_t a, std::size_t b) {
                    return a == b || (_out.vertices[a] - _out.vertices[b]).magnitude() <= sameVertex;
                };
                const auto chains = [&](const std::vector<Geometry::Use>& loop) {
                    for (std::size_t i = 0; i < loop.size(); ++i) {
                        if (!same(endOf(loop[i]), startOf(loop[(i + 1) % loop.size()]))) {
                            return false;
                        }
                    }
                    return true;
                };
                std::vector<std::pair<std::size_t, std::size_t>> broken;  // face, loop
                for (std::size_t f = 0; f < _out.faces.size(); ++f) {
                    for (std::size_t l = 0; l < _out.faces[f].loops.size(); ++l) {
                        if (!chains(_out.faces[f].loops[l])) {
                            broken.emplace_back(f, l);
                        }
                    }
                }
                if (broken.empty()) {
                    return;
                }
                // For each edge, the loops that take it.
                std::vector<std::vector<std::pair<std::size_t, std::size_t>>> takenBy(_out.edges.size());
                for (std::size_t f = 0; f < _out.faces.size(); ++f) {
                    for (std::size_t l = 0; l < _out.faces[f].loops.size(); ++l) {
                        for (const Geometry::Use& use : _out.faces[f].loops[l]) {
                            if (takenBy[use.edge].empty() || takenBy[use.edge].back() != std::pair{f, l}) {
                                takenBy[use.edge].emplace_back(f, l);
                            }
                        }
                    }
                }
                const auto turn = [&](const std::vector<std::size_t>& edges) {
                    for (const std::size_t e : edges) {
                        std::swap(_out.edges[e].start, _out.edges[e].end);
                    }
                };
                // How many of the loops taking `edges` follow on.
                const auto following = [&](const std::vector<std::size_t>& edges) {
                    std::vector<std::pair<std::size_t, std::size_t>> loops;
                    for (const std::size_t e : edges) {
                        loops.insert(loops.end(), takenBy[e].begin(), takenBy[e].end());
                    }
                    std::ranges::sort(loops);
                    loops.erase(std::ranges::unique(loops).begin(), loops.end());
                    std::size_t out = 0;
                    for (const auto& [f, l] : loops) {
                        out += chains(_out.faces[f].loops[l]) ? 1U : 0U;
                    }
                    return out;
                };
                for (const auto& [f, l] : broken) {
                    const std::vector<Geometry::Use>& loop = _out.faces[f].loops[l];
                    if (chains(loop)) {
                        continue;  // put right by turning another loop's edges
                    }
                    std::optional<std::vector<std::size_t>> best;
                    std::size_t bestFollowing = 0;
                    for (const bool turnFirst : {false, true}) {
                        // The edges to turn so that each use starts where the
                        // one before ends, given the first's way.
                        std::vector<std::size_t> edges;
                        std::vector<bool> forward;
                        for (const Geometry::Use& use : loop) {
                            forward.push_back(use.forward);
                        }
                        const auto start = [&](std::size_t i) {
                            const Geometry::Edge& edge = _out.edges[loop[i].edge];
                            return forward[i] ? edge.start : edge.end;
                        };
                        const auto end = [&](std::size_t i) {
                            const Geometry::Edge& edge = _out.edges[loop[i].edge];
                            return forward[i] ? edge.end : edge.start;
                        };
                        if (turnFirst) {
                            forward[0] = !forward[0];
                            edges.push_back(loop[0].edge);
                        }
                        bool fits = true;
                        for (std::size_t i = 1; i < loop.size() && fits; ++i) {
                            if (!same(end(i - 1), start(i))) {
                                forward[i] = !forward[i];
                                edges.push_back(loop[i].edge);
                                fits = same(end(i - 1), start(i));
                            }
                        }
                        if (!fits || !same(end(loop.size() - 1), start(0))) {
                            continue;
                        }
                        // (An edge the loop takes twice, turned for one of
                        // them, is turned for both: the loop is tried again.)
                        std::ranges::sort(edges);
                        edges.erase(std::ranges::unique(edges).begin(), edges.end());
                        const std::size_t before = following(edges);
                        turn(edges);
                        const std::size_t after = following(edges);
                        const bool fixed = chains(loop);
                        turn(edges);
                        if (fixed && after > before && (!best || after - before > bestFollowing)) {
                            best = edges;
                            bestFollowing = after - before;
                        }
                    }
                    if (best) {
                        turn(*best);
                    }
                }
            }

            std::optional<Geometry::Use> useOf(std::size_t id, const Units& units, int depth) {
                const Record* record = simple(id);
                if (!record || depth > deepest) {
                    return std::nullopt;
                }
                if (record->name == "ORIENTED_EDGE") {
                    const auto element = referenceAt(*record, 3);
                    const auto orientation = record->parameters.size() > 4 ? logical(record->parameters[4]) : std::nullopt;
                    if (!element) {
                        return std::nullopt;
                    }
                    auto inner = useOf(*element, units, depth + 1);
                    if (inner && !orientation.value_or(true)) {
                        inner->forward = !inner->forward;
                    }
                    return inner;
                }
                if (record->name != "EDGE_CURVE") {
                    return std::nullopt;
                }
                Cache& cache = cacheFor(units);
                if (const auto found = cache.edges.find(id); found != cache.edges.end()) {
                    return Geometry::Use{found->second, true};
                }
                const auto start = referenceAt(*record, 1);
                const auto end = referenceAt(*record, 2);
                const auto geometry = referenceAt(*record, 3);
                const auto startVertex = start ? vertexOf(*start, units) : std::nullopt;
                const auto endVertex = end ? vertexOf(*end, units) : std::nullopt;
                if (!startVertex || !endVertex) {
                    return std::nullopt;
                }
                Geometry::Edge edge;
                edge.start = *startVertex;
                edge.end = *endVertex;
                edge.sameSense = record->parameters.size() > 4 ? logical(record->parameters[4]).value_or(true) : true;
                if (geometry) {
                    std::string why;
                    edge.curve = curveIndexOf(*geometry, units, why);
                    if (!edge.curve) {
                        problem(why);
                    }
                }
                const std::size_t index = _out.edges.size();
                _out.edges.push_back(edge);
                cache.edges.emplace(id, index);
                return Geometry::Use{index, true};
            }

            std::optional<std::size_t> vertexOf(std::size_t id, const Units& units) {
                Cache& cache = cacheFor(units);
                if (const auto found = cache.vertices.find(id); found != cache.vertices.end()) {
                    return found->second;
                }
                const Record* record = simple(id);
                if (!record || record->name != "VERTEX_POINT") {
                    return std::nullopt;
                }
                const auto point = referenceAt(*record, 1);
                const auto at = point ? pointOf(*point, units.length) : std::nullopt;
                if (!at) {
                    return std::nullopt;
                }
                const std::size_t index = _out.vertices.size();
                _out.vertices.push_back(*at);
                cache.vertices.emplace(id, index);
                return index;
            }

            // --- points and frames --------------------------------------------------------

            std::optional<Vector3d> pointOf(std::size_t id, double length) {
                const Record* record = simple(id);
                if (!record || record->name != "CARTESIAN_POINT" || record->parameters.size() < 2) {
                    return std::nullopt;
                }
                return triple(record->parameters[1], length);
            }

            static std::optional<Vector3d> triple(const Value& list, double scale) {
                if (list.kind != Value::Kind::List || list.items.empty() || list.items.size() > 3) {
                    return std::nullopt;
                }
                Vector3d out;
                for (std::size_t i = 0; i < list.items.size(); ++i) {
                    const auto v = real(list.items[i]);
                    if (!v) {
                        return std::nullopt;
                    }
                    out[i] = *v * scale;
                }
                return out;
            }

            std::optional<Vector3d> directionOf(std::size_t id) {
                const Record* record = simple(id);
                if (!record || record->name != "DIRECTION" || record->parameters.size() < 2) {
                    return std::nullopt;
                }
                auto out = triple(record->parameters[1], 1.0);
                if (!out || !(out->magnitude() > 0.0)) {
                    return std::nullopt;
                }
                return normalised(*out);
            }

            /// An AXIS2_PLACEMENT_3D as a frame, its origin scaled by `length`.
            /// Without a reference direction, x is the one of (1, 0, 0) and
            /// (0, 1, 0) furthest from the axis, at right angles to it (this
            /// library's choice).
            std::optional<Frame> frameOf(std::size_t id, double length) {
                const Record* record = simple(id);
                if (!record || record->name != "AXIS2_PLACEMENT_3D") {
                    return std::nullopt;
                }
                const auto location = referenceAt(*record, 1);
                const auto origin = location ? pointOf(*location, length) : std::nullopt;
                if (!origin) {
                    return std::nullopt;
                }
                Frame out;
                out.origin = *origin;
                if (const auto axis = referenceAt(*record, 2)) {
                    const auto z = directionOf(*axis);
                    if (!z) {
                        return std::nullopt;
                    }
                    out.z = *z;
                }
                std::optional<Vector3d> reference;
                if (const auto direction = referenceAt(*record, 3)) {
                    reference = directionOf(*direction);
                }
                if (!reference || std::abs(reference->dot(out.z)) > 1.0 - 1e-12) {
                    reference = std::abs(out.z.x()) < 0.9 ? Vector3d(1.0, 0.0, 0.0) : Vector3d(0.0, 1.0, 0.0);
                }
                out.x = normalised(*reference - out.z * reference->dot(out.z));
                out.y = out.z.cross(out.x);
                return out;
            }

            // --- curves -------------------------------------------------------------------

            std::optional<std::size_t> curveIndexOf(std::size_t id, const Units& units, std::string& why) {
                Cache& cache = cacheFor(units);
                if (const auto found = cache.curves.find(id); found != cache.curves.end()) {
                    return found->second;
                }
                auto curve = curveOf(id, units, why, 0);
                if (!curve) {
                    return std::nullopt;
                }
                const std::size_t index = _out.curves.size();
                _out.curves.push_back(std::move(*curve));
                cache.curves.emplace(id, index);
                return index;
            }

            std::optional<Curve> curveOf(std::size_t id, const Units& units, std::string& why, int depth) {
                const double length = units.length;
                const auto* parts = recordsOf(id);
                if (!parts || depth > deepest) {
                    why = "has an edge on a curve that cannot be read";
                    return std::nullopt;
                }
                if (parts->size() > 1) {
                    if (recordNamed(id, "B_SPLINE_CURVE")) {
                        return splineCurveOf(id, length, why);
                    }
                    why = "has an edge on a complex curve this library cannot follow";
                    return std::nullopt;
                }
                const Record& record = parts->front();
                const std::string_view name = record.name;
                if (name == "SURFACE_CURVE" || name == "SEAM_CURVE" || name == "INTERSECTION_CURVE" || name == "TRIMMED_CURVE") {
                    if (const auto inner = referenceAt(record, 1)) {
                        return curveOf(*inner, units, why, depth + 1);
                    }
                } else if (name == "LINE") {
                    const auto point = referenceAt(record, 1);
                    const auto vector = referenceAt(record, 2);
                    const auto origin = point ? pointOf(*point, length) : std::nullopt;
                    const Record* vectorRecord = vector ? simple(*vector) : nullptr;
                    const auto direction = vectorRecord && vectorRecord->name == "VECTOR" ? referenceAt(*vectorRecord, 1) : std::nullopt;
                    const auto way = direction ? directionOf(*direction) : std::nullopt;
                    if (origin && way) {
                        return curve::Line{*origin, *way};
                    }
                } else if (name == "CIRCLE" || name == "ELLIPSE" || name == "HYPERBOLA" || name == "PARABOLA") {
                    const auto position = referenceAt(record, 1);
                    const auto frame = position ? frameOf(*position, length) : std::nullopt;
                    const auto first = realAt(record, 2);
                    const auto second = realAt(record, 3);
                    if (frame && first && *first > 0.0) {
                        if (name == "CIRCLE") {
                            return curve::Circle{*frame, *first * length};
                        }
                        if (name == "PARABOLA") {
                            return curve::Parabola{*frame, *first * length};
                        }
                        if (second && *second > 0.0) {
                            if (name == "ELLIPSE") {
                                return curve::Ellipse{*frame, *first * length, *second * length};
                            }
                            return curve::Hyperbola{*frame, *first * length, *second * length};
                        }
                    }
                } else if (name == "B_SPLINE_CURVE_WITH_KNOTS" || name == "BEZIER_CURVE" || name == "UNIFORM_CURVE" || name == "QUASI_UNIFORM_CURVE") {
                    return splineCurveOf(id, length, why);
                } else if (name == "POLYLINE") {
                    curve::Polyline out;
                    for (const std::size_t point : referencesAt(record, 1)) {
                        const auto at = pointOf(point, length);
                        if (!at) {
                            why = "has an edge on a POLYLINE that cannot be read";
                            return std::nullopt;
                        }
                        out.points.push_back(*at);
                    }
                    if (out.points.size() >= 2) {
                        return out;
                    }
                } else {
                    why = std::format("has an edge on a {}, which this library cannot follow", name);
                    return std::nullopt;
                }
                why = std::format("has an edge on a {} that cannot be read", name);
                return std::nullopt;
            }

            /// Knots, each as often as its multiplicity says: `count` control
            /// points of `degree` need `count + degree + 1`, rising.
            static std::optional<std::vector<double>> expandedKnots(const Record& record, std::size_t multiplicitiesAt, std::size_t knotsAt,
                                                                   std::size_t count, int degree) {
                const Value* multiplicities = parameter(record, multiplicitiesAt);
                const Value* knots = parameter(record, knotsAt);
                if (!multiplicities || !knots || multiplicities->kind != Value::Kind::List || knots->kind != Value::Kind::List ||
                    multiplicities->items.size() != knots->items.size()) {
                    return std::nullopt;
                }
                std::vector<double> out;
                for (std::size_t i = 0; i < knots->items.size(); ++i) {
                    const auto m = real(multiplicities->items[i]);
                    const auto k = real(knots->items[i]);
                    if (!m || !k || *m < 1.0 || *m > 64.0 || (!out.empty() && *k < out.back())) {
                        return std::nullopt;
                    }
                    out.insert(out.end(), static_cast<std::size_t>(*m), *k);
                }
                if (out.size() != count + static_cast<std::size_t>(degree) + 1 || !(out[static_cast<std::size_t>(degree)] < out[count])) {
                    return std::nullopt;
                }
                return out;
            }

            /// The knots ISO 10303-42 implies for a B-spline curve or surface of a
            /// subtype that gives none: `kind` the subtype's keyword.
            static std::optional<std::vector<double>> impliedKnots(std::string_view kind, std::size_t count, int degree) {
                const auto p = static_cast<std::size_t>(degree);
                std::vector<double> out;
                if (kind.starts_with("UNIFORM")) {
                    for (std::size_t i = 0; i < count + p + 1; ++i) {
                        out.push_back(static_cast<double>(i) - static_cast<double>(p));
                    }
                } else if (kind.starts_with("QUASI_UNIFORM")) {
                    out.assign(p + 1, 0.0);
                    for (std::size_t i = 1; i + p < count; ++i) {
                        out.push_back(static_cast<double>(i));
                    }
                    out.insert(out.end(), p + 1, static_cast<double>(count - p));
                } else if (kind.starts_with("BEZIER")) {
                    if (p == 0 || (count - 1) % p != 0) {
                        return std::nullopt;
                    }
                    const std::size_t pieces = (count - 1) / p;
                    out.assign(p + 1, 0.0);
                    for (std::size_t i = 1; i < pieces; ++i) {
                        out.insert(out.end(), p, static_cast<double>(i));
                    }
                    out.insert(out.end(), p + 1, static_cast<double>(pieces));
                } else {
                    return std::nullopt;
                }
                return out;
            }

            std::optional<Curve> splineCurveOf(std::size_t id, double length, std::string& why) {
                why = "has an edge on a B-spline curve that cannot be read";
                const auto* parts = recordsOf(id);
                if (!parts) {
                    return std::nullopt;
                }
                const Record* base = nullptr;
                const Record* knotted = nullptr;
                const Record* rational = nullptr;
                std::string_view kind;
                for (const Record& record : *parts) {
                    if (record.name == "B_SPLINE_CURVE") {
                        base = &record;
                    } else if (record.name == "B_SPLINE_CURVE_WITH_KNOTS") {
                        knotted = &record;
                    } else if (record.name == "RATIONAL_B_SPLINE_CURVE") {
                        rational = &record;
                    } else if (record.name == "BEZIER_CURVE" || record.name == "UNIFORM_CURVE" || record.name == "QUASI_UNIFORM_CURVE") {
                        kind = record.name;
                    }
                }
                // A simple instance has the base's parameters after its name.
                std::size_t offset = 0;
                if (parts->size() == 1) {
                    base = &parts->front();
                    offset = 1;
                    if (base->name == "B_SPLINE_CURVE_WITH_KNOTS") {
                        knotted = base;
                    } else {
                        kind = base->name;
                    }
                }
                if (!base) {
                    return std::nullopt;
                }
                const auto degree = realAt(*base, offset);
                const std::vector<std::size_t> points = referencesAt(*base, offset + 1);
                if (!degree || *degree < 1.0 || *degree > 32.0 || points.size() < 2) {
                    return std::nullopt;
                }
                curve::Spline out;
                out.degree = static_cast<int>(*degree);
                for (const std::size_t point : points) {
                    const auto at = pointOf(point, length);
                    if (!at) {
                        return std::nullopt;
                    }
                    out.points.push_back(*at);
                }
                std::optional<std::vector<double>> knots;
                if (knotted) {
                    const std::size_t at = knotted == base ? offset + 5 : 0;
                    knots = expandedKnots(*knotted, at, at + 1, out.points.size(), out.degree);
                } else {
                    knots = impliedKnots(kind, out.points.size(), out.degree);
                }
                if (!knots) {
                    return std::nullopt;
                }
                out.knots = std::move(*knots);
                if (rational) {
                    const Value* weights = parameter(*rational, 0);
                    if (!weights || weights->kind != Value::Kind::List || weights->items.size() != out.points.size()) {
                        return std::nullopt;
                    }
                    for (const Value& w : weights->items) {
                        const auto weight = real(w);
                        if (!weight || !(*weight > 0.0)) {
                            return std::nullopt;
                        }
                        out.weights.push_back(*weight);
                    }
                }
                return out;
            }

            // --- surfaces -----------------------------------------------------------------

            std::optional<std::size_t> surfaceOf(std::size_t id, const Units& units, std::string& why) {
                Cache& cache = cacheFor(units);
                if (const auto found = cache.surfaces.find(id); found != cache.surfaces.end()) {
                    return found->second;
                }
                auto surface = surfaceRead(id, units, why, 0);
                if (!surface) {
                    return std::nullopt;
                }
                why.clear();
                const std::size_t index = _out.surfaces.size();
                _out.surfaces.push_back(std::move(*surface));
                cache.surfaces.emplace(id, index);
                return index;
            }

            std::optional<Surface> surfaceRead(std::size_t id, const Units& units, std::string& why, int depth) {
                const double length = units.length;
                const auto* parts = recordsOf(id);
                if (!parts || depth > deepest) {
                    why = "has a face on a surface that cannot be read";
                    return std::nullopt;
                }
                if (parts->size() > 1) {
                    if (recordNamed(id, "B_SPLINE_SURFACE")) {
                        return splineSurfaceOf(id, length, why);
                    }
                    why = "has a face on a complex surface this library cannot mesh";
                    return std::nullopt;
                }
                const Record& record = parts->front();
                const std::string_view name = record.name;
                const auto position = [&]() -> std::optional<Frame> {
                    const auto at = referenceAt(record, 1);
                    return at ? frameOf(*at, length) : std::nullopt;
                };
                if (name == "PLANE") {
                    if (const auto frame = position()) {
                        return surface::Plane{*frame};
                    }
                } else if (name == "CYLINDRICAL_SURFACE" || name == "SPHERICAL_SURFACE") {
                    const auto frame = position();
                    const auto radius = realAt(record, 2);
                    if (frame && radius && *radius > 0.0) {
                        if (name == "CYLINDRICAL_SURFACE") {
                            return surface::Cylinder{*frame, *radius * length};
                        }
                        return surface::Sphere{*frame, *radius * length};
                    }
                } else if (name == "CONICAL_SURFACE") {
                    const auto frame = position();
                    const auto radius = realAt(record, 2);
                    auto angle = realAt(record, 3);
                    if (angle) {
                        *angle *= units.angle;
                    }
                    if (frame && radius && *radius >= 0.0 && angle && *angle > 0.0 && *angle < std::numbers::pi / 2.0) {
                        return surface::Cone{*frame, *radius * length, *angle};
                    }
                } else if (name == "TOROIDAL_SURFACE" || name == "DEGENERATE_TOROIDAL_SURFACE") {
                    const auto frame = position();
                    const auto major = realAt(record, 2);
                    const auto minor = realAt(record, 3);
                    // One whose tube reaches the axis (a minor radius as large as
                    // the major) is taken for its outer part, as a degenerate
                    // torus selecting it; its inner part this library cannot mesh.
                    const Value* outer = name == "DEGENERATE_TOROIDAL_SURFACE" ? parameter(record, 4) : nullptr;
                    if (outer && logical(*outer) == false) {
                        why = "has a face on the inner part of a torus that meets itself, which this library cannot mesh";
                        return std::nullopt;
                    }
                    if (frame && major && minor && *minor > 0.0 && *major >= 0.0) {
                        return surface::Torus{*frame, *major * length, *minor * length};
                    }
                } else if (name == "B_SPLINE_SURFACE_WITH_KNOTS" || name == "BEZIER_SURFACE" || name == "UNIFORM_SURFACE" ||
                           name == "QUASI_UNIFORM_SURFACE") {
                    return splineSurfaceOf(id, length, why);
                } else if (name == "SURFACE_OF_REVOLUTION") {
                    const auto swept = referenceAt(record, 1);
                    const auto axis = referenceAt(record, 2);
                    std::string curveWhy;
                    auto curve = swept ? curveOf(*swept, units, curveWhy, depth + 1) : std::nullopt;
                    const Record* axisRecord = axis ? simple(*axis) : nullptr;
                    if (curve && axisRecord && axisRecord->name == "AXIS1_PLACEMENT") {
                        const auto location = referenceAt(*axisRecord, 1);
                        const auto origin = location ? pointOf(*location, length) : std::nullopt;
                        std::optional<Vector3d> direction = Vector3d(0.0, 0.0, 1.0);
                        if (const auto d = referenceAt(*axisRecord, 2)) {
                            direction = directionOf(*d);
                        }
                        if (origin && direction) {
                            return surface::Revolution{std::move(*curve), *origin, *direction};
                        }
                    }
                    if (!curve) {
                        why = "has a face on a SURFACE_OF_REVOLUTION of a curve this library cannot follow";
                        return std::nullopt;
                    }
                } else if (name == "SURFACE_OF_LINEAR_EXTRUSION") {
                    const auto swept = referenceAt(record, 1);
                    const auto vector = referenceAt(record, 2);
                    std::string curveWhy;
                    auto curve = swept ? curveOf(*swept, units, curveWhy, depth + 1) : std::nullopt;
                    const Record* vectorRecord = vector ? simple(*vector) : nullptr;
                    if (curve && vectorRecord && vectorRecord->name == "VECTOR") {
                        const auto d = referenceAt(*vectorRecord, 1);
                        const auto direction = d ? directionOf(*d) : std::nullopt;
                        const auto magnitude = realAt(*vectorRecord, 2);
                        if (direction && magnitude && *magnitude > 0.0) {
                            return surface::Extrusion{std::move(*curve), *direction * (*magnitude * length)};
                        }
                    }
                    if (!curve) {
                        why = "has a face on a SURFACE_OF_LINEAR_EXTRUSION of a curve this library cannot follow";
                        return std::nullopt;
                    }
                } else if (name == "RECTANGULAR_TRIMMED_SURFACE") {
                    if (const auto basis = referenceAt(record, 1)) {
                        return surfaceRead(*basis, units, why, depth + 1);
                    }
                } else {
                    why = std::format("has a face on a {}, which this library cannot mesh", name);
                    return std::nullopt;
                }
                why = std::format("has a face on a {} that cannot be read", name);
                return std::nullopt;
            }

            std::optional<Surface> splineSurfaceOf(std::size_t id, double length, std::string& why) {
                why = "has a face on a B-spline surface that cannot be read";
                const auto* parts = recordsOf(id);
                if (!parts) {
                    return std::nullopt;
                }
                const Record* base = nullptr;
                const Record* knotted = nullptr;
                const Record* rational = nullptr;
                std::string_view kind;
                for (const Record& record : *parts) {
                    if (record.name == "B_SPLINE_SURFACE") {
                        base = &record;
                    } else if (record.name == "B_SPLINE_SURFACE_WITH_KNOTS") {
                        knotted = &record;
                    } else if (record.name == "RATIONAL_B_SPLINE_SURFACE") {
                        rational = &record;
                    } else if (record.name == "BEZIER_SURFACE" || record.name == "UNIFORM_SURFACE" || record.name == "QUASI_UNIFORM_SURFACE") {
                        kind = record.name;
                    }
                }
                std::size_t offset = 0;
                if (parts->size() == 1) {
                    base = &parts->front();
                    offset = 1;
                    if (base->name == "B_SPLINE_SURFACE_WITH_KNOTS") {
                        knotted = base;
                    } else {
                        kind = base->name;
                    }
                }
                if (!base) {
                    return std::nullopt;
                }
                const auto uDegree = realAt(*base, offset);
                const auto vDegree = realAt(*base, offset + 1);
                const Value* rows = parameter(*base, offset + 2);
                if (!uDegree || !vDegree || *uDegree < 1.0 || *vDegree < 1.0 || *uDegree > 32.0 || *vDegree > 32.0 || !rows ||
                    rows->kind != Value::Kind::List || rows->items.size() < 2) {
                    return std::nullopt;
                }
                surface::Spline out;
                out.uDegree = static_cast<int>(*uDegree);
                out.vDegree = static_cast<int>(*vDegree);
                out.uCount = rows->items.size();
                out.vCount = rows->items.front().items.size();
                if (out.vCount < 2) {
                    return std::nullopt;
                }
                for (const Value& row : rows->items) {
                    if (row.kind != Value::Kind::List || row.items.size() != out.vCount) {
                        return std::nullopt;
                    }
                    for (const Value& point : row.items) {
                        const auto ref = reference(point);
                        const auto at = ref ? pointOf(*ref, length) : std::nullopt;
                        if (!at) {
                            return std::nullopt;
                        }
                        out.points.push_back(*at);
                    }
                }
                out.uClosed = parameter(*base, offset + 4) && logical(*parameter(*base, offset + 4)).value_or(false);
                out.vClosed = parameter(*base, offset + 5) && logical(*parameter(*base, offset + 5)).value_or(false);
                std::optional<std::vector<double>> uKnots;
                std::optional<std::vector<double>> vKnots;
                if (knotted) {
                    const std::size_t at = knotted == base ? offset + 7 : 0;
                    uKnots = expandedKnots(*knotted, at, at + 2, out.uCount, out.uDegree);
                    vKnots = expandedKnots(*knotted, at + 1, at + 3, out.vCount, out.vDegree);
                } else {
                    uKnots = impliedKnots(kind, out.uCount, out.uDegree);
                    vKnots = impliedKnots(kind, out.vCount, out.vDegree);
                }
                if (!uKnots || !vKnots) {
                    return std::nullopt;
                }
                out.uKnots = std::move(*uKnots);
                out.vKnots = std::move(*vKnots);
                if (rational) {
                    const Value* weights = parameter(*rational, 0);
                    if (!weights || weights->kind != Value::Kind::List || weights->items.size() != out.uCount) {
                        return std::nullopt;
                    }
                    for (const Value& row : weights->items) {
                        if (row.kind != Value::Kind::List || row.items.size() != out.vCount) {
                            return std::nullopt;
                        }
                        for (const Value& w : row.items) {
                            const auto weight = real(w);
                            if (!weight || !(*weight > 0.0)) {
                                return std::nullopt;
                            }
                            out.weights.push_back(*weight);
                        }
                    }
                }
                return out;
            }

            // --- state --------------------------------------------------------------------

            /// What has been read in one set of units, by instance.
            struct Cache {
                std::unordered_map<std::size_t, std::size_t> vertices;
                std::unordered_map<std::size_t, std::size_t> curves;
                std::unordered_map<std::size_t, std::size_t> surfaces;
                std::unordered_map<std::size_t, std::size_t> edges;
                std::map<std::pair<std::size_t, bool>, std::size_t> faces;
                std::unordered_map<std::size_t, std::size_t> bodies;
            };

            Cache& cacheFor(const Units& units) { return _caches[units]; }

            const Source& _source;
            std::vector<std::optional<std::vector<Record>>> _parsed;
            Geometry _out;
            std::set<std::string> _problemSet;
            std::map<Units, Cache> _caches;
            std::map<std::size_t, Units> _units;
            std::unordered_map<std::size_t, std::size_t> _definitionOfShape;
            std::vector<std::pair<std::size_t, std::size_t>> _represented;
            std::vector<std::pair<std::size_t, std::size_t>> _contextShapes;
            std::unordered_map<std::size_t, std::vector<std::size_t>> _representationsOf;
            std::unordered_map<std::size_t, std::vector<std::size_t>> _usages;
            std::unordered_map<std::size_t, std::size_t> _placementOf;
            std::unordered_map<std::size_t, std::vector<std::size_t>> _sameShape;
            std::unordered_map<std::size_t, std::pair<int, Colour>> _colours;
            std::unordered_map<std::size_t, std::size_t> _shapeOfDefinition;
            std::unordered_map<std::size_t, std::size_t> _shapeOfRepresentation;
            std::unordered_set<std::size_t> _visiting;
            std::unordered_set<std::size_t> _visitingRepresentations;
        };

    }  // namespace

    Geometry geometryOf(const Source& source) { return Reader(source).read(); }

}  // namespace qicad::detail::step
