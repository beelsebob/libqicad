// Reading, writing and validating KiCad project (`.kicad_pro`), local state
// (`.kicad_prl`), board (`.kicad_pcb`), footprint (`.kicad_mod`), schematic
// (`.kicad_sch`), symbol library (`.kicad_sym`), custom design-rules
// (`.kicad_dru`), worksheet (`.kicad_wks`), jobset (`.kicad_jobset`) and
// database library (`.kicad_dbl`) documents, footprint (`.pretty`) and symbol
// (`.kicad_symdir`) library directories, design blocks (`.kicad_block`) and
// their libraries, and library tables (`fp-lib-table`, `sym-lib-table`).
//
// Every fallible function returns std::expected<T, kicad::Error>.  The
// single-argument parse/read overloads are strict; the overloads taking
// ReadOptions additionally return the diagnostics collected in lenient mode.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kicad/board.hpp"
#include "kicad/common.hpp"
#include "kicad/customRules.hpp"
#include "kicad/databaseLibrary.hpp"
#include "kicad/designBlock.hpp"
#include "kicad/designBlockLibrary.hpp"
#include "kicad/footprint.hpp"
#include "kicad/footprintLibrary.hpp"
#include "kicad/jobset.hpp"
#include "kicad/libraryTable.hpp"
#include "kicad/localState.hpp"
#include "kicad/project.hpp"
#include "kicad/schematic.hpp"
#include "kicad/symbolLibrary.hpp"
#include "kicad/symbolLibraryDirectory.hpp"
#include "kicad/worksheet.hpp"

namespace kicad {

    // --- .kicad_pro -------------------------------------------------------------

    /// Parse JSON text (comments permitted) into a Project, strictly.
    [[nodiscard]] Result<Project> parseProject(std::string_view text);
    [[nodiscard]] Result<ReadResult<Project>> parseProject(std::string_view text, const ReadOptions& options);

    /// Interpret an already-parsed JSON document as a Project.
    [[nodiscard]] Result<ReadResult<Project>> projectFromJson(const Json& document, const ReadOptions& options = {});

    /// Read a file whose name ends in ".kicad_pro".
    [[nodiscard]] Result<Project> readProject(const std::filesystem::path& path);
    [[nodiscard]] Result<ReadResult<Project>> readProject(const std::filesystem::path& path, const ReadOptions& options);

    /// Build the JSON document for a Project (validated per options).
    [[nodiscard]] Result<Json> projectToJson(const Project& project, const WriteOptions& options = {});

    /// Serialize a Project to standards-compliant JSON text.
    [[nodiscard]] Result<std::string> serializeProject(const Project& project, const WriteOptions& options = {});

    /// Write a Project atomically to a file whose name ends in ".kicad_pro".
    /// `meta.filename` is set to the file name.  An existing file with a newer
    /// schema version is not overwritten unless options allow the downgrade.
    [[nodiscard]] Result<void> writeProject(const std::filesystem::path& path, const Project& project, const WriteOptions& options = {});

    /// Every problem that strict writing would report for this Project (an
    /// empty vector means the project is valid).
    [[nodiscard]] std::vector<Error> validateProject(const Project& project);

    // --- .kicad_prl -------------------------------------------------------------

    [[nodiscard]] Result<LocalState> parseLocalState(std::string_view text);
    [[nodiscard]] Result<ReadResult<LocalState>> parseLocalState(std::string_view text, const ReadOptions& options);
    [[nodiscard]] Result<ReadResult<LocalState>> localStateFromJson(const Json& document, const ReadOptions& options = {});

    /// Read a file whose name ends in ".kicad_prl".
    [[nodiscard]] Result<LocalState> readLocalState(const std::filesystem::path& path);
    [[nodiscard]] Result<ReadResult<LocalState>> readLocalState(const std::filesystem::path& path, const ReadOptions& options);

    [[nodiscard]] Result<Json> localStateToJson(const LocalState& state, const WriteOptions& options = {});
    [[nodiscard]] Result<std::string> serializeLocalState(const LocalState& state, const WriteOptions& options = {});
    [[nodiscard]] Result<void> writeLocalState(const std::filesystem::path& path, const LocalState& state, const WriteOptions& options = {});
    [[nodiscard]] std::vector<Error> validateLocalState(const LocalState& state);

    // --- .kicad_pcb -------------------------------------------------------------
    //
    // Reading accepts format versions up to board::versions::newestReadable and
    // converts older boards.  A newer version fails strictly and is read with a
    // diagnostic in lenient mode.  Writing always declares board::versions::current,
    // with `at` footprint placement; a board (or footprint) read from a newer
    // version is refused unless options allow the downgrade, and a footprint
    // whose placement cannot be expressed that way (a non-unit scale, or content
    // whose frame is unspecified) makes writing fail with
    // ErrorCode::ConversionRefused.  WriteOptions::indent is the S-expression
    // indentation (-1: compact).

