// Reading custom design-rules documents (.kicad_dru) into the model, and the
// vocabulary of the format.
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

#include "detail/custom_rules.hpp"
#include "detail/sexpr_bind.hpp"
#include "detail/unrecognized.hpp"

namespace kicad {

    // --- vocabulary ----------------------------------------------------------------

    namespace {

        using Type = custom_rules::ConstraintType;

        struct TypeInfo {
            Type type;
            std::string_view spelling;
            custom_rules::ValueClauses intended;  ///< All false: not a numeric constraint.
            custom_rules::QuantityKind kind;
            custom_rules::Arity arity;
        };

        constexpr custom_rules::ValueClauses MIN{true, false, false};
        constexpr custom_rules::ValueClauses OPT{false, true, false};
        constexpr custom_rules::ValueClauses MAX{false, false, true};
        constexpr custom_rules::ValueClauses MIN_MAX{true, false, true};
        constexpr custom_rules::ValueClauses ALL{true, true, true};
        constexpr custom_rules::ValueClauses NONE{};

        constexpr auto LEN = custom_rules::QuantityKind::Length;
        constexpr auto LT = custom_rules::QuantityKind::LengthOrTime;
        constexpr auto U = custom_rules::QuantityKind::Unitless;
        constexpr auto PAIR = custom_rules::Arity::Pair;
        constexpr auto ONE = custom_rules::Arity::SingleItem;
        constexpr auto ONE_AB = custom_rules::Arity::SingleItemAllowingAB;

        constexpr std::array<TypeInfo, 40> type_table = {{
            {Type::AnnularWidth, "annular_width", MIN_MAX, LEN, ONE},
            {Type::Clearance, "clearance", MIN, LEN, PAIR},
            {Type::Creepage, "creepage", MIN, LEN, PAIR},
            {Type::ConnectionWidth, "connection_width", MIN, LEN, PAIR},
            {Type::CourtyardClearance, "courtyard_clearance", MIN, LEN, PAIR},
            {Type::DiffPairGap, "diff_pair_gap", ALL, LEN, PAIR},
            {Type::DiffPairUncoupled, "diff_pair_uncoupled", MAX, LEN, PAIR},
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
            {Type::SilkClearance, "silk_clearance", MIN, LEN, PAIR},
            {Type::SolderMaskExpansion, "solder_mask_expansion", OPT, LEN, ONE},
            {Type::SolderMaskSliver, "solder_mask_sliver", MIN, LEN, PAIR},
            {Type::SolderPasteAbsMargin, "solder_paste_abs_margin", OPT, LEN, ONE},
            {Type::SolderPasteRelMargin, "solder_paste_rel_margin", OPT, custom_rules::QuantityKind::General, ONE},
            {Type::TextHeight, "text_height", MIN_MAX, LEN, ONE},
            {Type::TextThickness, "text_thickness", MIN_MAX, LEN, ONE},
            {Type::ThermalReliefGap, "thermal_relief_gap", MIN, LEN, PAIR},
            {Type::ThermalSpokeWidth, "thermal_spoke_width", OPT, LEN, PAIR},
            {Type::TrackWidth, "track_width", ALL, LEN, PAIR},
            {Type::TrackAngle, "track_angle", MIN_MAX, U, PAIR},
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
            for (const auto& entry : type_table) {
                if (entry.type == type) {
                    return entry;
                }
            }
            return type_table.front();  // unreachable for valid enumerators
        }

        constexpr std::array<std::pair<std::string_view, Type>, 3> deprecated_spellings = {{
            {"mechanical_clearance", Type::PhysicalClearance},
            {"mechanical_hole_clearance", Type::PhysicalHoleClearance},
            {"hole", Type::HoleSize},
        }};

        constexpr std::array<std::pair<std::string_view, custom_rules::ZoneConnection>, 3> zone_connections = {{
            {"solid", custom_rules::ZoneConnection::Solid},
            {"thermal_reliefs", custom_rules::ZoneConnection::ThermalReliefs},
            {"none", custom_rules::ZoneConnection::None},
        }};

        constexpr std::array<std::pair<std::string_view, custom_rules::ItemKind>, 12> item_kinds = {{
            {"track", custom_rules::ItemKind::Track},
            {"via", custom_rules::ItemKind::Via},
            {"through_via", custom_rules::ItemKind::ThroughVia},
            {"blind_via", custom_rules::ItemKind::BlindVia},
            {"buried_via", custom_rules::ItemKind::BuriedVia},
            {"micro_via", custom_rules::ItemKind::MicroVia},
            {"pad", custom_rules::ItemKind::Pad},
            {"zone", custom_rules::ItemKind::Zone},
            {"text", custom_rules::ItemKind::Text},
            {"graphic", custom_rules::ItemKind::Graphic},
            {"hole", custom_rules::ItemKind::Hole},
            {"footprint", custom_rules::ItemKind::Footprint},
        }};

        constexpr std::array<std::pair<std::string_view, custom_rules::Severity>, 4> severities = {{
            {"error", custom_rules::Severity::Error},
            {"warning", custom_rules::Severity::Warning},
            {"ignore", custom_rules::Severity::Ignore},
            {"exclusion", custom_rules::Severity::Exclusion},
        }};

        template <class E, std::size_t N>
        std::string_view spelling_of(const std::array<std::pair<std::string_view, E>, N>& table, E value) {
            for (const auto& [name, v] : table) {
                if (v == value) {
                    return name;
                }
            }
            return {};
        }

    }  // namespace

