/// @file
/// Data model of the KiCad worksheet (drawing sheet) file (`*.kicad_wks`): the
/// page border, title-block graphics, text and logos drawn around schematics
/// and boards.  It does not define the paper size: the consuming document
/// supplies it, and the title-block values its text refers to.
///
/// Conventions:
///  * Distances, coordinates, text sizes, margins and widths are millimetres;
///    angles are degrees.  X increases to the right and Y downward.
///  * Items keep their drawing order.  An unknown root child (read leniently)
///    is kept verbatim among the items; an unknown member of a typed item or
///    of the setup is kept in its `extra`.  Kept material is written back
///    as it is by lenient writing and refused by strict writing.
///  * Comments in the source text are not worksheet data: they are dropped
///    when reading and never written.
///  * A member given more than once is compatibility input: the last value
///    wins (font and justification records, and setup records anywhere in the
///    root, are applied in order on top of each other).
///  * Legacy input (the `page_layout` root, read as version 0, and the
///    `drawing_sheet` root) is converted: text older than
///    worksheet::versions::firstVersioned has its paired-tilde overbars and percent
///    substitutions converted, and hexadecimal `pngdata` bitmaps are decoded.
///    Writing always produces the current `kicad_wks` form.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Document.hpp"
#include "QiCad/Unrecognized.hpp"
#include "QiCad/Worksheet/Coordinate.hpp"
#include "QiCad/Worksheet/Item.hpp"
#include "QiCad/Worksheet/ItemBase.hpp"
#include "QiCad/Worksheet/Setup.hpp"
#include "QiCad/Worksheet/Versions.hpp"

namespace qicad {

    namespace worksheet {

        /// The content of a Worksheet: a plain value, which readers fill and other
        /// documents embed.
        struct Content {
            /// The root it was read from (always written as `kicad_wks`).
            worksheet::Root root = worksheet::Root::KicadWorksheet;
            /// The declared version (0 for `page_layout`); always written as
            /// worksheet::versions::current.
            std::int64_t version = worksheet::versions::current;
            /// The producer recorded in the file read.  A writer must identify
            /// itself, so Generator::currentLibQiCad is always written.
            std::optional<Generator> generator;
            worksheet::Setup setup;              ///< The defaults and the page's margins.
            std::vector<worksheet::Item> items;  ///< What is drawn on the page, in file order.

            friend bool operator==(const Content&, const Content&) = default;
        };

    }  // namespace worksheet

    /// A whole `.kicad_wks` document.
    class Worksheet : public Document<Worksheet, worksheet::Content> {
    public:
        /// A document holding `content`, with no undo history and no file.
        explicit Worksheet(worksheet::Content content) : Document(std::move(content)) {}

        /// An empty worksheet with the default setup.
        /// A new, empty worksheet with the default setup, naming this library as
        /// its generator.
        Worksheet();

        /// Copying is explicit (`Worksheet copy{other};`), so a copy is never made by
        /// accident; copy assignment is deleted.  Moves leave the source valid but
        /// unspecified.
        explicit Worksheet(const Worksheet&) = default;
        Worksheet(Worksheet&&) noexcept = default;
        Worksheet& operator=(const Worksheet&) = delete;
        Worksheet& operator=(Worksheet&&) noexcept = default;
        ~Worksheet() = default;

        /// The root it was read from (always written as `kicad_wks`).
        [[nodiscard]] const worksheet::Root& root() const noexcept { return content().root; }

        /// The declared version (0 for `page_layout`); always written as
        /// worksheet::versions::current.
        [[nodiscard]] std::int64_t version() const noexcept { return content().version; }

        /// The producer recorded in the file read.  A writer must identify
        /// itself, so Generator::currentLibQiCad is always written.
        [[nodiscard]] const std::optional<Generator>& generator() const noexcept { return content().generator; }

        /// See worksheet::Content::setup.
        [[nodiscard]] const worksheet::Setup& setup() const noexcept { return content().setup; }

        /// See worksheet::Content::items.
        [[nodiscard]] const std::vector<worksheet::Item>& items() const noexcept { return content().items; }

        /// The identifier of each element of `items`, by index.
        [[nodiscard]] const std::vector<ItemId>& itemIds() const { return idsOf(&worksheet::Content::items); }

        /// The index in `items` of the element with this identifier, if any.
        [[nodiscard]] std::optional<std::size_t> indexOf(ItemId id) const { return indexIn(&worksheet::Content::items, id); }

