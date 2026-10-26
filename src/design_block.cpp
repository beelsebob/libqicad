// Design blocks (`.kicad_block` directories) and design-block libraries:
// metadata (`NAME.json`) reading and writing, listing, reading, writing and
// deleting blocks.  Payloads are handled as standalone .kicad_sch and
// .kicad_pcb files.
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

#include "detail/board.hpp"
#include "detail/files.hpp"
#include "detail/layout.hpp"
#include "detail/paths.hpp"
#include "detail/reader.hpp"
#include "detail/unicode.hpp"
#include "detail/writer.hpp"
#include "kicad/design_block.hpp"
#include "kicad/io.hpp"

namespace kicad {
    namespace {

        namespace fs = std::filesystem;
        using namespace detail;

        constexpr std::string_view schematic_extension = ".kicad_sch";
        constexpr std::string_view board_extension = ".kicad_pcb";
        constexpr std::string_view metadata_extension = ".json";

        /// Used only for portability warnings, never for block identity: names with
        /// the same key differ only in case or Unicode normalization.  A name that
        /// is not UTF-8 is its own key, distinct from every UTF-8 one.
        std::u32string portability_key(std::string_view name) {
            if (auto key = canonical_caseless_key(name)) {
                return std::move(*key);
            }
            std::u32string key(1, static_cast<char32_t>(0x110000));
            for (const char c : name) {
                key.push_back(static_cast<unsigned char>(c));
            }
            return key;
        }

        std::string join_names(const std::vector<std::string>& names) {
            std::string list;
            for (const auto& name : names) {
                list += (list.empty() ? "" : ", ") + quoted_name(name);
            }
            return list;
        }

        Error prefixed(const fs::path& path, Error error) {
            error.message = quoted(path) + ": " + error.message;
            return error;
        }

        /// `name` + extension, inside `directory`.
        fs::path block_file(const fs::path& directory, std::string_view name, std::string_view extension) {
            return directory / from_utf8(std::string(name) + std::string(extension));
        }

