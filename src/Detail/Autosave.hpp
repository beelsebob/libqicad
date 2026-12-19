/// @file
/// Internal: where a project's autosaves are.
#pragma once

#include <filesystem>
#include <string>

namespace qicad::detail {

    /// The name of the directory that KiCad keeps the autosaves of the project
    /// at `projectPath`, spelled as KiCad opened it, under in its settings.
    [[nodiscard]] std::string autosaveKey(const std::filesystem::path& projectPath);

}  // namespace qicad::detail
