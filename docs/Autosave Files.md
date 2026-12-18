# Autosave Files

KiCad Format Documentation · Read-only discovery of unsaved work

**Evidence.** This is a clean-room specification from source inspection. The primary profiles are KiCad 10.0.9 and the 10.0 maintenance branch at 073ecb5469, compared with the 11.0 release-candidate development revision bed28eb8d8. The compatibility table covers earlier 10.0 tags and 10.99 development revisions 47c62bde and 855da262dc. No editor sessions or generated fixtures are evidence for these conclusions.

**For a reader defaulting to 10.0**, use the 10.0 configuration root. Check both plain recovery files and Git history at the selected location when the patch is unknown. Distinguish evidence of different content from what a particular version would offer. The settings directory alone does not identify the patch version.

## What a reader can promise

**A path alone cannot represent every autosave.** KiCad can keep the only recoverable copy of a board or sheet in a Git commit. A reader limited to ordinary files can report those files, but cannot certify that no other changes exist when incremental history is present and unread.

There are three distinct questions.

| Question | Evidence |
|---|---|
| Would KiCad offer recovery? | The editor’s file recovery rules or the project manager’s history rule, for the particular version and settings. |
| Does a candidate contain different bytes? | A comparison with the corresponding saved document, or verified absence of that document. |
| Was this an intentional edit that the user still wants? | The files alone cannot establish this. Even a formatting change can qualify for recovery. |

For a read-only result, retain the intended source path, source existence, storage kind, time and its meaning. A plain candidate has an actual path and modification time. A history candidate has a repository location, immutable commit ID, tree path and blob contents. The commit time describes the snapshot. Git provides no per-file write time. Keep related documents from one snapshot together.

Use **could not look** for an inaccessible location, an unresolved project identity, an unsupported repository, a changing or incomplete file, or a failed comparison. An inaccessible source is different from a missing source. An absent store at a known location is ordinary. Never create a repository, refresh an index, acquire a lock, recover, clean up or write into the project during discovery.

## Settings and locations (questions 1–5)

The relevant file is **kicad_common.json** in the versioned user settings directory, called **C** below. Dotted names refer to nested JSON members. Unknown members can survive rewriting. Their presence does not establish that the current release uses them.

| Member | Type and default | Meaning |
|---|---|---|
| auto_backup.enabled | Boolean, true | False suppresses new automatic history and plain recovery writes as well as automatic archives. Existing files can still be found. |
| auto_backup.format | Integer, 0 on fresh settings | 0 selects incremental Git history. 1 selects ordinary recovery files plus eligible timestamped ZIP backups. A timed save in mode 1 does not need a ZIP. |
| auto_backup.location | Integer, 0 | 0 stores data in the project tree. 1 uses versioned user settings storage. Applies to history, plain recovery and automatic archives. |
| auto_backup.limit_total_size | Unsigned byte count, 104857600 (100 MiB) | Retention budget for the selected backup store. Zero disables the size limit. History can be repacked during editing and trimmed on project close. This is not a per-file limit or a lifetime for adjacent autosaves. |
| system.local_history_debounce | Integer seconds, 5 | Valid range 0 through 100000. Zero stops the timed editor trigger. Positive values give a delay after changes. Interactive work can postpone it. A timer interval is not a freshness guarantee. |
The older names system.autosave_interval, system.local_history_enabled, auto_backup.backup_on_autosave, auto_backup.limit_total_files, auto_backup.limit_daily_files and auto_backup.min_interval are not registered controls in 10.0.9 or the inspected 11.0 revision. The early 10.0.0–4 settings include system.local_history_enabled, default true. Its presence alone does not identify the recovery store. Their presence in a migrated file does not select a storage mode or establish a retention limit.

### Missing and malformed values

The common settings schema is 5 in 10.0.0–1, 6 in 10.0.2–9 and 7 at the inspected 11.0 revision. Missing or unconvertible registered fields in current-schema settings take their defaults. After integer conversion, selectors outside 0–1 revert to 0 and debounce outside 0–100000 reverts to 5. Boolean fields require JSON booleans. For integer fields, a boolean can convert to 0 or 1 and a fractional number can lose its fractional part. Quoted numerals do not become numbers. An unsigned size must be nonnegative for portable input. Treat negative or overflowing sizes as invalid rather than relying on a portable fallback.

