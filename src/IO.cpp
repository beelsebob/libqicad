/// @file
/// Text and file entry points, plus small out-of-line helpers of the model.
#include <algorithm>
#include <array>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string_view>
#include <string>
#include <system_error>
#include <utility>

#include "Detail/Board.hpp"
#include "Detail/BoardSpace.hpp"
#include "Detail/Compatibility.hpp"
#include "Detail/CustomRules.hpp"
#include "Detail/DocumentAccess.hpp"
#include "Detail/Files.hpp"
#include "Detail/Layout.hpp"
#include "Detail/Paths.hpp"
#include "Detail/Reader.hpp"
#include "Detail/SExpressionIO.hpp"
#include "Detail/Schematic.hpp"
#include "Detail/Settings.hpp"
#include "Detail/SymbolLibraryMember.hpp"
#include "Detail/Unrecognized.hpp"
#include "Detail/Writer.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/Document.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Json.hpp"
#include "QiCad/LocalState.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Project/ComponentClassSettings.hpp"
#include "QiCad/Project/NetSettings.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Symbol.hpp"
#include "QiCad/SymbolLibrary.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad {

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
            case ErrorCode::FontNotFound:
                return "FontNotFound";
            case ErrorCode::RenderingFailed:
                return "RenderingFailed";
            case ErrorCode::DocumentChanged:
                return "DocumentChanged";
            case ErrorCode::NetworkError:
                return "NetworkError";
            case ErrorCode::InvalidArchive:
                return "InvalidArchive";
            case ErrorCode::NotALibrary:
                return "NotALibrary";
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

    constinit const Generator Generator::currentLibQiCad{.name = "qicad", .version = QICAD_VERSION};

    // The members the specification lists for a minimal interoperable writer.
    Project::Project()
        : Document(project::Content{
              .metadata = Metadata{.version = project::versions::current, .filename = std::nullopt, .extra = Json::object()},
              .textVariables = StringMap{},
              .netSettings =
                  project::NetSettings{.metadata = Metadata{.version = project::versions::netSettings, .filename = std::nullopt, .extra = Json::object()}}}) {}

    void Project::setPath(std::optional<std::filesystem::path> path) {
        _path = path ? std::optional(std::filesystem::absolute(*path).lexically_normal()) : std::nullopt;
    }

    Environment Project::environment() const {
        Environment result;
        result.project = this;
        if (textVariables()) {
            result.textVariables.push_back(*textVariables());
        }
        result.projectPath = _path;
        return result;
    }

    Footprint::Footprint(board::FootprintContent content) : Document(std::move(content)) {
        numberItems(&board::FootprintContent::items);
        finishContent([](board::FootprintContent& held) { detail::ParentAccess::setParent(held, nullptr); });
    }

    Footprint::Footprint(std::string name)
        : Document(
              board::FootprintContent{.libraryId = std::move(name), .version = board::footprintVersions::current, .generator = Generator::currentLibQiCad}) {}

    Board::Board() : Document(board::Content{.generator = Generator::currentLibQiCad}) {}

    LocalState::LocalState()
        : Document(localState::Content{.metadata = Metadata{.version = localState::versions::current, .filename = std::nullopt, .extra = Json::object()}}) {}

    // --- files ---------------------------------------------------------------------

    namespace {

        namespace fs = std::filesystem;
        using detail::quoted;

        std::optional<Error> checkExtension(const fs::path& path, std::string_view extension) {
            if (path.extension() != extension) {
                return Error{ErrorCode::InvalidFileName, quoted(path) + ": file name must end in \"" + std::string(extension) + "\""};
            }
            return std::nullopt;
        }

        Result<std::string> readTextFile(const fs::path& path) {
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
        Result<void> writeTextFileAtomically(const fs::path& path, const std::string& text) {
            fs::path temporary;
            std::error_code existsEc;
            do {
                temporary = path.parent_path() / (".qicad-" + newUuid().str() + ".tmp");
            } while (fs::exists(temporary, existsEc));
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
        Result<ReadResult<T>> parseDocument(std::string_view text, const ReadOptions& options, FromJson fromJson) {
            detail::ParseContext ctx(options.validation);
            auto document = detail::parseJsonText(text, ctx);
            if (!document) {
                return std::unexpected(document.error());
            }
            if (ctx.failed()) {
                return std::unexpected(*ctx.fatal());
            }
            auto diagnostics = ctx.takeDiagnostics();
            auto result = fromJson(*document, options);
            if (!result) {
                return result;
            }
            diagnostics.insert(diagnostics.end(), std::make_move_iterator(result->diagnostics.begin()), std::make_move_iterator(result->diagnostics.end()));
            result->diagnostics = std::move(diagnostics);
            return result;
        }

        template <class T>
        Result<T> stripDiagnostics(Result<ReadResult<T>> result) {
            if (!result) {
                return std::unexpected(std::move(result.error()));
            }
            return std::move(result->value);
        }

    }  // namespace

    // --- .kicad_pro ------------------------------------------------------------------

    Result<ReadResult<Project>> Project::parse(std::string_view text, const ReadOptions& options) {
        return parseDocument<Project>(text, options, [](const Json& document, const ReadOptions& opts) { return Project::fromJson(document, opts); });
    }

    Result<Project> Project::parse(std::string_view text) {
        return stripDiagnostics(Project::parse(text, ReadOptions{}));
    }

    Result<ReadResult<Project>> Project::read(const std::filesystem::path& path, const ReadOptions& options) {
        if (auto error = checkExtension(path, ".kicad_pro")) {
            return std::unexpected(*error);
        }
        auto text = readTextFile(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = Project::parse(*text, options);
        if (!result) {
            return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
        }
        result->value.markSaved();
        result->value.setPath(path);
        return result;
    }

    Result<Project> Project::read(const std::filesystem::path& path) {
        return stripDiagnostics(Project::read(path, ReadOptions{}));
    }

    Result<std::string> Project::serialize(const WriteOptions& options) const {
        const auto& project = *this;
        auto document = project.toJson(options);
        if (!document) {
            return std::unexpected(document.error());
        }
        return detail::dumpDocument(*document, options.indent);
    }

    Result<void> Project::write(const std::filesystem::path& path, const WriteOptions& options) const {
        const auto& project = *this;
        if (auto error = checkExtension(path, ".kicad_pro")) {
            return std::unexpected(*error);
        }
        if (auto error = detail::existingVersionProblem(path, "project", "schema", project::versions::current, options.allowVersionDowngrade || options.release,
                                                        detail::jsonMetadataVersion)) {
            return std::unexpected(*error);
        }
        auto copy = project.content();
        if (!copy.metadata) {
            copy.metadata = Metadata{};
        }
        copy.metadata->filename = path.filename().string();
        auto text = Project(std::move(copy)).serialize(options);
        if (!text) {
            return std::unexpected(text.error());
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written =
            detail::layout::preservingText(path, std::move(*text), options, detail::layout::jsonSyntax(true),
                                           detail::layout::lenientReader([](std::string_view t, const ReadOptions& o) { return Project::parse(t, o); }));
        auto saved = writeTextFileAtomically(path, written);
        if (saved) {
            markSaved();
        }
        return saved;
    }

    // --- .kicad_prl ------------------------------------------------------------------

    Result<ReadResult<LocalState>> LocalState::parse(std::string_view text, const ReadOptions& options) {
        return parseDocument<LocalState>(text, options, [](const Json& document, const ReadOptions& opts) { return LocalState::fromJson(document, opts); });
    }

    Result<LocalState> LocalState::parse(std::string_view text) {
        return stripDiagnostics(LocalState::parse(text, ReadOptions{}));
    }

    Result<ReadResult<LocalState>> LocalState::read(const std::filesystem::path& path, const ReadOptions& options) {
        if (auto error = checkExtension(path, ".kicad_prl")) {
            return std::unexpected(*error);
        }
        auto text = readTextFile(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = LocalState::parse(*text, options);
        if (!result) {
            return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
        }
        result->value.markSaved();
        return result;
    }

    Result<LocalState> LocalState::read(const std::filesystem::path& path) {
        return stripDiagnostics(LocalState::read(path, ReadOptions{}));
    }

    Result<std::string> LocalState::serialize(const WriteOptions& options) const {
        const auto& state = *this;
        auto document = state.toJson(options);
        if (!document) {
            return std::unexpected(document.error());
        }
        return detail::dumpDocument(*document, options.indent);
    }

    Result<void> LocalState::write(const std::filesystem::path& path, const WriteOptions& options) const {
        const auto& state = *this;
        if (auto error = checkExtension(path, ".kicad_prl")) {
            return std::unexpected(*error);
        }
        if (auto error = detail::existingVersionProblem(path, "local state file", "schema", localState::versions::current,
                                                        options.allowVersionDowngrade || options.release,
                                                        detail::jsonMetadataVersion)) {
            return std::unexpected(*error);
        }
        auto copy = state.content();
        if (!copy.metadata) {
            copy.metadata = Metadata{};
        }
        copy.metadata->filename = path.filename().string();
        auto text = LocalState(std::move(copy)).serialize(options);
        if (!text) {
            return std::unexpected(text.error());
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written =
            detail::layout::preservingText(path, std::move(*text), options, detail::layout::jsonSyntax(true),
                                           detail::layout::lenientReader([](std::string_view t, const ReadOptions& o) { return LocalState::parse(t, o); }));
        auto saved = writeTextFileAtomically(path, written);
        if (saved) {
            markSaved();
        }
        return saved;
    }

    namespace {

        /// The single root list of an S-expression document, by index.
        Result<std::size_t> singleRoot(const std::vector<sexpr::Node>& document, std::string_view head) {
            std::optional<std::size_t> root;
            for (std::size_t i = 0; i < document.size(); ++i) {
                if (!document[i].isList()) {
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

    Result<ReadResult<Board>> boardFromSexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options) {
        const auto root = singleRoot(document, "kicad_pcb");
        if (!root) {
            return std::unexpected(root.error());
        }
        detail::ParseContext pc(options.validation);
        detail::pcb::Ctx ctx{pc};
        auto bound = detail::pcb::bindBoard(ctx, document[*root].list());
        if (pc.failed()) {
            return std::unexpected(*pc.fatal());
        }
        if (!bound) {
            // Lenient mode only fails structurally (e.g. the root is not kicad_pcb).
            auto diagnostics = pc.takeDiagnostics();
            return std::unexpected(diagnostics.empty() ? Error{ErrorCode::InvalidValue, "the document is not a board"} : diagnostics.front());
        }
        board::Content board = std::move(*bound);
        for (std::size_t i = 0; i < document.size(); ++i) {
            if (document[i].isComment()) {
                (i < *root ? board.leadingComments : board.trailingComments).push_back(Comment{document[i].comment().text});
            }
        }
        return ReadResult<Board>{Board(std::move(board)), pc.takeDiagnostics()};
    }

    Result<ReadResult<Board>> Board::parse(std::string_view text, const ReadOptions& options) {
        auto document = sexpr::parse(text, detail::pcb::parseOptions);
        if (!document) {
            return std::unexpected(document.error());
        }
        return boardFromSexpr(*document, options);
    }

    Result<Board> Board::parse(std::string_view text) {
        return stripDiagnostics(Board::parse(text, ReadOptions{}));
    }

    Result<ReadResult<Board>> Board::read(const std::filesystem::path& path, const ReadOptions& options) {
        if (auto error = checkExtension(path, ".kicad_pcb")) {
            return std::unexpected(*error);
        }
        auto text = readTextFile(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = Board::parse(*text, options);
        if (!result) {
            return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
        }
        result->value.markSaved();
        return result;
    }

    Result<Board> Board::read(const std::filesystem::path& path) {
        return stripDiagnostics(Board::read(path, ReadOptions{}));
    }

    namespace {

        /// Boards are always written in the current format.  A board (or a
        /// footprint in it) read from a newer format is refused unless the downgrade
        /// is explicit.
        Result<std::int64_t> boardWriteVersion(const Board& board, bool allowDowngrade) {
            if (allowDowngrade) {
                return board::versions::current;
            }
            const auto newer = [](std::int64_t version, const std::string& what) {
                return Error{
                    ErrorCode::UnsupportedVersion, what + ": format version " + std::to_string(version) + " is newer than the written version " +
                                                       std::to_string(board::versions::current) + "; writing would be a downgrade"};
            };
            if (board.version() > board::versions::current) {
                return std::unexpected(newer(board.version(), "kicad_pcb/version"));
            }
            std::size_t index = 0;
            for (const auto& item : board.items()) {
                if (const auto* f = qicad::getIf<board::FootprintInstanceItem>(&item)) {
                    if (f->footprint.version && *f->footprint.version > board::versions::current) {
                        return std::unexpected(newer(*f->footprint.version, "kicad_pcb/footprint[" + std::to_string(index) + "]/version"));
                    }
                    ++index;
                }
            }
            return board::versions::current;
        }

        std::vector<sexpr::Node> boardDocument(const Board& board, sexpr::List root) {
            std::vector<sexpr::Node> nodes;
            for (const auto& c : board.leadingComments()) {
                nodes.push_back(detail::nodeOf(c));
            }
            nodes.emplace_back(std::move(root));
            for (const auto& c : board.trailingComments()) {
                nodes.push_back(detail::nodeOf(c));
            }
            return nodes;
        }

    }  // namespace

    Result<std::vector<sexpr::Node>> boardToSexpr(const Board& board, const WriteOptions& options) {
        if (auto error = detail::checkWriteOptions(options)) {
            return std::unexpected(*error);
        }
        const auto version = boardWriteVersion(board, options.allowVersionDowngrade || options.release);
        if (!version) {
            return std::unexpected(version.error());
        }
        auto root = detail::pcb::encodeBoard(board, *version, options.maxError);
        if (!root) {
            return std::unexpected(root.error());
        }
        if (options.release) {
            // The board model is in KiCad 10's format already, and the encoder
            // refuses the later forms it knows; those kept unread from a newer
            // file are left out, as Board::compatibility() says.
            static_assert(board::versions::current == 20260206);
            detail::leaveOutKeptForms(*root, board.version(), formatVersions(*options.release).board);
        }
        if (options.validation == Validation::Strict) {
            detail::ParseContext pc(Validation::Strict);
            detail::pcb::Ctx ctx{pc};
            (void)detail::pcb::bindBoard(ctx, *root);
            if (pc.failed()) {
                return std::unexpected(*pc.fatal());
            }
        }
        return boardDocument(board, std::move(*root));
    }

    Result<std::string> Board::serialize(const WriteOptions& options) const {
        const auto& board = *this;
        auto nodes = boardToSexpr(board, options);
        if (!nodes) {
            return std::unexpected(nodes.error());
        }
        return sexpr::write(*nodes, sexpr::WriteStyle{.indent = options.indent});
    }

    Result<void> Board::write(const std::filesystem::path& path, const WriteOptions& options) const {
        const auto& board = *this;
        if (auto error = checkExtension(path, ".kicad_pcb")) {
            return std::unexpected(*error);
        }
        if (auto error =
                detail::existingSexprVersionProblem(path, "kicad_pcb", board::versions::current, "board", options.allowVersionDowngrade || options.release)) {
            return std::unexpected(*error);
        }
        auto text = board.serialize(options);
        if (!text) {
            return std::unexpected(text.error());
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written =
            detail::layout::preservingText(path, std::move(*text), options, detail::layout::sexprSyntax(detail::pcb::parseOptions, true),
                                           detail::layout::lenientReader([](std::string_view t, const ReadOptions& o) { return Board::parse(t, o); }));
        auto saved = writeTextFileAtomically(path, written);
        if (saved) {
            markSaved();
        }
        return saved;
    }

    namespace {

        /// The forms of a board that hold its settings, in the order they are
        /// written.
        constexpr std::array<std::string_view, 10> boardSettingForms = {"version", "generator", "generator_version", "general", "page", "paper", "title_block", "layers", "setup", "property"};

        constexpr std::array<std::string_view, 7> schematicSettingForms = {"version", "generator", "generator_version", "uuid", "page", "paper",
                                                                             "title_block"};

        /// Reads the document `D` in `text` from only its forms `heads`.
        template <class D>
        Result<ReadResult<D>> parseOnly(const fs::path& path, std::string_view text, std::string_view root, std::span<const std::string_view> heads,
                                        const ReadOptions& options) {
            auto header = detail::settings::withOnly(text, root, heads);
            if (!header) {
                return std::unexpected(Error{header.error().code, quoted(path) + ": " + header.error().message});
            }
            auto result = D::parse(*header, options);
            if (!result) {
                return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
            }
            return result;
        }

        /// Writes `written`'s forms `changed` into the file at `path`, as
        /// detail::settings::splice() does.
        Result<void> spliceInto(const fs::path& path, std::string_view original, const Result<std::string>& written, std::string_view root,
                                std::span<const std::string_view> order, std::span<const std::string_view> changed) {
            if (!written) {
                return std::unexpected(written.error());
            }
            if (changed.empty()) {
                return {};
            }
            auto spliced = detail::settings::splice(original, *written, root, order, changed);
            if (!spliced) {
                return std::unexpected(Error{spliced.error().code, quoted(path) + ": " + spliced.error().message});
            }
            return writeTextFileAtomically(path, *spliced);
        }

    }  // namespace

    Result<ReadResult<Board>> Board::readSettings(const std::filesystem::path& path, const ReadOptions& options) {
        if (auto error = checkExtension(path, ".kicad_pcb")) {
            return std::unexpected(*error);
        }
        auto text = readTextFile(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = parseOnly<Board>(path, *text, "kicad_pcb", boardSettingForms, options);
        if (result) {
            result->value.markSaved();
        }
        return result;
    }

    Result<void> Board::writeSettings(const std::filesystem::path& path, const WriteOptions& options) const {
        if (auto error = checkExtension(path, ".kicad_pcb")) {
            return std::unexpected(*error);
        }
        auto text = readTextFile(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto before = parseOnly<Board>(path, *text, "kicad_pcb", boardSettingForms, ReadOptions{.validation = Validation::Lenient});
        if (!before) {
            return std::unexpected(before.error());
        }
        const Board& file = before->value;
        std::vector<std::string_view> changed;
        if (file.generalSettings() != generalSettings()) {
            changed.push_back("general");
        }
        if (file.pageSetup() != pageSetup()) {
            changed.push_back("paper");
        }
        if (file.titleBlock() != titleBlock()) {
            changed.push_back("title_block");
        }
        if (file.setup() != setup()) {
            changed.push_back("setup");
        }
        if (file.layers() != layers()) {
            changed.push_back("layers");
        }
        if (file.properties() != properties()) {
            changed.push_back("property");
        }
        board::Content settings;
        settings.version = version();
        settings.generator = content().generator;
        settings.generalSettings = generalSettings();
        settings.pageSetup = pageSetup();
        settings.titleBlock = titleBlock();
        settings.layers = content().layers;
        settings.setup = setup();
        settings.properties = properties();
        return spliceInto(path, *text, Board(std::move(settings)).serialize(options), "kicad_pcb", boardSettingForms, changed);
    }

    Result<ReadResult<Schematic>> Schematic::readSettings(const std::filesystem::path& path, const ReadOptions& options) {
        if (auto error = checkExtension(path, ".kicad_sch")) {
            return std::unexpected(*error);
        }
        auto text = readTextFile(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = parseOnly<Schematic>(path, *text, "kicad_sch", schematicSettingForms, options);
        if (result) {
            result->value.markSaved();
        }
        return result;
    }

    Result<void> Schematic::writeSettings(const std::filesystem::path& path, const WriteOptions& options) const {
        if (auto error = checkExtension(path, ".kicad_sch")) {
            return std::unexpected(*error);
        }
        auto text = readTextFile(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto before = parseOnly<Schematic>(path, *text, "kicad_sch", schematicSettingForms, ReadOptions{.validation = Validation::Lenient});
        if (!before) {
            return std::unexpected(before.error());
        }
        const Schematic& file = before->value;
        std::vector<std::string_view> changed;
        if (file.pageSetup() != pageSetup()) {
            changed.push_back("paper");
        }
        if (file.titleBlock() != titleBlock()) {
            changed.push_back("title_block");
        }
        schematic::Content settings;
        settings.version = content().version;
        settings.generator = content().generator;
        settings.rootSheetId = content().rootSheetId;
        settings.pageSetup = pageSetup();
        settings.titleBlock = titleBlock();
        return spliceInto(path, *text, Schematic(std::move(settings)).serialize(options), "kicad_sch", schematicSettingForms, changed);
    }

    Compatibility Board::compatibility(KiCadRelease release) const {
        Compatibility out;
        auto root = detail::pcb::encodeBoard(*this, board::versions::current, WriteOptions{}.maxError);
        if (!root) {
            out.refused.push_back(std::move(root.error()));
            return out;
        }
        detail::refuseKeptForms(*root, version(), formatVersions(release).board, out);
        return out;
    }

    std::vector<Error> Board::validate() const {
        const auto& board = *this;
        std::vector<Error> problems;
        if (auto version = boardWriteVersion(board, false); !version) {
            problems.push_back(version.error());
        }
        auto root = detail::pcb::encodeBoard(board, board::versions::current, WriteOptions{}.maxError);
        if (!root) {
            problems.push_back(root.error());
            return problems;
        }
        detail::ParseContext pc(Validation::Lenient);
        detail::pcb::Ctx ctx{pc};
        (void)detail::pcb::bindBoard(ctx, *root);
        for (auto& d : pc.takeDiagnostics()) {
            problems.push_back(std::move(d));
        }
        if (auto text = sexpr::write(boardDocument(board, std::move(*root))); !text) {
            problems.push_back(text.error());
        }
        return problems;
    }

    // --- .kicad_mod ------------------------------------------------------------------

    Result<ReadResult<Footprint>> footprintFromSexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options) {
        const auto root = singleRoot(document, "footprint");
        if (!root) {
            return std::unexpected(root.error());
        }
        detail::ParseContext pc(options.validation);
        detail::pcb::Ctx ctx{pc};
        auto bound = detail::pcb::bindFootprintFile(ctx, document[*root].list());
        if (pc.failed()) {
            return std::unexpected(*pc.fatal());
        }
        if (!bound) {
            auto diagnostics = pc.takeDiagnostics();
            return std::unexpected(diagnostics.empty() ? Error{ErrorCode::InvalidValue, "the document is not a footprint"} : diagnostics.front());
        }
        board::FootprintContent file = std::move(*bound);
        std::size_t leading = 0;
        for (std::size_t i = 0; i < document.size(); ++i) {
            if (document[i].isComment()) {
                // Those inside a library file's outer record are in it already.
                auto& comments = i < *root ? file.leadingComments : file.trailingComments;
                comments.insert(i < *root ? comments.begin() + static_cast<std::ptrdiff_t>(leading++) : comments.end(), Comment{document[i].comment().text});
            }
        }
        return ReadResult<Footprint>{Footprint(std::move(file)), pc.takeDiagnostics()};
    }

    Result<ReadResult<Footprint>> Footprint::parse(std::string_view text, const ReadOptions& options) {
        auto document = sexpr::parse(text, detail::pcb::parseOptions);
        if (!document) {
            return std::unexpected(document.error());
        }
        return footprintFromSexpr(*document, options);
    }

    Result<Footprint> Footprint::parse(std::string_view text) {
        return stripDiagnostics(Footprint::parse(text, ReadOptions{}));
    }

    Result<ReadResult<Footprint>> Footprint::read(const std::filesystem::path& path, const ReadOptions& options) {
        if (auto error = checkExtension(path, ".kicad_mod")) {
            return std::unexpected(*error);
        }
        auto text = readTextFile(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = Footprint::parse(*text, options);
        if (!result) {
            return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
        }
        result->value.markSaved();
        return result;
    }

    Result<Footprint> Footprint::read(const std::filesystem::path& path) {
        return stripDiagnostics(Footprint::read(path, ReadOptions{}));
    }

    namespace {

        /// Footprint files are always written in the current format.  One read from
        /// a newer format is refused unless the downgrade is explicit.
        Result<std::int64_t> footprintWriteVersion(const Footprint& file, bool allowDowngrade) {
            const std::int64_t declared = file.version().value_or(board::footprintVersions::current);
            if (declared > board::footprintVersions::current && !allowDowngrade) {
                return std::unexpected(Error{
                    ErrorCode::UnsupportedVersion, "footprint/version: format version " + std::to_string(declared) + " is newer than the written version " +
                                                       std::to_string(board::footprintVersions::current) + "; writing would be a downgrade"});
            }
            return board::footprintVersions::current;
        }

        std::vector<sexpr::Node> footprintDocument(const Footprint& file, sexpr::List root) {
            std::vector<sexpr::Node> nodes;
            for (const auto& c : file.leadingComments()) {
                nodes.push_back(detail::nodeOf(c));
            }
            nodes.emplace_back(std::move(root));
            for (const auto& c : file.trailingComments()) {
                nodes.push_back(detail::nodeOf(c));
            }
            return nodes;
        }

    }  // namespace

    Result<std::vector<sexpr::Node>> footprintToSexpr(const Footprint& file, const WriteOptions& options) {
        if (auto error = detail::checkWriteOptions(options)) {
            return std::unexpected(*error);
        }
        const auto version = footprintWriteVersion(file, options.allowVersionDowngrade || options.release);
        if (!version) {
            return std::unexpected(version.error());
        }
        auto root = detail::pcb::encodeFootprintFile(file.content(), *version, options.keepBoardInstanceData, options.maxError);
        if (!root) {
            return std::unexpected(root.error());
        }
        if (options.release) {
            // As for a board: what is kept unread from a newer file is left out.
            detail::leaveOutKeptForms(*root, file.content().version.value_or(0), formatVersions(*options.release).footprint);
        }
        if (options.validation == Validation::Strict) {
            detail::ParseContext pc(Validation::Strict);
            detail::pcb::Ctx ctx{pc};
            (void)detail::pcb::bindFootprintFile(ctx, *root);
            if (pc.failed()) {
                return std::unexpected(*pc.fatal());
            }
        }
        return footprintDocument(file, std::move(*root));
    }

    Result<std::string> Footprint::serialize(const WriteOptions& options) const {
        const auto& file = *this;
        auto nodes = footprintToSexpr(file, options);
        if (!nodes) {
            return std::unexpected(nodes.error());
        }
        return sexpr::write(*nodes, sexpr::WriteStyle{.indent = options.indent});
    }

    Result<void> Footprint::write(const std::filesystem::path& path, const WriteOptions& options) const {
        const auto& file = *this;
        if (auto error = checkExtension(path, ".kicad_mod")) {
            return std::unexpected(*error);
        }
        for (const std::string_view head : {"footprint", "kicad_footprint_lib"}) {
            if (auto error = detail::existingSexprVersionProblem(path, head, board::footprintVersions::current, "footprint",
                                                                 options.allowVersionDowngrade || options.release)) {
                return std::unexpected(*error);
            }
        }
        auto text = file.serialize(options);
        if (!text) {
            return std::unexpected(text.error());
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written =
            detail::layout::preservingText(path, std::move(*text), options, detail::layout::sexprSyntax(detail::pcb::parseOptions, true),
                                           detail::layout::lenientReader([](std::string_view t, const ReadOptions& o) { return Footprint::parse(t, o); }));
        auto saved = writeTextFileAtomically(path, written);
        if (saved) {
            markSaved();
        }
        return saved;
    }

    Compatibility Footprint::compatibility(KiCadRelease release) const {
        Compatibility out;
        auto root = detail::pcb::encodeFootprintFile(content(), board::footprintVersions::current, WriteOptions{}.keepBoardInstanceData, WriteOptions{}.maxError);
        if (!root) {
            out.refused.push_back(std::move(root.error()));
            return out;
        }
        detail::refuseKeptForms(*root, content().version.value_or(0), formatVersions(release).footprint, out);
        return out;
    }

    std::vector<Error> Footprint::validate(const WriteOptions& options) const {
        const auto& file = *this;
        std::vector<Error> problems;
        if (auto version = footprintWriteVersion(file, false); !version) {
            problems.push_back(version.error());
        }
        auto root = detail::pcb::encodeFootprintFile(file.content(), board::footprintVersions::current, options.keepBoardInstanceData, options.maxError);
        if (!root) {
            problems.push_back(root.error());
            return problems;
        }
        detail::ParseContext pc(Validation::Lenient);
        detail::pcb::Ctx ctx{pc};
        (void)detail::pcb::bindFootprintFile(ctx, *root);
        for (auto& d : pc.takeDiagnostics()) {
            problems.push_back(std::move(d));
        }
        if (auto text = sexpr::write(footprintDocument(file, std::move(*root))); !text) {
            problems.push_back(text.error());
        }
        return problems;
    }

    // --- .kicad_sch ------------------------------------------------------------------

    Schematic::Schematic() : Document(schematic::Content{.generator = Generator::currentLibQiCad, .rootSheetId = newUuid()}) {}

    Result<ReadResult<Schematic>> schematicFromSexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options) {
        const auto root = singleRoot(document, "kicad_sch");
        if (!root) {
            return std::unexpected(root.error());
        }
        detail::ParseContext pc(options.validation);
        detail::sch::Ctx ctx(pc, options.projectName);
        auto bound = detail::sch::bindSchematic(ctx, document[*root].list());
        if (pc.failed()) {
            return std::unexpected(*pc.fatal());
        }
        if (!bound) {
            auto diagnostics = pc.takeDiagnostics();
            return std::unexpected(diagnostics.empty() ? Error{ErrorCode::InvalidValue, "the document is not a schematic"} : diagnostics.front());
        }
        for (std::size_t i = 0; i < document.size(); ++i) {
            if (document[i].isComment()) {
                (i < *root ? bound->leadingComments : bound->trailingComments).push_back(Comment{document[i].comment().text});
            }
        }
        return ReadResult<Schematic>{Schematic(std::move(*bound)), pc.takeDiagnostics()};
    }

    Result<ReadResult<Schematic>> Schematic::parse(std::string_view text, const ReadOptions& options) {
        auto document = sexpr::parse(text);
        if (!document) {
            return std::unexpected(document.error());
        }
        return schematicFromSexpr(*document, options);
    }

    Result<Schematic> Schematic::parse(std::string_view text) {
        return stripDiagnostics(Schematic::parse(text, ReadOptions{}));
    }

    Result<ReadResult<Schematic>> Schematic::read(const std::filesystem::path& path, const ReadOptions& options) {
        if (auto error = checkExtension(path, ".kicad_sch")) {
            return std::unexpected(*error);
        }
        auto text = readTextFile(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = Schematic::parse(*text, options);
        if (!result) {
            return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
        }
        result->value.markSaved();
        return result;
    }

    Result<Schematic> Schematic::read(const std::filesystem::path& path) {
        return stripDiagnostics(Schematic::read(path, ReadOptions{}));
    }

    namespace {

        Result<std::int64_t> schematicWriteVersion(const Schematic& schematic, bool allowDowngrade) {
            if (schematic.version() > schematic::versions::current && !allowDowngrade) {
                return std::unexpected(Error{
                    ErrorCode::UnsupportedVersion, "kicad_sch/version: format version " + std::to_string(schematic.version()) +
                                                       " is newer than the newest supported version " + std::to_string(schematic::versions::current) +
                                                       "; writing would discard information"});
            }
            return schematic::versions::current;
        }

        std::vector<sexpr::Node> schematicDocument(const Schematic& schematic, sexpr::List root) {
            std::vector<sexpr::Node> nodes;
            for (const auto& c : schematic.leadingComments()) {
                nodes.push_back(detail::nodeOf(c));
            }
            nodes.emplace_back(std::move(root));
            for (const auto& c : schematic.trailingComments()) {
                nodes.push_back(detail::nodeOf(c));
            }
            return nodes;
        }

    }  // namespace

    Result<std::vector<sexpr::Node>> schematicToSexpr(const Schematic& schematic, const WriteOptions& options) {
        if (auto error = detail::checkWriteOptions(options)) {
            return std::unexpected(*error);
        }
        const auto version = schematicWriteVersion(schematic, options.allowVersionDowngrade || options.release);
        if (!version) {
            return std::unexpected(version.error());
        }
        if (auto error = detail::sch::unmovedInstances(schematic)) {
            return std::unexpected(std::move(*error));
        }
        std::vector<Error> violations;
        auto root = detail::sch::encodeSchematic(schematic, *version, violations);
        if (!root) {
            return std::unexpected(root.error());
        }
        if (options.release) {
            // The release's member conversions; the findings they report are the
            // caller's to enforce, through compatibility() and refusal(): the
            // serialization writes for the release whatever they are.
            Compatibility found;
            detail::sch::downgradeSchematic(*root, schematic.version(), *options.release, found);
        }
        if (options.validation == Validation::Strict) {
            if (!violations.empty()) {
                return std::unexpected(violations.front());
            }
            detail::ParseContext pc(Validation::Strict);
            detail::sch::Ctx ctx(pc);
            (void)detail::sch::bindSchematic(ctx, *root);
            if (pc.failed()) {
                return std::unexpected(*pc.fatal());
            }
        }
        return schematicDocument(schematic, std::move(*root));
    }

    Result<std::string> Schematic::serialize(const WriteOptions& options) const {
        const auto& schematic = *this;
        auto nodes = schematicToSexpr(schematic, options);
        if (!nodes) {
            return std::unexpected(nodes.error());
        }
        return sexpr::write(*nodes, sexpr::WriteStyle{.indent = options.indent});
    }

    Result<void> Schematic::write(const std::filesystem::path& path, const WriteOptions& options) const {
        const auto& schematic = *this;
        if (auto error = checkExtension(path, ".kicad_sch")) {
            return std::unexpected(*error);
        }
        if (auto error = detail::existingSexprVersionProblem(path, "kicad_sch", schematic::versions::current, "schematic",
                                                             options.allowVersionDowngrade || options.release)) {
            return std::unexpected(*error);
        }
        auto text = schematic.serialize(options);
        if (!text) {
            return std::unexpected(text.error());
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written =
            detail::layout::preservingText(path, std::move(*text), options, detail::layout::sexprSyntax(),
                                           detail::layout::lenientReader([](std::string_view t, const ReadOptions& o) { return Schematic::parse(t, o); }));
        auto saved = writeTextFileAtomically(path, written);
        if (saved) {
            markSaved();
        }
        return saved;
    }

    Compatibility Schematic::compatibility(KiCadRelease release) const {
        Compatibility out;
        if (auto error = detail::sch::unmovedInstances(*this)) {
            out.refused.push_back(std::move(*error));
        }
        std::vector<Error> violations;
        auto root = detail::sch::encodeSchematic(*this, schematic::versions::current, violations);
        if (!root) {
            out.refused.push_back(std::move(root.error()));
            return out;
        }
        detail::sch::downgradeSchematic(*root, version(), release, out);
        return out;
    }

    std::vector<Error> Schematic::validate() const {
        const auto& schematic = *this;
        std::vector<Error> problems;
        if (auto version = schematicWriteVersion(schematic, false); !version) {
            problems.push_back(version.error());
        }
        if (auto error = detail::sch::unmovedInstances(schematic)) {
            problems.push_back(std::move(*error));
        }
        std::vector<Error> violations;
        auto root = detail::sch::encodeSchematic(schematic, schematic::versions::current, violations);
        if (!root) {
            problems.push_back(root.error());
            return problems;
        }
        problems.insert(problems.end(), violations.begin(), violations.end());
        detail::ParseContext pc(Validation::Lenient);
        detail::sch::Ctx ctx(pc);
        (void)detail::sch::bindSchematic(ctx, *root);
        for (auto& d : pc.takeDiagnostics()) {
            problems.push_back(std::move(d));
        }
        if (auto text = sexpr::write(schematicDocument(schematic, std::move(*root))); !text) {
            problems.push_back(text.error());
        }
        return problems;
    }

    // --- .kicad_sym ------------------------------------------------------------------

    SymbolLibrary::SymbolLibrary() : Document(symbolLibrary::Content{.generator = Generator::currentLibQiCad}) {}

    const Symbol* SymbolLibrary::find(std::string_view name) const {
        for (const auto& entry : symbols()) {
            if (const auto* s = qicad::getIf<Symbol>(&entry); s && s->libraryId() == name) {
                return s;
            }
        }
        return nullptr;
    }

    namespace {

        /// The symbol-library entry points, for a standalone file or (`member`) a
        /// member of a symbol-library directory, whose parents may be in other members.
        Result<ReadResult<SymbolLibrary>> bindLibraryDocument(const std::vector<sexpr::Node>& document, const ReadOptions& options, bool member) {
            const auto root = singleRoot(document, "kicad_symbol_lib");
            if (!root) {
                return std::unexpected(root.error());
            }
            detail::ParseContext pc(options.validation);
            detail::sch::Ctx ctx(pc);
            ctx.library = true;
            ctx.directoryMember = member;
            auto bound = detail::sch::bindSymbolLibrary(ctx, document[*root].list());
            if (pc.failed()) {
                return std::unexpected(*pc.fatal());
            }
            if (!bound) {
                auto diagnostics = pc.takeDiagnostics();
                return std::unexpected(diagnostics.empty() ? Error{ErrorCode::InvalidValue, "the document is not a symbol library"} : diagnostics.front());
            }
            for (std::size_t i = 0; i < document.size(); ++i) {
                if (document[i].isComment()) {
                    (i < *root ? bound->leadingComments : bound->trailingComments).push_back(Comment{document[i].comment().text});
                }
            }
            return ReadResult<SymbolLibrary>{SymbolLibrary(std::move(*bound)), pc.takeDiagnostics()};
        }

        Result<ReadResult<SymbolLibrary>> parseLibraryText(std::string_view text, const ReadOptions& options, bool member) {
            auto document = sexpr::parse(text, detail::sch::libraryParseOptions);
            if (!document) {
                return std::unexpected(document.error());
            }
            return bindLibraryDocument(*document, options, member);
        }

        Result<ReadResult<SymbolLibrary>> readLibraryFile(const std::filesystem::path& path, const ReadOptions& options, bool member) {
            // A member is any file name ending in the extension, `.kicad_sym` itself included.
            if (auto error = checkExtension(path, ".kicad_sym"); error && !(member && path.filename() == ".kicad_sym")) {
                return std::unexpected(*error);
            }
            auto text = readTextFile(path);
            if (!text) {
                return std::unexpected(text.error());
            }
            auto result = parseLibraryText(*text, options, member);
            if (!result) {
                return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
            }
            return result;
        }

    }  // namespace

    Result<ReadResult<SymbolLibrary>> symbolLibraryFromSexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options) {
        return bindLibraryDocument(document, options, false);
    }

    Result<ReadResult<SymbolLibrary>> SymbolLibrary::parse(std::string_view text, const ReadOptions& options) {
        return parseLibraryText(text, options, false);
    }

    Result<SymbolLibrary> SymbolLibrary::parse(std::string_view text) {
        return stripDiagnostics(SymbolLibrary::parse(text, ReadOptions{}));
    }

    Result<ReadResult<SymbolLibrary>> SymbolLibrary::read(const std::filesystem::path& path, const ReadOptions& options) {
        auto read = readLibraryFile(path, options, false);
        if (read) {
            read->value.markSaved();
        }
        return read;
    }

    Result<SymbolLibrary> SymbolLibrary::read(const std::filesystem::path& path) {
        return stripDiagnostics(SymbolLibrary::read(path, ReadOptions{}));
    }

    namespace {

        /// Libraries are always written in the current format.  One read from a
        /// newer format is refused unless the downgrade is explicit.
        Result<std::int64_t> symbolLibraryWriteVersion(const SymbolLibrary& library, bool allowDowngrade) {
            if (library.version() > symbolLibrary::versions::current && !allowDowngrade) {
                return std::unexpected(Error{
                    ErrorCode::UnsupportedVersion, "kicad_symbol_lib/version: format version " + std::to_string(library.version()) +
                                                       " is newer than the newest supported version " + std::to_string(symbolLibrary::versions::current) +
                                                       "; writing would discard information"});
            }
            return symbolLibrary::versions::current;
        }

        std::vector<sexpr::Node> symbolLibraryDocument(const SymbolLibrary& library, sexpr::List root) {
            std::vector<sexpr::Node> nodes;
            for (const auto& c : library.leadingComments()) {
                nodes.push_back(detail::nodeOf(c));
            }
            nodes.emplace_back(std::move(root));
            for (const auto& c : library.trailingComments()) {
                nodes.push_back(detail::nodeOf(c));
            }
            return nodes;
        }

        /// Re-bind an encoded library with the reader's rules.
        void bindWrittenLibrary(detail::ParseContext& pc, const sexpr::List& root, bool member) {
            detail::sch::Ctx ctx(pc);
            ctx.library = true;
            ctx.directoryMember = member;
            (void)detail::sch::bindSymbolLibrary(ctx, root);
        }

        Result<std::vector<sexpr::Node>> libraryToSexpr(const SymbolLibrary& library, const WriteOptions& options, bool member) {
            if (auto error = detail::checkWriteOptions(options)) {
                return std::unexpected(*error);
            }
            const auto version = symbolLibraryWriteVersion(library, options.allowVersionDowngrade || options.release);
            if (!version) {
                return std::unexpected(version.error());
            }
            std::vector<Error> violations;
            auto root = detail::sch::encodeSymbolLibrary(library, *version, violations);
            if (!root) {
                return std::unexpected(root.error());
            }
            if (options.release) {
                // The release's member conversions; the findings they report are
                // the caller's to enforce, through compatibility() and refusal().
                Compatibility found;
                detail::sch::downgradeSymbolLibrary(*root, library.version(), *options.release, found);
            }
            if (options.validation == Validation::Strict) {
                if (!violations.empty()) {
                    return std::unexpected(violations.front());
                }
                detail::ParseContext pc(Validation::Strict);
                bindWrittenLibrary(pc, *root, member);
                if (pc.failed()) {
                    return std::unexpected(*pc.fatal());
                }
            }
            return symbolLibraryDocument(library, std::move(*root));
        }

        Result<std::string> serializeLibrary(const SymbolLibrary& library, const WriteOptions& options, bool member) {
            auto nodes = libraryToSexpr(library, options, member);
            if (!nodes) {
                return std::unexpected(nodes.error());
            }
            return sexpr::write(*nodes, sexpr::WriteStyle{.indent = options.indent});
        }

        std::vector<Error> validateLibrary(const SymbolLibrary& library, bool member) {
            std::vector<Error> problems;
            if (auto version = symbolLibraryWriteVersion(library, false); !version) {
                problems.push_back(version.error());
            }
            std::vector<Error> violations;
            auto root = detail::sch::encodeSymbolLibrary(library, symbolLibrary::versions::current, violations);
            if (!root) {
                problems.push_back(root.error());
                return problems;
            }
            problems.insert(problems.end(), violations.begin(), violations.end());
            detail::ParseContext pc(Validation::Lenient);
            bindWrittenLibrary(pc, *root, member);
            for (auto& d : pc.takeDiagnostics()) {
                problems.push_back(std::move(d));
            }
            if (auto text = sexpr::write(symbolLibraryDocument(library, std::move(*root))); !text) {
                problems.push_back(text.error());
            }
            return problems;
        }

    }  // namespace

    Result<std::vector<sexpr::Node>> symbolLibraryToSexpr(const SymbolLibrary& library, const WriteOptions& options) {
        return libraryToSexpr(library, options, false);
    }

    Result<std::string> SymbolLibrary::serialize(const WriteOptions& options) const {
        const auto& library = *this;
        return serializeLibrary(library, options, false);
    }

    Result<void> SymbolLibrary::write(const std::filesystem::path& path, const WriteOptions& options) const {
        const auto& library = *this;
        if (auto error = checkExtension(path, ".kicad_sym")) {
            return std::unexpected(*error);
        }
        if (auto error = detail::existingSexprVersionProblem(path, "kicad_symbol_lib", symbolLibrary::versions::current, "symbol library",
                                                             options.allowVersionDowngrade || options.release)) {
            return std::unexpected(*error);
        }
        auto text = serializeLibrary(library, options, false);
        if (!text) {
            return std::unexpected(text.error());
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written =
            detail::layout::preservingText(path, std::move(*text), options, detail::layout::sexprSyntax(detail::sch::libraryParseOptions),
                                           detail::layout::lenientReader([](std::string_view t, const ReadOptions& o) { return SymbolLibrary::parse(t, o); }));
        auto saved = writeTextFileAtomically(path, written);
        if (saved) {
            markSaved();
        }
        return saved;
    }

    Compatibility SymbolLibrary::compatibility(KiCadRelease release) const {
        Compatibility out;
        std::vector<Error> violations;
        auto root = detail::sch::encodeSymbolLibrary(*this, symbolLibrary::versions::current, violations);
        if (!root) {
            out.refused.push_back(std::move(root.error()));
            return out;
        }
        detail::sch::downgradeSymbolLibrary(*root, version(), release, out);
        return out;
    }

    std::vector<Error> SymbolLibrary::validate() const {
        const auto& library = *this;
        return validateLibrary(library, false);
    }

    Result<std::string> SymbolLibrary::serializeAsMember(const WriteOptions& options) const {
        const auto& member = *this;
        return serializeLibrary(member, options, true);
    }

    namespace detail {

        Result<ReadResult<SymbolLibrary>> readSymbolLibraryMember(const std::filesystem::path& path, const ReadOptions& options) {
            return readLibraryFile(path, options, true);
        }

        std::string symbolLibraryMemberText(const std::filesystem::path& path, std::string canonical, const WriteOptions& options) {
            return layout::preservingText(path, std::move(canonical), options, layout::sexprSyntax(sch::libraryParseOptions),
                                          layout::lenientReader([](std::string_view t, const ReadOptions& o) { return parseLibraryText(t, o, true); }));
        }

        std::optional<Error> checkSymbolLibraryOverwrite(const std::filesystem::path& path, bool allowDowngrade) {
            return detail::existingSexprVersionProblem(path, "kicad_symbol_lib", symbolLibrary::versions::current, "symbol library", allowDowngrade);
        }

        Result<std::string> readFile(const std::filesystem::path& path) {
            return readTextFile(path);
        }

        Result<void> writeFileAtomically(const std::filesystem::path& path, const std::string& text) {
            return writeTextFileAtomically(path, text);
        }

        std::vector<Error> validateSymbolLibraryMember(const SymbolLibrary& library) {
            return validateLibrary(library, true);
        }

    }  // namespace detail

    // --- .kicad_dru ------------------------------------------------------------------

    namespace {

        Result<ReadResult<CustomRules>> bindCustomRulesDocument(const std::vector<sexpr::Node>& document, std::string_view source, detail::ParseContext& pc) {
            auto bound = detail::dru::bindCustomRules(pc, document, source);
            if (pc.failed()) {
                return std::unexpected(*pc.fatal());
            }
            if (!bound) {
                return std::unexpected(Error{ErrorCode::InvalidValue, "the document is not a design-rules file"});
            }
            return ReadResult<CustomRules>{std::move(*bound), pc.takeDiagnostics()};
        }

    }  // namespace

    Result<ReadResult<CustomRules>> customRulesFromSexpr(const std::vector<sexpr::Node>& document, const ReadOptions& options) {
        detail::ParseContext pc(options.validation);
        return bindCustomRulesDocument(document, {}, pc);
    }

    Result<ReadResult<CustomRules>> CustomRules::parse(std::string_view text, const ReadOptions& options) {
        if (text.starts_with("\xEF\xBB\xBF")) {
            text.remove_prefix(3);  // UTF-8 byte-order mark
        }
        detail::ParseContext pc(options.validation);
        std::string expanded;
        if (options.textVariables) {
            expanded = detail::dru::expandTextVariables(pc, text, *options.textVariables);
            if (pc.failed()) {
                return std::unexpected(*pc.fatal());
            }
            text = expanded;
        }
        auto document = sexpr::parse(text, detail::dru::parseOptions);
        if (!document) {
            return std::unexpected(document.error());
        }
        return bindCustomRulesDocument(*document, text, pc);
    }

    Result<CustomRules> CustomRules::parse(std::string_view text) {
        return stripDiagnostics(CustomRules::parse(text, ReadOptions{}));
    }

    Result<ReadResult<CustomRules>> CustomRules::read(const std::filesystem::path& path, const ReadOptions& options) {
        if (auto error = checkExtension(path, ".kicad_dru")) {
            return std::unexpected(*error);
        }
        auto text = readTextFile(path);
        if (!text) {
            return std::unexpected(text.error());
        }
        auto result = CustomRules::parse(*text, options);
        if (!result) {
            return std::unexpected(Error{result.error().code, quoted(path) + ": " + result.error().message});
        }
        result->value.markSaved();
        return result;
    }

    Result<CustomRules> CustomRules::read(const std::filesystem::path& path) {
        return stripDiagnostics(CustomRules::read(path, ReadOptions{}));
    }

    namespace {

        std::optional<Error> customRulesVersionProblem(std::int64_t version, bool allowDowngrade) {
            if (version > customRules::versions::current && !allowDowngrade) {
                return Error{
                    ErrorCode::UnsupportedVersion, "version: format version " + std::to_string(version) + " is newer than the newest supported version " +
                                                       std::to_string(customRules::versions::current) + "; writing would discard information"};
            }
            return std::nullopt;
        }

        /// The declared version of an existing design-rules file, if it has one.
        std::optional<std::int64_t> existingCustomRulesVersion(const std::filesystem::path& path) {
            auto text = readTextFile(path);
            if (!text) {
                return std::nullopt;
            }
            auto existing = sexpr::parse(*text, detail::dru::parseOptions);
            if (!existing) {
                return std::nullopt;
            }
            for (const auto& node : *existing) {
                if (node.isList() && node.list().head == "version" && node.list().args.size() == 1 && node.list().args[0].isAtom()) {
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

    Result<std::vector<sexpr::Node>> customRulesToSexpr(const CustomRules& rules, const WriteOptions& options) {
        if (auto error = detail::checkWriteOptions(options)) {
            return std::unexpected(*error);
        }
        if (auto error = customRulesVersionProblem(rules.version(), options.allowVersionDowngrade || options.release)) {
            return std::unexpected(*error);
        }
        std::vector<Error> violations;
        // For a release, the rules it cannot load are left out, as
        // CustomRules::compatibility() says: one it cannot compile could leave
        // the board without any of them.
        const std::optional<CustomRules> loadable =
            options.release ? std::optional<CustomRules>(detail::loadableRules(rules, *options.release)) : std::nullopt;
        auto nodes = detail::dru::encodeCustomRules(loadable ? *loadable : rules,
                                                    options.release ? formatVersions(*options.release).customRules : customRules::versions::current, violations);
        if (!nodes) {
            return std::unexpected(nodes.error());
        }
        if (options.validation == Validation::Strict) {
            if (!violations.empty()) {
                return std::unexpected(violations.front());
            }
            detail::ParseContext pc(Validation::Strict);
            (void)detail::dru::bindCustomRules(pc, *nodes);
            if (pc.failed()) {
                return std::unexpected(*pc.fatal());
            }
        }
        return nodes;
    }

    Result<std::string> CustomRules::serialize(const WriteOptions& options) const {
        const auto& rules = *this;
        auto nodes = customRulesToSexpr(rules, options);
        if (!nodes) {
            return std::unexpected(nodes.error());
        }
        return sexpr::write(*nodes, sexpr::WriteStyle{.indent = options.indent});
    }

    Result<void> CustomRules::write(const std::filesystem::path& path, const WriteOptions& options) const {
        const auto& rules = *this;
        if (auto error = checkExtension(path, ".kicad_dru")) {
            return std::unexpected(*error);
        }
        if (auto error = detail::existingVersionProblem(path, "design-rules file", "format", customRules::versions::current,
                                                        options.allowVersionDowngrade || options.release,
                                                        existingCustomRulesVersion)) {
            return std::unexpected(*error);
        }
        auto text = rules.serialize(options);
        if (!text) {
            return std::unexpected(text.error());
        }
        // An ordinary save keeps the existing file's layout.
        const std::string written =
            detail::layout::preservingText(path, std::move(*text), options, detail::layout::sexprSyntax(detail::dru::parseOptions),
                                           detail::layout::lenientReader([](std::string_view t, const ReadOptions& o) { return CustomRules::parse(t, o); }));
        auto saved = writeTextFileAtomically(path, written);
        if (saved) {
            markSaved();
        }
        return saved;
    }

    std::vector<Error> CustomRules::validate() const {
        const auto& rules = *this;
        std::vector<Error> problems;
        if (auto error = customRulesVersionProblem(rules.version(), false)) {
            problems.push_back(*error);
        }
        std::vector<Error> violations;
        auto nodes = detail::dru::encodeCustomRules(rules, customRules::versions::current, violations);
        if (!nodes) {
            problems.push_back(nodes.error());
            return problems;
        }
        problems.insert(problems.end(), violations.begin(), violations.end());
        detail::ParseContext pc(Validation::Lenient);
        (void)detail::dru::bindCustomRules(pc, *nodes);
        for (auto& d : pc.takeDiagnostics()) {
            problems.push_back(std::move(d));
        }
        if (auto text = sexpr::write(*nodes); !text) {
            problems.push_back(text.error());
        }
        return problems;
    }

}  // namespace qicad
