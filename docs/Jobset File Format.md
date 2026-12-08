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
| PCB checking and export | pcb_drc, [pcb_export_3d](STEP%20Export.md#export-settings), pcb_export_dxf, [pcb_export_drill](Drill%20Export.md#settings), pcb_export_gencad, [pcb_export_gerbers](Gerber%20Export.md#export-settings), pcb_export_hpgl, pcb_export_ipc2581, pcb_export_ipcd356, pcb_export_idf, pcb_export_odb, pcb_export_pdf, pcb_export_png, pcb_export_pos, pcb_export_ps, pcb_export_specctra_dsn, pcb_export_stackup, pcb_export_stats, pcb_export_svg, pcb_render |
| Schematic checking and export | sch_erc, sch_export_bom, pcb_export_bom, [sch_export_netlist](Netlist%20Export.md#scope-and-inputs), sch_export_plot_dxf, sch_export_plot_hpgl, sch_export_plot_pdf, sch_export_plot_png, sch_export_plot_ps, sch_export_plot_svg |
| Comparison and inspection | fp_diff, gerber_diff, gerber_export_png, gerber_info, pcb_diff, sch_diff, sym_diff |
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
interchange without pretending that a version-1 container documents KiCad's
application-specific job options.

### `sch_export_plot_pdf` settings

The current KiCad schematic-PDF job recognizes the following settings.  They
are an execution schema for that job implementation, not a change to the
generic jobset preservation rule above.  A reader for another implementation
must preserve unfamiliar settings rather than assign them these meanings.

| Setting | Type and default | Effect |
| --- | --- | --- |
| `format` | string, `"pdf"` | The plot format. The `sch_export_plot_pdf` job fixes it to PDF; retain an inconsistent stored value but do not treat it as a request for a different job type. |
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
