/// @file
/// Footprint library directories (`.pretty`): listing, reading, writing and
/// deleting members.  Each member is handled as a standalone .kicad_mod file.
#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Detail/Paths.hpp"
#include "Detail/Reader.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/FootprintLibrary.hpp"
#include "QiCad/FootprintLibrary/Members.hpp"

namespace qicad {

    namespace {

        namespace fs = std::filesystem;
        using detail::checkDirectory;
        using detail::fromUtf8;
        using detail::quoted;
        using detail::quotedName;
        using detail::toUtf8;

        /// Used only for portability checks, never for item identity.
        std::string foldAsciiCase(std::string_view text) {
            std::string out(text);
            std::ranges::transform(out, out.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
            return out;
        }

        /// The item name of a directory entry, or nothing if it is not a member: a
        /// regular file (or a link to one) named `STEM.kicad_mod` with a nonempty
        /// stem.  The extension is removed once only.
        std::optional<std::string> memberName(const fs::directory_entry& entry) {
            const std::string fileName = toUtf8(entry.path().filename());
            if (fileName.size() <= footprintItemExtension.size() || !fileName.ends_with(footprintItemExtension)) {
                return std::nullopt;
            }
            std::error_code ec;
            if (!entry.is_regular_file(ec)) {
                return std::nullopt;
            }
            return fileName.substr(0, fileName.size() - footprintItemExtension.size());
        }

        /// A name that cannot denote a file directly inside the directory.
        std::optional<Error> checkLookupName(std::string_view name) {
            const bool separator =
                name.find('/') != std::string_view::npos || name.find(static_cast<char>(fs::path::preferred_separator)) != std::string_view::npos;
            if (name.empty() || name == "." || name == ".." || separator || name.find('\0') != std::string_view::npos) {
                return Error{ErrorCode::InvalidArgument, "footprint library item name " + quotedName(name) + " is not a file-name stem"};
            }
            return std::nullopt;
        }

        fs::path memberPath(const fs::path& directory, std::string_view name) {
            return directory / fromUtf8(std::string(name) + std::string(footprintItemExtension));
        }

        /// The member named exactly `name`.
        Result<footprintLibrary::Member> resolveMember(const fs::path& directory, std::string_view name) {
            if (auto error = checkLookupName(name)) {
                return std::unexpected(*error);
            }
            auto members = FootprintLibrary::list(directory);
            if (!members) {
                return std::unexpected(members.error());
            }
            if (const auto it = std::ranges::find(*members, name, &footprintLibrary::Member::name); it != members->end()) {
                return std::move(*it);
            }
            return std::unexpected(Error{ErrorCode::IoError, quoted(directory) + ": the library has no item " + quotedName(name)});
        }

        bool isReservedDeviceName(std::string_view name) {
            // Windows reserves these names, in any case, alone or before an extension.
            const std::string base = foldAsciiCase(name.substr(0, name.find('.')));
            static constexpr std::array<std::string_view, 4> plain{"con", "prn", "aux", "nul"};
            if (std::ranges::find(plain, base) != plain.end()) {
                return true;
            }
            return base.size() == 4 && (base.starts_with("com") || base.starts_with("lpt")) && base[3] >= '0' && base[3] <= '9';
        }

    }  // namespace

    bool isPortableFootprintItemName(std::string_view name) noexcept {
        // The common file-name limit of host filesystems: a write policy, not a
        // format limit.  (The temporary file used while writing has a short name
        // of its own.)
        constexpr std::size_t maxFileName = 255;
        if (name.empty() || name == "." || name == ".." || name.size() + footprintItemExtension.size() > maxFileName || !detail::isValidUtf8(name)) {
            return false;
        }
        constexpr std::string_view forbidden = "/\\:*?\"<>|";
        for (const char c : name) {
            if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f || forbidden.find(c) != std::string_view::npos) {
                return false;
            }
        }
        try {
            return !isReservedDeviceName(name);
        } catch (...) {
            return false;
        }
    }

    const footprintLibrary::Item* FootprintLibrary::find(std::string_view name) const {
        const auto it = std::ranges::find(items(), name, &footprintLibrary::Item::name);
        return it == items().end() ? nullptr : &*it;
    }

    Result<void> FootprintLibrary::create(const fs::path& directory) {
        const fs::path named = directory.has_filename() ? directory : directory.parent_path();
        if (named.extension() != footprintLibrarySuffix) {
            return std::unexpected(
                Error{ErrorCode::InvalidFileName, quoted(directory) + ": directory name must end in \"" + std::string(footprintLibrarySuffix) + "\""});
        }
        std::error_code ec;
        fs::create_directories(directory, ec);
        if (ec || !fs::is_directory(directory, ec)) {
            return std::unexpected(
                Error{ErrorCode::IoError, quoted(directory) + ": cannot create directory" + (ec ? " (" + ec.message() + ")" : std::string())});
        }
        return {};
    }

