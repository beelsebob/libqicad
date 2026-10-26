// Symbol library directories (`.kicad_symdir`): listing, reading, checking,
// writing, packing and unpacking.  Each member is handled as a complete
// .kicad_sym file; inheritance is resolved across the whole library.
#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "detail/document_access.hpp"
#include "detail/paths.hpp"
#include "detail/reader.hpp"
#include "detail/symbol_library_member.hpp"
#include "kicad/io.hpp"

namespace kicad {

    namespace {

        namespace fs = std::filesystem;
        using detail::check_directory;
        using detail::from_utf8;
        using detail::quoted;
        using detail::quoted_name;
        using detail::to_utf8;

        fs::path member_path(const fs::path& directory, std::string_view file_name) {
            return directory / from_utf8(file_name);
        }

        /// Whether a directory entry is a member: a regular file (or a link to one)
        /// whose name ends in exactly `.kicad_sym`.
        bool is_member(const fs::directory_entry& entry) {
            if (!to_utf8(entry.path().filename()).ends_with(symbol_library_member_extension)) {
                return false;
            }
            std::error_code ec;
            return entry.is_regular_file(ec);
        }

        /// A member file name must denote a member file directly in the directory.
        std::optional<Error> check_member_file_name(std::string_view file_name) {
            const bool separator =
                file_name.find('/') != std::string_view::npos || file_name.find(static_cast<char>(fs::path::preferred_separator)) != std::string_view::npos;
            if (!file_name.ends_with(symbol_library_member_extension) || separator || file_name.find('\0') != std::string_view::npos ||
                !detail::is_valid_utf8(file_name)) {
                return Error{
                    ErrorCode::InvalidFileName, "symbol library member file name " + quoted_name(file_name) + " is not a file name ending in \"" +
                                                    std::string(symbol_library_member_extension) + "\""};
            }
            return std::nullopt;
        }

        /// Whether a member or failure is stored under `file_name`.
        template <class Range>
        bool has_file_name(const Range& range, std::string_view file_name) {
            return std::ranges::find_if(range, [&](const auto& item) { return item.file_name == file_name; }) != std::ranges::end(range);
        }

        /// Whether an entry is kept material: anything but a typed symbol or a
        /// comment.
        bool is_kept_material(const symbol_library::Entry& entry) {
            return std::holds_alternative<Unrecognized>(entry);
        }

        /// Storage problems of the model itself: unusable or repeated member file
        /// names, members that would replace an unread one, and removals of one.
        std::vector<Error> storage_problems(const SymbolLibraryDirectory& library) {
            std::vector<Error> problems;
            std::set<std::string_view> names;
            for (const auto& member : library.members()) {
                if (auto error = check_member_file_name(member.file_name)) {
                    problems.push_back(std::move(*error));
                }
                if (!names.insert(member.file_name).second) {
                    problems.push_back(Error{ErrorCode::DuplicateEntry, "more than one member is stored as " + quoted_name(member.file_name)});
                }
            }
            for (const auto& failure : library.failures()) {
                if (names.contains(failure.file_name)) {
                    problems.push_back(Error{
                        ErrorCode::DuplicateEntry, "member " + quoted_name(failure.file_name) + " could not be read; another member must not replace it"});
                }
            }
            for (const auto& removed : library.removed_members()) {
                if (auto error = check_member_file_name(removed)) {
                    problems.push_back(std::move(*error));
                } else if (has_file_name(library.failures(), removed)) {
                    problems.push_back(Error{ErrorCode::DuplicateEntry, "member " + quoted_name(removed) + " could not be read; it must not be deleted"});
                }
            }
            return problems;
        }

        const schematic::LibSymbol* typed_symbol(const symbol_library::Entry& entry) {
            return std::get_if<schematic::LibSymbol>(&entry);
        }

        /// The index in `library.symbols` of the typed symbol named `name`.
        std::optional<std::size_t> entry_index(const SymbolLibrary& library, std::string_view name) {
            for (std::size_t i = 0; i < library.symbols().size(); ++i) {
                if (const auto* s = typed_symbol(library.symbols()[i]); s && s->lib_id == name) {
                    return i;
                }
            }
            return std::nullopt;
        }

