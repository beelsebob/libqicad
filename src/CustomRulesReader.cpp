/// @file
/// Reading custom design-rules documents (.kicad_dru) into the model, and the
/// vocabulary of the format.
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Detail/CustomRules.hpp"
#include "Detail/SExpressionBind.hpp"
#include "Detail/Unrecognized.hpp"

namespace qicad {

    // --- vocabulary ----------------------------------------------------------------

    namespace {

        using Type = customRules::ConstraintType;

        /// A constraint's keyword, and what it takes.
        struct TypeInfo {
            Type type;
            std::string_view spelling;
            customRules::ValueClauses intended;  ///< All false: not a numeric constraint.
            customRules::QuantityKind kind;
            customRules::Arity arity;
        };

        constexpr customRules::ValueClauses MIN{true, false, false};
        constexpr customRules::ValueClauses OPT{false, true, false};
        constexpr customRules::ValueClauses MAX{false, false, true};
        constexpr customRules::ValueClauses MIN_MAX{true, false, true};
        constexpr customRules::ValueClauses ALL{true, true, true};
        constexpr customRules::ValueClauses NONE{};

        constexpr auto LEN = customRules::QuantityKind::Length;
        constexpr auto LT = customRules::QuantityKind::LengthOrTime;
        constexpr auto U = customRules::QuantityKind::Unitless;
        constexpr auto PAIR = customRules::Arity::Pair;
        constexpr auto ONE = customRules::Arity::SingleItem;
        constexpr auto ONE_AB = customRules::Arity::SingleItemAllowingAB;

        constexpr std::array<TypeInfo, 40> typeTable = {{
            {Type::AnnularWidth, "annular_width", MIN_MAX, LEN, ONE},
            {Type::Clearance, "clearance", MIN, LEN, PAIR},
            {Type::Creepage, "creepage", MIN, LEN, PAIR},
            {Type::ConnectionWidth, "connection_width", MIN, LEN, PAIR},
            {Type::CourtyardClearance, "courtyard_clearance", MIN, LEN, PAIR},
            {Type::DifferentialPairGap, "diff_pair_gap", ALL, LEN, PAIR},
            {Type::DifferentialPairUncoupled, "diff_pair_uncoupled", MAX, LEN, PAIR},
            {Type::EdgeClearance, "edge_clearance", MIN, LEN, PAIR},
            {Type::HoleClearance, "hole_clearance", MIN, LEN, PAIR},
            {Type::HoleSize, "hole_size", ALL, LEN, ONE},
            {Type::HoleToHole, "hole_to_hole", MIN, LEN, PAIR},
            {Type::HoleAspectRatio, "hole_aspect_ratio", MAX, U, ONE},
            {Type::Length, "length", ALL, LT, ONE_AB},
            {Type::NetChainLength, "net_chain_length", MIN_MAX, LT, ONE_AB},
            {Type::StubLength, "stub_length", MIN_MAX, LT, ONE},
            {Type::MicroviaStackDepth, "microvia_stack_depth", MAX, U, ONE},
            {Type::PhysicalClearance, "physical_clearance", MIN, LEN, PAIR},
            {Type::PhysicalHoleClearance, "physical_hole_clearance", MIN, LEN, PAIR},
            {Type::SilkscreenClearance, "silk_clearance", MIN, LEN, PAIR},
            {Type::SolderMaskExpansion, "solder_mask_expansion", OPT, LEN, ONE},
            {Type::SolderMaskSliver, "solder_mask_sliver", MIN, LEN, PAIR},
            {Type::SolderPasteAbsoluteMargin, "solder_paste_abs_margin", OPT, LEN, ONE},
            {Type::SolderPasteRelativeMargin, "solder_paste_rel_margin", OPT, customRules::QuantityKind::General, ONE},
            {Type::TextHeight, "text_height", MIN_MAX, LEN, ONE},
            {Type::LineWidth, "line_width", MIN_MAX, LEN, ONE},
            {Type::ThermalReliefGap, "thermal_relief_gap", MIN, LEN, PAIR},
            {Type::ThermalSpokeWidth, "thermal_spoke_width", OPT, LEN, PAIR},
            {Type::TrackWidth, "track_width", ALL, LEN, PAIR},
            {Type::TrackAngle, "track_angle", MIN_MAX, customRules::QuantityKind::Angle, PAIR},
            {Type::TrackSegmentLength, "track_segment_length", MIN_MAX, LEN, ONE},
            {Type::ViaCount, "via_count", MIN_MAX, U, ONE},
            {Type::ViaDiameter, "via_diameter", ALL, LEN, ONE},
            {Type::Skew, "skew", ALL, LT, ONE_AB},
            {Type::MinResolvedSpokes, "min_resolved_spokes", NONE, U, PAIR},
            {Type::ZoneConnection, "zone_connection", NONE, LEN, PAIR},
            {Type::Disallow, "disallow", NONE, LEN, ONE},
            {Type::ViaDangling, "via_dangling", NONE, U, ONE},
            {Type::BridgedMask, "bridged_mask", NONE, U, ONE},
            {Type::Assertion, "assertion", NONE, LEN, ONE},
            {Type::ReturnPath, "return_path", NONE, LEN, ONE},
        }};

