/// @file
/// Open files and windows of the local project state file (`project`).  The
/// conventions of Project.hpp apply.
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
        std::optional<std::int64_t> sizeX;      ///< `size_x`: how wide it is.
        std::optional<std::int64_t> sizeY;      ///< `size_y`: how high it is.
        std::optional<std::int64_t> positionX;  ///< `pos_x`: how far across it is.
        std::optional<std::int64_t> positionY;  ///< `pos_y`: how far down it is.
        std::optional<std::int64_t> display;    ///< `display`: the number of the display it is on.
        std::optional<bool> maximized;          ///< `maximized`: whether it is maximized.
        Json extra = Json::object();            ///< Members this library does not type, kept as read.

        friend bool operator==(const WindowState&, const WindowState&) = default;
    };

    /// `project.files[]`
    struct FileState {
        std::optional<std::string> name;    ///< `name`: the file's name.
        std::optional<bool> open;           ///< `open`: whether it is open.
        std::optional<WindowState> window;  ///< `window`: where its window is.
        Json extra = Json::object();        ///< Members this library does not type, kept as read.

        friend bool operator==(const FileState&, const FileState&) = default;
    };

    /// `project`: the state of the project's windows.
    struct ProjectState {
        std::vector<FileState> files;  ///< `files`: the state of each file.
        Json extra = Json::object();   ///< Members this library does not type, kept as read.

        friend bool operator==(const ProjectState&, const ProjectState&) = default;
    };

}  // namespace qicad::localState