        /// Library-wide problems, in a fixed order: duplicate definitions (by name),
        /// then inheritance problems in member and file order, then cycles (by
        /// name).  `reading` adds which duplicate definition is used.
        std::vector<Error> library_problems(const SymbolLibraryDirectory& library, bool reading) {
            std::vector<Error> problems;

            std::map<std::string, std::vector<std::string_view>> defined_in;  // name -> member file names
            for (const auto& member : library.members()) {
                std::set<std::string_view> in_member;
                for (const auto& entry : member.library.symbols()) {
                    if (const auto* s = typed_symbol(entry); s && in_member.insert(s->lib_id).second) {
                        defined_in[s->lib_id].push_back(member.file_name);
                    }
                }
            }
            for (auto& [name, files] : defined_in) {
                if (files.size() < 2) {
                    continue;
                }
                std::ranges::sort(files);
                std::string list;
                for (const auto file : files) {
                    list += (list.empty() ? "" : ", ") + quoted_name(file);
                }
                problems.push_back(Error{
                    ErrorCode::DuplicateEntry,
                    "symbol " + quoted_name(name) + " is defined in more than one member (" + list + ")" +
                        (reading ? "; the definition in " + quoted_name(library.member_of(name)->file_name) + " is used" : std::string())});
            }

            for (const auto& member : library.members()) {
                const auto& entries = member.library.symbols();
                for (std::size_t i = 0; i < entries.size(); ++i) {
                    const auto* s = typed_symbol(entries[i]);
                    if (!s || !s->extends) {
                        continue;
                    }
                    const std::string where = quoted_name(member.file_name) + ": symbol " + quoted_name(s->lib_id) + " extends " + quoted_name(*s->extends);
                    if (const auto j = entry_index(member.library, *s->extends)) {
                        if (*j > i) {
                            problems.push_back(Error{ErrorCode::InvalidValue, where + ", which this member defines after it"});
                        }
                    } else if (!library.find(*s->extends)) {
                        problems.push_back(Error{ErrorCode::InvalidValue, where + ", which is not defined in this library"});
                    }
                }
            }

            // Each cycle is reported once, at its least name.
            const auto names = library.symbol_names();
            for (const auto& name : names) {
                const schematic::LibSymbol* start = library.find(name);
                std::string chain = quoted_name(name);
                const schematic::LibSymbol* current = start;
                bool least = true;
                for (std::size_t steps = 0; steps < names.size() && current && current->extends; ++steps) {
                    current = library.find(*current->extends);
                    if (!current) {
                        break;
                    }
                    chain += " -> " + quoted_name(current->lib_id);
                    if (current == start) {
                        if (least) {
                            problems.push_back(Error{
                                ErrorCode::InvalidValue,
                                quoted_name(library.member_of(name)->file_name) + ": symbol " + quoted_name(name) + " inherits from itself (" + chain + ")"});
                        }
                        break;
                    }
                    least = least && name < current->lib_id;
                }
            }
            return problems;
        }

        Error in_directory(const fs::path& directory, Error error) {
            error.message = quoted(directory) + ": " + error.message;
            return error;
        }

    }  // namespace

    std::string symbol_library_member_file_name(std::string_view symbol_name) {
        std::string out;
        for (const char c : symbol_name) {
            switch (c) {
                case '/':
                    out += "{slash}";
                    break;
                case '\\':
                    out += "{backslash}";
                    break;
                case '"':
                    out += "{dblquote}";
                    break;
                case '<':
                    out += "{lt}";
                    break;
                case '>':
                    out += "{gt}";
                    break;
                case '|':
                    out += "{bar}";
                    break;
                case ':':
                    out += "{colon}";
                    break;
                case '\t':
                    out += "{tab}";
                    break;
                case '\r':
                case '\n':
                    out += "{return}";
                    break;
                default:
                    out += c;
                    break;
            }
        }
        return out + std::string(symbol_library_member_extension);
    }

