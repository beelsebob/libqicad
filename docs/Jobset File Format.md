# KiCad Jobset File Format

## Scope

A KiCad jobset is a UTF-8 JSON document normally stored with the extension
.kicad_jobset. It lists manufacturing, checking, export, comparison, and
special-purpose jobs, then defines one or more destinations to which the
selected jobs write their results.

This file is configuration data. It does not embed a board, schematic,
footprint, or symbol library. A job runner supplies the active project and
the design files to which a job type applies.

Shared terminology for strict reading, lossless preservation, JSON encoding,
versions, and extension data is defined in [KiCad File-Format Conventions](KiCad%20File-Format%20Conventions.md).

The current schema version is 1.

## Top-level object

The root is a JSON object with these members:

| Member | Required | Type | Meaning |
| --- | --- | --- | --- |
| meta | Yes | object | Schema metadata. |
| jobs | Yes | array | Ordered job records. |
| outputs | Yes | array | Ordered destination records. |

meta contains the required typed member version. In current output its value
is the integer 1:

    "meta": { "version": 1 }

A reader must reject an absent, non-integer, or value-less-than-one version.
There is no earlier jobset schema. A version greater than 1 is
forward-compatible input only when the caller has elected to preserve unknown
data and avoid a destructive rewrite. A writer emits version 1. Other members
of meta are extension data: retain them without assigning semantics. Their
presence does not make a version-1 document malformed.

JSON permits insignificant whitespace and ordinary JSON escapes. Object-member
order is not meaningful, while the order of jobs, outputs, and each output's
only array is meaningful as described below. A canonical writer uses UTF-8
JSON, no byte-order mark, and conventional JSON string escaping.

## Job records

Each element of jobs is an object:

    {
      "id": "UUID",
      "type": "JOB-TYPE",
      "description": "TEXT",
      "settings": { ... }
    }

id, type, and settings are required. description is optional and defaults to
the empty string. A canonical id is a nonempty, lower-case UUID in 8-4-4-4-12
form. KiCad generates a fresh UUID for a new job. Job IDs must be unique
because outputs select jobs by ID. A permissive reader may retain a
non-canonical nonempty ID, but a canonical writer must reject it rather than
change its spelling: changing an ID would also require an atomic rewrite of
every output's only entries.

type selects the job's settings schema and execution behavior. It is a
nonempty, exact, case-sensitive string. settings must be a JSON object. A job's
description is presentation text: when empty, the application presents the
job type's default localized description instead.

Every emitted KiCad job currently includes settings.description, normally an
empty string. Jobs that write a file normally include settings.output_filename;
jobs that write a directory normally include settings.output_dir. These are
conventions, not required envelope members.

The job records run in jobs-array order unless an output's only list specifies
a different order.

### Current registered job types

The following type strings are registered by the documented KiCad build:

