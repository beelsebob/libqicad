/// @file
/// Data model of the KiCad schematic file (`*.kicad_sch`).
///
/// The conventions of Board.hpp apply: forms with a specified layout are
/// typed, and everything else is kept in place as Unrecognized forms and
/// Comments, so a read/write cycle loses nothing.  `Schematic::items`, `Symbol::items` and
/// `SymbolBody::items` keep their children in document order; other typed
/// objects keep unrecognised members in `extra`.
///
/// Schematics are always written in the current format (schematic::versions::current)
/// and older files are converted while they are read.
#pragma once

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Compatibility.hpp"
#include "QiCad/Document.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/ElectricalRules.hpp"
#include "QiCad/EmbeddedFiles.hpp"
#include "QiCad/EventLoop.hpp"
#include "QiCad/ItemIterator.hpp"
#include "QiCad/Located.hpp"
#include "QiCad/Nets.hpp"
#include "QiCad/Schematic/Annotation.hpp"
#include "QiCad/Schematic/BoardUpdate.hpp"
#include "QiCad/Schematic/Connectivity.hpp"
#include "QiCad/Schematic/FootprintAssociation.hpp"
#include "QiCad/Schematic/Instances.hpp"
#include "QiCad/Schematic/Item.hpp"
#include "QiCad/Schematic/Legacy.hpp"
#include "QiCad/Schematic/LibraryPin.hpp"
#include "QiCad/Schematic/Netlist.hpp"
#include "QiCad/Schematic/Simulation.hpp"
#include "QiCad/Schematic/PageNumbers.hpp"
#include "QiCad/Schematic/Property.hpp"
#include "QiCad/Schematic/ItemModification.hpp"
#include "QiCad/Schematic/SymbolModification.hpp"
#include "QiCad/Schematic/Versions.hpp"
#include "QiCad/Settings.hpp"
#include "QiCad/Symbol.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad {

    namespace schematic {

        /// The content of a Schematic: a plain value, which readers fill and other
        /// documents embed.
        struct Content {
            /// The format version the schematic was read from (informational:
            /// writing always declares schematic::versions::current).
            std::int64_t version = schematic::versions::current;
            /// The program that wrote the document, as read; a new document names
            /// this library (Generator::currentLibQiCad).
            std::optional<Generator> generator;
            /// The root sheet's UUID, the root `(uuid U)`; required in current files.
            std::optional<Uuid> rootSheetId;
            std::optional<PageSetup> pageSetup;    ///< The sheet it is drawn on.
            std::optional<TitleBlock> titleBlock;  ///< Its title block.
            /// Ids must be unique.
            std::vector<schematic::LibraryEntry> librarySymbols;
            std::vector<schematic::Item> items;  ///< Its items: symbols, wires, labels, sheets and the rest, in file order.
            /// Root sheet instances.  In files before 20221110 these held the whole
            /// hierarchy: entries naming a sheet in this file are moved to that
            /// sheet's `instances` on read (paths before 20221002 are first prefixed
            /// with the root UUID).
            std::vector<schematic::SheetInstance> sheetInstances;
            std::optional<bool> embeddedFonts;             ///< Whether it embeds the fonts it uses.
            std::vector<EmbeddedFileEntry> embeddedFiles;  ///< The files embedded in it.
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
    struct ItemQuery;
    struct ItemText;
    struct ItemValue;

    class Board;

    class Project;

    class Schematic;

    namespace schematic {
        struct TextMatch;
    }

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
        /// without a UUID).  A root that `Environment::project` lists as one of
        /// several top-level sheets has the UUID given there, if any.
        std::string path;
        /// The final UUID of `path`; absent only for a root without a UUID.
        std::optional<Uuid> sheetId;
        /// The page recorded for this use of the sheet, if any; another sheet may
        /// have the same (see Schematic::renumberPages()).
        std::optional<std::string> page;
        /// The `Sheetname` and `Sheetfile` of the sheet symbol; absent for the root.
        std::optional<std::string> name;
        std::optional<std::string> file;  ///< The sheet symbol's `Sheetfile`; absent for the root.
        /// The file read for this sheet; absent for the root.
        std::optional<std::filesystem::path> filePath;
        /// The document read for this sheet; null for the root, which is the
        /// schematic the walk started from.
        std::shared_ptr<const Schematic> schematic;

        friend bool operator==(const SchematicSheet&, const SchematicSheet&) = default;
    };

    namespace schematic {

        /// An item of type T on one use of a sheet (see Schematic::allItems()).
        template <class T>
        struct ItemOnSheet {
            const T& item;  ///< The item.
            /// Where it is: `sheet.path` is the sheet's instance path.
            const SchematicSheet& sheet;
        };

        /// The items Schematic::allItems() found, in order.  It keeps the
        /// documents of the sheets it read, but the schematic it came from must
        /// outlive it; changing that invalidates it.
        template <class T>
        class AllItems {
        public:
            /// `items`, found on `sheets`.
            AllItems(std::shared_ptr<const std::vector<SchematicSheet>> sheets, std::vector<ItemOnSheet<T>> items)
                : _sheets(std::move(sheets)), _items(std::move(items)) {}

            /// The first item.
            [[nodiscard]] auto begin() const noexcept { return _items.begin(); }

            /// Past the last item.
            [[nodiscard]] auto end() const noexcept { return _items.end(); }

            /// Whether there are none.
            [[nodiscard]] bool empty() const noexcept { return _items.empty(); }

            /// How many there are.
            [[nodiscard]] std::size_t size() const noexcept { return _items.size(); }

            /// Item `index`.
            [[nodiscard]] const ItemOnSheet<T>& operator[](std::size_t index) const { return _items[index]; }

        private:
            std::shared_ptr<const std::vector<SchematicSheet>> _sheets;
            std::vector<ItemOnSheet<T>> _items;
        };

    }  // namespace schematic

    /// A sheet in the hierarchy of a schematic (Schematic::hierarchy), with the
    /// sheets placed in it.
    struct SchematicTree {
        /// The sheet's instance path: `/` followed by the slash-separated sheet
        /// UUIDs from the root, including this sheet's own (just `/` for a root
        /// without a UUID).  A root that `Environment::project` lists as one of
        /// several top-level sheets has the UUID given there, if any.
        std::string path;
        /// The final UUID of `path`; absent only for a root without a UUID.
        std::optional<Uuid> sheetId;
        /// The page recorded for this use of the sheet, if any; another sheet may
        /// have the same (see Schematic::renumberPages()).
        std::optional<std::string> page;
        /// The `Sheetname` and `Sheetfile` of the sheet symbol; absent for the root.
        std::optional<std::string> name;
        std::optional<std::string> file;  ///< The sheet symbol's `Sheetfile`; absent for the root.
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
    class Schematic : public Document<Schematic, schematic::Content>, private detail::Located<Schematic> {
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
        /// this library (Generator::currentLibQiCad).
        [[nodiscard]] const std::optional<Generator>& generator() const noexcept { return content().generator; }

        /// The root sheet's UUID, the root `(uuid U)`; required in current files.
        [[nodiscard]] const std::optional<Uuid>& rootSheetId() const noexcept { return content().rootSheetId; }

        /// See schematic::Content::pageSetup.
        [[nodiscard]] const std::optional<PageSetup>& pageSetup() const noexcept { return content().pageSetup; }

        /// See schematic::Content::titleBlock.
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
        /// project `environment.schematic` (else this one) is a top-level sheet of
        /// (see "top-level sheets" below) whose instance path, else displayed
        /// reference, is TARGET, shown in its own place (see
        /// detail::schematicCrossReference for the fallback and the unresolved
        /// markers).  The built-in names are `FILENAME` (of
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
        /// directory is that of `environment.projectPath`, or of its own file if
        /// the project lists it as one of several top-level sheets, the others of
        /// which are not in the hierarchy.  Pages come from the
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

        /// See schematic::Content::items.
        [[nodiscard]] const std::vector<schematic::Item>& items() const noexcept { return content().items; }

        /// The nets the labels of this file name (local, global and hierarchical
        /// labels; directive labels name none), in order of first use.  Found by
        /// searching the items, and cached until the content next changes.
        [[nodiscard]] const std::vector<NetName>& nets() const;

        /// The nets of the project this schematic is a top-level sheet of (see
        /// "top-level sheets" below), sheet by sheet in depth-first document order,
        /// each net once, in order of first use.  Global labels and global power symbols
        /// name a net as written.  Local and hierarchical labels and local power
        /// symbols name one only within their sheet, so their names are
        /// qualified by the sheet's path of sheet names: "/SDA" on the root,
        /// "/A/SDA" in sheet A placed on it, or "/Logic/A/SDA" if the root is
        /// Logic, one of several, a `/` within a sheet name spelled `{slash}`.
        /// A power symbol is one whose cached definition (by `lib_name`, else
        /// `lib_id`) has `power`; its net is its `Value` property.  Sheets that cannot be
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

        /// The items of type `type` on every sheet of the hierarchy with this
        /// schematic as its root, sheet by sheet in forEachSheet()'s order and in
        /// document order on each: `for (const auto& [item, sheet] :
        /// schematic.allItems<schematic::ItemType::SymbolInstance>(environment))`.
        /// A sheet used several times gives its items once for each use, each
        /// with that use's `sheet.path`.  Sheets that cannot be read are skipped
        /// (forEachSheet() can report them).
        template <schematic::ItemType type>
        [[nodiscard]] schematic::AllItems<schematic::ItemOfType<type>> allItems(const Environment& environment) const {
            auto sheets = std::make_shared<std::vector<SchematicSheet>>();
            forEachSheet(environment, [&](const Schematic&, const SchematicSheet& sheet) { sheets->push_back(sheet); });
            std::vector<schematic::ItemOnSheet<schematic::ItemOfType<type>>> found;
            for (const SchematicSheet& sheet : *sheets) {
                const Schematic& document = sheet.schematic ? *sheet.schematic : *this;
                for (const auto& item : document.template items<type>()) {
                    found.push_back({item, sheet});
                }
            }
            return {std::move(sheets), std::move(found)};
        }

        /// The items, on every sheet of the project this schematic is a
        /// top-level sheet of, with text that `filter` passes, page by page as
        /// they are plotted and in document order on each: a sheet used several
        /// times gives its items once for each use.  Each item is offered to the
        /// filter a text at a time, as people read it (ItemText), until one
        /// passes: a symbol's reference on the use, its value, its other fields,
        /// its library ID, then the names of the pins its unit has; a label's
        /// text, then its fields; a sheet's name and other fields; the cells of
        /// a table; and the names of groups, bus aliases and net chains.  A
        /// sheet's pins are matches of their own, after the sheet.  Sheets that
        /// cannot be read are skipped.  TextFilter.hpp has what this takes and gives.
        [[nodiscard]] std::vector<schematic::TextMatch> filterItems(const Environment& environment, const std::function<bool(const ItemText&)>& filter) const;

        /// The items there that pass `query`, of texts and expressions
        /// (ItemQuery.hpp), in the same order.  Its expressions are as
        /// modifyItems() has its predicate, in schematic::itemLanguage(), and an
        /// item one cannot be worked out for does not pass it.  A match's text
        /// is the first that a text part looks for, or else the item's first,
        /// if it has any.  With `fields`, each field is looked at as the item it
        /// is in that language (`@type == 'SymbolField'`), its owner's texts
        /// counting as its own, and one that passes finds its owner.  A sheet's
        /// pin is found when some text part looks for its name, and the sheet
        /// passes the rest.  Fails when an expression does not compile, or when
        /// one reads the nets and they cannot be derived.
        [[nodiscard]] Result<std::vector<schematic::TextMatch>> filterItems(const Environment& environment, const ItemQuery& query,
                                                                            bool fields = false) const;

        /// The values that `expression`, in schematic::itemLanguage(), has on
        /// those items (and with `fields`, on their fields as items), and how
        /// many have each, in order of their text: what `@net` or `$(Value)`
        /// might be looked for as.  Null and empty text are left out, and so are
        /// items it cannot be worked out for.
        [[nodiscard]] Result<std::vector<ItemValue>> itemValues(const Environment& environment, const modification::Expression& expression,
                                                                bool fields = false) const;

        /// The names of the fields those items have, and how many have each, in
        /// order of the name; private fields and lists of pages left out.
        [[nodiscard]] std::vector<ItemValue> itemFieldNames(const Environment& environment) const;

        /// Root sheet instances.  In files before 20221110 these held the whole
        /// hierarchy: entries naming a sheet in this file are moved to that
        /// sheet's `instances` on read (paths before 20221002 are first prefixed
        /// with the root UUID).
        [[nodiscard]] const std::vector<schematic::SheetInstance>& sheetInstances() const noexcept { return content().sheetInstances; }

        /// See schematic::Content::embeddedFonts.
        [[nodiscard]] const std::optional<bool>& embeddedFonts() const noexcept { return content().embeddedFonts; }

        /// See schematic::Content::embeddedFiles.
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

        /// The index in `librarySymbols` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOfLibrarySymbol(ItemId id) const { return indexIn(&schematic::Content::librarySymbols, id); }

        /// The element of `librarySymbols` with this identifier, or nullptr.
        [[nodiscard]] const schematic::LibraryEntry* findLibrarySymbol(ItemId id) const { return findIn(&schematic::Content::librarySymbols, id); }

        /// The identifier of each element of `items`, by index.
        [[nodiscard]] const std::vector<ItemId>& itemIds() const { return idsOf(&schematic::Content::items); }

        /// The index in `items` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOf(ItemId id) const { return indexIn(&schematic::Content::items, id); }

        /// The element of `items` with this identifier, or nullptr.
        [[nodiscard]] const schematic::Item* find(ItemId id) const { return findIn(&schematic::Content::items, id); }

        /// The item whose own `uuid` is this one (see Document::findByUuidIn).
        [[nodiscard]] Result<ItemId> findByUuid(const Uuid& uuid) const { return findByUuidIn(&schematic::Content::items, uuid); }

        /// The identifier of each element of `sheetInstances`, by index.
        [[nodiscard]] const std::vector<ItemId>& sheetInstanceIds() const { return idsOf(&schematic::Content::sheetInstances); }

        /// The index in `sheetInstances` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOfSheetInstance(ItemId id) const { return indexIn(&schematic::Content::sheetInstances, id); }

        /// The element of `sheetInstances` with this identifier, or nullptr.
        [[nodiscard]] const schematic::SheetInstance* findSheetInstance(ItemId id) const { return findIn(&schematic::Content::sheetInstances, id); }

        /// The identifier of each element of `embeddedFiles`, by index.
        [[nodiscard]] const std::vector<ItemId>& embeddedFileIds() const { return idsOf(&schematic::Content::embeddedFiles); }

        /// The index in `embeddedFiles` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOfEmbeddedFile(ItemId id) const { return indexIn(&schematic::Content::embeddedFiles, id); }

        /// The element of `embeddedFiles` with this identifier, or nullptr.
        [[nodiscard]] const EmbeddedFileEntry* findEmbeddedFile(ItemId id) const { return findIn(&schematic::Content::embeddedFiles, id); }

        /// The identifier of each element of `leadingComments`, by index.
        [[nodiscard]] const std::vector<ItemId>& leadingCommentIds() const { return idsOf(&schematic::Content::leadingComments); }

        /// The index in `leadingComments` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOfLeadingComment(ItemId id) const { return indexIn(&schematic::Content::leadingComments, id); }

        /// The element of `leadingComments` with this identifier, or nullptr.
        [[nodiscard]] const Comment* findLeadingComment(ItemId id) const { return findIn(&schematic::Content::leadingComments, id); }

        /// The identifier of each element of `trailingComments`, by index.
        [[nodiscard]] const std::vector<ItemId>& trailingCommentIds() const { return idsOf(&schematic::Content::trailingComments); }

        /// The index in `trailingComments` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOfTrailingComment(ItemId id) const { return indexIn(&schematic::Content::trailingComments, id); }

        /// The element of `trailingComments` with this identifier, or nullptr.
        [[nodiscard]] const Comment* findTrailingComment(ItemId id) const { return findIn(&schematic::Content::trailingComments, id); }

        /// @name Choosing and changing placed symbols
        ///
        /// This document's placed symbols are chosen by a test of each, which
        /// gives a range that finds them as it is walked, and changed by a
        /// function of each, in one transaction:
        ///
        ///     Schematic::SymbolRange chosen = schematic.filterSymbols([](const schematic::SymbolInstanceItem& symbol) { ... });
        ///     schematic.mapSymbols([](const schematic::SymbolInstanceItem& symbol) { auto out = symbol; ...; return out; }, chosen);
        ///
        /// These see the symbols as stored.  modifyItems() takes instead the
        /// expressions of Schematic/ItemModification.hpp, as a predicate and in
        /// a transform, which read each item of any type, on each use of its
        /// sheet with its text variables expanded, and works on the sheets of
        /// the project as annotate() does:
        ///
        ///     Result<schematic::ItemModificationReport> report = schematic.modifyItems(environment,
        ///         *schematic::parseItemPredicate("$(Value) == '100nF'"), *schematic::parseItemTransform("Value = '1µF'"));
        ///     for (const schematic::ChangedSheet& sheet : report->sheets) {
        ///         sheet.schematic->write(sheet.path);
        ///     }
        ///     schematic.write("root.kicad_sch");
        /// @{

        /// A test of a placed symbol.
        using SymbolFilter = std::function<bool(const schematic::SymbolInstanceItem&)>;

        /// The placed symbols of a document that pass a SymbolFilter, in
        /// document order: a forward range, which tests each item as it is
        /// walked.  Changing the document invalidates it.
        using SymbolRange = ItemIterator<schematic::Item, schematic::SymbolInstanceItem,
                                         itemFilter::OfTypeIf<schematic::Item, static_cast<std::size_t>(schematic::ItemType::SymbolInstance), SymbolFilter>>;

        /// A function of a placed symbol giving what is to replace it.
        using SymbolMap = std::function<schematic::SymbolInstanceItem(const schematic::SymbolInstanceItem&)>;

        /// The placed symbols for which `predicate` returns true.
        [[nodiscard]] SymbolRange filterSymbols(SymbolFilter predicate) const { return {content().items, {std::move(predicate)}}; }

        /// Replaces every placed symbol with what `transform` returns for it, as
        /// mapSymbols(transform, symbols) does.
        Result<std::size_t> mapSymbols(const SymbolMap& transform);

        /// Replaces each of `symbols`, placed symbols of this document (as
        /// filterSymbols() gives), with what `transform` returns for it,
        /// calling it once for each, in the order given (a symbol given twice
        /// counts once), all in one transaction named "Modify symbols".  A
        /// symbol for which it returns an equal one is left as it is.  Returns
        /// how many changed.  Fails with ErrorCode::InvalidArgument, having
        /// changed nothing, if one of `symbols` is not an item of this
        /// document (a copy of one is not).
        template <std::ranges::input_range Symbols>
            requires std::is_lvalue_reference_v<std::ranges::range_reference_t<Symbols>> &&
                     std::is_same_v<std::remove_cvref_t<std::ranges::range_reference_t<Symbols>>, schematic::SymbolInstanceItem>
        Result<std::size_t> mapSymbols(const SymbolMap& transform, Symbols&& symbols) {
            std::vector<const schematic::SymbolInstanceItem*> chosen;
            for (const schematic::SymbolInstanceItem& symbol : symbols) {
                chosen.push_back(&symbol);
            }
            return _mapSymbols(transform, chosen);
        }
        /// @}

        /// @name Choosing and changing items
        ///
        /// Choosing and changing items across a project, by modifyItems():
        ///
        /// The project's top-level sheets and those below them are all read, this
        /// schematic is changed and the other sheets' documents are copied, as for
        /// annotate(), and nothing is written.  The predicate and every expression
        /// read the items as they were before any changed, on each use, with
        /// the text variables that use shows (detail::inSymbolScope() for a
        /// symbol, detail::inSheetScope() for another).  When an expression
        /// calls `connectedNets` or reads `@net` or `@netClass`, the
        /// hierarchy's connectivity is derived first, from the sheets as they
        /// were read (detail::schematicConnectivity()).
        ///
        /// An item passes when the predicate passes on any of its uses in
        /// scope, and is changed on those uses: its fields and attributes take
        /// the value the transform gives on each (which must agree), and a
        /// symbol's reference and unit recorded for each take what `Reference`
        /// and `@unit` are set to there.  Expressions read the definition each
        /// symbol uses from its document's cache (SymbolUse::definition).
        /// Moving a group (setting `@startX`, `@startY`, `@centreX` or
        /// `@centreY`) moves its members, after every item has been changed.
        ///
        /// A symbol replaced (by `@symbol`, `@library` or `@name`) takes its
        /// new definition from `environment.symbolLibraries`.  A symbol given a
        /// definition, so, or by changing its pin display, has it cached in its
        /// document under its library ID when no other symbol there uses
        /// another under that name; else it shares an equivalent definition
        /// cached under any name, or caches its own under the first free
        /// `NAME_1`, `NAME_2` and on, named in its `lib_name` (as
        /// `docs/Schematic File Format.md` gives).  Definitions no symbol uses
        /// any more are dropped from the cache.
        ///
        /// What may surprise:
        ///
        ///  * Anything but a symbol's reference and unit is shared by every use
        ///    of the sheet, those outside the scope too, and changes there as
        ///    well.
        ///  * When a reference changes, the symbol then records all its uses
        ///    (those with no record were read from its Reference property), and
        ///    its Reference property is that of its first use in page-number
        ///    order, as after annotate().
        ///  * Unlike annotate(), the ends of net chains naming a symbol by a
        ///    reference it no longer has are left as they are.
        ///  * A replaced symbol's wires are not moved: what meets its new pins
        ///    is what they connect to; nor are a moved item's.
        /// @{

        /// Applies `transform` to the items in `scope` that pass `predicate`
        /// on a use of their sheet, as above.  Fails with
        /// ErrorCode::InvalidArgument when one of the scope's files is not a
        /// sheet of the project, as the predicate or an expression does on a
        /// use (see modification::compile() and modification::assignments()),
        /// when a field or attribute shared by every use would take different
        /// values on two, for a value an attribute cannot take (as the
        /// attribute's description says), and as transformed() does (a
        /// replacement that cannot be found, with no libraries too, or a unit
        /// a definition has not); as annotate() does when a sheet cannot be
        /// read; and as deriving the connectivity does, when it is needed.
        /// When it fails nothing has changed.
        [[nodiscard]] Result<schematic::ItemModificationReport> modifyItems(const Environment& environment, const modification::Predicate& predicate,
                                                                            const modification::Transform& transform, const schematic::ItemScope& scope = {});
        /// @}

        /// @name Updating from the board
        ///
        /// Back annotation, as `docs/Schematic and Board Synchronization.md`
        /// describes it.  The project's sheets are read and changed as for
        /// modifyItems(), and nothing is written:
        ///
        ///     Result<schematic::BoardUpdateReport> report = schematic.updateFromBoard(board, environment);
        ///
        /// A footprint (not `board_only`) matches the symbol of the use whose
        /// full path (the sheet path below the top-level sheet, then the
        /// symbol's UUID) is its `path`, or with
        /// BoardUpdateOptions::relinkByReference the component whose reference
        /// is its `Reference`; the change is made to every unit of that
        /// component, the placed symbols sharing its reference.  Of two
        /// footprints matching one component the first is used, and the other
        /// warned of.  Footprints are applied in order of their symbol's sheet
        /// depth, then sheet path, then symbol UUID, so of two uses of a sheet
        /// asking for different values the later wins.
        ///
        /// As the options say: each use takes its footprint's reference (as
        /// annotation records one), the symbol's Reference text and unit
        /// following its first use in the hierarchy; each unit its Value, its
        /// Footprint field (the library ID), its DNP, Exclude from BOM and
        /// Exclude from Position Files, and its other fields by name (all
        /// the footprint's but Reference, Value and its footprint filters), a
        /// field it lacks added hidden at its anchor in the project's default
        /// text size, and a field the footprint lacks removed (never
        /// Reference, Value, Footprint, Datasheet or Description).  A field
        /// whose text holds a text variable (`${`) is not set, but may be
        /// removed.
        ///
        /// Net names: for each pad of a footprint with a numbered pad on a
        /// named net, the pins mapped to it (as the netlist maps pins to pads)
        /// whose connection's local name differs from the net's short name
        /// (after its last `/`, escapes kept) are to take it.  With
        /// preferUnitSwaps, placed units of one component whose nets, pin by
        /// pin in their unit's order, are what the board gives another's, one
        /// to one, take each other's units (the uses' units; the pin records,
        /// and their UUIDs, are kept).  With preferPinSwaps and
        /// allowUnconstrainedPinSwaps, two pins of a symbol (found by the pads'
        /// numbers as they are), neither a power input of a power symbol nor
        /// a hidden one of another, that would each have the other's nonempty
        /// name, exchange places and lengths in its cached definition, if its
        /// stored instances name one sheet path and no other project (any,
        /// with no project name).  The definition is edited where it is if
        /// no other symbol of the file uses it, else cached as an
        /// equivalent `ITEM_N` copy already there, or the first free one, and
        /// named in `lib_name`.  The rest rename, request by request, the item
        /// naming each connection's piece of wire, its strongest driver: a
        /// local, global or hierarchical label, or a sheet pin (not the
        /// child's label).  One a power pin names is warned of.  Where an
        /// ordinary pin or nothing names it, the item naming the whole
        /// connection is renamed if it is a global or local label; if it is a
        /// power input (of a power symbol, or hidden on another), its symbol
        /// is given the name as its Value (unless the Value holds a text
        /// variable); otherwise the pin gets a local label,
        /// in the project's default text size, its text running away from
        /// the symbol.
        ///
        /// The schematic and the other sheets are changed by one transaction
        /// named "Update schematic from PCB" each, unless nothing differs or it
        /// is a dry run.
        /// @{

        /// Updates this schematic's project from `board`, as above, under
        /// `environment` (its footprint libraries map pins to pads).  Fails
        /// with ErrorCode::InvalidArgument with relinkByReference, which needs
        /// the board to change too (the overload below); as annotate() does
        /// when a sheet cannot be read; and, with netNames, as netlist() does.
        /// When it fails nothing has changed.
        [[nodiscard]] Result<schematic::BoardUpdateReport> updateFromBoard(const Board& board, const Environment& environment,
                                                                           const schematic::BoardUpdateOptions& options = {});

        /// As above; with relinkByReference, `board` is then relinked to the
        /// schematic as it now is, as Board::updateFromSchematic() does with
        /// relinkByReference and neither replacing, deleting nor grouping
        /// footprints, nor updating or removing their fields
        /// (BoardUpdateReport::board).
        [[nodiscard]] Result<schematic::BoardUpdateReport> updateFromBoard(Board& board, const Environment& environment,
                                                                           const schematic::BoardUpdateOptions& options = {});
        /// @}

        /// @name Settings
        ///
        /// The schematic's settings by name, as QiCad/Settings.hpp describes them: those
        /// its own file holds (`paper` and `title_block.*`) and those of its project it
        /// reads (`schematic.*`, `erc.*`, `net_settings.*` and
        /// `text_variables.*`).  A project setting is read from the project
        /// given, and without one has no value, so its default is in effect:
        ///
        ///     Result<Setting> clearance = schematic.setting("schematic.connection_grid_size", &project);
        ///     schematic.setSetting("title_block.rev", Json("B"));
        ///
        /// Setting a value the schematic's file holds changes the schematic by one
        /// transaction; setting one of the project's changes the project, by one
        /// of its own.  Neither is written.
        /// @{

        /// Reads from a schematic file only the forms that hold its settings,
        /// `version`, `generator`, `uuid`, `paper` and `title_block`, passing over the rest unread: quick, however large the
        /// schematic, for its settings and its project's.  The schematic read has nothing else.
        [[nodiscard]] static Result<ReadResult<Schematic>> readSettings(const std::filesystem::path& path, const ReadOptions& options = {});

        /// Writes the schematic's settings into the schematic file at `path`: of
        /// `paper` and `title_block`, each that differs from the file's is put in place of
        /// it, added or removed, written as `options` says, and every other byte
        /// of the file is left as it is (nothing is written when none differs).
        /// So a schematic readSettings() read is saved.  Fails with
        /// ErrorCode::ConversionRefused, writing nothing, when they would be
        /// written in another format version than the file's: write() the whole
        /// schematic then.
        [[nodiscard]] Result<void> writeSettings(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        /// The settings a schematic has.  They are every one its file holds and
        /// every one of its project's groups known, maps (`text_variables.*`)
        /// included.
        [[nodiscard]] static std::vector<SettingDescription> settingDescriptions();

        /// The schematic's settings: those its file holds, then those of `project`
        /// known (whether set or not), each entry of their maps, and anything
        /// else they hold.
        [[nodiscard]] std::vector<Setting> settings(const Project* project = nullptr) const;

        /// The setting `name`.  Besides those settings() lists, a member of a
        /// value the project holds can be named, `board.ipc2581.mpn` say.
        /// Fails with ErrorCode::InvalidArgument when there is no such setting.
        [[nodiscard]] Result<Setting> setting(std::string_view name, const Project* project = nullptr) const;

        /// Sets the setting `name` to `value`, or without one removes it, so that
        /// its default is in effect; making the groups it is in, in the
        /// project, as needed.  Nothing changes when it already has that value.
        /// Fails, with nothing changed, as setting() does, with
        /// ErrorCode::TypeMismatch for a value that is not of its type, with
        /// ErrorCode::InvalidArgument for a project setting without a project,
        /// and as reading the schematic or project strictly would with it.
        Result<void> setSetting(std::string_view name, const std::optional<Json>& value = std::nullopt, Project* project = nullptr);
        /// @}

        /// @name Reading and writing
        ///
        /// As for boards: versions up to schematic::versions::current are read (older ones
        /// converted where the specification defines a conversion), a newer version
        /// fails strictly and is read with a diagnostic in lenient mode, and writing
        /// always declares schematic::versions::current.
        /// @{

        /// Read `text`, a whole file's text, strictly.
        [[nodiscard]] static Result<Schematic> parse(std::string_view text);
        /// As parse(text), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<Schematic>> parse(std::string_view text, const ReadOptions& options);

        /// Read a file whose name ends in ".kicad_sch".
        [[nodiscard]] static Result<Schematic> read(const std::filesystem::path& path);
        /// As read(path), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<Schematic>> read(const std::filesystem::path& path, const ReadOptions& options);
        /// The text write() writes.
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;

        /// Write atomically to a file whose name ends in ".kicad_sch".
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        /// Every problem strict writing would report for this Schematic.
        [[nodiscard]] std::vector<Error> validate() const;

        /// What writing this for `release` (WriteOptions::release) has no place for.
        [[nodiscard]] Compatibility compatibility(KiCadRelease release) const;
        /// @}

        /// @name Top-level sheets
        ///
        /// A project can have several top-level sheets
        /// (project::SchematicSettings::topLevelSheets), each with a hierarchy below
        /// it, which make one design: global labels join their nets, and references
        /// and page numbers are given once among them all.  When
        /// `environment.project` lists this schematic with others, what follows
        /// (drawing, jobs, connectivity, electrical rules, annotation, page numbers
        /// and netlists) is of them all, and is the same whichever of them it is
        /// asked of.
        ///
        /// This one is that whose file is `environment.schematicPath`, or without
        /// one that with this root UUID.  The others are read through
        /// `environment.schematicCache`, from where `environment.projectPath` puts
        /// them.  Each starts the names and paths of what is on it and below it:
        /// `/Logic/`, `/Logic/Timing/`, where the only top-level sheet is `/` and
        /// a sheet on it `/Timing/`.
        ///
        /// Our conventions:
        ///
        ///  * A top-level sheet the project gives no name has its file's, without
        ///    the extension.
        ///  * A schematic the list does not have is by itself, with a warning where
        ///    there is somewhere to give one.
        ///  * Where two sheets with one page number have the same place in the walks
        ///    below their own top-level sheets, as two top-level sheets do, that
        ///    below the one the project lists first is first, and keeps the number.
        ///    Which it is in KiCad can vary between its builds.
        /// @{
        /// @}

        /// @name Drawing
        /// @{

        /// The project's top-level sheets and those below them drawn as a PDF: a
        /// page for each use of a sheet (a sheet used twice gives two), a sheet
        /// before those placed on it, sibling subtrees and the top-level sheets'
        /// by KiCad's page-number order (integer pages before natural-sorted
        /// strings), equal ones by their sheet symbols' X, then Y, then UUID.
        /// Missing and repeated page numbers are replaced first, as
        /// renumberPages() does, but changing nothing.  Sheets are found and read
        /// as for hierarchy().
        /// Each page is its document's paper (its
        /// `paper`, A4 landscape without one; see detail::paperSize for the
        /// named sizes) at full size, schematic millimetres the paper's from
        /// its top-left corner, filled with the stylesheet's schematic
        /// background.  Each page is a named destination, its sheet's instance
        /// path, and titled by its human-readable sheet path (`/`, `/A/`, ...).
        /// The outline nests the sheets as they are placed.
        ///
        /// On each page, in the styles of `environment.stylesheet.schematic`
        /// and mapped by its drawing transform, the items are drawn in the
        /// order and with the geometry the format documents give: images, a
        /// background pass, then sheets, symbols (each its selected units and
        /// body styles with its pins and fields), labels, rule areas, tables,
        /// wires and graphics, bus entries and no-connect flags, and junctions
        /// last.  DNP symbols and sheets are dimmed and crossed.  An item's own
        /// stroke and fill win over its kind's style.  Text is drawn as filled
        /// glyphs with searchable text over it, expanded with its page's,
        /// sheet's and symbol's values (references, units and values as this
        /// use of the sheet records them).  See detail::drawSchematicItems for
        /// the conventions where the format leaves the drawing to its program.
        /// `environment` gives the fonts, text variables, project and the
        /// cache sheets are read through; its schematic is replaced by this
        /// one (its `schematicPath` kept, as the root's file).
        ///
        /// Each page shows the worksheet first (the project's schematic
        /// drawing sheet, none for `empty.kicad_wks`, else the stylesheet's,
        /// when the stylesheet's `drawing.worksheet` is on), its variables the
        /// page's.  Global labels' intersheet references are calculated.  The
        /// first page, for what a worksheet has on it alone or on all others, and
        /// the order of those references are by page number across the whole
        /// project, so a sheet can be before the one placing it, and the
        /// first page need not be a top-level sheet's.
        ///
        /// Wires, buses, bus entries, junctions and label text take their net
        /// class's colour, width and style where they have none of their own
        /// (see connectivity()); the Connectivity job's result is used when it
        /// is current and was made under `environment`, else it is derived
        /// afresh.  Not drawn yet: net highlighting, ERC markers and the grid.
        ///
        /// Fails with the error of reading a sheet (rather than leaving its
        /// pages out), of an unknown paper size, and of a placed symbol whose
        /// definition cannot be resolved (ErrorCode::InvalidValue), an image
        /// that cannot be decoded or text that cannot be laid out; and,
        /// writing, ErrorCode::IoError.
        [[nodiscard]] Result<std::vector<std::uint8_t>> pdfData(const Environment& environment) const;
        /// Write pdfData() atomically to `outPath`.
        [[nodiscard]] Result<void> exportPdf(const std::filesystem::path& outPath, const Environment& environment) const;
        /// @}

        /// @name Jobs
        ///
        /// Jobs derive results from the project's top-level sheets and those below
        /// them in the background, as a Board's do (see Board's `jobs` section).  Each
        /// runs on a snapshot: a copy of this schematic, the other sheets'
        /// documents as the cache holds them, and the standard inputs.
        ///
        ///     schematic.setStandardInputs(environment);
        ///     Result<std::shared_ptr<const schematic::Connectivity>> nets = schematic.runJob<schematic::JobKind::Connectivity>();
        ///
        /// A result is current for this schematic's content, the standard inputs,
        /// and the documents of the hierarchy as it was last walked: each commit
        /// while a job is asked for walks it again through the inputs' cache, and
        /// a sheet read afresh (or a sheet added or removed) makes results stale.
        /// @{

        /// What jobs make their results under: a copy of `environment` (its
        /// schematic replaced by this one) and its project.  Until set, a
        /// default environment with no project.  Setting what is already set
        /// changes nothing, unless the environment has `textResolvers`, which
        /// cannot be compared.
        void setStandardInputs(const Environment& environment);

        /// Starts job `Kind` in the background, unless its result is already
        /// current (jobCurrent()).  Jobs it depends on run first if theirs are
        /// not, each starting the next, so nothing more need be called for it to
        /// finish.  Returns what to ask for its result by, which waitForJobs()
        /// makes it unnecessary to keep.
        template <schematic::JobKind Kind>
        schematic::JobToken<Kind> startJob() {
            return schematic::JobToken<Kind>(startJobOf(Kind));
        }

#if QICAD_EVENT_LOOP != QICAD_EVENT_LOOP_NONE
        /// As startJob(), then has the event loop of the thread calling this, which
        /// must be the schematic's, call `continuation` with what the job gives:
        ///
        ///     schematic.startJob<schematic::JobKind::ElectricalRules>([](Result<std::shared_ptr<const erc::Report>> report) { ... });
        ///
        /// It is called once, and never before this returns, with the result for
        /// the schematic as it then stands: an edit meanwhile has the job run again
        /// first.  It may do anything to the schematic, even destroy it, but must not
        /// throw.  It is not called if the schematic is destroyed first, nor by
        /// waitForJobs(), nor if the thread runs no event loop.  A copy of the schematic
        /// does not take it; moving the schematic does.
        template <schematic::JobKind Kind>
        schematic::JobToken<Kind> startJob(std::function<void(schematic::JobOutcome<Kind>)> continuation) {
            const auto token = startJob<Kind>();
            if (continuation) {
                whenFinished([token, continuation = std::move(continuation)](Schematic& document) mutable -> std::function<void()> {
                    auto outcome = document.checkForJob(token);
                    if (!outcome) {
                        return nullptr;
                    }
                    return [continuation = std::move(continuation), outcome = std::move(*outcome)] { continuation(outcome); };
                });
            }
            return token;
        }
#endif

        /// On the schematic's thread: waits for the job `token` is for, and those it
        /// needs, but no others, and gives its result, or why it failed.  The
        /// result is for the schematic as it now stands: if that has changed since
        /// the job ran, it runs again.  ErrorCode::InvalidArgument if `token` did
        /// not come from this schematic.
        template <schematic::JobKind Kind>
        [[nodiscard]] schematic::JobOutcome<Kind> waitForJob(const schematic::JobToken<Kind>& token) {
            if (auto finished = jobFinished(Kind, token._jobs, true); !finished) {
                return std::unexpected(std::move(finished.error()));
            }
            return jobOutcome<Kind>();
        }

        /// As waitForJob(), but without waiting: none if the job has yet to
        /// finish.  It need not be called for the job to go on; but a job that an
        /// edit has overtaken only runs again, on a new copy of the schematic, from
        /// this or another call to do with jobs.
        template <schematic::JobKind Kind>
        [[nodiscard]] std::optional<schematic::JobOutcome<Kind>> checkForJob(const schematic::JobToken<Kind>& token) {
            const auto finished = jobFinished(Kind, token._jobs, false);
            if (!finished) {
                return std::unexpected(finished.error());
            }
            return *finished ? std::optional(jobOutcome<Kind>()) : std::nullopt;
        }

        /// Starts job `Kind` and waits for it: waitForJob(startJob<Kind>()).
        template <schematic::JobKind Kind>
        [[nodiscard]] schematic::JobOutcome<Kind> runJob() {
            return waitForJob(startJob<Kind>());
        }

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
        /// @}

        /// @name Checking electrical rules
        ///
        /// A check looks at the project's top-level sheets and those below them as
        /// they stand, under an erc::RuleSet (see ElectricalRules.hpp), and says what
        /// breaks it, as `docs/Electrical Rule Checking.md` describes.  As for a
        /// board's design rules, there are two ways to ask:
        ///
        ///     // The authoritative list, for the standard inputs:
        ///     schematic.setStandardInputs(environment);
        ///     Result<std::shared_ptr<const erc::Report>> report = schematic.runJob<schematic::JobKind::ElectricalRules>();
        ///
        ///     // Under any rules, its report arriving on another thread:
        ///     schematic.checkElectricalRules(environment, [](Result<erc::Report> report) { ... });
        ///
        /// The hierarchy is walked, and its sheets read, on the calling thread; the
        /// rest is done on another.  Checks are made on the stored geometry: nothing
        /// is cleaned up first.  simulation_model_issue, which needs simulation
        /// models, is listed in Report::skipped; so are the checks needing symbol
        /// libraries (lib_symbol_issues, lib_symbol_mismatch and the variant
        /// checks) when the environment has none (Environment::symbolLibraries),
        /// and those needing footprint libraries (footprint_link_issues,
        /// pin_map_bad_pad, pin_map_unmapped_pin) when it has none of those
        /// (Environment::footprintLibraries).
        ///
        /// Our conventions, where the documents leave a choice open:
        ///
        ///  * A check at Ignore is run, its findings marked so, so that a report can
        ///    show them; the documents run none.  The pin matrix and the assertions
        ///    are the exceptions: an ignored matrix entry is set aside before pairs
        ///    are chosen, and with unresolved_variable ignored no assertion is
        ///    looked for.
        ///  * The pin-map definition checks, whose markers name no sheet instance
        ///    (pin_map_bad_pad among them), run on the first use of each document
        ///    only.
        ///  * footprint_link_issues' preliminary parse of a footprint ID never
        ///    fails (it repairs what it would object to), so its "not a valid
        ///    footprint identifier" message is never given.  A library whose
        ///    location has no directory, whose variables have no value or whose
        ///    backend is not KiCad's is one the configuration does not include;
        ///    a footprint with no file in it is not found.  One whose file exists
        ///    but cannot be read passes footprint_link_issues (KiCad's check only
        ///    asks whether the file exists) and is skipped by the pad checks.
        ///  * A violation's items are described in our own words (erc::describe()),
        ///    in reports too, not in KiCad's.
        /// @{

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
        /// @}

        /// @name Upgrading
        ///
        /// An older root schematic holds the references of every symbol of its
        /// project (before format 20221002) and the page numbers of every sheet
        /// (before 20221110), which the current format has in the files those are in.
        /// Reading one moves those of the root sheet itself; the others need the
        /// files below it, and until they are moved the root cannot be written:
        ///
        ///     Result<std::vector<schematic::ChangedSheet>> sheets = schematic.upgradeInstances(environment);
        ///     for (const schematic::ChangedSheet& sheet : *sheets) {
        ///         sheet.schematic->write(sheet.path);
        ///     }
        ///     schematic.write("root.kicad_sch");
        ///
        /// This schematic is changed and the other sheets' documents are copied as
        /// for annotate(), and nothing is written.
        /// @{

        /// Moves the references, values, footprints and page numbers an older root
        /// holds for its project to the symbols and sheets they are for, under the
        /// project named by the stem of `environment.projectPath`.  Returns the
        /// other documents changed; none, having done nothing, if it holds none.
        /// Fails, with nothing changed, if there is no project path, a sheet cannot
        /// be read, or one of them is for nothing in the hierarchy; and with
        /// ErrorCode::ConversionRefused if a symbol on a sheet used more than once
        /// has a different value or footprint in each, as it now has but one.
        [[nodiscard]] Result<std::vector<schematic::ChangedSheet>> upgradeInstances(const Environment& environment);
        /// @}

        /// @name Annotating
        ///
        /// Gives the placed symbols of the project this schematic is a top-level
        /// sheet of their reference designators, or clears them, as
        /// `docs/Schematic Annotation.md` describes:
        ///
        ///     Result<schematic::AnnotationReport> report = schematic.annotate(environment);
        ///     for (const schematic::ChangedSheet& sheet : report->sheets) {
        ///         sheet.schematic->write(sheet.path);
        ///     }
        ///     schematic.write("root.kicad_sch");
        ///
        /// The project's top-level sheets and those below them are all read (see
        /// "top-level sheets"), so that no reference is given twice.
        ///
        /// This schematic is changed by one transaction (none if nothing in it
        /// changes).  The other sheets' documents are shared and not changed:
        /// each that would be is copied, the copy changed by one transaction of
        /// its own, returned in the report and put in
        /// `environment.schematicCache`, so the hierarchy then read shows it.
        /// Undoing this schematic's change leaves those as they are.  Nothing is
        /// written, the project's settings included (see
        /// AnnotationReport::usedDesignators).  A sheet that cannot be read fails
        /// either with nothing changed, as the references on it are unknown.
        ///
        /// What may surprise, as the document has it:
        ///
        ///  * A symbol whose definition the schematic does not hold is not
        ///    numbered, and does not keep its number from others.  The check
        ///    afterwards finds any two symbols that share one.
        ///  * `R1?` is given the first number free after `R1`, so may become a
        ///    second `R11`, which that check finds too.
        ///  * Numbers can start below 1, after a negative number or page: 0 is
        ///    given like any other, and a symbol whose turn comes at a negative
        ///    one is left as `R?`.
        ///  * A net chain's ends name the symbols they did by their new
        ///    references.  Expressions in text (`${R1:VALUE}`) are left as written.
        ///  * The symbol's Reference field and own unit are those of its first
        ///    use in page-number order.
        ///
        /// Our own conventions:
        ///
        ///  * Where the project has another UUID for a top-level sheet than its
        ///    file, which then starts the paths references are recorded under,
        ///    there is a warning, as those recorded under the file's are lost.
        ///  * References are recorded under the project named by the stem of
        ///    `environment.projectPath` (else where one is already, else under the
        ///    empty name).
        ///  * Of items with one UUID, the first in the order of the files and
        ///    then in its file keeps it.  Groups in the same file follow a UUID
        ///    replaced.  A sheet symbol keeps a repeated one, with a warning,
        ///    though KiCad replaces it, as that would lose the references
        ///    recorded below it.
        ///  * The end of a net chain that does not name just one symbol, by its
        ///    reference and pin, is left with a warning if its reference changed.
        /// @{

        /// Numbers the placed symbols in `options.scope` that have no number,
        /// or with `options.reset` all of them.  Fails with
        /// ErrorCode::InvalidArgument when the project has no sheet at the
        /// scope's path, or more than one.
        [[nodiscard]] Result<schematic::AnnotationReport> annotate(const Environment& environment, const schematic::AnnotationOptions& options = {});

        /// Replaces the number of every reference in `scope` with `?`, those
        /// starting with `#` included.  Fails as annotate() does.
        [[nodiscard]] Result<schematic::AnnotationReport> clearAnnotation(const Environment& environment, const schematic::AnnotationScope& scope = {});
        /// @}

        /// @name Numbering pages
        ///
        /// Whenever KiCad loads a schematic it numbers the sheets with no page
        /// number, and numbers again those with one that another has (`docs/Schematic
        /// File Format.md`, "Load-time page number repair").  So do plots, ERC,
        /// netlists and annotation here (see detail::repairedPageNumbers()), which,
        /// like KiCad's command line, save none of it.  This does:
        ///
        ///     Result<schematic::PageNumberReport> report = schematic.renumberPages(environment);
        ///     for (const schematic::ChangedSheet& sheet : report->sheets) {
        ///         sheet.schematic->write(sheet.path);
        ///     }
        ///     schematic.write("root.kicad_sch");
        ///
        /// The project's top-level sheets are all read, this schematic is changed and
        /// the other sheets' documents are copied as for annotate(), and nothing is
        /// written.  A top-level sheet's number is recorded in its own file, any
        /// other's in the sheet symbol placing it.
        ///
        /// Numbers that are neither missing nor repeated are left alone, even if they
        /// have gaps or follow no order, so a second time nothing changes.  The
        /// rest are given theirs in page-number order, as for a netlist: repeated
        /// numbers, lowest first, then sheets with none.
        /// @{

        /// Gives each use of a sheet in the project its own page number.  Fails,
        /// with nothing changed, if a sheet cannot be read.
        [[nodiscard]] Result<schematic::PageNumberReport> renumberPages(const Environment& environment);
        /// @}

        /// @name Netlists
        ///
        /// The project's top-level sheets and those below them exported as a
        /// netlist, as `docs/Netlist Export.md` describes it (see
        /// netlist::Format).  They are read through `environment` (its schematic replaced by
        /// this one, its `schematicPath` the root's file and the design's
        /// source); the job's text-variable overrides and the variant exported
        /// (netlist::Options) are applied, and connectivity is derived afresh
        /// under them.  Library URIs come from `environment.symbolLibraries`,
        /// variants' alternate symbols from it too, and footprints' pads, for
        /// mapping pins to pads, from `environment.footprintLibraries`; without
        /// them those parts are left out (no library entries), unchanged (no
        /// alternate fields) or taken as identity (each pin its own pad).
        ///
        /// Its sheets, and their components, are in the order of the sheets'
        /// page numbers across the whole project, missing and repeated ones
        /// replaced as for a plot and equal ones as it has them, so a sheet can be
        /// before the one placing it.  With several top-level sheets, the paths of
        /// each start with its name.
        ///
        /// Annotation (references left unannotated or used twice for one unit)
        /// and duplicate sheet names among siblings are reported as warnings,
        /// and the export goes on.  A sheet that cannot be read fails it.
        ///
        /// Our conventions, where the documents leave a choice open, are
        /// listed in detail::netlistDesign() and the writers.
        /// @{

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

        /// The simulation model of every component in the hierarchy (power
        /// and other virtual symbols left out), by reference in natural
        /// order: what the SPICE netlist (netlist::Format::Spice) writes it
        /// from, its terminals traced to its pins and its subcircuits
        /// expanded.  It is read as netlistFiles() reads it, and nothing is
        /// written but the libraries the schematic embeds.
        ///
        /// A component whose model cannot be made is listed with its error.
        /// The call fails only as netlist() does, when a sheet cannot be read.
        ///
        /// Subcircuits and models are looked for in the component's own
        /// library, then in what else the netlist declares or includes.
        /// Expressions are evaluated as ngspice does, with the departures
        /// listed in detail::SpiceExpander.
        [[nodiscard]] Result<std::vector<simulation::ComponentModel>> simulationModels(const Environment& environment,
                                                                                       const simulation::Options& options = {}) const;

        friend bool operator==(const Schematic&, const Schematic&) = default;
        /// @}

    private:
        friend class detail::Located<Schematic>;

        /// A net this file's labels or power symbols name, before qualification.
        struct SheetNet {
            std::string name;
            /// Named only within its sheet (local and hierarchical labels, local
            /// power symbols).
            bool local = false;
        };

        /// The nets this file names, each once, in order of first use.
        [[nodiscard]] const std::vector<SheetNet>& sheetNets() const;

        /// mapSymbols() of `symbols`, which are to be items of this document.
        Result<std::size_t> _mapSymbols(const SymbolMap& transform, const std::vector<const schematic::SymbolInstanceItem*>& symbols);

        /// Starts job `kind`, returning which document's jobs it is one of.
        std::uint64_t startJobOf(schematic::JobKind kind);

        /// Whether job `kind` has a result, or has failed, for this as it now
        /// stands, starting it if not; and then waiting for it, if `wait`.
        /// ErrorCode::InvalidArgument unless `jobs` is which jobs this one's are.
        [[nodiscard]] Result<bool> jobFinished(schematic::JobKind kind, std::uint64_t jobs, bool wait);

#if QICAD_EVENT_LOOP != QICAD_EVENT_LOOP_NONE
        /// Has this thread's event loop ask `waiting` whether what it waits for
        /// has finished, now and as each job does, and call what it returns.
        void whenFinished(std::function<std::function<void()>(Schematic&)> waiting);
#endif

        /// What job `Kind`, which has finished, gives.
        template <schematic::JobKind Kind>
        [[nodiscard]] schematic::JobOutcome<Kind> jobOutcome() const;

        detail::Cache<std::vector<NetName>> _nets;
        detail::Cache<std::vector<SheetNet>> _sheetNets;
        detail::SchematicJobsHolder _jobs;
    };

    /// @cond
    extern template schematic::JobOutcome<schematic::JobKind::Snapshot> Schematic::jobOutcome<schematic::JobKind::Snapshot>() const;
    extern template schematic::JobOutcome<schematic::JobKind::Connectivity> Schematic::jobOutcome<schematic::JobKind::Connectivity>() const;
    extern template schematic::JobOutcome<schematic::JobKind::ElectricalRules> Schematic::jobOutcome<schematic::JobKind::ElectricalRules>() const;
    /// @endcond

    /// Changes a Schematic within Document::transaction, recording each change.
    /// List operations fail with ErrorCode::InvalidArgument when no element has
    /// the identifier given, or an index is out of range.
    template <>
    class Mutable<Schematic> : public detail::MutableBase<Schematic> {
    public:
        using MutableBase::MutableBase;

        /// Set schematic::Content::version.
        void setVersion(std::int64_t value) { set(&schematic::Content::version, std::move(value)); }

        /// Set schematic::Content::generator.
        void setGenerator(std::optional<Generator> value) { set(&schematic::Content::generator, std::move(value)); }

        /// Set schematic::Content::rootSheetId.
        void setRootSheetId(std::optional<Uuid> value) { set(&schematic::Content::rootSheetId, std::move(value)); }

        /// Set schematic::Content::pageSetup.
        void setPageSetup(std::optional<PageSetup> value) { set(&schematic::Content::pageSetup, std::move(value)); }

        /// Set schematic::Content::titleBlock.
        void setTitleBlock(std::optional<TitleBlock> value) { set(&schematic::Content::titleBlock, std::move(value)); }

        /// Replace all of `librarySymbols`; every element gets a new identifier.
        void setLibrarySymbols(std::vector<schematic::LibraryEntry> value) { set(&schematic::Content::librarySymbols, std::move(value)); }

        /// Replace all of `items`; every element gets a new identifier.
        void setItems(std::vector<schematic::Item> value) { set(&schematic::Content::items, std::move(value)); }

        /// Replace all of `sheetInstances`; every element gets a new identifier.
        void setSheetInstances(std::vector<schematic::SheetInstance> value) { set(&schematic::Content::sheetInstances, std::move(value)); }

        /// Set schematic::Content::embeddedFonts.
        void setEmbeddedFonts(std::optional<bool> value) { set(&schematic::Content::embeddedFonts, std::move(value)); }

        /// Replace all of `embeddedFiles`; every element gets a new identifier.
        void setEmbeddedFiles(std::vector<EmbeddedFileEntry> value) { set(&schematic::Content::embeddedFiles, std::move(value)); }

        /// Replace the members kept from older files.
        void _setLegacy(schematic::Legacy value) { set(&schematic::Content::_legacy, std::move(value)); }

        /// Replace all of `leadingComments`; every element gets a new identifier.
        void setLeadingComments(std::vector<Comment> value) { set(&schematic::Content::leadingComments, std::move(value)); }

        /// Replace all of `trailingComments`; every element gets a new identifier.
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

        /// Remove the element of `librarySymbols` with this identifier.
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

        /// Remove the element of `items` with this identifier.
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

        /// Remove the element of `sheetInstances` with this identifier.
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

        /// Remove the element of `embeddedFiles` with this identifier.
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

        /// Remove the element of `leadingComments` with this identifier.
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

        /// Remove the element of `trailingComments` with this identifier.
        [[nodiscard]] Result<void> removeTrailingComment(ItemId id) { return remove(&schematic::Content::trailingComments, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceTrailingComment(ItemId id, Comment value) {
            return replace(&schematic::Content::trailingComments, id, std::move(value));
        }
    };

    /// A shared Schematic.
    using SchematicPtr = std::shared_ptr<Schematic>;

}  // namespace qicad