    /// Parse board text strictly.
    [[nodiscard]] Result<Board> parseBoard(std::string_view text);
    [[nodiscard]] Result<ReadResult<Board>> parseBoard(std::string_view text, const ReadOptions& options);

    /// Read a file whose name ends in ".kicad_pcb".
    [[nodiscard]] Result<Board> readBoard(const std::filesystem::path& path);
    [[nodiscard]] Result<ReadResult<Board>> readBoard(const std::filesystem::path& path, const ReadOptions& options);

    /// The text of a Board (validated per options).
    [[nodiscard]] Result<std::string> serializeBoard(const Board& board, const WriteOptions& options = {});

    /// Write atomically to a file whose name ends in ".kicad_pcb".  An existing
    /// file with a newer format version is not overwritten unless options allow
    /// the downgrade.
    [[nodiscard]] Result<void> writeBoard(const std::filesystem::path& path, const Board& board, const WriteOptions& options = {});

    /// Every problem strict writing would report for this Board.
    [[nodiscard]] std::vector<Error> validateBoard(const Board& board);

    // --- .kicad_mod -------------------------------------------------------------
    //
    // One footprint-library item.  Reading accepts versions up to
    // board::footprintVersions::newestReadable (a newer one fails strictly and is read with a
    // diagnostic in lenient mode); a missing version is the unversioned legacy
    // baseline.  Content is converted as in a board, selected by the declared
    // version; the legacy `module` root is accepted at any version.  Writing
    // always declares board::footprintVersions::current and, unless
    // WriteOptions::keepBoardInstanceData is set, omits the members that
    // belong to a particular copy on a board (see Footprint).  The members that
    // place a footprint on a board are dropped on read: a footprint file has no
    // placement (see board::FootprintInstance).

    /// Parse footprint text strictly.
    [[nodiscard]] Result<Footprint> parseFootprint(std::string_view text);
    [[nodiscard]] Result<ReadResult<Footprint>> parseFootprint(std::string_view text, const ReadOptions& options);

    /// Read a file whose name ends in ".kicad_mod".
    [[nodiscard]] Result<Footprint> readFootprint(const std::filesystem::path& path);
    [[nodiscard]] Result<ReadResult<Footprint>> readFootprint(const std::filesystem::path& path, const ReadOptions& options);

    [[nodiscard]] Result<std::string> serializeFootprint(const Footprint& file, const WriteOptions& options = {});

    /// Write atomically to a file whose name ends in ".kicad_mod".  An existing
    /// file declaring a newer format version is not overwritten unless options
    /// allow the downgrade.
    [[nodiscard]] Result<void> writeFootprint(const std::filesystem::path& path, const Footprint& file, const WriteOptions& options = {});

    /// Every problem strict writing (with these options' board-instance
    /// setting) would report for this footprint file.
    [[nodiscard]] std::vector<Error> validateFootprint(const Footprint& file, const WriteOptions& options = {});

    // --- footprint library directories (.pretty) ---------------------------------
    //
    // See footprintLibrary.hpp.  Every member is read and written as a
    // standalone .kicad_mod file, with the rules above.  `name` arguments are item
    // names (file-name stems), never paths: a name that is empty, `.`, `..`, or
    // contains a path separator or NUL fails with ErrorCode::InvalidArgument.

    /// Create an empty library directory (and any missing parents).  The name
    /// must end in ".pretty".  An existing directory is accepted as it is.
    [[nodiscard]] Result<void> createFootprintLibrary(const std::filesystem::path& directory);

    /// The members of a library directory, sorted by name, without reading them.
    [[nodiscard]] Result<std::vector<footprintLibrary::Member>> listFootprintLibrary(const std::filesystem::path& directory);

    /// Read every member.  Strictly, the first member that cannot be read fails
    /// the whole read, with an error naming it.  In lenient mode reading is
    /// best-effort: such members are reported in FootprintLibrary::failures,
    /// and the diagnostics hold those of the members read (each naming its
    /// file) plus a DuplicateEntry portability warning for every group of member
    /// names that differ only in the case of ASCII letters (valid, distinct
    /// items that cannot coexist on a case-insensitive filesystem).
    [[nodiscard]] Result<FootprintLibrary> readFootprintLibrary(const std::filesystem::path& directory);
    [[nodiscard]] Result<ReadResult<FootprintLibrary>> readFootprintLibrary(const std::filesystem::path& directory, const ReadOptions& options);

    /// Read the item named exactly `name` (case-sensitively).  A missing item is
    /// an ErrorCode::IoError.
    [[nodiscard]] Result<Footprint> readFootprintLibraryItem(const std::filesystem::path& directory, std::string_view name);
    [[nodiscard]] Result<ReadResult<Footprint>> readFootprintLibraryItem(const std::filesystem::path& directory, std::string_view name,
                                                                         const ReadOptions& options);

