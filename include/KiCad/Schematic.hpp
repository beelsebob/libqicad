// Data model of the KiCad schematic file (`*.kicad_sch`).
//
// The conventions of Board.hpp apply: forms with a specified layout are
// typed, and everything else is kept in place as Unrecognized forms and
// Comments, so a read/write cycle loses nothing.  `Schematic::items`, `Symbol::items` and
// `SymbolBody::items` keep their children in document order; other typed
// objects keep unrecognised members in `extra`.
//
// Schematics are always written in the current format (schematic::versions::current)
// and older files are converted while they are read.
#pragma once

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Document.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/ElectricalRules.hpp"
#include "KiCad/EmbeddedFiles.hpp"
#include "KiCad/ItemIterator.hpp"
#include "KiCad/Nets.hpp"
#include "KiCad/Schematic/Connectivity.hpp"
#include "KiCad/Schematic/FootprintAssociation.hpp"
#include "KiCad/Schematic/Instances.hpp"
#include "KiCad/Schematic/Item.hpp"
#include "KiCad/Schematic/Legacy.hpp"
#include "KiCad/Schematic/LibraryPin.hpp"
#include "KiCad/Schematic/Netlist.hpp"
#include "KiCad/Schematic/Property.hpp"
#include "KiCad/Schematic/Versions.hpp"
#include "KiCad/Symbol.hpp"
#include "KiCad/Unrecognized.hpp"

namespace kicad {

    namespace schematic {

        /// The content of a Schematic: a plain value, which readers fill and other
        /// documents embed.
        struct Content {
            /// The format version the schematic was read from (informational:
            /// writing always declares schematic::versions::current).
            std::int64_t version = schematic::versions::current;
            /// The program that wrote the document, as read; a new document names
            /// this library (Generator::currentLibKiCadRw).
            std::optional<Generator> generator;
            /// The root sheet's UUID, the root `(uuid U)`; required in current files.
            std::optional<Uuid> rootSheetId;
            std::optional<PageSetup> pageSetup;
            std::optional<TitleBlock> titleBlock;
            /// Ids must be unique.
            std::vector<schematic::LibraryEntry> librarySymbols;
            std::vector<schematic::Item> items;
            /// Root sheet instances.  In files before 20221110 these held the whole
            /// hierarchy: entries naming a sheet in this file are moved to that
            /// sheet's `instances` on read (paths before 20221002 are first prefixed
            /// with the root UUID).
            std::vector<schematic::SheetInstance> sheetInstances;
            std::optional<bool> embeddedFonts;
            std::vector<EmbeddedFileEntry> embeddedFiles;
            /// Members kept only for older files: read and written back as the
            /// format requires, but not to be created by new code.  The leading
            /// underscore marks them as legacy.
            schematic::Legacy _legacy;
            /// Comments before the content.
            std::vector<Comment> leadingComments;
            /// Comments after the content.
            std::vector<Comment> trailingComments;

            friend bool operator==(const Content&, const Content&) = default;
        };

    }  // namespace schematic

    struct Environment;

    class Schematic;

    namespace detail {
        class SchematicJobs;

        /// A Schematic's jobs and their results, made when first needed.  A
        /// copy takes the results, but no running job; holders always compare
        /// equal, as results derive from the content.
        class SchematicJobsHolder {
        public:
            SchematicJobsHolder() noexcept;
            SchematicJobsHolder(const SchematicJobsHolder& other);
            SchematicJobsHolder(SchematicJobsHolder&& other) noexcept;
            SchematicJobsHolder& operator=(const SchematicJobsHolder& other) = delete;
            SchematicJobsHolder& operator=(SchematicJobsHolder&& other) noexcept;
            ~SchematicJobsHolder();

            [[nodiscard]] SchematicJobs* get() const noexcept { return _jobs.get(); }

            /// The jobs, made if there are none yet.
            [[nodiscard]] SchematicJobs& ensure();

            friend bool operator==(const SchematicJobsHolder& /*a*/, const SchematicJobsHolder& /*b*/) noexcept { return true; }

        private:
            std::unique_ptr<SchematicJobs> _jobs;
        };
    }  // namespace detail

    /// A sheet of the hierarchy of a schematic, as Schematic::forEachSheet
    /// visits it.
    struct SchematicSheet {
        /// The instance path of the sheet placing this one; absent for the root.
        std::optional<std::string> parentPath;
        /// The sheet's instance path: `/` followed by the slash-separated sheet
        /// UUIDs from the root, including this sheet's own (just `/` for a root
        /// without a UUID).
        std::string path;
        /// The final UUID of `path`; absent only for a root without a UUID.
        std::optional<Uuid> sheetId;
        /// The page recorded for this use of the sheet, if any.
        std::optional<std::string> page;
        /// The `Sheetname` and `Sheetfile` of the sheet symbol; absent for the root.
        std::optional<std::string> name;
        std::optional<std::string> file;
        /// The file read for this sheet; absent for the root.
        std::optional<std::filesystem::path> filePath;
        /// The document read for this sheet; null for the root, which is the
        /// schematic the walk started from.
        std::shared_ptr<const Schematic> schematic;