        const TypeInfo& info(Type type) {
            for (const auto& entry : typeTable) {
                if (entry.type == type) {
                    return entry;
                }
            }
            return typeTable.front();  // unreachable for valid enumerators
        }

        constexpr std::array<std::pair<std::string_view, Type>, 4> deprecatedSpellings = {{
            {"text_thickness", Type::LineWidth},
            {"mechanical_clearance", Type::PhysicalClearance},
            {"mechanical_hole_clearance", Type::PhysicalHoleClearance},
            {"hole", Type::HoleSize},
        }};

        constexpr std::array<std::pair<std::string_view, customRules::ZoneConnection>, 3> zoneConnections = {{
            {"solid", customRules::ZoneConnection::Solid},
            {"thermal_reliefs", customRules::ZoneConnection::ThermalReliefs},
            {"none", customRules::ZoneConnection::None},
        }};

        constexpr std::array<std::pair<std::string_view, customRules::ItemKind>, 12> itemKinds = {{
            {"track", customRules::ItemKind::Track},
            {"via", customRules::ItemKind::Via},
            {"through_via", customRules::ItemKind::ThroughVia},
            {"blind_via", customRules::ItemKind::BlindVia},
            {"buried_via", customRules::ItemKind::BuriedVia},
            {"micro_via", customRules::ItemKind::MicroVia},
            {"pad", customRules::ItemKind::Pad},
            {"zone", customRules::ItemKind::Zone},
            {"text", customRules::ItemKind::Text},
            {"graphic", customRules::ItemKind::Graphic},
            {"hole", customRules::ItemKind::Hole},
            {"footprint", customRules::ItemKind::Footprint},
        }};

        constexpr std::array<std::pair<std::string_view, customRules::Severity>, 4> severities = {{
            {"error", customRules::Severity::Error},
            {"warning", customRules::Severity::Warning},
            {"ignore", customRules::Severity::Ignore},
            {"exclusion", customRules::Severity::Exclusion},
        }};

        template <class E, std::size_t N>
        std::string_view spellingOf(const std::array<std::pair<std::string_view, E>, N>& table, E value) {
            for (const auto& [name, v] : table) {
                if (v == value) {
                    return name;
                }
            }
            return {};
        }

    }  // namespace

    std::string_view customRules::to_string(customRules::ConstraintType type) noexcept {
        return info(type).spelling;
    }

    std::optional<customRules::ConstraintType> customRules::constraintType(std::string_view spelling) noexcept {
        for (const auto& entry : typeTable) {
            if (entry.spelling == spelling) {
                return entry.type;
            }
        }
        for (const auto& [name, type] : deprecatedSpellings) {
            if (name == spelling) {
                return type;
            }
        }
        return std::nullopt;
    }

    bool customRules::isNumeric(customRules::ConstraintType type) noexcept {
        return info(type).intended != NONE;
    }

    customRules::ValueClauses customRules::intendedValueClauses(customRules::ConstraintType type) noexcept {
        return info(type).intended;
    }

    customRules::QuantityKind customRules::quantityKind(customRules::ConstraintType type) noexcept {
        return info(type).kind;
    }

    customRules::Arity customRules::arity(customRules::ConstraintType type) noexcept {
        return info(type).arity;
    }

    std::string_view customRules::to_string(customRules::ZoneConnection value) noexcept {
        return spellingOf(zoneConnections, value);
    }

    std::string_view customRules::to_string(customRules::ItemKind value) noexcept {
        return spellingOf(itemKinds, value);
    }

    std::string_view customRules::to_string(customRules::Severity value) noexcept {
        return spellingOf(severities, value);
    }

    std::vector<const customRules::RuleItem*> CustomRules::rules() const {
        std::vector<const customRules::RuleItem*> out;
        for (const auto& item : items()) {
            if (const auto* rule = qicad::getIf<customRules::RuleItem>(&item)) {
                out.push_back(rule);
            }
        }
        return out;
    }

