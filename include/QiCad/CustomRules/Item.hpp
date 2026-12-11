// The items of a custom rules file.  The conventions of CustomRules.hpp apply.
#pragma once

#include <variant>

#include "QiCad/Indirect.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad::customRules {

    struct RuleItem;
    struct UnexpandedRuleItem;

    using RuleItemPtr = Indirect<RuleItem>;
    using UnexpandedRuleItemPtr = Indirect<UnexpandedRuleItem>;

    /// A rule, a rule kept unexpanded, or a node kept as it is: a comment, or
    /// (when read leniently) a top-level form or rule that could not be
    /// interpreted.  Rules are held by pointer, as in board::Item;
    /// CustomRules/RuleItem.hpp defines them.
    using Item = std::variant<RuleItemPtr, UnexpandedRuleItemPtr, Comment, Unrecognized>;

}  // namespace qicad::customRules