        friend bool operator==(const SchematicSheet&, const SchematicSheet&) = default;
    };

    /// A sheet in the hierarchy of a schematic (Schematic::hierarchy), with the
    /// sheets placed in it.
    struct SchematicTree {
        /// The sheet's instance path: `/` followed by the slash-separated sheet
        /// UUIDs from the root, including this sheet's own (just `/` for a root
        /// without a UUID).
        std::string path;
        /// The final UUID of `path`; absent only for a root without a UUID.
        std::optional<Uuid> sheetId;
        /// The page recorded for this use of the sheet, if any.
        std::optional<std::string> page;
        /// The `Sheetname` and `Sheetfile` of the sheet symbol; absent for the root.
        std::optional<std::string> name;
        std::optional<std::string> file;
        /// The file read for this sheet; absent for the root.
        std::optional<std::filesystem::path> filePath;
        /// The document read for this sheet; null for the root, which is the
        /// schematic hierarchy() was called on.
        std::shared_ptr<const Schematic> schematic;
        /// The sheets placed in this one, in document order, each an error when
        /// its file cannot be found or read, or would include itself.
        std::vector<Result<SchematicTree>> children;

        friend bool operator==(const SchematicTree&, const SchematicTree&) = default;
    };

    /// The order in which Schematic::forEachSheet visits sheets.
    enum class SheetOrder {
        /// Each sheet before the sheets placed in it, which are visited, with
        /// theirs, in document order before the sheet's next sibling.
        DepthFirst,
        /// Level by level from the root, each level in document order.
        BreadthFirst,
    };

    /// A `.kicad_sch` document.
    class Schematic : public Document<Schematic, schematic::Content> {
    public:
        /// A document holding `content`, with no undo history and no file.
        explicit Schematic(schematic::Content content) : Document(std::move(content)) { numberItems(&schematic::Content::items); }

        /// A new, empty schematic at the current format version, with a fresh
        /// root UUID.
        Schematic();

        /// Copying is explicit (`Schematic copy{other};`), so a copy is never made by
        /// accident; copy assignment is deleted.  Moves leave the source valid but
        /// unspecified.
        explicit Schematic(const Schematic&) = default;
        Schematic(Schematic&&) noexcept = default;
        Schematic& operator=(const Schematic&) = delete;
        Schematic& operator=(Schematic&&) noexcept = default;
        ~Schematic() = default;

        /// The format version the schematic was read from (informational:
        /// writing always declares schematic::versions::current).
        [[nodiscard]] std::int64_t version() const noexcept { return content().version; }

        /// The program that wrote the document, as read; a new document names
        /// this library (Generator::currentLibKiCadRw).
        [[nodiscard]] const std::optional<Generator>& generator() const noexcept { return content().generator; }

        /// The root sheet's UUID, the root `(uuid U)`; required in current files.
        [[nodiscard]] const std::optional<Uuid>& rootSheetId() const noexcept { return content().rootSheetId; }

        [[nodiscard]] const std::optional<PageSetup>& pageSetup() const noexcept { return content().pageSetup; }

        [[nodiscard]] const std::optional<TitleBlock>& titleBlock() const noexcept { return content().titleBlock; }

        /// `text` with its text variables (`${NAME}`) expanded, and then, when
        /// `environment.expandEnvironmentVariables` is set, its environment
        /// variables (`${NAME}`, `$(NAME)`, `$NAME`, and `%NAME%` on Windows).
        /// Text variables are looked up in `environment.textVariables` (the
        /// symbol and sheet scopes text is drawn in, innermost first), the
        /// title block, cross-references, the built-in names, then the
        /// `text_variables` of `environment.project`.
        ///
        /// A cross-reference `${TARGET:MEMBER}` is MEMBER of the symbol in the
        /// hierarchy of `environment.schematic` (else of this one) whose
        /// instance path, else displayed reference, is TARGET, shown in its
        /// own place (see detail::schematicCrossReference for the fallback and
        /// the unresolved markers).  The built-in names are `FILENAME` (of
        /// `environment.schematicPath`), `VARIANT`, `PROJECTNAME`,
        /// `CURRENT_DATE`, `CURRENT_TIME_HH_MM_SS`, `CURRENT_TIME_LOCALE`,
        /// `VCSHASH` and `VCSSHORTHASH`, as for a board; a page's own values
        /// (`#`, `##`, `SHEETNAME`, `SHEETPATH`, `FILENAME`) come from its
        /// sheet scope.
        ///
        /// `@{...}` is calculated after the references in it are expanded,
        /// as on a board; one that fails is kept.  Unresolved references are
        /// kept verbatim; `\${` and `\@{` give a literal `${` and `@{`.
        [[nodiscard]] std::string expandTextVariables(std::string_view text, const Environment& environment) const;

