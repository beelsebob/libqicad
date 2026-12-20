/// @file
/// What is kept on one computer of a project's workspace (see project::Workspace).
#pragma once

#include <map>
#include <optional>
#include <string>

#include "QiCad/Json.hpp"

namespace qicad::localState {

    /// `workspace.items_binding`: the workspace that `items` and `bases` are of.
    struct WorkspaceBinding {
        std::optional<std::string> backend;      ///< `backend`: the kind of service it is.
        std::optional<std::string> workspaceId;  ///< `workspace_id`: which workspace of it.
        std::optional<std::string> binding;      ///< `binding`: what in it the project is.
        Json extra = Json::object();             ///< Members this library does not type, kept as read.

        friend bool operator==(const WorkspaceBinding&, const WorkspaceBinding&) = default;
    };

    /// `workspace.bases{}`: the revision a file was last the same as.
    struct WorkspaceBase {
        std::optional<std::string> revisionId;     ///< `revision_id`: the revision, as the workspace names it.
        std::optional<std::string> revisionLabel;  ///< `revision_label`: the revision, as it is shown.
        Json extra = Json::object();               ///< Members this library does not type, kept as read.

        friend bool operator==(const WorkspaceBase&, const WorkspaceBase&) = default;
    };

    /// `workspace`: what is kept here of the project's workspace.
    struct WorkspaceState {
        std::optional<bool> disabledHere;                           ///< `disabled_here`: whether it is not used on this computer.
        std::optional<std::map<std::string, std::string>> items;    ///< `items`: the workspace's item for each of the project's files.
        std::optional<std::map<std::string, std::string>> accounts;  ///< `accounts`: the account used for each service.
        std::optional<std::string> loginEndpoint;                   ///< `login_endpoint`: where to log in.
        std::optional<WorkspaceBinding> itemsBinding;               ///< `items_binding`: the workspace `items` and `bases` are of.
        std::optional<std::map<std::string, WorkspaceBase>> bases;  ///< `bases`: by path, the revision a file was last the same as.
        Json extra = Json::object();                                ///< Members this library does not type, kept as read.

        friend bool operator==(const WorkspaceState&, const WorkspaceState&) = default;
    };

}  // namespace qicad::localState