    // --- binding -------------------------------------------------------------------

    namespace detail::dru {

        namespace {

            using sexpr::Atom;
            using sexpr::List;
            using sexpr::Node;
            using sx::describe;
            using sx::where;

            /// Makes custom rules of S-expressions.
            class Binder {
            public:
                Binder(ParseContext& pc, std::string_view source) : _pc(pc), _bind(pc), _source(source) {
                    _lineStarts.push_back(0);
                    for (std::size_t i = 0; i < _source.size(); ++i) {
                        if (_source[i] == '\n') {
                            _lineStarts.push_back(i + 1);
                        }
                    }
                }

                std::optional<CustomRules> document(const std::vector<Node>& nodes) {
                    customRules::Content out;
                    bool haveVersion = false;
                    bool versionMisplacedReported = false;
                    std::size_t ruleIndex = 0;
                    for (const auto& node : nodes) {
                        if (_pc.failed()) {
                            return std::nullopt;
                        }
                        if (node.isComment()) {
                            if (haveVersion || ruleIndex > 0) {
                                out.items.push_back(keptAs<customRules::Item>(node));
                            } else {
                                out.leadingComments.push_back(Comment{node.comment().text});
                            }
                            continue;
                        }
                        if (!node.isList()) {
                            report(ErrorCode::InvalidSyntax, where("(document root)", node.position()), "top-level " + describe(node) + " is not a list");
                            out.items.push_back(keptAs<customRules::Item>(node));
                            continue;
                        }
                        const List& list = node.list();
                        if (list.head == "version") {
                            if (haveVersion || ruleIndex > 0) {
                                report(
                                    ErrorCode::InvalidValue, where("version", list.position),
                                    haveVersion ? "the document has more than one (version ...) list" : "(version ...) must be the first list of the document");
                                out.items.push_back(keptAs<customRules::Item>(node));
                                continue;
                            }
                            haveVersion = true;
                            if (const auto v = sx::singleInteger(_bind, list, where("version", list.position))) {
                                out.version = *v;
                            }
                            continue;
                        }
                        if (list.head == "rule") {
                            const std::string path = "rule[" + std::to_string(ruleIndex++) + "]";
                            if (!haveVersion && !versionMisplacedReported) {
                                report(ErrorCode::MissingRequiredField, where(path, list.position), "(version ...) must come before the first rule");
                                versionMisplacedReported = true;
                            }
                            if (auto variables = textVariables(list); !variables.empty()) {
                                out.items.emplace_back(customRules::UnexpandedRuleItem{unrecognized(Node(list)), std::move(variables)});
                            } else if (auto rule = this->rule(list, path)) {
                                out.items.emplace_back(std::move(*rule));
                            } else {
                                out.items.push_back(keptAs<customRules::Item>(node));  // kept verbatim (lenient)
                            }
                            continue;
                        }
                        report(ErrorCode::InvalidValue, where("(document root)", list.position),
                               (list.head.empty() ? std::string("a list without a keyword") : "unknown top-level form (" + list.head + " ...)") +
                                   "; expected (version ...) or (rule ...)");
                        out.items.push_back(keptAs<customRules::Item>(node));
                    }
                    if (!haveVersion && ruleIndex == 0) {
                        report(ErrorCode::MissingRequiredField, "(document root)", "the (version ...) list is missing");
                    }
                    // Comments after the last rule are the file's trailing comments.
                    auto& items = out.items;
                    auto trailing = items.end();
                    while (trailing != items.begin() && qicad::holdsAlternative<Comment>(*std::prev(trailing))) {
                        --trailing;
                    }
                    for (auto it = trailing; it != items.end(); ++it) {
                        out.trailingComments.push_back(qicad::get<Comment>(std::move(*it)));
                    }
                    items.erase(trailing, items.end());
                    if (_pc.failed()) {
                        return std::nullopt;
                    }
                    return CustomRules(std::move(out));
                }

            private:
                void report(ErrorCode code, const std::string& path, const std::string& detail) { _pc.report(code, path, detail); }

                /// A keyword atom from `table`; quoted only where `quotable`.
                template <class E, std::size_t N>
                std::optional<E> keyword(const Node& n, const std::string& path, const std::array<std::pair<std::string_view, E>, N>& table, bool quotable) {
                    if (!n.isAtom() || (n.atom().quoted && !quotable)) {
                        report(ErrorCode::TypeMismatch, where(path, n.position()), "expected an unquoted keyword, found " + describe(n));
                        return std::nullopt;
                    }
                    for (const auto& [name, value] : table) {
                        if (n.atom().value == name) {
                            return value;
                        }
                    }
                    std::string allowed;
                    for (const auto& [name, value] : table) {
                        allowed += (allowed.empty() ? "" : ", ") + std::string(name);
                    }
                    report(ErrorCode::InvalidValue, where(path, n.position()), "\"" + n.atom().value + "\" is not one of: " + allowed);
                    return std::nullopt;
                }

