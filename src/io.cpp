// Text and file entry points, plus small out-of-line helpers of the model.
#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <utility>

#include "detail/board.hpp"
#include "detail/custom_rules.hpp"
#include "detail/files.hpp"
#include "detail/layout.hpp"
#include "detail/paths.hpp"
#include "detail/reader.hpp"
#include "detail/schematic.hpp"
#include "detail/sexpr_io.hpp"
#include "detail/symbol_library_member.hpp"
#include "detail/unrecognized.hpp"
#include "detail/writer.hpp"
#include "kicad/io.hpp"

namespace kicad {

    // --- vocabulary ----------------------------------------------------------------

    std::string_view to_string(ErrorCode code) noexcept {
        switch (code) {
            case ErrorCode::IoError:
                return "IoError";
            case ErrorCode::InvalidJson:
                return "InvalidJson";
            case ErrorCode::InvalidSyntax:
                return "InvalidSyntax";
            case ErrorCode::DuplicateKey:
                return "DuplicateKey";
            case ErrorCode::TypeMismatch:
                return "TypeMismatch";
            case ErrorCode::MissingRequiredField:
                return "MissingRequiredField";
            case ErrorCode::OutOfRange:
                return "OutOfRange";
            case ErrorCode::InvalidValue:
                return "InvalidValue";
            case ErrorCode::InvalidDimensions:
                return "InvalidDimensions";
            case ErrorCode::DuplicateEntry:
                return "DuplicateEntry";
            case ErrorCode::UnsupportedVersion:
                return "UnsupportedVersion";
            case ErrorCode::ConversionRefused:
                return "ConversionRefused";
            case ErrorCode::InvalidEncoding:
                return "InvalidEncoding";
            case ErrorCode::InvalidFileName:
                return "InvalidFileName";
            case ErrorCode::InvalidArgument:
                return "InvalidArgument";
        }
        return "Unknown";
    }

    std::string_view to_string(Severity severity) noexcept {
        switch (severity) {
            case Severity::Ignore:
                return "ignore";
            case Severity::Warning:
                return "warning";
            case Severity::Error:
                return "error";
        }
        return "";
    }

    std::string_view project::to_string(project::ConditionKind kind) noexcept {
        switch (kind) {
            case project::ConditionKind::Reference:
                return "REFERENCE";
            case project::ConditionKind::Footprint:
                return "FOOTPRINT";
            case project::ConditionKind::Side:
                return "SIDE";
            case project::ConditionKind::Rotation:
                return "ROTATION";
            case project::ConditionKind::FootprintField:
                return "FOOTPRINT_FIELD";
            case project::ConditionKind::Custom:
                return "CUSTOM";
            case project::ConditionKind::SheetName:
                return "SHEET_NAME";
        }
        return "";
    }

    std::string project::ComponentClassCondition::key() const {
        std::string out(to_string(kind));
        if (!suffix.empty()) {
            out.push_back('-');
            out += suffix;
        }
        return out;
    }

    Project Project::make_new() {
        // The members the specification lists for a minimal interoperable writer.
        Project project;
        project.meta = Meta{.version = project::versions::current, .filename = std::nullopt, .extra = Json::object()};
        project.text_variables = StringMap{};
        project.net_settings = project::NetSettings{};
        project.net_settings->meta = Meta{.version = project::versions::net_settings, .filename = std::nullopt, .extra = Json::object()};
        return project;
    }

    FootprintFile FootprintFile::make_new(std::string name) {
        FootprintFile file;
        file.footprint.lib_id = std::move(name);
        file.footprint.version = board::footprint_versions::current;
        file.footprint.generator = "kicad_rw";
        file.footprint.layer = "F.Cu";
        return file;
    }

    Board Board::make_new() {
        Board board;
        board.version = board::versions::current;
        board.generator = "kicad_rw";
        return board;
    }

    LocalState LocalState::make_new() {
        LocalState state;
        state.meta = Meta{.version = local_state::versions::current, .filename = std::nullopt, .extra = Json::object()};
        return state;
    }

    // --- files ---------------------------------------------------------------------

    namespace {

        namespace fs = std::filesystem;
        using detail::quoted;

        std::optional<Error> check_extension(const fs::path& path, std::string_view extension) {
            if (path.extension() != extension) {
                return Error{ErrorCode::InvalidFileName, quoted(path) + ": file name must end in \"" + std::string(extension) + "\""};
            }
            return std::nullopt;
        }

        Result<std::string> read_text_file(const fs::path& path) {
            std::error_code ec;
            if (!fs::is_regular_file(path, ec)) {
                return std::unexpected(
                    Error{ErrorCode::IoError, quoted(path) + ": not a readable regular file" + (ec ? " (" + ec.message() + ")" : std::string())});
            }
            std::ifstream in(path, std::ios::binary);
            if (!in) {
                return std::unexpected(Error{ErrorCode::IoError, quoted(path) + ": cannot be opened for reading"});
            }
            std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
            if (in.bad()) {
                return std::unexpected(Error{ErrorCode::IoError, quoted(path) + ": read failed"});
            }
            return text;
        }

        /// Write `text` to a temporary file in the same directory and rename it over
        /// `path`.  The temporary name has a fixed length, independent of `path`, so
        /// any name the filesystem accepts can be written.
        Result<void> write_text_file_atomically(const fs::path& path, const std::string& text) {
            fs::path temporary;
            std::error_code exists_ec;
            do {
                temporary = path.parent_path() / (".kicad_rw-" + new_uuid().str() + ".tmp");
            } while (fs::exists(temporary, exists_ec));
            {
                std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
                if (!out) {
                    return std::unexpected(Error{ErrorCode::IoError, quoted(temporary) + ": cannot be opened for writing"});
                }
                out.write(text.data(), static_cast<std::streamsize>(text.size()));
                out.flush();
                if (!out) {
                    std::error_code ignored;
                    fs::remove(temporary, ignored);
                    return std::unexpected(Error{ErrorCode::IoError, quoted(temporary) + ": write failed"});
                }
            }
            std::error_code ec;
            fs::rename(temporary, path, ec);
            if (ec) {
                std::error_code ignored;
                fs::remove(temporary, ignored);
                return std::unexpected(Error{ErrorCode::IoError, quoted(path) + ": cannot replace file (" + ec.message() + ")"});
            }
            return {};
        }

