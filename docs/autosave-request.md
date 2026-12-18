# Request: where KiCad keeps unsaved work

A program that reads a project should be able to tell its user that KiCad holds newer, unsaved
work for it, and read that work if the user wants. We are adding a call,
`qicad::autosave::findUnsaved(projectPath)`, that lists the autosaves of a project holding work
its files do not: for each, the autosave, the file it stands for, whether that file exists, and
when the autosave was written. It only reads: it never restores, deletes or locks anything.

Reading the files once they are found is built (`ProjectContextOptions::substitutes`). Finding
them is not started, because the specification says nothing about autosaves. Nothing below says
what we believe KiCad does, so please do not read any question as a suggestion.

Please describe what is on disk, and what it means, rather than how KiCad's code produces it.
Please test with files KiCad really wrote, and say which versions each answer was tested with.
Where an answer is not known, please say so: we will report "could not look" rather than guess.
A new document, `Autosave Files.md`, would suit the answers, with the settings in it or beside the
other `kicad_common.json` settings in `Library Table File Format.md`.

## Part 1: the settings

**1.** Which members of `kicad_common.json` control autosaves and backups (the `auto_backup` group,
and any other)? For each: its type, its values and their meanings, its default, and what a
missing, wrongly typed or unknown value is taken as.

**2.** In particular, what does each value of `auto_backup.location` mean, and what does each
value of `auto_backup.format` change? One machine has `format` 1 in its 10.0 settings and 0 in its
10.99 settings. Are those different defaults, and do the two versions treat the same value alike?

**3.** Do any other files or variables affect where autosaves go: the project file, the local
state (`.kicad_prl`), `pcbnew.json`, `eeschema.json`, environment variables, or the platform?

**4.** When a setting is changed, are autosaves already written to the old place still meant to be
found, so that a reader should look in every place whatever the setting says?

## Part 2: where they are, and their names

**5.** For each location and format: which directory holds the autosaves, how is its path formed,
and is it the same on macOS, Linux and Windows? If it depends on the project's path, please give the
derivation exactly enough to reproduce: which path (as opened, absolute, or with symbolic links
resolved), its encoding and separators, whether case or Unicode normalization matters, and any
hash, its input bytes and how it is written out. One or two worked examples would settle it.

**6.** How is an autosave's file name formed from its source's? Please include names with spaces,
several dots and non-ASCII characters, and any limit or escaping.

**7.** Given an autosave, how is its source told: from its name alone, from its directory, or from
something in its contents or in a file beside it?

**8.** How are sheets in subdirectories of the project handled, sheets outside it (`../shared/a.kicad_sch`),
and two sheets with the same file name in different directories?

**9.** If the same project is opened through a symbolic link, or from a copy or a moved directory,
which autosaves belong to it?

## Part 3: what is saved

**10.** Which kinds of file are autosaved: boards, schematics, the project, custom rules, worksheets,
local state, library tables, symbol and footprint libraries? Is a file with no changes ever
written with the others?

**11.** Is an autosave a complete document in its source's format and version, readable by itself? Does
it differ from what saving would have written (its `generator`, its version, omitted or added members)?
Is it ever compressed or inside an archive?

**12.** What becomes of work never saved: a new board or sheet whose file does not exist, and an
editor opened with no project? Where is its autosave, and what does it say its source is?

**13.** Is an autosave written in place, so that a reader can meet half of one, or is it replaced
whole? Is there a temporary file, and what is its name?

## Part 4: the project's `.history` directory

**14.** What is in it, who writes it, and when? If it is a repository of another tool's, which
objects, branches, tags and references have a meaning, and what is each?

**15.** Can unsaved work be held there and nowhere else, in no file of its own? If so, how is the newest
state of a given file found, and how is it told from one that has been saved? This decides whether
our result can be a path or must be able to give contents.

**16.** Is it always in the project's own directory, or does `auto_backup.location` move it?

**17.** Are the `-backups` directory and the archives in it ever newer than the project's files, or only
copies of what was saved?

## Part 5: when one is unsaved work

**18.** When KiCad opens a project, which autosaves does it offer to recover? Does that depend on
times, contents, the lock file, or something else?
*Our plan, from the proposal rather than from KiCad: an autosave counts if it is newer than its
source, or its source is missing, and its bytes differ from the source's.* Does that miss any that
KiCad would offer, or report any it would not? In particular, can an autosave older than its source,
or with the same time, hold unsaved work, and is a file that differs only in formatting possible?

**19.** When are autosaves removed: on saving, on closing normally, on choosing to discard changes, on
declining to recover, or by age or number? Can one outlive a deliberate "discard changes", and if so
can a reader tell?

**20.** Can there be several autosaves of one source at once? Which is the newest work?

**21.** If a project has several files with autosaves, are they written together, so that using only some of
them could give a mismatched project?

**22.** While KiCad has the project open, how can a reader tell? Where are the lock files, how are they named,
what do they contain, and what does one left after a crash look like? (We will not use this in
the first version, but it would help a program word its message.)

## Part 6: versions

**23.** Which KiCad versions behave as described? Please say where 9.0, 10.0 and 10.99 differ. We look in the
10.0 settings directory unless the caller names another.

**24.** If two versions are installed, can each have autosaves of the same project, and do they use the same
places and names?

## Samples

Small samples that KiCad wrote would let us test against the real thing: for each location and format,
a project with a saved board, a changed but unsaved board, a changed sheet in a subdirectory
and a sheet never saved, with the settings file and the directories the autosaves were in. A project
name with a space and a non-ASCII character would cover question 6 as well. Please use a project
made for this, as they would be published with our tests.