        /// The sheet hierarchy with this schematic as its root, reading each
        /// sheet's file through `environment.schematicCache`.  A `Sheetfile` has
        /// its text and environment variables expanded (with `KIPRJMOD` the
        /// directory of `environment.projectPath`) and, when relative, is
        /// found from the directory of the file placing it; the root's
        /// directory is that of `environment.projectPath`.  Pages come from the
        /// instance entries for the parent's path, preferring the project named
        /// by the stem of `environment.projectPath`.
        [[nodiscard]] SchematicTree hierarchy(const Environment& environment) const;

        /// Calls `visit` with each sheet of the hierarchy with this schematic as
        /// its root, in `order`, starting with this one: with the sheet's
        /// document (this schematic for the root) and where it is placed.
        /// Sheet files are found and read as for hierarchy().  Sheets that
        /// cannot be read are skipped, with the sheets they would place.
        void forEachSheet(const Environment& environment, const std::function<void(const Schematic& document, const SchematicSheet& sheet)>& visit,
                          SheetOrder order = SheetOrder::DepthFirst) const;

        /// As forEachSheet above, calling `onError` in place of `visit` for
        /// each sheet that cannot be read (in its place in `order`), with the
        /// path of the sheet placing it.
        void forEachSheet(const Environment& environment, const std::function<void(const Schematic& document, const SchematicSheet& sheet)>& visit,
                          const std::function<void(const std::string& parentPath, const Error& error)>& onError,
                          SheetOrder order = SheetOrder::DepthFirst) const;

        /// Ids must be unique.
        [[nodiscard]] const std::vector<schematic::LibraryEntry>& librarySymbols() const noexcept { return content().librarySymbols; }

        /// The definition in librarySymbols() whose id is `id`, or null.
        [[nodiscard]] const Symbol* librarySymbol(std::string_view id) const;

        /// The definition `symbol` uses: the one librarySymbols() holds under its
        /// `lib_name`, else under its `lib_id`; null when there is none.
        [[nodiscard]] const Symbol* librarySymbol(const schematic::SymbolInstanceItem& symbol) const;

        [[nodiscard]] const std::vector<schematic::Item>& items() const noexcept { return content().items; }

        /// The nets the labels of this file name (local, global and hierarchical
        /// labels; directive labels name none), in order of first use.  Found by
        /// searching the items, and cached until the content next changes.
        [[nodiscard]] const std::vector<NetName>& nets() const;

        /// The nets of the whole hierarchy with this schematic as its root (see
        /// hierarchy()), sheet by sheet in depth-first document order, each net
        /// once, in order of first use.  Global labels and global power symbols
        /// name a net as written.  Local and hierarchical labels and local power
        /// symbols name one only within their sheet, so their names are
        /// qualified by the sheet's path of sheet names: "/SDA" on the root,
        /// "/A/SDA" in sheet A placed on it, a `/` within a sheet name
        /// spelled `{slash}`.  A power
        /// symbol is one whose cached definition (by `lib_name`, else `lib_id`)
        /// has `power`; its net is its `Value` property.  Sheets that cannot be
        /// read are skipped.  Each sheet's own nets are cached on its schematic
        /// (sheets are shared through `environment.schematicCache`) until its
        /// content next changes; the hierarchy is walked afresh on every call.
        [[nodiscard]] std::vector<NetName> nets(const Environment& environment) const;

        /// The items whose type is one of `types`, in document order.
        [[nodiscard]] ItemIterator<schematic::Item, schematic::Item, itemFilter::OfTypes<schematic::Item>> items(
            const std::vector<schematic::ItemType>& types) const {
            return itemsOfTypes(content().items, types);
        }

        /// The items for which `predicate` returns true, in document order.
        template <typename UnaryPredicate>
        [[nodiscard]] ItemIterator<schematic::Item, schematic::Item, itemFilter::If<schematic::Item, UnaryPredicate>> itemsIf(UnaryPredicate predicate) const {
            return {content().items, {std::move(predicate)}};
        }

        /// The items of type `type`, in document order.
        template <schematic::ItemType type>
        [[nodiscard]] ItemIterator<schematic::Item, schematic::ItemOfType<type>, itemFilter::OfType<schematic::Item, static_cast<std::size_t>(type)>> items()
            const {
            return {content().items, {}};
        }

        /// Root sheet instances.  In files before 20221110 these held the whole
        /// hierarchy: entries naming a sheet in this file are moved to that
        /// sheet's `instances` on read (paths before 20221002 are first prefixed
        /// with the root UUID).
        [[nodiscard]] const std::vector<schematic::SheetInstance>& sheetInstances() const noexcept { return content().sheetInstances; }

        [[nodiscard]] const std::optional<bool>& embeddedFonts() const noexcept { return content().embeddedFonts; }

        [[nodiscard]] const std::vector<EmbeddedFileEntry>& embeddedFiles() const noexcept { return content().embeddedFiles; }