        template <class T, class FromJson>
        Result<ReadResult<T>> parse_document(std::string_view text, const ReadOptions& options, FromJson from_json) {
            detail::ParseContext ctx(options.validation);
            auto document = detail::parse_json_text(text, ctx);
            if (!document) {
                return std::unexpected(document.error());
            }
            if (ctx.failed()) {
                return std::unexpected(*ctx.fatal());
            }
            auto diagnostics = ctx.take_diagnostics();
            auto result = from_json(*document, options);
            if (!result) {
                return result;
            }
            diagnostics.insert(diagnostics.end(), std::make_move_iterator(result->diagnostics.begin()), std::make_move_iterator(result->diagnostics.end()));
            result->diagnostics = std::move(diagnostics);
            return result;
        }

        template <class T>
        Result<T> strip_diagnostics(Result<ReadResult<T>> result) {
            if (!result) {
                return std::unexpected(std::move(result.error()));
            }
            return std::move(result->value);
        }

    }  // namespace

    // --- .kicad_pro ------------------------------------------------------------------

    Result<ReadResult<Project>> parse_project(std::string_view text, const ReadOptions& options) {
        return parse_document<Project>(text, options, [](const Json& document, const ReadOptions& opts) { return project_from_json(document, opts); });
    }

    Result<Project> parse_project(std::string_view text) {
        return strip_diagnostics(parse_project(text, ReadOptions{}));
    }

