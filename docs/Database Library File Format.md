# KiCad Database Library File Format

## Scope

A `.kicad_dbl` file is a UTF-8 JSON descriptor for a database-backed symbol
library. It does not contain the database or symbols. Instead, it defines an
database connection and maps database tables and columns to KiCad symbols,
footprints, symbol properties, and fields.

The descriptor is normally named in a symbol-library-table entry. One
descriptor can expose several database tables as sub-libraries. The external
database, its ODBC driver, its data-source name, driver-specific connection
string, and credentials are outside this format.

The current schema version is 1. Schema version 0 is accepted as historical
input and is upgraded as described in [Version migration](#version-migration).

Shared terminology for strict reading, lossless preservation, JSON encoding,
versions, and extension data is defined in [KiCad File-Format Conventions](KiCad%20File-Format%20Conventions.md).

## JSON conventions

The file is a JSON object encoded as UTF-8. JSON whitespace and JSON string
escapes have their usual meanings. Readers also accept `//` line comments and
`/* ... */` block comments where JSON whitespace is permitted; canonical
writers emit strict comment-free JSON. Object-member order is not significant;
the `libraries` and each library's `fields` arrays are ordered.

A lossless reader retains unrecognized members at every object level. They are
extension data, not a reason to discard a usable database mapping. A canonical
writer emits the known members below and retains extension members when it can
do so without changing their containing object.

## Root object

The root object has these members:

| Member | Type | Default | Meaning |
| --- | --- | --- | --- |
| `meta` | object | required in canonical output | Metadata, including schema version. |
| `name` | string | `""` | Display name of the database library. |
| `description` | string | `""` | User-facing description. |
| `source` | object | defaults below | Database connection definition. |
| `libraries` | array | `[]` | Ordered table mappings. |
| `cache` | object | defaults below | In-memory table-cache policy. |
| `globally_unique_keys` | boolean | `false` | Whether a row key alone identifies a symbol across all mappings. |

`meta.version` is a required nonnegative integer. Current writers emit `1`.
A missing or mistyped version is a strict-read error, rather than an implicit
version 0 or 1. `meta.filename` is advisory metadata: if present it is a
string containing the descriptor's file name, not an authority for locating or
renaming the file. Other `meta` members are retained as extension data.

The library name used in a library-table entry is independent of root `name`.
The former identifies the descriptor to KiCad; the latter is presentation
text.

## Connection source

`source` is an object with these scalar members:

| Member | Type | Default | Meaning |
| --- | --- | --- | --- |
| `type` | string | `"odbc"` | Connection mechanism. The defined value is `odbc`. |
| `type` | string | `"odbc"` | KiCad 11 source type, one of `odbc`, `sqlite`, `access`. See the [source-specific rules](#kicad-11-source-types). |
| `path` | string | `""` | File path for a native SQLite or Access source. |
| `dsn` | string | `""` | ODBC data-source name. |
| `username` | string | `""` | Login name for a DSN connection. |
| `password` | string | `""` | Password supplied in the descriptor. |
| `connection_string` | string | `""` | Driver-specific ODBC connection string. |
| `timeout_seconds` | integer | `2` | Connection timeout in seconds. |

An implementation uses `connection_string` when it is nonempty; otherwise it
uses the DSN connection data. Both forms may be retained in a file, but a
writer should not invent one from the other. In a connection string, the exact
text `${CWD}` denotes the normalized absolute directory containing the
`.kicad_dbl` file, with no trailing separator. The caller must resolve a
relative descriptor pathname before this substitution.

`password` is sensitive data. A writer should omit it unless the user has
explicitly asked to store it. A KiCad-compatible implementation may obtain a
missing password for a DSN plus username from the host system's credential
store. Credential-store contents are not part of this file and must never be
copied into it merely because the descriptor is saved.

## Cache

`cache` is an object:

| Member | Type | Default | Meaning |
| --- | --- | --- | --- |
| `max_size` | integer | `256` | Maximum number of cached table result sets. |
| `max_age` | integer | `60` | Maximum cached-result age, in seconds. |

Zero has its ordinary integer meaning and is not an omitted value. Negative
cache values are invalid in canonical output. `timeout_seconds` is a signed
integer setting passed to the ODBC layer; this descriptor format does not
impose a range on it. The cache affects performance only, not the library's
symbol identity or mapping.

## Table mappings

Each element of `libraries` is an object that maps one database table to one
sub-library:

| Member | Type | Required in canonical output | Meaning |
| --- | --- | --- | --- |
| `name` | string | yes | Sub-library name. `/` is not permitted in canonical output. |
| `table` | string | yes | Database table name. |
| `key` | string | yes | Column containing the row's unique key. |
| `symbols` | string | yes | Column containing one or more symbol-library identifiers. |
| `footprints` | string | yes | Column containing one or more footprint identifiers. |
| `pins` | string | no | Column containing pin-to-pad mapping JSON. |
| `properties` | object | no | Mappings for intrinsic symbol properties. |
| `fields` | array | no | Ordered mappings for ordinary symbol fields. |

The root descriptor's library nickname and a table `name` identify the
database-derived symbol. With globally unique keys disabled, the sub-library
name, a literal slash (`/`), and the sanitized key are concatenated. With it
enabled, the same sanitized key is used without that prefix. Sanitization is
therefore independent of `globally_unique_keys`. It replaces each of
these characters in the database key with one underscore: `<`, `>`, `"`,
backslash, colon, tab, line feed, and carriage return. All other Unicode
characters, including spaces and slash, remain unchanged. A key must therefore
be unique within its sub-library in the former case and across every mapping
in the latter. Duplicate nonempty table names are a mapping error in strict
validation; a lenient reader retains them but must report their ambiguous
identities.

The value from the `symbols` column is a list of symbol-library identifiers.
The value from `footprints` is a list of footprint identifiers. In both cases,
items are separated by semicolons, tabs, carriage returns, or line feeds.
Empty items are dropped; spaces within an item are not trimmed. The first
footprint is used as the placed symbol's Footprint field; all listed footprints
are available as footprint filters. The column values themselves are database
data, not JSON arrays.

`pins`, when nonempty, names a database column whose value is JSON text. The
current form is an object containing `pin_maps` and `associated_footprints`,
using the pin-map and associated-footprint layouts of the Symbol File Format.
A compatibility reader may also accept the historical flat pin-assignment
array and bind it to every footprint offered by the row. A malformed pin value
affects that row, not the descriptor's JSON syntax.

## Intrinsic property mappings

`properties` maps intrinsic symbol behavior to database column names. Each
present member is a string naming a column in the mapped table:

| Member | Symbol property populated from the column |
| --- | --- |
| `description` | Description |
| `footprint_filters` | Additional footprint filters |
| `keywords` | Keywords |
| `exclude_from_sim` | Exclude from simulation flag |
| `exclude_from_bom` | Exclude from bill of materials flag |
| `exclude_from_board` | Exclude from board/placement flag |

The three `exclude_from_*` columns supply boolean-like database values. A
database value that cannot be interpreted as true or false leaves the
corresponding symbol property unchanged and should be reported for that row.
The strings in `properties` are column names, never literal descriptions,
filters, keywords, or Boolean values.

## Field mappings

Each `fields` entry is an object:

| Member | Type | Default | Meaning |
| --- | --- | --- | --- |
| `column` | string | required in canonical output | Source database column. |
| `name` | string | required in canonical output | Destination KiCad field name. |
| `visible_on_add` | boolean | `false` | Display the field when a symbol is placed. |
| `visible_in_chooser` | boolean | `false` | Show the column by default in the symbol chooser. |
| `show_name` | boolean | `false` | Display the field name as well as its value. |
| `inherit_properties` | boolean | `false` | Keep the cached symbol field's visual properties instead of applying the preceding presentation flags. |

Mappings are applied in `fields` array order. A mapping to `Value` or
`Datasheet` replaces that built-in field's text. A mapping to `Footprint` is
ignored when it names the same column as the table's `footprints` member,
because the table mapping already processes that list. Other mappings create
or update user fields. The order is preserved as field order in the resulting
symbol.

## Version migration

Version 0 used ordinary field mappings named `ki_description` and
`ki_fp_filters` for the Description and footprint-filter roles. When reading
version 0, transfer each matching record's `column` value into, respectively,
`properties.description` and `properties.footprint_filters`. Process the
records in fields-array order: the last matching record wins, including over a
property already present. Preserve every old field record in place. They remain
ordinary field mappings in version-1 output as well as supplying the migrated
intrinsic-property mapping.

Writers emit `meta.version` 1. A reader may structurally accept a later version
and preserve its material, but must mark it as newer than understood. It must
not normalize or rewrite that document as version 1 unless the caller has
explicitly authorized a version downgrade and the writer can prove that doing
so is lossless. For this purpose, lossless means that every semantic JSON
member in the document is defined by version 1, has a version-1 value type,
and can be emitted with the same meaning. Any unrecognized member at the root,
in `meta`, `source`, `cache`, a library mapping, `properties`, or a field
mapping defeats that proof and requires preservation at the newer version.
JSON formatting, member order, and comments need not be retained by a
canonical rewrite; they are not semantic document data. This rule is
intentionally conservative and does not authorize a writer to infer the
meaning of a newer member from its spelling.

## Validation and writing

A strict reader rejects malformed JSON, a non-object root, a `libraries` member
that is not an array, and a table or field entry that is not an object. It also
rejects a present known scalar with the wrong JSON type. Missing known values
receive the defaults listed above so that one incomplete mapping does not
prevent other mappings from being inspected.

Before connecting or producing symbols, validate that every selected mapping
has nonempty `name`, `table`, `key`, `symbols`, and `footprints` values; that
the named columns exist; and that symbol identifiers, footprint identifiers,
and pin-map data are valid for their own formats. These are mapping or
database errors, distinct from descriptor parsing.

A canonical writer emits version 1 and all required table and field members.
It may omit scalar members holding their defaults, and may omit an otherwise
empty `properties` object or `fields` array. It preserves the order of
`libraries` and `fields`, preserves unknown JSON material where possible, and
does not silently serialize a resolved credential-store password into
`source.password`. A password already present in source.password is preserved
unless the caller explicitly asks to remove stored passwords.

## KiCad 11 source types

The document still uses `meta.version: 1`. Under `source`, the optional `type` string selects `odbc`, `sqlite` or `access`. An omitted type means `odbc`. The ODBC path continues to use the existing `dsn` or `connection_string` settings. SQLite and Access use the `path` string. Native Access uses the Windows Access provider, so a valid Access source can be unavailable on another platform. For a file source, `${CWD}` expands to the directory of the database-library definition. A file inside that directory can be stored as `${CWD}/relative/path`; keep the authored path expression for an unchanged document.

An unrecognised type is an unsupported source with its original value retained. Preserve its data while declining to run it. File sources do not use the ODBC login or password resolution path. A native file source has no automatic exact KiCad 10 representation. An explicitly verified ODBC configuration for the same database is a separate conversion. See the [implementation checklist](KiCad%2011%20Format%20Changes.md).
