/// @file
/// Internal: what rendered text reports of the Git repository holding a
/// project.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace qicad::detail {

    /// The Git repository whose working tree holds a directory.
    class Repository {
    public:
        /// A commit's identity and people.
        struct Commit {
            std::string id;  ///< The full hexadecimal hash.
            std::string author;
            std::string authorEmail;
            std::string committer;
            std::string committerEmail;
            std::int64_t commitTime = 0;  ///< Unix seconds.
        };

        /// A tag reachable from the head, and how many commits were visited
        /// before reaching it.
        struct Label {
            std::string name;
            std::size_t distance = 0;
        };

        /// The repository whose working tree holds `directory`, if any.
        [[nodiscard]] static std::unique_ptr<Repository> open(const std::filesystem::path& directory);

        ~Repository();
        Repository(const Repository&) = delete;
        Repository& operator=(const Repository&) = delete;

        /// The head commit's full hash, even when its object is missing.
        [[nodiscard]] std::optional<std::string> headId() const;
        /// The checked-out branch, if one is.
        [[nodiscard]] std::optional<std::string> branch() const;
        /// The head commit.
        [[nodiscard]] std::optional<Commit> head() const;
        /// Walking from the head in time order, the oldest of the first run
        /// of commits holding one copy of `file` (relative to `base`, unless
        /// absolute), which the head itself need not hold.
        [[nodiscard]] std::optional<Commit> lastChange(const std::filesystem::path& base, const std::string& file) const;
        /// The first tagged commit met walking from the head in topological
        /// and time order, its tag matching the library's case-sensitive
        /// glob `pattern` (any when empty), lightweight tags too when
        /// `anyTags`, the last listed of several; and the commits visited
        /// before it.
        [[nodiscard]] std::optional<Label> nearestLabel(const std::string& pattern, bool anyTags) const;
        /// Whether the working tree differs from the head; untracked files
        /// count when `untracked`.
        [[nodiscard]] std::optional<bool> dirty(bool untracked) const;

    private:
        struct Handle;
        /// A repository open as `handle`.
        explicit Repository(Handle* handle);
        Handle* _handle;
    };

}  // namespace qicad::detail