    Result<ReadResult<Project>> read_project(const std::filesystem::path& path, const ReadOptions& options) {
        if (auto error = check_extension(path, ".kicad_pro")) {
            return std::unexpected(*error);
        }
        auto text = read_text_file(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = parse_project(*text, options);
        if (!result) {
            return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
        }
        return result;
    }

    Result<Project> read_project(const std::filesystem::path& path) {
        return strip_diagnostics(read_project(path, ReadOptions{}));
    }

    Result<std::string> serialize_project(const Project& project, const WriteOptions& options) {
        auto document = project_to_json(project, options);
        if (!document) {
            return std::unexpected(document.error());
        }
        return detail::dump_document(*document, options.indent);
    }

    Result<void> write_project(const std::filesystem::path& path, const Project& project, const WriteOptions& options) {
        if (auto error = check_extension(path, ".kicad_pro")) {
            return std::unexpected(*error);
        }
        if (auto error = detail::existing_version_problem(path, "project", "schema", project::versions::current, options.allow_version_downgrade,
                                                          detail::json_meta_version)) {
            return std::unexpected(*error);
        }
        Project copy = project;
        if (!copy.meta) {
            copy.meta = Meta{};
        }
        copy.meta->filename = path.filename().string();
        auto text = serialize_project(copy, options);
        if (!text) {
            return std::unexpected(text.error());
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written =
            detail::layout::preserving_text(path, std::move(*text), options, detail::layout::json_syntax(true),
                                            detail::layout::lenient_reader([](std::string_view t, const ReadOptions& o) { return parse_project(t, o); }));
        return write_text_file_atomically(path, written);
    }

    // --- .kicad_prl ------------------------------------------------------------------

    Result<ReadResult<LocalState>> parse_local_state(std::string_view text, const ReadOptions& options) {
        return parse_document<LocalState>(text, options, [](const Json& document, const ReadOptions& opts) { return local_state_from_json(document, opts); });
    }

    Result<LocalState> parse_local_state(std::string_view text) {
        return strip_diagnostics(parse_local_state(text, ReadOptions{}));
    }

    Result<ReadResult<LocalState>> read_local_state(const std::filesystem::path& path, const ReadOptions& options) {
        if (auto error = check_extension(path, ".kicad_prl")) {
            return std::unexpected(*error);
        }
        auto text = read_text_file(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = parse_local_state(*text, options);
        if (!result) {
            return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
        }
        return result;
    }

    Result<LocalState> read_local_state(const std::filesystem::path& path) {
        return strip_diagnostics(read_local_state(path, ReadOptions{}));
    }

    Result<std::string> serialize_local_state(const LocalState& state, const WriteOptions& options) {
        auto document = local_state_to_json(state, options);
        if (!document) {
            return std::unexpected(document.error());
        }
        return detail::dump_document(*document, options.indent);
    }

    Result<void> write_local_state(const std::filesystem::path& path, const LocalState& state, const WriteOptions& options) {
        if (auto error = check_extension(path, ".kicad_prl")) {
            return std::unexpected(*error);
        }
        if (auto error = detail::existing_version_problem(path, "local state file", "schema", local_state::versions::current, options.allow_version_downgrade,
                                                          detail::json_meta_version)) {
            return std::unexpected(*error);
        }
        LocalState copy = state;
        if (!copy.meta) {
            copy.meta = Meta{};
        }
        copy.meta->filename = path.filename().string();
        auto text = serialize_local_state(copy, options);
        if (!text) {
            return std::unexpected(text.error());
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written =
            detail::layout::preserving_text(path, std::move(*text), options, detail::layout::json_syntax(true),
                                            detail::layout::lenient_reader([](std::string_view t, const ReadOptions& o) { return parse_local_state(t, o); }));
        return write_text_file_atomically(path, written);
    }

    namespace {

        /// The single root list of an S-expression document, by index.
        Result<std::size_t> single_root(const std::vector<sexpr::Node>& document, std::string_view head) {
            std::optional<std::size_t> root;
            for (std::size_t i = 0; i < document.size(); ++i) {
                if (!document[i].is_list()) {
                    continue;
                }
                if (root) {
                    const auto p = document[i].position();
                    return std::unexpected(Error{
                        ErrorCode::InvalidSyntax, "line " + std::to_string(p.line) + ", column " + std::to_string(p.column) +
                                                      ": the document holds exactly one (" + std::string(head) + " ...) list"});
                }
                root = i;
            }
            if (!root) {
                return std::unexpected(Error{ErrorCode::InvalidSyntax, "the document contains no (" + std::string(head) + " ...) list"});
            }
            return *root;
        }

    }  // namespace

    // --- .kicad_pcb ------------------------------------------------------------------

    Result<ReadResult<Board>> board_from_sexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options) {
        Board board;
        const auto root = single_root(document, "kicad_pcb");
        if (!root) {
            return std::unexpected(root.error());
        }
        detail::ParseContext pc(options.validation);
        detail::pcb::Ctx ctx{pc};
        auto bound = detail::pcb::bind_board(ctx, document[*root].list());
        if (pc.failed()) {
            return std::unexpected(*pc.fatal());
        }
        if (!bound) {
            // Lenient mode only fails structurally (e.g. the root is not kicad_pcb).
            auto diagnostics = pc.take_diagnostics();
            return std::unexpected(diagnostics.empty() ? Error{ErrorCode::InvalidValue, "the document is not a board"} : diagnostics.front());
        }
        board = std::move(*bound);
        for (std::size_t i = 0; i < document.size(); ++i) {
            if (document[i].is_comment()) {
                (i < *root ? board.leading_comments : board.trailing_comments).push_back(Comment{document[i].comment().text});
            }
        }
        return ReadResult<Board>{std::move(board), pc.take_diagnostics()};
    }

    Result<ReadResult<Board>> parse_board(std::string_view text, const ReadOptions& options) {
        auto document = sexpr::parse(text, detail::pcb::parse_options);
        if (!document) {
            return std::unexpected(document.error());
        }
        return board_from_sexpr(*document, options);
    }

    Result<Board> parse_board(std::string_view text) {
        return strip_diagnostics(parse_board(text, ReadOptions{}));
    }

    Result<ReadResult<Board>> read_board(const std::filesystem::path& path, const ReadOptions& options) {
        if (auto error = check_extension(path, ".kicad_pcb")) {
            return std::unexpected(*error);
        }
        auto text = read_text_file(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = parse_board(*text, options);
        if (!result) {
            return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
        }
        return result;
    }

    Result<Board> read_board(const std::filesystem::path& path) {
        return strip_diagnostics(read_board(path, ReadOptions{}));
    }

    namespace {

        /// Boards are always written in the current format.  A board (or a
        /// footprint in it) read from a newer format is refused unless the downgrade
        /// is explicit.
        Result<std::int64_t> board_write_version(const Board& board, bool allow_downgrade) {
            if (allow_downgrade) {
                return board::versions::current;
            }
            const auto newer = [](std::int64_t version, const std::string& what) {
                return Error{
                    ErrorCode::UnsupportedVersion, what + ": format version " + std::to_string(version) + " is newer than the written version " +
                                                       std::to_string(board::versions::current) + "; writing would be a downgrade"};
            };
            if (board.version > board::versions::current) {
                return std::unexpected(newer(board.version, "kicad_pcb/version"));
            }
            std::size_t index = 0;
            for (const auto& item : board.items) {
                if (const auto* f = std::get_if<board::Footprint>(&item)) {
                    if (f->version && *f->version > board::versions::current) {
                        return std::unexpected(newer(*f->version, "kicad_pcb/footprint[" + std::to_string(index) + "]/version"));
                    }
                    ++index;
                }
            }
            return board::versions::current;
        }

        std::vector<sexpr::Node> board_document(const Board& board, sexpr::List root) {
            std::vector<sexpr::Node> nodes;
            for (const auto& c : board.leading_comments) {
                nodes.push_back(detail::node_of(c));
            }
            nodes.emplace_back(std::move(root));
            for (const auto& c : board.trailing_comments) {
                nodes.push_back(detail::node_of(c));
            }
            return nodes;
        }

    }  // namespace

    Result<std::vector<sexpr::Node>> board_to_sexpr(const Board& board, const WriteOptions& options) {
        if (auto error = detail::check_write_options(options)) {
            return std::unexpected(*error);
        }
        const auto version = board_write_version(board, options.allow_version_downgrade);
        if (!version) {
            return std::unexpected(version.error());
        }
        auto root = detail::pcb::encode_board(board, *version);
        if (!root) {
            return std::unexpected(root.error());
        }
        if (options.validation == Validation::Strict) {
            detail::ParseContext pc(Validation::Strict);
            detail::pcb::Ctx ctx{pc};
            (void)detail::pcb::bind_board(ctx, *root);
            if (pc.failed()) {
                return std::unexpected(*pc.fatal());
            }
        }
        return board_document(board, std::move(*root));
    }

    Result<std::string> serialize_board(const Board& board, const WriteOptions& options) {
        auto nodes = board_to_sexpr(board, options);
        if (!nodes) {
            return std::unexpected(nodes.error());
        }
        return sexpr::write(*nodes, sexpr::WriteStyle{.indent = options.indent});
    }

    Result<void> write_board(const std::filesystem::path& path, const Board& board, const WriteOptions& options) {
        if (auto error = check_extension(path, ".kicad_pcb")) {
            return std::unexpected(*error);
        }
        if (auto error = detail::existing_sexpr_version_problem(path, "kicad_pcb", board::versions::current, "board", options.allow_version_downgrade)) {
            return std::unexpected(*error);
        }
        auto text = serialize_board(board, options);
        if (!text) {
            return std::unexpected(text.error());
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written =
            detail::layout::preserving_text(path, std::move(*text), options, detail::layout::sexpr_syntax(detail::pcb::parse_options, true),
                                            detail::layout::lenient_reader([](std::string_view t, const ReadOptions& o) { return parse_board(t, o); }));
        return write_text_file_atomically(path, written);
    }

    std::vector<Error> validate_board(const Board& board) {
        std::vector<Error> problems;
        if (auto version = board_write_version(board, false); !version) {
            problems.push_back(version.error());
        }
        auto root = detail::pcb::encode_board(board, board::versions::current);
        if (!root) {
            problems.push_back(root.error());
            return problems;
        }
        detail::ParseContext pc(Validation::Lenient);
        detail::pcb::Ctx ctx{pc};
        (void)detail::pcb::bind_board(ctx, *root);
        for (auto& d : pc.take_diagnostics()) {
            problems.push_back(std::move(d));
        }
        if (auto text = sexpr::write(board_document(board, std::move(*root))); !text) {
            problems.push_back(text.error());
        }
        return problems;
    }

    // --- .kicad_mod ------------------------------------------------------------------

    Result<ReadResult<FootprintFile>> footprint_from_sexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options) {
        const auto root = single_root(document, "footprint");
        if (!root) {
            return std::unexpected(root.error());
        }
        detail::ParseContext pc(options.validation);
        detail::pcb::Ctx ctx{pc};
        auto bound = detail::pcb::bind_footprint_file(ctx, document[*root].list());
        if (pc.failed()) {
            return std::unexpected(*pc.fatal());
        }
        if (!bound) {
            auto diagnostics = pc.take_diagnostics();
            return std::unexpected(diagnostics.empty() ? Error{ErrorCode::InvalidValue, "the document is not a footprint"} : diagnostics.front());
        }
        FootprintFile file;
        file.footprint = std::move(*bound);
        for (std::size_t i = 0; i < document.size(); ++i) {
            if (document[i].is_comment()) {
                (i < *root ? file.leading_comments : file.trailing_comments).push_back(Comment{document[i].comment().text});
            }
        }
        return ReadResult<FootprintFile>{std::move(file), pc.take_diagnostics()};
    }

    Result<ReadResult<FootprintFile>> parse_footprint(std::string_view text, const ReadOptions& options) {
        auto document = sexpr::parse(text, detail::pcb::parse_options);
        if (!document) {
            return std::unexpected(document.error());
        }
        return footprint_from_sexpr(*document, options);
    }

    Result<FootprintFile> parse_footprint(std::string_view text) {
        return strip_diagnostics(parse_footprint(text, ReadOptions{}));
    }

    Result<ReadResult<FootprintFile>> read_footprint(const std::filesystem::path& path, const ReadOptions& options) {
        if (auto error = check_extension(path, ".kicad_mod")) {
            return std::unexpected(*error);
        }
        auto text = read_text_file(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = parse_footprint(*text, options);
        if (!result) {
            return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
        }
        return result;
    }

    Result<FootprintFile> read_footprint(const std::filesystem::path& path) {
        return strip_diagnostics(read_footprint(path, ReadOptions{}));
    }

    namespace {

        /// Footprint files are always written in the current format.  One read from
        /// a newer format is refused unless the downgrade is explicit.
        Result<std::int64_t> footprint_write_version(const FootprintFile& file, bool allow_downgrade) {
            const std::int64_t declared = file.footprint.version.value_or(board::footprint_versions::current);
            if (declared > board::footprint_versions::current && !allow_downgrade) {
                return std::unexpected(Error{
                    ErrorCode::UnsupportedVersion, "footprint/version: format version " + std::to_string(declared) + " is newer than the written version " +
                                                       std::to_string(board::footprint_versions::current) + "; writing would be a downgrade"});
            }
            return board::footprint_versions::current;
        }

        std::vector<sexpr::Node> footprint_document(const FootprintFile& file, sexpr::List root) {
            std::vector<sexpr::Node> nodes;
            for (const auto& c : file.leading_comments) {
                nodes.push_back(detail::node_of(c));
            }
            nodes.emplace_back(std::move(root));
            for (const auto& c : file.trailing_comments) {
                nodes.push_back(detail::node_of(c));
            }
            return nodes;
        }

    }  // namespace

    Result<std::vector<sexpr::Node>> footprint_to_sexpr(const FootprintFile& file, const WriteOptions& options) {
        if (auto error = detail::check_write_options(options)) {
            return std::unexpected(*error);
        }
        const auto version = footprint_write_version(file, options.allow_version_downgrade);
        if (!version) {
            return std::unexpected(version.error());
        }
        auto root = detail::pcb::encode_footprint_file(file.footprint, *version, options.keep_board_instance_data);
        if (!root) {
            return std::unexpected(root.error());
        }
        if (options.validation == Validation::Strict) {
            detail::ParseContext pc(Validation::Strict);
            detail::pcb::Ctx ctx{pc};
            (void)detail::pcb::bind_footprint_file(ctx, *root);
            if (pc.failed()) {
                return std::unexpected(*pc.fatal());
            }
        }
        return footprint_document(file, std::move(*root));
    }

    Result<std::string> serialize_footprint(const FootprintFile& file, const WriteOptions& options) {
        auto nodes = footprint_to_sexpr(file, options);
        if (!nodes) {
            return std::unexpected(nodes.error());
        }
        return sexpr::write(*nodes, sexpr::WriteStyle{.indent = options.indent});
    }

    Result<void> write_footprint(const std::filesystem::path& path, const FootprintFile& file, const WriteOptions& options) {
        if (auto error = check_extension(path, ".kicad_mod")) {
            return std::unexpected(*error);
        }
        if (auto error =
                detail::existing_sexpr_version_problem(path, "footprint", board::footprint_versions::current, "footprint", options.allow_version_downgrade)) {
            return std::unexpected(*error);
        }
        auto text = serialize_footprint(file, options);
        if (!text) {
            return std::unexpected(text.error());
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written =
            detail::layout::preserving_text(path, std::move(*text), options, detail::layout::sexpr_syntax(detail::pcb::parse_options, true),
                                            detail::layout::lenient_reader([](std::string_view t, const ReadOptions& o) { return parse_footprint(t, o); }));
        return write_text_file_atomically(path, written);
    }

    std::vector<Error> validate_footprint(const FootprintFile& file, const WriteOptions& options) {
        std::vector<Error> problems;
        if (auto version = footprint_write_version(file, false); !version) {
            problems.push_back(version.error());
        }
        auto root = detail::pcb::encode_footprint_file(file.footprint, board::footprint_versions::current, options.keep_board_instance_data);
        if (!root) {
            problems.push_back(root.error());
            return problems;
        }
        detail::ParseContext pc(Validation::Lenient);
        detail::pcb::Ctx ctx{pc};
        (void)detail::pcb::bind_footprint_file(ctx, *root);
        for (auto& d : pc.take_diagnostics()) {
            problems.push_back(std::move(d));
        }
        if (auto text = sexpr::write(footprint_document(file, std::move(*root))); !text) {
            problems.push_back(text.error());
        }
        return problems;
    }

    // --- .kicad_sch ------------------------------------------------------------------

    Schematic Schematic::make_new() {
        Schematic schematic;
        schematic.version = schematic::versions::current;
        schematic.generator = "kicad_rw";
        schematic.uuid = new_uuid();
        return schematic;
    }

    Result<ReadResult<Schematic>> schematic_from_sexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options) {
        const auto root = single_root(document, "kicad_sch");
        if (!root) {
            return std::unexpected(root.error());
        }
        detail::ParseContext pc(options.validation);
        detail::sch::Ctx ctx(pc, options.project_name);
        auto bound = detail::sch::bind_schematic(ctx, document[*root].list());
        if (pc.failed()) {
            return std::unexpected(*pc.fatal());
        }
        if (!bound) {
            auto diagnostics = pc.take_diagnostics();
            return std::unexpected(diagnostics.empty() ? Error{ErrorCode::InvalidValue, "the document is not a schematic"} : diagnostics.front());
        }
        for (std::size_t i = 0; i < document.size(); ++i) {
            if (document[i].is_comment()) {
                (i < *root ? bound->leading_comments : bound->trailing_comments).push_back(Comment{document[i].comment().text});
            }
        }
        return ReadResult<Schematic>{std::move(*bound), pc.take_diagnostics()};
    }

    Result<ReadResult<Schematic>> parse_schematic(std::string_view text, const ReadOptions& options) {
        auto document = sexpr::parse(text);
        if (!document) {
            return std::unexpected(document.error());
        }
        return schematic_from_sexpr(*document, options);
    }

    Result<Schematic> parse_schematic(std::string_view text) {
        return strip_diagnostics(parse_schematic(text, ReadOptions{}));
    }

    Result<ReadResult<Schematic>> read_schematic(const std::filesystem::path& path, const ReadOptions& options) {
        if (auto error = check_extension(path, ".kicad_sch")) {
            return std::unexpected(*error);
        }
        auto text = read_text_file(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = parse_schematic(*text, options);
        if (!result) {
            return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
        }
        return result;
    }

    Result<Schematic> read_schematic(const std::filesystem::path& path) {
        return strip_diagnostics(read_schematic(path, ReadOptions{}));
    }

    namespace {

        Result<std::int64_t> schematic_write_version(const Schematic& schematic, bool allow_downgrade) {
            if (schematic.version > schematic::versions::current && !allow_downgrade) {
                return std::unexpected(Error{
                    ErrorCode::UnsupportedVersion, "kicad_sch/version: format version " + std::to_string(schematic.version) +
                                                       " is newer than the newest supported version " + std::to_string(schematic::versions::current) +
                                                       "; writing would discard information"});
            }
            return schematic::versions::current;
        }

        std::vector<sexpr::Node> schematic_document(const Schematic& schematic, sexpr::List root) {
            std::vector<sexpr::Node> nodes;
            for (const auto& c : schematic.leading_comments) {
                nodes.push_back(detail::node_of(c));
            }
            nodes.emplace_back(std::move(root));
            for (const auto& c : schematic.trailing_comments) {
                nodes.push_back(detail::node_of(c));
            }
            return nodes;
        }

    }  // namespace

    Result<std::vector<sexpr::Node>> schematic_to_sexpr(const Schematic& schematic, const WriteOptions& options) {
        if (auto error = detail::check_write_options(options)) {
            return std::unexpected(*error);
        }
        const auto version = schematic_write_version(schematic, options.allow_version_downgrade);
        if (!version) {
            return std::unexpected(version.error());
        }
        // Conversions the specification requires but does not define.
        if (!schematic.upgrade_blockers.empty()) {
            return std::unexpected(schematic.upgrade_blockers.front());
        }
        std::vector<Error> violations;
        auto root = detail::sch::encode_schematic(schematic, *version, violations);
        if (!root) {
            return std::unexpected(root.error());
        }
        if (options.validation == Validation::Strict) {
            if (!violations.empty()) {
                return std::unexpected(violations.front());
            }
            detail::ParseContext pc(Validation::Strict);
            detail::sch::Ctx ctx(pc);
            (void)detail::sch::bind_schematic(ctx, *root);
            if (pc.failed()) {
                return std::unexpected(*pc.fatal());
            }
        }
        return schematic_document(schematic, std::move(*root));
    }

    Result<std::string> serialize_schematic(const Schematic& schematic, const WriteOptions& options) {
        auto nodes = schematic_to_sexpr(schematic, options);
        if (!nodes) {
            return std::unexpected(nodes.error());
        }
        return sexpr::write(*nodes, sexpr::WriteStyle{.indent = options.indent});
    }

    Result<void> write_schematic(const std::filesystem::path& path, const Schematic& schematic, const WriteOptions& options) {
        if (auto error = check_extension(path, ".kicad_sch")) {
            return std::unexpected(*error);
        }
        if (auto error =
                detail::existing_sexpr_version_problem(path, "kicad_sch", schematic::versions::current, "schematic", options.allow_version_downgrade)) {
            return std::unexpected(*error);
        }
        auto text = serialize_schematic(schematic, options);
        if (!text) {
            return std::unexpected(text.error());
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written =
            detail::layout::preserving_text(path, std::move(*text), options, detail::layout::sexpr_syntax(),
                                            detail::layout::lenient_reader([](std::string_view t, const ReadOptions& o) { return parse_schematic(t, o); }));
        return write_text_file_atomically(path, written);
    }

    std::vector<Error> validate_schematic(const Schematic& schematic) {
        std::vector<Error> problems;
        if (auto version = schematic_write_version(schematic, false); !version) {
            problems.push_back(version.error());
        }
        problems.insert(problems.end(), schematic.upgrade_blockers.begin(), schematic.upgrade_blockers.end());
        std::vector<Error> violations;
        auto root = detail::sch::encode_schematic(schematic, schematic::versions::current, violations);
        if (!root) {
            problems.push_back(root.error());
            return problems;
        }
        problems.insert(problems.end(), violations.begin(), violations.end());
        detail::ParseContext pc(Validation::Lenient);
        detail::sch::Ctx ctx(pc);
        (void)detail::sch::bind_schematic(ctx, *root);
        for (auto& d : pc.take_diagnostics()) {
            problems.push_back(std::move(d));
        }
        if (auto text = sexpr::write(schematic_document(schematic, std::move(*root))); !text) {
            problems.push_back(text.error());
        }
        return problems;
    }

    // --- .kicad_sym ------------------------------------------------------------------

    SymbolLibrary SymbolLibrary::make_new() {
        SymbolLibrary library;
        library.version = symbol_library::versions::current;
        library.generator = "kicad_rw";
        return library;
    }

    const schematic::LibSymbol* SymbolLibrary::find(std::string_view name) const {
        for (const auto& entry : symbols) {
            if (const auto* s = std::get_if<schematic::LibSymbol>(&entry); s && s->lib_id == name) {
                return s;
            }
        }
        return nullptr;
    }

    schematic::LibSymbol* SymbolLibrary::find(std::string_view name) {
        return const_cast<schematic::LibSymbol*>(std::as_const(*this).find(name));
    }

    namespace {

        /// The symbol-library entry points, for a standalone file or (`member`) a
        /// member of a symbol-library directory, whose parents may be in other members.
        Result<ReadResult<SymbolLibrary>> bind_library_document(const std::vector<sexpr::Node>& document, const ReadOptions& options, bool member) {
            const auto root = single_root(document, "kicad_symbol_lib");
            if (!root) {
                return std::unexpected(root.error());
            }
            detail::ParseContext pc(options.validation);
            detail::sch::Ctx ctx(pc);
            ctx.library = true;
            ctx.directory_member = member;
            auto bound = detail::sch::bind_symbol_library(ctx, document[*root].list());
            if (pc.failed()) {
                return std::unexpected(*pc.fatal());
            }
            if (!bound) {
                auto diagnostics = pc.take_diagnostics();
                return std::unexpected(diagnostics.empty() ? Error{ErrorCode::InvalidValue, "the document is not a symbol library"} : diagnostics.front());
            }
            for (std::size_t i = 0; i < document.size(); ++i) {
                if (document[i].is_comment()) {
                    (i < *root ? bound->leading_comments : bound->trailing_comments).push_back(Comment{document[i].comment().text});
                }
            }
            return ReadResult<SymbolLibrary>{std::move(*bound), pc.take_diagnostics()};
        }

        Result<ReadResult<SymbolLibrary>> parse_library_text(std::string_view text, const ReadOptions& options, bool member) {
            auto document = sexpr::parse(text, detail::sch::library_parse_options);
            if (!document) {
                return std::unexpected(document.error());
            }
            return bind_library_document(*document, options, member);
        }

        Result<ReadResult<SymbolLibrary>> read_library_file(const std::filesystem::path& path, const ReadOptions& options, bool member) {
            // A member is any file name ending in the extension, `.kicad_sym` itself included.
            if (auto error = check_extension(path, ".kicad_sym"); error && !(member && path.filename() == ".kicad_sym")) {
                return std::unexpected(*error);
            }
            auto text = read_text_file(path);
            if (!text) {
                return std::unexpected(text.error());
            }
            auto result = parse_library_text(*text, options, member);
            if (!result) {
                return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
            }
            return result;
        }

    }  // namespace

    Result<ReadResult<SymbolLibrary>> symbol_library_from_sexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options) {
        return bind_library_document(document, options, false);
    }

    Result<ReadResult<SymbolLibrary>> parse_symbol_library(std::string_view text, const ReadOptions& options) {
        return parse_library_text(text, options, false);
    }

    Result<SymbolLibrary> parse_symbol_library(std::string_view text) {
        return strip_diagnostics(parse_symbol_library(text, ReadOptions{}));
    }

    Result<ReadResult<SymbolLibrary>> read_symbol_library(const std::filesystem::path& path, const ReadOptions& options) {
        return read_library_file(path, options, false);
    }

    Result<SymbolLibrary> read_symbol_library(const std::filesystem::path& path) {
        return strip_diagnostics(read_symbol_library(path, ReadOptions{}));
    }

    namespace {

        /// Libraries are always written in the current format.  One read from a
        /// newer format is refused unless the downgrade is explicit.
        Result<std::int64_t> symbol_library_write_version(const SymbolLibrary& library, bool allow_downgrade) {
            if (library.version > symbol_library::versions::current && !allow_downgrade) {
                return std::unexpected(Error{
                    ErrorCode::UnsupportedVersion, "kicad_symbol_lib/version: format version " + std::to_string(library.version) +
                                                       " is newer than the newest supported version " + std::to_string(symbol_library::versions::current) +
                                                       "; writing would discard information"});
            }
            return symbol_library::versions::current;
        }

        std::vector<sexpr::Node> symbol_library_document(const SymbolLibrary& library, sexpr::List root) {
            std::vector<sexpr::Node> nodes;
            for (const auto& c : library.leading_comments) {
                nodes.push_back(detail::node_of(c));
            }
            nodes.emplace_back(std::move(root));
            for (const auto& c : library.trailing_comments) {
                nodes.push_back(detail::node_of(c));
            }
            return nodes;
        }

        /// Re-bind an encoded library with the reader's rules.
        void bind_written_library(detail::ParseContext& pc, const sexpr::List& root, bool member) {
            detail::sch::Ctx ctx(pc);
            ctx.library = true;
            ctx.directory_member = member;
            (void)detail::sch::bind_symbol_library(ctx, root);
        }

        Result<std::vector<sexpr::Node>> library_to_sexpr(const SymbolLibrary& library, const WriteOptions& options, bool member) {
            if (auto error = detail::check_write_options(options)) {
                return std::unexpected(*error);
            }
            const auto version = symbol_library_write_version(library, options.allow_version_downgrade);
            if (!version) {
                return std::unexpected(version.error());
            }
            // Conversions the specification requires but does not define.
            if (!library.upgrade_blockers.empty()) {
                return std::unexpected(library.upgrade_blockers.front());
            }
            std::vector<Error> violations;
            auto root = detail::sch::encode_symbol_library(library, *version, violations);
            if (!root) {
                return std::unexpected(root.error());
            }
            if (options.validation == Validation::Strict) {
                if (!violations.empty()) {
                    return std::unexpected(violations.front());
                }
                detail::ParseContext pc(Validation::Strict);
                bind_written_library(pc, *root, member);
                if (pc.failed()) {
                    return std::unexpected(*pc.fatal());
                }
            }
            return symbol_library_document(library, std::move(*root));
        }

        Result<std::string> serialize_library(const SymbolLibrary& library, const WriteOptions& options, bool member) {
            auto nodes = library_to_sexpr(library, options, member);
            if (!nodes) {
                return std::unexpected(nodes.error());
            }
            return sexpr::write(*nodes, sexpr::WriteStyle{.indent = options.indent});
        }

        std::vector<Error> validate_library(const SymbolLibrary& library, bool member) {
            std::vector<Error> problems;
            if (auto version = symbol_library_write_version(library, false); !version) {
                problems.push_back(version.error());
            }
            problems.insert(problems.end(), library.upgrade_blockers.begin(), library.upgrade_blockers.end());
            std::vector<Error> violations;
            auto root = detail::sch::encode_symbol_library(library, symbol_library::versions::current, violations);
            if (!root) {
                problems.push_back(root.error());
                return problems;
            }
            problems.insert(problems.end(), violations.begin(), violations.end());
            detail::ParseContext pc(Validation::Lenient);
            bind_written_library(pc, *root, member);
            for (auto& d : pc.take_diagnostics()) {
                problems.push_back(std::move(d));
            }
            if (auto text = sexpr::write(symbol_library_document(library, std::move(*root))); !text) {
                problems.push_back(text.error());
            }
            return problems;
        }

    }  // namespace

    Result<std::vector<sexpr::Node>> symbol_library_to_sexpr(const SymbolLibrary& library, const WriteOptions& options) {
        return library_to_sexpr(library, options, false);
    }

    Result<std::string> serialize_symbol_library(const SymbolLibrary& library, const WriteOptions& options) {
        return serialize_library(library, options, false);
    }

    Result<void> write_symbol_library(const std::filesystem::path& path, const SymbolLibrary& library, const WriteOptions& options) {
        if (auto error = check_extension(path, ".kicad_sym")) {
            return std::unexpected(*error);
        }
        if (auto error = detail::existing_sexpr_version_problem(path, "kicad_symbol_lib", symbol_library::versions::current, "symbol library",
                                                                options.allow_version_downgrade)) {
            return std::unexpected(*error);
        }
        auto text = serialize_library(library, options, false);
        if (!text) {
            return std::unexpected(text.error());
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written = detail::layout::preserving_text(
            path, std::move(*text), options, detail::layout::sexpr_syntax(detail::sch::library_parse_options),
            detail::layout::lenient_reader([](std::string_view t, const ReadOptions& o) { return parse_symbol_library(t, o); }));
        return write_text_file_atomically(path, written);
    }

    std::vector<Error> validate_symbol_library(const SymbolLibrary& library) {
        return validate_library(library, false);
    }

    Result<std::string> serialize_symbol_library_member(const SymbolLibrary& member, const WriteOptions& options) {
        return serialize_library(member, options, true);
    }

    namespace detail {

        Result<ReadResult<SymbolLibrary>> read_symbol_library_member(const std::filesystem::path& path, const ReadOptions& options) {
            return read_library_file(path, options, true);
        }

        std::string symbol_library_member_text(const std::filesystem::path& path, std::string canonical, const WriteOptions& options) {
            return layout::preserving_text(path, std::move(canonical), options, layout::sexpr_syntax(sch::library_parse_options),
                                           layout::lenient_reader([](std::string_view t, const ReadOptions& o) { return parse_library_text(t, o, true); }));
        }

        std::optional<Error> check_symbol_library_overwrite(const std::filesystem::path& path, bool allow_downgrade) {
            return detail::existing_sexpr_version_problem(path, "kicad_symbol_lib", symbol_library::versions::current, "symbol library", allow_downgrade);
        }

        Result<std::string> read_file(const std::filesystem::path& path) {
            return read_text_file(path);
        }

        Result<void> write_file_atomically(const std::filesystem::path& path, const std::string& text) {
            return write_text_file_atomically(path, text);
        }

        std::vector<Error> validate_symbol_library_member(const SymbolLibrary& library) {
            return validate_library(library, true);
        }

    }  // namespace detail

    // --- .kicad_dru ------------------------------------------------------------------

    namespace {

        Result<ReadResult<CustomRules>> bind_custom_rules_document(const std::vector<sexpr::Node>& document, std::string_view source,
                                                                   detail::ParseContext& pc) {
            auto bound = detail::dru::bind_custom_rules(pc, document, source);
            if (pc.failed()) {
                return std::unexpected(*pc.fatal());
            }
            if (!bound) {
                return std::unexpected(Error{ErrorCode::InvalidValue, "the document is not a design-rules file"});
            }
            return ReadResult<CustomRules>{std::move(*bound), pc.take_diagnostics()};
        }

    }  // namespace

    Result<ReadResult<CustomRules>> custom_rules_from_sexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options) {
        detail::ParseContext pc(options.validation);
        return bind_custom_rules_document(document, {}, pc);
    }

    Result<ReadResult<CustomRules>> parse_custom_rules(std::string_view text, const ReadOptions& options) {
        if (text.starts_with("\xEF\xBB\xBF")) {
            text.remove_prefix(3);  // UTF-8 byte-order mark
        }
        detail::ParseContext pc(options.validation);
        std::string expanded;
        if (options.text_variables) {
            expanded = detail::dru::expand_text_variables(pc, text, *options.text_variables);
            if (pc.failed()) {
                return std::unexpected(*pc.fatal());
            }
            text = expanded;
        }
        auto document = sexpr::parse(text, detail::dru::parse_options);
        if (!document) {
            return std::unexpected(document.error());
        }
        return bind_custom_rules_document(*document, text, pc);
    }

    Result<CustomRules> parse_custom_rules(std::string_view text) {
        return strip_diagnostics(parse_custom_rules(text, ReadOptions{}));
    }

    Result<ReadResult<CustomRules>> read_custom_rules(const std::filesystem::path& path, const ReadOptions& options) {
        if (auto error = check_extension(path, ".kicad_dru")) {
            return std::unexpected(*error);
        }
        auto text = read_text_file(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = parse_custom_rules(*text, options);
        if (!result) {
            return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
        }
        return result;
    }

    Result<CustomRules> read_custom_rules(const std::filesystem::path& path) {
        return strip_diagnostics(read_custom_rules(path, ReadOptions{}));
    }

    namespace {

        std::optional<Error> custom_rules_version_problem(std::int64_t version, bool allow_downgrade) {
            if (version > custom_rules::versions::current && !allow_downgrade) {
                return Error{
                    ErrorCode::UnsupportedVersion, "version: format version " + std::to_string(version) + " is newer than the newest supported version " +
                                                       std::to_string(custom_rules::versions::current) + "; writing would discard information"};
            }
            return std::nullopt;
        }

        /// The declared version of an existing design-rules file, if it has one.
        std::optional<std::int64_t> existing_custom_rules_version(const std::filesystem::path& path) {
            auto text = read_text_file(path);
            if (!text) {
                return std::nullopt;
            }
            auto existing = sexpr::parse(*text, detail::dru::parse_options);
            if (!existing) {
                return std::nullopt;
            }
            for (const auto& node : *existing) {
                if (node.is_list() && node.list().head == "version" && node.list().args.size() == 1 && node.list().args[0].is_atom()) {
                    const std::string& v = node.list().args[0].atom().value;
                    std::int64_t version = 0;
                    const auto r = std::from_chars(v.data(), v.data() + v.size(), version);
                    if (r.ec == std::errc{} && r.ptr == v.data() + v.size()) {
                        return version;
                    }
                }
            }
            return std::nullopt;
        }

    }  // namespace

    Result<std::vector<sexpr::Node>> custom_rules_to_sexpr(const CustomRules& rules, const WriteOptions& options) {
        if (auto error = detail::check_write_options(options)) {
            return std::unexpected(*error);
        }
        if (auto error = custom_rules_version_problem(rules.version, options.allow_version_downgrade)) {
            return std::unexpected(*error);
        }
        std::vector<Error> violations;
        auto nodes = detail::dru::encode_custom_rules(rules, violations);
        if (!nodes) {
            return std::unexpected(nodes.error());
        }
        if (options.validation == Validation::Strict) {
            if (!violations.empty()) {
                return std::unexpected(violations.front());
            }
            detail::ParseContext pc(Validation::Strict);
            (void)detail::dru::bind_custom_rules(pc, *nodes);
            if (pc.failed()) {
                return std::unexpected(*pc.fatal());
            }
        }
        return nodes;
    }

    Result<std::string> serialize_custom_rules(const CustomRules& rules, const WriteOptions& options) {
        auto nodes = custom_rules_to_sexpr(rules, options);
        if (!nodes) {
            return std::unexpected(nodes.error());
        }
        return sexpr::write(*nodes, sexpr::WriteStyle{.indent = options.indent});
    }

    Result<void> write_custom_rules(const std::filesystem::path& path, const CustomRules& rules, const WriteOptions& options) {
        if (auto error = check_extension(path, ".kicad_dru")) {
            return std::unexpected(*error);
        }
        if (auto error = detail::existing_version_problem(path, "design-rules file", "format", custom_rules::versions::current, options.allow_version_downgrade,
                                                          existing_custom_rules_version)) {
            return std::unexpected(*error);
        }
        auto text = serialize_custom_rules(rules, options);
        if (!text) {
            return std::unexpected(text.error());
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written =
            detail::layout::preserving_text(path, std::move(*text), options, detail::layout::sexpr_syntax(detail::dru::parse_options),
                                            detail::layout::lenient_reader([](std::string_view t, const ReadOptions& o) { return parse_custom_rules(t, o); }));
        return write_text_file_atomically(path, written);
    }

    std::vector<Error> validate_custom_rules(const CustomRules& rules) {
        std::vector<Error> problems;
        if (auto error = custom_rules_version_problem(rules.version, false)) {
            problems.push_back(*error);
        }
        std::vector<Error> violations;
        auto nodes = detail::dru::encode_custom_rules(rules, violations);
        if (!nodes) {
            problems.push_back(nodes.error());
            return problems;
        }
        problems.insert(problems.end(), violations.begin(), violations.end());
        detail::ParseContext pc(Validation::Lenient);
        (void)detail::dru::bind_custom_rules(pc, *nodes);
        for (auto& d : pc.take_diagnostics()) {
            problems.push_back(std::move(d));
        }
        if (auto text = sexpr::write(*nodes); !text) {
            problems.push_back(text.error());
        }
        return problems;
    }

}  // namespace kicad
