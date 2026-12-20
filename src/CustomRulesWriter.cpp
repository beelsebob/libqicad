/// @file
/// Encoding the CustomRules model as a .kicad_dru S-expression document.
#include <array>
#include <string>
#include <utility>
#include <vector>

#include "Detail/CustomRules.hpp"
#include "Detail/Unrecognized.hpp"

namespace qicad::detail::dru {

    namespace {

        using sexpr::Atom;
        using sexpr::List;
        using sexpr::Node;

        bool isBlank(const std::string& text) {
            return text.find_first_not_of(" \t\r\n\f\v") == std::string::npos;
        }

        /// A value expression is written as an atom when it is one ("0.2mm"), and
        /// quoted otherwise ("1.5mm + 2mm").
        Atom valueAtom(const std::string& text) {
            const bool atom = !text.empty() && text.front() != '"' && text.front() != '#' && text.find_first_of(" \t\r\n()") == std::string::npos;
            return atom ? Atom::symbol(text) : Atom::string(text);
        }

        /// Makes S-expressions of custom rules.
        class Encoder {
        public:
            explicit Encoder(std::vector<Error>& violations) : _violations(violations) {}

            Result<std::vector<Node>> document(const CustomRules& rules, std::int64_t version) {
                std::vector<Node> out;
                for (const auto& c : rules.leadingComments()) {
                    out.push_back(nodeOf(c));
                }
                out.emplace_back(List("version").integer(version));
                std::size_t index = 0;
                for (const auto& item : rules.items()) {
                    if (isKept(item)) {
                        const Node node = nodeOf(item);
                        out.push_back(node);
                        if (node.isList() && node.list().head == "rule") {
                            ++index;
                        }
                        continue;
                    }
                    if (const auto* unexpanded = qicad::getIf<customRules::UnexpandedRuleItem>(&item)) {
                        if (!nodeOf(unexpanded->rule).isList() || unexpanded->rule.name() != "rule") {
                            return std::unexpected(Error{
                                ErrorCode::InvalidValue, "rule[" + std::to_string(index) +
                                                             "]: an unexpanded rule must be a "
                                                             "(rule ...) list"});
                        }
                        out.push_back(nodeOf(unexpanded->rule));
                        ++index;
                        continue;
                    }
                    auto rule = this->rule(qicad::get<customRules::RuleItem>(item), "rule[" + std::to_string(index++) + "]");
                    if (!rule) {
                        return std::unexpected(rule.error());
                    }
                    out.emplace_back(std::move(*rule));
                }
                for (const auto& c : rules.trailingComments()) {
                    out.push_back(nodeOf(c));
                }
                return out;
            }

        private:
            void violation(const std::string& path, const std::string& detail) { _violations.push_back(Error{ErrorCode::InvalidValue, path + ": " + detail}); }

            Result<List> rule(const customRules::RuleItem& rule, const std::string& path) {
                List out("rule");
                out.string(rule.name);
                if (rule.layer) {
                    List layer("layer");
                    switch (rule.layer->kind) {
                        case customRules::LayerKind::Outer:
                            layer.symbol("outer");
                            break;
                        case customRules::LayerKind::Inner:
                            layer.symbol("inner");
                            break;
                        case customRules::LayerKind::Named:
                            layer.string(rule.layer->name);
                            break;
                    }
                    out.add(std::move(layer));
                }
                if (rule.condition && !isBlank(*rule.condition)) {
                    out.add(List("condition").string(*rule.condition));
                }
                for (std::size_t i = 0; i < rule.constraints.size(); ++i) {
                    auto c = constraint(rule.constraints[i], path + "/constraint[" + std::to_string(i) + "]");
                    if (!c) {
                        return std::unexpected(c.error());
                    }
                    for (const auto& comment : rule.constraints[i].leadingComments) {
                        out.add(nodeOf(comment));
                    }
                    out.add(std::move(*c));
                }
                if (rule.severity) {
                    out.add(List("severity").symbol(std::string(to_string(*rule.severity))));
                }
                for (const auto& n : rule.extra) {
                    out.add(nodeOf(n));
                }
                return out;
            }

