/// @file
/// Internal: the arithmetic of rendered board text's `@{...}` markup (see the
/// conventions document's text-variable substitution).
#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace qicad::detail {

    class Repository;

    /// What `@{...}` arithmetic reads from outside the expression.
    struct CalculatorContext {
        /// The repository the version-control functions report, if any.
        std::function<const Repository*()> repository;
        /// The directory their file arguments are relative to.
        std::filesystem::path base;
    };

    /// The display text of the `@{...}` expression `expression`, or none
    /// when it is invalid or its calculation fails.
    [[nodiscard]] std::optional<std::string> calculate(std::string_view expression, const CalculatorContext& context = {});

}  // namespace qicad::detail