        /// The element of `items` with this identifier, or nullptr.
        [[nodiscard]] const worksheet::Item* find(ItemId id) const { return findIn(&worksheet::Content::items, id); }

        /// @name Reading and writing
        ///
        /// The roots `kicad_wks`, `drawing_sheet` and (as version
        /// 0) `page_layout` are read; versions up to worksheet::versions::current are read and
        /// older ones converted.  A newer version, a missing or misplaced version (in
        /// the versioned roots), an unknown root child or item member, a malformed
        /// number, a quoted or unknown keyword (anchor, page option, justification,
        /// font flag), a repeat count outside 1..100, a colour component out of range,
        /// a polygon contour of fewer than three points, and missing image data or
        /// image data that does not decode completely fail strictly and are reported
        /// as diagnostics in lenient mode, which keeps unknown material, clamps the
        /// repeat count and keeps undecodable image bytes.  A repeated member is
        /// accepted in both modes and the last value wins.
        ///
        /// Writing produces the canonical form: `kicad_wks` with version
        /// worksheet::versions::current, generator "qicad" with this library's version,
        /// one setup with all seven members, then the items in order, every text value
        /// quoted and bitmaps' image bytes, unchanged, as quoted base64 `(data ...)`
        /// chunks.  Strict writing
        /// refuses what strict reading refuses, kept material, and an item missing a member the current writer always emits (a line's or
        /// rectangle's start or end; a polygon's or bitmap's pos; a bitmap's
        /// scale; a polygon's contours).  A worksheet read from (or a file declaring)
        /// a newer version is refused unless options allow the downgrade.
        /// @{

        /// Read `text`, a whole file's text, strictly.
        [[nodiscard]] static Result<Worksheet> parse(std::string_view text);
        /// As parse(text), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<Worksheet>> parse(std::string_view text, const ReadOptions& options);

        /// Read a file whose name ends in ".kicad_wks".
        [[nodiscard]] static Result<Worksheet> read(const std::filesystem::path& path);
        /// As read(path), but as `options` says, with the diagnostics of what was read past.
        [[nodiscard]] static Result<ReadResult<Worksheet>> read(const std::filesystem::path& path, const ReadOptions& options);
        /// The text write() writes.
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;

        /// Write atomically to a file whose name ends in ".kicad_wks".  An existing
        /// file declaring a newer format version is not overwritten unless options
        /// allow the downgrade.
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        /// Every problem strict writing would report for this worksheet.
        [[nodiscard]] std::vector<Error> validate() const;

        friend bool operator==(const Worksheet&, const Worksheet&) = default;
        /// @}
    };

    /// Changes a Worksheet within Document::transaction, recording each change.
    /// List operations fail with ErrorCode::InvalidArgument when no element has
    /// the identifier given, or an index is out of range.
    template <>
    class Mutable<Worksheet> : public detail::MutableBase<Worksheet> {
    public:
        using MutableBase::MutableBase;

        /// Set worksheet::Content::root.
        void setRoot(worksheet::Root value) { set(&worksheet::Content::root, std::move(value)); }

        /// Set worksheet::Content::version.
        void setVersion(std::int64_t value) { set(&worksheet::Content::version, std::move(value)); }

        /// Set worksheet::Content::generator.
        void setGenerator(std::optional<Generator> value) { set(&worksheet::Content::generator, std::move(value)); }

        /// Set worksheet::Content::setup.
        void setSetup(worksheet::Setup value) { set(&worksheet::Content::setup, std::move(value)); }

        /// Replace all of `items`; every element gets a new identifier.
        void setItems(std::vector<worksheet::Item> value) { set(&worksheet::Content::items, std::move(value)); }

        /// Append to `items`, returning the new element's identifier.
        ItemId addItem(worksheet::Item value) { return add(&worksheet::Content::items, std::move(value)); }

        /// Insert into `items` before index `index` (at most its size).
        [[nodiscard]] Result<ItemId> insertItem(std::size_t index, worksheet::Item value) {
            return insert(&worksheet::Content::items, index, std::move(value));
        }

        /// Remove the element of `items` with this identifier.
        [[nodiscard]] Result<void> removeItem(ItemId id) { return remove(&worksheet::Content::items, id); }

        /// Replace an element's value; it keeps its identifier and position.
        [[nodiscard]] Result<void> replaceItem(ItemId id, worksheet::Item value) { return replace(&worksheet::Content::items, id, std::move(value)); }
    };

    /// A shared Worksheet.
    using WorksheetPtr = std::shared_ptr<Worksheet>;

}  // namespace qicad
