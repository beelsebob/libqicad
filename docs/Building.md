# Building, testing and documenting qicad

The [README](../README.md#installing) has the short version.


Requires CMake ≥ 3.25, a C++23 compiler with `<expected>`, nlohmann_json ≥ 3.11
(found with `find_package`, or downloaded when `QICAD_FETCH_JSON=ON`), libpng
(reading and writing PNG images), libjpeg (used only to read image resolution
when old schematics are upgraded), FreeType, HarfBuzz and Fontconfig (used only by
`Font::measureText`), ICU's common library (Unicode case mapping in
rendered-text arithmetic), libgit2 ≥ 1.5 (repository information in rendered
text, and cloning libraries; found with pkg-config), and libcurl and libarchive ≥ 3.3
(downloading and unpacking libraries; on macOS Homebrew's libarchive is found
automatically), and SQLite 3 (the symbol index; macOS's own is used).

```bash
cmake --preset release
```

```bash
cmake --build --preset release && ctest --preset release
```

The presets (`CMakePresets.json`) need Ninja. `release`, in `build/release`, is what the tests
normally run against, with all the effects of optimisation. `debug`, in `build/debug`, is
unoptimised, with assertions, for finding out what is going on. Without a preset or a build
type, CMake builds Release.

A release build holds the unit tests to a time limit: each case may take at most 0.5 s, and
all of them 0.2 s on average (`Tests/CMakeLists.txt`). `qicad_tests` prints how long each case
took and lists the slowest; `qicad_tests NAME` runs only the cases whose names contain `NAME`.

The performance tests are left out of those runs. Run them when a change may affect speed, all
of them or one area's (`brep`, `clearances`, `copper`, `designRules`, `drawing`,
`spatialIndex` or `zoneFill`):

```bash
ctest --preset performance
```

```bash
ctest --preset performance -R performance_zoneFill
```

The tests read the PDFs the library draws back with PDFium, which they build from the
submodules `ThirdParty/pdfium`, `ThirdParty/dragonbox` and `ThirdParty/fast_float`
(`git submodule update --init ThirdParty/pdfium ThirdParty/dragonbox ThirdParty/fast_float`)
with abseil, Highway, HarfBuzz's subsetter, ICU, FreeType, libjpeg and zlib, and Clang or
GCC. Without them those checks are left out; the library does not use PDFium.

Options: `QICAD_BUILD_TESTS`, `QICAD_BUILD_TOOLS`, `QICAD_WARNINGS_AS_ERRORS`
(default on), `QICAD_USE_CONDA` (default off: conda environments on PATH are
not searched for dependencies), `QICAD_FETCH_JSON`, `QICAD_WITH_JPEG` (default on; when off, JPEG images in
old schematics keep their stored scale), `QICAD_WITH_FONTS` (default on; when
off, `Font::measureText` fails with `RenderingFailed`), and `QICAD_EVENT_LOOP`, the event
loop that calls the functions given to `startJob()`: `COCOA` (the default on Apple systems),
`WIN32` (on Windows), `GLIB` (for GTK, and most Qt programs on Linux; it needs GLib, which is
under the LGPL) or `NONE` (the default elsewhere). The library installs a CMake package:
`find_package(qicad)` → `qicad::qicad`.

## Building on Windows

With Visual Studio 2022 or its Build Tools, with the C++ tools for the processor (x64 or ARM64)
and a Windows SDK. Only ARM64 has been tested. Git, CMake and Ninja can come from winget:

```bat
winget install Git.Git Kitware.CMake Ninja-build.Ninja
```

[vcpkg](https://vcpkg.io) builds the libraries, which takes about half an hour the first time. Put
it somewhere with no spaces in its path, which some of them cannot be built under:

```bat
git clone https://github.com/microsoft/vcpkg.git C:\vcpkg
```

```bat
C:\vcpkg\bootstrap-vcpkg.bat
```

```bat
C:\vcpkg\vcpkg install nlohmann-json pkgconf libpng zlib libjpeg-turbo freetype harfbuzz fontconfig icu libgit2 curl libarchive sqlite3
```

Then, in qicad's directory, in the *Native Tools Command Prompt* for the processor:

```bat
cmake --preset release -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake
```

```bat
cmake --build --preset release && ctest --preset release
```

```bat
cmake --install build/release --prefix C:/qicad
```

Installing puts the DLLs the tools need beside them. Another computer also needs Microsoft's Visual
C++ Redistributable. The tests that read PDFs back are left out, as PDFium needs Clang or GCC.

qicad takes the text it is given as UTF-8, paths included, and so gives them. Windows reads a path
given as text in the process's code page instead, which is UTF-8 only where the program's manifest
says so: a program using the library should have one that does, as
[`Tools/Windows.manifest`](../Tools/Windows.manifest) does for the tools (with CMake, add it to
the program's sources).

## Reference documentation

With [Doxygen](https://www.doxygen.nl) installed (1.18 is what it is made with), the `docs`
target makes two references from the comments in the source: `docs/api/index.html`, the public
API, for programs that use the library, and `docs/project/index.html`, the whole project, with
what implements it, the tools and the tests.

```bash
cmake --build --preset release --target docs
```

They are made, not kept in the repository. `docs/doxygen` has their settings and front pages.

The public API's is also published at <https://beelsebob.github.io/libqicad/>:
[`.github/workflows/docs.yml`](../.github/workflows/docs.yml) makes it afresh whenever `main`
changes.