    Result<std::vector<footprintLibrary::Member>> FootprintLibrary::list(const fs::path& directory) {
        if (auto error = checkDirectory(directory)) {
            return std::unexpected(*error);
        }
        std::vector<footprintLibrary::Member> members;
        std::error_code ec;
        for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
            if (auto name = memberName(*it)) {
                members.push_back(footprintLibrary::Member{std::move(*name), it->path()});
            }
        }
        if (ec) {
            return std::unexpected(Error{ErrorCode::IoError, quoted(directory) + ": cannot list directory (" + ec.message() + ")"});
        }
        std::ranges::sort(members, {}, &footprintLibrary::Member::name);
        return members;
    }

    Result<ReadResult<FootprintLibrary>> FootprintLibrary::read(const fs::path& directory, const ReadOptions& options) {
        auto members = FootprintLibrary::list(directory);
        if (!members) {
            return std::unexpected(members.error());
        }
        ReadResult<FootprintLibrary> result;
        footprintLibrary::Content content;
        for (auto& member : *members) {
            auto read = Footprint::read(member.path, options);
            if (!read) {
                if (options.validation == Validation::Strict) {
                    return std::unexpected(read.error());
                }
                content.failures.push_back(footprintLibrary::Failure{std::move(member.name), std::move(member.path), read.error()});
                continue;
            }
            for (auto& diagnostic : read->diagnostics) {
                diagnostic.message = quoted(member.path) + ": " + diagnostic.message;
                result.diagnostics.push_back(std::move(diagnostic));
            }
            content.items.push_back(footprintLibrary::Item{std::move(member.name), std::move(member.path), read->value.content()});
        }
        if (options.validation == Validation::Lenient) {
            // A portability warning only: the names remain distinct items.
            std::map<std::string, std::vector<std::string>> byFoldedName;
            for (const auto& item : content.items) {
                byFoldedName[foldAsciiCase(item.name)].push_back(item.name);
            }
            for (const auto& failure : content.failures) {
                byFoldedName[foldAsciiCase(failure.name)].push_back(failure.name);
            }
            for (auto& [folded, names] : byFoldedName) {
                if (names.size() < 2) {
                    continue;
                }
                std::ranges::sort(names);
                std::string list;
                for (const auto& n : names) {
                    list += (list.empty() ? "" : ", ") + quotedName(n);
                }
                result.diagnostics.push_back(Error{
                    ErrorCode::DuplicateEntry, quoted(directory) + ": item names " + list +
                                                   " differ only by case; the library is not portable to "
                                                   "case-insensitive filesystems"});
            }
        }
        result.value = FootprintLibrary(std::move(content));
        result.value.markSaved();
        return result;
    }

    Result<FootprintLibrary> FootprintLibrary::read(const fs::path& directory) {
        auto result = FootprintLibrary::read(directory, ReadOptions{});
        if (!result) {
            return std::unexpected(result.error());
        }
        return std::move(result->value);
    }

    Result<ReadResult<Footprint>> FootprintLibrary::readItem(const fs::path& directory, std::string_view name, const ReadOptions& options) {
        auto member = resolveMember(directory, name);
        if (!member) {
            return std::unexpected(member.error());
        }
        return Footprint::read(member->path, options);
    }

    Result<Footprint> FootprintLibrary::readItem(const fs::path& directory, std::string_view name) {
        auto result = FootprintLibrary::readItem(directory, name, ReadOptions{});
        if (!result) {
            return std::unexpected(result.error());
        }
        return std::move(result->value);
    }

    Result<void> Footprint::writeToLibrary(const fs::path& directory, std::string_view name, const WriteOptions& options) const {
        const auto& file = *this;
        if (options.keepBoardInstanceData) {
            return std::unexpected(Error{
                ErrorCode::InvalidArgument,
                "footprint library items are written in library context; "
                "keep_board_instance_data must not be set"});
        }
        if (!isPortableFootprintItemName(name)) {
            return std::unexpected(Error{ErrorCode::InvalidFileName, "footprint library item name " + quotedName(name) + " is not a portable file-name stem"});
        }
        auto members = FootprintLibrary::list(directory);
        if (!members) {
            return std::unexpected(members.error());
        }
        // Where the host filesystem resolves the new file name to another
        // member's file (as a case-insensitive one may), writing would replace
        // that member.
        const fs::path path = memberPath(directory, name);
        for (const auto& member : *members) {
            std::error_code ec;
            if (member.name != name && fs::equivalent(path, member.path, ec) && !ec) {
                return std::unexpected(Error{
                    ErrorCode::DuplicateEntry, quoted(directory) + ": item " + quotedName(name) + " would replace the file of the existing item " +
                                                   quotedName(member.name) + " on this filesystem"});
            }
        }
        auto item = file.content();
        item.libraryId = std::string(name);
        return Footprint(std::move(item)).write(path, options);
    }

    Result<void> FootprintLibrary::deleteItem(const fs::path& directory, std::string_view name) {
        auto member = resolveMember(directory, name);
        if (!member) {
            return std::unexpected(member.error());
        }
        std::error_code ec;
        if (!fs::remove(member->path, ec) || ec) {
            return std::unexpected(Error{ErrorCode::IoError, quoted(member->path) + ": cannot delete file" + (ec ? " (" + ec.message() + ")" : std::string())});
        }
        return {};
    }

    Result<void> FootprintLibrary::deleteLibrary(const fs::path& directory, bool removeNonMembers) {
        if (auto error = checkDirectory(directory)) {
            return std::unexpected(*error);
        }
        if (!removeNonMembers) {
            std::vector<std::string> others;
            std::error_code ec;
            for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
                if (!memberName(*it)) {
                    others.push_back(toUtf8(it->path().filename()));
                }
            }
            if (ec) {
                return std::unexpected(Error{ErrorCode::IoError, quoted(directory) + ": cannot list directory (" + ec.message() + ")"});
            }
            if (!others.empty()) {
                std::ranges::sort(others);
                std::string list;
                for (const auto& other : others) {
                    list += (list.empty() ? "" : ", ") + quotedName(other);
                }
                return std::unexpected(Error{
                    ErrorCode::InvalidArgument, quoted(directory) +
                                                    ": not deleted: it holds entries that are not "
                                                    "footprint library members (" +
                                                    list + ")"});
            }
        }
        std::error_code ec;
        fs::remove_all(directory, ec);
        if (ec) {
            return std::unexpected(Error{ErrorCode::IoError, quoted(directory) + ": cannot delete directory (" + ec.message() + ")"});
        }
        return {};
    }

}  // namespace qicad