        /// Members kept only for older files: read and written back as the
        /// format requires, but not to be created by new code.  The leading
        /// underscore marks them as legacy.
        [[nodiscard]] const schematic::Legacy& _legacy() const noexcept { return content()._legacy; }

        /// Comments before the content.
        [[nodiscard]] const std::vector<Comment>& leadingComments() const noexcept { return content().leadingComments; }

        /// Comments after the content.
        [[nodiscard]] const std::vector<Comment>& trailingComments() const noexcept { return content().trailingComments; }

        /// The identifier of each element of `librarySymbols`, by index.
        [[nodiscard]] const std::vector<ItemId>& librarySymbolIds() const { return idsOf(&schematic::Content::librarySymbols); }

        [[nodiscard]] std::optional<std::size_t> indexOfLibrarySymbol(ItemId id) const { return indexIn(&schematic::Content::librarySymbols, id); }

        [[nodiscard]] const schematic::LibraryEntry* findLibrarySymbol(ItemId id) const { return findIn(&schematic::Content::librarySymbols, id); }

        /// The identifier of each element of `items`, by index.
        [[nodiscard]] const std::vector<ItemId>& itemIds() const { return idsOf(&schematic::Content::items); }

        [[nodiscard]] std::optional<std::size_t> indexOf(ItemId id) const { return indexIn(&schematic::Content::items, id); }

        [[nodiscard]] const schematic::Item* find(ItemId id) const { return findIn(&schematic::Content::items, id); }

        /// The item whose own `uuid` is this one (see Document::findByUuidIn).
        [[nodiscard]] Result<ItemId> findByUuid(const Uuid& uuid) const { return findByUuidIn(&schematic::Content::items, uuid); }

        /// The identifier of each element of `sheetInstances`, by index.
        [[nodiscard]] const std::vector<ItemId>& sheetInstanceIds() const { return idsOf(&schematic::Content::sheetInstances); }

        [[nodiscard]] std::optional<std::size_t> indexOfSheetInstance(ItemId id) const { return indexIn(&schematic::Content::sheetInstances, id); }

        [[nodiscard]] const schematic::SheetInstance* findSheetInstance(ItemId id) const { return findIn(&schematic::Content::sheetInstances, id); }

        /// The identifier of each element of `embeddedFiles`, by index.
        [[nodiscard]] const std::vector<ItemId>& embeddedFileIds() const { return idsOf(&schematic::Content::embeddedFiles); }

        [[nodiscard]] std::optional<std::size_t> indexOfEmbeddedFile(ItemId id) const { return indexIn(&schematic::Content::embeddedFiles, id); }

        [[nodiscard]] const EmbeddedFileEntry* findEmbeddedFile(ItemId id) const { return findIn(&schematic::Content::embeddedFiles, id); }

        /// The identifier of each element of `leadingComments`, by index.
        [[nodiscard]] const std::vector<ItemId>& leadingCommentIds() const { return idsOf(&schematic::Content::leadingComments); }

        [[nodiscard]] std::optional<std::size_t> indexOfLeadingComment(ItemId id) const { return indexIn(&schematic::Content::leadingComments, id); }

        [[nodiscard]] const Comment* findLeadingComment(ItemId id) const { return findIn(&schematic::Content::leadingComments, id); }

        /// The identifier of each element of `trailingComments`, by index.
        [[nodiscard]] const std::vector<ItemId>& trailingCommentIds() const { return idsOf(&schematic::Content::trailingComments); }

        [[nodiscard]] std::optional<std::size_t> indexOfTrailingComment(ItemId id) const { return indexIn(&schematic::Content::trailingComments, id); }

        [[nodiscard]] const Comment* findTrailingComment(ItemId id) const { return findIn(&schematic::Content::trailingComments, id); }

        // --- reading and writing --------------------------------------------------
        //
        // As for boards: versions up to schematic::versions::current are read (older ones
        // converted where the specification defines a conversion), a newer version
        // fails strictly and is read with a diagnostic in lenient mode, and writing
        // always declares schematic::versions::current.

        [[nodiscard]] static Result<Schematic> parse(std::string_view text);
        [[nodiscard]] static Result<ReadResult<Schematic>> parse(std::string_view text, const ReadOptions& options);

        /// Read a file whose name ends in ".kicad_sch".
        [[nodiscard]] static Result<Schematic> read(const std::filesystem::path& path);
        [[nodiscard]] static Result<ReadResult<Schematic>> read(const std::filesystem::path& path, const ReadOptions& options);
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;

        /// Write atomically to a file whose name ends in ".kicad_sch".
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        /// Every problem strict writing would report for this Schematic.
        [[nodiscard]] std::vector<Error> validate() const;

        // --- drawing ----------------------------------------------------------------

