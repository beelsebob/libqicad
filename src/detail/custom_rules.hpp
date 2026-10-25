// Internal: binding between S-expression documents and the CustomRules model.
#pragma once

#include <optional>
#include <vector>

#include "detail/reader.hpp"
#include "kicad/custom_rules.hpp"
#include "kicad/sexpr.hpp"

namespace kicad::detail::dru {

/// Lexical options for design-rules text.
inline constexpr sexpr::ParseOptions parse_options{.keep_unknown_escapes = true};

/// Bind a whole document (version list, rules and comments).  Returns
/// std::nullopt only after reporting.
std::optional<CustomRules> bind_custom_rules(ParseContext& pc, const std::vector<sexpr::Node>& document);

/// Encode a document declaring dru_versions::current.  Values that cannot be
/// written fail; `violations` receives writer-policy problems (a negative
/// spoke count, a return path without a layer or with undocumented options,
/// members the constraint type does not use) that strict writing refuses.
Result<std::vector<sexpr::Node>> encode_custom_rules(const CustomRules& rules, std::vector<Error>& violations);

} // namespace kicad::detail::dru