    std::string_view custom_rules::to_string(custom_rules::ConstraintType type) noexcept {
        return info(type).spelling;
    }

    std::optional<custom_rules::ConstraintType> custom_rules::constraint_type(std::string_view spelling) noexcept {
        for (const auto& entry : type_table) {
            if (entry.spelling == spelling) {
                return entry.type;
            }
        }
        for (const auto& [name, type] : deprecated_spellings) {
            if (name == spelling) {
                return type;
            }
        }
        return std::nullopt;
    }

    bool custom_rules::is_numeric(custom_rules::ConstraintType type) noexcept {
        return info(type).intended != NONE;
    }

    custom_rules::ValueClauses custom_rules::intended_value_clauses(custom_rules::ConstraintType type) noexcept {
        return info(type).intended;
    }

    custom_rules::QuantityKind custom_rules::quantity_kind(custom_rules::ConstraintType type) noexcept {
        return info(type).kind;
    }

    custom_rules::Arity custom_rules::arity(custom_rules::ConstraintType type) noexcept {
        return info(type).arity;
    }

    std::string_view custom_rules::to_string(custom_rules::ZoneConnection value) noexcept {
        return spelling_of(zone_connections, value);
    }

    std::string_view custom_rules::to_string(custom_rules::ItemKind value) noexcept {
        return spelling_of(item_kinds, value);
    }

    std::string_view custom_rules::to_string(custom_rules::Severity value) noexcept {
        return spelling_of(severities, value);
    }

    std::vector<const custom_rules::Rule*> CustomRules::rules() const {
        std::vector<const custom_rules::Rule*> out;
        for (const auto& item : items) {
            if (const auto* rule = std::get_if<custom_rules::Rule>(&item)) {
                out.push_back(rule);
            }
        }
        return out;
    }

    CustomRules CustomRules::make_new() {
        return CustomRules{};
    }

    // --- binding -------------------------------------------------------------------

    namespace detail::dru {

        namespace {

            using sexpr::Atom;
            using sexpr::List;
            using sexpr::Node;
            using sx::describe;
            using sx::where;

            class Binder {
            public:
                Binder(ParseContext& pc, std::string_view source) : pc_(pc), bind_(pc), source_(source) {
                    line_starts_.push_back(0);
                    for (std::size_t i = 0; i < source_.size(); ++i) {
                        if (source_[i] == '\n') {
                            line_starts_.push_back(i + 1);
                        }
                    }
                }