    /// Write one item atomically to `directory/name.kicad_mod`, leaving every
    /// other file in the directory alone.  The directory must exist.  The item
    /// is written in library context: its record is named `name` (whatever
    /// `file.libId()` holds) and board-instance members are omitted,
    /// so WriteOptions::keepBoardInstanceData must not be set.  `name` must be
    /// portable (isPortableFootprintItemName; ErrorCode::InvalidFileName
    /// otherwise).  When the host filesystem resolves `name.kicad_mod` to the file
    /// of a member with another name (as a case-insensitive one does for a name
    /// differing only by case), writing fails with ErrorCode::DuplicateEntry
    /// rather than replace that member.  As for writeFootprint, an existing member declaring a
    /// newer format version is not overwritten unless options allow the
    /// downgrade.
    [[nodiscard]] Result<void> writeFootprintLibraryItem(const std::filesystem::path& directory, std::string_view name, const Footprint& file,
                                                         const WriteOptions& options = {});

    /// Delete one item's member file, found as by readFootprintLibraryItem.
    [[nodiscard]] Result<void> deleteFootprintLibraryItem(const std::filesystem::path& directory, std::string_view name);

    /// Delete a library directory with its members.  Unless
    /// `removeNonMembers` is set, a directory that also holds anything other
    /// than member files (subdirectories, other files, links to either) is left
    /// untouched and the call fails with ErrorCode::InvalidArgument listing them.
    [[nodiscard]] Result<void> deleteFootprintLibrary(const std::filesystem::path& directory, bool removeNonMembers = false);

    // --- .kicad_sch -------------------------------------------------------------
    //
    // As for boards: versions up to schematic::versions::current are read (older ones
    // converted where the specification defines a conversion), a newer version
    // fails strictly and is read with a diagnostic in lenient mode, and writing
    // always declares schematic::versions::current.

    [[nodiscard]] Result<Schematic> parseSchematic(std::string_view text);
    [[nodiscard]] Result<ReadResult<Schematic>> parseSchematic(std::string_view text, const ReadOptions& options);

    /// Read a file whose name ends in ".kicad_sch".
    [[nodiscard]] Result<Schematic> readSchematic(const std::filesystem::path& path);
    [[nodiscard]] Result<ReadResult<Schematic>> readSchematic(const std::filesystem::path& path, const ReadOptions& options);

    [[nodiscard]] Result<std::string> serializeSchematic(const Schematic& schematic, const WriteOptions& options = {});

    /// Write atomically to a file whose name ends in ".kicad_sch".
    [[nodiscard]] Result<void> writeSchematic(const std::filesystem::path& path, const Schematic& schematic, const WriteOptions& options = {});

    /// Every problem strict writing would report for this Schematic.
    [[nodiscard]] std::vector<Error> validateSchematic(const Schematic& schematic);

    // --- .kicad_sym -------------------------------------------------------------
    //
    // Versions up to symbolLibrary::versions::current are read, older ones converted where
    // the specification defines a conversion (conversions it requires but does
    // not define are recorded in SymbolLibrary::upgradeBlockers, which make
    // writing fail).  A newer version fails strictly and is read with a
    // diagnostic in lenient mode.  Writing always declares symbolLibrary::versions::current.

    [[nodiscard]] Result<SymbolLibrary> parseSymbolLibrary(std::string_view text);
    [[nodiscard]] Result<ReadResult<SymbolLibrary>> parseSymbolLibrary(std::string_view text, const ReadOptions& options);

    /// Read a file whose name ends in ".kicad_sym".
    [[nodiscard]] Result<SymbolLibrary> readSymbolLibrary(const std::filesystem::path& path);
    [[nodiscard]] Result<ReadResult<SymbolLibrary>> readSymbolLibrary(const std::filesystem::path& path, const ReadOptions& options);

    [[nodiscard]] Result<std::string> serializeSymbolLibrary(const SymbolLibrary& library, const WriteOptions& options = {});

    /// Write atomically to a file whose name ends in ".kicad_sym".  An existing
    /// file declaring a newer format version is not overwritten unless options
    /// allow the downgrade.
    [[nodiscard]] Result<void> writeSymbolLibrary(const std::filesystem::path& path, const SymbolLibrary& library, const WriteOptions& options = {});

    /// Every problem strict writing would report for this SymbolLibrary.
    [[nodiscard]] std::vector<Error> validateSymbolLibrary(const SymbolLibrary& library);

