#include "KiCad/Board.hpp"
#include "KiCad/Board/FootprintInstanceItem.hpp"
#include "KiCad/Board/FootprintText.hpp"
#include "KiCad/Board/FootprintVariant.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/CustomRules/Expressions.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Project.hpp"

#include <algorithm>
#include <charconv>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace kicad {

    namespace {

        /// Whether an assignment's conditions hold: an unevaluated `CUSTOM`
        /// condition leaves it undecided.
        enum class Match { No, Yes, Undecided };

        std::string_view trimmed(std::string_view text) {
            constexpr std::string_view space = " \t\r\n\f\v";
            const std::size_t first = text.find_first_not_of(space);
            if (first == std::string_view::npos) {
                return {};
            }
            return text.substr(first, text.find_last_not_of(space) - first + 1);
        }

        /// Whether all of `text` matches `pattern`, in which `*` stands for
        /// any run of characters and `?` for any one.
        bool wildcardMatch(std::string_view pattern, std::string_view text) {
            std::size_t p = 0;
            std::size_t t = 0;
            std::size_t star = std::string_view::npos;
            std::size_t resume = 0;
            while (t < text.size()) {
                if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
                    ++p;
                    ++t;
                } else if (p < pattern.size() && pattern[p] == '*') {
                    star = p++;
                    resume = t;
                } else if (star != std::string_view::npos) {
                    p = star + 1;
                    t = ++resume;
                } else {
                    return false;
                }
            }
            while (p < pattern.size() && pattern[p] == '*') {
                ++p;
            }
            return p == pattern.size();
        }

        /// `path` without a final `/`; the root, `/`, is empty.
        std::string_view sheetPath(std::string_view path) {
            if (path.ends_with('/')) {
                path.remove_suffix(1);
            }
            return path;
        }

        bool sheetMatches(std::string_view selector, const board::FootprintInstanceItem& footprint) {
            return wildcardMatch(sheetPath(trimmed(selector)), sheetPath(footprint.sheetname.value_or("")));
        }

        /// The footprint's fields, with the overrides of `variant`.
        StringMap fieldValues(const board::FootprintInstanceItem& footprint, const std::optional<std::string>& variant) {
            StringMap out;
            const board::FootprintVariant* selected = nullptr;
            for (const auto& child : footprint.footprint.items) {
                if (const auto* property = kicad::getIf<board::FootprintProperty>(&child)) {
                    out.emplace(property->name, property->attributes.text.text);
                } else if (const auto* candidate = kicad::getIf<board::FootprintVariant>(&child)) {
                    if (variant && candidate->name == *variant) {
                        selected = candidate;
                    }
                }
            }
            if (selected) {
                for (const VariantField& field : selected->fields) {
                    out.insert_or_assign(field.name, field.value);
                }
            }
            return out;
        }

        /// The predicate `condition` contributes, if any.
        std::optional<Match> predicate(const project::ComponentClassCondition& condition, const board::FootprintInstanceItem& footprint,
                                       const StringMap& fields) {
            const std::string raw = condition.primary.value_or("");
            const std::string_view primary = condition.kind == project::ConditionKind::Side ? std::string_view(raw) : trimmed(raw);
            const auto field = [&](const std::string& name) {
                const auto found = fields.find(name);
                return found == fields.end() ? std::string{} : found->second;
            };
            const auto yes = [](bool value) { return std::optional(value ? Match::Yes : Match::No); };
            switch (condition.kind) {
                case project::ConditionKind::Reference: {
                    const std::string reference = field("Reference");
                    std::size_t start = 0;
                    while (true) {
                        const std::size_t comma = primary.find(',', start);
                        if (trimmed(primary.substr(start, comma == std::string_view::npos ? std::string_view::npos : comma - start)) == reference) {
                            return Match::Yes;
                        }
                        if (comma == std::string_view::npos) {
                            return Match::No;
                        }
                        start = comma + 1;
                    }
                }
                case project::ConditionKind::Footprint:
                    return yes(primary == footprint.footprint.libraryId);
                case project::ConditionKind::Side:
                    if (primary == "Any") {
                        return std::nullopt;
                    }
                    return yes(footprint.layer() == (primary == "Front" ? "F.Cu" : "B.Cu"));
                case project::ConditionKind::Rotation: {
                    long long degrees = 0;
                    const char* end = primary.data() + primary.size();
                    const auto [last, error] = std::from_chars(primary.data(), end, degrees);
                    if (primary.empty() || error != std::errc{} || last != end) {
                        return std::nullopt;
                    }
                    // Both as angles from -180 up to 180 degrees.
                    return yes(footprint.position().angle.normalisedSigned().degrees() ==
                               Angled::degrees(static_cast<double>(degrees)).normalisedSigned().degrees());
                }
                case project::ConditionKind::FootprintField:
                    return yes(field(std::string(primary)) == trimmed(condition.secondary.value_or("")));
                case project::ConditionKind::Custom:
                    // A blank expression is unconditional.
                    if (primary.empty()) {
                        return std::nullopt;
                    }
                    return Match::Undecided;
                case project::ConditionKind::SheetName:
                    return yes(sheetMatches(primary, footprint));
            }
            return std::nullopt;
        }

        Match matches(const project::ComponentClassAssignment& assignment, const board::FootprintInstanceItem& footprint, const StringMap& fields) {
            const bool all = assignment.conditionsOperator.value_or(project::ConditionsOperator::All) == project::ConditionsOperator::All;
            bool any = false;
            bool undecided = false;
            bool decided = false;
            for (const auto& condition : assignment.conditions) {
                if (condition.kind == project::ConditionKind::Custom && !trimmed(condition.primary.value_or("")).empty() &&
                    !customRules::checkExpression(trimmed(*condition.primary))) {
                    // An invalid expression invalidates the assignment.
                    return Match::No;
                }
                const auto result = predicate(condition, footprint, fields);
                if (!result) {
                    continue;
                }
                any = true;
                if (*result == Match::Undecided) {
                    undecided = true;
                } else if ((*result == Match::Yes) != all) {
                    decided = true;
                }
            }
            if (!any) {
                return Match::Yes;
            }
            if (decided) {
                return all ? Match::No : Match::Yes;
            }
            if (undecided) {
                return Match::Undecided;
            }
            return all ? Match::Yes : Match::No;
        }

    }  // namespace

    std::optional<StringList> Board::componentClasses(const board::FootprintInstanceItem& footprint, const Environment& environment) const {
        std::set<std::string> classes(footprint.footprint.componentClasses.begin(), footprint.footprint.componentClasses.end());
        const auto& settings = environment.project ? environment.project->componentClassSettings() : std::nullopt;
        if (settings) {
            const StringMap fields = fieldValues(footprint, environment.variant);
            for (const auto& assignment : settings->assignments) {
                if (!assignment.componentClass) {
                    continue;
                }
                switch (matches(assignment, footprint, fields)) {
                    case Match::Yes:
                        classes.insert(*assignment.componentClass);
                        break;
                    case Match::No:
                        break;
                    case Match::Undecided:
                        return std::nullopt;
                }
            }
            if (settings->sheetComponentClasses && settings->sheetComponentClasses->enabled.value_or(false)) {
                for (const auto& item : items()) {
                    const auto* other = kicad::getIf<board::FootprintInstanceItemPtr>(&item);
                    if (!other || !(*other)->sheetname) {
                        continue;
                    }
                    std::string path = *(*other)->sheetname;
                    std::erase(path, '"');
                    if (!path.empty() && path != "/" && sheetMatches(path, footprint)) {
                        classes.insert(path);
                    }
                }
            }
        }
        return StringList(classes.begin(), classes.end());
    }

}  // namespace kicad