| Family | Type strings |
| --- | --- |
| PCB checking and export | pcb_drc, [pcb_export_3d](STEP%20Export.md#export-settings), pcb_export_dxf, [pcb_export_drill](Drill%20Export.md#settings), pcb_export_gencad, [pcb_export_gerbers](Gerber%20Export.md#export-settings), pcb_export_hpgl, pcb_export_hyperlynx, pcb_export_ipc2581, pcb_export_ipcd356, pcb_export_idf, pcb_export_odb, pcb_export_pdf, pcb_export_png, pcb_export_pos, pcb_export_ps, pcb_export_specctra_dsn, pcb_export_stackup, pcb_export_stats, pcb_export_svg, pcb_render |
| Schematic checking and export | sch_erc, sch_export_bom, pcb_export_bom, [sch_export_netlist](Netlist%20Export.md#scope-and-inputs), sch_export_plot_dxf, sch_export_plot_hpgl, sch_export_plot_pdf, sch_export_plot_png, sch_export_plot_ps, sch_export_plot_svg |
| Former comparison and inspection registrations | fp_diff, gerber_diff, gerber_export_png, gerber_info, pcb_diff, sch_diff, sym_diff. These records are unsupported for jobset execution at the reviewed KiCad 11 revision and were not registered jobset types in the stable KiCad 10 releases checked (10.0.0–10.0.9). |
| Special operations | special_archive, special_copyfiles, special_execute |

The HPGL type strings are registered as deprecated but remain compatible
input. A build can register further job types; therefore a reader must not
infer semantics from a prefix such as pcb_ or sch_.

### Job-settings conformance boundary

Schema version 1 defines the job envelope, but it does **not** define a
portable schema for the settings object of any registered job type. The type
registry identifies jobs offered by one KiCad build; it does not make their
private option sets part of this file-format contract. In particular, this
document does not define the members, value domains, or defaults of the
settings objects for pcb_drc, exports, plots, renderers, comparisons, or
special jobs.

Consequently, a clean-room reader must treat every job settings object as
opaque JSON unless it has a separately specified execution schema for that
exact job type and application version. It retains the complete object,
including its unknown members, and marks the job unavailable for execution.
It may execute a job only after the caller supplies a complete schema and
implementation for that type. A missing setting is therefore not a generic
file-format error; its meaning belongs to that external execution schema.

The conventional description, output_filename, and output_dir names above
must likewise be preserved rather than inferred or defaulted by a generic
jobset reader. This rule intentionally means that registration of a type name
alone is not sufficient to call that type “supported.” It guarantees lossless
interchange without treating the version-1 envelope as an execution schema.

For an exact KiCad 10.0.0 execution-compatibility check, verify the saved
job's effective settings, including defaults for omitted keys. Check the
documented JSON type and applicable value domain of every present setting.
A known wrong type blocks exact mode as an invalid setting. An unsupported
enum value or an unverified coercion also blocks an exact claim. An omitted
key uses its default. Do not silently give that default to an invalid
present value. Permissive pass-through may preserve the original value
with a diagnostic, subject to the jobset envelope's own validation.

A valid non-default value passes the settings check when the source
and baseline support that option with the same meaning for that value.
Use the documented common behavior to establish this once for a value
domain. There is no need to test every value in that domain separately.
A shared key and JSON type alone do not establish that its meaning,
units, or dependencies agree. Flag a difference or an unverified
interaction when it affects the saved selection.

If there is no applicable execution schema or equivalent evidence for that job and
its settings, mark the job unverified, even if KiCad registers its type.
Exact execution compatibility then fails. A job known to be unavailable
in the target is unsupported. In a permissive pass-through, keep the job
record and its settings with a warning. A container-only check can instead
report preservation of the job record, with no claim about execution.

### `pcb_export_ipc2581` settings

The `pcb_export_ipc2581` job stores its export options under
`jobs[].settings`. Check these options when targeting KiCad 10.0.0
even if the jobset already has schema version 1. The stored job
options do not come from the project's IPC-2581 dialog preferences.

These are all the recognized KiCad 10.0.0 keys inside this job's
`settings` object:

| JSON member | Type and default |
| --- | --- |
| `description`, `output_filename` | Strings, empty by default. Omitted or empty output name lets the job choose its board-derived filename. |
| `drawing_sheet` | String, empty. |
| `units` | `"mm"` (default) or `"in"`. |
| `version` | IPC revision `"C"` (default) or `"B"`. |
| `precision` | Integer, default `6`. |
| `compress` | Boolean, default `false`. |
| `bom_rev` | String, empty. An empty value falls back to the project IPC-2581 BOM revision and then its schematic revision setting. |
| `field_bom_map.internal_id`, `field_bom_map.mfg_pn`, `field_bom_map.mfg`, `field_bom_map.dist_pn`, `field_bom_map.dist` | Strings, each defaulting to empty. These are literal dotted keys directly under `settings`. |

The file job uses `output_filename`. The top-level job description is
a separate envelope member. A nested `field_bom_map` object is not the
saved job mapping. Check any key outside the baseline list before
claiming equivalent execution. Use the following checks for the known
later execution settings:

| Setting | Equivalent to the KiCad 10.0.0 job |
| --- | --- |
| `data_set` | Absent or `"userdef"`, with legacy sections. Some development builds used `mode` instead. The newer job uses that alias only if `data_set` is absent. An absent or empty alias or the case-insensitive value `USERDEF` selects the legacy mode. |
| `sections`, `custom_sections` | Default selection from the legacy mode, or a selection equivalent to the legacy section set `KBCASUMPLRDOIEF`. The default is represented by absent or empty `sections` with `custom_sections` absent or `false`. Empty `sections` with `custom_sections: true` is an explicitly empty selection. |
| `net_names`, `ref_des` | Absent or `"include"` for each. Anonymizing nets or omitting reference designators changes output. |
| `check_zones` | Absent or `false`. `true` requests a zone refill before export. |
| `variant_names` and legacy `variant` | An empty effective selection leaves the board's active variant unchanged. The newer job uses the first string of `variant_names`, or the legacy `variant` if that list member is absent. A nonempty selection has no saved job option in 10.0.0. KiCad 10.0.2 and later point releases checked accept a single saved `variant` string. |

The table gives exact defaults for valid option values. Verify a
non-default option against the effective baseline output before
omitting it. A schema-1 pass-through is a transport operation. To
claim the job can execute equivalently, apply the [settings compatibility
rules](KiCad%20File-Format%20Conventions.md#settings-conversion-to-kicad-10).

### `sch_export_plot_pdf` settings

The current KiCad schematic-PDF job recognizes the following settings.
The KiCad 10.0.0 differences are listed after the table. Preserve
unfamiliar settings in ordinary lossless editing.

| Setting | Type and default | Effect |
| --- | --- | --- |
| `format` | string, `"pdf"` | The job defaults to PDF. A different recognized value can affect dispatch even under this job type, so verify inconsistent records before claiming PDF compatibility. |
| `output_filename` / `output_dir` | string | Normal job destination convention. A PDF job writes one multipage PDF when its output is a file. |
| `drawing_sheet` | string, empty | A worksheet-file override. A nonempty, successfully loaded path takes precedence over the project's schematic drawing-sheet setting. |
| `plot_all` | Boolean, `true` | Plot every sheet instance. When false and `sheet_path` is absent, the interactive runner plots its current sheet. |
| `sheet_path` | string, empty | A serialized sheet UUID path for single-sheet mode when `plot_all` is false. |
| `plot_drawing_sheet` | Boolean, `true` | Include the resolved worksheet/title block on each output page. |
| `black_and_white` | Boolean, `false` | Disable colour output. |
| `show_hop_over` | Boolean, `false` | Enable wire/bus hop-over bridges for the plot. A positive project `drawing.hop_over_size_choice` is also required for visible bridges. See [Wire and bus hop-overs](Schematic%20File%20Format.md#wire-and-bus-hop-overs). |
| `page_size` | `"auto"`, `"A4"`, or `"A"`; `"auto"` | `auto` uses each screen's stored paper. `A4` and `A` use that size with the screen orientation and scale the schematic to fit. |
| `use_background_color` | Boolean, `true` | In colour output, paint the schematic page area with the selected theme's background colour before plotting items. |
| `min_pen_width` | integer internal unit, `847` | Minimum plotted pen width. It is a renderer/output setting, not a schematic-file line-width conversion. |
| `color_theme` | string, empty | The name or path resolved by KiCad's colour-settings loader. It selects the rendering stylesheet; it does not modify stored colours. |
| `pdf_property_popups` | Boolean, `true` | Add PDF property-menu annotations for eligible symbols, labels, and sheets. |
| `pdf_hierarchical_links` | Boolean, `true` | Add PDF links between a sheet symbol/sheet pin and its child page, and between a hierarchical label and its parent page. It takes precedence over a property popup for that same navigation target. It does not control the PDF page outline, which the native PDF writer creates regardless. |
| `pdf_metadata` | Boolean, `true` | Populate PDF metadata, including resolved author and subject where available. |
| `variant_name` | string, empty | Select one named schematic variant. An empty value uses the unqualified/default state. |
| `variant_names` | array of strings, empty | Command/API multi-variant input. The current job handler uses the first entry when `variant_name` is empty. |

Current jobset output does not have a persisted `plot_pages` list.  A caller
that exposes such a selection must treat it as an application/API extension;
the native plotter can filter by stored page number, but the current jobset
parameter registry does not serialize that list.  Older or unrelated plot
keys, including HPGL-specific keys sometimes retained in a job object, are
opaque for a PDF job and must be preserved.

#### KiCad 10.0.0 schematic-PDF jobs

The complete baseline settings list is `description`, `output_filename`,
`format`, `drawing_sheet`, `plot_all`, `plot_drawing_sheet`,
`black_and_white`, `show_hop_over`, `page_size`, `use_background_color`,
`min_pen_width`, `color_theme`, `pdf_property_popups`,
`pdf_hierarchical_links`, `pdf_metadata` and `variant_name`.
The baseline registers this job as a file job. `output_dir` is not an
output setting of that registration. The defaults for the common plot
settings are those in the table. The two file-job strings `description`
and `output_filename` default to empty. A generated filename is then
derived from the schematic. Use `"pdf"` or omit `format` for ordinary
PDF output.

`sheet_path` and `variant_names` are later jobset members. Empty
`sheet_path` and an empty `variant_names` list are equivalent to
omission. An explicit `sheet_path` is inactive when `plot_all` is true.
For single-sheet mode, a nonempty path has no saved baseline equivalent
unless the baseline's current-sheet selection is proven to pick the
same instance. An array variant choice can be written as `variant_name`
when that scalar yields the same effective variant for this job.
A valid nonempty `variant_name` takes precedence over a well-typed
`variant_names` list in the current job, even when the list is nonempty
or names a different variant. Preserve the scalar in the KiCad 10.0.0
job and omit the list exactly. There is no list-versus-scalar comparison
to make in that case. If the scalar is empty or absent, the selected
list entry must be representable by the baseline scalar with the same
effect. Neither version's jobset saves a `plot_pages` list.

The baseline and current PDF jobs both support non-default options
such as `black_and_white: true`, a valid `drawing_sheet` override,
and `plot_all: false`. Keep them within their shared semantics.
For `plot_all: false`, check any explicit `sheet_path` as described
above. A worksheet override also requires an available, compatible
worksheet when verifying the complete job output.

The same principle applies to IPC-2581. For example, `units: "in"`
and `version: "B"` keep their meanings and can pass the exact
settings check. Apply the later-option checks separately. The
settings check establishes equivalence of the requested options.
The generated output also depends on the input design, project,
and selected KiCad release.

## Output records

Each element of outputs is an object:

    {
      "id": "UUID",
      "type": "folder" | "archive",
      "only": [ "JOB-UUID", ... ],
      "description": "TEXT",
      "settings": { ... }
    }

id, type, and settings are required in current output. only is optional on
input and defaults to an empty array. description defaults to an empty string.
Older development files can omit id; a
compatibility reader allocates a new UUID for the in-memory output, but cannot
reproduce the original missing identity on canonical output.

Output IDs must be unique. A destination description is display text; an empty
description is shown using the type's default label.

There are two current output types:

| Type | Canonical settings | Semantics |
| --- | --- | --- |
| folder | output_path string | Copy each selected job's generated output tree into this directory. |
| archive | output_path string; optional format string | Package each selected job's generated output tree into a ZIP archive. format defaults to zip; current KiCad treats zip as the only archive format. A missing .zip suffix is added when executed. |

The types in this table are normative when the corresponding member is
present. only, when present, must be an array whose elements are strings.
settings.output_path, when present, must be a string. The optional archive
settings.format, when present, must be a string; its only current meaningful
value is zip. A wrong JSON type is not extension data: a strict reader rejects
the output record. A lenient lossless reader retains that complete record
verbatim, reports it as unavailable, and does not execute or normalize it.

An unknown output type cannot be executed. Because the current file format has
no opaque output handler for it, a strict reader must reject it; a lenient
reader may retain the object without execution support and must not rewrite it
canonically.

## Selection and ordering

only controls which jobs are dispatched to one output:

| only value | Selected jobs |
| --- | --- |
| Empty array | Every job, in jobs-array order. |
| Nonempty array | Each listed existing job, in only-array order. |

ID comparison is byte-for-byte and case-sensitive. A job ID absent from jobs
is a dangling selection: retain and write it, but skip it during execution.
This permits a temporarily removed job to be restored without losing output
configuration. Repeating an existing job ID repeats that job in the selected
sequence; canonical writers should reject duplicate IDs in only because
duplicate execution is rarely intended.

One job can appear in any number of output records. The same job configuration
is run separately for each selected destination. Its configured filename or
directory is resolved beneath the destination's temporary output collection
unless the job's output path is absolute.

output_path and job output paths can contain the project's normal path and
text variables. They are resolved at execution time against the active
project. An unresolved variable or an unusable destination path is an
execution failure, not a JSON parsing failure.

## Validation and writing

A strict reader rejects non-object roots; malformed JSON; an absent,
non-integer, or less-than-one schema version; jobs or outputs of the wrong JSON
type; a job lacking id, type, or an object settings value; an output lacking
type or an object settings value; duplicate job or output IDs; and an output
with an unknown type. It also rejects a present only that is not an array of
strings, and present folder/archive output_path or archive format values that
are not strings. It performs no generic type validation inside job settings.
It accepts a missing `only` member as the empty array, missing archive format
as zip, preserved meta extensions, and dangling only entries.

A compatibility reader keeps unknown job types and their complete settings
objects. It should report them as unavailable rather than treating them as a
known export. It may allocate an in-memory output ID for an old record that
lacks one.

A canonical writer emits meta.version 1, all required job and output members,
and empty description strings when no custom description is stored. It
preserves the jobs and outputs array order. It rejects an empty job ID, job
type, or destination output_path, and rejects a non-canonical ID rather than
silently lower-casing it or allocating a replacement. It must not claim that
an unknown job or output type is runnable. A lossless writer must preserve
unknown job settings and unknown job records; a normalizing writer must report
before omitting any such material.

## KiCad 11 jobset changes

The envelope stays at `meta.version: 1`. Use the reviewed application’s execution schema when interpreting a settings object.

| Job | Member or execution change |
|---|---|
| `pcb_export_hyperlynx` | New registered export with no additional format-specific settings. Default output is the board basename with `.hyp`. |
| PCB plot jobs using the common plot settings | Optional Boolean `all_copper_layers`, default false. When true, add all board-enabled copper layers to the explicit layer list, in plotting stackup order. For input lacking this member, the old list containing the complete copper-layer mask implies true. Apply the same rule to single-file and multi-file Gerber. |
| `pcb_export_png` | Optional `color_theme` string. Use it as the requested plot theme. An empty value uses the normal current theme selection. |
| `pcb_drc` | Optional `variant` string, default empty. Feed the selected variant into the schematic-parity check and rule execution where relevant. |
| Schematic plot jobs | The scalar `variant_name` and list `variant_names` are existing settings. For plots use a nonempty scalar first, then the first item in the list. The loader also supplies the stored scalar to the job’s output-path variable resolver when present. The plotting choice and path substitution should be tested independently. |
| `special_execute` | Existing command strings can expand `${KICAD_PYTHON}`, `${KICAD_PROJECT_PCB}` and `${KICAD_PROJECT_SCH}`. Defined environment/project variables can override these additions. The runner also makes its KiCad tool directories available on PATH. The empty log-path default is computed at execution and left empty in the settings. A log path naming a directory gets the default log filename within it. |

A job’s resolved path does not overwrite an empty configured output path. Honour explicit absolute drill output directories. For schematic plot, netlist, BOM or ERC output naming, an existing directory or a path with a directory separator receives the job’s normal filename. PCB plot, drill and position exports use the board path for their board-relative output. A nonempty live PCB job variant supplies `${VARIANT}` when expanding the path. If no job value is provided, retain the project-defined variant variable fallback. The jobset edit/execute paths at this revision drop registrations for the comparison and Gerber inspection jobs listed above, though the CLI still supports their operations. An interchange tool should retain the original unknown job record and disable execution where there is no registered type.

Compare effective values and behaviour before declaring a KiCad 10 conversion exact. A false `all_copper_layers` with a list that would enable the legacy implicit all-copper mode needs special handling. See the [implementation checklist](KiCad%2011%20Format%20Changes.md).

### KiCad 10 comparison and inspection job records

The seven type strings in the former-registration row have no KiCad 10 jobset execution schema. CLI availability is separate. A round-trip reader can retain the complete record as opaque data and mark it unavailable for execution. Exact conversion for KiCad 10 must report the job as unsupported for execution even if all of its settings can be preserved. A pass-through copy preserves the data but cannot establish an executable equivalent.