    // --- symbol library directories (.kicad_symdir) -------------------------------
    //
    // See symbolLibraryDirectory.hpp.  Every member is read and written as a
    // complete .kicad_sym file with the rules above, except that a derived
    // symbol's parent is looked up in the whole library rather than in its
    // member.  Across the library, every parent must be defined, a parent in
    // the same member must precede the symbols extending it, inheritance must
    // not form a cycle, and a symbol name must be defined in one member only:
    // strict reading and writing fail on the first violation (DuplicateEntry for
    // duplicates, InvalidValue otherwise), lenient reading reports each one as a
    // diagnostic, and lenient writing does not check them.

    /// Create an empty library directory (and any missing parents).  The name
    /// must end in ".kicad_symdir".  An existing directory is accepted as it is.
    [[nodiscard]] Result<void> createSymbolLibraryDirectory(const std::filesystem::path& directory);

    /// The member files of a library directory, sorted by file name, without
    /// reading them.
    [[nodiscard]] Result<std::vector<symbolLibraryDirectory::MemberFile>> listSymbolLibraryDirectory(const std::filesystem::path& directory);

    /// Read every member and check the library as a whole.  Strictly, the first
    /// member that cannot be read fails the whole read, with an error naming it.
    /// In lenient mode reading is best-effort: such members are reported in
    /// SymbolLibraryDirectory::failures (and their symbols are missing, so
    /// symbols extending them are reported as unresolved), and the diagnostics
    /// hold those of the members read, each naming its file, followed by the
    /// library-wide ones.  An empty directory is an empty library.
    [[nodiscard]] Result<SymbolLibraryDirectory> readSymbolLibraryDirectory(const std::filesystem::path& directory);
    [[nodiscard]] Result<ReadResult<SymbolLibraryDirectory>> readSymbolLibraryDirectory(const std::filesystem::path& directory, const ReadOptions& options);

    /// Save a library into an existing directory.  Each member is written
    /// atomically as a complete document under its file name, except one that
    /// is unchanged since it was read from that very file
    /// (symbolLibraryDirectory::Member::unchangedIn), whose file is left as it is; the
    /// files of `library.removedMembers` are then deleted.  Nothing else is changed: the
    /// files of `library.failures` are left as they are, and so are member files
    /// the model does not know about and non-member files.  Member file names
    /// (and removed ones) must end in ".kicad_sym" and name a file directly in
    /// the directory (ErrorCode::InvalidFileName); member names must be unique
    /// among members and failures, and a failure's file must not be removed
    /// (ErrorCode::DuplicateEntry).  A member whose file the host filesystem
    /// resolves to that of another existing or written member (as a
    /// case-insensitive one does for names differing only by case) fails with
    /// ErrorCode::DuplicateEntry rather than replace it.  A removed member's
    /// file that cannot be read, or that holds anything but symbols and comments
    /// (unknown forms, symbols kept verbatim), is not deleted: the save fails
    /// with ErrorCode::InvalidArgument.  All of this is checked, every member to
    /// write is serialized, and every existing file it would replace is checked
    /// for a newer format version (refused unless options allow the downgrade),
    /// before any file is changed.  The library-wide checks cover every member,
    /// written or not.  The model is not updated: a member written once is
    /// written again by the next save unless the directory is read afresh.
    [[nodiscard]] Result<void> writeSymbolLibraryDirectory(const std::filesystem::path& directory, const SymbolLibraryDirectory& library,
                                                           const WriteOptions& options = {});

    /// A member's document as writeSymbolLibraryDirectory writes it.  As
    /// serializeSymbolLibrary, except that a derived symbol's parent need not
    /// be in the member: check the whole library with
    /// validateSymbolLibraryDirectory.
    [[nodiscard]] Result<std::string> serializeSymbolLibraryMember(const SymbolLibrary& member, const WriteOptions& options = {});

    /// Every problem strict writing would report for this library: each
    /// member's, prefixed with its file name, then the library-wide ones.
    [[nodiscard]] std::vector<Error> validateSymbolLibraryDirectory(const SymbolLibraryDirectory& library);

    /// The library as one packed document: every member's entries, in member
    /// order and within it in file order, except that a derived symbol is moved
    /// after its parent when that is in a later member.  Members' comments
    /// outside the root are kept outside it, and the version is the newest any
    /// member was read from (so writing a library read from a newer format still
    /// needs the downgrade allowed).  Refused, with ErrorCode::ConversionRefused,
    /// when a member could not be read; and with the error strict reading gives
    /// when the library has a library-wide violation, since a packed document
    /// cannot hold duplicate, unresolved or cyclic definitions faithfully.
    [[nodiscard]] Result<SymbolLibrary> packSymbolLibraryDirectory(const SymbolLibraryDirectory& library);