        // The hierarchy with this schematic as its root drawn as a PDF: a page
        // for each use of a sheet (a sheet used twice gives two), the root
        // first, then sibling subtrees by KiCad's page-number order (integer
        // pages before natural-sorted strings), ties retaining document-order
        // depth-first traversal. Sheets are found and read as for hierarchy().
        // Each page is its document's paper (its
        // `paper`, A4 landscape without one; see detail::paperSize for the
        // named sizes) at full size, schematic millimetres the paper's from
        // its top-left corner, filled with the stylesheet's schematic
        // background.  Each page is a named destination, its sheet's instance
        // path, and titled by its human-readable sheet path (`/`, `/A/`, ...).
        //
        // On each page, in the styles of `environment.stylesheet.schematic`
        // and mapped by its drawing transform, the items are drawn in the
        // order and with the geometry the format documents give: images, a
        // background pass, then sheets, symbols (each its selected units and
        // body styles with its pins and fields), labels, rule areas, tables,
        // wires and graphics, bus entries and no-connect flags, and junctions
        // last.  DNP symbols and sheets are dimmed and crossed.  An item's own
        // stroke and fill win over its kind's style.  Text is drawn as filled
        // glyphs with searchable text over it, expanded with its page's,
        // sheet's and symbol's values (references, units and values as this
        // use of the sheet records them).  See detail::drawSchematicItems for
        // the conventions where the format leaves the drawing to its program.
        // `environment` gives the fonts, text variables, project and the
        // cache sheets are read through; its schematic is replaced by this
        // one (its `schematicPath` kept, as the root's file).
        //
        // Each page shows the worksheet first (the project's schematic
        // drawing sheet, none for `empty.kicad_wks`, else the stylesheet's,
        // when the stylesheet's `drawing.worksheet` is on), its variables the
        // page's.  Global labels' intersheet references are calculated.
        //
        // Wires, buses, bus entries, junctions and label text take their net
        // class's colour, width and style where they have none of their own
        // (see connectivity()); the Connectivity job's result is used when it
        // is current and was made under `environment`, else it is derived
        // afresh.  Not drawn yet: net highlighting, ERC markers and the grid.
        //
        // Fails with the error of reading a sheet (rather than leaving its
        // pages out), of an unknown paper size, and of a placed symbol whose
        // definition cannot be resolved (ErrorCode::InvalidValue), an image
        // that cannot be decoded or text that cannot be laid out; and,
        // writing, ErrorCode::IoError.
        [[nodiscard]] Result<std::vector<std::uint8_t>> pdfData(const Environment& environment) const;
        /// Write pdfData() atomically to `outPath`.
        [[nodiscard]] Result<void> exportPdf(const std::filesystem::path& outPath, const Environment& environment) const;

        // --- jobs ------------------------------------------------------------------
        //
        // Jobs derive results from the hierarchy with this schematic as its root
        // in the background, as a Board's do (see Board's `jobs` section).  Each
        // runs on a snapshot: a copy of this schematic, the other sheets'
        // documents as the cache holds them, and the standard inputs.
        //
        //     schematic.setStandardInputs(environment);
        //     schematic.ensureJob(schematic::JobKind::Connectivity);
        //     schematic.waitForJobs();  // or commitJobs() from a ready handler
        //     std::shared_ptr<const schematic::Connectivity> nets = schematic.connectivity();
        //
        // A result is current for this schematic's content, the standard inputs,
        // and the documents of the hierarchy as it was last walked: each commit
        // while a job is asked for walks it again through the inputs' cache, and
        // a sheet read afresh (or a sheet added or removed) makes results stale.

        /// What jobs make their results under: a copy of `environment` (its
        /// schematic replaced by this one) and its project.  Until set, a
        /// default environment with no project.  Setting what is already set
        /// changes nothing, unless the environment has `textResolvers`, which
        /// cannot be compared.
        void setStandardInputs(const Environment& environment);

        /// Asks for job `kind`'s result, and through it its dependencies',
        /// starting what can start (see commitJobs()).
        void ensureJob(schematic::JobKind kind);

        /// On the schematic's thread: moves the results of the jobs that have
        /// finished into the schematic, then starts what is asked for and can
        /// now start.
        void commitJobs();

        /// Whether a job asked for has yet to make its result, or any is running.
        [[nodiscard]] bool jobsPending() const noexcept;

        /// On the schematic's thread: commits results until no job is pending.
        void waitForJobs();

        /// Sets what is called, on the thread of a job that has finished,
        /// whenever commitJobs() has something to do.  It must not touch the
        /// schematic, and is not called once this returns or the schematic is
        /// destroyed.
        void setJobsReadyHandler(std::function<void()> handler);

        /// Whether job `kind` has a result, or has failed, for the schematic as
        /// it now stands under the standard inputs.
        [[nodiscard]] bool jobCurrent(schematic::JobKind kind) const noexcept;

        /// Why job `kind` has no result for the schematic as it now stands, if it failed.
        [[nodiscard]] std::optional<Error> jobError(schematic::JobKind kind) const;