When migrating schema 5 to 6, an absent format is assigned 1 to preserve ZIP backups. Fresh settings default to 0. Migration from 6 to 7 does not change the backup format. Location defaults to 0. Thus the values 1 and 0 can arise from different migration histories within the same version. The values alone cannot establish why a user has either one.

A missing settings member differs from an inaccessible file or an unsupported schema. If the selected location cannot be determined, report that uncertainty or inspect both known locations with explicit provenance.

### Directory map

The two selectors and the following four layouts apply from 10.0.2 onwards in the inspected versions. A value of 1 in 10.0 and 0 in 10.99 selects different storage. The underlying meanings of the values are the same. In 10.0.0–1 use project-local history regardless of selector values.

Let **P** denote the directory containing the project file, **N** its basename without the final extension, **K** its path-derived key, and **R** the document path relative to P. Slashes in the table separate components.

| Configuration | Recovery data | Automatic archives |
|---|---|---|
| Format 0, location 0 | P/.history, Git path R | No periodic ZIP in this mode |
| Format 0, location 1 | C/local_history/K, Git path R | No periodic ZIP in this mode |
| Format 1, location 0 | Beside each original, with `_autosave-` before the filename | P/N-backups |
| Format 1, location 1 | C/autosave/K/R, original filename unchanged | C/backups/K |

| Platform | Standard C for 10.0 |
|---|---|
| macOS | `~/Library/Preferences/kicad/10.0` |
| Linux | `$XDG_CONFIG_HOME/kicad/10.0` or `~/.config/kicad/10.0` |
| Windows | `%APPDATA%\kicad\10.0` |

A non-empty **KICAD_CONFIG_HOME** replaces the entire parent of the version directory. For example, setting it to /config gives /config/10.0 for 10.0, /config/10.99 for 10.99 and /config/11.0 for the inspected 11.0 build. A supplied version directory already includes the version. Packaging or a customised build can change the base. **KICAD_DOCUMENTS_HOME** concerns the documents tree, including the default project directory. It does not select the modern user recovery root.

No alternative modern storage selector was found in the project JSON, local state, pcbnew.json or eeschema.json. Project identity and writability still matter. A read-only project blocks timed project-local writes. User storage permits writes outside that tree, subject to the other eligibility checks.

### Project key and identity

K consists of N, one hyphen and the **first 12 lowercase hexadecimal digits of SHA-256** over the UTF-8 bytes of KiCad’s full absolute project filename including `.kicad_pro`. There is no terminating zero, BOM, trailing directory separator or newline. Use the native path spelling, with backslashes on Windows. A legacy project or editor filename used to establish the project identity takes the modern project extension. Hash the project filename, never the sheet name or just P.

There is no additional realpath, case folding or Unicode normalisation in the key definition. An OS file chooser or an earlier opening step can already have changed the spelling. The exact spelling retained after every symlink, alias, drive-letter or Unicode opening path was **not tested**. The examples below use the exact input spellings shown.

| Exact input | K |
|---|---|
| `/work/Café Test/Café Test.kicad_pro` with each é as U+00E9 | `Café Test-c969cf122e17` |
| Same displayed path with both accents as U+0065 U+0301 | `Café Test-dfbc7f9f7627` |
| `/work/A.2/A.2.kicad_pro` | `A.2-4efeff176dfd` |
| `C:\Boards\A.2\A.2.kicad_pro` | `A.2-b28d8072cbcf` |

A move, rename or different retained alias spelling changes the user key. A copy made at a new path does not inherit the original user store. A replacement project at the old path can encounter the old store. Project-local files and history travel with a directory if included in the copy. They have no separate binding to the old absolute project path. Multiple projects sharing P can therefore share unrelated candidates.

Changing location does not provide a pointer back to the old root. KiCad’s normal lookup uses the selected location. For broader discovery, inspect both locations for each explicitly supported version and mark inactive stores separately. Do not attribute a directory by matching the stem alone. With no usable project identity, an unkeyed user directory cannot safely be assigned to a particular project.

