/// @file
/// A project's link to a workspace: a service outside it that holds its libraries.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "QiCad/Json.hpp"

namespace qicad::project {

    /// `workspace.library_sources[].pin`: the revision a library is held at.
    struct LibrarySourcePin {
        std::optional<std::string> token;  ///< `token`: the revision, as the workspace names it.
        std::optional<std::string> label;  ///< `label`: the revision, as it is shown.
        Json extra = Json::object();       ///< Members this library does not type, kept as read.

        friend bool operator==(const LibrarySourcePin&, const LibrarySourcePin&) = default;
    };

    /// `workspace.library_sources[]`: a library a workspace gives the project.  Its
    /// `backendId` and `locator` together are what sets it apart.
    struct LibrarySource {
        std::optional<std::string> id;         ///< `id`: its identifier.
        std::optional<std::string> backendId;  ///< `backend_id`: the kind of service it is from.
        std::optional<std::string> locator;    ///< `locator`: where it is.  Never holds a credential.
        std::optional<std::string> name;       ///< `name`: what it is called.
        std::optional<std::string> prefix;     ///< `prefix`: what its libraries' nicknames begin with.
        std::optional<LibrarySourcePin> pin;   ///< `pin`: the revision it is held at, if it is.
        Json extra = Json::object();           ///< Members this library does not type, kept as read.

        friend bool operator==(const LibrarySource&, const LibrarySource&) = default;
    };

    /// `workspace`: which workspace the project is of.  A placed symbol's own link to a
    /// part of it is an ordinary hidden field, `MDW_Part`.
    struct Workspace {
        std::optional<std::string> backend;                       ///< `backend`: the kind of service it is.
        std::optional<std::string> workspaceId;                   ///< `workspace_id`: which workspace of it.
        std::optional<std::string> binding;                       ///< `binding`: what in it the project is, as the service has it.
        std::optional<std::vector<LibrarySource>> librarySources;  ///< `library_sources`: the libraries it gives.
        Json extra = Json::object();                              ///< Members this library does not type, kept as read.

        friend bool operator==(const Workspace&, const Workspace&) = default;
    };

}  // namespace qicad::project
