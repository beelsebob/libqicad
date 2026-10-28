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

#include "Detail/DocumentAccess.hpp"
#include "Detail/Paths.hpp"
#include "Detail/Reader.hpp"
#include "Detail/SymbolLibraryMember.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Indirect.hpp"
#include "KiCad/Schematic.hpp"
#include "KiCad/Symbol.hpp"
#include "KiCad/SymbolLibrary.hpp"
#include "KiCad/SymbolLibrary/Entry.hpp"
#include "KiCad/SymbolLibraryDirectory.hpp"
#include "KiCad/SymbolLibraryDirectory/Members.hpp"
#include "KiCad/Unrecognized.hpp"

namespace kicad {

    namespace {

        namespace fs = std::filesystem;
        using detail::checkDirectory;
        using detail::fromUtf8;
        using detail::quoted;
        using detail::quotedName;
        using detail::toUtf8;

        fs::path memberPath(const fs::path& directory, std::string_view fileName) {
            return directory / fromUtf8(fileName);
        }

        /// Whether a directory entry is a member: a regular file (or a link to one)
        /// whose name ends in exactly `.kicad_sym`.
        bool isMember(const fs::directory_entry& entry) {
            if (!toUtf8(entry.path().filename()).ends_with(symbolLibraryMemberExtension)) {
                return false;
            }
            std::error_code ec;
            return entry.is_regular_file(ec);
        }

        /// A member file name must denote a member file directly in the directory.
        std::optional<Error> checkMemberFileName(std::string_view fileName) {
            const bool separator =
                fileName.find('/') != std::string_view::npos || fileName.find(static_cast<char>(fs::path::preferred_separator)) != std::string_view::npos;
            if (!fileName.ends_with(symbolLibraryMemberExtension) || separator || fileName.find('\0') != std::string_view::npos ||
                !detail::isValidUtf8(fileName)) {
                return Error{
                    ErrorCode::InvalidFileName, "symbol library member file name " + quotedName(fileName) + " is not a file name ending in \"" +
                                                    std::string(symbolLibraryMemberExtension) + "\""};
            }
            return std::nullopt;
        }

        /// Whether a member or failure is stored under `fileName`.
        template <class Range>
        bool hasFileName(const Range& range, std::string_view fileName) {
            return std::ranges::find_if(range, [&](const auto& item) { return item.fileName == fileName; }) != std::ranges::end(range);
        }

        /// Whether an entry is kept material: anything but a typed symbol or a
        /// comment.
        bool isKeptMaterial(const symbolLibrary::Entry& entry) {
            return kicad::holdsAlternative<Unrecognized>(entry);
        }

        /// Storage problems of the model itself: unusable or repeated member file
        /// names, members that would replace an unread one, and removals of one.
        std::vector<Error> storageProblems(const SymbolLibraryDirectory& library) {
            std::vector<Error> problems;
            std::set<std::string_view> names;
            for (const auto& member : library.members()) {
                if (auto error = checkMemberFileName(member.fileName)) {
                    problems.push_back(std::move(*error));
                }
                if (!names.insert(member.fileName).second) {
                    problems.push_back(Error{ErrorCode::DuplicateEntry, "more than one member is stored as " + quotedName(member.fileName)});
                }
            }
            for (const auto& failure : library.failures()) {
                if (names.contains(failure.fileName)) {
                    problems.push_back(
                        Error{ErrorCode::DuplicateEntry, "member " + quotedName(failure.fileName) + " could not be read; another member must not replace it"});
                }
            }
            for (const auto& removed : library.removedMembers()) {
                if (auto error = checkMemberFileName(removed)) {
                    problems.push_back(std::move(*error));
                } else if (hasFileName(library.failures(), removed)) {
                    problems.push_back(Error{ErrorCode::DuplicateEntry, "member " + quotedName(removed) + " could not be read; it must not be deleted"});
                }
            }
            return problems;
        }

        const Symbol* typedSymbol(const symbolLibrary::Entry& entry) {
            return kicad::getIf<Symbol>(&entry);
        }