    /// A packed library split into members, one per symbol, named with
    /// symbolLibraryMemberFileName.  Comments and kept material between
    /// symbols go with the symbol that follows them (after the last symbol, with
    /// that one), comments outside the root with the first and last members, and
    /// the version and upgrade blockers with every member.  Refused, with
    /// ErrorCode::DuplicateEntry, when two symbols map to the same file name,
    /// and with ErrorCode::ConversionRefused when the library holds kept
    /// material but no symbol to store it with.
    [[nodiscard]] Result<SymbolLibraryDirectory> unpackSymbolLibrary(const SymbolLibrary& library);

    // --- library tables (fp-lib-table, sym-lib-table) ---------------------------------
    //
    // See libraryTable.hpp.  The kind is always given by the caller: a table
    // whose root record is that of the other kind is refused (InvalidValue).
    // Reading is lexically strict in both modes: malformed text, a misplaced or
    // repeated version, an unknown top-level list or row member, and a row with
    // no members fail (InvalidSyntax), since the format has no opaque extensions.
    // A repeated row property is accepted and the last one is used.  Strict
    // reading also refuses a row without name, type or uri
    // (MissingRequiredField) and a nickname defined twice (DuplicateEntry);
    // lenient reading keeps such rows and reports them as diagnostics.
    //
    // Writing produces the canonical form: the applicable root, `(version 7)`,
    // one row per line with name, type, uri, options and descr (all quoted) in
    // that order, then `(disabled)` and `(hidden)` when set; footprint types
    // `KiCad` and `Table` in their canonical spelling (other types as spelled);
    // backslashes in URIs written as forward slashes; rows in model order.
    // Strict writing refuses what strict reading refuses and a nickname that is
    // not canonical (libraryTable::isCanonicalNickname); lenient writing omits a
    // missing property.  A table read from (or a file declaring) a version newer
    // than libraryTable::versions::current is refused unless options allow the
    // downgrade.  WriteOptions::indent does not apply.

    [[nodiscard]] Result<LibraryTable> parseLibraryTable(std::string_view text, libraryTable::Kind kind);
    [[nodiscard]] Result<ReadResult<LibraryTable>> parseLibraryTable(std::string_view text, libraryTable::Kind kind, const ReadOptions& options);

    /// Read a library table file.  Any file name is accepted (a nested table
    /// may have any name); see libraryTable::kindOf for the conventional ones.
    [[nodiscard]] Result<LibraryTable> readLibraryTable(const std::filesystem::path& path, libraryTable::Kind kind);
    [[nodiscard]] Result<ReadResult<LibraryTable>> readLibraryTable(const std::filesystem::path& path, libraryTable::Kind kind, const ReadOptions& options);

    [[nodiscard]] Result<std::string> serializeLibraryTable(const LibraryTable& table, const WriteOptions& options = {});

    /// Write atomically.  An existing file declaring a newer version is not
    /// overwritten unless options allow the downgrade.
    [[nodiscard]] Result<void> writeLibraryTable(const std::filesystem::path& path, const LibraryTable& table, const WriteOptions& options = {});

    /// Every problem strict writing would report for this table.
    [[nodiscard]] std::vector<Error> validateLibraryTable(const LibraryTable& table);

    /// Combine a global and a project table of one kind (either may be absent)
    /// into the libraries an application sees.  Global rows come first, then
    /// project rows; a project library replaces the global library with the
    /// same nickname, even when it is disabled or unavailable.  A row of type
    /// Table includes the table its URI names (variables expanded, relative to
    /// the including table's directory) in its place, which must be a table of
    /// the same kind: a disabled one contributes nothing, any other all its rows,
    /// disabled ones included (so they mask libraries of the same nickname), and
    /// a hidden one marks them hidden; its own nickname names no library.  Within one scope a nickname appearing again
    /// keeps its first position.  Diagnostics, and errors from a nested table,
    /// name the table file concerned.
    [[nodiscard]] Result<ReadResult<libraryTable::ResolvedLibraries>> resolveLibraryTables(libraryTable::Kind kind,
                                                                                           const std::optional<std::filesystem::path>& globalTable,
                                                                                           const std::optional<std::filesystem::path>& projectTable,
                                                                                           const libraryTable::ResolveOptions& options = {});

    // --- .kicad_dru -------------------------------------------------------------
    //
    // Any declared version is read, and every clause is validated against the
    // vocabulary of customRules::versions::current.  Writing always declares that version;
    // a document read from a newer version is refused unless options allow the
    // downgrade.  In lenient mode an unknown top-level form, and a rule whose
    // name, condition, layer or severity is invalid, are kept verbatim as items;
    // an invalid or unknown clause inside an otherwise valid rule is kept in the
    // rule's `extra`.  Kept material makes strict writing fail.  A rule that uses
    // project text variables is kept unvalidated (customRules::UnexpandedRule) unless
    // ReadOptions::textVariables expands them; error locations then refer to the
    // expanded text.