## Plain files and document coverage (questions 6–13)

For `sub/a.b β.kicad_sch` the local candidate is `sub/_autosave-a.b β.kicad_sch`. The user candidate is `autosave/K/sub/a.b β.kicad_sch` below C. Spaces, dots and Unicode characters remain literal. No escaping, truncation or collision suffix is specified for autosaves. Filesystem length limits and naming restrictions still apply. Strip exactly one leading prefix in local storage and none in user storage. A real document with that prefix can be mistaken for a local recovery file.

The relative path supplies the source association. No embedded source field, UUID match or companion manifest is required. Two sheets named a.kicad_sch under different directories remain distinct. A sheet resolved outside P, such as ../shared/a.kicad_sch, is outside the normal snapshot scope. For directory traversal the recovery search confines resolved directories to the selected root and avoids revisiting them. This does not establish that an individual file symlink is safe to follow. A reader should prevent loops and path escapes and report an uncertain association rather than inspecting arbitrary targets.

| Document | Timed editor state | Other possible evidence |
|---|---|---|
| Native board | Named board inside the project | May be present even when clean in incremental history |
| Root and child schematics | Named, in-project sheets in the open hierarchy | A child may be the only modified document |
| Project and local state | The 11.0 incremental snapshot can include unsaved project settings. Plain editor recovery is limited to boards and schematics. | Saved .kicad_pro and .kicad_prl files may appear in disk snapshots and ZIPs. |
| Rules and library tables | In 11.0 incremental mode the project’s .kicad_dru, fp-lib-table and sym-lib-table are disk copies when present. | Absence can remove a prior entry from the snapshot. |
| Worksheets, symbol and footprint files | No live recovery buffer established by this mechanism. | On-disk files can appear in broader snapshots or archives. |

In 10.0.3 and later inspected versions, plain editor recovery normally includes only modified boards and sheets. Incremental snapshots can include clean open documents. A manual save in one editor can capture unsaved work in another. The presence of a file in a tree does not prove an edit.

**Project state differs across revisions.** At bed28eb8d8 an incremental snapshot can contain live .kicad_pro settings, including Board Setup edits, with the disk file as fallback. The .kicad_prl contribution is a disk copy. At 10.0.9, 073ecb5469 and 855da262dc, the project contribution requires a matching full project filename while the ordinary timed event supplies a directory. Do not rely on a timed .kicad_pro or .kicad_prl entry in those versions. Do not assume that a .kicad_pro blob is merely a disk copy on 11.0.

The project manager’s broader disk snapshots can include files with extensions beginning `kicad_` and the names `sym-lib-table` and `fp-lib-table`. They skip nested project directories. These snapshots are different from serialising live editor buffers.

A named file can have a recovery copy before its source exists. A filename and a project-relative association are required. An unnamed board has no such entry. A new sheet can be written by the editor itself while being created. No particular UI sequence for a never-saved sheet was verified. Incremental history requires a directory containing a .kicad_pro file. A standalone editor can infer a same-stem project path even when no project file exists. Do not infer a universal scratch directory or promise recovery of an unnamed buffer.

A board or schematic recovery payload is a complete native S-expression document for the writer version. A sheet still needs its related files to resolve the hierarchy. The ordinary generator names are `pcbnew` and `eeschema`. There is no special recovery wrapper. The generator version identifies major and minor, not the patch. Native writer versions for the inspected revisions are below.

| Writer | Board | Schematic |
|---|---|---|
| 10.0.9 and 073ecb5469 | 20260206 | 20260306 |
| 10.99 at 47c62bde | 20260728 | 20260722 |
| 10.99 at 855da262dc | 20261018 | 20261015 |
| 11.0 at bed28eb8d8 | 20261217 | 20261130 |

Reading an older source and writing a new snapshot can change version and formatting. Exact byte equality with a manual save and all save-time field differences were not established. Git object compression does not change the decoded document bytes.