        /// The index in `library.symbols` of the typed symbol named `name`.
        std::optional<std::size_t> entryIndex(const symbolLibrary::Content& library, std::string_view name) {
            for (std::size_t i = 0; i < library.symbols.size(); ++i) {
                if (const auto* s = typedSymbol(library.symbols[i]); s && s->libraryId() == name) {
                    return i;
                }
            }
            return std::nullopt;
        }

        /// The index in `members` of the member SymbolLibraryDirectory::memberOf
        /// names: the greatest file name wins.  Byte order of UTF-8 is the order
        /// of the Unicode scalar values, and `members` order plays no part.
        std::optional<std::size_t> memberIndex(const std::vector<symbolLibraryDirectory::Member>& members, std::string_view name) {
            std::optional<std::size_t> found;
            for (std::size_t i = 0; i < members.size(); ++i) {
                if ((!found || members[i].fileName > members[*found].fileName) && entryIndex(members[i].library, name)) {
                    found = i;
                }
            }
            return found;
        }

        /// Library-wide problems, in a fixed order: duplicate definitions (by name),
        /// then inheritance problems in member and file order, then cycles (by
        /// name).  `reading` adds which duplicate definition is used.
        std::vector<Error> libraryProblems(const SymbolLibraryDirectory& library, bool reading) {
            std::vector<Error> problems;

            std::map<std::string, std::vector<std::string_view>> definedIn;  // name -> member file names
            for (const auto& member : library.members()) {
                std::set<std::string_view> inMember;
                for (const auto& entry : member.library.symbols) {
                    if (const auto* s = typedSymbol(entry); s && inMember.insert(s->libraryId()).second) {
                        definedIn[s->libraryId()].push_back(member.fileName);
                    }
                }
            }
            for (auto& [name, files] : definedIn) {
                if (files.size() < 2) {
                    continue;
                }
                std::ranges::sort(files);
                std::string list;
                for (const auto file : files) {
                    list += (list.empty() ? "" : ", ") + quotedName(file);
                }
                problems.push_back(Error{
                    ErrorCode::DuplicateEntry,
                    "symbol " + quotedName(name) + " is defined in more than one member (" + list + ")" +
                        (reading ? "; the definition in " + quotedName(library.memberOf(name)->fileName) + " is used" : std::string())});
            }

            for (const auto& member : library.members()) {
                const auto& entries = member.library.symbols;
                for (std::size_t i = 0; i < entries.size(); ++i) {
                    const auto* s = typedSymbol(entries[i]);
                    if (!s || !s->extends()) {
                        continue;
                    }
                    const std::string where = quotedName(member.fileName) + ": symbol " + quotedName(s->libraryId()) + " extends " + quotedName(*s->extends());
                    if (const auto j = entryIndex(member.library, *s->extends())) {
                        if (*j > i) {
                            problems.push_back(Error{ErrorCode::InvalidValue, where + ", which this member defines after it"});
                        }
                    } else if (!library.find(*s->extends())) {
                        problems.push_back(Error{ErrorCode::InvalidValue, where + ", which is not defined in this library"});
                    }
                }
            }

            // Each cycle is reported once, at its least name.
            const auto names = library.symbolNames();
            for (const auto& name : names) {
                const Symbol* start = library.find(name);
                std::string chain = quotedName(name);
                const Symbol* current = start;
                bool least = true;
                for (std::size_t steps = 0; steps < names.size() && current && current->extends(); ++steps) {
                    current = library.find(*current->extends());
                    if (!current) {
                        break;
                    }
                    chain += " -> " + quotedName(current->libraryId());
                    if (current == start) {
                        if (least) {
                            problems.push_back(Error{
                                ErrorCode::InvalidValue,
                                quotedName(library.memberOf(name)->fileName) + ": symbol " + quotedName(name) + " inherits from itself (" + chain + ")"});
                        }
                        break;
                    }
                    least = least && name < current->libraryId();
                }
            }
            return problems;
        }

        Error inDirectory(const fs::path& directory, Error error) {
            error.message = quoted(directory) + ": " + error.message;
            return error;
        }

    }  // namespace