        /// The Connectivity job's result for the schematic as it now stands:
        /// the hierarchy's nets, as `docs/Schematic Connectivity.md` derives
        /// them (see detail::schematicConnectivity for our conventions where it
        /// leaves a choice).  Null until the job has been asked for and
        /// committed since the schematic last changed.
        [[nodiscard]] std::shared_ptr<const schematic::Connectivity> connectivity() const noexcept;

        // --- checking electrical rules ------------------------------------------------
        //
        // A check looks at the hierarchy with this schematic as its root as it
        // stands, under an erc::RuleSet (see ElectricalRules.hpp), and says what
        // breaks it, as `docs/Electrical Rule Checking.md` describes.  As for a
        // board's design rules, there are two ways to ask:
        //
        //     // The authoritative list, for the standard inputs:
        //     schematic.setStandardInputs(environment);
        //     schematic.ensureJob(schematic::JobKind::ElectricalRules);
        //     schematic.waitForJobs();  // or commitJobs() from a ready handler
        //     std::shared_ptr<const erc::Report> report = schematic.electricalRuleReport();
        //
        //     // Under any rules, its report arriving on another thread:
        //     schematic.checkElectricalRules(environment, [](Result<erc::Report> report) { ... });
        //
        // The hierarchy is walked, and its sheets read, on the calling thread; the
        // rest is done on another.  Checks are made on the stored geometry: nothing
        // is cleaned up first.  simulation_model_issue, which needs simulation
        // models, is listed in Report::skipped; so are the checks needing symbol
        // libraries (lib_symbol_issues, lib_symbol_mismatch and the variant
        // checks) when the environment has none (Environment::symbolLibraries),
        // and those needing footprint libraries (footprint_link_issues,
        // pin_map_bad_pad, pin_map_unmapped_pin) when it has none of those
        // (Environment::footprintLibraries).
        //
        // Our conventions, where the documents leave a choice open:
        //
        //  * A check at Ignore is run, its findings marked so, so that a report can
        //    show them; the documents run none.  The pin matrix and the assertions
        //    are the exceptions: an ignored matrix entry is set aside before pairs
        //    are chosen, and with unresolved_variable ignored no assertion is
        //    looked for.
        //  * The pin-map definition checks, whose markers name no sheet instance
        //    (pin_map_bad_pad among them), run on the first use of each document
        //    only.
        //  * footprint_link_issues' preliminary parse of a footprint ID never
        //    fails (it repairs what it would object to), so its "not a valid
        //    footprint identifier" message is never given.  A library whose
        //    location has no directory, whose variables have no value or whose
        //    backend is not KiCad's is one the configuration does not include;
        //    a footprint with no file in it is not found.  One whose file exists
        //    but cannot be read passes footprint_link_issues (KiCad's check only
        //    asks whether the file exists) and is skipped by the pad checks.
        //  * A violation's items are described in our own words (erc::describe()),
        //    in reports too, not in KiCad's.

        /// The rule set the files specify: every check, the annotation checks
        /// included, at its `erc.rule_severities` severity (else its default), and
        /// `environment.project`'s pin matrix and exclusions.  Exclusions that
        /// cannot be decoded are reported in its warnings.
        [[nodiscard]] erc::RuleSet electricalRules(const Environment& environment) const;

        /// Checks the hierarchy under `rules`.  Without an environment, a default one
        /// (no project) is used.  `progress` and `completion` are called on the
        /// checking thread.
        void checkElectricalRules(erc::RuleSet rules, std::optional<Environment> environment, erc::Completion completion,
                                  erc::ProgressCallback progress = {}) const;
        /// As checkElectricalRules(electricalRules(environment), environment, ...).
        void checkElectricalRules(const Environment& environment, erc::Completion completion, erc::ProgressCallback progress = {}) const;

        /// As checkElectricalRules(rules, environment, ...), but on this thread,
        /// returning the report once it is made.  `progress` is called on this thread.
        [[nodiscard]] Result<erc::Report> checkElectricalRulesAndWait(erc::RuleSet rules, std::optional<Environment> environment,
                                                                      erc::ProgressCallback progress = {}) const;
        /// As checkElectricalRulesAndWait(electricalRules(environment), environment, ...).
        [[nodiscard]] Result<erc::Report> checkElectricalRulesAndWait(const Environment& environment, erc::ProgressCallback progress = {}) const;

        /// Whether `report` describes this schematic as it now is: false once an
        /// edit has come since the check began.  (Edits to other sheets' files are
        /// not seen.)  Item references in a stale report may name other items.
        [[nodiscard]] bool isCurrent(const erc::Report& report) const;

        /// The ElectricalRules job's report on the hierarchy as it now stands under
        /// the standard inputs; null until the job has been asked for and committed
        /// since the schematic last changed, or if it failed (see jobError()).
        [[nodiscard]] std::shared_ptr<const erc::Report> electricalRuleReport() const noexcept;

