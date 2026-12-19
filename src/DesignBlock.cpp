/// @file
/// Design blocks (`.kicad_block` directories) and design-block libraries:
/// metadata (`NAME.json`) reading and writing, listing, reading, writing and
/// deleting blocks.  Payloads are handled as standalone .kicad_sch and
/// .kicad_pcb files.
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "Detail/Board.hpp"
#include "Detail/Files.hpp"
#include "Detail/Layout.hpp"
#include "Detail/Paths.hpp"
#include "Detail/Reader.hpp"
#include "Detail/Unicode.hpp"
#include "Detail/Writer.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/DesignBlock.hpp"
#include "QiCad/DesignBlock/Metadata.hpp"
#include "QiCad/DesignBlock/Reading.hpp"
#include "QiCad/DesignBlockLibrary.hpp"
#include "QiCad/DesignBlockLibrary/Members.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Schematic.hpp"

namespace qicad {
    namespace {

        namespace fs = std::filesystem;
        using namespace detail;

        constexpr std::string_view schematicExtension = ".kicad_sch";
        constexpr std::string_view boardExtension = ".kicad_pcb";
        constexpr std::string_view metadataExtension = ".json";

        /// Used only for portability warnings, never for block identity: names with
        /// the same key differ only in case or Unicode normalization.  A name that
        /// is not UTF-8 is its own key, distinct from every UTF-8 one.
        std::u32string portabilityKey(std::string_view name) {
            if (auto key = canonicalCaselessKey(name)) {
                return std::move(*key);
            }
            std::u32string key(1, static_cast<char32_t>(0x110000));
            for (const char c : name) {
                key.push_back(static_cast<unsigned char>(c));
            }
            return key;
        }

        std::string joinNames(const std::vector<std::string>& names) {
            std::string list;
            for (const auto& name : names) {
                list += (list.empty() ? "" : ", ") + quotedName(name);
            }
            return list;
        }

        Error prefixed(const fs::path& path, Error error) {
            error.message = quoted(path) + ": " + error.message;
            return error;
        }

        /// `name` + extension, inside `directory`.
        fs::path blockFile(const fs::path& directory, std::string_view name, std::string_view extension) {
            return directory / fromUtf8(std::string(name) + std::string(extension));
        }

        bool pathExists(const fs::path& path) {
            std::error_code ec;
            return fs::symlink_status(path, ec).type() != fs::file_type::not_found;
        }

        /// What is at a payload or metadata name.
        enum class Presence {
            Absent,  ///< Nothing, or a dangling link.
            File,    ///< A regular file, or a link to one: the file is present.
            Other,   ///< Anything else (a directory, a device, an unreadable entry): an error.
        };

        Presence presence(const fs::path& path) {
            std::error_code ec;
            switch (fs::status(path, ec).type()) {
                case fs::file_type::regular:
                    return Presence::File;
                case fs::file_type::not_found:
                    return Presence::Absent;
                default:
                    return Presence::Other;
            }
        }

        // --- converting between JSON object orders --------------------------------------

        /// The same value with the other object representation.  Member order is
        /// kept where the target keeps order.
        template <class To, class From>
        To convert(const From& value) {
            switch (value.type()) {
                case From::value_t::object: {
                    To out = To::object();
                    for (const auto& [key, member] : value.items()) {
                        out[key] = convert<To>(member);
                    }
                    return out;
                }
                case From::value_t::array: {
                    To out = To::array();
                    for (const auto& element : value) {
                        out.push_back(convert<To>(element));
                    }
                    return out;
                }
                case From::value_t::string:
                    return value.template get<std::string>();
                case From::value_t::boolean:
                    return value.template get<bool>();
                case From::value_t::number_integer:
                    return value.template get<std::int64_t>();
                case From::value_t::number_unsigned:
                    return value.template get<std::uint64_t>();
                case From::value_t::number_float:
                    return value.template get<double>();
                default:
                    return nullptr;
            }
        }

        // --- metadata --------------------------------------------------------------------

        constexpr std::string_view descriptionKey = "description";
        constexpr std::string_view keywordsKey = "keywords";
        constexpr std::string_view fieldsKey = "fields";

        bool isKnownMember(std::string_view key) {
            return key == descriptionKey || key == keywordsKey || key == fieldsKey;
        }