    std::string symbolLibraryMemberFileName(std::string_view symbolName) {
        std::string out;
        for (const char c : symbolName) {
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
        return out + std::string(symbolLibraryMemberExtension);
    }

    const Symbol* SymbolLibraryDirectory::find(std::string_view name) const {
        const auto* member = memberOf(name);
        return member ? typedSymbol(member->library.symbols[*entryIndex(member->library, name)]) : nullptr;
    }

    const symbolLibraryDirectory::Member* SymbolLibraryDirectory::memberOf(std::string_view name) const {
        const auto index = memberIndex(members(), name);
        return index ? &members()[*index] : nullptr;
    }

    bool symbolLibraryDirectory::Member::unchangedIn(const fs::path& directory) const {
        std::error_code ec;
        return source && source->library == library && fs::equivalent(source->path, memberPath(directory, fileName), ec) && !ec;
    }

    std::vector<std::string> SymbolLibraryDirectory::symbolNames() const {
        std::set<std::string> names;
        for (const auto& member : members()) {
            for (const auto& entry : member.library.symbols) {
                if (const auto* s = typedSymbol(entry)) {
                    names.insert(s->libraryId());
                }
            }
        }
        return {names.begin(), names.end()};
    }

    Result<void> Mutable<SymbolLibraryDirectory>::addSymbol(Symbol symbol) {
        const auto& library = document();
        if (const auto* member = library.memberOf(symbol.libraryId())) {
            return std::unexpected(
                Error{ErrorCode::DuplicateEntry, "symbol " + quotedName(symbol.libraryId()) + " is already defined in member " + quotedName(member->fileName)});
        }
        std::string fileName = symbolLibraryMemberFileName(symbol.libraryId());
        if (auto error = checkMemberFileName(fileName)) {
            return std::unexpected(*error);
        }
        if (hasFileName(library.members(), fileName) || hasFileName(library.failures(), fileName)) {
            return std::unexpected(Error{
                ErrorCode::DuplicateEntry,
                "symbol " + quotedName(symbol.libraryId()) + " would be stored as " + quotedName(fileName) + ", which is another member's file"});
        }
        symbolLibraryDirectory::Member member{std::move(fileName), SymbolLibrary().content(), std::nullopt};
        member.library.symbols.emplace_back(std::move(symbol));
        const auto at = std::ranges::upper_bound(library.members(), member.fileName, {}, &symbolLibraryDirectory::Member::fileName);
        return insertMember(static_cast<std::size_t>(at - library.members().begin()), std::move(member)).transform([](ItemId) {});
    }

    Result<bool> Mutable<SymbolLibraryDirectory>::removeSymbol(std::string_view name) {
        const auto& library = document();
        const auto found = memberIndex(library.members(), name);
        if (!found) {
            return false;
        }
        const auto& member = library.members()[*found];
        const auto id = library.memberIds()[*found];
        const std::size_t index = *entryIndex(member.library, name);
        const auto& entries = member.library.symbols;
        const bool otherSymbols =
            std::ranges::any_of(entries, [&](const symbolLibrary::Entry& entry) { return typedSymbol(entry) && &entry != &entries[index]; });
        if (!otherSymbols) {
            if (std::ranges::any_of(entries, isKeptMaterial)) {
                return std::unexpected(Error{
                    ErrorCode::InvalidArgument, "symbol " + quotedName(name) + " is the last symbol of member " + quotedName(member.fileName) +
                                                    ", which also holds material this library keeps verbatim; removing "
                                                    "it would mean deleting or rewriting that material"});
            }
            if (!hasFileName(library.failures(), member.fileName)) {
                addRemovedMember(member.fileName);
            }
            if (auto removed = removeMember(id); !removed) {
                return std::unexpected(removed.error());
            }
            return true;
        }
        auto changed = member;
        changed.library.symbols.erase(changed.library.symbols.begin() + static_cast<std::ptrdiff_t>(index));
        if (auto replaced = replaceMember(id, std::move(changed)); !replaced) {
            return std::unexpected(replaced.error());
        }
        return true;
    }

    Result<void> SymbolLibraryDirectory::create(const fs::path& directory) {
        const fs::path named = directory.has_filename() ? directory : directory.parent_path();
        if (named.extension() != symbolLibraryDirectorySuffix) {
            return std::unexpected(
                Error{ErrorCode::InvalidFileName, quoted(directory) + ": directory name must end in \"" + std::string(symbolLibraryDirectorySuffix) + "\""});
        }
        std::error_code ec;
        fs::create_directories(directory, ec);
        if (ec || !fs::is_directory(directory, ec)) {
            return std::unexpected(
                Error{ErrorCode::IoError, quoted(directory) + ": cannot create directory" + (ec ? " (" + ec.message() + ")" : std::string())});
        }
        return {};
    }

    Result<std::vector<symbolLibraryDirectory::MemberFile>> SymbolLibraryDirectory::list(const fs::path& directory) {
        if (auto error = checkDirectory(directory)) {
            return std::unexpected(*error);
        }
        std::vector<symbolLibraryDirectory::MemberFile> members;
        std::error_code ec;
        for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
            if (isMember(*it)) {
                members.push_back(symbolLibraryDirectory::MemberFile{toUtf8(it->path().filename()), it->path()});
            }
        }
        if (ec) {
            return std::unexpected(Error{ErrorCode::IoError, quoted(directory) + ": cannot list directory (" + ec.message() + ")"});
        }
        std::ranges::sort(members, {}, &symbolLibraryDirectory::MemberFile::fileName);
        return members;
    }