                std::optional<CustomRules> document(const std::vector<Node>& nodes) {
                    CustomRules out;
                    bool have_version = false;
                    bool version_misplaced_reported = false;
                    std::size_t rule_index = 0;
                    for (const auto& node : nodes) {
                        if (pc_.failed()) {
                            return std::nullopt;
                        }
                        if (node.is_comment()) {
                            if (have_version || rule_index > 0) {
                                out.items.push_back(kept_as<custom_rules::Item>(node));
                            } else {
                                out.leading_comments.push_back(Comment{node.comment().text});
                            }
                            continue;
                        }
                        if (!node.is_list()) {
                            report(ErrorCode::InvalidSyntax, where("(document root)", node.position()), "top-level " + describe(node) + " is not a list");
                            out.items.push_back(kept_as<custom_rules::Item>(node));
                            continue;
                        }
                        const List& list = node.list();
                        if (list.head == "version") {
                            if (have_version || rule_index > 0) {
                                report(ErrorCode::InvalidValue, where("version", list.position),
                                       have_version ? "the document has more than one (version ...) list"
                                                    : "(version ...) must be the first list of the document");
                                out.items.push_back(kept_as<custom_rules::Item>(node));
                                continue;
                            }
                            have_version = true;
                            if (const auto v = sx::single_integer(bind_, list, where("version", list.position))) {
                                out.version = *v;
                            }
                            continue;
                        }
                        if (list.head == "rule") {
                            const std::string path = "rule[" + std::to_string(rule_index++) + "]";
                            if (!have_version && !version_misplaced_reported) {
                                report(ErrorCode::MissingRequiredField, where(path, list.position), "(version ...) must come before the first rule");
                                version_misplaced_reported = true;
                            }
                            if (auto variables = text_variables(list); !variables.empty()) {
                                out.items.emplace_back(custom_rules::UnexpandedRule{unrecognized(Node(list)), std::move(variables)});
                            } else if (auto rule = this->rule(list, path)) {
                                out.items.emplace_back(std::move(*rule));
                            } else {
                                out.items.push_back(kept_as<custom_rules::Item>(node));  // kept verbatim (lenient)
                            }
                            continue;
                        }
                        report(ErrorCode::InvalidValue, where("(document root)", list.position),
                               (list.head.empty() ? std::string("a list without a keyword") : "unknown top-level form (" + list.head + " ...)") +
                                   "; expected (version ...) or (rule ...)");
                        out.items.push_back(kept_as<custom_rules::Item>(node));
                    }
                    if (!have_version && rule_index == 0) {
                        report(ErrorCode::MissingRequiredField, "(document root)", "the (version ...) list is missing");
                    }
                    if (pc_.failed()) {
                        return std::nullopt;
                    }
                    return out;
                }

            private:
                void report(ErrorCode code, const std::string& path, const std::string& detail) { pc_.report(code, path, detail); }

                /// A keyword atom from `table`; quoted only where `quotable`.
                template <class E, std::size_t N>
                std::optional<E> keyword(const Node& n, const std::string& path, const std::array<std::pair<std::string_view, E>, N>& table, bool quotable) {
                    if (!n.is_atom() || (n.atom().quoted && !quotable)) {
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
                        if (l.args[i].is_comment()) {
                            comments.push_back(keep(l.args[i]));
                        } else {
                            out.push_back(&l.args[i]);
                        }
                    }
                    return out;
                }

                /// `(HEAD ATOM)`: exactly one atom (comments go to `comments`).
                std::optional<std::string> single_atom(const List& l, const std::string& path, Extra& comments) {
                    const auto args = arguments(l, 0, comments);
                    if (args.size() != 1) {
                        report(ErrorCode::InvalidDimensions, where(path, l.position),
                               "(" + l.head + " ...) takes one value, found " + std::to_string(args.size()));
                        return std::nullopt;
                    }
                    if (!args[0]->is_atom()) {
                        report(ErrorCode::TypeMismatch, where(path, args[0]->position()), "expected a value, found " + describe(*args[0]));
                        return std::nullopt;
                    }
                    return args[0]->atom().value;
                }

