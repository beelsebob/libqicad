// Semantic diagnostics for custom design rules: findings a strict validator
// may report about rules that KiCad nevertheless loads.
#include <array>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "kicad/custom_rules.hpp"

namespace kicad {

    namespace {

        class Diagnostics {
        public:
            std::vector<Error> run(const CustomRules& rules) {
                std::size_t index = 0;
                for (const auto& item : rules.items) {
                    const std::string path = "rule[" + std::to_string(index) + "]";
                    if (const auto* rule = std::get_if<custom_rules::Rule>(&item)) {
                        this->rule(*rule, path);
                        ++index;
                    } else if (const auto* unexpanded = std::get_if<custom_rules::UnexpandedRule>(&item)) {
                        std::string names;
                        for (const auto& v : unexpanded->variables) {
                            names += (names.empty() ? "${" : ", ${") + v + "}";
                        }
                        add(path, "not validated: the rule uses text variables " + names);
                        ++index;
                    } else if (const auto& node = std::get<sexpr::Node>(item); node.is_list() && node.list().head == "rule") {
                        ++index;
                    }
                }
                return std::move(out_);
            }

        private:
            void add(const std::string& path, const std::string& detail) { out_.push_back(Error{ErrorCode::InvalidValue, path + ": " + detail}); }

            void expression(const std::string& path, const std::string& text) {
                if (const auto info = custom_rules::check_expression(text)) {
                    for (const auto& w : info->warnings) {
                        add(path, w);
                    }
                }
            }

            void rule(const custom_rules::Rule& rule, const std::string& path) {
                if (rule.condition) {
                    expression(path + "/condition", *rule.condition);
                }
                for (std::size_t i = 0; i < rule.constraints.size(); ++i) {
                    constraint(rule.constraints[i], path + "/constraint[" + std::to_string(i) + "] " + std::string(to_string(rule.constraints[i].type)));
                }
            }

            void constraint(const custom_rules::Constraint& c, const std::string& path) {
                if (c.type == custom_rules::ConstraintType::Assertion) {
                    const std::string text = c.expression.value_or("");
                    if (text.find_first_not_of(" \t\r\n\f\v") == std::string::npos) {
                        add(path, "the assertion is empty; write a Boolean expression");
                    } else {
                        expression(path, text);
                    }
                    return;
                }
                if (!custom_rules::is_numeric(c.type)) {
                    return;
                }
                const auto intended = custom_rules::intended_value_clauses(c.type);
                const std::array<std::tuple<const char*, const std::optional<std::string>*, bool>, 3> values = {
                    {{"min", &c.min, intended.min}, {"opt", &c.opt, intended.opt}, {"max", &c.max, intended.max}}};
                for (const auto& [name, value, used] : values) {
                    if (!*value) {
                        continue;
                    }
                    const std::string vpath = path + "/" + name;
                    if (!used) {
                        add(vpath, "(" + std::string(name) + " ...) is not used by " + std::string(to_string(c.type)));
                    }
                    if (const auto info = custom_rules::analyze_value(**value)) {
                        for (const auto& d : custom_rules::value_diagnostics(c.type, *info)) {
                            add(vpath, d);
                        }
                    }
                }
            }

            std::vector<Error> out_;
        };

    }  // namespace

    std::vector<Error> diagnose_custom_rules(const CustomRules& rules) {
        return Diagnostics().run(rules);
    }

}  // namespace kicad