    Result<ReadResult<SymbolLibraryDirectory>> SymbolLibraryDirectory::read(const fs::path& directory, const ReadOptions& options) {
        auto files = SymbolLibraryDirectory::list(directory);
        if (!files) {
            return std::unexpected(files.error());
        }
        ReadResult<SymbolLibraryDirectory> result;
        symbolLibraryDirectory::Content content;
        for (auto& file : *files) {
            auto read = detail::readSymbolLibraryMember(file.path, options);
            if (!read) {
                if (options.validation == Validation::Strict) {
                    return std::unexpected(read.error());
                }
                content.failures.push_back(symbolLibraryDirectory::MemberFailure{std::move(file.fileName), read.error()});
                continue;
            }
            for (auto& diagnostic : read->diagnostics) {
                diagnostic.message = quoted(file.path) + ": " + diagnostic.message;
                result.diagnostics.push_back(std::move(diagnostic));
            }
            symbolLibraryDirectory::Member member{std::move(file.fileName), read->value.content(), std::nullopt};
            member.source = symbolLibraryDirectory::MemberSource{std::move(file.path), member.library};
            content.members.push_back(std::move(member));
        }
        result.value = SymbolLibraryDirectory(std::move(content));
        for (auto& problem : libraryProblems(result.value, /*reading=*/true)) {
            if (options.validation == Validation::Strict) {
                return std::unexpected(inDirectory(directory, std::move(problem)));
            }
            result.diagnostics.push_back(inDirectory(directory, std::move(problem)));
        }
        result.value.markSaved();
        return result;
    }

    Result<SymbolLibraryDirectory> SymbolLibraryDirectory::read(const fs::path& directory) {
        auto result = SymbolLibraryDirectory::read(directory, ReadOptions{});
        if (!result) {
            return std::unexpected(result.error());
        }
        return std::move(result->value);
    }

