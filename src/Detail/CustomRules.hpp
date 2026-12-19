/// @file
/// Internal: binding between S-expression documents and the CustomRules model.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Detail/Reader.hpp"
#include "Detail/SExpression.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/CustomRules/RuleItem.hpp"

namespace qicad::detail::dru {

    /// Lexical options for design-rules text.
    inline constexpr sexpr::ParseOptions parseOptions{.keepUnknownEscapes = true, .wrapOctalEscapes = true, .allowHeadlessLists = true};

    /// Bind a whole document (version list, rules and comments).  `source` is the
    /// text the nodes were parsed from, if any: value expressions are taken from
    /// it with their original whitespace.  Returns std::nullopt only after
    /// reporting.
    std::optional<CustomRules> bindCustomRules(ParseContext& pc, const std::vector<sexpr::Node>& document, std::string_view source = {});

    /// Replace `${NAME}` with project text variables on every line (not the
    /// `${Class:name}` selector, and not recursively), reporting unresolved ones
    /// except on comment lines.
    std::string expandTextVariables(ParseContext& pc, std::string_view text, const std::map<std::string, std::string>& variables);

    /// Encode a document declaring `version`: customRules::versions::current for
    /// an ordinary save, or the target of the release being written for.  The
    /// header selects no rule grammar.  Values that cannot be written fail;
    /// `violations` receives writer-policy problems (a negative spoke count, a
    /// return path without a layer or with undocumented options, a
    /// general-evaluator value with a number lacking a unit, members the
    /// constraint type does not use) that strict writing refuses.
    Result<std::vector<sexpr::Node>> encodeCustomRules(const CustomRules& rules, std::int64_t version, std::vector<Error>& violations);

}  // namespace qicad::detail::dru
