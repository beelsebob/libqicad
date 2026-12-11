// Open files and windows of the local project state file (`project`).  The
// conventions of Project.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad::localState {

    /// `project.files[].window`
    struct WindowState {
        std::optional<std::int64_t> sizeX;
        std::optional<std::int64_t> sizeY;
        std::optional<std::int64_t> positionX;
        std::optional<std::int64_t> positionY;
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
        std::vector<FileState> files;
        Json extra = Json::object();

        friend bool operator==(const ProjectState&, const ProjectState&) = default;
    };

}  // namespace qicad::localState