In 10.0.2–9 a plain recovery file can be truncated and rewritten in place. It may be empty or incomplete during a write. At both inspected 10.99 revisions and the 11.0 revision, a temporary sibling appends `.kicad-save-<pid>-<counter>` to the target before replacement. Ignore unfinished siblings. Neither approach gives a transaction across several documents. A read-only consumer should check for concurrent changes, reject incomplete data and retry or report uncertainty.

## Incremental history and archives (questions 14–17)

### Repository contents

KiCad maintains a separate non-bare Git repository under the selected history directory. The project’s own version-control repository is unrelated. The history root can contain .git, .gitignore and README.txt. A separate lock for the repository uses the history directory name with .repo appended as its lock target. In 10.0 and at 47c62bde, a history directory can also contain ordinary working copies. At 855da262dc and bed28eb8d8 snapshots can exist solely in Git. In every profile use the committed tree to identify a coherent snapshot. Old ordinary copies beside .git may disappear during maintenance. A surviving mirror is not authoritative.

| Entry | Meaning for discovery |
|---|---|
| HEAD | Current snapshot. Resolve it to a commit. A newly initialised repository may have no commit. No particular branch name is required. |
| Commit and tree | A snapshot and its project-relative paths, with slash separators. A child belongs to the same snapshot as its parent. |
| Blob | Complete file bytes after decoding the Git object. Objects can be loose or packed. A pack’s filesystem timestamp has no recovery meaning. |
| refs/tags/Save_pcb_N, Save_sch_N, Save_project_N | Lightweight save-event tags. Numbering begins at 1 for each category and can reuse an available number. The largest suffix is not a time. |
| refs/tags/Last_Save_pcb, Last_Save_sch, Last_Save_project | Moving references to save or acknowledgement snapshots for that category. The project-wide prompt considers all matching Last_Save_* names. |
| Index, reflogs, other branches, working copies and history coordination locks | No independent indication of the current recoverable snapshot. A history coordination lock does not mean an editor is open. |

Support packed references as well as loose ones. Use the repository at the exact expected location. Parent-directory Git discovery risks reading the user’s unrelated source repository. Read object bytes without checkout, filters or hooks. A missing object, inconsistent references or inaccessible repository makes the result incomplete. Paths that escape the project, symbolic links and submodules are not ordinary document blobs.

Timed snapshots, manual saves, project close and recovery decisions can all affect history. Identical content need not produce a new commit. A save can mark an existing snapshot or change its message. A first automatic snapshot identical to disk can leave no commit. A commit message alone is insufficient evidence of an unsaved edit.

### What the project manager offers

For active incremental mode, the recovery unit is **the HEAD commit as a whole**. With a valid HEAD and no usable previous save time, recovery is offered. Otherwise the HEAD committer timestamp must be strictly later than the greatest committer timestamp among the commits targeted by Last_Save_* tags. Git times here have second precision. Two different commits in one second can tie. The test does not compare source mtimes, file bytes, tag file dates or commit ancestry. A damaged repository should be reported separately from a valid repository with no save tags.

For a document-level view, compare each relevant HEAD blob with its project-relative source. Use the same commit ID across the whole read. Missing tree entries do not imply deletion or justify silently substituting older revisions. A blob inherited from a parent can be much older than HEAD. Tracking the last change along the parent chain can give a revision time, never the original file’s write time.

**Example.** The schematic changes at 10:01. A board save at 10:02 captures both editors and moves Last_Save_pcb to HEAD. The schematic blob can still differ from disk. The project prompt sees equal times and need not appear. Conversely, an untagged HEAD can trigger recovery even after an external tool has made the disk files identical. Report the project decision separately from the list of differing files.

### Archives

An automatic archive normally has the name `N-YYYY-MM-DD_HHMMSS.zip` in the mapped backup directory. Project saves and close can provide backup opportunities. An unchanged archive can be discarded. The archive is a selection of files present on disk at collection time. Its timestamp can be later than a document’s timestamp without representing an unsaved edit. The archive cannot directly capture an edit that existed only in memory.

