// Encoding the CustomRules model as a .kicad_dru S-expression document.
#include <array>
#include <string>
#include <utility>
#include <vector>

#include "detail/custom_rules.hpp"
#include "detail/unrecognized.hpp"

namespace kicad::detail::dru {

    namespace {

        using sexpr::Atom;
        using sexpr::List;
        using sexpr::Node;

        bool is_blank(const std::string& text) {
            return text.find_first_not_of(" \t\r\n\f\v") == std::string::npos;
        }

        /// A value expression is written as an atom when it is one ("0.2mm"), and
        /// quoted otherwise ("1.5mm + 2mm").
        Atom value_atom(const std::string& text) {
            const bool atom = !text.empty() && text.front() != '"' && text.front() != '#' && text.find_first_of(" \t\r\n()") == std::string::npos;
            return atom ? Atom::symbol(text) : Atom::string(text);
        }

        class Encoder {
        public:
            explicit Encoder(std::vector<Error>& violations) : violations_(violations) {}

            Result<std::vector<Node>> document(const CustomRules& rules) {
                std::vector<Node> out;
                for (const auto& c : rules.leading_comments()) {
                    out.push_back(node_of(c));
                }
                out.emplace_back(List("version").integer(custom_rules::versions::current));
                std::size_t index = 0;
                for (const auto& item : rules.items()) {
                    if (is_kept(item)) {
                        const Node node = node_of(item);
                        out.push_back(node);
                        if (node.is_list() && node.list().head == "rule") {
                            ++index;
                        }
                        continue;
                    }
                    if (const auto* unexpanded = std::get_if<custom_rules::UnexpandedRule>(&item)) {
                        if (!node_of(unexpanded->rule).is_list() || unexpanded->rule.name() != "rule") {
                            return std::unexpected(Error{
                                ErrorCode::InvalidValue, "rule[" + std::to_string(index) +
                                                             "]: an unexpanded rule must be a "
                                                             "(rule ...) list"});
                        }
                        out.push_back(node_of(unexpanded->rule));
                        ++index;
                        continue;
                    }
                    auto rule = this->rule(std::get<custom_rules::Rule>(item), "rule[" + std::to_string(index++) + "]");
                    if (!rule) {
                        return std::unexpected(rule.error());
                    }
                    out.emplace_back(std::move(*rule));
                }
                return out;
            }

        private:
            void violation(const std::string& path, const std::string& detail) { violations_.push_back(Error{ErrorCode::InvalidValue, path + ": " + detail}); }

            Result<List> rule(const custom_rules::Rule& rule, const std::string& path) {
                List out("rule");
                out.string(rule.name);
                if (rule.layer) {
                    List layer("layer");
                    switch (rule.layer->kind) {
                        case custom_rules::LayerKind::Outer:
                            layer.symbol("outer");
                            break;
                        case custom_rules::LayerKind::Inner:
                            layer.symbol("inner");
                            break;
                        case custom_rules::LayerKind::Named:
                            layer.string(rule.layer->name);
                            break;
                    }
                    out.add(std::move(layer));
                }
                if (rule.condition && !is_blank(*rule.condition)) {
                    out.add(List("condition").string(*rule.condition));
                }
                for (std::size_t i = 0; i < rule.constraints.size(); ++i) {
                    auto c = constraint(rule.constraints[i], path + "/constraint[" + std::to_string(i) + "]");
                    if (!c) {
                        return std::unexpected(c.error());
                    }
                    for (const auto& comment : rule.constraints[i].leading_comments) {
                        out.add(node_of(comment));
                    }
                    out.add(std::move(*c));
                }
                if (rule.severity) {
                    out.add(List("severity").symbol(std::string(to_string(*rule.severity))));
                }
                for (const auto& n : rule.extra) {
                    out.add(node_of(n));
                }
                return out;
            }

