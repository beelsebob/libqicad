# The whole project

This is the reference for work on `qicad` itself: the public API, what
implements it, the tools and the tests, private members and all. Programs that
use the library need only the reference to the public API, made beside this one
in `docs/api`.

## Where things are

| Directory | What is in it |
| --- | --- |
| `include/QiCad` | The public API. |
| `src` | What implements it: a file, or several, for each header. |
| `src/Detail` | What the implementation shares, in the namespace qicad::detail. |
| `Tools` | The `qicad` command-line tool, the `kicad_show` example, and scripts that generate source. |
| `Tests` | The unit and performance tests. |

`docs/*.md` specify the file formats and the behaviour that the library follows;
comments name them where they apply.

## How a file is read and written

S-expressions are parsed to the nodes of qicad::sexpr, and the readers of
qicad::detail::sx, qicad::detail::pcb, qicad::detail::sch and
qicad::detail::dru make documents of those. JSON is read with the parsers of
`Detail/Reader.hpp`. Encoders go the other way, and qicad::detail::layout merges
what they write into the text that was read, so that a file keeps its layout.

## What runs in the background

A qicad::Board and a qicad::Schematic derive what takes time in jobs, which
qicad::detail::JobEngine runs on the threads of qicad::detail::ThreadPool:
a board's shown text, its spatial index, its clearances, its zones' fills and its
design rule checks; a schematic's connectivity and electrical rule checks.

## What has no description

Every type, function and variable is listed here, whether or not a comment
describes it. To see which have none, set `EXTRACT_ALL` to `NO` and
`WARN_IF_UNDOCUMENTED` to `YES` in `docs/doxygen/WholeProject.doxyfile`.
Test cases are not listed: each says in its name what it tests.