There is an important exception for forensic searches. The archive selection admits visible native board and sheet filenames by extension, including prefixed recovery files already on disk. A ZIP could retain a separately named recovery file after it was removed from the project. Hidden history directories are excluded. A ZIP member is not a current recovery candidate merely because it exists. Do not silently replace an ordinary source with an archived version.

## Recovery, cleanup and concurrency (questions 18–22)

### Ordinary recovery files

The board and schematic editors look when opening an existing document. From 10.0.5 onwards in the inspected releases, this search is independent of the current format and enable flag. A leftover plain file can therefore be offered while incremental history is active or new automatic writes are disabled. Opening a new document does not itself invoke this check. The manager opening the project is a separate event. A board editor considers .kicad_pcb and a schematic editor considers .kicad_sch, with case-insensitive extension matching. The search recurses. In project storage it ignores directories named .history or ending in -backups and requires the literal filename prefix. User storage uses the entire relative name beneath the keyed directory.

The search does not require a match to the opened board’s stem or membership in the current sheet hierarchy. It can see another project under the same tree. The normal case has the opened root document in P. When opening a nested sheet independently, the opened file’s directory and the active project can differ. Never assert ownership solely from a recursive hit.

| Source and candidate state | Ordinary recovery |
|---|---|
| Source absent | Eligible even without a comparison. A missing child can be discovered when opening an existing root. |
| Source exists, candidate later and bytes differ | Eligible, including whitespace-only changes. |
| Source exists, candidate later and bytes identical | Ineligible. |
| Source exists, candidate equal in time or older | Ineligible even if bytes differ. |
| Source time unavailable or content unreadable | KiCad can treat an unavailable source time as missing or a failed comparison as unequal. A read-only library should report uncertainty. |

The proposed **missing, or newer and byte-different** rule agrees with the regular readable-file test from 10.0.4 onwards in the inspected releases, provided candidate discovery and timestamp granularity agree. Subsecond comparisons were not tested. File copies, clock skew, sync tools and coarse timestamp resolution can all hide real work or make stale work appear new. History follows the separate commit-time rule above.

### What survives

| Event | Plain files | Incremental history |
|---|---|---|
| Successful manual save | Removes matching recovery files for the board or sheets actually saved, regardless of their time. | Can record state from both editors and advance the saving category’s tags. |
| Normal editor close or discard | Cleanup targets currently modified documents. A previous deferred file for a clean document can remain. | Discard can record an earlier saved tree as a new event. Older snapshots can survive. |
| Normal project close | Deferred plain files can remain. | Pending writes finish. If HEAD qualifies, the manager attempts a disk snapshot and marks a project save. Retention can trim history. |
| Accept recovery | Successful copies replace the chosen source files and remove their recovery copies. | The selected tree is overlaid on disk and a project save is recorded. |
| Keep current or decline | Keeping current deletes selected plain copies. Cancelling the dialog or leaving entries unselected preserves them. | Declining project restore requests a snapshot of disk and advances the project save marker. |
| Keep both | Creates a sibling named `stem.recovered.YYYY-MM-DD_HHMMSS.ext` using the recovery timestamp, with .1, .2 and so on before the extension on collision. Successful copies consume the selected recovery files. | No equivalent per-file choice in the manager’s initial history prompt. |
| Crash, failed cleanup or changed location | Copies may persist. No general age or count expiry was found for plain files. | Old commits may remain retrievable until history maintenance removes them. |

No reliable discard flag exists on a plain document. Even a saved-history marker can describe a whole tree containing edits from another editor. The schematic discard category can be spelled `Schematic` while ordinary saves use `sch`. Do not assume that every discard has a matching save tag or leaves a detectable record.

There is one normal plain destination per source per location. Several versions, old locations, copied trees and historical commits can yield multiple candidates. A commit at the tip is authoritative for that repository’s current snapshot. No ordering across stores establishes user intent. Keep competing versions distinct and identify their provenance. A group of plain files has no shared transaction identifier. Combining a changed parent with an old child, or vice versa, can create a hierarchy that never existed. Treat a missing referenced sheet as a dependency issue.

### Lock files