            Result<List> constraint(const customRules::Constraint& c, const std::string& path) {
                const std::string type(c.spelledTextThickness && c.type == customRules::ConstraintType::LineWidth ? "text_thickness" : to_string(c.type));
                if (type.empty()) {
                    return std::unexpected(Error{ErrorCode::InvalidValue, path + ": the constraint type has no spelling"});
                }
                const std::string tpath = path + " " + type;
                List out("constraint");
                out.symbol(type);
                const bool numeric = customRules::isNumeric(c.type);
                unused(tpath, "min, opt and max", !numeric && (c.min || c.opt || c.max));
                unused(tpath, "within_diff_pairs", c.type != customRules::ConstraintType::Skew && c.withinDifferentialPairs);
                unused(tpath, "resolved_spokes", c.type != customRules::ConstraintType::MinResolvedSpokes && c.resolvedSpokes);
                unused(tpath, "zone_connection", c.type != customRules::ConstraintType::ZoneConnection && c.zoneConnection);
                unused(tpath, "disallow", c.type != customRules::ConstraintType::Disallow && !c.disallow.empty());
                unused(tpath, "the text_thickness spelling", c.type != customRules::ConstraintType::LineWidth && c.spelledTextThickness);
                unused(tpath, "expression", c.type != customRules::ConstraintType::Assertion && c.expression);
                unused(tpath, "layer and net", c.type != customRules::ConstraintType::ReturnPath && (c.layer || c.net));

                if (numeric) {
                    const std::array<std::pair<const char*, const std::optional<std::string>*>, 3> values = {
                        {{"min", &c.min}, {"opt", &c.opt}, {"max", &c.max}}};
                    for (const auto& [name, value] : values) {
                        if (!*value) {
                            continue;
                        }
                        // A portable writer gives every operand of a general-evaluator
                        // value an explicit unit (solder_paste_rel_margin included),
                        // and does not rely on the `-1` loophole.
                        const auto kind = customRules::quantityKind(c.type);
                        const auto info = customRules::analyzeValue(**value);
                        if (info && kind != customRules::QuantityKind::Unitless && kind != customRules::QuantityKind::Angle &&
                            (info->infersUnits || (info->numeric && info->dimension == customRules::Dimension::None))) {
                            violation(tpath + "/" + name, c.type == customRules::ConstraintType::SolderPasteRelativeMargin
                                                              ? "\"" + **value +
                                                                    "\": a relative paste margin cannot be written portably (no "
                                                                    "unit means a relative ratio); write leniently to keep it "
                                                                    "unchanged"
                                                              : "\"" + **value +
                                                                    "\" has a number without a unit; give every dimensional "
                                                                    "operand an explicit unit");
                        }
                        out.add(List(name).add(valueAtom(**value)));
                    }
                    if (c.withinDifferentialPairs) {
                        out.add(List("within_diff_pairs"));
                    }
                }
                switch (c.type) {
                    case customRules::ConstraintType::MinResolvedSpokes:
                        if (!c.resolvedSpokes) {
                            return std::unexpected(Error{ErrorCode::MissingRequiredField, tpath + ": the spoke count is missing"});
                        }
                        if (*c.resolvedSpokes < 0) {
                            violation(tpath, "the spoke count " + std::to_string(*c.resolvedSpokes) + " is negative");
                        }
                        out.integer(*c.resolvedSpokes);
                        break;
                    case customRules::ConstraintType::ZoneConnection:
                        if (!c.zoneConnection) {
                            return std::unexpected(Error{ErrorCode::MissingRequiredField, tpath + ": the connection style is missing"});
                        }
                        out.symbol(std::string(to_string(*c.zoneConnection)));
                        break;
                    case customRules::ConstraintType::Disallow:
                        for (const auto kind : c.disallow) {
                            out.symbol(std::string(to_string(kind)));
                        }
                        break;
                    case customRules::ConstraintType::Assertion:
                        if (!c.expression) {
                            return std::unexpected(Error{ErrorCode::MissingRequiredField, tpath + ": the expression is missing"});
                        }
                        out.string(*c.expression);
                        break;
                    case customRules::ConstraintType::ReturnPath:
                        if (c.layer) {
                            out.add(List("layer").string(*c.layer));
                        } else {
                            violation(tpath, "a return path needs a reference layer");
                        }
                        if (c.net) {
                            out.add(List("net").string(*c.net));
                        }
                        for (const auto& n : c.extra) {
                            if (const auto* u = qicad::getIf<Unrecognized>(&n); u && nodeOf(*u).isList()) {
                                violation(tpath, "(" + u->name() + " ...) is not a documented return_path option");
                            }
                        }
                        break;
                    default:
                        break;
                }
                for (const auto& n : c.extra) {
                    out.add(nodeOf(n));
                }
                return out;
            }

            void unused(const std::string& path, const std::string& members, bool present) {
                if (present) {
                    violation(path, members + " cannot be used by this constraint type and are not written");
                }
            }

            std::vector<Error>& _violations;
        };

    }  // namespace

    Result<std::vector<sexpr::Node>> encodeCustomRules(const CustomRules& rules, std::int64_t version, std::vector<Error>& violations) {
        return Encoder(violations).document(rules, version);
    }

}  // namespace qicad::detail::dru