    Result<void> SymbolLibraryDirectory::write(const fs::path& directory, const WriteOptions& options) const {
        const auto& library = *this;
        if (auto error = checkDirectory(directory)) {
            return std::unexpected(*error);
        }
        if (auto problems = storageProblems(library); !problems.empty()) {
            return std::unexpected(inDirectory(directory, std::move(problems.front())));
        }
        if (options.validation == Validation::Strict) {
            if (auto problems = libraryProblems(library, /*reading=*/false); !problems.empty()) {
                return std::unexpected(inDirectory(directory, std::move(problems.front())));
            }
        }

        // Members unchanged since they were read from these very files are not
        // rewritten.  Everything that can fail without touching a file is
        // checked first.
        std::vector<const symbolLibraryDirectory::Member*> toWrite;
        for (const auto& member : library.members()) {
            if (!member.unchangedIn(directory)) {
                toWrite.push_back(&member);
            }
        }
        std::vector<std::string> texts;
        for (const auto* member : toWrite) {
            auto text = SymbolLibrary(member->library).serializeAsMember(options);
            if (!text) {
                return std::unexpected(Error{text.error().code, quoted(memberPath(directory, member->fileName)) + ": " + text.error().message});
            }
            texts.push_back(std::move(*text));
        }
        auto existing = SymbolLibraryDirectory::list(directory);
        if (!existing) {
            return std::unexpected(existing.error());
        }
        for (const auto* member : toWrite) {
            const fs::path path = memberPath(directory, member->fileName);
            for (const auto& file : *existing) {
                std::error_code ec;
                if (file.fileName != member->fileName && fs::equivalent(path, file.path, ec) && !ec) {
                    return std::unexpected(Error{
                        ErrorCode::DuplicateEntry, quoted(directory) + ": member " + quotedName(member->fileName) + " would replace the existing member file " +
                                                       quotedName(file.fileName) + " on this filesystem"});
                }
            }
            if (auto error = detail::checkSymbolLibraryOverwrite(path, options.allowVersionDowngrade)) {
                return std::unexpected(*error);
            }
        }

        // Removed members' files are deleted only if they still hold nothing
        // that would be lost.
        std::vector<fs::path> toDelete;
        for (const auto& removed : library.removedMembers()) {
            const fs::path path = memberPath(directory, removed);
            std::error_code ec;
            if (hasFileName(library.members(), removed) || !fs::exists(path, ec)) {
                continue;
            }
            const auto read = detail::readSymbolLibraryMember(path, ReadOptions{.validation = Validation::Lenient});
            if (!read) {
                return std::unexpected(Error{ErrorCode::InvalidArgument, quoted(path) + ": not deleted: it cannot be read (" + read.error().message + ")"});
            }
            if (std::ranges::any_of(read->value.symbols(), isKeptMaterial)) {
                return std::unexpected(Error{
                    ErrorCode::InvalidArgument, quoted(path) + ": not deleted: it holds material this library keeps "
                                                               "verbatim"});
            }
            toDelete.push_back(path);
        }

        std::vector<fs::path> written;
        for (std::size_t i = 0; i < toWrite.size(); ++i) {
            const fs::path path = memberPath(directory, toWrite[i]->fileName);
            for (const auto& earlier : written) {
                std::error_code ec;
                if (fs::equivalent(path, earlier, ec) && !ec) {
                    return std::unexpected(Error{
                        ErrorCode::DuplicateEntry, quoted(directory) + ": member " + quotedName(toWrite[i]->fileName) +
                                                       " would replace the member just written as " + quotedName(toUtf8(earlier.filename())) +
                                                       " on this filesystem"});
                }
            }
            if (auto done = detail::writeFileAtomically(path, detail::symbolLibraryMemberText(path, std::move(texts[i]), options)); !done) {
                return done;
            }
            written.push_back(path);
        }

        for (const auto& path : toDelete) {
            std::error_code ec;
            if (!fs::remove(path, ec) && ec) {
                return std::unexpected(Error{ErrorCode::IoError, quoted(path) + ": cannot delete file (" + ec.message() + ")"});
            }
        }
        markSaved();
        return {};
    }

    std::vector<Error> SymbolLibraryDirectory::validate() const {
        const auto& library = *this;
        std::vector<Error> problems = storageProblems(library);
        for (const auto& member : library.members()) {
            for (auto& problem : detail::validateSymbolLibraryMember(SymbolLibrary(member.library))) {
                problem.message = quotedName(member.fileName) + ": " + problem.message;
                problems.push_back(std::move(problem));
            }
        }
        auto libraryWide = libraryProblems(library, /*reading=*/false);
        problems.insert(problems.end(), std::make_move_iterator(libraryWide.begin()), std::make_move_iterator(libraryWide.end()));
        return problems;
    }

