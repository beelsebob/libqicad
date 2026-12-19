/// @file
/// Semantic diagnostics for custom design rules: findings a strict validator
/// may report about rules that KiCad nevertheless loads.
#include <array>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "QiCad/CustomRules.hpp"
#include "QiCad/CustomRules/RuleItem.hpp"

namespace qicad {

    namespace {

        /// Finds what is questionable in rules that were read without error.
        class Diagnostics {
        public:
            std::vector<Error> run(const CustomRules& rules) {
                std::size_t index = 0;
                for (const auto& item : rules.items()) {
                    const std::string path = "rule[" + std::to_string(index) + "]";
                    if (const auto* rule = qicad::getIf<customRules::RuleItem>(&item)) {
                        this->rule(*rule, path);
                        ++index;
                    } else if (const auto* unexpanded = qicad::getIf<customRules::UnexpandedRuleItem>(&item)) {
                        std::string names;
                        for (const auto& v : unexpanded->variables) {
                            names += (names.empty() ? "${" : ", ${") + v + "}";
                        }
                        add(path, "not validated: the rule uses text variables " + names);
                        ++index;
                    } else if (const auto* node = qicad::getIf<Unrecognized>(&item); node && node->name() == "rule") {
                        ++index;
                    }
                }
                return std::move(_out);
            }

        private:
            void add(const std::string& path, const std::string& detail) { _out.push_back(Error{ErrorCode::InvalidValue, path + ": " + detail}); }

            void expression(const std::string& path, const std::string& text) {
                if (const auto info = customRules::checkExpression(text)) {
                    for (const auto& w : info->warnings) {
                        add(path, w);
                    }
                }
            }

            void rule(const customRules::RuleItem& rule, const std::string& path) {
                if (rule.condition) {
                    expression(path + "/condition", *rule.condition);
                }
                for (std::size_t i = 0; i < rule.constraints.size(); ++i) {
                    constraint(rule.constraints[i], path + "/constraint[" + std::to_string(i) + "] " + std::string(to_string(rule.constraints[i].type)));
                }
            }

            void constraint(const customRules::Constraint& c, const std::string& path) {
                if (c.type == customRules::ConstraintType::Assertion) {
                    const std::string text = c.expression.value_or("");
                    if (text.find_first_not_of(" \t\r\n\f\v") == std::string::npos) {
                        add(path, "the assertion is empty; write a Boolean expression");
                    } else {
                        expression(path, text);
                    }
                    return;
                }
                if (!customRules::isNumeric(c.type)) {
                    return;
                }
                const auto intended = customRules::intendedValueClauses(c.type);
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
                    if (const auto info = customRules::analyzeValue(**value)) {
                        for (const auto& d : customRules::valueDiagnostics(c.type, *info)) {
                            add(vpath, d);
                        }
                    }
                }
            }

            std::vector<Error> _out;
        };

    }  // namespace

    std::vector<Error> diagnoseCustomRules(const CustomRules& rules) {
        return Diagnostics().run(rules);
    }

}  // namespace qicad
