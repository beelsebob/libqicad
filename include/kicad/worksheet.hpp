// Data model of the KiCad worksheet (drawing sheet) file (`*.kicad_wks`): the
// page border, title-block graphics, text and logos drawn around schematics
// and boards.  It does not define the paper size: the consuming document
// supplies it, and the title-block values its text refers to.
//
// Conventions:
//  * Distances, coordinates, text sizes, margins and widths are millimetres;
//    angles are degrees.  X increases to the right and Y downward.
//  * Items keep their drawing order.  An unknown root child (read leniently)
//    is kept verbatim among the items; an unknown member of a typed item or
//    of the setup is kept in its `extra`.  Kept material is written back
//    as it is by lenient writing and refused by strict writing.
//  * Comments in the source text are not worksheet data: they are dropped
//    when reading and never written.
//  * A member given more than once is compatibility input: the last value
//    wins (font and justification records, and setup records anywhere in the
//    root, are applied in order on top of each other).
//  * Legacy input (the `page_layout` root, read as version 0, and the
//    `drawing_sheet` root) is converted: text older than
//    worksheet::versions::firstVersioned has its paired-tilde overbars and percent
//    substitutions converted, and hexadecimal `pngdata` bitmaps are decoded.
//    Writing always produces the current `kicad_wks` form.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/unrecognized.hpp"
#include "kicad/worksheet/coordinate.hpp"
#include "kicad/worksheet/item.hpp"
#include "kicad/worksheet/itemBase.hpp"
#include "kicad/worksheet/setup.hpp"
#include "kicad/worksheet/shapes.hpp"
#include "kicad/worksheet/text.hpp"
#include "kicad/worksheet/versions.hpp"

namespace kicad {

    /// A whole `.kicad_wks` document.
    class Worksheet {
    public:
        /// An empty worksheet with the default setup.
        Worksheet() = default;

        /// The root it was read from (always written as `kicad_wks`).
        [[nodiscard]] worksheet::Root root() const noexcept { return _root; }

        [[nodiscard]] worksheet::Root& root() noexcept { return _root; }

        void setRoot(worksheet::Root value) noexcept { _root = value; }

        /// The declared version (0 for `page_layout`); always written as
        /// worksheet::versions::current.
        [[nodiscard]] std::int64_t version() const noexcept { return _version; }

        [[nodiscard]] std::int64_t& version() noexcept { return _version; }

        void setVersion(std::int64_t value) noexcept { _version = value; }

        /// The producer recorded in the file read.  A writer must identify
        /// itself, so "kicad_rw" and this library's version are always written.
        [[nodiscard]] const std::optional<std::string>& generator() const noexcept { return _generator; }

        [[nodiscard]] std::optional<std::string>& generator() noexcept { return _generator; }

        void setGenerator(std::optional<std::string> value) { _generator = std::move(value); }

        [[nodiscard]] const std::optional<std::string>& generatorVersion() const noexcept { return _generatorVersion; }

        [[nodiscard]] std::optional<std::string>& generatorVersion() noexcept { return _generatorVersion; }

        void setGeneratorVersion(std::optional<std::string> value) { _generatorVersion = std::move(value); }

        [[nodiscard]] const worksheet::Setup& setup() const noexcept { return _setup; }

        [[nodiscard]] worksheet::Setup& setup() noexcept { return _setup; }

        void setSetup(worksheet::Setup value) { _setup = std::move(value); }

        [[nodiscard]] const std::vector<worksheet::Item>& items() const noexcept { return _items; }

        [[nodiscard]] std::vector<worksheet::Item>& items() noexcept { return _items; }

        void setItems(std::vector<worksheet::Item> value) { _items = std::move(value); }

        // --- reading and writing --------------------------------------------------
        //
        // The roots `kicad_wks`, `drawing_sheet` and (as version
        // 0) `page_layout` are read; versions up to worksheet::versions::current are read and
        // older ones converted.  A newer version, a missing or misplaced version (in
        // the versioned roots), an unknown root child or item member, a malformed
        // number, a quoted or unknown keyword (anchor, page option, justification,
        // font flag), a repeat count outside 1..100, a colour component out of range,
        // a polygon contour of fewer than three points, and missing image data or
        // image data that does not decode completely fail strictly and are reported
        // as diagnostics in lenient mode, which keeps unknown material, clamps the
        // repeat count and keeps undecodable image bytes.  A repeated member is
        // accepted in both modes and the last value wins.
        //
        // Writing produces the canonical form: `kicad_wks` with version
        // worksheet::versions::current, generator "kicad_rw" with this library's version,
        // one setup with all seven members, then the items in order, every text value
        // quoted and bitmaps' image bytes, unchanged, as quoted base64 `(data ...)`
        // chunks.  Strict writing
        // refuses what strict reading refuses, kept material, and an item missing a member the current writer always emits (a line's or
        // rectangle's start or end; a text's, polygon's or bitmap's pos; a bitmap's
        // scale; a polygon's contours).  A worksheet read from (or a file declaring)
        // a newer version is refused unless options allow the downgrade.

        [[nodiscard]] static Result<Worksheet> parse(std::string_view text);
        [[nodiscard]] static Result<ReadResult<Worksheet>> parse(std::string_view text, const ReadOptions& options);

        /// Read a file whose name ends in ".kicad_wks".
        [[nodiscard]] static Result<Worksheet> read(const std::filesystem::path& path);
        [[nodiscard]] static Result<ReadResult<Worksheet>> read(const std::filesystem::path& path, const ReadOptions& options);
        [[nodiscard]] Result<std::string> serialize(const WriteOptions& options = {}) const;

        /// Write atomically to a file whose name ends in ".kicad_wks".  An existing
        /// file declaring a newer format version is not overwritten unless options
        /// allow the downgrade.
        [[nodiscard]] Result<void> write(const std::filesystem::path& path, const WriteOptions& options = {}) const;

        /// Every problem strict writing would report for this worksheet.
        [[nodiscard]] std::vector<Error> validate() const;

        friend bool operator==(const Worksheet&, const Worksheet&) = default;

    private:
        explicit Worksheet(detail::Blank) {}

        worksheet::Root _root = worksheet::Root::KicadWks;
        std::int64_t _version = worksheet::versions::current;
        std::optional<std::string> _generator;
        std::optional<std::string> _generatorVersion;
        worksheet::Setup _setup;
        std::vector<worksheet::Item> _items;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