                /// The non-comment arguments of `l`, from index `first`; comments go to
                /// `comments`.
                static std::vector<const Node*> arguments(const List& l, std::size_t first, Extra& comments) {
                    std::vector<const Node*> out;
                    for (std::size_t i = first; i < l.args.size(); ++i) {
                        if (l.args[i].isComment()) {
                            comments.push_back(keep(l.args[i]));
                        } else {
                            out.push_back(&l.args[i]);
                        }
                    }
                    return out;
                }

                /// `(HEAD ATOM)`: exactly one atom (comments go to `comments`).
                std::optional<std::string> singleAtom(const List& l, const std::string& path, Extra& comments) {
                    const auto args = arguments(l, 0, comments);
                    if (args.size() != 1) {
                        report(ErrorCode::InvalidDimensions, where(path, l.position),
                               "(" + l.head + " ...) takes one value, found " + std::to_string(args.size()));
                        return std::nullopt;
                    }
                    if (!args[0]->isAtom()) {
                        report(ErrorCode::TypeMismatch, where(path, args[0]->position()), "expected a value, found " + describe(*args[0]));
                        return std::nullopt;
                    }
                    return args[0]->atom().value;
                }

                std::optional<customRules::RuleItem> rule(const List& l, const std::string& path) {
                    customRules::RuleItem out;
                    bool ok = true;  // false: the rule cannot be typed and is kept verbatim
                    if (l.args.empty() || !l.args[0].isAtom()) {
                        report(ErrorCode::MissingRequiredField, where(path, l.position), "the rule has no name");
                        return std::nullopt;
                    }
                    out.name = l.args[0].atom().value;
                    std::optional<customRules::ExpressionInfo> conditionInfo;
                    sexpr::Position conditionPosition;
                    std::vector<const Node*> constraintNodes;
                    std::vector<Comment> pending;  // comments awaiting the next clause
                    for (std::size_t i = 1; i < l.args.size() && !_pc.failed(); ++i) {
                        const Node& arg = l.args[i];
                        if (arg.isComment()) {
                            pending.push_back(Comment{arg.comment().text});
                            continue;
                        }
                        if (!arg.isList() || arg.list().head != "constraint") {
                            for (auto& c : pending) {
                                out.extra.emplace_back(std::move(c));
                            }
                            pending.clear();
                        }
                        if (!arg.isList()) {
                            report(ErrorCode::InvalidValue, where(path, arg.position()), "unexpected " + describe(arg) + " in a rule");
                            out.extra.push_back(keep(arg));
                            continue;
                        }
                        const List& clause = arg.list();
                        const std::string clausePath = path + "/" + clause.head;
                        if (clause.head == "condition") {
                            // Repeated conditions are accepted; the last one applies.
                            auto text = singleAtom(clause, clausePath, out.extra);
                            if (!text) {
                                ok = false;
                                continue;
                            }
                            auto checked = customRules::checkExpression(*text);
                            if (!checked) {
                                report(ErrorCode::InvalidValue, where(clausePath, clause.position),
                                       "invalid condition \"" + *text + "\": " + checked.error().message);
                                ok = false;
                                continue;
                            }
                            conditionInfo = *checked;
                            conditionPosition = clause.position;
                            out.condition = std::move(*text);
                        } else if (clause.head == "layer") {
                            if (out.layer) {
                                report(ErrorCode::DuplicateEntry, where(clausePath, clause.position), "the rule has more than one layer clause");
                                ok = false;
                                continue;
                            }
                            out.layer = layer(clause, clausePath, out.extra);
                            ok = ok && out.layer.has_value();
                        } else if (clause.head == "severity") {
                            if (out.severity) {
                                report(ErrorCode::DuplicateEntry, where(clausePath, clause.position), "the rule has more than one severity clause");
                                ok = false;
                                continue;
                            }
                            const auto args = arguments(clause, 0, out.extra);
                            if (args.size() != 1) {
                                report(ErrorCode::InvalidDimensions, where(clausePath, clause.position),
                                       "(severity ...) takes one of error, warning, ignore or exclusion");
                                ok = false;
                                continue;
                            }
                            out.severity = keyword(*args[0], clausePath, severities, false);
                            ok = ok && out.severity.has_value();
                        } else if (clause.head == "constraint") {
                            const std::string constraintPath = path + "/constraint[" + std::to_string(constraintNodes.size()) + "]";
                            auto c = constraint(clause, constraintPath);
                            if (c && std::ranges::any_of(out.constraints, [&](const customRules::Constraint& e) { return e.type == c->type; })) {
                                report(ErrorCode::DuplicateEntry, where(constraintPath, clause.position),
                                       "the rule already has a " + std::string(to_string(c->type)) + " constraint");
                                c.reset();
                            }
                            if (!c) {
                                for (auto& comment : pending) {
                                    out.extra.emplace_back(std::move(comment));
                                }
                                pending.clear();
                                out.extra.push_back(keep(arg));
                                continue;
                            }
                            c->leadingComments = std::move(pending);
                            pending.clear();
                            out.constraints.push_back(std::move(*c));
                            constraintNodes.push_back(&arg);
                        } else {
                            report(ErrorCode::InvalidValue, where(clausePath, clause.position), "unknown rule clause (" + clause.head + " ...)");
                            out.extra.push_back(keep(arg));
                        }
                    }
                    for (auto& c : pending) {
                        out.extra.emplace_back(std::move(c));
                    }
                    if (!ok) {
                        return std::nullopt;
                    }
                    // A single-item test has no B (and, mostly, no AB) to select.
                    if (conditionInfo && (conditionInfo->refersToB || conditionInfo->refersToAb)) {
                        for (std::size_t i = 0; i < out.constraints.size();) {
                            const Type type = out.constraints[i].type;
                            const customRules::Arity arity = info(type).arity;
                            const bool namesB = conditionInfo->refersToB;
                            if (arity == customRules::Arity::Pair || (!namesB && arity == customRules::Arity::SingleItemAllowingAB)) {
                                ++i;
                                continue;
                            }
                            report(ErrorCode::InvalidValue, where(path + "/condition", conditionPosition),
                                   std::string("the condition refers to ") + (namesB ? "B" : "AB") + ", but the " + std::string(to_string(type)) +
                                       " constraint tests a single item");
                            for (auto& c : out.constraints[i].leadingComments) {
                                out.extra.emplace_back(std::move(c));
                            }
                            out.extra.push_back(keep(*constraintNodes[i]));
                            out.constraints.erase(out.constraints.begin() + static_cast<std::ptrdiff_t>(i));
                            constraintNodes.erase(constraintNodes.begin() + static_cast<std::ptrdiff_t>(i));
                        }
                    }
                    return out;
                }