        /// Every field name used more than once, as a problem at its later entry.
        std::vector<Error> duplicateFields(const designBlock::Metadata& metadata) {
            std::vector<Error> problems;
            std::set<std::string_view> seen;
            for (const auto& field : metadata.fields) {
                if (!seen.insert(field.name).second) {
                    problems.push_back(Error{
                        ErrorCode::DuplicateEntry,
                        displayPath(childPath("/fields", field.name)) + ": field name " + quotedName(field.name) + " is used more than once"});
                }
            }
            return problems;
        }

        /// `description`, `keywords` and `fields`, in that order, then the kept
        /// members in their order.  A known member still at its default whose name
        /// `extra` also holds (one lenient reading rejected) is written from `extra`,
        /// so that strict validation reports it.  Duplicate field names are not
        /// checked here.
        Result<OrderedJson> encodeMetadata(const designBlock::Metadata& metadata) {
            if (!metadata.extra.is_null() && !metadata.extra.is_object()) {
                return std::unexpected(
                    Error{ErrorCode::TypeMismatch, displayPath("") + ": `extra` must be a JSON object, found " + describe(convert<Json>(metadata.extra))});
            }
            const OrderedJson extra = metadata.extra.is_null() ? OrderedJson::object() : metadata.extra;
            const auto kept = [&](std::string_view key, bool unset) -> const OrderedJson* {
                const auto it = extra.find(std::string(key));
                return unset && it != extra.end() ? &*it : nullptr;
            };
            OrderedJson out = OrderedJson::object();
            const std::string description(descriptionKey);
            const std::string keywords(keywordsKey);
            const std::string fields(fieldsKey);
            if (const OrderedJson* value = kept(descriptionKey, metadata.description.empty())) {
                out[description] = *value;
            } else {
                out[description] = metadata.description;
            }
            if (const OrderedJson* value = kept(keywordsKey, metadata.keywords.empty())) {
                out[keywords] = *value;
            } else {
                out[keywords] = metadata.keywords;
            }
            if (const OrderedJson* value = kept(fieldsKey, metadata.fields.empty())) {
                out[fields] = *value;
            } else {
                OrderedJson object = OrderedJson::object();
                for (const auto& field : metadata.fields) {
                    object[field.name] = field.value;
                }
                out[fields] = std::move(object);
            }
            for (const auto& [key, value] : extra.items()) {
                if (!isKnownMember(key)) {
                    out[key] = value;
                }
            }
            return out;
        }

        Result<std::string> dumpMetadata(const OrderedJson& document, int indent) {
            if (auto error = checkRepresentable(convert<Json>(document))) {
                return std::unexpected(*error);
            }
            try {
                std::string text = document.dump(indent, ' ', /*ensure_ascii=*/false, OrderedJson::error_handler_t::strict);
                text.push_back('\n');
                return text;
            } catch (const OrderedJson::exception& e) {
                return std::unexpected(Error{ErrorCode::InvalidEncoding, e.what()});
            }
        }

        /// Read `NAME.json` at `path`.  Errors and diagnostics name the file.
        Result<ReadResult<designBlock::Metadata>> readMetadataFile(const fs::path& path, const ReadOptions& options) {
            auto text = readFile(path);
            if (!text) {
                return std::unexpected(text.error());
            }
            auto result = designBlock::Metadata::parse(*text, options);
            if (!result) {
                return std::unexpected(prefixed(path, result.error()));
            }
            for (auto& diagnostic : result->diagnostics) {
                diagnostic = prefixed(path, std::move(diagnostic));
            }
            return result;
        }

        // --- block directories -----------------------------------------------------------

        /// The block name of a library entry, or nothing if it is not a block: a
        /// directory (or a link to one) whose name ends exactly in `.kicad_block`.
        /// The suffix is removed once.  The name may be invalid (even empty).
        std::optional<std::string> memberName(const fs::directory_entry& entry) {
            const std::string fileName = toUtf8(entry.path().filename());
            if (!fileName.ends_with(designBlockSuffix)) {
                return std::nullopt;
            }
            std::error_code ec;
            if (!entry.is_directory(ec)) {
                return std::nullopt;
            }
            return fileName.substr(0, fileName.size() - designBlockSuffix.size());
        }

        designBlockLibrary::Member describeMember(std::string name, fs::path path) {
            designBlockLibrary::Member member{std::move(name), std::move(path)};
            member.hasSchematic = presence(member.schematicPath()) == Presence::File;
            member.hasBoard = presence(member.boardPath()) == Presence::File;
            member.hasMetadata = presence(member.metadataPath()) == Presence::File;
            return member;
        }