For the project, board and opened root schematic, look beside the file for a leading tilde and a final .lck, retaining the complete original filename. Examples are `~Café Test.kicad_pro.lck`, `~Café Test.kicad_pcb.lck` and `~Café Test.kicad_sch.lck`. A separate lock for every child sheet is not required.

The JSON record carries string members `username` and `hostname`. The 10.0.9 record and the older 10.99 revision 47c62bde lack the opaque ownership string `token` present at 855da262dc and bed28eb8d8. There is no reliable liveness timestamp or crash indicator. A crash can leave the ordinary record unchanged. Lack of a lock does not establish that an editor is closed, particularly on read-only storage. An empty, partial or unrecognised record is inconclusive. “A KiCad lock file is present” is defensible. “KiCad is running” is not established by that observation. Do not use the lock as a recovery filter.

## Version scope and coexistence (questions 23–24)

| Version | Discovery and recovery behaviour |
|---|---|
| 10.0.0–1 | Project-local .history can hold edits. Timestamped ZIP backups can coexist. No format or location selector. |
| 10.0.2 | Introduces both selectors. Plain recovery can include clean documents. ZIP-mode recovery checks absence or strictly later modification time, without the later per-editor extension filter or byte comparison. |
| 10.0.3 | Limits ordinary recovery by editor extension and filters clean documents on write. A newer byte-identical file can still qualify. |
| 10.0.4 | Adds byte comparison. In 10.0.2–4 the editor checks plain files in ZIP mode. The project manager can still check an existing history at the selected location independently of the format. |
| 10.0.5 | The manager’s history prompt requires enabled incremental history. Editors can discover leftover plain files at the selected location even when the format has changed or automatic writes are disabled. |
| 10.0.6–9 and 073ecb5469 | Retain those criteria. Recursive discovery adds directory loop and root confinement checks from 10.0.6. |
| 10.99 | Both inspected revisions share the selector meanings and byte comparison. Ordinary history mirrors, lock records and native document versions differ between revisions. |
| 11.0 development at bed28eb8d8 | Same selector meanings and ordinary recovery test. An explicit editor Revert removes matching recovery files for the requested document extensions without offering recovery. Live project settings can participate in incremental snapshots. |

The project history decision in all inspected 10.0 releases uses the HEAD commit time and Last_Save_* target times. The plain-file time and byte rule cannot replace it. The 9.0 series is outside this 10/11 comparison.

Project-local names have no version component. Installations using the same layout can overwrite the same recovery file or share history. User stores are separated by version directory and project key. A 10.0-only search misses 10.99 and 11.0 user stores. A caller-supplied settings directory should be identified explicitly in results.

### Acceptance evidence

The cases below are predictions from the source. They are unsuitable as independent proof of placement. A capture for each format/location pair would need an isolated original project, the exact build and settings, the absolute project path as opened, source and recovery timestamps, and either the untouched recovery files or the complete history including hidden Git data. No genuine editor capture accompanies this specification. The earlier constructed archive is excluded.

## Source-derived conformance cases

These are independent expected outcomes, not captured editor sessions.

| Situation | Expected outcome |
|---|---|
| A missing in-project child has a plain recovery file. The saved root still exists. | Opening the root can offer the child. |
| A later plain copy has identical bytes. | No ordinary recovery offer. |
| An older or equal-time plain copy has different bytes. | No ordinary recovery offer. The difference may still matter to a forensic reader. |
| A newer plain copy differs only in whitespace. | Eligible for the ordinary recovery prompt. |
| Two child directories contain the same filename. | The relative directories distinguish the sources. |
| Location changes while an old recovery file remains. | Normal discovery uses the newly selected root. A broader scan can label the former root separately. |
| HEAD contains an edited sheet, no history worktree copy exists and no save tag exists. | The manager can offer the snapshot in enabled incremental mode. The sheet is available as a blob. |
| HEAD and the newest save target are different commits within one second. | Equal committer times suppress the history prompt. |
| A board save tags HEAD while the sheet in that snapshot differs from disk. | The project prompt can be suppressed even though the sheet bytes differ. |
| A history object cannot be read. | Report incomplete inspection. Do not treat the unreadable document as absent. |