                std::optional<customRules::LayerSelector> layer(const List& l, const std::string& path, Extra& comments) {
                    const auto args = arguments(l, 0, comments);
                    if (args.size() != 1 || !args[0]->isAtom()) {
                        report(ErrorCode::InvalidDimensions, where(path, l.position), "(layer ...) takes one layer: outer, inner or a layer name");
                        return std::nullopt;
                    }
                    const Atom& a = args[0]->atom();
                    if (!a.quoted && a.value == "outer") {
                        return customRules::LayerSelector{customRules::LayerKind::Outer, {}};
                    }
                    if (!a.quoted && a.value == "inner") {
                        return customRules::LayerSelector{customRules::LayerKind::Inner, {}};
                    }
                    if (a.value.empty()) {
                        report(ErrorCode::InvalidValue, where(path, a.position), "the layer name is empty");
                        return std::nullopt;
                    }
                    return customRules::LayerSelector{customRules::LayerKind::Named, a.value};
                }

                std::optional<customRules::Constraint> constraint(const List& l, const std::string& path) {
                    customRules::Constraint out;
                    if (l.args.empty() || !l.args[0].isAtom()) {
                        report(ErrorCode::MissingRequiredField, where(path, l.position), "the constraint has no type");
                        return std::nullopt;
                    }
                    const Atom& typeAtom = l.args[0].atom();
                    if (typeAtom.quoted) {
                        report(ErrorCode::TypeMismatch, where(path, typeAtom.position),
                               "expected an unquoted keyword, found the string \"" + typeAtom.value + "\"");
                        return std::nullopt;
                    }
                    const auto type = customRules::constraintType(typeAtom.value);
                    if (!type) {
                        report(ErrorCode::InvalidValue, where(path, typeAtom.position), "unknown constraint type \"" + typeAtom.value + "\"");
                        return std::nullopt;
                    }
                    out.type = *type;
                    out.spelledTextThickness = typeAtom.value == "text_thickness";
                    const std::string tpath = path + " " + std::string(to_string(*type));
                    const auto args = arguments(l, 1, out.extra);
                    bool ok = false;
                    switch (*type) {
                        case Type::MinResolvedSpokes:
                            ok = resolvedSpokes(l, args, tpath, out);
                            break;
                        case Type::ZoneConnection:
                            if (args.size() != 1) {
                                report(ErrorCode::InvalidDimensions, where(tpath, l.position), "zone_connection takes one of solid, thermal_reliefs or none");
                                break;
                            }
                            out.zoneConnection = keyword(*args[0], tpath, zoneConnections, true);
                            ok = out.zoneConnection.has_value();
                            break;
                        case Type::Disallow:
                            if (args.empty()) {
                                report(ErrorCode::InvalidDimensions, where(tpath, l.position), "disallow needs at least one item kind");
                                break;
                            }
                            ok = true;
                            for (const Node* a : args) {
                                const auto kind = keyword(*a, tpath, itemKinds, true);
                                if (!kind) {
                                    ok = false;
                                    break;
                                }
                                out.disallow.push_back(*kind);
                            }
                            break;
                        case Type::ViaDangling:
                        case Type::BridgedMask:
                            ok = args.empty();
                            if (!ok) {
                                report(ErrorCode::InvalidDimensions, where(tpath, args[0]->position()),
                                       std::string(to_string(*type)) + " takes no values, found " + describe(*args[0]));
                            }
                            break;
                        case Type::Assertion:
                            ok = assertion(l, args, tpath, out);
                            break;
                        case Type::ReturnPath:
                            ok = returnPath(args, tpath, out);
                            break;
                        default:
                            ok = numeric(args, tpath, out);
                            break;
                    }
                    if (!ok) {
                        return std::nullopt;
                    }
                    return out;
                }