        // --- netlists ------------------------------------------------------------------
        //
        // The hierarchy with this schematic as its root exported as a netlist,
        // as `docs/Netlist Export.md` describes it (see netlist::Format).  The
        // hierarchy is read through `environment` (its schematic replaced by
        // this one, its `schematicPath` the root's file and the design's
        // source); the job's text-variable overrides and the variant exported
        // (netlist::Options) are applied, and connectivity is derived afresh
        // under them.  Library URIs come from `environment.symbolLibraries`,
        // variants' alternate symbols from it too, and footprints' pads, for
        // mapping pins to pads, from `environment.footprintLibraries`; without
        // them those parts are left out (no library entries), unchanged (no
        // alternate fields) or taken as identity (each pin its own pad).
        //
        // Annotation (references left unannotated or used twice for one unit)
        // and duplicate sheet names among siblings are reported as warnings,
        // and the export goes on.  A sheet that cannot be read fails it.
        //
        // Our conventions, where the documents leave a choice open, are
        // listed in detail::netlistDesign() and the writers.

        /// The version-E netlist tree: native (board transfer) for
        /// netlist::Format::KiCad, generic for netlist::Format::Xml.  Fails
        /// with ErrorCode::InvalidArgument for any other format.
        [[nodiscard]] Result<netlist::Netlist> netlist(const Environment& environment, const netlist::Options& options = {}) const;

        /// The netlist written in `options.format`: its text and, for Allegro,
        /// its device files.  The SPICE formats (`docs/SPICE Netlist
        /// Export.md`) read the model libraries symbols' simulation fields
        /// name, as the environment's project and `SPICE_LIB_DIR` find them,
        /// and decompress embedded ones into
        /// `options.spice.embeddedFileDirectory`.  They fail with
        /// ErrorCode::InvalidValue, naming each, when components' models
        /// cannot be made, and with ErrorCode::InvalidArgument when
        /// `options.spice.currentSheet` is not in the hierarchy.
        [[nodiscard]] Result<netlist::Files> netlistFiles(const Environment& environment, const netlist::Options& options = {}) const;

        /// Writes netlistFiles() atomically to `outPath` and, for Allegro, its
        /// device files into a `devices` directory beside it (made if need
        /// be), returning the preflight's warnings.  Fails as netlistFiles(),
        /// and with ErrorCode::IoError when a file cannot be written; a SPICE
        /// netlist missing components whose models cannot be made is still
        /// written, and the export then fails as netlistFiles() does.
        [[nodiscard]] Result<std::vector<Error>> exportNetlist(const std::filesystem::path& outPath, const Environment& environment,
                                                               const netlist::Options& options = {}) const;

        friend bool operator==(const Schematic&, const Schematic&) = default;

    private:
        /// A net this file's labels or power symbols name, before qualification.
        struct SheetNet {
            std::string name;
            /// Named only within its sheet (local and hierarchical labels, local
            /// power symbols).
            bool local = false;
        };

        /// The nets this file names, each once, in order of first use.
        [[nodiscard]] const std::vector<SheetNet>& sheetNets() const;

        detail::Cache<std::vector<NetName>> _nets;
        detail::Cache<std::vector<SheetNet>> _sheetNets;
        detail::SchematicJobsHolder _jobs;
    };

    /// Changes a Schematic within Document::transaction, recording each change.
    /// List operations fail with ErrorCode::InvalidArgument when no element has
    /// the identifier given, or an index is out of range.
    template <>
    class Mutable<Schematic> : public detail::MutableBase<Schematic> {
    public:
        using MutableBase::MutableBase;

        void setVersion(std::int64_t value) { set(&schematic::Content::version, std::move(value)); }

        void setGenerator(std::optional<Generator> value) { set(&schematic::Content::generator, std::move(value)); }

        void setRootSheetId(std::optional<Uuid> value) { set(&schematic::Content::rootSheetId, std::move(value)); }

        void setPageSetup(std::optional<PageSetup> value) { set(&schematic::Content::pageSetup, std::move(value)); }

        void setTitleBlock(std::optional<TitleBlock> value) { set(&schematic::Content::titleBlock, std::move(value)); }

        void setLibrarySymbols(std::vector<schematic::LibraryEntry> value) { set(&schematic::Content::librarySymbols, std::move(value)); }

        void setItems(std::vector<schematic::Item> value) { set(&schematic::Content::items, std::move(value)); }

        void setSheetInstances(std::vector<schematic::SheetInstance> value) { set(&schematic::Content::sheetInstances, std::move(value)); }

        void setEmbeddedFonts(std::optional<bool> value) { set(&schematic::Content::embeddedFonts, std::move(value)); }

        void setEmbeddedFiles(std::vector<EmbeddedFileEntry> value) { set(&schematic::Content::embeddedFiles, std::move(value)); }

        void _setLegacy(schematic::Legacy value) { set(&schematic::Content::_legacy, std::move(value)); }

        void setLeadingComments(std::vector<Comment> value) { set(&schematic::Content::leadingComments, std::move(value)); }

        void setTrailingComments(std::vector<Comment> value) { set(&schematic::Content::trailingComments, std::move(value)); }

