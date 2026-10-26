// Open files and windows of the local project state file (`project`).  The
// conventions of project.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "kicad/common.hpp"

namespace kicad::local_state {

    /// `project.files[].window`
    struct WindowState {
        std::optional<std::int64_t> size_x;
        std::optional<std::int64_t> size_y;
        std::optional<std::int64_t> pos_x;
        std::optional<std::int64_t> pos_y;
        std::optional<std::int64_t> display;
        std::optional<bool> maximized;
        Json extra = Json::object();

        friend bool operator==(const WindowState&, const WindowState&) = default;
    };

    /// `project.files[]`
    struct FileState {
        std::optional<std::string> name;
        std::optional<bool> open;
        std::optional<WindowState> window;
        Json extra = Json::object();

        friend bool operator==(const FileState&, const FileState&) = default;
    };

    struct ProjectState {
        std::optional<std::vector<FileState>> files;
        Json extra = Json::object();

        friend bool operator==(const ProjectState&, const ProjectState&) = default;
    };

}  // namespace kicad::local_state
