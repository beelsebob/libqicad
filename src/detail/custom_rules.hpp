// Internal: binding between S-expression documents and the CustomRules model.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "detail/reader.hpp"
#include "kicad/custom_rules.hpp"
#include "kicad/sexpr.hpp"

namespace kicad::detail::dru {

/// Lexical options for design-rules text.
inline constexpr sexpr::ParseOptions parse_options{
    .keep_unknown_escapes = true, .wrap_octal_escapes = true, .allow_headless_lists = true};

/// Bind a whole document (version list, rules and comments).  `source` is the
/// text the nodes were parsed from, if any: value expressions are taken from
/// it with their original whitespace.  Returns std::nullopt only after
/// reporting.
std::optional<CustomRules> bind_custom_rules(ParseContext& pc, const std::vector<sexpr::Node>& document,
                                             std::string_view source = {});

/// Replace `${NAME}` with project text variables on every line (not the
/// `${Class:name}` selector, and not recursively), reporting unresolved ones
/// except on comment lines.
std::string expand_text_variables(ParseContext& pc, std::string_view text,
                                  const std::map<std::string, std::string>& variables);

/// Encode a document declaring dru_versions::current.  Values that cannot be
/// written fail; `violations` receives writer-policy problems (a negative
/// spoke count, a return path without a layer or with undocumented options,
/// a general-evaluator value with a number lacking a unit, members the
/// constraint type does not use) that strict writing refuses.
Result<std::vector<sexpr::Node>> encode_custom_rules(const CustomRules& rules, std::vector<Error>& violations);

} // namespace kicad::detail::dru