        /// A name that cannot denote a block directory directly inside a library.
        std::optional<Error> checkLookupName(std::string_view name) {
            const bool separator =
                name.find('/') != std::string_view::npos || name.find(static_cast<char>(fs::path::preferred_separator)) != std::string_view::npos;
            if (name.empty() || separator || name.find('\0') != std::string_view::npos) {
                return Error{ErrorCode::InvalidArgument, "design block name " + quotedName(name) + " is not a directory name"};
            }
            return std::nullopt;
        }

        /// The block named exactly `name`.
        Result<designBlockLibrary::Member> resolveMember(const fs::path& directory, std::string_view name) {
            if (auto error = checkLookupName(name)) {
                return std::unexpected(*error);
            }
            auto members = DesignBlockLibrary::list(directory);
            if (!members) {
                return std::unexpected(members.error());
            }
            if (const auto it = std::ranges::find(*members, name, &designBlockLibrary::Member::name); it != members->end()) {
                return std::move(*it);
            }
            return std::unexpected(Error{ErrorCode::IoError, quoted(directory) + ": the library has no design block " + quotedName(name)});
        }

        /// Read one block.  An invalid name or a block directory that is not a
        /// directory fails in both modes; anything else fails strictly and is
        /// recorded on the item leniently.
        Result<ReadResult<designBlockLibrary::Item>> readMember(designBlockLibrary::Member member, const ReadOptions& options, designBlock::Parts parts) {
            if (!isValidDesignBlockName(member.name)) {
                return std::unexpected(Error{
                    ErrorCode::InvalidValue, quoted(member.path) + ": design block name " + quotedName(member.name) +
                                                 " is not valid (it must be nonempty and contain none of < > \" \\ : "
                                                 "tab, line feed or carriage return)"});
            }
            if (auto error = checkDirectory(member.path)) {
                return std::unexpected(*error);
            }
            const bool strict = options.validation == Validation::Strict;
            ReadResult<designBlockLibrary::Item> result;
            designBlockLibrary::Item& item = result.value;
            item.hasSchematic = member.hasSchematic;
            item.hasBoard = member.hasBoard;
            item.hasMetadata = member.hasMetadata;
            const auto problem = [&](designBlock::Part part, Error error) -> bool {
                if (strict) {
                    return false;
                }
                item.problems.push_back(designBlock::Problem{part, std::move(error)});
                return true;
            };
            const auto takeDiagnostics = [&](const fs::path& path, std::vector<Error>& diagnostics) {
                for (auto& diagnostic : diagnostics) {
                    result.diagnostics.push_back(prefixed(path, std::move(diagnostic)));
                }
            };

            // Only a regular file can be a payload or the metadata.
            for (const auto& [part, path] :
                 {std::pair{designBlock::Part::Schematic, member.schematicPath()}, std::pair{designBlock::Part::Board, member.boardPath()},
                  std::pair{designBlock::Part::Metadata, member.metadataPath()}}) {
                if (presence(path) != Presence::Other) {
                    continue;
                }
                Error error{ErrorCode::IoError, quoted(path) + ": not a regular file, so it cannot be the design block's " + std::string(to_string(part))};
                if (!problem(part, error)) {
                    return std::unexpected(std::move(error));
                }
            }
            if (!member.hasSchematic && !member.hasBoard) {
                Error error{
                    ErrorCode::MissingRequiredField, quoted(member.path) + ": the design block has neither a schematic (" +
                                                         toUtf8(member.schematicPath().filename()) + ") nor a board (" + toUtf8(member.boardPath().filename()) +
                                                         ")"};
                if (!problem(designBlock::Part::Directory, error)) {
                    return std::unexpected(std::move(error));
                }
            }
            if (member.hasMetadata) {
                if (auto metadata = readMetadataFile(member.metadataPath(), options)) {
                    item.block.metadata = std::move(metadata->value);
                    result.diagnostics.insert(result.diagnostics.end(), std::make_move_iterator(metadata->diagnostics.begin()),
                                              std::make_move_iterator(metadata->diagnostics.end()));
                } else if (!problem(designBlock::Part::Metadata, metadata.error())) {
                    return std::unexpected(metadata.error());
                }
            }
            if (parts.schematic && member.hasSchematic) {
                const fs::path path = member.schematicPath();
                if (auto schematic = Schematic::read(path, options)) {
                    item.block.schematic = schematic->value.content();
                    takeDiagnostics(path, schematic->diagnostics);
                } else if (!problem(designBlock::Part::Schematic, schematic.error())) {
                    return std::unexpected(schematic.error());
                }
            }
            if (parts.board && member.hasBoard) {
                const fs::path path = member.boardPath();
                if (auto board = Board::read(path, options)) {
                    item.block.board = board->value.contentWithFills();
                    takeDiagnostics(path, board->diagnostics);
                } else if (!problem(designBlock::Part::Board, board.error())) {
                    return std::unexpected(board.error());
                }
            }
            item.name = std::move(member.name);
            item.path = std::move(member.path);
            return result;
        }

