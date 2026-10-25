// Reading custom design-rules documents (.kicad_dru) into the model, and the
// vocabulary of the format.
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "detail/custom_rules.hpp"
#include "detail/sexpr_bind.hpp"

namespace kicad {

// --- vocabulary ----------------------------------------------------------------

namespace {

using Type = DrcConstraintType;

struct TypeInfo {
    Type type;
    std::string_view spelling;
    DrcValueClauses intended; ///< All false: not a numeric constraint.
    DrcQuantityKind kind = DrcQuantityKind::Length;
    /// The constraint tests one item, so its rule's condition may not name B.
    bool single_item = false;
};

constexpr DrcValueClauses MIN{true, false, false};
constexpr DrcValueClauses OPT{false, true, false};
constexpr DrcValueClauses MAX{false, false, true};
constexpr DrcValueClauses MIN_MAX{true, false, true};
constexpr DrcValueClauses ALL{true, true, true};
constexpr DrcValueClauses NONE{};

constexpr auto L = DrcQuantityKind::Length;
constexpr auto U = DrcQuantityKind::Unitless;

constexpr std::array<TypeInfo, 40> type_table = {{
    {Type::AnnularWidth, "annular_width", MIN_MAX, L, true},
    {Type::Clearance, "clearance", MIN, L, false},
    {Type::Creepage, "creepage", MIN, L, false},
    {Type::ConnectionWidth, "connection_width", MIN, L, false},
    {Type::CourtyardClearance, "courtyard_clearance", MIN, L, false},
    {Type::DiffPairGap, "diff_pair_gap", ALL, L, false},
    {Type::DiffPairUncoupled, "diff_pair_uncoupled", MAX, L, false},
    {Type::EdgeClearance, "edge_clearance", MIN, L, false},
    {Type::HoleClearance, "hole_clearance", MIN, L, false},
    {Type::HoleSize, "hole_size", ALL, L, true},
    {Type::HoleToHole, "hole_to_hole", MIN, L, false},
    {Type::HoleAspectRatio, "hole_aspect_ratio", MAX, U, true},
    {Type::Length, "length", ALL, L, true},
    {Type::NetChainLength, "net_chain_length", MIN_MAX, L, true},
    {Type::StubLength, "stub_length", MIN_MAX, L, true},
    {Type::MicroviaStackDepth, "microvia_stack_depth", MAX, U, true},
    {Type::PhysicalClearance, "physical_clearance", MIN, L, false},
    {Type::PhysicalHoleClearance, "physical_hole_clearance", MIN, L, false},
    {Type::SilkClearance, "silk_clearance", MIN, L, false},
    {Type::SolderMaskExpansion, "solder_mask_expansion", OPT, L, true},
    {Type::SolderMaskSliver, "solder_mask_sliver", MIN, L, false},
    {Type::SolderPasteAbsMargin, "solder_paste_abs_margin", OPT, L, true},
    {Type::SolderPasteRelMargin, "solder_paste_rel_margin", OPT, DrcQuantityKind::Other, true},
    {Type::TextHeight, "text_height", MIN_MAX, L, true},
    {Type::TextThickness, "text_thickness", MIN_MAX, L, true},
    {Type::ThermalReliefGap, "thermal_relief_gap", MIN, L, false},
    {Type::ThermalSpokeWidth, "thermal_spoke_width", OPT, L, false},
    {Type::TrackWidth, "track_width", ALL, L, true},
    {Type::TrackAngle, "track_angle", MIN_MAX, U, false},
    {Type::TrackSegmentLength, "track_segment_length", MIN_MAX, L, true},
    {Type::ViaCount, "via_count", MIN_MAX, U, true},
    {Type::ViaDiameter, "via_diameter", ALL, L, true},
    {Type::Skew, "skew", ALL, L, false},
    {Type::MinResolvedSpokes, "min_resolved_spokes", NONE, L, false},
    {Type::ZoneConnection, "zone_connection", NONE, L, false},
    {Type::Disallow, "disallow", NONE, L, false},
    {Type::ViaDangling, "via_dangling", NONE, L, true},
    {Type::BridgedMask, "bridged_mask", NONE, L, false},
    {Type::Assertion, "assertion", NONE, L, true},
    {Type::ReturnPath, "return_path", NONE, L, false},
}};

const TypeInfo& info(Type type) {
    for (const auto& entry : type_table) {
        if (entry.type == type) {
            return entry;
        }
    }
    return type_table.front(); // unreachable for valid enumerators
}

constexpr std::array<std::pair<std::string_view, Type>, 3> deprecated_spellings = {{
    {"mechanical_clearance", Type::PhysicalClearance},
    {"mechanical_hole_clearance", Type::PhysicalHoleClearance},
    {"hole", Type::HoleSize},
}};

constexpr std::array<std::pair<std::string_view, DrcZoneConnection>, 3> zone_connections = {{
    {"solid", DrcZoneConnection::Solid},
    {"thermal_reliefs", DrcZoneConnection::ThermalReliefs},
    {"none", DrcZoneConnection::None},
}};

constexpr std::array<std::pair<std::string_view, DrcItemKind>, 12> item_kinds = {{
    {"track", DrcItemKind::Track},
    {"via", DrcItemKind::Via},
    {"through_via", DrcItemKind::ThroughVia},
    {"blind_via", DrcItemKind::BlindVia},
    {"buried_via", DrcItemKind::BuriedVia},
    {"micro_via", DrcItemKind::MicroVia},
    {"pad", DrcItemKind::Pad},
    {"zone", DrcItemKind::Zone},
    {"text", DrcItemKind::Text},
    {"graphic", DrcItemKind::Graphic},
    {"hole", DrcItemKind::Hole},
    {"footprint", DrcItemKind::Footprint},
}};

constexpr std::array<std::pair<std::string_view, DrcSeverity>, 4> severities = {{
    {"error", DrcSeverity::Error},
    {"warning", DrcSeverity::Warning},
    {"ignore", DrcSeverity::Ignore},
    {"exclusion", DrcSeverity::Exclusion},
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

} // namespace

std::string_view to_string(DrcConstraintType type) noexcept { return info(type).spelling; }

std::optional<DrcConstraintType> drc_constraint_type(std::string_view spelling) noexcept {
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

bool is_numeric(DrcConstraintType type) noexcept { return info(type).intended != NONE; }

DrcValueClauses intended_value_clauses(DrcConstraintType type) noexcept { return info(type).intended; }

DrcQuantityKind quantity_kind(DrcConstraintType type) noexcept { return info(type).kind; }

std::string_view to_string(DrcZoneConnection value) noexcept { return spelling_of(zone_connections, value); }
std::string_view to_string(DrcItemKind value) noexcept { return spelling_of(item_kinds, value); }
std::string_view to_string(DrcSeverity value) noexcept { return spelling_of(severities, value); }

std::vector<const DrcRule*> CustomRules::rules() const {
    std::vector<const DrcRule*> out;
    for (const auto& item : items) {
        if (const auto* rule = std::get_if<DrcRule>(&item)) {
            out.push_back(rule);
        }
    }
    return out;
}

CustomRules CustomRules::make_new() { return CustomRules{}; }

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
    explicit Binder(ParseContext& pc) : pc_(pc), bind_(pc) {}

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
                    out.items.emplace_back(node);
                } else {
                    out.leading_comments.push_back(node.comment());
                }
                continue;
            }
            if (!node.is_list()) {
                report(ErrorCode::InvalidSyntax, where("(document root)", node.position()),
                       "top-level " + describe(node) + " is not a list");
                out.items.emplace_back(node);
                continue;
            }
            const List& list = node.list();
            if (list.head == "version") {
                if (have_version || rule_index > 0) {
                    report(ErrorCode::InvalidValue, where("version", list.position),
                           have_version ? "the document has more than one (version ...) list"
                                        : "(version ...) must be the first list of the document");
                    out.items.emplace_back(node);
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
                    report(ErrorCode::MissingRequiredField, where(path, list.position),
                           "(version ...) must come before the first rule");
                    version_misplaced_reported = true;
                }
                if (auto rule = this->rule(list, path)) {
                    out.items.emplace_back(std::move(*rule));
                } else {
                    out.items.emplace_back(node); // kept verbatim (lenient)
                }
                continue;
            }
            report(ErrorCode::InvalidValue, where("(document root)", list.position),
                   "unknown top-level form (" + list.head + " ...); expected (version ...) or (rule ...)");
            out.items.emplace_back(node);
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

