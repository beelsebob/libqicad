// Footprint library directories (`.pretty`): listing, reading, writing and
// deleting members.  Each member is handled as a standalone .kicad_mod file.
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

#include "detail/reader.hpp"
#include "kicad/io.hpp"

namespace kicad {

namespace {

namespace fs = std::filesystem;

std::string quoted(const fs::path& path) {
    return "'" + path.string() + "'";
}

std::string quoted_name(std::string_view name) {
    return "\"" + std::string(name) + "\"";
}

/// Item names are UTF-8; on POSIX hosts these are the file-name bytes.
std::string to_utf8(const fs::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

fs::path from_utf8(std::string_view text) {
    return fs::path(std::u8string(text.begin(), text.end()));
}

char fold_ascii(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string fold_case(std::string_view text) {
    std::string out(text);
    std::ranges::transform(out, out.begin(), fold_ascii);
    return out;
}

bool equal_ignoring_case(std::string_view a, std::string_view b) noexcept {
    return std::ranges::equal(a, b, [](char x, char y) { return fold_ascii(x) == fold_ascii(y); });
}

/// The item name of a directory entry, or nothing if it is not a member: a
/// regular file (or a link to one) named `STEM.kicad_mod` with a nonempty
/// stem.  The extension is removed once only.
std::optional<std::string> member_name(const fs::directory_entry& entry) {
    const std::string file_name = to_utf8(entry.path().filename());
    if (file_name.size() <= footprint_item_extension.size() || !file_name.ends_with(footprint_item_extension)) {
        return std::nullopt;
    }
    std::error_code ec;
    if (!entry.is_regular_file(ec)) {
        return std::nullopt;
    }
    return file_name.substr(0, file_name.size() - footprint_item_extension.size());
}

std::optional<Error> check_directory(const fs::path& directory) {
    std::error_code ec;
    if (!fs::is_directory(directory, ec)) {
        return Error{ErrorCode::IoError, quoted(directory) + ": not a readable directory" +
                                             (ec ? " (" + ec.message() + ")" : std::string())};
    }
    return std::nullopt;
}

/// A name that cannot denote a file directly inside the directory.
std::optional<Error> check_lookup_name(std::string_view name) {
    const bool separator = name.find('/') != std::string_view::npos ||
                           name.find(static_cast<char>(fs::path::preferred_separator)) != std::string_view::npos;
    if (name.empty() || name == "." || name == ".." || separator || name.find('\0') != std::string_view::npos) {
        return Error{ErrorCode::InvalidArgument,
                     "footprint library item name " + quoted_name(name) + " is not a file-name stem"};
    }
    return std::nullopt;
}

fs::path member_path(const fs::path& directory, std::string_view name) {
    return directory / from_utf8(std::string(name) + std::string(footprint_item_extension));
}

/// The member a lookup of `name` selects.
Result<FootprintLibraryMember> resolve_member(const fs::path& directory, std::string_view name) {
    if (auto error = check_lookup_name(name)) {
        return std::unexpected(*error);
    }
    auto members = list_footprint_library(directory);
    if (!members) {
        return std::unexpected(members.error());
    }
    std::vector<const FootprintLibraryMember*> folded;
    for (const auto& member : *members) {
        if (member.name == name) {
            return member;
        }
        if (equal_ignoring_case(member.name, name)) {
            folded.push_back(&member);
        }
    }
    if (folded.size() > 1) {
        std::string names;
        for (const auto* member : folded) {
            names += (names.empty() ? "" : ", ") + quoted_name(member->name);
        }
        return std::unexpected(Error{ErrorCode::DuplicateEntry, quoted(directory) + ": item " + quoted_name(name) +
                                                                    " is ambiguous: it matches " + names +
                                                                    ", which differ only by case"});
    }
    if (folded.size() == 1) {
        // Selected only if the host filesystem itself resolves the name to it.
        std::error_code ec;
        if (fs::equivalent(member_path(directory, name), folded.front()->path, ec) && !ec) {
            return *folded.front();
        }
    }
    return std::unexpected(
        Error{ErrorCode::IoError, quoted(directory) + ": the library has no item " + quoted_name(name)});
}

bool is_reserved_device_name(std::string_view name) {
    // Windows reserves these names, in any case, alone or before an extension.
    const std::string base = fold_case(name.substr(0, name.find('.')));
    static constexpr std::array<std::string_view, 4> plain{"con", "prn", "aux", "nul"};
    if (std::ranges::find(plain, base) != plain.end()) {
        return true;
    }
    return base.size() == 4 && (base.starts_with("com") || base.starts_with("lpt")) && base[3] >= '0' &&
           base[3] <= '9';
}

} // namespace

bool is_portable_footprint_item_name(std::string_view name) noexcept {
    // The member file, and its temporary sibling while it is written, must
    // fit a 255-byte file name.
    constexpr std::size_t max_file_name = 255;
    constexpr std::size_t temporary_suffix = std::string_view(".tmp").size();
    if (name.empty() || name == "." || name == ".." ||
        name.size() + footprint_item_extension.size() + temporary_suffix > max_file_name ||
        !detail::is_valid_utf8(name)) {
        return false;
    }
    constexpr std::string_view forbidden = "/\\:*?\"<>|";
    for (const char c : name) {
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f || forbidden.find(c) != std::string_view::npos) {
            return false;
        }
    }
    try {
        return !is_reserved_device_name(name);
    } catch (...) {
        return false;
    }
}

const FootprintLibraryItem* FootprintLibrary::find(std::string_view name) const {
    const auto it = std::ranges::find(items, name, &FootprintLibraryItem::name);
    return it == items.end() ? nullptr : &*it;
}

FootprintLibraryItem* FootprintLibrary::find(std::string_view name) {
    const auto it = std::ranges::find(items, name, &FootprintLibraryItem::name);
    return it == items.end() ? nullptr : &*it;
}

Result<void> create_footprint_library(const fs::path& directory) {
    const fs::path named = directory.has_filename() ? directory : directory.parent_path();
    if (named.extension() != footprint_library_suffix) {
        return std::unexpected(Error{ErrorCode::InvalidFileName, quoted(directory) + ": directory name must end in \"" +
                                                                     std::string(footprint_library_suffix) + "\""});
    }
    std::error_code ec;
    fs::create_directories(directory, ec);
    if (ec || !fs::is_directory(directory, ec)) {
        return std::unexpected(Error{ErrorCode::IoError, quoted(directory) + ": cannot create directory" +
                                                             (ec ? " (" + ec.message() + ")" : std::string())});
    }
    return {};
}

Result<std::vector<FootprintLibraryMember>> list_footprint_library(const fs::path& directory) {
    if (auto error = check_directory(directory)) {
        return std::unexpected(*error);
    }
    std::vector<FootprintLibraryMember> members;
    std::error_code ec;
    for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
        if (auto name = member_name(*it)) {
            members.push_back(FootprintLibraryMember{std::move(*name), it->path()});
        }
    }
    if (ec) {
        return std::unexpected(
            Error{ErrorCode::IoError, quoted(directory) + ": cannot list directory (" + ec.message() + ")"});
    }
    std::ranges::sort(members, {}, &FootprintLibraryMember::name);
    return members;
}

Result<ReadResult<FootprintLibrary>> read_footprint_library(const fs::path& directory, const ReadOptions& options) {
    auto members = list_footprint_library(directory);
    if (!members) {
        return std::unexpected(members.error());
    }
    ReadResult<FootprintLibrary> result;
    for (auto& member : *members) {
        auto read = read_footprint(member.path, options);
        if (!read) {
            if (options.validation == Validation::Strict) {
                return std::unexpected(read.error());
            }
            result.value.failures.push_back(
                FootprintLibraryFailure{std::move(member.name), std::move(member.path), read.error()});
            continue;
        }
        for (auto& diagnostic : read->diagnostics) {
            diagnostic.message = quoted(member.path) + ": " + diagnostic.message;
            result.diagnostics.push_back(std::move(diagnostic));
        }
        result.value.items.push_back(
            FootprintLibraryItem{std::move(member.name), std::move(member.path), std::move(read->value)});
    }
    if (options.validation == Validation::Lenient) {
        std::map<std::string, std::vector<std::string>> by_folded_name;
        for (const auto& item : result.value.items) {
            by_folded_name[fold_case(item.name)].push_back(item.name);
        }
        for (const auto& failure : result.value.failures) {
            by_folded_name[fold_case(failure.name)].push_back(failure.name);
        }
        for (auto& [folded, names] : by_folded_name) {
            if (names.size() < 2) {
                continue;
            }
            std::ranges::sort(names);
            std::string list;
            for (const auto& n : names) {
                list += (list.empty() ? "" : ", ") + quoted_name(n);
            }
            result.diagnostics.push_back(Error{ErrorCode::DuplicateEntry,
                                               quoted(directory) + ": item names " + list +
                                                   " differ only by case; the library is not portable to "
                                                   "case-insensitive filesystems"});
        }
    }
    return result;
}

Result<FootprintLibrary> read_footprint_library(const fs::path& directory) {
    auto result = read_footprint_library(directory, ReadOptions{});
    if (!result) {
        return std::unexpected(result.error());
    }
    return std::move(result->value);
}

Result<ReadResult<FootprintFile>> read_footprint_library_item(const fs::path& directory, std::string_view name,
                                                              const ReadOptions& options) {
    auto member = resolve_member(directory, name);
    if (!member) {
        return std::unexpected(member.error());
    }
    return read_footprint(member->path, options);
}

Result<FootprintFile> read_footprint_library_item(const fs::path& directory, std::string_view name) {
    auto result = read_footprint_library_item(directory, name, ReadOptions{});
    if (!result) {
        return std::unexpected(result.error());
    }
    return std::move(result->value);
}

Result<void> write_footprint_library_item(const fs::path& directory, std::string_view name,
                                          const FootprintFile& file, const WriteOptions& options) {
    if (options.keep_board_instance_data) {
        return std::unexpected(Error{ErrorCode::InvalidArgument,
                                     "footprint library items are written in library context; "
                                     "keep_board_instance_data must not be set"});
    }
    if (!is_portable_footprint_item_name(name)) {
        return std::unexpected(Error{ErrorCode::InvalidFileName,
                                     "footprint library item name " + quoted_name(name) +
                                         " is not a portable file-name stem"});
    }
    auto members = list_footprint_library(directory);
    if (!members) {
        return std::unexpected(members.error());
    }
    for (const auto& member : *members) {
        if (member.name != name && equal_ignoring_case(member.name, name)) {
            return std::unexpected(Error{ErrorCode::DuplicateEntry,
                                         quoted(directory) + ": item " + quoted_name(name) +
                                             " differs only by case from the existing item " +
                                             quoted_name(member.name)});
        }
    }
    FootprintFile item = file;
    item.footprint.lib_id = std::string(name);
    return write_footprint(member_path(directory, name), item, options);
}

Result<void> delete_footprint_library_item(const fs::path& directory, std::string_view name) {
    auto member = resolve_member(directory, name);
    if (!member) {
        return std::unexpected(member.error());
    }
    std::error_code ec;
    if (!fs::remove(member->path, ec) || ec) {
        return std::unexpected(Error{ErrorCode::IoError, quoted(member->path) + ": cannot delete file" +
                                                             (ec ? " (" + ec.message() + ")" : std::string())});
    }
    return {};
}

Result<void> delete_footprint_library(const fs::path& directory, bool remove_non_members) {
    if (auto error = check_directory(directory)) {
        return std::unexpected(*error);
    }
    if (!remove_non_members) {
        std::vector<std::string> others;
        std::error_code ec;
        for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
            if (!member_name(*it)) {
                others.push_back(to_utf8(it->path().filename()));
            }
        }
        if (ec) {
            return std::unexpected(
                Error{ErrorCode::IoError, quoted(directory) + ": cannot list directory (" + ec.message() + ")"});
        }
        if (!others.empty()) {
            std::ranges::sort(others);
            std::string list;
            for (const auto& other : others) {
                list += (list.empty() ? "" : ", ") + quoted_name(other);
            }
            return std::unexpected(Error{ErrorCode::InvalidArgument,
                                         quoted(directory) + ": not deleted: it holds entries that are not "
                                                             "footprint library members (" +
                                             list + ")"});
        }
    }
    std::error_code ec;
    fs::remove_all(directory, ec);
    if (ec) {
        return std::unexpected(
            Error{ErrorCode::IoError, quoted(directory) + ": cannot delete directory (" + ec.message() + ")"});
    }
    return {};
}

} // namespace kicad