        /// The name of the block directory `path` (which may end in a separator).
        Result<std::string> blockDirectoryName(const fs::path& path) {
            const std::string fileName = toUtf8((path.has_filename() ? path : path.parent_path()).filename());
            if (!fileName.ends_with(designBlockSuffix)) {
                return std::unexpected(
                    Error{ErrorCode::InvalidFileName, quoted(path) + ": directory name must end in \"" + std::string(designBlockSuffix) + "\""});
            }
            return fileName.substr(0, fileName.size() - designBlockSuffix.size());
        }

        /// A sibling of `target` that readers never take for a block, and that does
        /// not exist yet.
        fs::path stagingPath(const fs::path& target) {
            std::random_device random;
            std::uniform_int_distribution<std::uint32_t> digits;
            fs::path path;
            do {
                path = target.parent_path() / fromUtf8("." + toUtf8(target.filename()) + ".staging-" + std::to_string(digits(random)));
            } while (pathExists(path));
            return path;
        }

        /// The serialized files of a block, as `(extension, text)`; a payload the
        /// block does not have has no text.
        struct BlockFiles {
            std::optional<std::string> schematic;
            std::optional<std::string> board;
            std::string metadata;
        };

        Result<BlockFiles> serializeBlock(const fs::path& target, std::string_view name, const DesignBlock& block, const WriteOptions& options) {
            BlockFiles files;
            if (block.schematic()) {
                auto text = Schematic(*block.schematic()).serialize(options);
                if (!text) {
                    return std::unexpected(prefixed(blockFile(target, name, schematicExtension), text.error()));
                }
                files.schematic = std::move(*text);
            }
            if (block.board()) {
                auto text = Board(*block.board()).serialize(options);
                if (!text) {
                    return std::unexpected(prefixed(blockFile(target, name, boardExtension), text.error()));
                }
                files.board = std::move(*text);
            }
            auto text = block.metadata().serialize(options);
            if (!text) {
                return std::unexpected(prefixed(blockFile(target, name, metadataExtension), text.error()));
            }
            files.metadata = std::move(*text);
            return files;
        }

        /// Write the block's files into the existing directory `target`, each one
        /// atomically and keeping the layout of the file it replaces, and remove a
        /// payload file the block does not have.
        Result<void> updateBlock(const fs::path& target, std::string_view name, BlockFiles files, const WriteOptions& options) {
            const bool allowDowngrade = options.allowVersionDowngrade;
            const fs::path schematic = blockFile(target, name, schematicExtension);
            const fs::path board = blockFile(target, name, boardExtension);
            const fs::path metadata = blockFile(target, name, metadataExtension);
            // Every file that is replaced or removed is checked before any is touched.
            if (auto error = existingSexprVersionProblem(schematic, "kicad_sch", schematic::versions::current, "schematic", allowDowngrade)) {
                return std::unexpected(*error);
            }
            if (auto error = existingSexprVersionProblem(board, "kicad_pcb", board::versions::current, "board", allowDowngrade)) {
                return std::unexpected(*error);
            }
            const auto put = [](const fs::path& path, const std::optional<std::string>& text) -> Result<void> {
                if (text) {
                    return writeFileAtomically(path, *text);
                }
                std::error_code ec;
                if (fs::symlink_status(path, ec).type() != fs::file_type::not_found) {
                    if (fs::remove(path, ec); ec) {
                        return std::unexpected(Error{ErrorCode::IoError, quoted(path) + ": cannot remove file (" + ec.message() + ")"});
                    }
                }
                return {};
            };
            if (files.schematic) {
                files.schematic =
                    layout::preservingText(schematic, std::move(*files.schematic), options, layout::sexprSyntax(),
                                           layout::lenientReader([](std::string_view t, const ReadOptions& o) { return Schematic::parse(t, o); }));
            }
            if (files.board) {
                files.board = layout::preservingText(board, std::move(*files.board), options, layout::sexprSyntax(pcb::parseOptions, true),
                                                     layout::lenientReader([](std::string_view t, const ReadOptions& o) { return Board::parse(t, o); }));
            }
            files.metadata =
                layout::preservingText(metadata, std::move(files.metadata), options, layout::jsonSyntax(false),
                                       layout::lenientReader([](std::string_view t, const ReadOptions& o) { return designBlock::Metadata::parse(t, o); }));
            if (auto written = put(schematic, files.schematic); !written) {
                return written;
            }
            if (auto written = put(board, files.board); !written) {
                return written;
            }
            return writeFileAtomically(metadata, files.metadata);
        }