    /// A keyword atom (quoted or not) from `table`.
    template <class E, std::size_t N>
    std::optional<E> keyword(const Node& n, const std::string& path,
                             const std::array<std::pair<std::string_view, E>, N>& table) {
        if (!n.is_atom()) {
            report(ErrorCode::TypeMismatch, where(path, n.position()), "expected a keyword, found " + describe(n));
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
        report(ErrorCode::InvalidValue, where(path, n.position()),
               "\"" + n.atom().value + "\" is not one of: " + allowed);
        return std::nullopt;
    }

    /// The non-comment arguments of `l`, from index `first`; comments go to
    /// `comments`.
    static std::vector<const Node*> arguments(const List& l, std::size_t first, Extra& comments) {
        std::vector<const Node*> out;
        for (std::size_t i = first; i < l.args.size(); ++i) {
            if (l.args[i].is_comment()) {
                comments.push_back(l.args[i]);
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
            report(ErrorCode::TypeMismatch, where(path, args[0]->position()),
                   "expected a value, found " + describe(*args[0]));
            return std::nullopt;
        }
        return args[0]->atom().value;
    }

    std::optional<DrcRule> rule(const List& l, const std::string& path) {
        DrcRule out;
        bool ok = true; // false: the rule cannot be typed and is kept verbatim
        if (l.args.empty() || !l.args[0].is_atom()) {
            report(ErrorCode::MissingRequiredField, where(path, l.position), "the rule has no name");
            return std::nullopt;
        }
        out.name = l.args[0].atom().value;
        std::optional<DrcExpressionInfo> condition_info;
        std::vector<const Node*> constraint_nodes;
        std::vector<sexpr::Comment> pending; // comments awaiting the next clause
        for (std::size_t i = 1; i < l.args.size() && !pc_.failed(); ++i) {
            const Node& arg = l.args[i];
            if (arg.is_comment()) {
                pending.push_back(arg.comment());
                continue;
            }
            if (!arg.is_list() || arg.list().head != "constraint") {
                for (auto& c : pending) {
                    out.extra.emplace_back(std::move(c));
                }
                pending.clear();
            }
            if (!arg.is_list()) {
                report(ErrorCode::InvalidValue, where(path, arg.position()),
                       "unexpected " + describe(arg) + " in a rule");
                out.extra.push_back(arg);
                continue;
            }
            const List& clause = arg.list();
            const std::string clause_path = path + "/" + clause.head;
            if (clause.head == "condition") {
                if (out.condition) {
                    report(ErrorCode::DuplicateEntry, where(clause_path, clause.position),
                           "the rule has more than one condition");
                    ok = false;
                    continue;
                }
                auto text = single_atom(clause, clause_path, out.extra);
                if (!text) {
                    ok = false;
                    continue;
                }
                auto checked = check_drc_expression(*text);
                if (!checked) {
                    report(ErrorCode::InvalidValue, where(clause_path, clause.position),
                           "invalid condition \"" + *text + "\": " + checked.error().message);
                    ok = false;
                    continue;
                }
                condition_info = *checked;
                out.condition = std::move(*text);
            } else if (clause.head == "layer") {
                if (out.layer) {
                    report(ErrorCode::DuplicateEntry, where(clause_path, clause.position),
                           "the rule has more than one layer clause");
                    ok = false;
                    continue;
                }
                out.layer = layer(clause, clause_path, out.extra);
                ok = ok && out.layer.has_value();
            } else if (clause.head == "severity") {
                if (out.severity) {
                    report(ErrorCode::DuplicateEntry, where(clause_path, clause.position),
                           "the rule has more than one severity clause");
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
                out.severity = keyword(*args[0], clause_path, severities);
                ok = ok && out.severity.has_value();
            } else if (clause.head == "constraint") {
                const std::string constraint_path = path + "/constraint[" + std::to_string(constraint_nodes.size()) + "]";
                auto c = constraint(clause, constraint_path);
                if (c && std::ranges::any_of(out.constraints,
                                             [&](const DrcConstraint& e) { return e.type == c->type; })) {
                    report(ErrorCode::DuplicateEntry, where(constraint_path, clause.position),
                           "the rule already has a " + std::string(to_string(c->type)) + " constraint");
                    c.reset();
                }
                if (!c) {
                    for (auto& comment : pending) {
                        out.extra.emplace_back(std::move(comment));
                    }
                    pending.clear();
                    out.extra.push_back(arg);
                    continue;
                }
                c->leading_comments = std::move(pending);
                pending.clear();
                out.constraints.push_back(std::move(*c));
                constraint_nodes.push_back(&arg);
            } else {
                report(ErrorCode::InvalidValue, where(clause_path, clause.position),
                       "unknown rule clause (" + clause.head + " ...)");
                out.extra.push_back(arg);
            }
        }
        for (auto& c : pending) {
            out.extra.emplace_back(std::move(c));
        }
        if (!ok) {
            return std::nullopt;
        }
        // A condition naming B cannot select the single item of a unary test.
        if (condition_info && condition_info->refers_to_b) {
            for (std::size_t i = 0; i < out.constraints.size();) {
                const Type type = out.constraints[i].type;
                if (!info(type).single_item) {
                    ++i;
                    continue;
                }
                report(ErrorCode::InvalidValue, where(path + "/condition", l.position),
                       "the condition refers to B, but the " + std::string(to_string(type)) +
                           " constraint tests a single item");
                for (auto& c : out.constraints[i].leading_comments) {
                    out.extra.emplace_back(std::move(c));
                }
                out.extra.push_back(*constraint_nodes[i]);
                out.constraints.erase(out.constraints.begin() + static_cast<std::ptrdiff_t>(i));
                constraint_nodes.erase(constraint_nodes.begin() + static_cast<std::ptrdiff_t>(i));
            }
        }
        return out;
    }

    std::optional<DrcLayerSelector> layer(const List& l, const std::string& path, Extra& comments) {
        const auto args = arguments(l, 0, comments);
        if (args.size() != 1 || !args[0]->is_atom()) {
            report(ErrorCode::InvalidDimensions, where(path, l.position),
                   "(layer ...) takes one layer: outer, inner or a layer name");
            return std::nullopt;
        }
        const Atom& a = args[0]->atom();
        if (!a.quoted && a.value == "outer") {
            return DrcLayerSelector{DrcLayerKind::Outer, {}};
        }
        if (!a.quoted && a.value == "inner") {
            return DrcLayerSelector{DrcLayerKind::Inner, {}};
        }
        if (a.value.empty()) {
            report(ErrorCode::InvalidValue, where(path, a.position), "the layer name is empty");
            return std::nullopt;
        }
        return DrcLayerSelector{DrcLayerKind::Named, a.value};
    }

    std::optional<DrcConstraint> constraint(const List& l, const std::string& path) {
        DrcConstraint out;
        if (l.args.empty() || !l.args[0].is_atom()) {
            report(ErrorCode::MissingRequiredField, where(path, l.position), "the constraint has no type");
            return std::nullopt;
        }
        const Atom& type_atom = l.args[0].atom();
        const auto type = drc_constraint_type(type_atom.value);
        if (!type) {
            report(ErrorCode::InvalidValue, where(path, type_atom.position),
                   "unknown constraint type \"" + type_atom.value + "\"");
            return std::nullopt;
        }
        out.type = *type;
        const std::string tpath = path + " " + std::string(to_string(*type));
        const auto args = arguments(l, 1, out.extra);
        bool ok = false;
        switch (*type) {
        case Type::MinResolvedSpokes: ok = resolved_spokes(l, args, tpath, out); break;
        case Type::ZoneConnection:
            if (args.size() != 1) {
                report(ErrorCode::InvalidDimensions, where(tpath, l.position),
                       "zone_connection takes one of solid, thermal_reliefs or none");
                break;
            }
            out.zone_connection = keyword(*args[0], tpath, zone_connections);
            ok = out.zone_connection.has_value();
            break;
        case Type::Disallow:
            if (args.empty()) {
                report(ErrorCode::InvalidDimensions, where(tpath, l.position), "disallow needs at least one item kind");
                break;
            }
            ok = true;
            for (const Node* a : args) {
                const auto kind = keyword(*a, tpath, item_kinds);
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
        case Type::Assertion: ok = assertion(l, args, tpath, out); break;
        case Type::ReturnPath: ok = return_path(args, tpath, out); break;
        default: ok = numeric(args, tpath, out); break;
        }
        if (!ok) {
            return std::nullopt;
        }
        return out;
    }

    bool numeric(const std::vector<const Node*>& args, const std::string& path, DrcConstraint& out) {
        for (const Node* a : args) {
            if (!a->is_list()) {
                report(ErrorCode::InvalidValue, where(path, a->position()),
                       "expected (min ...), (opt ...) or (max ...), found " + describe(*a));
                return false;
            }
            const List& clause = a->list();
            const std::string clause_path = path + "/" + clause.head;
            if (clause.head == "within_diff_pairs") {
                if (out.type != Type::Skew) {
                    report(ErrorCode::InvalidValue, where(clause_path, clause.position),
                           "only skew takes (within_diff_pairs)");
                    return false;
                }
                if (out.within_diff_pairs) {
                    report(ErrorCode::DuplicateEntry, where(clause_path, clause.position),
                           "(within_diff_pairs) appears more than once");
                    return false;
                }
                if (!arguments(clause, 0, out.extra).empty()) {
                    report(ErrorCode::InvalidDimensions, where(clause_path, clause.position),
                           "(within_diff_pairs) takes no value");
                    return false;
                }
                out.within_diff_pairs = true;
                continue;
            }
            Opt<std::string>* slot = clause.head == "min"   ? &out.min
                                     : clause.head == "opt" ? &out.opt
                                     : clause.head == "max" ? &out.max
                                                            : nullptr;
            if (slot == nullptr) {
                report(ErrorCode::InvalidValue, where(clause_path, clause.position),
                       "unknown value clause (" + clause.head + " ...)");
                return false;
            }
            if (slot->has_value()) {
                report(ErrorCode::DuplicateEntry, where(clause_path, clause.position),
                       "(" + clause.head + " ...) appears more than once");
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

    /// The expression of a value clause: its atoms, joined by spaces.
    std::optional<std::string> value_text(const List& l, const std::string& path, Extra& comments) {
        const auto args = arguments(l, 0, comments);
        if (args.empty()) {
            report(ErrorCode::MissingRequiredField, where(path, l.position), "(" + l.head + ") has no value");
            return std::nullopt;
        }
        std::string text;
        for (const Node* a : args) {
            if (!a->is_atom()) {
                report(ErrorCode::TypeMismatch, where(path, a->position()),
                       "a value expression cannot contain " + describe(*a) +
                           "; quote an expression that needs parentheses");
                return std::nullopt;
            }
            text += (text.empty() ? "" : " ") + a->atom().value;
        }
        return text;
    }

    bool check_value(const std::string& text, const List& l, const std::string& path, Type type) {
        const auto value = evaluate_drc_value(text);
        if (!value) {
            report(ErrorCode::InvalidValue, where(path, l.position),
                   "invalid value \"" + text + "\": " + value.error().message);
            return false;
        }
        if (*value && (*value)->length_power != 0 && info(type).kind == DrcQuantityKind::Unitless) {
            report(ErrorCode::InvalidValue, where(path, l.position),
                   "\"" + text + "\" is a length, but " + std::string(to_string(type)) + " is unitless");
            return false;
        }
        return true;
    }

    bool resolved_spokes(const List& l, const std::vector<const Node*>& args, const std::string& path,
                         DrcConstraint& out) {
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

    bool assertion(const List& l, const std::vector<const Node*>& args, const std::string& path, DrcConstraint& out) {
        if (args.size() != 1 || !args[0]->is_atom()) {
            report(ErrorCode::InvalidDimensions, where(path, l.position),
                   "assertion takes one quoted expression");
            return false;
        }
        const std::string& text = args[0]->atom().value;
        const auto checked = check_drc_expression(text);
        if (!checked) {
            report(ErrorCode::InvalidValue, where(path, args[0]->position()),
                   "invalid assertion \"" + text + "\": " + checked.error().message);
            return false;
        }
        if (text.find_first_not_of(" \t\r\n\f\v") == std::string::npos) {
            report(ErrorCode::InvalidValue, where(path, args[0]->position()), "the assertion is empty");
            return false;
        }
        if (checked->refers_to_b) {
            report(ErrorCode::InvalidValue, where(path, args[0]->position()),
                   "an assertion tests a single item and cannot refer to B");
            return false;
        }
        out.expression = text;
        return true;
    }

    bool return_path(const std::vector<const Node*>& args, const std::string& path, DrcConstraint& out) {
        for (const Node* a : args) {
            if (!a->is_list()) {
                report(ErrorCode::InvalidValue, where(path, a->position()),
                       "expected (layer ...) or (net ...), found " + describe(*a));
                return false;
            }
            const List& clause = a->list();
            const std::string clause_path = path + "/" + clause.head;
            Opt<std::string>* slot = clause.head == "layer" ? &out.layer : clause.head == "net" ? &out.net : nullptr;
            if (slot == nullptr) {
                out.extra.push_back(*a); // an undocumented option: skipped
                continue;
            }
            if (slot->has_value()) {
                report(ErrorCode::DuplicateEntry, where(clause_path, clause.position),
                       "(" + clause.head + " ...) appears more than once");
                return false;
            }
            auto v = single_atom(clause, clause_path, out.extra);
            if (!v) {
                return false;
            }
            if (v->empty()) {
                report(ErrorCode::InvalidValue, where(clause_path, clause.position),
                       "the " + clause.head + " name is empty");
                return false;
            }
            *slot = std::move(v);
        }
        return true;
    }

    ParseContext& pc_;
    sx::BindContext bind_;
};

} // namespace

std::optional<CustomRules> bind_custom_rules(ParseContext& pc, const std::vector<sexpr::Node>& document) {
    return Binder(pc).document(document);
}

} // namespace detail::dru

} // namespace kicad