                bool numeric(const std::vector<const Node*>& args, const std::string& path, customRules::Constraint& out) {
                    for (const Node* a : args) {
                        if (!a->isList()) {
                            report(ErrorCode::InvalidValue, where(path, a->position()), "expected (min ...), (opt ...) or (max ...), found " + describe(*a));
                            return false;
                        }
                        const List& clause = a->list();
                        const std::string clausePath = path + "/" + clause.head;
                        if (clause.head == "within_diff_pairs") {
                            if (out.type != Type::Skew) {
                                report(ErrorCode::InvalidValue, where(clausePath, clause.position), "only skew takes (within_diff_pairs)");
                                return false;
                            }
                            if (out.withinDifferentialPairs) {
                                report(ErrorCode::DuplicateEntry, where(clausePath, clause.position), "(within_diff_pairs) appears more than once");
                                return false;
                            }
                            if (!arguments(clause, 0, out.extra).empty()) {
                                report(ErrorCode::InvalidDimensions, where(clausePath, clause.position), "(within_diff_pairs) takes no value");
                                return false;
                            }
                            out.withinDifferentialPairs = true;
                            continue;
                        }
                        std::optional<std::string>* slot = clause.head == "min"   ? &out.min
                                                           : clause.head == "opt" ? &out.opt
                                                           : clause.head == "max" ? &out.max
                                                                                  : nullptr;
                        if (slot == nullptr) {
                            report(ErrorCode::InvalidValue, where(clausePath, clause.position), "unknown value clause (" + clause.head + " ...)");
                            return false;
                        }
                        if (slot->has_value()) {
                            report(ErrorCode::DuplicateEntry, where(clausePath, clause.position), "(" + clause.head + " ...) appears more than once");
                            return false;
                        }
                        auto text = valueText(clause, clausePath, out.extra);
                        if (!text || !checkValue(*text, clause, clausePath, out.type)) {
                            return false;
                        }
                        *slot = std::move(*text);
                    }
                    return true;
                }

                /// The expression of a value clause: its tokens with their original
                /// separating whitespace, nested lists becoming grouping parentheses.
                std::optional<std::string> valueText(const List& l, const std::string& path, Extra& comments) {
                    if (arguments(l, 0, comments).empty()) {
                        report(ErrorCode::MissingRequiredField, where(path, l.position), "(" + l.head + ") has no value");
                        return std::nullopt;
                    }
                    if (auto text = sourceText(l)) {
                        return text;
                    }
                    // Without the source text, tokens are separated by single spaces.
                    std::string text;
                    joinTokens(l, text);
                    return text;
                }

                static void joinTokens(const List& l, std::string& out) {
                    for (const auto& a : l.args) {
                        if (a.isComment()) {
                            continue;
                        }
                        if (!out.empty() && out.back() != '(') {
                            out.push_back(' ');
                        }
                        if (a.isAtom()) {
                            out += a.atom().value;
                            continue;
                        }
                        out.push_back('(');
                        out += a.list().head;
                        joinTokens(a.list(), out);
                        out.push_back(')');
                    }
                }