        /// Write the block into a staging directory, then rename it to `target`.
        Result<void> createBlock(const fs::path& target, std::string_view name, const BlockFiles& files) {
            const fs::path staging = stagingPath(target);
            std::error_code ec;
            if (!fs::create_directory(staging, ec) || ec) {
                return std::unexpected(
                    Error{ErrorCode::IoError, quoted(staging) + ": cannot create directory" + (ec ? " (" + ec.message() + ")" : std::string())});
            }
            const auto abandon = [&](Error error) -> Result<void> {
                std::error_code ignored;
                fs::remove_all(staging, ignored);
                return std::unexpected(std::move(error));
            };
            const auto put = [&](std::string_view extension, const std::string& text) {
                return writeFileAtomically(blockFile(staging, name, extension), text);
            };
            if (files.schematic) {
                if (auto written = put(schematicExtension, *files.schematic); !written) {
                    return abandon(written.error());
                }
            }
            if (files.board) {
                if (auto written = put(boardExtension, *files.board); !written) {
                    return abandon(written.error());
                }
            }
            if (auto written = put(metadataExtension, files.metadata); !written) {
                return abandon(written.error());
            }
            fs::rename(staging, target, ec);
            if (ec) {
                return abandon(Error{ErrorCode::IoError, quoted(target) + ": cannot create the design block directory (" + ec.message() + ")"});
            }
            return {};
        }

    }  // namespace

    // --- model -----------------------------------------------------------------------

    bool isValidDesignBlockName(std::string_view name) noexcept {
        return !name.empty() && name.find_first_of("<>\"\\:\t\n\r") == std::string_view::npos;
    }

