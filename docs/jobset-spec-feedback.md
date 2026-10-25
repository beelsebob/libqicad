# Feedback on the jobset specification

Covers `Jobset File Format.md`. kicad_rw implements schema version 1,
including the answers to both rounds of questions.

## Open

None at present.

## Settled

| Question | Implementation |
| --- | --- |
| Settings schemas | Version 1 defines none. Every job's settings object is kept verbatim and is never decoded, defaulted or type-checked. The conventional `description`, `output_filename` and `output_dir` are neither required nor added. The library executes no jobs. Registration is reported (`is_registered()`), but it does not make a job runnable. |
| Wrongly typed output members | An `only` that is not an array of strings, or a `settings.output_path` or archive `settings.format` that is present but not a string, is refused strictly. Lenient reading keeps the whole output record verbatim (one bad `only` element is not dropped) and never selects jobs for it. |
| Missing `only` | Accepted. It reads as the empty array (every job) and is written as `[]`. |
| Archive format | Optional. An absent format stays absent and means `zip` (`archive_format()`). Any format string is kept and written. A folder's `format` is an unknown member, kept in `settings_extra`. Strict writing refuses a typed format on a folder. |
| Output path | Optional on reading. Strict writing refuses a missing or empty path. |
| `meta` members | Extension data: kept in `meta_extra` and written back, with no meaning assigned. |
| Id matching | Byte for byte, case-sensitive. |
| Non-canonical ids | Read as they are (empty ones included). Strict writing refuses a job or output id that is not a nonempty lower-case 8-4-4-4-12 UUID, and never re-spells or replaces it. |
| Dangling `only` entries | Kept and written, but skipped by `selected_jobs()`. |
| Empty strings | An empty job id, job type or output path is accepted on reading, because the strict-reader list does not name them. Strict writing refuses each one. |
| Minimum version | There is no earlier schema. A version that is missing, not an integer, or below 1 is refused. |
| Comments | Jobsets are plain JSON, so a comment is a syntax error. |
| Unknown output types | Refused strictly. Lenient reading keeps the record verbatim and writes it back unchanged. Strict writing refuses it. |
| Missing output id | A fresh UUID is allocated in both modes and written. The output records that this happened (`id_allocated`). |
| Duplicates in `only` | Accepted on reading (the job runs again). Refused by strict writing. |