    Result<SymbolLibrary> SymbolLibraryDirectory::pack() const {
        const auto& library = *this;
        if (!library.failures().empty()) {
            return std::unexpected(Error{
                ErrorCode::ConversionRefused, "member " + quotedName(library.failures().front().fileName) + " could not be read; packing would discard it"});
        }
        if (auto problems = libraryProblems(library, /*reading=*/false); !problems.empty()) {
            return std::unexpected(std::move(problems.front()));
        }
        symbolLibrary::Content packed;
        packed.version = symbolLibrary::versions::oldest;
        std::set<std::string> emitted;
        std::map<std::string, std::vector<const symbolLibrary::Entry*>> waiting;  // parent -> derived symbols
        // Emits an entry, then whatever was waiting for it.
        const auto emit = [&](const symbolLibrary::Entry& first) {
            std::vector<const symbolLibrary::Entry*> pending{&first};
            while (!pending.empty()) {
                const symbolLibrary::Entry* entry = pending.back();
                pending.pop_back();
                packed.symbols.push_back(*entry);
                const auto* s = typedSymbol(*entry);
                if (!s) {
                    continue;
                }
                emitted.insert(s->libraryId());
                if (const auto it = waiting.find(s->libraryId()); it != waiting.end()) {
                    pending.insert(pending.end(), it->second.rbegin(), it->second.rend());
                    waiting.erase(it);
                }
            }
        };
        for (const auto& member : library.members()) {
            packed.version = std::max(packed.version, member.library.version);
            packed.leadingComments.insert(packed.leadingComments.end(), member.library.leadingComments.begin(), member.library.leadingComments.end());
            packed.trailingComments.insert(packed.trailingComments.end(), member.library.trailingComments.begin(),
                                             member.library.trailingComments.end());
            for (const auto& entry : member.library.symbols) {
                const auto* s = typedSymbol(entry);
                if (s && s->extends() && !emitted.contains(*s->extends())) {
                    waiting[*s->extends()].push_back(&entry);
                } else {
                    emit(entry);
                }
            }
        }
        if (library.members().empty()) {
            packed.version = symbolLibrary::versions::current;
        }
        return SymbolLibrary(std::move(packed));
    }

    Result<SymbolLibraryDirectory> SymbolLibrary::unpack() const {
        const auto& library = *this;
        symbolLibraryDirectory::Content unpacked;
        std::map<std::string, std::string> storedAs;  // file name -> symbol name
        std::vector<symbolLibrary::Entry> pending;    // entries before the next symbol
        for (const auto& entry : library.symbols()) {
            const auto* s = typedSymbol(entry);
            if (!s) {
                pending.push_back(entry);
                continue;
            }
            std::string fileName = symbolLibraryMemberFileName(s->libraryId());
            if (auto error = checkMemberFileName(fileName)) {
                return std::unexpected(*error);
            }
            if (const auto [it, inserted] = storedAs.emplace(fileName, s->libraryId()); !inserted) {
                return std::unexpected(Error{
                    ErrorCode::DuplicateEntry,
                    "symbols " + quotedName(it->second) + " and " + quotedName(s->libraryId()) + " would both be stored as " + quotedName(fileName)});
            }
            symbolLibraryDirectory::Member member{std::move(fileName), symbolLibrary::Content{}, std::nullopt};
            member.library.version = library.version();
            member.library.symbols = std::move(pending);
            pending.clear();
            member.library.symbols.push_back(entry);
            unpacked.members.push_back(std::move(member));
        }
        if (unpacked.members.empty()) {
            const bool keptMaterial =
                std::ranges::any_of(pending, [](const symbolLibrary::Entry& entry) { return kicad::holdsAlternative<Unrecognized>(entry); });
            if (keptMaterial) {
                return std::unexpected(Error{ErrorCode::ConversionRefused, "the library holds kept material but no symbol to store it with"});
            }
            return SymbolLibraryDirectory(std::move(unpacked));
        }
        auto& last = unpacked.members.back().library;
        last.symbols.insert(last.symbols.end(), std::make_move_iterator(pending.begin()), std::make_move_iterator(pending.end()));
        unpacked.members.front().library.leadingComments = library.leadingComments();
        last.trailingComments = library.trailingComments();
        std::ranges::sort(unpacked.members, {}, &symbolLibraryDirectory::Member::fileName);
        return SymbolLibraryDirectory(std::move(unpacked));
    }

}  // namespace kicad