    [[nodiscard]] Result<CustomRules> parseCustomRules(std::string_view text);
    [[nodiscard]] Result<ReadResult<CustomRules>> parseCustomRules(std::string_view text, const ReadOptions& options);

    /// Read a file whose name ends in ".kicad_dru".
    [[nodiscard]] Result<CustomRules> readCustomRules(const std::filesystem::path& path);
    [[nodiscard]] Result<ReadResult<CustomRules>> readCustomRules(const std::filesystem::path& path, const ReadOptions& options);

    [[nodiscard]] Result<std::string> serializeCustomRules(const CustomRules& rules, const WriteOptions& options = {});

    /// Write atomically to a file whose name ends in ".kicad_dru".  An existing
    /// file declaring a newer version is not overwritten unless options allow
    /// the downgrade.
    [[nodiscard]] Result<void> writeCustomRules(const std::filesystem::path& path, const CustomRules& rules, const WriteOptions& options = {});

    /// Every problem strict writing would report for these rules.
    [[nodiscard]] std::vector<Error> validateCustomRules(const CustomRules& rules);

    // --- .kicad_wks -------------------------------------------------------------
    //
    // See worksheet.hpp.  The roots `kicad_wks`, `drawing_sheet` and (as version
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

    [[nodiscard]] Result<Worksheet> parseWorksheet(std::string_view text);
    [[nodiscard]] Result<ReadResult<Worksheet>> parseWorksheet(std::string_view text, const ReadOptions& options);

    /// Read a file whose name ends in ".kicad_wks".
    [[nodiscard]] Result<Worksheet> readWorksheet(const std::filesystem::path& path);
    [[nodiscard]] Result<ReadResult<Worksheet>> readWorksheet(const std::filesystem::path& path, const ReadOptions& options);

    [[nodiscard]] Result<std::string> serializeWorksheet(const Worksheet& worksheet, const WriteOptions& options = {});

    /// Write atomically to a file whose name ends in ".kicad_wks".  An existing
    /// file declaring a newer format version is not overwritten unless options
    /// allow the downgrade.
    [[nodiscard]] Result<void> writeWorksheet(const std::filesystem::path& path, const Worksheet& worksheet, const WriteOptions& options = {});

    /// Every problem strict writing would report for this worksheet.
    [[nodiscard]] std::vector<Error> validateWorksheet(const Worksheet& worksheet);

    // --- .kicad_jobset ----------------------------------------------------------
    //
    // See jobset.hpp.  The text must be plain JSON (no comments).  `meta.version`
    // must be a positive integer; a version newer than jobset::versions::current
    // fails strictly and is read with a diagnostic in lenient mode.  Strict
    // reading also refuses a missing meta, jobs or outputs member, a job without
    // an id, type or object settings, an output without a type or object
    // settings, an output of a type other than "folder" or "archive", an `only`
    // that is not an array of strings, a settings output_path or archive format
    // that is present but not a string, and a job or output id used twice
    // (DuplicateEntry).  It accepts a missing `only` (empty), output path and
    // archive format ("zip"), non-canonical and empty ids and types, and `only`
    // entries naming no job.  Job settings are never inspected.  Lenient reading
    // keeps an uninterpretable job or output record verbatim (jobset::KeptRecord),
    // with a diagnostic.  An output without an id (older development files) is
    // given a fresh one in both modes.
    //
    // Writing produces meta.version jobset::versions::current, every job and
    // output in model order with id, type, description (empty when none) and
    // settings, and each output's `only`; job settings and kept records are
    // written verbatim.  Strict writing refuses what strict reading refuses, a job
    // or output id that is not canonical (isCanonicalUuid; never re-spelled), an
    // empty job type, a missing or empty output path, a format on a folder, and a
    // job id listed twice in one output's `only`.  A jobset read from (or a file
    // declaring) a newer version is refused unless options allow the downgrade.

    [[nodiscard]] Result<Jobset> parseJobset(std::string_view text);
    [[nodiscard]] Result<ReadResult<Jobset>> parseJobset(std::string_view text, const ReadOptions& options);
    [[nodiscard]] Result<ReadResult<Jobset>> jobsetFromJson(const Json& document, const ReadOptions& options = {});

    /// Read a file whose name ends in ".kicad_jobset".
    [[nodiscard]] Result<Jobset> readJobset(const std::filesystem::path& path);
    [[nodiscard]] Result<ReadResult<Jobset>> readJobset(const std::filesystem::path& path, const ReadOptions& options);

    [[nodiscard]] Result<Json> jobsetToJson(const Jobset& jobset, const WriteOptions& options = {});
    [[nodiscard]] Result<std::string> serializeJobset(const Jobset& jobset, const WriteOptions& options = {});