    const schematic::LibSymbol* SymbolLibraryDirectory::find(std::string_view name) const {
        const auto* member = member_of(name);
        return member ? member->library.find(name) : nullptr;
    }

    schematic::LibSymbol* SymbolLibraryDirectory::find(std::string_view name) {
        return const_cast<schematic::LibSymbol*>(std::as_const(*this).find(name));
    }

    const symbol_library_directory::Member* SymbolLibraryDirectory::member_of(std::string_view name) const {
        // The greatest file name wins.  Byte order of UTF-8 is the order of the
        // Unicode scalar values, and `members` order plays no part.
        const symbol_library_directory::Member* found = nullptr;
        for (const auto& member : members()) {
            if ((!found || member.file_name > found->file_name) && member.library.find(name)) {
                found = &member;
            }
        }
        return found;
    }

    symbol_library_directory::Member* SymbolLibraryDirectory::member_of(std::string_view name) {
        return const_cast<symbol_library_directory::Member*>(std::as_const(*this).member_of(name));
    }

    bool symbol_library_directory::Member::unchanged_in(const fs::path& directory) const {
        std::error_code ec;
        return source && source->library == library && fs::equivalent(source->path, member_path(directory, file_name), ec) && !ec;
    }

    std::vector<std::string> SymbolLibraryDirectory::symbol_names() const {
        std::set<std::string> names;
        for (const auto& member : members()) {
            for (const auto& entry : member.library.symbols()) {
                if (const auto* s = typed_symbol(entry)) {
                    names.insert(s->lib_id);
                }
            }
        }
        return {names.begin(), names.end()};
    }

    Result<void> SymbolLibraryDirectory::add_symbol(schematic::LibSymbol symbol) {
        if (const auto* member = member_of(symbol.lib_id)) {
            return std::unexpected(
                Error{ErrorCode::DuplicateEntry, "symbol " + quoted_name(symbol.lib_id) + " is already defined in member " + quoted_name(member->file_name)});
        }
        std::string file_name = symbol_library_member_file_name(symbol.lib_id);
        if (auto error = check_member_file_name(file_name)) {
            return std::unexpected(*error);
        }
        if (has_file_name(members(), file_name) || has_file_name(failures(), file_name)) {
            return std::unexpected(Error{
                ErrorCode::DuplicateEntry,
                "symbol " + quoted_name(symbol.lib_id) + " would be stored as " + quoted_name(file_name) + ", which is another member's file"});
        }
        symbol_library_directory::Member member{std::move(file_name), SymbolLibrary(), std::nullopt};
        member.library.symbols().emplace_back(std::move(symbol));
        const auto at = std::ranges::upper_bound(members(), member.file_name, {}, &symbol_library_directory::Member::file_name);
        members().insert(at, std::move(member));
        return {};
    }