            Result<List> constraint(const custom_rules::Constraint& c, const std::string& path) {
                const std::string type(to_string(c.type));
                if (type.empty()) {
                    return std::unexpected(Error{ErrorCode::InvalidValue, path + ": the constraint type has no spelling"});
                }
                const std::string tpath = path + " " + type;
                List out("constraint");
                out.symbol(type);
                const bool numeric = custom_rules::is_numeric(c.type);
                unused(tpath, "min, opt and max", !numeric && (c.min || c.opt || c.max));
                unused(tpath, "within_diff_pairs", c.type != custom_rules::ConstraintType::Skew && c.within_diff_pairs);
                unused(tpath, "resolved_spokes", c.type != custom_rules::ConstraintType::MinResolvedSpokes && c.resolved_spokes);
                unused(tpath, "zone_connection", c.type != custom_rules::ConstraintType::ZoneConnection && c.zone_connection);
                unused(tpath, "disallow", c.type != custom_rules::ConstraintType::Disallow && !c.disallow.empty());
                unused(tpath, "expression", c.type != custom_rules::ConstraintType::Assertion && c.expression);
                unused(tpath, "layer and net", c.type != custom_rules::ConstraintType::ReturnPath && (c.layer || c.net));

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
                        const auto kind = custom_rules::quantity_kind(c.type);
                        const auto info = custom_rules::analyze_value(**value);
                        if (info && kind != custom_rules::QuantityKind::Unitless &&
                            (info->infers_units || (info->numeric && info->dimension == custom_rules::Dimension::None))) {
                            violation(tpath + "/" + name, c.type == custom_rules::ConstraintType::SolderPasteRelMargin
                                                              ? "\"" + **value +
                                                                    "\": a relative paste margin cannot be written portably (no "
                                                                    "unit means a relative ratio); write leniently to keep it "
                                                                    "unchanged"
                                                              : "\"" + **value +
                                                                    "\" has a number without a unit; give every dimensional "
                                                                    "operand an explicit unit");
                        }
                        out.add(List(name).add(value_atom(**value)));
                    }
                    if (c.within_diff_pairs) {
                        out.add(List("within_diff_pairs"));
                    }
                }
                switch (c.type) {
                    case custom_rules::ConstraintType::MinResolvedSpokes:
                        if (!c.resolved_spokes) {
                            return std::unexpected(Error{ErrorCode::MissingRequiredField, tpath + ": the spoke count is missing"});
                        }
                        if (*c.resolved_spokes < 0) {
                            violation(tpath, "the spoke count " + std::to_string(*c.resolved_spokes) + " is negative");
                        }
                        out.integer(*c.resolved_spokes);
                        break;
                    case custom_rules::ConstraintType::ZoneConnection:
                        if (!c.zone_connection) {
                            return std::unexpected(Error{ErrorCode::MissingRequiredField, tpath + ": the connection style is missing"});
                        }
                        out.symbol(std::string(to_string(*c.zone_connection)));
                        break;
                    case custom_rules::ConstraintType::Disallow:
                        for (const auto kind : c.disallow) {
                            out.symbol(std::string(to_string(kind)));
                        }
                        break;
                    case custom_rules::ConstraintType::Assertion:
                        if (!c.expression) {
                            return std::unexpected(Error{ErrorCode::MissingRequiredField, tpath + ": the expression is missing"});
                        }
                        out.string(*c.expression);
                        break;
                    case custom_rules::ConstraintType::ReturnPath:
                        if (c.layer) {
                            out.add(List("layer").string(*c.layer));
                        } else {
                            violation(tpath, "a return path needs a reference layer");
                        }
                        if (c.net) {
                            out.add(List("net").string(*c.net));
                        }
                        for (const auto& n : c.extra) {
                            if (const auto* u = std::get_if<Unrecognized>(&n); u && node_of(*u).is_list()) {
                                violation(tpath, "(" + u->name() + " ...) is not a documented return_path option");
                            }
                        }
                        break;
                    default:
                        break;
                }
                for (const auto& n : c.extra) {
                    out.add(node_of(n));
                }
                return out;
            }

            void unused(const std::string& path, const std::string& members, bool present) {
                if (present) {
                    violation(path, members + " cannot be used by this constraint type and are not written");
                }
            }

            std::vector<Error>& violations_;
        };

    }  // namespace

    Result<std::vector<sexpr::Node>> encode_custom_rules(const CustomRules& rules, std::vector<Error>& violations) {
        return Encoder(violations).document(rules);
    }

}  // namespace kicad::detail::dru