        bool path_exists(const fs::path& path) {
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

        constexpr std::string_view description_key = "description";
        constexpr std::string_view keywords_key = "keywords";
        constexpr std::string_view fields_key = "fields";

        bool is_known_member(std::string_view key) {
            return key == description_key || key == keywords_key || key == fields_key;
        }

        /// Every field name used more than once, as a problem at its later entry.
        std::vector<Error> duplicate_fields(const design_block::Metadata& metadata) {
            std::vector<Error> problems;
            std::set<std::string_view> seen;
            for (const auto& field : metadata.fields) {
                if (!seen.insert(field.name).second) {
                    problems.push_back(Error{
                        ErrorCode::DuplicateEntry,
                        display_path(child_path("/fields", field.name)) + ": field name " + quoted_name(field.name) + " is used more than once"});
                }
            }
            return problems;
        }

        /// `description`, `keywords` and `fields`, in that order, then the kept
        /// members in their order.  A known member still at its default whose name
        /// `extra` also holds (one lenient reading rejected) is written from `extra`,
        /// so that strict validation reports it.  Duplicate field names are not
        /// checked here.
        Result<OrderedJson> encode_metadata(const design_block::Metadata& metadata) {
            if (!metadata.extra.is_null() && !metadata.extra.is_object()) {
                return std::unexpected(
                    Error{ErrorCode::TypeMismatch, display_path("") + ": `extra` must be a JSON object, found " + describe(convert<Json>(metadata.extra))});
            }
            const OrderedJson extra = metadata.extra.is_null() ? OrderedJson::object() : metadata.extra;
            const auto kept = [&](std::string_view key, bool unset) -> const OrderedJson* {
                const auto it = extra.find(std::string(key));
                return unset && it != extra.end() ? &*it : nullptr;
            };
            OrderedJson out = OrderedJson::object();
            const std::string description(description_key);
            const std::string keywords(keywords_key);
            const std::string fields(fields_key);
            if (const OrderedJson* value = kept(description_key, metadata.description.empty())) {
                out[description] = *value;
            } else {
                out[description] = metadata.description;
            }
            if (const OrderedJson* value = kept(keywords_key, metadata.keywords.empty())) {
                out[keywords] = *value;
            } else {
                out[keywords] = metadata.keywords;
            }
            if (const OrderedJson* value = kept(fields_key, metadata.fields.empty())) {
                out[fields] = *value;
            } else {
                OrderedJson object = OrderedJson::object();
                for (const auto& field : metadata.fields) {
                    object[field.name] = field.value;
                }
                out[fields] = std::move(object);
            }
            for (const auto& [key, value] : extra.items()) {
                if (!is_known_member(key)) {
                    out[key] = value;
                }
            }
            return out;
        }

        Result<std::string> dump_metadata(const OrderedJson& document, int indent) {
            if (auto error = check_representable(convert<Json>(document))) {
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
        Result<ReadResult<design_block::Metadata>> read_metadata_file(const fs::path& path, const ReadOptions& options) {
            auto text = read_file(path);
            if (!text) {
                return std::unexpected(text.error());
            }
            auto result = parse_design_block_metadata(*text, options);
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
        std::optional<std::string> member_name(const fs::directory_entry& entry) {
            const std::string file_name = to_utf8(entry.path().filename());
            if (!file_name.ends_with(design_block_suffix)) {
                return std::nullopt;
            }
            std::error_code ec;
            if (!entry.is_directory(ec)) {
                return std::nullopt;
            }
            return file_name.substr(0, file_name.size() - design_block_suffix.size());
        }

        design_block_library::Member describe_member(std::string name, fs::path path) {
            design_block_library::Member member{std::move(name), std::move(path)};
            member.has_schematic = presence(member.schematic_path()) == Presence::File;
            member.has_board = presence(member.board_path()) == Presence::File;
            member.has_metadata = presence(member.metadata_path()) == Presence::File;
            return member;
        }

        /// A name that cannot denote a block directory directly inside a library.
        std::optional<Error> check_lookup_name(std::string_view name) {
            const bool separator =
                name.find('/') != std::string_view::npos || name.find(static_cast<char>(fs::path::preferred_separator)) != std::string_view::npos;
            if (name.empty() || separator || name.find('\0') != std::string_view::npos) {
                return Error{ErrorCode::InvalidArgument, "design block name " + quoted_name(name) + " is not a directory name"};
            }
            return std::nullopt;
        }

        /// The block named exactly `name`.
        Result<design_block_library::Member> resolve_member(const fs::path& directory, std::string_view name) {
            if (auto error = check_lookup_name(name)) {
                return std::unexpected(*error);
            }
            auto members = list_design_block_library(directory);
            if (!members) {
                return std::unexpected(members.error());
            }
            if (const auto it = std::ranges::find(*members, name, &design_block_library::Member::name); it != members->end()) {
                return std::move(*it);
            }
            return std::unexpected(Error{ErrorCode::IoError, quoted(directory) + ": the library has no design block " + quoted_name(name)});
        }

        /// Read one block.  An invalid name or a block directory that is not a
        /// directory fails in both modes; anything else fails strictly and is
        /// recorded on the item leniently.
        Result<ReadResult<design_block_library::Item>> read_member(design_block_library::Member member, const ReadOptions& options, design_block::Parts parts) {
            if (!is_valid_design_block_name(member.name)) {
                return std::unexpected(Error{
                    ErrorCode::InvalidValue, quoted(member.path) + ": design block name " + quoted_name(member.name) +
                                                 " is not valid (it must be nonempty and contain none of < > \" \\ : "
                                                 "tab, line feed or carriage return)"});
            }
            if (auto error = check_directory(member.path)) {
                return std::unexpected(*error);
            }
            const bool strict = options.validation == Validation::Strict;
            ReadResult<design_block_library::Item> result;
            design_block_library::Item& item = result.value;
            item.has_schematic = member.has_schematic;
            item.has_board = member.has_board;
            item.has_metadata = member.has_metadata;
            const auto problem = [&](design_block::Part part, Error error) -> bool {
                if (strict) {
                    return false;
                }
                item.problems.push_back(design_block::Problem{part, std::move(error)});
                return true;
            };
            const auto take_diagnostics = [&](const fs::path& path, std::vector<Error>& diagnostics) {
                for (auto& diagnostic : diagnostics) {
                    result.diagnostics.push_back(prefixed(path, std::move(diagnostic)));
                }
            };

            // Only a regular file can be a payload or the metadata.
            for (const auto& [part, path] :
                 {std::pair{design_block::Part::Schematic, member.schematic_path()}, std::pair{design_block::Part::Board, member.board_path()},
                  std::pair{design_block::Part::Metadata, member.metadata_path()}}) {
                if (presence(path) != Presence::Other) {
                    continue;
                }
                Error error{ErrorCode::IoError, quoted(path) + ": not a regular file, so it cannot be the design block's " + std::string(to_string(part))};
                if (!problem(part, error)) {
                    return std::unexpected(std::move(error));
                }
            }
            if (!member.has_schematic && !member.has_board) {
                Error error{
                    ErrorCode::MissingRequiredField, quoted(member.path) + ": the design block has neither a schematic (" +
                                                         to_utf8(member.schematic_path().filename()) + ") nor a board (" +
                                                         to_utf8(member.board_path().filename()) + ")"};
                if (!problem(design_block::Part::Directory, error)) {
                    return std::unexpected(std::move(error));
                }
            }
            if (member.has_metadata) {
                if (auto metadata = read_metadata_file(member.metadata_path(), options)) {
                    item.block.metadata() = std::move(metadata->value);
                    result.diagnostics.insert(result.diagnostics.end(), std::make_move_iterator(metadata->diagnostics.begin()),
                                              std::make_move_iterator(metadata->diagnostics.end()));
                } else if (!problem(design_block::Part::Metadata, metadata.error())) {
                    return std::unexpected(metadata.error());
                }
            }
            if (parts.schematic && member.has_schematic) {
                const fs::path path = member.schematic_path();
                if (auto schematic = read_schematic(path, options)) {
                    item.block.schematic() = std::move(schematic->value);
                    take_diagnostics(path, schematic->diagnostics);
                } else if (!problem(design_block::Part::Schematic, schematic.error())) {
                    return std::unexpected(schematic.error());
                }
            }
            if (parts.board && member.has_board) {
                const fs::path path = member.board_path();
                if (auto board = read_board(path, options)) {
                    item.block.board() = std::move(board->value);
                    take_diagnostics(path, board->diagnostics);
                } else if (!problem(design_block::Part::Board, board.error())) {
                    return std::unexpected(board.error());
                }
            }
            item.name = std::move(member.name);
            item.path = std::move(member.path);
            return result;
        }

        /// The name of the block directory `path` (which may end in a separator).
        Result<std::string> block_directory_name(const fs::path& path) {
            const std::string file_name = to_utf8((path.has_filename() ? path : path.parent_path()).filename());
            if (!file_name.ends_with(design_block_suffix)) {
                return std::unexpected(
                    Error{ErrorCode::InvalidFileName, quoted(path) + ": directory name must end in \"" + std::string(design_block_suffix) + "\""});
            }
            return file_name.substr(0, file_name.size() - design_block_suffix.size());
        }

        /// A sibling of `target` that readers never take for a block, and that does
        /// not exist yet.
        fs::path staging_path(const fs::path& target) {
            std::random_device random;
            std::uniform_int_distribution<std::uint32_t> digits;
            fs::path path;
            do {
                path = target.parent_path() / from_utf8("." + to_utf8(target.filename()) + ".staging-" + std::to_string(digits(random)));
            } while (path_exists(path));
            return path;
        }

        /// The serialized files of a block, as `(extension, text)`; a payload the
        /// block does not have has no text.
        struct BlockFiles {
            std::optional<std::string> schematic;
            std::optional<std::string> board;
            std::string metadata;
        };

        Result<BlockFiles> serialize_block(const fs::path& target, std::string_view name, const DesignBlock& block, const WriteOptions& options) {
            BlockFiles files;
            if (block.schematic()) {
                auto text = serialize_schematic(*block.schematic(), options);
                if (!text) {
                    return std::unexpected(prefixed(block_file(target, name, schematic_extension), text.error()));
                }
                files.schematic = std::move(*text);
            }
            if (block.board()) {
                auto text = serialize_board(*block.board(), options);
                if (!text) {
                    return std::unexpected(prefixed(block_file(target, name, board_extension), text.error()));
                }
                files.board = std::move(*text);
            }
            auto text = serialize_design_block_metadata(block.metadata(), options);
            if (!text) {
                return std::unexpected(prefixed(block_file(target, name, metadata_extension), text.error()));
            }
            files.metadata = std::move(*text);
            return files;
        }

        /// Write the block's files into the existing directory `target`, each one
        /// atomically and keeping the layout of the file it replaces, and remove a
        /// payload file the block does not have.
        Result<void> update_block(const fs::path& target, std::string_view name, BlockFiles files, const WriteOptions& options) {
            const bool allow_downgrade = options.allow_version_downgrade;
            const fs::path schematic = block_file(target, name, schematic_extension);
            const fs::path board = block_file(target, name, board_extension);
            const fs::path metadata = block_file(target, name, metadata_extension);
            // Every file that is replaced or removed is checked before any is touched.
            if (auto error = existing_sexpr_version_problem(schematic, "kicad_sch", schematic::versions::current, "schematic", allow_downgrade)) {
                return std::unexpected(*error);
            }
            if (auto error = existing_sexpr_version_problem(board, "kicad_pcb", board::versions::current, "board", allow_downgrade)) {
                return std::unexpected(*error);
            }
            const auto put = [](const fs::path& path, const std::optional<std::string>& text) -> Result<void> {
                if (text) {
                    return write_file_atomically(path, *text);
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
                    layout::preserving_text(schematic, std::move(*files.schematic), options, layout::sexpr_syntax(),
                                            layout::lenient_reader([](std::string_view t, const ReadOptions& o) { return parse_schematic(t, o); }));
            }
            if (files.board) {
                files.board = layout::preserving_text(board, std::move(*files.board), options, layout::sexpr_syntax(pcb::parse_options, true),
                                                      layout::lenient_reader([](std::string_view t, const ReadOptions& o) { return parse_board(t, o); }));
            }
            files.metadata =
                layout::preserving_text(metadata, std::move(files.metadata), options, layout::json_syntax(false),
                                        layout::lenient_reader([](std::string_view t, const ReadOptions& o) { return parse_design_block_metadata(t, o); }));
            if (auto written = put(schematic, files.schematic); !written) {
                return written;
            }
            if (auto written = put(board, files.board); !written) {
                return written;
            }
            return write_file_atomically(metadata, files.metadata);
        }

        /// Write the block into a staging directory, then rename it to `target`.
        Result<void> create_block(const fs::path& target, std::string_view name, const BlockFiles& files) {
            const fs::path staging = staging_path(target);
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
                return write_file_atomically(block_file(staging, name, extension), text);
            };
            if (files.schematic) {
                if (auto written = put(schematic_extension, *files.schematic); !written) {
                    return abandon(written.error());
                }
            }
            if (files.board) {
                if (auto written = put(board_extension, *files.board); !written) {
                    return abandon(written.error());
                }
            }
            if (auto written = put(metadata_extension, files.metadata); !written) {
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

    bool is_valid_design_block_name(std::string_view name) noexcept {
        return !name.empty() && name.find_first_of("<>\"\\:\t\n\r") == std::string_view::npos;
    }

    bool is_writable_design_block_name(std::string_view name) noexcept {
        if (!is_valid_design_block_name(name) || !is_valid_utf8(name) || name.ends_with('.') || name.ends_with(' ')) {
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

    bool design_block_names_collide(std::string_view a, std::string_view b) {
        return portability_key(a) == portability_key(b);
    }

    std::string_view design_block::to_string(design_block::Part part) noexcept {
        switch (part) {
            case design_block::Part::Directory:
                return "directory";
            case design_block::Part::Metadata:
                return "metadata";
            case design_block::Part::Schematic:
                return "schematic";
            case design_block::Part::Board:
                return "board";
        }
        return "unknown";
    }

    const std::string* design_block::Metadata::field(std::string_view name) const {
        const auto it = std::ranges::find(fields, name, &design_block::Field::name);
        return it == fields.end() ? nullptr : &it->value;
    }

    fs::path design_block_library::Member::schematic_path() const {
        return block_file(path, name, schematic_extension);
    }

    fs::path design_block_library::Member::board_path() const {
        return block_file(path, name, board_extension);
    }

    fs::path design_block_library::Member::metadata_path() const {
        return block_file(path, name, metadata_extension);
    }

    const design_block_library::Item* DesignBlockLibrary::find(std::string_view name) const {
        const auto it = std::ranges::find(items(), name, &design_block_library::Item::name);
        return it == items().end() ? nullptr : &*it;
    }

    design_block_library::Item* DesignBlockLibrary::find(std::string_view name) {
        const auto it = std::ranges::find(items(), name, &design_block_library::Item::name);
        return it == items().end() ? nullptr : &*it;
    }

    // --- metadata --------------------------------------------------------------------

    Result<ReadResult<design_block::Metadata>> parse_design_block_metadata(std::string_view text, const ReadOptions& options) {
        ParseContext ctx(options.validation);
        // Comments are not part of the format.
        auto document = parse_ordered_json_text(text, ctx, /*allow_comments=*/false);
        if (!document) {
            return std::unexpected(document.error());
        }
        if (ctx.failed()) {
            return std::unexpected(*ctx.fatal());
        }
        if (!document->is_object()) {
            return std::unexpected(Error{ErrorCode::TypeMismatch, display_path("") + ": expected an object, found " + describe(convert<Json>(*document))});
        }
        design_block::Metadata out;
        for (const auto& [key, value] : document->items()) {
            const std::string path = child_path("", key);
            const bool is_text_member = key == description_key || key == keywords_key;
            if (is_text_member && value.is_string()) {
                (key == description_key ? out.description : out.keywords) = value.get<std::string>();
            } else if (is_text_member) {
                // Kept verbatim, as opaque raw metadata.
                ctx.type_mismatch(path, "a string", convert<Json>(value));
                out.extra[key] = value;
            } else if (key == fields_key && !value.is_object()) {
                ctx.type_mismatch(path, "an object", convert<Json>(value));
                out.extra[key] = value;
            } else if (key == fields_key) {
                for (const auto& [name, field] : value.items()) {
                    if (field.is_string()) {
                        out.fields.push_back(design_block::Field{name, field.get<std::string>()});
                    } else {
                        // An invalid map entry is dropped.
                        ctx.type_mismatch(child_path(path, name), "a string", convert<Json>(field));
                    }
                }
            } else {
                out.extra[key] = value;
            }
            if (ctx.failed()) {
                return std::unexpected(*ctx.fatal());
            }
        }
        return ReadResult<design_block::Metadata>{std::move(out), ctx.take_diagnostics()};
    }

    Result<design_block::Metadata> parse_design_block_metadata(std::string_view text) {
        auto result = parse_design_block_metadata(text, ReadOptions{});
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return std::move(result->value);
    }

    Result<std::string> serialize_design_block_metadata(const design_block::Metadata& metadata, const WriteOptions& options) {
        if (auto error = check_write_options(options)) {
            return std::unexpected(*error);
        }
        // Two fields with the same name cannot both be written.
        if (auto duplicates = duplicate_fields(metadata); !duplicates.empty()) {
            return std::unexpected(duplicates.front());
        }
        auto document = encode_metadata(metadata);
        if (!document) {
            return std::unexpected(document.error());
        }
        auto text = dump_metadata(*document, options.indent);
        if (!text) {
            return text;
        }
        if (options.validation == Validation::Strict) {
            if (auto reread = parse_design_block_metadata(*text); !reread) {
                return std::unexpected(reread.error());
            }
        }
        return text;
    }

    std::vector<Error> validate_design_block_metadata(const design_block::Metadata& metadata) {
        std::vector<Error> problems = duplicate_fields(metadata);
        auto document = encode_metadata(metadata);
        if (!document) {
            problems.push_back(document.error());
            return problems;
        }
        auto text = dump_metadata(*document, -1);
        if (!text) {
            problems.push_back(text.error());
            return problems;
        }
        if (auto reread = parse_design_block_metadata(*text, ReadOptions{.validation = Validation::Lenient})) {
            problems.insert(problems.end(), reread->diagnostics.begin(), reread->diagnostics.end());
        } else {
            problems.push_back(reread.error());
        }
        return problems;
    }

    std::vector<Error> validate_design_block(const DesignBlock& block) {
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
        add("metadata", validate_design_block_metadata(block.metadata()));
        if (block.schematic()) {
            add("schematic payload", validate_schematic(*block.schematic()));
        }
        if (block.board()) {
            add("board payload", validate_board(*block.board()));
        }
        return problems;
    }

    // --- reading blocks and libraries ------------------------------------------------

    Result<ReadResult<design_block_library::Item>> read_design_block(const fs::path& block_directory, const ReadOptions& options, design_block::Parts parts) {
        auto name = block_directory_name(block_directory);
        if (!name) {
            return std::unexpected(name.error());
        }
        return read_member(describe_member(std::move(*name), block_directory), options, parts);
    }

    Result<design_block_library::Item> read_design_block(const fs::path& block_directory) {
        auto result = read_design_block(block_directory, ReadOptions{});
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return std::move(result->value);
    }

    Result<void> create_design_block_library(const fs::path& directory) {
        const fs::path named = directory.has_filename() ? directory : directory.parent_path();
        if (named.extension() != design_block_library_suffix) {
            return std::unexpected(
                Error{ErrorCode::InvalidFileName, quoted(directory) + ": directory name must end in \"" + std::string(design_block_library_suffix) + "\""});
        }
        std::error_code ec;
        fs::create_directories(directory, ec);
        if (ec || !fs::is_directory(directory, ec)) {
            return std::unexpected(
                Error{ErrorCode::IoError, quoted(directory) + ": cannot create directory" + (ec ? " (" + ec.message() + ")" : std::string())});
        }
        return {};
    }

    Result<std::vector<design_block_library::Member>> list_design_block_library(const fs::path& directory) {
        if (auto error = check_directory(directory)) {
            return std::unexpected(*error);
        }
        std::vector<design_block_library::Member> members;
        std::error_code ec;
        for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
            if (auto name = member_name(*it)) {
                members.push_back(describe_member(std::move(*name), it->path()));
            }
        }
        if (ec) {
            return std::unexpected(Error{ErrorCode::IoError, quoted(directory) + ": cannot list directory (" + ec.message() + ")"});
        }
        std::ranges::sort(members, {}, &design_block_library::Member::name);
        return members;
    }

    Result<ReadResult<DesignBlockLibrary>> read_design_block_library(const fs::path& directory, const ReadOptions& options, design_block::Parts parts) {
        auto members = list_design_block_library(directory);
        if (!members) {
            return std::unexpected(members.error());
        }
        ReadResult<DesignBlockLibrary> result;
        for (auto& member : *members) {
            std::string name = member.name;
            fs::path path = member.path;
            auto read = read_member(std::move(member), options, parts);
            if (!read) {
                if (options.validation == Validation::Strict) {
                    return std::unexpected(read.error());
                }
                result.value.failures().push_back(design_block_library::Failure{std::move(name), std::move(path), read.error()});
                continue;
            }
            result.diagnostics.insert(result.diagnostics.end(), std::make_move_iterator(read->diagnostics.begin()),
                                      std::make_move_iterator(read->diagnostics.end()));
            result.value.items().push_back(std::move(read->value));
        }
        // A portability warning only, in both modes: the names remain distinct
        // blocks.
        std::map<std::u32string, std::vector<std::string>> by_key;
        for (const auto& item : result.value.items()) {
            by_key[portability_key(item.name)].push_back(item.name);
        }
        for (const auto& failure : result.value.failures()) {
            by_key[portability_key(failure.name)].push_back(failure.name);
        }
        for (auto& [key, names] : by_key) {
            if (names.size() < 2) {
                continue;
            }
            std::ranges::sort(names);
            result.value.portability_warnings().push_back(Error{
                ErrorCode::DuplicateEntry, quoted(directory) + ": design block names " + join_names(names) +
                                               " differ only in case or Unicode normalization; the library is "
                                               "not portable to every host filesystem"});
        }
        return result;
    }

    Result<DesignBlockLibrary> read_design_block_library(const fs::path& directory) {
        auto result = read_design_block_library(directory, ReadOptions{});
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return std::move(result->value);
    }

    Result<ReadResult<design_block_library::Item>> read_design_block_library_item(const fs::path& directory, std::string_view name, const ReadOptions& options,
                                                                                  design_block::Parts parts) {
        auto member = resolve_member(directory, name);
        if (!member) {
            return std::unexpected(member.error());
        }
        return read_member(std::move(*member), options, parts);
    }

    Result<design_block_library::Item> read_design_block_library_item(const fs::path& directory, std::string_view name) {
        auto result = read_design_block_library_item(directory, name, ReadOptions{});
        if (!result) {
            return std::unexpected(std::move(result.error()));
        }
        return std::move(result->value);
    }

    // --- writing and deleting blocks ---------------------------------------------------

    Result<void> write_design_block(const fs::path& directory, std::string_view name, const DesignBlock& block, const WriteOptions& options) {
        if (!is_writable_design_block_name(name)) {
            return std::unexpected(Error{ErrorCode::InvalidFileName, "design block name " + quoted_name(name) + " cannot be written"});
        }
        if (auto error = check_write_options(options)) {
            return std::unexpected(*error);
        }
        const fs::path target = block_file(directory, name, design_block_suffix);
        if (options.validation == Validation::Strict && !block.schematic() && !block.board()) {
            return std::unexpected(Error{ErrorCode::MissingRequiredField, quoted(target) + ": the design block has neither a schematic nor a board"});
        }
        auto members = list_design_block_library(directory);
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
                    ErrorCode::DuplicateEntry, quoted(directory) + ": design block " + quoted_name(name) +
                                                   " would replace the directory of the existing block " + quoted_name(member.name) + " on this filesystem"});
            }
        }
        auto files = serialize_block(target, name, block, options);
        if (!files) {
            return std::unexpected(files.error());
        }
        std::error_code ec;
        const auto status = fs::symlink_status(target, ec);
        if (status.type() == fs::file_type::not_found) {
            return create_block(target, name, *files);
        }
        if (!fs::is_directory(target, ec)) {
            return std::unexpected(Error{ErrorCode::IoError, quoted(target) + ": exists and is not a directory"});
        }
        return update_block(target, name, std::move(*files), options);
    }

    Result<void> delete_design_block(const fs::path& directory, std::string_view name, bool remove_unrelated) {
        auto member = resolve_member(directory, name);
        if (!member) {
            return std::unexpected(member.error());
        }
        if (!remove_unrelated) {
            const std::set<std::string> related{
                to_utf8(member->schematic_path().filename()), to_utf8(member->board_path().filename()), to_utf8(member->metadata_path().filename())};
            std::vector<std::string> others;
            std::error_code ec;
            for (fs::directory_iterator it(member->path, ec), end; !ec && it != end; it.increment(ec)) {
                if (std::string entry = to_utf8(it->path().filename()); !related.contains(entry)) {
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
                                                    join_names(others) + ")"});
            }
        }
        std::error_code ec;
        fs::remove_all(member->path, ec);
        if (ec) {
            return std::unexpected(Error{ErrorCode::IoError, quoted(member->path) + ": cannot delete directory (" + ec.message() + ")"});
        }
        return {};
    }

}  // namespace kicad
