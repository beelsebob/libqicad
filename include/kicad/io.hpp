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
#include "kicad/custom_rules.hpp"
#include "kicad/database_library.hpp"
#include "kicad/design_block.hpp"
#include "kicad/footprint_library.hpp"
#include "kicad/jobset.hpp"
#include "kicad/library_table.hpp"
#include "kicad/local_state.hpp"
#include "kicad/project.hpp"
#include "kicad/schematic.hpp"
#include "kicad/sexpr.hpp"
#include "kicad/symbol_library.hpp"
#include "kicad/symbol_library_directory.hpp"
#include "kicad/worksheet.hpp"

namespace kicad {

// --- .kicad_pro -------------------------------------------------------------

/// Parse JSON text (comments permitted) into a Project, strictly.
[[nodiscard]] Result<Project> parse_project(std::string_view text);
[[nodiscard]] Result<ReadResult<Project>> parse_project(std::string_view text,
                                                        const ReadOptions& options);

/// Interpret an already-parsed JSON document as a Project.
[[nodiscard]] Result<ReadResult<Project>> project_from_json(const Json& document,
                                                            const ReadOptions& options = {});

/// Read a file whose name ends in ".kicad_pro".
[[nodiscard]] Result<Project> read_project(const std::filesystem::path& path);
[[nodiscard]] Result<ReadResult<Project>> read_project(const std::filesystem::path& path,
                                                       const ReadOptions& options);

/// Build the JSON document for a Project (validated per options).
[[nodiscard]] Result<Json> project_to_json(const Project& project, const WriteOptions& options = {});

/// Serialize a Project to standards-compliant JSON text.
[[nodiscard]] Result<std::string> serialize_project(const Project& project,
                                                    const WriteOptions& options = {});

/// Write a Project atomically to a file whose name ends in ".kicad_pro".
/// `meta.filename` is set to the file name.  An existing file with a newer
/// schema version is not overwritten unless options allow the downgrade.
[[nodiscard]] Result<void> write_project(const std::filesystem::path& path, const Project& project,
                                         const WriteOptions& options = {});

/// Every problem that strict writing would report for this Project (an
/// empty vector means the project is valid).
[[nodiscard]] std::vector<Error> validate_project(const Project& project);

// --- .kicad_prl -------------------------------------------------------------

[[nodiscard]] Result<LocalState> parse_local_state(std::string_view text);
[[nodiscard]] Result<ReadResult<LocalState>> parse_local_state(std::string_view text,
                                                               const ReadOptions& options);
[[nodiscard]] Result<ReadResult<LocalState>> local_state_from_json(const Json& document,
                                                                   const ReadOptions& options = {});

/// Read a file whose name ends in ".kicad_prl".
[[nodiscard]] Result<LocalState> read_local_state(const std::filesystem::path& path);
[[nodiscard]] Result<ReadResult<LocalState>> read_local_state(const std::filesystem::path& path,
                                                              const ReadOptions& options);

[[nodiscard]] Result<Json> local_state_to_json(const LocalState& state,
                                               const WriteOptions& options = {});
[[nodiscard]] Result<std::string> serialize_local_state(const LocalState& state,
                                                        const WriteOptions& options = {});
[[nodiscard]] Result<void> write_local_state(const std::filesystem::path& path,
                                             const LocalState& state,
                                             const WriteOptions& options = {});
[[nodiscard]] std::vector<Error> validate_local_state(const LocalState& state);

// --- .kicad_pcb -------------------------------------------------------------
//
// Reading accepts format versions up to pcb_versions::newest_readable and
// converts older boards.  A newer version fails strictly and is read with a
// diagnostic in lenient mode.  Writing always declares pcb_versions::current,
// with `at` footprint placement; a board (or footprint) read from a newer
// version is refused unless options allow the downgrade, and a footprint
// whose placement cannot be expressed that way (a non-unit scale, or content
// whose frame is unspecified) makes writing fail with
// ErrorCode::ConversionRefused.  WriteOptions::indent is the S-expression
// indentation (-1: compact).

/// Parse board text strictly.
[[nodiscard]] Result<Board> parse_board(std::string_view text);
[[nodiscard]] Result<ReadResult<Board>> parse_board(std::string_view text, const ReadOptions& options);

/// Interpret already-parsed top-level nodes (one `kicad_pcb` list, plus
/// optional comments) as a Board.
[[nodiscard]] Result<ReadResult<Board>> board_from_sexpr(const std::vector<sexpr::Node>& document,
                                                         const ReadOptions& options = {});

/// Read a file whose name ends in ".kicad_pcb".
[[nodiscard]] Result<Board> read_board(const std::filesystem::path& path);
[[nodiscard]] Result<ReadResult<Board>> read_board(const std::filesystem::path& path, const ReadOptions& options);

/// Build the S-expression document for a Board (validated per options).
[[nodiscard]] Result<std::vector<sexpr::Node>> board_to_sexpr(const Board& board, const WriteOptions& options = {});
[[nodiscard]] Result<std::string> serialize_board(const Board& board, const WriteOptions& options = {});

/// Write atomically to a file whose name ends in ".kicad_pcb".  An existing
/// file with a newer format version is not overwritten unless options allow
/// the downgrade.
[[nodiscard]] Result<void> write_board(const std::filesystem::path& path, const Board& board,
                                       const WriteOptions& options = {});

/// Every problem strict writing would report for this Board.
[[nodiscard]] std::vector<Error> validate_board(const Board& board);

// --- .kicad_mod -------------------------------------------------------------
//
// One footprint-library item.  Reading accepts versions up to
// fp_versions::newest_readable (a newer one fails strictly and is read with a
// diagnostic in lenient mode); a missing version is the unversioned legacy
// baseline.  Content is converted as in a board, selected by the declared
// version; the legacy `module` root is accepted at any version.  Writing
// always declares fp_versions::current and, unless
// WriteOptions::keep_board_instance_data is set, omits the members that
// belong to a placed footprint or a particular copy (see FootprintFile).

/// Parse footprint text strictly.
[[nodiscard]] Result<FootprintFile> parse_footprint(std::string_view text);
[[nodiscard]] Result<ReadResult<FootprintFile>> parse_footprint(std::string_view text, const ReadOptions& options);

/// Interpret already-parsed top-level nodes (one `footprint` list, plus
/// optional comments) as a footprint file.
[[nodiscard]] Result<ReadResult<FootprintFile>> footprint_from_sexpr(const std::vector<sexpr::Node>& document,
                                                                   const ReadOptions& options = {});

/// Read a file whose name ends in ".kicad_mod".
[[nodiscard]] Result<FootprintFile> read_footprint(const std::filesystem::path& path);
[[nodiscard]] Result<ReadResult<FootprintFile>> read_footprint(const std::filesystem::path& path,
                                                               const ReadOptions& options);

[[nodiscard]] Result<std::vector<sexpr::Node>> footprint_to_sexpr(const FootprintFile& file,
                                                                  const WriteOptions& options = {});
[[nodiscard]] Result<std::string> serialize_footprint(const FootprintFile& file, const WriteOptions& options = {});

/// Write atomically to a file whose name ends in ".kicad_mod".  An existing
/// file declaring a newer format version is not overwritten unless options
/// allow the downgrade.
[[nodiscard]] Result<void> write_footprint(const std::filesystem::path& path, const FootprintFile& file,
                                           const WriteOptions& options = {});

/// Every problem strict writing (with these options' board-instance
/// setting) would report for this footprint file.
[[nodiscard]] std::vector<Error> validate_footprint(const FootprintFile& file, const WriteOptions& options = {});

// --- footprint library directories (.pretty) ---------------------------------
//
// See footprint_library.hpp.  Every member is read and written as a
// standalone .kicad_mod file, with the rules above.  `name` arguments are item
// names (file-name stems), never paths: a name that is empty, `.`, `..`, or
// contains a path separator or NUL fails with ErrorCode::InvalidArgument.

/// Create an empty library directory (and any missing parents).  The name
/// must end in ".pretty".  An existing directory is accepted as it is.
[[nodiscard]] Result<void> create_footprint_library(const std::filesystem::path& directory);

/// The members of a library directory, sorted by name, without reading them.
[[nodiscard]] Result<std::vector<FootprintLibraryMember>> list_footprint_library(
    const std::filesystem::path& directory);

/// Read every member.  Strictly, the first member that cannot be read fails
/// the whole read, with an error naming it.  In lenient mode reading is
/// best-effort: such members are reported in FootprintLibrary::failures,
/// and the diagnostics hold those of the members read (each naming its
/// file) plus a DuplicateEntry portability warning for every group of member
/// names that differ only in the case of ASCII letters (valid, distinct
/// items that cannot coexist on a case-insensitive filesystem).
[[nodiscard]] Result<FootprintLibrary> read_footprint_library(const std::filesystem::path& directory);
[[nodiscard]] Result<ReadResult<FootprintLibrary>> read_footprint_library(const std::filesystem::path& directory,
                                                                          const ReadOptions& options);

/// Read the item named exactly `name` (case-sensitively).  A missing item is
/// an ErrorCode::IoError.
[[nodiscard]] Result<FootprintFile> read_footprint_library_item(const std::filesystem::path& directory,
                                                               std::string_view name);
[[nodiscard]] Result<ReadResult<FootprintFile>> read_footprint_library_item(const std::filesystem::path& directory,
                                                                           std::string_view name,
                                                                           const ReadOptions& options);

/// Write one item atomically to `directory/name.kicad_mod`, leaving every
/// other file in the directory alone.  The directory must exist.  The item
/// is written in library context: its record is named `name` (whatever
/// `file.footprint.lib_id` holds) and board-instance members are omitted,
/// so WriteOptions::keep_board_instance_data must not be set.  `name` must be
/// portable (is_portable_footprint_item_name; ErrorCode::InvalidFileName
/// otherwise).  When the host filesystem resolves `name.kicad_mod` to the file
/// of a member with another name (as a case-insensitive one does for a name
/// differing only by case), writing fails with ErrorCode::DuplicateEntry
/// rather than replace that member.  As for write_footprint, an existing member declaring a
/// newer format version is not overwritten unless options allow the
/// downgrade.
[[nodiscard]] Result<void> write_footprint_library_item(const std::filesystem::path& directory,
                                                        std::string_view name, const FootprintFile& file,
                                                        const WriteOptions& options = {});

/// Delete one item's member file, found as by read_footprint_library_item.
[[nodiscard]] Result<void> delete_footprint_library_item(const std::filesystem::path& directory,
                                                         std::string_view name);

/// Delete a library directory with its members.  Unless
/// `remove_non_members` is set, a directory that also holds anything other
/// than member files (subdirectories, other files, links to either) is left
/// untouched and the call fails with ErrorCode::InvalidArgument listing them.
[[nodiscard]] Result<void> delete_footprint_library(const std::filesystem::path& directory,
                                                    bool remove_non_members = false);

// --- .kicad_sch -------------------------------------------------------------
//
// As for boards: versions up to sch_versions::current are read (older ones
// converted where the specification defines a conversion), a newer version
// fails strictly and is read with a diagnostic in lenient mode, and writing
// always declares sch_versions::current.

[[nodiscard]] Result<Schematic> parse_schematic(std::string_view text);
[[nodiscard]] Result<ReadResult<Schematic>> parse_schematic(std::string_view text, const ReadOptions& options);
[[nodiscard]] Result<ReadResult<Schematic>> schematic_from_sexpr(const std::vector<sexpr::Node>& document,
                                                                 const ReadOptions& options = {});

/// Read a file whose name ends in ".kicad_sch".
[[nodiscard]] Result<Schematic> read_schematic(const std::filesystem::path& path);
[[nodiscard]] Result<ReadResult<Schematic>> read_schematic(const std::filesystem::path& path,
                                                           const ReadOptions& options);

[[nodiscard]] Result<std::vector<sexpr::Node>> schematic_to_sexpr(const Schematic& schematic,
                                                                  const WriteOptions& options = {});
[[nodiscard]] Result<std::string> serialize_schematic(const Schematic& schematic, const WriteOptions& options = {});

/// Write atomically to a file whose name ends in ".kicad_sch".
[[nodiscard]] Result<void> write_schematic(const std::filesystem::path& path, const Schematic& schematic,
                                           const WriteOptions& options = {});

/// Every problem strict writing would report for this Schematic.
[[nodiscard]] std::vector<Error> validate_schematic(const Schematic& schematic);

// --- .kicad_sym -------------------------------------------------------------
//
// Versions up to sym_versions::current are read, older ones converted where
// the specification defines a conversion (conversions it requires but does
// not define are recorded in SymbolLibrary::upgrade_blockers, which make
// writing fail).  A newer version fails strictly and is read with a
// diagnostic in lenient mode.  Writing always declares sym_versions::current.

[[nodiscard]] Result<SymbolLibrary> parse_symbol_library(std::string_view text);
[[nodiscard]] Result<ReadResult<SymbolLibrary>> parse_symbol_library(std::string_view text,
                                                                     const ReadOptions& options);

/// Interpret already-parsed top-level nodes (one `kicad_symbol_lib` list,
/// plus optional comments) as a symbol library.  Lists without a head are
/// accepted only as the groups of `jumper_pin_groups`.
[[nodiscard]] Result<ReadResult<SymbolLibrary>> symbol_library_from_sexpr(const std::vector<sexpr::Node>& document,
                                                                          const ReadOptions& options = {});

/// Read a file whose name ends in ".kicad_sym".
[[nodiscard]] Result<SymbolLibrary> read_symbol_library(const std::filesystem::path& path);
[[nodiscard]] Result<ReadResult<SymbolLibrary>> read_symbol_library(const std::filesystem::path& path,
                                                                    const ReadOptions& options);

[[nodiscard]] Result<std::vector<sexpr::Node>> symbol_library_to_sexpr(const SymbolLibrary& library,
                                                                       const WriteOptions& options = {});
[[nodiscard]] Result<std::string> serialize_symbol_library(const SymbolLibrary& library,
                                                           const WriteOptions& options = {});

/// Write atomically to a file whose name ends in ".kicad_sym".  An existing
/// file declaring a newer format version is not overwritten unless options
/// allow the downgrade.
[[nodiscard]] Result<void> write_symbol_library(const std::filesystem::path& path, const SymbolLibrary& library,
                                                const WriteOptions& options = {});

/// Every problem strict writing would report for this SymbolLibrary.
[[nodiscard]] std::vector<Error> validate_symbol_library(const SymbolLibrary& library);

// --- symbol library directories (.kicad_symdir) -------------------------------
//
// See symbol_library_directory.hpp.  Every member is read and written as a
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
[[nodiscard]] Result<void> create_symbol_library_directory(const std::filesystem::path& directory);

/// The member files of a library directory, sorted by file name, without
/// reading them.
[[nodiscard]] Result<std::vector<SymbolLibraryMemberFile>> list_symbol_library_directory(
    const std::filesystem::path& directory);

/// Read every member and check the library as a whole.  Strictly, the first
/// member that cannot be read fails the whole read, with an error naming it.
/// In lenient mode reading is best-effort: such members are reported in
/// SymbolLibraryDirectory::failures (and their symbols are missing, so
/// symbols extending them are reported as unresolved), and the diagnostics
/// hold those of the members read, each naming its file, followed by the
/// library-wide ones.  An empty directory is an empty library.
[[nodiscard]] Result<SymbolLibraryDirectory> read_symbol_library_directory(const std::filesystem::path& directory);
[[nodiscard]] Result<ReadResult<SymbolLibraryDirectory>> read_symbol_library_directory(
    const std::filesystem::path& directory, const ReadOptions& options);

/// Save a library into an existing directory.  Each member is written
/// atomically as a complete document under its file name, except one that
/// is unchanged since it was read from that very file
/// (SymbolLibraryMember::unchanged_in), whose file is left as it is; the
/// files of `library.removed_members` are then deleted.  Nothing else is changed: the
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
[[nodiscard]] Result<void> write_symbol_library_directory(const std::filesystem::path& directory,
                                                          const SymbolLibraryDirectory& library,
                                                          const WriteOptions& options = {});

/// A member's document as write_symbol_library_directory writes it.  As
/// serialize_symbol_library, except that a derived symbol's parent need not
/// be in the member: check the whole library with
/// validate_symbol_library_directory.
[[nodiscard]] Result<std::string> serialize_symbol_library_member(const SymbolLibrary& member,
                                                                  const WriteOptions& options = {});

/// Every problem strict writing would report for this library: each
/// member's, prefixed with its file name, then the library-wide ones.
[[nodiscard]] std::vector<Error> validate_symbol_library_directory(const SymbolLibraryDirectory& library);

/// The library as one packed document: every member's entries, in member
/// order and within it in file order, except that a derived symbol is moved
/// after its parent when that is in a later member.  Members' comments
/// outside the root are kept outside it, and the version is the newest any
/// member was read from (so writing a library read from a newer format still
/// needs the downgrade allowed).  Refused, with ErrorCode::ConversionRefused,
/// when a member could not be read; and with the error strict reading gives
/// when the library has a library-wide violation, since a packed document
/// cannot hold duplicate, unresolved or cyclic definitions faithfully.
[[nodiscard]] Result<SymbolLibrary> pack_symbol_library_directory(const SymbolLibraryDirectory& library);

/// A packed library split into members, one per symbol, named with
/// symbol_library_member_file_name.  Comments and kept material between
/// symbols go with the symbol that follows them (after the last symbol, with
/// that one), comments outside the root with the first and last members, and
/// the version and upgrade blockers with every member.  Refused, with
/// ErrorCode::DuplicateEntry, when two symbols map to the same file name,
/// and with ErrorCode::ConversionRefused when the library holds kept
/// material but no symbol to store it with.
[[nodiscard]] Result<SymbolLibraryDirectory> unpack_symbol_library(const SymbolLibrary& library);

// --- library tables (fp-lib-table, sym-lib-table) ---------------------------------
//
// See library_table.hpp.  The kind is always given by the caller: a table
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
// not canonical (is_canonical_library_nickname); lenient writing omits a
// missing property.  A table read from (or a file declaring) a version newer
// than lib_table_versions::current is refused unless options allow the
// downgrade.  WriteOptions::indent does not apply.

[[nodiscard]] Result<LibraryTable> parse_library_table(std::string_view text, LibraryTableKind kind);
[[nodiscard]] Result<ReadResult<LibraryTable>> parse_library_table(std::string_view text, LibraryTableKind kind,
                                                                   const ReadOptions& options);

/// Read a library table file.  Any file name is accepted (a nested table
/// may have any name); see library_table_kind_of for the conventional ones.
[[nodiscard]] Result<LibraryTable> read_library_table(const std::filesystem::path& path, LibraryTableKind kind);
[[nodiscard]] Result<ReadResult<LibraryTable>> read_library_table(const std::filesystem::path& path,
                                                                  LibraryTableKind kind, const ReadOptions& options);

[[nodiscard]] Result<std::string> serialize_library_table(const LibraryTable& table, const WriteOptions& options = {});

/// Write atomically.  An existing file declaring a newer version is not
/// overwritten unless options allow the downgrade.
[[nodiscard]] Result<void> write_library_table(const std::filesystem::path& path, const LibraryTable& table,
                                               const WriteOptions& options = {});

/// Every problem strict writing would report for this table.
[[nodiscard]] std::vector<Error> validate_library_table(const LibraryTable& table);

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
[[nodiscard]] Result<ReadResult<ResolvedLibraries>> resolve_library_tables(
    LibraryTableKind kind, const std::optional<std::filesystem::path>& global_table,
    const std::optional<std::filesystem::path>& project_table, const LibraryTableResolveOptions& options = {});

// --- .kicad_dru -------------------------------------------------------------
//
// Any declared version is read, and every clause is validated against the
// vocabulary of dru_versions::current.  Writing always declares that version;
// a document read from a newer version is refused unless options allow the
// downgrade.  In lenient mode an unknown top-level form, and a rule whose
// name, condition, layer or severity is invalid, are kept verbatim as items;
// an invalid or unknown clause inside an otherwise valid rule is kept in the
// rule's `extra`.  Kept material makes strict writing fail.  A rule that uses
// project text variables is kept unvalidated (DrcUnexpandedRule) unless
// ReadOptions::text_variables expands them; error locations then refer to the
// expanded text.

[[nodiscard]] Result<CustomRules> parse_custom_rules(std::string_view text);
[[nodiscard]] Result<ReadResult<CustomRules>> parse_custom_rules(std::string_view text, const ReadOptions& options);

/// Interpret already-parsed top-level nodes (a version list, rule lists and
/// comments), parsed with every sexpr::ParseOptions member set.  Without the
/// source text, a value written as several tokens is rebuilt with single
/// spaces, and ReadOptions::text_variables is not applied.
[[nodiscard]] Result<ReadResult<CustomRules>> custom_rules_from_sexpr(const std::vector<sexpr::Node>& document,
                                                                      const ReadOptions& options = {});

/// Read a file whose name ends in ".kicad_dru".
[[nodiscard]] Result<CustomRules> read_custom_rules(const std::filesystem::path& path);
[[nodiscard]] Result<ReadResult<CustomRules>> read_custom_rules(const std::filesystem::path& path,
                                                                const ReadOptions& options);

[[nodiscard]] Result<std::vector<sexpr::Node>> custom_rules_to_sexpr(const CustomRules& rules,
                                                                     const WriteOptions& options = {});
[[nodiscard]] Result<std::string> serialize_custom_rules(const CustomRules& rules, const WriteOptions& options = {});

/// Write atomically to a file whose name ends in ".kicad_dru".  An existing
/// file declaring a newer version is not overwritten unless options allow
/// the downgrade.
[[nodiscard]] Result<void> write_custom_rules(const std::filesystem::path& path, const CustomRules& rules,
                                              const WriteOptions& options = {});

/// Every problem strict writing would report for these rules.
[[nodiscard]] std::vector<Error> validate_custom_rules(const CustomRules& rules);

// --- .kicad_wks -------------------------------------------------------------
//
// See worksheet.hpp.  The roots `kicad_wks`, `drawing_sheet` and (as version
// 0) `page_layout` are read; versions up to wks_versions::current are read and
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
// wks_versions::current, generator "kicad_rw" with this library's version,
// one setup with all seven members, then the items in order, every text value
// quoted and bitmaps' image bytes, unchanged, as quoted base64 `(data ...)`
// chunks.  Strict writing
// refuses what strict reading refuses, kept material, and an item missing a member the current writer always emits (a line's or
// rectangle's start or end; a text's, polygon's or bitmap's pos; a bitmap's
// scale; a polygon's contours).  A worksheet read from (or a file declaring)
// a newer version is refused unless options allow the downgrade.

[[nodiscard]] Result<Worksheet> parse_worksheet(std::string_view text);
[[nodiscard]] Result<ReadResult<Worksheet>> parse_worksheet(std::string_view text, const ReadOptions& options);

/// Interpret already-parsed top-level nodes (one root list, plus optional
/// comments, which are ignored) as a worksheet.
[[nodiscard]] Result<ReadResult<Worksheet>> worksheet_from_sexpr(const std::vector<sexpr::Node>& document,
                                                                 const ReadOptions& options = {});

/// Read a file whose name ends in ".kicad_wks".
[[nodiscard]] Result<Worksheet> read_worksheet(const std::filesystem::path& path);
[[nodiscard]] Result<ReadResult<Worksheet>> read_worksheet(const std::filesystem::path& path,
                                                           const ReadOptions& options);

[[nodiscard]] Result<std::vector<sexpr::Node>> worksheet_to_sexpr(const Worksheet& worksheet,
                                                                  const WriteOptions& options = {});
[[nodiscard]] Result<std::string> serialize_worksheet(const Worksheet& worksheet, const WriteOptions& options = {});

/// Write atomically to a file whose name ends in ".kicad_wks".  An existing
/// file declaring a newer format version is not overwritten unless options
/// allow the downgrade.
[[nodiscard]] Result<void> write_worksheet(const std::filesystem::path& path, const Worksheet& worksheet,
                                           const WriteOptions& options = {});

/// Every problem strict writing would report for this worksheet.
[[nodiscard]] std::vector<Error> validate_worksheet(const Worksheet& worksheet);

// --- .kicad_jobset ----------------------------------------------------------
//
// See jobset.hpp.  The text must be plain JSON (no comments).  `meta.version`
// must be a positive integer; a version newer than jobset_versions::current
// fails strictly and is read with a diagnostic in lenient mode.  Strict
// reading also refuses a missing meta, jobs or outputs member, a job without
// an id, type or object settings, an output without a type or object
// settings, an output of a type other than "folder" or "archive", an `only`
// that is not an array of strings, a settings output_path or archive format
// that is present but not a string, and a job or output id used twice
// (DuplicateEntry).  It accepts a missing `only` (empty), output path and
// archive format ("zip"), non-canonical and empty ids and types, and `only`
// entries naming no job.  Job settings are never inspected.  Lenient reading
// keeps an uninterpretable job or output record verbatim (KeptJobsetRecord),
// with a diagnostic.  An output without an id (older development files) is
// given a fresh one in both modes.
//
// Writing produces meta.version jobset_versions::current, every job and
// output in model order with id, type, description (empty when none) and
// settings, and each output's `only`; job settings and kept records are
// written verbatim.  Strict writing refuses what strict reading refuses, a job
// or output id that is not canonical (is_canonical_uuid; never re-spelled), an
// empty job type, a missing or empty output path, a format on a folder, and a
// job id listed twice in one output's `only`.  A jobset read from (or a file
// declaring) a newer version is refused unless options allow the downgrade.

[[nodiscard]] Result<Jobset> parse_jobset(std::string_view text);
[[nodiscard]] Result<ReadResult<Jobset>> parse_jobset(std::string_view text, const ReadOptions& options);
[[nodiscard]] Result<ReadResult<Jobset>> jobset_from_json(const Json& document, const ReadOptions& options = {});

/// Read a file whose name ends in ".kicad_jobset".
[[nodiscard]] Result<Jobset> read_jobset(const std::filesystem::path& path);
[[nodiscard]] Result<ReadResult<Jobset>> read_jobset(const std::filesystem::path& path, const ReadOptions& options);

[[nodiscard]] Result<Json> jobset_to_json(const Jobset& jobset, const WriteOptions& options = {});
[[nodiscard]] Result<std::string> serialize_jobset(const Jobset& jobset, const WriteOptions& options = {});

/// Write atomically to a file whose name ends in ".kicad_jobset".  An existing
/// file declaring a newer schema version is not overwritten unless options
/// allow the downgrade.
[[nodiscard]] Result<void> write_jobset(const std::filesystem::path& path, const Jobset& jobset,
                                        const WriteOptions& options = {});

/// Every problem strict writing would report for this jobset.
[[nodiscard]] std::vector<Error> validate_jobset(const Jobset& jobset);

// --- .kicad_dbl -------------------------------------------------------------
//
// See database_library.hpp.  `//` and `/* */` comments are accepted.  Strict
// reading refuses a root that is not an object, a missing `meta` or
// `meta.version` (or one that is not a non-negative integer), a `libraries`
// that is not an array, a table or field entry that is not an object, a known
// member of the wrong JSON type, and two tables sharing a nonempty name
// (DuplicateEntry).  Other missing members take their defaults (empty for the
// members canonical output requires); database_mapping_problems() reports
// what must still be filled in before a database is used.  Lenient reading
// keeps a wrongly typed member in its object's `extra`, keeps duplicate
// names, and drops a non-object table or field entry, with diagnostics.  A
// version-0 descriptor is upgraded: its `ki_description` and `ki_fp_filters`
// field records supply the table properties (the last one wins) and remain
// ordinary fields.  A newer version is read and marked (is_newer_version(),
// and a diagnostic in lenient mode).
//
// Writing produces meta.version database_library_versions::current, every
// table's required members and its properties and fields, and only the
// defaulted scalars that are present; tables and fields keep their order, and
// no comments are written.  Strict writing refuses what strict reading
// refuses, a `/` in a sub-library name and a negative cache value.  A
// descriptor read from (or a file declaring) a newer version is refused
// unless options allow the downgrade, and even then (ConversionRefused) when
// it holds members this library does not interpret.  The stored password is
// written unless options omit it.

[[nodiscard]] Result<DatabaseLibrary> parse_database_library(std::string_view text);
[[nodiscard]] Result<ReadResult<DatabaseLibrary>> parse_database_library(std::string_view text,
                                                                         const ReadOptions& options);
[[nodiscard]] Result<ReadResult<DatabaseLibrary>> database_library_from_json(const Json& document,
                                                                             const ReadOptions& options = {});

/// Read a file whose name ends in ".kicad_dbl".
[[nodiscard]] Result<DatabaseLibrary> read_database_library(const std::filesystem::path& path);
[[nodiscard]] Result<ReadResult<DatabaseLibrary>> read_database_library(const std::filesystem::path& path,
                                                                        const ReadOptions& options);

[[nodiscard]] Result<Json> database_library_to_json(const DatabaseLibrary& library, const WriteOptions& options = {});
[[nodiscard]] Result<std::string> serialize_database_library(const DatabaseLibrary& library,
                                                             const WriteOptions& options = {});

/// Write atomically to a file whose name ends in ".kicad_dbl".  An existing
/// file declaring a newer schema version is not overwritten unless options
/// allow the downgrade.
[[nodiscard]] Result<void> write_database_library(const std::filesystem::path& path, const DatabaseLibrary& library,
                                                  const WriteOptions& options = {});

/// Every problem strict writing would report for this descriptor.
[[nodiscard]] std::vector<Error> validate_database_library(const DatabaseLibrary& library);

// --- design blocks (.kicad_block) and their libraries (.kicad_blocks) -----------
//
// See design_block.hpp.  Payloads are read and written exactly as standalone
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
// DesignBlockItem::problems instead and keeps what could be read; the
// diagnostics hold those of the parts that were read, each naming its file.

[[nodiscard]] Result<DesignBlockMetadata> parse_design_block_metadata(std::string_view text);
[[nodiscard]] Result<ReadResult<DesignBlockMetadata>> parse_design_block_metadata(std::string_view text,
                                                                                  const ReadOptions& options);
[[nodiscard]] Result<std::string> serialize_design_block_metadata(const DesignBlockMetadata& metadata,
                                                                  const WriteOptions& options = {});
/// Every problem strict writing would report for this metadata.
[[nodiscard]] std::vector<Error> validate_design_block_metadata(const DesignBlockMetadata& metadata);

/// Every problem strict writing would report for this block: its metadata,
/// its payloads, and a block with neither payload.
[[nodiscard]] std::vector<Error> validate_design_block(const DesignBlock& block);

/// Read the block directory `block_directory`, whose name must end in
/// ".kicad_block" (ErrorCode::InvalidFileName otherwise).  The block name
/// comes from the directory name.
[[nodiscard]] Result<DesignBlockItem> read_design_block(const std::filesystem::path& block_directory);
[[nodiscard]] Result<ReadResult<DesignBlockItem>> read_design_block(const std::filesystem::path& block_directory,
                                                                    const ReadOptions& options,
                                                                    DesignBlockParts parts = {});

/// Create an empty library directory (and any missing parents).  The name
/// must end in ".kicad_blocks".  An existing directory is accepted as it is.
[[nodiscard]] Result<void> create_design_block_library(const std::filesystem::path& directory);

/// The blocks of a library directory, sorted by name, without reading them.
/// Blocks with invalid names are listed too.
[[nodiscard]] Result<std::vector<DesignBlockMember>> list_design_block_library(
    const std::filesystem::path& directory);

/// Read every block.  Strictly, the first block that cannot be read fails the
/// whole read, with an error naming it.  In lenient mode reading is
/// best-effort: a block whose name is invalid is reported in
/// DesignBlockLibrary::failures, and other problems are recorded on the
/// block.  In both modes, names that differ only in case or Unicode
/// normalization are distinct blocks, reported in
/// DesignBlockLibrary::portability_warnings.
[[nodiscard]] Result<DesignBlockLibrary> read_design_block_library(const std::filesystem::path& directory);
[[nodiscard]] Result<ReadResult<DesignBlockLibrary>> read_design_block_library(
    const std::filesystem::path& directory, const ReadOptions& options, DesignBlockParts parts = {});

/// Read the block named exactly `name`.  A missing block is an
/// ErrorCode::IoError; a name that cannot denote a child directory (empty or
/// containing a path separator or NUL) is an ErrorCode::InvalidArgument.
[[nodiscard]] Result<DesignBlockItem> read_design_block_library_item(const std::filesystem::path& directory,
                                                                     std::string_view name);
[[nodiscard]] Result<ReadResult<DesignBlockItem>> read_design_block_library_item(
    const std::filesystem::path& directory, std::string_view name, const ReadOptions& options,
    DesignBlockParts parts = {});

/// Write a block as `directory/name.kicad_block`, canonically: each present
/// payload as `name.kicad_sch` / `name.kicad_pcb` and always `name.json`.  The
/// library directory must exist, and `name` must be writable
/// (is_writable_design_block_name; ErrorCode::InvalidFileName otherwise).
/// Strict writing refuses a block with neither payload, and everything is
/// validated before anything is written.
///
/// A new block is written into a staging directory beside it and renamed
/// into place, so it appears complete or not at all.  An existing block is
/// updated file by file, each file replaced atomically, and a payload file
/// the new block does not have is removed; any other entry in the block
/// directory is left alone.  As for write_schematic and write_board, an
/// existing payload declaring a newer format version is not overwritten (or
/// removed) unless options allow the downgrade; that is checked before
/// anything is changed.  When the host filesystem resolves the new directory
/// name to another block's directory (a case-insensitive one and a name
/// differing only by case), writing fails with ErrorCode::DuplicateEntry.
[[nodiscard]] Result<void> write_design_block(const std::filesystem::path& directory, std::string_view name,
                                              const DesignBlock& block, const WriteOptions& options = {});

/// Delete the block named exactly `name`, found as by
/// read_design_block_library_item.  Unless `remove_unrelated` is set, a block
/// directory that also holds anything other than its payload and metadata
/// files is left untouched and the call fails with
/// ErrorCode::InvalidArgument listing those entries.
[[nodiscard]] Result<void> delete_design_block(const std::filesystem::path& directory, std::string_view name,
                                               bool remove_unrelated = false);

} // namespace kicad
