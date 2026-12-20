# KiCad project-file format

This document specifies the KiCad project settings format sufficiently for an
independent implementation to read, write, preserve, and use it.  It covers the
portable project file, whose filename ends in `.kicad_pro`, and the optional
per-user local-state file, whose filename ends in `.kicad_prl`.

This is a settings format.  It does not contain the schematic, board geometry,
footprints, symbols, or project-local symbol/footprint tables.  Those live in
their respective sibling files.

Shared terminology for strict reading, lossless preservation, JSON encoding,
versions, and extension data is defined in [KiCad File-Format Conventions](KiCad%20File-Format%20Conventions.md).

## Where board and schematic settings are stored

A KiCad design combines document settings, shared project settings, and
per-user state. These files have separate schemas. A key such as `board`
or `schematic` has meaning within its own file.

| File | Scope | Examples |
| --- | --- | --- |
| `.kicad_pro` | Shared settings for the project, in JSON. | `board.design_settings` for PCB rules, DRC severities and exclusions, and defaults for creating items. `schematic` for drawing defaults, annotation, the connection grid and simulator preferences. `erc` for electrical-rule policy and exclusions. `net_settings` and `text_variables` are shared by the editors. |
| `.kicad_pcb` | Settings for this board, in S-expressions. | The enabled layers in `layers`, physical stackup in `setup.stackup`, fabrication settings, and saved PCB plot parameters in `setup.pcbplotparams`. Item-level values such as a pad's clearance override or a zone's fill settings live on the corresponding item. See [PCB setup and stackup](PCB%20File%20Format.md#setup-and-stackup). |
| `.kicad_sch` | Settings and content for one schematic sheet, in S-expressions. | `paper`, `title_block`, sheet page and symbol instance records, embedded resources, and item-level values such as text effects and wire strokes. See [Schematic root members](Schematic%20File%20Format.md#root-members-and-metadata). |
| `.kicad_dru` | Conditional PCB design rules, in the custom rule language. | Rule conditions, constraints, optional layer selectors and severities. See [Design Rules File Format](Design%20Rules%20File%20Format.md). |
| `.kicad_prl` | Optional per-user state for this project, in JSON. | Active and visible PCB layers, hidden nets, board and schematic selection filters, collapsed schematic hierarchy entries and project windows. See [Local project state](#local-project-state-kicad_prl). |
| `.kicad_jobset` | Saved settings for individual jobs, in JSON. | A schematic PDF job's page and drawing-sheet options, or a board fabrication job's export options. See [Jobset File Format](Jobset%20File%20Format.md). |
| `pcbnew.json`, `eeschema.json`, `kicad_common.json` | Per-user application preferences across projects, in KiCad's user configuration directory. | PCB editing preferences such as flip direction, schematic editor preferences, and common preferences such as configured path variables. These are separate from the project schemas documented below. |

When opening a standalone board or schematic, KiCad normally looks for the
project file alongside it with the same stem. When a document belongs to an
already selected project, use that project's settings. In particular, a child
sheet uses the owning project's `schematic`, `erc` and `net_settings` groups
even when its filename differs from the project name. The local-state file
uses the project stem. Without a project file, document-owned settings are
still available and missing project settings take their effective defaults.
An absent setting need not be written to disk to obtain its default.

### Related settings in different files

- **Layers.** The board's `layers` list declares which layers exist.
  `.kicad_prl` `board.visible_layers` controls which are shown for the user.
  `.kicad_pro` `board.layer_presets` stores reusable view presets.
- **Grids.** The schematic's electrical connection grid is
  `.kicad_pro` `schematic.connection_grid_size`, in mils. The editor's
  interactive drawing grid is a user preference. A change to one does not
  write the other.
- **Board fabrication.** The current board `setup` owns the global mask
  expansion, minimum mask web, paste margin and paste ratio. Older projects
  stored these settings under `board.design_settings.rules`. Apply the
  [documented migration](KiCad%20File-Format%20Conventions.md#project-and-local-state-migration)
  when changing formats. A matching name or similar unit alone does not make
  two settings aliases.
- **Page layout.** Each schematic file stores its own paper and title block.
  The project drawing-sheet paths are `schematic.page_layout_descr_file` and
  `pcbnew.page_layout_descr_file`. A path selects a worksheet definition.
  Its paper and title-block inputs come from the applicable design document.
- **New items and existing items.** PCB style defaults in
  `board.design_settings.defaults` supply settings for new items. Editing a
  default does not rewrite existing widths, text sizes or zone settings
  stored on individual board items. Rules and inherited settings still
  affect existing items where their documented resolution calls for them.

Edit the file that owns the setting and preserve unrecognized members in its
existing format. Keep project-level design settings and custom rules with the
design when sharing it. Per-user files are optional for sharing. A saved job
configures that job's execution without moving its options into shared project
settings.

KiCad 10.0's user configuration directory is normally
`~/.config/kicad/10.0` on Linux (with `XDG_CONFIG_HOME` taking the place
of `~/.config` when set), `~/Library/Preferences/kicad/10.0` on macOS,
and `%APPDATA%/kicad/10.0` on Windows. `KICAD_CONFIG_HOME` replaces
the configuration base when set. KiCad still appends the `10.0` directory.
See [KiCad files and folders](https://docs.kicad.org/10.0/en/kicad/kicad.html#kicad-files-and-folders)
and [advanced environment variables](https://docs.kicad.org/10.0/en/kicad/kicad.html#advanced-environment-variables).

## Conventions

The files are UTF-8 JSON documents.  JSON comments are accepted by KiCad's
reader, but writers should emit ordinary standards-compliant JSON.  Object
member ordering and whitespace have no meaning.

All keys are optional unless this document says otherwise.  A missing value has
the application's default meaning.  An independent reader should ignore values
with an unexpected type and continue with the remaining document.  It should
also preserve unknown members when it subsequently writes the file; this is
necessary for forward compatibility.  Objects used as name-to-value maps may
have arbitrary UTF-8 member names, including punctuation and slash characters.

`null` is not a substitute for an omitted member: it has the wrong type for all
defined optional members, except for the four name-to-value maps in
`net_settings`.  A legitimate project may represent an empty `net_colors`,
`net_chain_classes`, `net_chain_netclasses`, or `netclass_assignments` map as
`null`.  Readers must treat `null` at any of those four paths as an empty map,
not as a type error.  A lossless implementation must preserve the original
`null` rather than normalize it unless the user edits that setting.

Paths below use a dot as a documentation separator.  `[]` denotes each array
element; it is not a literal member name.  Values are one of string, boolean,
integer, real, object, array, or null.  A length is in millimetres unless a
field explicitly says otherwise.  A delay is in picoseconds.  Schematic line
and text measurements identified as mils are in thousandths of an inch.

## File identity and versioning

The root must be an object.  `meta.version` is an integer schema version and
`meta.filename` is a non-semantic string giving the filename known when the
document was last saved.  A writer should set `meta.version` to 4 for the
current `.kicad_pro` schema.  It should not overwrite a file with a greater
version than it understands.

Nested setting groups have independent `meta.version` members. See the
[project and local-state migration rules](KiCad%20File-Format%20Conventions.md#project-and-local-state-migration)
and [KiCad 10 target revisions](KiCad%20File-Format%20Conventions.md#kicad-10-compatibility-target)
when converting. Current versions are 5 for `net_settings`, 4 for `board.design_settings` (3 before the KiCad 11 line-width migration), 1 for `erc`,
2 for `tuning_profiles`, 1 for `schematic`, and 0 for `component_class_settings`
and `schematic.ngspice`.  A consumer may
accept an older version by applying the semantic defaults in this document.

The project path is the base for relative path values.  Environment and project
variables in strings are not expanded by the file format itself; an application
that supports expansion should do so after parsing.

## Root members

| Member | Type | Meaning |
| --- | --- | --- |
| `meta` | object | File identity and schema version. |
| `sheets`, `boards` | array | Legacy project-manager entries. Each item is a two-element array of a UUID string and display-name string. New implementations can retain but need not create them. |
| `text_variables` | object | User variable name to text value. These are the project-level substitution variables; see [text and environment-variable substitution](KiCad%20File-Format%20Conventions.md#text-and-environment-variable-substitution) for their spelling, lookup precedence, and the separate environment-expansion pass. |
| `libraries` | object | Optional arrays `pinned_symbol_libs`, `pinned_footprint_libs`, and `pinned_design_block_libs`; each contains library nicknames in user-preferred order. |
| `cvpcb.equivalence_files` | array | Paths to CvPcb equivalence files. |
| `schematic` | object | Schematic-wide settings, described below. |
| `erc` | object | Electrical-rule-check configuration. |
| `net_settings` | object | Shared net-class and colour settings. |
| `component_class_settings` | object | Rules assigning component classes. |
| `tuning_profiles` | object | Impedance and time-domain tuning profiles. |
| `time_domain_parameters` | object | Obsolete predecessor of `tuning_profiles`.  It normally contains `meta.version` and `delay_profiles_user_defined`; retain it for compatibility but use `tuning_profiles` for new data. |
| `board` | object | Board-wide settings, described below. |
| `pcbnew` | object | PCB editor paths and recently used search terms. |

The optional `pcbnew.page_layout_descr_file` is a drawing-sheet path.
`pcbnew.find_by_properties.recent_queries` is an array of strings.
`pcbnew.last_paths` may contain the string paths `netlist`, `idf`, `vrml`,
`specctra_dsn`, `plot`, and `step`; these are convenience state only.

### Schematic common data

`schematic.meta.version` versions the schematic preferences in the project
file. Its value is 1 in KiCad 10.0.0 and in the current schema. Schematic
documents and nested settings such as `schematic.ngspice` carry their own
versions. The 0-to-1 migration copies a stored numeric
`drawing.text_offset_ratio` to `drawing.label_size_ratio`.

`schematic.top_level_sheets` is an array of objects with `uuid`, `name`, and
`filename` strings.  The filename is normally project-relative.  The root
sheet's display name may be empty. In the declared project hierarchy,
a non-nil `uuid` supplies the leading UUID for that top-level sheet's
instance paths. The all-zero UUID keeps the file's own UUID. Pages are
stored in each schematic file. See [Multiple top-level sheets](Schematic%20File%20Format.md#multiple-top-level-sheets).

`schematic.drawing.field_names` is an array of objects with a `name` string and
the booleans `visible` and `url`.  Older files may hold this member as a single
string; retain it if compatibility with older producers is required.

`schematic.bus_aliases` maps a nonempty alias name to an array of nonempty bus
member strings.  `schematic.legacy_lib_dir` and `schematic.legacy_lib_list`
hold migration-only library data and may be retained without interpretation.

The `schematic` settings group may additionally contain the following.

| Area | Members and representation |
| --- | --- |
| Drawing | `drawing.intersheets_ref_show`, `drawing.intersheets_ref_own_page`, `drawing.intersheets_ref_short`, and `drawing.show_dnp_markers` are booleans.  `drawing.intersheets_ref_prefix` and `drawing.intersheets_ref_suffix` are strings.  Dash and gap ratios, text/label/overbar ratios, and line/text/pin sizes are real values; the three sizes are in mils.  `junction_size_choice` and `hop_over_size_choice` are integers from 0 through 5. |
| Operating-point overlay | Voltage/current precision are integers; voltage/current range are strings. |
| Annotation | `annotate_start_num`, `annotation.sort_order`, and `annotation.method` are integers. `reuse_designators` is a Boolean and `used_designators` is a string. See [Schematic Annotation](Schematic%20Annotation.md#changes-diagnostics-and-settings) for their defaults and semantics. `subpart_id_separator` and `subpart_first_id` are Unicode character codes. |
| Symbol comparison | `compare_symbols` has boolean switches for `missing_fields`, `extra_fields`, `field_texts`, `field_visibilities`, `field_styles`, `field_positions`, `pin_name_number_visibilities`, `pin_alt_function_definitions`, `exclude_from_board_flags`, `dnp_flags`, `exclude_from_bom_flags`, and `exclude_from_position_file_flags`. |
| Connection grid | `connection_grid_size` is a real number of mils, default 50. After conversion to the nearest 100 nm, values outside 25 to 10000 mil inclusive and missing values use 50 mil for `endpoint_off_grid`. A nonnumeric JSON value is a type error in strict reading; permissive loading treats it as absent. |
| Output and BOM | `page_layout_descr_file`, `plot_directory`, and `bom_export_filename` are strings.  `bom_settings`, `bom_presets`, `bom_fmt_settings`, and `bom_fmt_presets` are BOM-dialog persistence data and should be losslessly preserved if not implemented. |
| Simulation | `ngspice` holds the optional [simulator preferences](#ngspice-preferences). |

#### Ngspice preferences

`schematic.ngspice` is project application state with its own
`meta.version` of 0. KiCad 10.0.0 and the current schema recognize the
following members with the same meanings and defaults.

| Member | Type and default | Meaning |
| --- | --- | --- |
| `workbook_filename` | String, default empty | Simulator workbook to open. Resolve a relative filename from the project directory. |
| `fix_include_paths` | Boolean, default `true` | The simulator option to add full paths to SPICE `.include` library directives. |
| `model_mode` | Integer 0 through 5, default 4 | Simulator compatibility mode. In order, the values select user configuration, native ngspice, PSpice, LTspice, combined LTspice/PSpice, and HSPICE. |

Preserve these settings when writing for KiCad 10.0.0. Apply the usual
unknown-member checks to additional entries in the object.

#### Symbol comparison defaults

The symbol comparison options are stored under `schematic.compare_symbols`.
The default `true` switches are `missing_fields`, `field_texts`,
`pin_alt_function_definitions`, `exclude_from_board_flags` and
`exclude_from_position_file_flags`. All other switches listed above
default to `false`. These affect symbol library parity (`lib_symbol_mismatch`),
which otherwise compares the definition's content while ignoring identity,
UUIDs and unit identifiers and excluding the simulation-exclusion flag.

`schematic.variants` is an array of objects containing a string `name`
and optional string `description`. The description defaults to empty.
These names, together with the variant names in stored sheet and
symbol instance records, make up the schematic's variant set. A project
variant remains declared even if its instances have no overrides. The
last entry for a repeated name supplies its description.

The full drawing names summarized above are
`drawing.dashed_lines_dash_length_ratio`, `drawing.dashed_lines_gap_length_ratio`,
`drawing.default_line_thickness`, `drawing.default_text_size`,
`drawing.text_offset_ratio`, `drawing.label_size_ratio`,
`drawing.overbar_offset_ratio`, `drawing.pin_symbol_size`,
`drawing.junction_size_choice`, and `drawing.hop_over_size_choice`.  The
operating-point fields are `drawing.operating_point_overlay_v_precision`,
`drawing.operating_point_overlay_v_range`,
`drawing.operating_point_overlay_i_precision`, and
`drawing.operating_point_overlay_i_range`.  Line, text, and pin sizes are real
mil values; ratios are reals; precision and choice values are integers; ranges,
prefixes, and suffixes are strings.  `subpart_id_separator` and
`subpart_first_id` are historical integer character codes, not general Unicode
scalar values.

For `drawing.hop_over_size_choice`, the six choices select radius multipliers
0, 1.7, 4, 6, 9 and 12 of `drawing.default_line_thickness`, respectively.
Absent or out-of-range values fall back to the application default (initially
0). See [Wire and bus hop-overs](Schematic%20File%20Format.md#wire-and-bus-hop-overs)
for the crossing and rendering semantics.

## Net settings

For the derivation of schematic net names, bus members and label/rule-area
assignments, see [Schematic Connectivity](Schematic%20Connectivity.md).

`net_settings.classes` is an array of net-class objects.  Each has a required
`name` string; the class named `Default` is the fallback class.  `priority` is
an integer.  A missing `priority` reads as `-1`; current writers include it
explicitly.  `schematic_color` and `pcb_color` are colour strings.  The
remaining optional dimensions `clearance`, `track_width`, `via_diameter`,
`via_drill`, `microvia_diameter`, `microvia_drill`, `diff_pair_width`,
`diff_pair_gap`, and `diff_pair_via_gap` are millimetres.  `wire_width` and
`bus_width` are mils.  `line_style` is an integer: -1 default, 0 solid,
1 dash, 2 dot, 3 dash_dot, 4 dash_dot_dot. `tuning_profile` is a
profile-name string.

`net_settings.net_colors` maps a net name to a colour string.
This per-net colour map is not consulted by schematic wire, bus, junction
or label colour resolution; they use the effective class's schematic colour.
`netclass_assignments` maps a net or hierarchical net name to an array of
net-class names.  `netclass_patterns` is an array of objects with `pattern` and
`netclass` strings.  `net_chain_classes` and `net_chain_netclasses` map a net
chain name to, respectively, a component-class name or net-class name.  The
four maps `net_colors`, `net_chain_classes`, `net_chain_netclasses`, and
`netclass_assignments` accept either an object or `null`; `null` means empty.
Writers may use an empty object as the canonical representation, while a
lossless editor retains the original representation until that map changes.

### Net-class pattern matching

Before matching, a pattern that is recognized as a vector-bus or bus-group
spelling is expanded to its member patterns. Otherwise KiCad tries the pattern
in two independently anchored forms:

- an advanced `wxRegEx` regular expression; and
- a wildcard, where only `*` (any sequence) and `?` (one character) are
  special and every other regular-expression metacharacter is literal.

Either form matching assigns its named class. Both forms are anchored to the
whole candidate name; matching a substring is insufficient. A syntactically
invalid regular expression does not invalidate the project entry: that form is
ignored and the wildcard form remains available. Consequently,
`.*_{Rx}.*` is an advanced regular expression that matches a literal `{Rx}`:
in this dialect braces which do not form a numeric repetition count are
literal. Its wildcard form treats both `.` characters literally, but the
regular-expression form is sufficient. The `_` immediately before `{Rx}` also
marks it as formatting notation, so the prior bus-expansion pass leaves that
brace pair intact. An unformatted `{...}` can instead be consumed as a
bus-group member list before either matcher is made. Where a pattern must name
the literal escaped-slash token itself, `[{]slash[}]` is a regular-expression
spelling that avoids that preprocessing.

The candidate is the internal, escaped hierarchical net name, not its
human-readable rendering. A slash within a sheet or net-name component is
`{slash}`; literal `/` characters delimit hierarchy. Pattern authors must use
the same escaped spelling, subject to the bus-group caveat above.

Every matching pattern contributes its class; entry order chooses neither a
first nor a last winner. KiCad de-duplicates class names and constructs an
effective composite class. Its defined fields resolve by class priority: the
smaller integer priority wins, and equal priorities resolve by ascending class
name. Explicit `netclass_assignments` and derived chain assignments contribute
to that same composite resolution.

### Effective composite classes

The effective class has a stable string name: its contributing class names in
ascending priority order, joined with literal commas and no spaces.  Thus a
net matched by `HighSpeed` at priority `1` and `Power` at priority `2` has
effective name `HighSpeed,Power`.  This is the value of the rule-expression
property `A.NetClass` and of a connected item's displayed net-class property.
When precisely one class contributes, the value is that class's ordinary name.

The composite is not itself a separately configured class.  Each setting is
taken from the first contributing class, in that order, which defines it.  If
one or more required basic settings remain absent (clearance, track and via
sizes, differential-pair dimensions, wire/bus widths, or a configured tuning
profile), KiCad takes the missing setting from `Default` and appends `Default`
to the composite name.  It is therefore a constituent only when it actually
supplies such a missing setting; it is not automatically present merely
because other classes match.  A net with no contributors resolves simply to
`Default`.  In particular, `Default` is not a general fallback for optional
PCB or schematic colours: such a colour is resolved only from the actual
constituents.

In a custom-rule expression, `hasNetclass(PATTERN)` tests `PATTERN` as a
wildcard against each constituent class separately.  In contrast,
`hasExactNetclass(NAME)` tests the entire comma-separated effective name,
including its order and any appended `Default`.  `hasExactNetclass('Power')`
is consequently false for `HighSpeed,Power`; use `hasNetclass('Power')` to
ask whether `Power` contributes.  Equality against `A.NetClass` is more
permissive for compatibility: when its other operand is a string it also
matches an individual constituent name (with wildcard handling when the
string contains wildcard syntax), before comparing the full effective string.

Implicit DRC rules use the full effective name to select a composite, but
their user-visible `netclass '...'` source name is the individual class that
supplied the reported setting.  It is `Default` when that particular setting
was filled from `Default`, rather than the full composite name.

For board rendering, a per-net `net_colors` value takes precedence over the
effective class's `pcb_color`; otherwise the class colour is the first defined
constituent `pcb_color` in priority order.  If neither provides a colour, the
ordinary layer colour is used.

In footprint-context rendered text, the supported form is
`${NET_CLASS(PAD-NUMBER)}`.  It expands to that pad's complete effective
comma-separated class name.  There is no no-argument footprint token
`${NET_CLASS}`; unless another variable source defines it, it remains
unresolved.  Schematic label context does provide bare `${NET_CLASS}` and
uses the same effective-name string.

An ordinary class whose `priority` member is absent has priority `-1`, so it
outranks classes with priority `1`, `2`, and so on.  A newly created `Default`
class is given the greatest signed integer priority, so normal named classes
win over it.  A file can nevertheless supply a different `priority` for its
`Default` record (and an old supplied `Default` record with no priority reads
as `-1`); readers must retain the stored value rather than assume that
`Default` has an immutable priority.  An assignment or pattern that names no
configured class still contributes an implicit class for matching purposes;
that implicit class has priority one less than the greatest signed integer.

Colour values are opaque strings at the interchange boundary.  KiCad has used
CSS-like colour serializations, but this format does not impose a portable
grammar for them.  Readers should accept and retain any JSON string; writers
should preserve an existing colour string verbatim.

## Component classes and tuning profiles

`component_class_settings.sheet_component_classes.enabled` is a boolean.
`component_class_settings.assignments` is an array.  Each assignment has a
`component_class` string, a `conditions_operator` string of `ALL` or `ANY`, and
a `conditions` object.  Each condition member name is one of `REFERENCE`,
`FOOTPRINT`, `SIDE`, `ROTATION`, `FOOTPRINT_FIELD`, `CUSTOM`, or `SHEET_NAME`;
duplicate condition kinds may add a dash and decimal suffix.  Its value has
optional string members `primary` and `secondary`.

An assignment adds, rather than replaces, its `component_class` when it
matches. The effective class set is the union of the footprint's stored
`component_classes` and the classes from every matching project assignment.
Duplicate class names occur only once. The display form used by
`PROPERTY.Component_Class` is the effective names in ascending lexical order,
joined by commas without spaces. A project reader that does not implement
assignment evaluation must still preserve these settings and may report that
the displayed effective class is incomplete.

The condition forms are fixed convenience predicates, except for `CUSTOM`:

| Condition kind | `primary` | `secondary` | Match rule |
| --- | --- | --- | --- |
| `REFERENCE` | Comma-separated reference strings | Ignored | Match if the footprint reference exactly equals any trimmed entry. The entries are alternatives. |
| `FOOTPRINT` | Library identifier | Ignored | Exact match to the footprint library link, normally `library:item`. |
| `SIDE` | `Front`, `Back`, or `Any` | Ignored | `Front` matches `F.Cu`; `Back` matches `B.Cu`; `Any` contributes no condition. For compatibility, any other non-`Any` spelling is treated as `Back`. |
| `ROTATION` | Integral decimal degrees, or `Any` | Ignored | Exact match to the footprint orientation in degrees after KiCad normalizes the stored footprint transform to `[-180°, 180°)`. Thus a stored or requested `270` is represented as `-90`, and a `-90` condition matches it. Empty, `Any`, or a non-integral/non-numeric value contributes no condition. |
| `FOOTPRINT_FIELD` | Field name | Field value | Both strings are trimmed. Match when the named field's selected variant value exactly equals the value. A missing field is empty and therefore cannot match a non-empty value. |
| `CUSTOM` | A complete board design-rule condition expression | Ignored | Evaluate the expression with `A` bound to the footprint. It uses the design-rule expression language, not a wildcard or regular-expression syntax. Invalid expressions invalidate the assignment. See [Design Rules File Format — Conditions and assertions](Design%20Rules%20File%20Format.md#conditions-and-assertions) for property, function, matching, and undefined-value rules. |
| `SHEET_NAME` | Schematic sheet path or wildcard | Ignored | Match the footprint's `sheetname` path with case-sensitive KiCad wildcard matching. A final `/` is ignored on both sides. `*` matches any sequence, including `/`, and `?` matches one character, including `/`; this is not a regular expression. Empty or `/` denotes the root sheet and matches an empty footprint sheet name. |

Whitespace at both ends of an input used by every condition other than `SIDE`
is removed before forming its predicate. `REFERENCE`, `FOOTPRINT`,
`FOOTPRINT_FIELD`, and `ROTATION` use equality rather than wildcard matching.
For an assignment, the usable predicates are joined by `&&` for `ALL` and `||`
for `ANY`. An empty `conditions` object matches every footprint for **both**
operators. The same is true when every listed condition contributes no
predicate, for example a `SIDE` condition with `Any` or a `ROTATION` condition
with an empty primary value.

When `sheet_component_classes.enabled` is true, KiCad additionally synthesizes
one dynamic assignment for every non-root, non-empty schematic sheet path known
from the board footprints or the current board-update operation. That assignment
uses the path as both class name and `SHEET_NAME` selector; quote characters in
the generated class/selector name are removed. It therefore assigns each
footprint to its own direct sheet-path class, in addition to—not instead of—its
stored and ordinary rule-assigned classes. It does not generate a class for an
empty `sheetname` or `/`.

`tuning_profiles.tuning_profiles_impedance_geometric` is an array of profiles.
Each profile has `profile_name` (string), `type` (0 for single-ended, 1 for
differential), `target_impedance` (real), `frequency` (real, Hz),
`model_solder_mask` and `enable_time_domain_tuning` (booleans),
`via_prop_delay` and `net_chain_bridge_prop_delay` (integer picoseconds), and
two arrays.  A `layer_entries` item contains the layer-name strings
`signal_layer`, `top_reference_layer`, and `bottom_reference_layer`, plus
`width` and `diff_pair_gap` as integers in internal PCB units and `delay` as an
integer number of picoseconds.  A `via_overrides` item contains the exact
layer-name strings `signal_layer_from`, `signal_layer_to`, `via_layer_from`,
and `via_layer_to`, plus integer `delay` in picoseconds.  Layer names use
the normal KiCad names such as `F.Cu`, `In1.Cu`, and `B.Cu`.

## ERC

See [Electrical Rule Checking](Electrical%20Rule%20Checking.md) for the
complete test inventory, default severities, pin matrix, connectivity
conditions and report semantics.

`erc.rule_severities` maps a stable ERC rule identifier to one of the strings
`ignore`, `warning`, or `error`.  A reader should accept unrecognised rule
identifiers and preserve them.  `erc.erc_exclusions` is an array of exclusion
records. Each current record has a marker object and optional comment;
the [ERC exclusion schema](Electrical%20Rule%20Checking.md#exclusions-and-reports)
describes the marker fields and legacy pipe-delimited spelling.
Preserve unresolved records and unknown members. Older files use
either a string or a two-element array of marker identity and optional comment.

`erc.pin_map` is a 12 by 12 array of integers.  Rows and columns use this order:
input, output, bidirectional, tri-state, passive, not internally connected,
unspecified, power input, power output, open collector, open emitter, and not
connected.  Values are 0 for permitted, 1 for warning, and 2 for error.
Native readers also accept 3, the reserved unconnected classification.
Reject
or ignore a pin map whose outer or inner dimension is not 12.

## Board settings

`board.design_settings` controls defaults and rule-checking.  Its common
members are `track_widths` (millimetre reals), `via_dimensions` (objects with
millimetre `diameter` and `drill`), and `diff_pair_dimensions` (objects with
millimetre `width`, `gap`, and `via_gap`). `drc_exclusions` is an array of
DRC-exclusion objects. Legacy pipe-separated strings and two-string arrays are
accepted input and converted when their marker is valid; malformed legacy
entries are preserved verbatim with a warning. See [Design Rule
Checking](Design%20Rule%20Checking.md#zones-keepouts-exclusions-and-skips)
for the marker layout. `rule_severities` is the same
identifier-to-`ignore`/`warning`/`error` pattern as ERC.

`rules` contains millimetre real limits whose names begin with `min_`, plus
`max_error`, `solder_mask_clearance`, `solder_mask_min_width`,
`solder_mask_to_copper_clearance`, `solder_paste_clearance`, and
`solder_paste_margin_ratio`. The solder values are in millimetres; the margin
ratio is dimensionless. The recognized `min_` members are:

| Member | Implicit DRC minimum or setting |
| --- | --- |
| `min_clearance` | Copper clearance when no explicit custom clearance rule overrides it. |
| `min_connection` | Zone connection width. |
| `min_track_width` | Track and routed-arc width. |
| `min_via_annular_width` | Via and drilled-pad annular ring. |
| `min_via_diameter` | Non-microvia diameter. |
| `min_through_hole_diameter` | Non-microvia and drilled-pad primary drill. |
| `min_microvia_diameter` | Microvia diameter. |
| `min_microvia_drill` | Microvia primary drill. |
| `min_hole_to_hole` | Manufacturing drill-to-drill clearance. |
| `min_hole_clearance` | Electrical drill-to-copper clearance. |
| `min_silk_clearance` | Silkscreen clearance. |
| `min_groove_width` | Minimum routed groove width. |
| `min_resolved_spokes` | Resolved thermal-spoke count; an integer. |
| `min_text_height` | Silkscreen text height. |
| `min_text_thickness` | Silkscreen text stroke thickness through board settings schema 3. |
| `min_silk_line_width` | Silkscreen line width from board settings schema 4, including shapes and enabled text-box borders. |
| `min_copper_edge_clearance` | Copper-to-Edge.Cuts clearance. |

These are implicit constraints, not unconditional floors. A selected explicit
custom rule replaces the corresponding implicit rule. The net-class routing
dimensions are router `opt` values, not substitutes for these project minima.
`rules.solder_mask_min_width` is the legacy-project representation of the
board's effective minimum solder-mask web; loading it supplies that board
setting. `rules.solder_mask_to_copper_clearance` supplies the board's
aperture-to-outer-copper bridge distance. They are fabrication/board settings,
not custom-rule minima. `rules.solder_mask_clearance` similarly supplies the
board's default mask expansion when no local or applicable custom expansion
rule selects one.
In particular, `rules.min_clearance` is the board minimum copper clearance,
`rules.min_hole_clearance` is the fallback copper-to-hole clearance, and
`rules.min_copper_edge_clearance` is the fallback copper-to-Edge.Cuts
clearance. Their built-in values when absent are respectively 0 mm, 0.25 mm,
and 0.5 mm. The special legacy value -0.01 mm for
`min_copper_edge_clearance` requests the historical Edge.Cuts-stroke-based
edge calculation. Its compatibility result is one board-wide clearance equal
to half the greatest stroke width of any graphical Edge.Cuts item, clamped to
zero or greater; it is **not** half the width of each individual edge being
tested. A mixed-width outline consequently uses its widest stroke. Preserve
the sentinel rather than normalizing it. Values from `-0.01 mm` through
`25 mm` are accepted. A negative value other than exactly `-0.01 mm` is an
ordinary negative clearance rather than a second compatibility sentinel; it
suppresses the edge knockout unless another matching rule produces a greater
value. A writer must preserve it rather than clamp it to zero.
`min_resolved_spokes` is an integer (built-in value 2) and
`use_height_for_length_calcs` is a boolean.  Future rules are intentionally
represented by this extensible object.

`defaults` holds new-board/new-footprint style defaults.  Line widths and text
sizes/thicknesses are millimetre reals; the italic/upright and apply-defaults
options are booleans.  The line keys are `board_outline_line_width`,
`copper_line_width`, `courtyard_line_width`, `fab_line_width`,
`other_line_width`, and `silk_line_width`.  Copper, fab, other, and silk each
use `*_text_size_h`, `*_text_size_v`, `*_text_thickness`, `*_text_italic`, and
`*_text_upright`.  The apply booleans are `apply_defaults_to_fp_fields`,
`apply_defaults_to_fp_text`, `apply_defaults_to_fp_shapes`,
`apply_defaults_to_fp_dimensions`, and `apply_defaults_to_fp_barcodes`.  The
`pads` group has width, height and drill. Fab text defaults to 1.0 × 1.0 mm,
a 0.15 mm stroke, italic off and keep-upright on when project settings are
loaded. A detached board's initial Fab keep-upright value is off before
project settings are loaded. `defaults.zones` has the
following typed members:

| Member | Type and unit |
| --- | --- |
| `min_clearance`, `min_thickness`, `hatch_thickness`, `hatch_gap`, `border_hatch_pitch`, `thermal_relief_gap`, `thermal_relief_spoke_width`, `corner_radius` | Real millimetres. |
| `fill_mode`, `hatch_smoothing_level`, `border_display_style`, `pad_connection`, `corner_smoothing`, `remove_islands` | Integer enumeration values. |
| `hatch_orientation` | Real degrees. |
| `hatch_smoothing_value` | Dimensionless real. |
| `min_island_area` | Real square millimetres. |

For `defaults.zones`, the integer codes are the persistent values used by a
new zone: `fill_mode` is 0 polygon, 1 hatch, or 2 copper thieving;
`border_display_style` is 0 no hatch, 1 full diagonal hatch, 2 edge diagonal
hatch, or 3 invisible border; `pad_connection` is 0 no connection, 1 thermal,
2 solid, or 3 thermal for through-hole pads only; `corner_smoothing` is 0
none, 1 chamfer, or 2 fillet; and `remove_islands` is 0 always remove, 1
never remove, or 2 remove below `min_island_area`.  The zone-file spelling and
mode-specific fill controls are specified in [PCB File Format.md](PCB%20File%20Format.md#zones-and-fills).

When both the project member and the zone member are absent, KiCad's built-in
new-zone defaults are: polygon fill; 0.5 mm zone clearance; 0.25 mm minimum
thickness; thermal pad connection; 0.5 mm thermal gap; 0.5 mm thermal spoke
width; no corner smoothing; and always remove islands.  The built-in
minimum-island area is 10 mm².  These are effective values only: a lossless
reader must not insert them into an absent project or zone record.

`defaults.dimensions` contains `units_format` and `text_position` as integer
enumerations; `suppress_zeroes` and `keep_text_aligned` as booleans; and
`arrow_length` and `extension_offset` as integer internal units.  In the JSON
project representation those two lengths are stored as integer nanometres.
The sibling members `defaults.dimension_units` and
`defaults.dimension_precision` are also integer enumerations.  Preserve any
unknown default member losslessly, but the members listed here are typed data,
not opaque scalar groups.

`teardrop_options` and `teardrop_parameters` are arrays of objects.
The Boolean switches in `teardrop_options` include `td_onpthpad`,
`td_onsmdpad`, `td_ontrackend`, `td_onvia` and
`td_onroundshapesonly`. `td_ontrackend` selects track ends for a
teardrop editing operation.

An entry in `teardrop_parameters` is selected by its string
`td_target_name`. The recognized values are `td_round_shape` for
round pad/via presets, `td_rect_shape` for rectangular pad presets,
and `td_track_end` for track-to-track presets. An entry with a missing
target name or an unrecognized target-name string supplies no preset
in the documented reader. A target name of the wrong JSON type is
malformed. Enable and shape members include Booleans `td_enabled`
(from KiCad 10.0.7), `td_allow_use_two_tracks` and `td_on_pad_in_zone`,
integer `td_curve_segcount`, and real `td_height_ratio`,
`td_length_ratio`, `td_maxheight`, `td_maxlen` and
`td_width_to_size_filter_ratio`. Ordinary parsing preserves unknown
members. For compatibility with an older release, see
[settings conversion](KiCad%20File-Format%20Conventions.md#settings-conversion-to-kicad-10).

`tuning_pattern_settings` has the objects `single_track_defaults`,
`diff_pair_defaults`, and `diff_pair_skew_defaults`.  Each has `spacing`,
`min_amplitude`, and `max_amplitude` in millimetres; `corner_radius_percentage`
and `corner_style` as integers; and `single_sided` as a boolean.

`board.design_settings.zones_allow_external_fillets` is a boolean, default
`false`. When enabled, zone corner smoothing can retain fillets or
chamfers at concave corners that extend beyond the zone outline. KiCad
10.0.0 and the current schema use this path. A member of the same name
directly under `board` has no effect on zone smoothing. Moving it into
`design_settings` would activate the setting.

Other board members are `layer_presets`, `viewports`, `3dviewports`,
`layer_pairs`, `ipc2581`, and
`idf_export`.  A layer preset has `name`, integer `activeLayer`, boolean
`flipBoard`, integer-array `layers`, and string-array `renderLayers`.  A 2D
viewport has `name`, `x`, `y`, `w`, and `h` reals.  A 3D viewport has `name`
and the sixteen real matrix members formed from `xx`, `xy`, `xz`, `xw`, through
`wx`, `wy`, `wz`, `ww`.

`layer_pairs` is an array of objects.  Each has integer `topLayer` and
`bottomLayer`, boolean `enabled`, and optional string `name`.  `ipc2581` contains optional strings for
`internal_id`, `mpn`, `mfg`, `distpn`, `dist`, `bom_rev`, `sch_revision`,
`mode`, `sections`, `net_names`, and `ref_des`, plus `custom_sections` boolean.
`idf_export` has integer `units` and `origin_mode`, real `user_origin_x` and
`user_origin_y`, booleans `include_unspecified`, `include_dnp`, and
`calculate_height_from_models`, and string `part_number_field`.

## Local project state (`.kicad_prl`)

The `.kicad_prl` document has the same JSON conventions but is workstation and
user specific.  It should normally be excluded from a shared project writer.
Its current `meta.version` is 7.

The `board` object stores view state. `visible_layers` is a hexadecimal
layer-bitset string with no `0x` prefix. Underscores are valid visual grouping
separators and must be ignored when decoding. A current canonical value has
128 bits: 32 hexadecimal digits written as four groups of eight, most
significant group first, for example `00000000_00000000_00000008_82002663`.
Older files can have a shorter top group because they used fewer layer bits.
After removing underscores, the rightmost hexadecimal digit holds bits 0–3;
its least-significant bit is layer ID 0. A writer should emit lowercase digits
and insert underscores every eight hexadecimal digits counting from the right.
Readers should accept upper- or lowercase hexadecimal digits and any underscore
placement used by historical files, but reject other characters.

`visible_items` is an array of named render-layer strings, with `none` as its
only element when all user-selectable items are hidden. A bare string `none` is
not this representation. `active_layer`, `high_contrast_mode`, `net_color_mode`,
and `zone_display_mode` are integers; `active_layer_preset` is a string;
`auto_track_width` and `prototype_zone_fills` are booleans; and `hidden_nets`
and `hidden_netclasses` are string arrays.  `opacity` contains real values for
`tracks`, `vias`, `pads`, `zones`, `images`, and `shapes`.

Both `board.selection_filter` and `schematic.selection_filter` are objects of
boolean switches.  PCB switches are `lockedItems`, `footprints`, `text`,
`tracks`, `vias`, `pads`, `graphics`, `zones`, `keepouts`, `dimensions`,
`gridItems`, and `otherItems`.  Schematic switches are `lockedItems`,
`symbols`, `text`, `wires`, `labels`, `pins`, `graphics`, `images`,
`ruleAreas`, and `otherItems`.

`project.files` is an array of file-state objects.  Each has a string `name`,
a boolean `open`, and `window` with integer `size_x`, `size_y`, `pos_x`,
`pos_y`, `display`, and boolean `maximized`.  `schematic.hierarchy_collapsed`
and `open_jobsets` are string arrays.  `net_inspector_panel`, `open_jobsets`,
and `git` are root members, not members of `board`.  `net_inspector_panel` is entirely UI
state: filter/grouping booleans, filter text, column-order/width/hidden arrays,
and expanded-row strings.  The `git` object contains Git integration preference
strings and an `integration_disabled` boolean; it may contain sensitive local
configuration and should not be distributed by default.

## Validation and forward compatibility

Defined numeric values should be read permissively. A strict reader may
reject a value of the wrong JSON type for a typed setting; a lenient
reader may treat that value as absent when resolving its effective
default. Do not make range
rejection a file-format rule: applications may clamp or diagnose a value when
they use it, but a lossless reader should retain it.  In particular, do not
require non-negative tuning values, constrain opacity or corner percentages,
or validate window sizes, UUID spelling, or layer names at file-read time.
Exclusion records are opaque data and should be retained verbatim.

For a minimal interoperable writer, emit `meta`, `text_variables`,
`net_settings`, and only the settings groups the application owns.  Use JSON
numbers rather than formatted dimension strings.  Do not manufacture legacy
manager lists, exclusions, or per-user UI state.  A lossless editor should
parse the complete JSON tree, update only recognized paths, preserve all other
members at every nesting level, and retain the original schema version unless
performing an explicit documented migration.

## KiCad 11 project and local-state changes

The project root remains schema 4, `schematic.meta.version` remains 1, `erc.meta.version` remains 1, and `.kicad_prl` remains schema 7. See the [commit and implementation inventory](KiCad%2011%20Format%20Changes.md).

| JSON path | Stored meaning |
|---|---|
| `board.design_settings.meta.version` | Advances from 3 to 4 with the line-width migration. In `rule_severities`, rename `text_thickness` to `line_width`. In `rules`, rename `min_text_thickness` to `min_silk_line_width`. The new key wins if both exist, and the obsolete key is removed. The numeric minimum is in mm, default 0.08. Drawing defaults such as `defaults.silk_text_thickness` keep their meaning. |
| `schematic.annotation.reused_sheet_suffixes` | Boolean, default false. Annotation can use sheet suffixes when assigning references in reused designs. |
| `schematic.annotation.increment_pasted_suffix` | Boolean, default true. Pasting a sheet can increment its suffix. |
| `erc.rule_severities.duplicate_sheet_suffix`, `ref_suffix_mismatch`, `lib_part_not_released` | ERC severity keys for reused suffix conflicts, instance references that disagree with the suffix, and an unreleased workspace part. Defaults are error, warning and warning respectively. |
| `schematic.ngspice.options` | Optional object from supported option names to strings, default empty. The nested ngspice schema remains 0. The supported names are `method`, `reltol`, `abstol`, `vntol`, `chgtol`, `trtol`, `gmin`, `gshunt`, `rshunt`, `itl1`, `itl4`, `temp` and `tnom`. Valid nonempty values contribute to the simulator-generated `.options` directive. The ordinary circuit and subcircuit exports do not add it. See [SPICE netlist export](SPICE%20Netlist%20Export.md#schematic-directives). `method` allows `trap` and `gear`, `itl1` and `itl4` take positive integers, and the other values follow SPICE numeric syntax with optional alphabetic suffixes. Do not claim KiCad 10 simulation equivalence for effective later options. |
| `workspace` in `.kicad_pro` | String `backend`, `workspace_id` and `binding`. The optional `library_sources` array carries entries with string `id`, `backend_id`, `locator`, `name`, `prefix`, and optional `pin` with string `token` and `label`. Preserve unrecognised members. Entries are keyed by backend and locator for current execution. Credentials are stripped from persisted locators. Workspace links on placed symbols use a hidden ordinary schematic field named `MDW_Part`. |
| `workspace` in `.kicad_prl` | Optional `disabled_here` Boolean, `items` and `accounts` string maps, `login_endpoint` string, `items_binding` with `backend`, `workspace_id` and `binding` strings, and `bases` mapping paths to `revision_id` and `revision_label` strings. Restore this as local state, including binding context. Current project writes remove stale project-scope `workspace.items` and `workspace.bases`. |
| `board.opacity.outside_group` in `.kicad_prl` | Numeric opacity for items outside the entered group. Default is 1. New project local opacity defaults can come from the application-wide `project_defaults.board_opacity` preferences. |
| `board.active_layer` in `.kicad_prl` | Accept the full current PCB-layer enum range. During local-state migration 3 → 4, convert the integer active layer from the legacy PCB layer IDs. Preserve the `board.visible_layers` hexadecimal mask across this migration. Separately add filled-shape visibility to a nonempty `board.visible_items` array or remove an unusable member so defaults can apply. |

Legacy 5.1 project import writes courtyard booleans in the legacy severity slots and translates them to the current missing-courtyard and overlapping-footprint severities. A true Boolean becomes `error` and false becomes `ignore`. Remove the consumed `legacy_no_courtyard_defined` and `legacy_courtyards_overlap` keys from `board.design_settings.rule_severities`. Remove the malformed keys `rule_severitieslegacy_no_courtyard_defined` and `rule_severitieslegacy_courtyards_overlap` directly under `board.design_settings`. They are discarded without interpreting them as preferences. Remove the old `hole_near_hole` severity from `rule_severities` after accepting it as a fallback for `hole_to_hole`. The current key takes precedence. Retain other severity keys. The KiCad 10 compatibility table must distinguish the wider scope of the KiCad 11 silk line-width check from a pure JSON rename.