                /// The contents of the value list `l` taken from the source text, or
                /// std::nullopt when there is no source text for it.
                std::optional<std::string> sourceText(const List& l) const {
                    const sexpr::Position at = l.position;
                    if (at.line == 0 || at.line > _lineStarts.size()) {
                        return std::nullopt;
                    }
                    std::size_t i = _lineStarts[at.line - 1] + at.column - 1;
                    if (i >= _source.size() || _source[i] != '(') {
                        return std::nullopt;
                    }
                    ++i;
                    std::string out;
                    std::string space;  // whitespace since the previous token
                    bool head = false;
                    bool lineStart = false;
                    bool haveToken = false;
                    int depth = 0;
                    const auto delimiter = [](char ch) {
                        return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '(' || ch == ')';
                    };
                    while (i < _source.size()) {
                        const char ch = _source[i];
                        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
                            lineStart = lineStart || ch == '\n';
                            space.push_back(ch);
                            ++i;
                            continue;
                        }
                        if (ch == '#' && lineStart) {  // a comment line: its line break stays
                            while (i < _source.size() && _source[i] != '\n') {
                                ++i;
                            }
                            continue;
                        }
                        lineStart = false;
                        std::string token;
                        if (ch == ')' && depth == 0) {
                            break;
                        }
                        if (ch == '(' || ch == ')') {
                            depth += ch == '(' ? 1 : -1;
                            token.push_back(ch);
                            ++i;
                        } else if (ch == '"') {
                            std::size_t j = i + 1;
                            while (j < _source.size() && _source[j] != '"') {
                                j += _source[j] == '\\' ? std::size_t{2} : std::size_t{1};
                            }
                            const auto decoded = sexpr::parse("(x " + std::string(_source.substr(i, j + 1 - i)) + ")", parseOptions);
                            if (!decoded || decoded->size() != 1 || decoded->front().list().args.size() != 1) {
                                return std::nullopt;
                            }
                            token = decoded->front().list().args[0].atom().value;
                            i = j + 1;
                        } else {
                            const std::size_t start = i;
                            while (i < _source.size() && !delimiter(_source[i])) {
                                ++i;
                            }
                            token = std::string(_source.substr(start, i - start));
                        }
                        if (!head) {
                            head = true;  // min, opt or max
                        } else {
                            if (haveToken) {
                                out += space;
                            }
                            out += token;
                            haveToken = true;
                        }
                        space.clear();
                    }
                    return out;
                }

                bool checkValue(const std::string& text, const List& l, const std::string& path, Type type) {
                    const auto value = customRules::checkValue(type, text);
                    if (!value) {
                        report(ErrorCode::InvalidValue, where(path, l.position), "invalid value \"" + text + "\": " + value.error().message);
                        return false;
                    }
                    return true;
                }

                bool resolvedSpokes(const List& l, const std::vector<const Node*>& args, const std::string& path, customRules::Constraint& out) {
                    if (args.size() != 1) {
                        report(ErrorCode::InvalidDimensions, where(path, l.position),
                               "min_resolved_spokes takes one number, found " + std::to_string(args.size()) + " values");
                        return false;
                    }
                    const Node& n = *args[0];
                    if (n.isAtom() && !n.atom().quoted && sexpr::is_integer(n.atom().value)) {
                        const auto v = sx::integer(_bind, n, path);
                        out.resolvedSpokes = v;
                        return v.has_value();
                    }
                    // A number is converted to an integer (towards zero).
                    const auto v = sx::number(_bind, n, path);
                    if (!v) {
                        return false;
                    }
                    const double truncated = std::trunc(*v);
                    if (!(std::abs(truncated) < 9.2e18)) {
                        report(ErrorCode::OutOfRange, where(path, n.position()), "spoke count " + n.atom().value + " is too large");
                        return false;
                    }
                    out.resolvedSpokes = static_cast<std::int64_t>(truncated);
                    return true;
                }

                bool assertion(const List& l, const std::vector<const Node*>& args, const std::string& path, customRules::Constraint& out) {
                    if (args.size() != 1 || !args[0]->isAtom()) {
                        report(ErrorCode::InvalidDimensions, where(path, l.position), "assertion takes one quoted expression");
                        return false;
                    }
                    const std::string& text = args[0]->atom().value;
                    const auto checked = customRules::checkExpression(text);
                    if (!checked) {
                        report(ErrorCode::InvalidValue, where(path, args[0]->position()), "invalid assertion \"" + text + "\": " + checked.error().message);
                        return false;
                    }
                    if (checked->refersToB || checked->refersToAb) {
                        report(ErrorCode::InvalidValue, where(path, args[0]->position()), "an assertion tests a single item and cannot refer to B or AB");
                        return false;
                    }
                    out.expression = text;
                    return true;
                }