    /// Write atomically to a file whose name ends in ".kicad_jobset".  An existing
    /// file declaring a newer schema version is not overwritten unless options
    /// allow the downgrade.
    [[nodiscard]] Result<void> writeJobset(const std::filesystem::path& path, const Jobset& jobset, const WriteOptions& options = {});

    /// Every problem strict writing would report for this jobset.
    [[nodiscard]] std::vector<Error> validateJobset(const Jobset& jobset);

    // --- .kicad_dbl -------------------------------------------------------------
    //
    // See databaseLibrary.hpp.  `//` and `/* */` comments are accepted.  Strict
    // reading refuses a root that is not an object, a missing `meta` or
    // `meta.version` (or one that is not a non-negative integer), a `libraries`
    // that is not an array, a table or field entry that is not an object, a known
    // member of the wrong JSON type, and two tables sharing a nonempty name
    // (DuplicateEntry).  Other missing members take their defaults (empty for the
    // members canonical output requires); databaseMappingProblems() reports
    // what must still be filled in before a database is used.  Lenient reading
    // keeps a wrongly typed member in its object's `extra`, keeps duplicate
    // names, and drops a non-object table or field entry, with diagnostics.  A
    // version-0 descriptor is upgraded: its `ki_description` and `ki_fp_filters`
    // field records supply the table properties (the last one wins) and remain
    // ordinary fields.  A newer version is read and marked (isNewerVersion(),
    // and a diagnostic in lenient mode).
    //
    // Writing produces meta.version databaseLibrary::versions::current, every
    // table's required members and its properties and fields, and only the
    // defaulted scalars that are present; tables and fields keep their order, and
    // no comments are written.  Strict writing refuses what strict reading
    // refuses, a `/` in a sub-library name and a negative cache value.  A
    // descriptor read from (or a file declaring) a newer version is refused
    // unless options allow the downgrade, and even then (ConversionRefused) when
    // it holds members this library does not interpret.  The stored password is
    // written unless options omit it.

    [[nodiscard]] Result<DatabaseLibrary> parseDatabaseLibrary(std::string_view text);
    [[nodiscard]] Result<ReadResult<DatabaseLibrary>> parseDatabaseLibrary(std::string_view text, const ReadOptions& options);
    [[nodiscard]] Result<ReadResult<DatabaseLibrary>> databaseLibraryFromJson(const Json& document, const ReadOptions& options = {});

    /// Read a file whose name ends in ".kicad_dbl".
    [[nodiscard]] Result<DatabaseLibrary> readDatabaseLibrary(const std::filesystem::path& path);
    [[nodiscard]] Result<ReadResult<DatabaseLibrary>> readDatabaseLibrary(const std::filesystem::path& path, const ReadOptions& options);

    [[nodiscard]] Result<Json> databaseLibraryToJson(const DatabaseLibrary& library, const WriteOptions& options = {});
    [[nodiscard]] Result<std::string> serializeDatabaseLibrary(const DatabaseLibrary& library, const WriteOptions& options = {});

    /// Write atomically to a file whose name ends in ".kicad_dbl".  An existing
    /// file declaring a newer schema version is not overwritten unless options
    /// allow the downgrade.
    [[nodiscard]] Result<void> writeDatabaseLibrary(const std::filesystem::path& path, const DatabaseLibrary& library, const WriteOptions& options = {});

    /// Every problem strict writing would report for this descriptor.
    [[nodiscard]] std::vector<Error> validateDatabaseLibrary(const DatabaseLibrary& library);

    // --- design blocks (.kicad_block) and their libraries (.kicad_blocks) -----------
    //
    // See designBlock.hpp.  Payloads are read and written exactly as standalone
    // .kicad_sch and .kicad_pcb files (ReadOptions and WriteOptions apply to them
    // as there).
    //
    // Metadata (`NAME.json`) is a UTF-8 JSON object, without comments.  Strict
    // reading refuses text that is not JSON, a root that is not an object,
    // duplicate member names, a `description` or `keywords` that is not a
    // string, and a `fields` that is not an object of strings.  Lenient reading
    // reports each of those it can read past: for a duplicate member name the
    // last value is used, a wrongly typed `description`, `keywords` or `fields`
    // is kept verbatim in `extra`, and a field whose value is not a string is
    // dropped.  Writing
    // always produces `description`, `keywords` and `fields` (in order), then the
    // kept members; strict writing refuses what strict reading refuses, and both
    // modes refuse two fields with the same name (DuplicateEntry).
    //
    // Reading a block strictly fails on an invalid name, anything other than a
    // regular file at a payload or metadata name, a block with neither payload,
    // unreadable metadata, and any payload it is asked to read that cannot be
    // read.  Best-effort (lenient) reading records each of those in
    // designBlockLibrary::Item::problems instead and keeps what could be read; the
    // diagnostics hold those of the parts that were read, each naming its file.