    bool isWritableDesignBlockName(std::string_view name) noexcept {
        if (!isValidDesignBlockName(name) || !isValidUtf8(name) || name.ends_with('.') || name.ends_with(' ')) {
            return false;
        }
        for (const char c : name) {
            if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f || std::string_view("/?*|").find(c) != std::string_view::npos ||
                c == static_cast<char>(fs::path::preferred_separator)) {
                return false;
            }
        }
        // Windows reserves these, in any case, alone or before an extension.
        std::string base(name.substr(0, name.find('.')));
        for (char& c : base) {
            if (c >= 'a' && c <= 'z') {
                c = static_cast<char>(c - 'a' + 'A');
            }
        }
        if (base == "CON" || base == "PRN" || base == "AUX" || base == "NUL") {
            return false;
        }
        return !(base.size() == 4 && (base.starts_with("COM") || base.starts_with("LPT")) && base[3] >= '1' && base[3] <= '9');
    }

    bool designBlockNamesCollide(std::string_view a, std::string_view b) {
        return portabilityKey(a) == portabilityKey(b);
    }

    std::string_view designBlock::to_string(designBlock::Part part) noexcept {
        switch (part) {
            case designBlock::Part::Directory:
                return "directory";
            case designBlock::Part::Metadata:
                return "metadata";
            case designBlock::Part::Schematic:
                return "schematic";
            case designBlock::Part::Board:
                return "board";
        }
        return "unknown";
    }

    const std::string* designBlock::Metadata::field(std::string_view name) const {
        const auto it = std::ranges::find(fields, name, &designBlock::Field::name);
        return it == fields.end() ? nullptr : &it->value;
    }

    fs::path designBlockLibrary::Member::schematicPath() const {
        return blockFile(path, name, schematicExtension);
    }

    fs::path designBlockLibrary::Member::boardPath() const {
        return blockFile(path, name, boardExtension);
    }

    fs::path designBlockLibrary::Member::metadataPath() const {
        return blockFile(path, name, metadataExtension);
    }

    const designBlockLibrary::Item* DesignBlockLibrary::find(std::string_view name) const {
        const auto it = std::ranges::find(items(), name, &designBlockLibrary::Item::name);
        return it == items().end() ? nullptr : &*it;
    }

    // --- metadata --------------------------------------------------------------------

    Result<ReadResult<designBlock::Metadata>> designBlock::Metadata::parse(std::string_view text, const ReadOptions& options) {
        ParseContext ctx(options.validation);
        // Comments are not part of the format.
        auto document = parseOrderedJsonText(text, ctx, /*allowComments=*/false);
        if (!document) {
            return std::unexpected(document.error());
        }
        if (ctx.failed()) {
            return std::unexpected(*ctx.fatal());
        }
        if (!document->is_object()) {
            return std::unexpected(Error{ErrorCode::TypeMismatch, displayPath("") + ": expected an object, found " + describe(convert<Json>(*document))});
        }
        designBlock::Metadata out;
        for (const auto& [key, value] : document->items()) {
            const std::string path = childPath("", key);
            const bool isTextMember = key == descriptionKey || key == keywordsKey;
            if (isTextMember && value.is_string()) {
                (key == descriptionKey ? out.description : out.keywords) = value.get<std::string>();
            } else if (isTextMember) {
                // Kept verbatim, as opaque raw metadata.
                ctx.typeMismatch(path, "a string", convert<Json>(value));
                out.extra[key] = value;
            } else if (key == fieldsKey && !value.is_object()) {
                ctx.typeMismatch(path, "an object", convert<Json>(value));
                out.extra[key] = value;
            } else if (key == fieldsKey) {
                for (const auto& [name, field] : value.items()) {
                    if (field.is_string()) {
                        out.fields.push_back(designBlock::Field{name, field.get<std::string>()});
                    } else {
                        // An invalid map entry is dropped.
                        ctx.typeMismatch(childPath(path, name), "a string", convert<Json>(field));
                    }
                }
            } else {
                out.extra[key] = value;
            }
            if (ctx.failed()) {
                return std::unexpected(*ctx.fatal());
            }
        }
        return ReadResult<designBlock::Metadata>{std::move(out), ctx.takeDiagnostics()};
    }

    Result<designBlock::Metadata> designBlock::Metadata::parse(std::string_view text) {
        auto result = designBlock::Metadata::parse(text, ReadOptions{});
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return std::move(result->value);
    }

    Result<std::string> designBlock::Metadata::serialize(const WriteOptions& options) const {
        const auto& metadata = *this;
        if (auto error = checkWriteOptions(options)) {
            return std::unexpected(*error);
        }
        // Two fields with the same name cannot both be written.
        if (auto duplicates = duplicateFields(metadata); !duplicates.empty()) {
            return std::unexpected(duplicates.front());
        }
        auto document = encodeMetadata(metadata);
        if (!document) {
            return std::unexpected(document.error());
        }
        auto text = dumpMetadata(*document, options.indent);
        if (!text) {
            return text;
        }
        if (options.validation == Validation::Strict) {
            if (auto reread = designBlock::Metadata::parse(*text); !reread) {
                return std::unexpected(reread.error());
            }
        }
        return text;
    }

    std::vector<Error> designBlock::Metadata::validate() const {
        const auto& metadata = *this;
        std::vector<Error> problems = duplicateFields(metadata);
        auto document = encodeMetadata(metadata);
        if (!document) {
            problems.push_back(document.error());
            return problems;
        }
        auto text = dumpMetadata(*document, -1);
        if (!text) {
            problems.push_back(text.error());
            return problems;
        }
        if (auto reread = designBlock::Metadata::parse(*text, ReadOptions{.validation = Validation::Lenient})) {
            problems.insert(problems.end(), reread->diagnostics.begin(), reread->diagnostics.end());
        } else {
            problems.push_back(reread.error());
        }
        return problems;
    }

    std::vector<Error> DesignBlock::validate() const {
        const auto& block = *this;
        std::vector<Error> problems;
        const auto add = [&](std::string_view part, std::vector<Error> found) {
            for (auto& error : found) {
                error.message = std::string(part) + ": " + error.message;
                problems.push_back(std::move(error));
            }
        };
        if (!block.schematic() && !block.board()) {
            problems.push_back(Error{ErrorCode::MissingRequiredField, "the design block has neither a schematic nor a board payload"});
        }
        add("metadata", block.metadata().validate());
        if (block.schematic()) {
            add("schematic payload", Schematic(*block.schematic()).validate());
        }
        if (block.board()) {
            add("board payload", Board(*block.board()).validate());
        }
        return problems;
    }

    // --- reading blocks and libraries ------------------------------------------------

    Result<ReadResult<designBlockLibrary::Item>> DesignBlock::read(const fs::path& blockDirectory, const ReadOptions& options, designBlock::Parts parts) {
        auto name = blockDirectoryName(blockDirectory);
        if (!name) {
            return std::unexpected(name.error());
        }
        return readMember(describeMember(std::move(*name), blockDirectory), options, parts);
    }

    Result<designBlockLibrary::Item> DesignBlock::read(const fs::path& blockDirectory) {
        auto result = DesignBlock::read(blockDirectory, ReadOptions{});
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return std::move(result->value);
    }

    Result<void> DesignBlockLibrary::create(const fs::path& directory) {
        const fs::path named = directory.has_filename() ? directory : directory.parent_path();
        if (named.extension() != designBlockLibrarySuffix) {
            return std::unexpected(
                Error{ErrorCode::InvalidFileName, quoted(directory) + ": directory name must end in \"" + std::string(designBlockLibrarySuffix) + "\""});
        }
        std::error_code ec;
        fs::create_directories(directory, ec);
        if (ec || !fs::is_directory(directory, ec)) {
            return std::unexpected(
                Error{ErrorCode::IoError, quoted(directory) + ": cannot create directory" + (ec ? " (" + ec.message() + ")" : std::string())});
        }
        return {};
    }

    Result<std::vector<designBlockLibrary::Member>> DesignBlockLibrary::list(const fs::path& directory) {
        if (auto error = checkDirectory(directory)) {
            return std::unexpected(*error);
        }
        std::vector<designBlockLibrary::Member> members;
        std::error_code ec;
        for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
            if (auto name = memberName(*it)) {
                members.push_back(describeMember(std::move(*name), it->path()));
            }
        }
        if (ec) {
            return std::unexpected(Error{ErrorCode::IoError, quoted(directory) + ": cannot list directory (" + ec.message() + ")"});
        }
        std::ranges::sort(members, {}, &designBlockLibrary::Member::name);
        return members;
    }

    Result<ReadResult<DesignBlockLibrary>> DesignBlockLibrary::read(const fs::path& directory, const ReadOptions& options, designBlock::Parts parts) {
        auto members = DesignBlockLibrary::list(directory);
        if (!members) {
            return std::unexpected(members.error());
        }
        ReadResult<DesignBlockLibrary> result;
        designBlockLibrary::Content content;
        for (auto& member : *members) {
            std::string name = member.name;
            fs::path path = member.path;
            auto read = readMember(std::move(member), options, parts);
            if (!read) {
                if (options.validation == Validation::Strict) {
                    return std::unexpected(read.error());
                }
                content.failures.push_back(designBlockLibrary::Failure{std::move(name), std::move(path), read.error()});
                continue;
            }
            result.diagnostics.insert(result.diagnostics.end(), std::make_move_iterator(read->diagnostics.begin()),
                                      std::make_move_iterator(read->diagnostics.end()));
            content.items.push_back(std::move(read->value));
        }
        // A portability warning only, in both modes: the names remain distinct
        // blocks.
        std::map<std::u32string, std::vector<std::string>> byKey;
        for (const auto& item : content.items) {
            byKey[portabilityKey(item.name)].push_back(item.name);
        }
        for (const auto& failure : content.failures) {
            byKey[portabilityKey(failure.name)].push_back(failure.name);
        }
        for (auto& [key, names] : byKey) {
            if (names.size() < 2) {
                continue;
            }
            std::ranges::sort(names);
            content.portabilityWarnings.push_back(Error{
                ErrorCode::DuplicateEntry, quoted(directory) + ": design block names " + joinNames(names) +
                                               " differ only in case or Unicode normalization; the library is "
                                               "not portable to every host filesystem"});
        }
        result.value = DesignBlockLibrary(std::move(content));
        result.value.markSaved();
        return result;
    }

    Result<DesignBlockLibrary> DesignBlockLibrary::read(const fs::path& directory) {
        auto result = DesignBlockLibrary::read(directory, ReadOptions{});
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return std::move(result->value);
    }

    Result<ReadResult<designBlockLibrary::Item>> DesignBlockLibrary::readItem(const fs::path& directory, std::string_view name, const ReadOptions& options,
                                                                              designBlock::Parts parts) {
        auto member = resolveMember(directory, name);
        if (!member) {
            return std::unexpected(member.error());
        }
        return readMember(std::move(*member), options, parts);
    }

    Result<designBlockLibrary::Item> DesignBlockLibrary::readItem(const fs::path& directory, std::string_view name) {
        auto result = DesignBlockLibrary::readItem(directory, name, ReadOptions{});
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return std::move(result->value);
    }

    // --- writing and deleting blocks ---------------------------------------------------

    Result<void> DesignBlock::writeToLibrary(const fs::path& directory, std::string_view name, const WriteOptions& options) const {
        const auto& block = *this;
        if (!isWritableDesignBlockName(name)) {
            return std::unexpected(Error{ErrorCode::InvalidFileName, "design block name " + quotedName(name) + " cannot be written"});
        }
        if (auto error = checkWriteOptions(options)) {
            return std::unexpected(*error);
        }
        const fs::path target = blockFile(directory, name, designBlockSuffix);
        if (options.validation == Validation::Strict && !block.schematic() && !block.board()) {
            return std::unexpected(Error{ErrorCode::MissingRequiredField, quoted(target) + ": the design block has neither a schematic nor a board"});
        }
        auto members = DesignBlockLibrary::list(directory);
        if (!members) {
            return std::unexpected(members.error());
        }
        // Where the host filesystem resolves the new directory name to another
        // block's directory (as a case-insensitive one may), writing would
        // change that block.
        for (const auto& member : *members) {
            std::error_code ec;
            if (member.name != name && fs::equivalent(target, member.path, ec) && !ec) {
                return std::unexpected(Error{
                    ErrorCode::DuplicateEntry, quoted(directory) + ": design block " + quotedName(name) +
                                                   " would replace the directory of the existing block " + quotedName(member.name) + " on this filesystem"});
            }
        }
        auto files = serializeBlock(target, name, block, options);
        if (!files) {
            return std::unexpected(files.error());
        }
        std::error_code ec;
        const auto status = fs::symlink_status(target, ec);
        Result<void> written;
        if (status.type() == fs::file_type::not_found) {
            written = createBlock(target, name, *files);
        } else if (!fs::is_directory(target, ec)) {
            return std::unexpected(Error{ErrorCode::IoError, quoted(target) + ": exists and is not a directory"});
        } else {
            written = updateBlock(target, name, std::move(*files), options);
        }
        if (written) {
            // The parts a read takes are those this block holds.
            markSaved();
        }
        return written;
    }

    Result<void> DesignBlockLibrary::deleteItem(const fs::path& directory, std::string_view name, bool removeUnrelated) {
        auto member = resolveMember(directory, name);
        if (!member) {
            return std::unexpected(member.error());
        }
        if (!removeUnrelated) {
            const std::set<std::string> related{
                toUtf8(member->schematicPath().filename()), toUtf8(member->boardPath().filename()), toUtf8(member->metadataPath().filename())};
            std::vector<std::string> others;
            std::error_code ec;
            for (fs::directory_iterator it(member->path, ec), end; !ec && it != end; it.increment(ec)) {
                if (std::string entry = toUtf8(it->path().filename()); !related.contains(entry)) {
                    others.push_back(std::move(entry));
                }
            }
            if (ec) {
                return std::unexpected(Error{ErrorCode::IoError, quoted(member->path) + ": cannot list directory (" + ec.message() + ")"});
            }
            if (!others.empty()) {
                std::ranges::sort(others);
                return std::unexpected(Error{
                    ErrorCode::InvalidArgument, quoted(member->path) +
                                                    ": not deleted: it holds entries that are not part of the design "
                                                    "block (" +
                                                    joinNames(others) + ")"});
            }
        }
        std::error_code ec;
        fs::remove_all(member->path, ec);
        if (ec) {
            return std::unexpected(Error{ErrorCode::IoError, quoted(member->path) + ": cannot delete directory (" + ec.message() + ")"});
        }
        return {};
    }

}  // namespace qicad