        /// Place `symbol` on this sheet at `position`, returning the placed symbol.
        /// The symbol's definition is cached in `librarySymbols` under its
        /// libraryId() (which should be the full `LIBRARY:NAME`) unless an entry
        /// with that id is already there.  The placed symbol takes the
        /// definition's properties, with `Reference` set to `reference`, each
        /// moved from library coordinates (Y up) onto the sheet by `position`;
        /// takes the definition's assembly flags (defaulting to included
        /// everywhere and not DNP); gets a fresh UUID; and has a placed pin, each
        /// with a fresh UUID, for every numbered pin of unit `unit` and of the
        /// common unit 0, body style 1.  A `unit` of 0 places unit 1 (the
        /// library's own convention).  No `instances` are written, as the
        /// schematic does not know its project's name.
        const schematic::SymbolInstanceItem& placeSymbol(const Symbol& symbol, geo::RigidTransform position, std::string reference,
                                                         std::uint32_t unit = 0);

        /// Append to `librarySymbols`, returning the new element's identifier.
        ItemId addLibrarySymbol(schematic::LibraryEntry value) { return add(&schematic::Content::librarySymbols, std::move(value)); }

        /// Insert into `librarySymbols` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertLibrarySymbol(std::size_t index, schematic::LibraryEntry value) {
            return insert(&schematic::Content::librarySymbols, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeLibrarySymbol(ItemId id) { return remove(&schematic::Content::librarySymbols, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceLibrarySymbol(ItemId id, schematic::LibraryEntry value) {
            return replace(&schematic::Content::librarySymbols, id, std::move(value));
        }

        /// Append to `items`, returning the new element's identifier.
        ItemId addItem(schematic::Item value) { return add(&schematic::Content::items, std::move(value)); }

        /// Insert into `items` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertItem(std::size_t index, schematic::Item value) {
            return insert(&schematic::Content::items, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeItem(ItemId id) { return remove(&schematic::Content::items, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceItem(ItemId id, schematic::Item value) { return replace(&schematic::Content::items, id, std::move(value)); }

        /// As removeItem(ItemId), finding the element by its own UUID.
        [[nodiscard]] Result<void> removeItem(const Uuid& uuid) { return remove(&schematic::Content::items, uuid); }

        /// As replaceItem(ItemId, ...), finding the element by its own UUID.
        [[nodiscard]] Result<void> replaceItem(const Uuid& uuid, schematic::Item value) { return replace(&schematic::Content::items, uuid, std::move(value)); }

        /// Append to `sheetInstances`, returning the new element's identifier.
        ItemId addSheetInstance(schematic::SheetInstance value) { return add(&schematic::Content::sheetInstances, std::move(value)); }

        /// Insert into `sheetInstances` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertSheetInstance(std::size_t index, schematic::SheetInstance value) {
            return insert(&schematic::Content::sheetInstances, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeSheetInstance(ItemId id) { return remove(&schematic::Content::sheetInstances, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceSheetInstance(ItemId id, schematic::SheetInstance value) {
            return replace(&schematic::Content::sheetInstances, id, std::move(value));
        }

        /// Append to `embeddedFiles`, returning the new element's identifier.
        ItemId addEmbeddedFile(EmbeddedFileEntry value) { return add(&schematic::Content::embeddedFiles, std::move(value)); }

        /// Insert into `embeddedFiles` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertEmbeddedFile(std::size_t index, EmbeddedFileEntry value) {
            return insert(&schematic::Content::embeddedFiles, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeEmbeddedFile(ItemId id) { return remove(&schematic::Content::embeddedFiles, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceEmbeddedFile(ItemId id, EmbeddedFileEntry value) {
            return replace(&schematic::Content::embeddedFiles, id, std::move(value));
        }

        /// Append to `leadingComments`, returning the new element's identifier.
        ItemId addLeadingComment(Comment value) { return add(&schematic::Content::leadingComments, std::move(value)); }

        /// Insert into `leadingComments` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertLeadingComment(std::size_t index, Comment value) {
            return insert(&schematic::Content::leadingComments, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeLeadingComment(ItemId id) { return remove(&schematic::Content::leadingComments, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceLeadingComment(ItemId id, Comment value) {
            return replace(&schematic::Content::leadingComments, id, std::move(value));
        }

        /// Append to `trailingComments`, returning the new element's identifier.
        ItemId addTrailingComment(Comment value) { return add(&schematic::Content::trailingComments, std::move(value)); }

        /// Insert into `trailingComments` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertTrailingComment(std::size_t index, Comment value) {
            return insert(&schematic::Content::trailingComments, index, std::move(value));
        }

        [[nodiscard]] Result<void> removeTrailingComment(ItemId id) { return remove(&schematic::Content::trailingComments, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceTrailingComment(ItemId id, Comment value) {
            return replace(&schematic::Content::trailingComments, id, std::move(value));
        }
    };

    using SchematicPtr = std::shared_ptr<Schematic>;

}  // namespace kicad