    Result<bool> SymbolLibraryDirectory::remove_symbol(std::string_view name) {
        auto* member = member_of(name);
        if (!member) {
            return false;
        }
        const std::size_t index = *entry_index(member->library, name);
        auto& entries = member->library.symbols();
        const bool other_symbols =
            std::ranges::any_of(entries, [&](const symbol_library::Entry& entry) { return typed_symbol(entry) && &entry != &entries[index]; });
        if (!other_symbols) {
            if (std::ranges::any_of(entries, is_kept_material)) {
                return std::unexpected(Error{
                    ErrorCode::InvalidArgument, "symbol " + quoted_name(name) + " is the last symbol of member " + quoted_name(member->file_name) +
                                                    ", which also holds material this library keeps verbatim; removing "
                                                    "it would mean deleting or rewriting that material"});
            }
            if (!has_file_name(failures(), member->file_name)) {
                removed_members().push_back(member->file_name);
            }
            members().erase(members().begin() + (member - members().data()));
            return true;
        }
        entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(index));
        return true;
    }

    Result<void> create_symbol_library_directory(const fs::path& directory) {
        const fs::path named = directory.has_filename() ? directory : directory.parent_path();
        if (named.extension() != symbol_library_directory_suffix) {
            return std::unexpected(
                Error{ErrorCode::InvalidFileName, quoted(directory) + ": directory name must end in \"" + std::string(symbol_library_directory_suffix) + "\""});
        }
        std::error_code ec;
        fs::create_directories(directory, ec);
        if (ec || !fs::is_directory(directory, ec)) {
            return std::unexpected(
                Error{ErrorCode::IoError, quoted(directory) + ": cannot create directory" + (ec ? " (" + ec.message() + ")" : std::string())});
        }
        return {};
    }

    Result<std::vector<symbol_library_directory::MemberFile>> list_symbol_library_directory(const fs::path& directory) {
        if (auto error = check_directory(directory)) {
            return std::unexpected(*error);
        }
        std::vector<symbol_library_directory::MemberFile> members;
        std::error_code ec;
        for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
            if (is_member(*it)) {
                members.push_back(symbol_library_directory::MemberFile{to_utf8(it->path().filename()), it->path()});
            }
        }
        if (ec) {
            return std::unexpected(Error{ErrorCode::IoError, quoted(directory) + ": cannot list directory (" + ec.message() + ")"});
        }
        std::ranges::sort(members, {}, &symbol_library_directory::MemberFile::file_name);
        return members;
    }

    Result<ReadResult<SymbolLibraryDirectory>> read_symbol_library_directory(const fs::path& directory, const ReadOptions& options) {
        auto files = list_symbol_library_directory(directory);
        if (!files) {
            return std::unexpected(files.error());
        }
        ReadResult<SymbolLibraryDirectory> result;
        for (auto& file : *files) {
            auto read = detail::read_symbol_library_member(file.path, options);
            if (!read) {
                if (options.validation == Validation::Strict) {
                    return std::unexpected(read.error());
                }
                result.value.failures().push_back(symbol_library_directory::MemberFailure{std::move(file.file_name), read.error()});
                continue;
            }
            for (auto& diagnostic : read->diagnostics) {
                diagnostic.message = quoted(file.path) + ": " + diagnostic.message;
                result.diagnostics.push_back(std::move(diagnostic));
            }
            symbol_library_directory::Member member{std::move(file.file_name), std::move(read->value), std::nullopt};
            member.source = symbol_library_directory::MemberSource{std::move(file.path), member.library};
            result.value.members().push_back(std::move(member));
        }
        for (auto& problem : library_problems(result.value, /*reading=*/true)) {
            if (options.validation == Validation::Strict) {
                return std::unexpected(in_directory(directory, std::move(problem)));
            }
            result.diagnostics.push_back(in_directory(directory, std::move(problem)));
        }
        return result;
    }

    Result<SymbolLibraryDirectory> read_symbol_library_directory(const fs::path& directory) {
        auto result = read_symbol_library_directory(directory, ReadOptions{});
        if (!result) {
            return std::unexpected(result.error());
        }
        return std::move(result->value);
    }

    Result<void> write_symbol_library_directory(const fs::path& directory, const SymbolLibraryDirectory& library, const WriteOptions& options) {
        if (auto error = check_directory(directory)) {
            return std::unexpected(*error);
        }
        if (auto problems = storage_problems(library); !problems.empty()) {
            return std::unexpected(in_directory(directory, std::move(problems.front())));
        }
        if (options.validation == Validation::Strict) {
            if (auto problems = library_problems(library, /*reading=*/false); !problems.empty()) {
                return std::unexpected(in_directory(directory, std::move(problems.front())));
            }
        }

        // Members unchanged since they were read from these very files are not
        // rewritten.  Everything that can fail without touching a file is
        // checked first.
        std::vector<const symbol_library_directory::Member*> to_write;
        for (const auto& member : library.members()) {
            if (!member.unchanged_in(directory)) {
                to_write.push_back(&member);
            }
        }
        std::vector<std::string> texts;
        for (const auto* member : to_write) {
            auto text = serialize_symbol_library_member(member->library, options);
            if (!text) {
                return std::unexpected(Error{text.error().code, quoted(member_path(directory, member->file_name)) + ": " + text.error().message});
            }
            texts.push_back(std::move(*text));
        }
        auto existing = list_symbol_library_directory(directory);
        if (!existing) {
            return std::unexpected(existing.error());
        }
        for (const auto* member : to_write) {
            const fs::path path = member_path(directory, member->file_name);
            for (const auto& file : *existing) {
                std::error_code ec;
                if (file.file_name != member->file_name && fs::equivalent(path, file.path, ec) && !ec) {
                    return std::unexpected(Error{
                        ErrorCode::DuplicateEntry, quoted(directory) + ": member " + quoted_name(member->file_name) +
                                                       " would replace the existing member file " + quoted_name(file.file_name) + " on this filesystem"});
                }
            }
            if (auto error = detail::check_symbol_library_overwrite(path, options.allow_version_downgrade)) {
                return std::unexpected(*error);
            }
        }

        // Removed members' files are deleted only if they still hold nothing
        // that would be lost.
        std::vector<fs::path> to_delete;
        for (const auto& removed : library.removed_members()) {
            const fs::path path = member_path(directory, removed);
            std::error_code ec;
            if (has_file_name(library.members(), removed) || !fs::exists(path, ec)) {
                continue;
            }
            const auto read = detail::read_symbol_library_member(path, ReadOptions{.validation = Validation::Lenient});
            if (!read) {
                return std::unexpected(Error{ErrorCode::InvalidArgument, quoted(path) + ": not deleted: it cannot be read (" + read.error().message + ")"});
            }
            if (std::ranges::any_of(read->value.symbols(), is_kept_material)) {
                return std::unexpected(Error{
                    ErrorCode::InvalidArgument, quoted(path) + ": not deleted: it holds material this library keeps "
                                                               "verbatim"});
            }
            to_delete.push_back(path);
        }

        std::vector<fs::path> written;
        for (std::size_t i = 0; i < to_write.size(); ++i) {
            const fs::path path = member_path(directory, to_write[i]->file_name);
            for (const auto& earlier : written) {
                std::error_code ec;
                if (fs::equivalent(path, earlier, ec) && !ec) {
                    return std::unexpected(Error{
                        ErrorCode::DuplicateEntry, quoted(directory) + ": member " + quoted_name(to_write[i]->file_name) +
                                                       " would replace the member just written as " + quoted_name(to_utf8(earlier.filename())) +
                                                       " on this filesystem"});
                }
            }
            if (auto done = detail::write_file_atomically(path, detail::symbol_library_member_text(path, std::move(texts[i]), options)); !done) {
                return done;
            }
            written.push_back(path);
        }

        for (const auto& path : to_delete) {
            std::error_code ec;
            if (!fs::remove(path, ec) && ec) {
                return std::unexpected(Error{ErrorCode::IoError, quoted(path) + ": cannot delete file (" + ec.message() + ")"});
            }
        }
        return {};
    }

    std::vector<Error> validate_symbol_library_directory(const SymbolLibraryDirectory& library) {
        std::vector<Error> problems = storage_problems(library);
        for (const auto& member : library.members()) {
            for (auto& problem : detail::validate_symbol_library_member(member.library)) {
                problem.message = quoted_name(member.file_name) + ": " + problem.message;
                problems.push_back(std::move(problem));
            }
        }
        auto library_wide = library_problems(library, /*reading=*/false);
        problems.insert(problems.end(), std::make_move_iterator(library_wide.begin()), std::make_move_iterator(library_wide.end()));
        return problems;
    }

    Result<SymbolLibrary> pack_symbol_library_directory(const SymbolLibraryDirectory& library) {
        if (!library.failures().empty()) {
            return std::unexpected(Error{
                ErrorCode::ConversionRefused, "member " + quoted_name(library.failures().front().file_name) + " could not be read; packing would discard it"});
        }
        if (auto problems = library_problems(library, /*reading=*/false); !problems.empty()) {
            return std::unexpected(std::move(problems.front()));
        }
        auto packed = detail::blank<SymbolLibrary>();
        packed.version() = symbol_library::versions::oldest;
        std::set<std::string> emitted;
        std::map<std::string, std::vector<const symbol_library::Entry*>> waiting;  // parent -> derived symbols
        // Emits an entry, then whatever was waiting for it.
        const auto emit = [&](const symbol_library::Entry& first) {
            std::vector<const symbol_library::Entry*> pending{&first};
            while (!pending.empty()) {
                const symbol_library::Entry* entry = pending.back();
                pending.pop_back();
                packed.symbols().push_back(*entry);
                const auto* s = typed_symbol(*entry);
                if (!s) {
                    continue;
                }
                emitted.insert(s->lib_id);
                if (const auto it = waiting.find(s->lib_id); it != waiting.end()) {
                    pending.insert(pending.end(), it->second.rbegin(), it->second.rend());
                    waiting.erase(it);
                }
            }
        };
        for (const auto& member : library.members()) {
            packed.version() = std::max(packed.version(), member.library.version());
            packed.upgrade_blockers().insert(packed.upgrade_blockers().end(), member.library.upgrade_blockers().begin(),
                                             member.library.upgrade_blockers().end());
            packed.leading_comments().insert(packed.leading_comments().end(), member.library.leading_comments().begin(),
                                             member.library.leading_comments().end());
            packed.trailing_comments().insert(packed.trailing_comments().end(), member.library.trailing_comments().begin(),
                                              member.library.trailing_comments().end());
            for (const auto& entry : member.library.symbols()) {
                const auto* s = typed_symbol(entry);
                if (s && s->extends && !emitted.contains(*s->extends)) {
                    waiting[*s->extends].push_back(&entry);
                } else {
                    emit(entry);
                }
            }
        }
        if (library.members().empty()) {
            packed.version() = symbol_library::versions::current;
        }
        return packed;
    }

    Result<SymbolLibraryDirectory> unpack_symbol_library(const SymbolLibrary& library) {
        SymbolLibraryDirectory unpacked;
        std::map<std::string, std::string> stored_as;  // file name -> symbol name
        std::vector<symbol_library::Entry> pending;    // entries before the next symbol
        for (const auto& entry : library.symbols()) {
            const auto* s = typed_symbol(entry);
            if (!s) {
                pending.push_back(entry);
                continue;
            }
            std::string file_name = symbol_library_member_file_name(s->lib_id);
            if (auto error = check_member_file_name(file_name)) {
                return std::unexpected(*error);
            }
            if (const auto [it, inserted] = stored_as.emplace(file_name, s->lib_id); !inserted) {
                return std::unexpected(Error{
                    ErrorCode::DuplicateEntry,
                    "symbols " + quoted_name(it->second) + " and " + quoted_name(s->lib_id) + " would both be stored as " + quoted_name(file_name)});
            }
            symbol_library_directory::Member member{std::move(file_name), detail::blank<SymbolLibrary>(), std::nullopt};
            member.library.version() = library.version();
            member.library.upgrade_blockers() = library.upgrade_blockers();
            member.library.symbols() = std::move(pending);
            pending.clear();
            member.library.symbols().push_back(entry);
            unpacked.members().push_back(std::move(member));
        }
        if (unpacked.members().empty()) {
            const bool kept_material =
                std::ranges::any_of(pending, [](const symbol_library::Entry& entry) { return std::holds_alternative<Unrecognized>(entry); });
            if (kept_material) {
                return std::unexpected(Error{ErrorCode::ConversionRefused, "the library holds kept material but no symbol to store it with"});
            }
            return unpacked;
        }
        auto& last = unpacked.members().back().library;
        last.symbols().insert(last.symbols().end(), std::make_move_iterator(pending.begin()), std::make_move_iterator(pending.end()));
        unpacked.members().front().library.leading_comments() = library.leading_comments();
        last.trailing_comments() = library.trailing_comments();
        std::ranges::sort(unpacked.members(), {}, &symbol_library_directory::Member::file_name);
        return unpacked;
    }

}  // namespace kicad