                std::optional<custom_rules::Rule> rule(const List& l, const std::string& path) {
                    custom_rules::Rule out;
                    bool ok = true;  // false: the rule cannot be typed and is kept verbatim
                    if (l.args.empty() || !l.args[0].is_atom()) {
                        report(ErrorCode::MissingRequiredField, where(path, l.position), "the rule has no name");
                        return std::nullopt;
                    }
                    out.name = l.args[0].atom().value;
                    std::optional<custom_rules::ExpressionInfo> condition_info;
                    sexpr::Position condition_position;
                    std::vector<const Node*> constraint_nodes;
                    std::vector<Comment> pending;  // comments awaiting the next clause
                    for (std::size_t i = 1; i < l.args.size() && !pc_.failed(); ++i) {
                        const Node& arg = l.args[i];
                        if (arg.is_comment()) {
                            pending.push_back(Comment{arg.comment().text});
                            continue;
                        }
                        if (!arg.is_list() || arg.list().head != "constraint") {
                            for (auto& c : pending) {
                                out.extra.emplace_back(std::move(c));
                            }
                            pending.clear();
                        }
                        if (!arg.is_list()) {
                            report(ErrorCode::InvalidValue, where(path, arg.position()), "unexpected " + describe(arg) + " in a rule");
                            out.extra.push_back(keep(arg));
                            continue;
                        }
                        const List& clause = arg.list();
                        const std::string clause_path = path + "/" + clause.head;
                        if (clause.head == "condition") {
                            // Repeated conditions are accepted; the last one applies.
                            auto text = single_atom(clause, clause_path, out.extra);
                            if (!text) {
                                ok = false;
                                continue;
                            }
                            auto checked = custom_rules::check_expression(*text);
                            if (!checked) {
                                report(ErrorCode::InvalidValue, where(clause_path, clause.position),
                                       "invalid condition \"" + *text + "\": " + checked.error().message);
                                ok = false;
                                continue;
                            }
                            condition_info = *checked;
                            condition_position = clause.position;
                            out.condition = std::move(*text);
                        } else if (clause.head == "layer") {
                            if (out.layer) {
                                report(ErrorCode::DuplicateEntry, where(clause_path, clause.position), "the rule has more than one layer clause");
                                ok = false;
                                continue;
                            }
                            out.layer = layer(clause, clause_path, out.extra);
                            ok = ok && out.layer.has_value();
                        } else if (clause.head == "severity") {
                            if (out.severity) {
                                report(ErrorCode::DuplicateEntry, where(clause_path, clause.position), "the rule has more than one severity clause");
                                ok = false;
                                continue;
                            }
                            const auto args = arguments(clause, 0, out.extra);
                            if (args.size() != 1) {
                                report(ErrorCode::InvalidDimensions, where(clause_path, clause.position),
                                       "(severity ...) takes one of error, warning, ignore or exclusion");
                                ok = false;
                                continue;
                            }
                            out.severity = keyword(*args[0], clause_path, severities, false);
                            ok = ok && out.severity.has_value();
                        } else if (clause.head == "constraint") {
                            const std::string constraint_path = path + "/constraint[" + std::to_string(constraint_nodes.size()) + "]";
                            auto c = constraint(clause, constraint_path);
                            if (c && std::ranges::any_of(out.constraints, [&](const custom_rules::Constraint& e) { return e.type == c->type; })) {
                                report(ErrorCode::DuplicateEntry, where(constraint_path, clause.position),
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
                            c->leading_comments = std::move(pending);
                            pending.clear();
                            out.constraints.push_back(std::move(*c));
                            constraint_nodes.push_back(&arg);
                        } else {
                            report(ErrorCode::InvalidValue, where(clause_path, clause.position), "unknown rule clause (" + clause.head + " ...)");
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
                    if (condition_info && (condition_info->refers_to_b || condition_info->refers_to_ab)) {
                        for (std::size_t i = 0; i < out.constraints.size();) {
                            const Type type = out.constraints[i].type;
                            const custom_rules::Arity arity = info(type).arity;
                            const bool names_b = condition_info->refers_to_b;
                            if (arity == custom_rules::Arity::Pair || (!names_b && arity == custom_rules::Arity::SingleItemAllowingAB)) {
                                ++i;
                                continue;
                            }
                            report(ErrorCode::InvalidValue, where(path + "/condition", condition_position),
                                   std::string("the condition refers to ") + (names_b ? "B" : "AB") + ", but the " + std::string(to_string(type)) +
                                       " constraint tests a single item");
                            for (auto& c : out.constraints[i].leading_comments) {
                                out.extra.emplace_back(std::move(c));
                            }
                            out.extra.push_back(keep(*constraint_nodes[i]));
                            out.constraints.erase(out.constraints.begin() + static_cast<std::ptrdiff_t>(i));
                            constraint_nodes.erase(constraint_nodes.begin() + static_cast<std::ptrdiff_t>(i));
                        }
                    }
                    return out;
                }

                std::optional<custom_rules::LayerSelector> layer(const List& l, const std::string& path, Extra& comments) {
                    const auto args = arguments(l, 0, comments);
                    if (args.size() != 1 || !args[0]->is_atom()) {
                        report(ErrorCode::InvalidDimensions, where(path, l.position), "(layer ...) takes one layer: outer, inner or a layer name");
                        return std::nullopt;
                    }
                    const Atom& a = args[0]->atom();
                    if (!a.quoted && a.value == "outer") {
                        return custom_rules::LayerSelector{custom_rules::LayerKind::Outer, {}};
                    }
                    if (!a.quoted && a.value == "inner") {
                        return custom_rules::LayerSelector{custom_rules::LayerKind::Inner, {}};
                    }
                    if (a.value.empty()) {
                        report(ErrorCode::InvalidValue, where(path, a.position), "the layer name is empty");
                        return std::nullopt;
                    }
                    return custom_rules::LayerSelector{custom_rules::LayerKind::Named, a.value};
                }

                std::optional<custom_rules::Constraint> constraint(const List& l, const std::string& path) {
                    custom_rules::Constraint out;
                    if (l.args.empty() || !l.args[0].is_atom()) {
                        report(ErrorCode::MissingRequiredField, where(path, l.position), "the constraint has no type");
                        return std::nullopt;
                    }
                    const Atom& type_atom = l.args[0].atom();
                    if (type_atom.quoted) {
                        report(ErrorCode::TypeMismatch, where(path, type_atom.position),
                               "expected an unquoted keyword, found the string \"" + type_atom.value + "\"");
                        return std::nullopt;
                    }
                    const auto type = custom_rules::constraint_type(type_atom.value);
                    if (!type) {
                        report(ErrorCode::InvalidValue, where(path, type_atom.position), "unknown constraint type \"" + type_atom.value + "\"");
                        return std::nullopt;
                    }
                    out.type = *type;
                    const std::string tpath = path + " " + std::string(to_string(*type));
                    const auto args = arguments(l, 1, out.extra);
                    bool ok = false;
                    switch (*type) {
                        case Type::MinResolvedSpokes:
                            ok = resolved_spokes(l, args, tpath, out);
                            break;
                        case Type::ZoneConnection:
                            if (args.size() != 1) {
                                report(ErrorCode::InvalidDimensions, where(tpath, l.position), "zone_connection takes one of solid, thermal_reliefs or none");
                                break;
                            }
                            out.zone_connection = keyword(*args[0], tpath, zone_connections, true);
                            ok = out.zone_connection.has_value();
                            break;
                        case Type::Disallow:
                            if (args.empty()) {
                                report(ErrorCode::InvalidDimensions, where(tpath, l.position), "disallow needs at least one item kind");
                                break;
                            }
                            ok = true;
                            for (const Node* a : args) {
                                const auto kind = keyword(*a, tpath, item_kinds, true);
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
                            ok = return_path(args, tpath, out);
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

                bool numeric(const std::vector<const Node*>& args, const std::string& path, custom_rules::Constraint& out) {
                    for (const Node* a : args) {
                        if (!a->is_list()) {
                            report(ErrorCode::InvalidValue, where(path, a->position()), "expected (min ...), (opt ...) or (max ...), found " + describe(*a));
                            return false;
                        }
                        const List& clause = a->list();
                        const std::string clause_path = path + "/" + clause.head;
                        if (clause.head == "within_diff_pairs") {
                            if (out.type != Type::Skew) {
                                report(ErrorCode::InvalidValue, where(clause_path, clause.position), "only skew takes (within_diff_pairs)");
                                return false;
                            }
                            if (out.within_diff_pairs) {
                                report(ErrorCode::DuplicateEntry, where(clause_path, clause.position), "(within_diff_pairs) appears more than once");
                                return false;
                            }
                            if (!arguments(clause, 0, out.extra).empty()) {
                                report(ErrorCode::InvalidDimensions, where(clause_path, clause.position), "(within_diff_pairs) takes no value");
                                return false;
                            }
                            out.within_diff_pairs = true;
                            continue;
                        }
                        std::optional<std::string>* slot = clause.head == "min"   ? &out.min
                                                           : clause.head == "opt" ? &out.opt
                                                           : clause.head == "max" ? &out.max
                                                                                  : nullptr;
                        if (slot == nullptr) {
                            report(ErrorCode::InvalidValue, where(clause_path, clause.position), "unknown value clause (" + clause.head + " ...)");
                            return false;
                        }
                        if (slot->has_value()) {
                            report(ErrorCode::DuplicateEntry, where(clause_path, clause.position), "(" + clause.head + " ...) appears more than once");
                            return false;
                        }
                        auto text = value_text(clause, clause_path, out.extra);
                        if (!text || !check_value(*text, clause, clause_path, out.type)) {
                            return false;
                        }
                        *slot = std::move(*text);
                    }
                    return true;
                }

                /// The expression of a value clause: its tokens with their original
                /// separating whitespace, nested lists becoming grouping parentheses.
                std::optional<std::string> value_text(const List& l, const std::string& path, Extra& comments) {
                    if (arguments(l, 0, comments).empty()) {
                        report(ErrorCode::MissingRequiredField, where(path, l.position), "(" + l.head + ") has no value");
                        return std::nullopt;
                    }
                    if (auto text = source_text(l)) {
                        return text;
                    }
                    // Without the source text, tokens are separated by single spaces.
                    std::string text;
                    join_tokens(l, text);
                    return text;
                }

                static void join_tokens(const List& l, std::string& out) {
                    for (const auto& a : l.args) {
                        if (a.is_comment()) {
                            continue;
                        }
                        if (!out.empty() && out.back() != '(') {
                            out.push_back(' ');
                        }
                        if (a.is_atom()) {
                            out += a.atom().value;
                            continue;
                        }
                        out.push_back('(');
                        out += a.list().head;
                        join_tokens(a.list(), out);
                        out.push_back(')');
                    }
                }

                /// The contents of the value list `l` taken from the source text, or
                /// std::nullopt when there is no source text for it.
                std::optional<std::string> source_text(const List& l) const {
                    const sexpr::Position at = l.position;
                    if (at.line == 0 || at.line > line_starts_.size()) {
                        return std::nullopt;
                    }
                    std::size_t i = line_starts_[at.line - 1] + at.column - 1;
                    if (i >= source_.size() || source_[i] != '(') {
                        return std::nullopt;
                    }
                    ++i;
                    std::string out;
                    std::string space;  // whitespace since the previous token
                    bool head = false;
                    bool line_start = false;
                    bool have_token = false;
                    int depth = 0;
                    const auto delimiter = [](char ch) {
                        return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '(' || ch == ')';
                    };
                    while (i < source_.size()) {
                        const char ch = source_[i];
                        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
                            line_start = line_start || ch == '\n';
                            space.push_back(ch);
                            ++i;
                            continue;
                        }
                        if (ch == '#' && line_start) {  // a comment line: its line break stays
                            while (i < source_.size() && source_[i] != '\n') {
                                ++i;
                            }
                            continue;
                        }
                        line_start = false;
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
                            while (j < source_.size() && source_[j] != '"') {
                                j += source_[j] == '\\' ? std::size_t{2} : std::size_t{1};
                            }
                            const auto decoded = sexpr::parse("(x " + std::string(source_.substr(i, j + 1 - i)) + ")", parse_options);
                            if (!decoded || decoded->size() != 1 || decoded->front().list().args.size() != 1) {
                                return std::nullopt;
                            }
                            token = decoded->front().list().args[0].atom().value;
                            i = j + 1;
                        } else {
                            const std::size_t start = i;
                            while (i < source_.size() && !delimiter(source_[i])) {
                                ++i;
                            }
                            token = std::string(source_.substr(start, i - start));
                        }
                        if (!head) {
                            head = true;  // min, opt or max
                        } else {
                            if (have_token) {
                                out += space;
                            }
                            out += token;
                            have_token = true;
                        }
                        space.clear();
                    }
                    return out;
                }

                bool check_value(const std::string& text, const List& l, const std::string& path, Type type) {
                    const auto value = custom_rules::check_value(type, text);
                    if (!value) {
                        report(ErrorCode::InvalidValue, where(path, l.position), "invalid value \"" + text + "\": " + value.error().message);
                        return false;
                    }
                    return true;
                }

                bool resolved_spokes(const List& l, const std::vector<const Node*>& args, const std::string& path, custom_rules::Constraint& out) {
                    if (args.size() != 1) {
                        report(ErrorCode::InvalidDimensions, where(path, l.position),
                               "min_resolved_spokes takes one number, found " + std::to_string(args.size()) + " values");
                        return false;
                    }
                    const Node& n = *args[0];
                    if (n.is_atom() && !n.atom().quoted && sexpr::is_integer(n.atom().value)) {
                        const auto v = sx::integer(bind_, n, path);
                        out.resolved_spokes = v;
                        return v.has_value();
                    }
                    // A number is converted to an integer (towards zero).
                    const auto v = sx::number(bind_, n, path);
                    if (!v) {
                        return false;
                    }
                    const double truncated = std::trunc(*v);
                    if (!(std::abs(truncated) < 9.2e18)) {
                        report(ErrorCode::OutOfRange, where(path, n.position()), "spoke count " + n.atom().value + " is too large");
                        return false;
                    }
                    out.resolved_spokes = static_cast<std::int64_t>(truncated);
                    return true;
                }

                bool assertion(const List& l, const std::vector<const Node*>& args, const std::string& path, custom_rules::Constraint& out) {
                    if (args.size() != 1 || !args[0]->is_atom()) {
                        report(ErrorCode::InvalidDimensions, where(path, l.position), "assertion takes one quoted expression");
                        return false;
                    }
                    const std::string& text = args[0]->atom().value;
                    const auto checked = custom_rules::check_expression(text);
                    if (!checked) {
                        report(ErrorCode::InvalidValue, where(path, args[0]->position()), "invalid assertion \"" + text + "\": " + checked.error().message);
                        return false;
                    }
                    if (checked->refers_to_b || checked->refers_to_ab) {
                        report(ErrorCode::InvalidValue, where(path, args[0]->position()), "an assertion tests a single item and cannot refer to B or AB");
                        return false;
                    }
                    out.expression = text;
                    return true;
                }

                bool return_path(const std::vector<const Node*>& args, const std::string& path, custom_rules::Constraint& out) {
                    for (const Node* a : args) {
                        if (!a->is_list()) {
                            report(ErrorCode::InvalidValue, where(path, a->position()), "expected (layer ...) or (net ...), found " + describe(*a));
                            return false;
                        }
                        const List& clause = a->list();
                        const std::string clause_path = path + "/" + clause.head;
                        std::optional<std::string>* slot = clause.head == "layer" ? &out.layer : clause.head == "net" ? &out.net : nullptr;
                        if (slot == nullptr) {
                            out.extra.push_back(keep(*a));  // an undocumented option: skipped
                            continue;
                        }
                        if (slot->has_value()) {
                            report(ErrorCode::DuplicateEntry, where(clause_path, clause.position), "(" + clause.head + " ...) appears more than once");
                            return false;
                        }
                        auto v = single_atom(clause, clause_path, out.extra);
                        if (!v) {
                            return false;
                        }
                        if (v->empty()) {
                            report(ErrorCode::InvalidValue, where(clause_path, clause.position), "the " + clause.head + " name is empty");
                            return false;
                        }
                        *slot = std::move(v);
                    }
                    return true;
                }

                /// The project text variables a rule uses, in order of first use.
                static std::vector<std::string> text_variables(const List& l) {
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
                            if (a.is_atom()) {
                                scan(a.atom().value);
                            } else if (a.is_list()) {
                                self(self, a.list());
                            }
                        }
                    };
                    walk(walk, l);
                    return out;
                }

                ParseContext& pc_;
                sx::BindContext bind_;
                std::string_view source_;
                std::vector<std::size_t> line_starts_;
            };

        }  // namespace

        std::optional<CustomRules> bind_custom_rules(ParseContext& pc, const std::vector<sexpr::Node>& document, std::string_view source) {
            return Binder(pc, source).document(document);
        }

        std::string expand_text_variables(ParseContext& pc, std::string_view text, const std::map<std::string, std::string>& variables) {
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

}  // namespace kicad
