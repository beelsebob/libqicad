# Request: format revisions by KiCad release, and conversions between them

`qicad` is getting two commands. `upgrade` writes a file in the newest format
we write. `downgrade` is to write it for a given KiCad major version, in the
newest revision of its format that version supports, starting with KiCad 10.

`upgrade` is built from the specification as it stands, and questions 5 to 8
are about the places where that does not say enough. `downgrade` cannot be
started without the answers to questions 1 to 4: the specification gives each
format's revisions by date, and says that a date is not a release number, but
not which release supports which.

Please add the answers to the format documents, or to `KiCad File-Format
Conventions.md` where they are common to several. If an answer is not known,
please say so: we will refuse the conversion rather than guess.

## Part 1: KiCad 10

### 1. Its revision of each format

For each format below, which version does KiCad 10 write, and what is the
newest it opens? If that differs between 10.0.x releases, please give the
first release of each, and say which one a file "for KiCad 10" should be
written in.

| Format | Version we write |
| --- | --- |
| Board (`.kicad_pcb`) | 20260206 |
| Footprint (`.kicad_mod`) | 20260206 |
| Schematic (`.kicad_sch`) | 20261015 |
| Symbol library (`.kicad_sym`) | 20261015 |
| Worksheet (`.kicad_wks`) | 20231118 |
| Design rules (`.kicad_dru`) | 2 |
| Library tables (`fp-lib-table`, `sym-lib-table`) | 7 |
| Jobset (`.kicad_jobset`) | 1 |
| Database library (`.kicad_dbl`) | 1 |
| Project (`.kicad_pro`), root | 4 |
| Project, `net_settings` | 5 |
| Project, `board.design_settings` | 3 |
| Project, `erc` | 1 |
| Project, `tuning_profiles` | 2 |
| Project, `component_class_settings` | 0 |
| Local state (`.kicad_prl`) | 7 |

### 2. What it does with a file that is too new

For each format, when the declared version is newer than KiCad 10 supports:
does it refuse the file, open it with a warning, or not check? When the
version is one it supports but the file holds a form or a member it does not
know: does it refuse the file, or ignore the form, and is the form then lost
on saving?

### 3. What it cannot hold

For each revision later than KiCad 10's in the version tables of `Schematic
File Format.md`, `Symbol File Format.md` and `PCB File Format.md`, please say
for each construct it introduced, or changed the meaning of:

- whether a KiCad 10 file can hold it, in that form or an earlier one;
- if an earlier form has exactly the same meaning, what that form is, and the
  rule for converting to it, including any numeric conversion and its
  rounding;
- if none has, whether leaving it out changes connectivity, geometry,
  annotation, the bill of materials or only appearance.

Some entries in the tables name several constructs under a range of dates
(`20251012`-`20260326` and `20260722`-`20261015` for schematics). Please give
each construct its own date.

Where the tables give a rule for upgrading, please say whether its exact
inverse is the rule for downgrading: the image scale (`20260623`), the
thickness of bold text in symbol libraries (`20260826`), the escapes in
stacked-pin notation (`20260622`), and `in_bom` in variants (`20260306`).

### 4. Design rules and settings

- The design-rules version does not select a grammar. Which constraints,
  clauses, expression functions and properties in `Design Rules File
  Format.md` does KiCad 10 not know, and does one such rule make it reject
  the whole file or only that rule?
- Which members of the project and local-state documents does KiCad 10 not
  know, and which did it store differently? Does it keep members it does not
  know when it saves?

## Part 2: upgrading

### 5. Older placed symbols and sheets

The current schematic format requires `unit`, `body_style` and five flags on
a placed symbol.

- In which version was each introduced, and what does its absence mean before
  that? The document gives a default only for an absent body style (1).
- Was any of them, or any other member or field name of a placed symbol or a
  sheet, spelled differently in an earlier version? If so, in which versions,
  and what is the conversion?

We take an absent body style in an older file as 1, unless the symbol has a
member we do not recognise. That could be an earlier spelling, so then we
refuse to upgrade the file.

### 6. Converted instance paths

`Schematic File Format.md` says that a converted `symbol_instances` entry
keeps its whole path, which ends in the symbol's own UUID. A current entry's
path names the sheet, starts with the root schematic's UUID, and has no
symbol UUID. Our lookups compare a symbol's entries with the path of its
sheet, so a converted entry is never found.

- Does KiCad find a converted entry when it opens the upgraded file? If so,
  by what rule does it match the two kinds of path?
- If not, is there a rule for writing the current kind of path from the older
  one, and may we use it? The same question applies to converted
  `sheet_instances` entries, which end in the sheet's UUID.

### 7. References for symbols in other files

Before `20221002` the root schematic holds the references of the symbols in
every file of the project. We upgrade a file at a time, and as the document
asks, leave in the root's `symbol_instances` the entries for symbols in other
files.

- Does KiCad apply a `symbol_instances` record in a file of the current
  version to the symbols of the files below it? If it does not, upgrading the
  root loses those symbols' references, as far as KiCad is concerned.
- If so, should an upgrade of the root also write the entries into the files
  that hold the symbols? What should it do for a symbol file used by several
  projects?

### 8. Older projects and local state

`Project File Format.md` gives current versions only. It says that a reader
may accept older ones, and that a writer should keep the original version
unless it performs a documented migration. None is documented, so we refuse
to upgrade them.

For each version of the project root, of each versioned settings group, and
of the local-state document, please say what changed from the one before:
members added, with the default an older file implies; members renamed, moved
or removed; and values whose units or meaning changed. What does a settings
group with no `meta.version` mean?