    [[nodiscard]] Result<designBlock::Metadata> parseDesignBlockMetadata(std::string_view text);
    [[nodiscard]] Result<ReadResult<designBlock::Metadata>> parseDesignBlockMetadata(std::string_view text, const ReadOptions& options);
    [[nodiscard]] Result<std::string> serializeDesignBlockMetadata(const designBlock::Metadata& metadata, const WriteOptions& options = {});
    /// Every problem strict writing would report for this metadata.
    [[nodiscard]] std::vector<Error> validateDesignBlockMetadata(const designBlock::Metadata& metadata);

    /// Every problem strict writing would report for this block: its metadata,
    /// its payloads, and a block with neither payload.
    [[nodiscard]] std::vector<Error> validateDesignBlock(const DesignBlock& block);

    /// Read the block directory `blockDirectory`, whose name must end in
    /// ".kicad_block" (ErrorCode::InvalidFileName otherwise).  The block name
    /// comes from the directory name.
    [[nodiscard]] Result<designBlockLibrary::Item> readDesignBlock(const std::filesystem::path& blockDirectory);
    [[nodiscard]] Result<ReadResult<designBlockLibrary::Item>> readDesignBlock(const std::filesystem::path& blockDirectory, const ReadOptions& options,
                                                                               designBlock::Parts parts = {});

    /// Create an empty library directory (and any missing parents).  The name
    /// must end in ".kicad_blocks".  An existing directory is accepted as it is.
    [[nodiscard]] Result<void> createDesignBlockLibrary(const std::filesystem::path& directory);

    /// The blocks of a library directory, sorted by name, without reading them.
    /// Blocks with invalid names are listed too.
    [[nodiscard]] Result<std::vector<designBlockLibrary::Member>> listDesignBlockLibrary(const std::filesystem::path& directory);

    /// Read every block.  Strictly, the first block that cannot be read fails the
    /// whole read, with an error naming it.  In lenient mode reading is
    /// best-effort: a block whose name is invalid is reported in
    /// DesignBlockLibrary::failures, and other problems are recorded on the
    /// block.  In both modes, names that differ only in case or Unicode
    /// normalization are distinct blocks, reported in
    /// DesignBlockLibrary::portabilityWarnings.
    [[nodiscard]] Result<DesignBlockLibrary> readDesignBlockLibrary(const std::filesystem::path& directory);
    [[nodiscard]] Result<ReadResult<DesignBlockLibrary>> readDesignBlockLibrary(const std::filesystem::path& directory, const ReadOptions& options,
                                                                                designBlock::Parts parts = {});

    /// Read the block named exactly `name`.  A missing block is an
    /// ErrorCode::IoError; a name that cannot denote a child directory (empty or
    /// containing a path separator or NUL) is an ErrorCode::InvalidArgument.
    [[nodiscard]] Result<designBlockLibrary::Item> readDesignBlockLibraryItem(const std::filesystem::path& directory, std::string_view name);
    [[nodiscard]] Result<ReadResult<designBlockLibrary::Item>> readDesignBlockLibraryItem(const std::filesystem::path& directory, std::string_view name,
                                                                                          const ReadOptions& options, designBlock::Parts parts = {});

    /// Write a block as `directory/name.kicad_block`, canonically: each present
    /// payload as `name.kicad_sch` / `name.kicad_pcb` and always `name.json`.  The
    /// library directory must exist, and `name` must be writable
    /// (isWritableDesignBlockName; ErrorCode::InvalidFileName otherwise).
    /// Strict writing refuses a block with neither payload, and everything is
    /// validated before anything is written.
    ///
    /// A new block is written into a staging directory beside it and renamed
    /// into place, so it appears complete or not at all.  An existing block is
    /// updated file by file, each file replaced atomically, and a payload file
    /// the new block does not have is removed; any other entry in the block
    /// directory is left alone.  As for writeSchematic and writeBoard, an
    /// existing payload declaring a newer format version is not overwritten (or
    /// removed) unless options allow the downgrade; that is checked before
    /// anything is changed.  When the host filesystem resolves the new directory
    /// name to another block's directory (a case-insensitive one and a name
    /// differing only by case), writing fails with ErrorCode::DuplicateEntry.
    [[nodiscard]] Result<void> writeDesignBlock(const std::filesystem::path& directory, std::string_view name, const DesignBlock& block,
                                                const WriteOptions& options = {});

    /// Delete the block named exactly `name`, found as by
    /// readDesignBlockLibraryItem.  Unless `removeUnrelated` is set, a block
    /// directory that also holds anything other than its payload and metadata
    /// files is left untouched and the call fails with
    /// ErrorCode::InvalidArgument listing those entries.
    [[nodiscard]] Result<void> deleteDesignBlock(const std::filesystem::path& directory, std::string_view name, bool removeUnrelated = false);

}  // namespace kicad