                bool returnPath(const std::vector<const Node*>& args, const std::string& path, customRules::Constraint& out) {
                    for (const Node* a : args) {
                        if (!a->isList()) {
                            report(ErrorCode::InvalidValue, where(path, a->position()), "expected (layer ...) or (net ...), found " + describe(*a));
                            return false;
                        }
                        const List& clause = a->list();
                        const std::string clausePath = path + "/" + clause.head;
                        std::optional<std::string>* slot = clause.head == "layer" ? &out.layer : clause.head == "net" ? &out.net : nullptr;
                        if (slot == nullptr) {
                            out.extra.push_back(keep(*a));  // an undocumented option: skipped
                            continue;
                        }
                        if (slot->has_value()) {
                            report(ErrorCode::DuplicateEntry, where(clausePath, clause.position), "(" + clause.head + " ...) appears more than once");
                            return false;
                        }
                        auto v = singleAtom(clause, clausePath, out.extra);
                        if (!v) {
                            return false;
                        }
                        if (v->empty()) {
                            report(ErrorCode::InvalidValue, where(clausePath, clause.position), "the " + clause.head + " name is empty");
                            return false;
                        }
                        *slot = std::move(v);
                    }
                    return true;
                }

                /// The project text variables a rule uses, in order of first use.
                static std::vector<std::string> textVariables(const List& l) {
                    std::vector<std::string> out;
                    const auto scan = [&out](std::string_view text) {
                        for (auto open = text.find("${"); open != std::string_view::npos; open = text.find("${", open + 2)) {
                            const auto close = text.find('}', open + 2);
                            if (close == std::string_view::npos) {
                                return;
                            }
                            const std::string name(text.substr(open + 2, close - open - 2));
                            if (!name.starts_with("Class:") && std::ranges::find(out, name) == out.end()) {
                                out.push_back(name);
                            }
                        }
                    };
                    const auto walk = [&scan](const auto& self, const List& list) -> void {
                        scan(list.head);
                        for (const auto& a : list.args) {
                            if (a.isAtom()) {
                                scan(a.atom().value);
                            } else if (a.isList()) {
                                self(self, a.list());
                            }
                        }
                    };
                    walk(walk, l);
                    return out;
                }

                ParseContext& _pc;
                sx::BindContext _bind;
                std::string_view _source;
                std::vector<std::size_t> _lineStarts;
            };

        }  // namespace

        std::optional<CustomRules> bindCustomRules(ParseContext& pc, const std::vector<sexpr::Node>& document, std::string_view source) {
            return Binder(pc, source).document(document);
        }

        std::string expandTextVariables(ParseContext& pc, std::string_view text, const std::map<std::string, std::string>& variables) {
            std::string out;
            out.reserve(text.size());
            std::size_t line = 1;
            std::size_t i = 0;
            while (i < text.size()) {
                // Every physical line is expanded; an unresolved variable on a
                // comment line is harmless, as the line is discarded.
                const std::size_t end = std::min(text.find('\n', i), text.size());
                const std::string_view current = text.substr(i, end - i);
                const auto first = current.find_first_not_of(" \t\r");
                const bool comment = first != std::string_view::npos && current[first] == '#';
                std::size_t k = 0;
                while (k < current.size()) {
                    const auto open = current.find("${", k);
                    const auto close = open == std::string_view::npos ? open : current.find('}', open + 2);
                    if (close == std::string_view::npos) {
                        out += current.substr(k);
                        break;
                    }
                    out += current.substr(k, open - k);
                    const std::string name(current.substr(open + 2, close - open - 2));
                    const auto found = variables.find(name);
                    if (found != variables.end() && !name.starts_with("Class:")) {
                        out += found->second;  // not expanded again
                    } else {
                        if (!comment && !name.starts_with("Class:")) {
                            pc.report(ErrorCode::InvalidValue, "line " + std::to_string(line) + ", column " + std::to_string(open + 1),
                                      "unresolved text variable ${" + name + "}");
                        }
                        out += current.substr(open, close + 1 - open);
                    }
                    k = close + 1;
                }
                if (end < text.size()) {
                    out.push_back('\n');
                }
                i = end + 1;
                ++line;
            }
            return out;
        }

    }  // namespace detail::dru

}  // namespace qicad
