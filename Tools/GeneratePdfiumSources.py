#!/usr/bin/env python3
"""Generate ThirdParty/PdfiumBuild/PdfiumSources.cmake from PDFium's GN files.

The tests read the PDFs kicad_rw draws back with PDFium (ThirdParty/pdfium, a
submodule pinned to a release branch), built by ThirdParty/PdfiumBuild with
CMake rather than with the GN build tools PDFium is usually built with.  This
lists the sources GN would build for the pdfium library in the configuration
used there: no XFA forms, no JavaScript (V8), no Skia, AGG for drawing,
FreeType, HarfBuzz, abseil, ICU, Highway, zlib, libjpeg and libpng from the
system, dragonbox and fast_float from submodules, and PDFium's own copies of
Little CMS, OpenJPEG and AGG.

It evaluates the part of GN that PDFium's BUILD.gn files use: targets, their
sources, deps and public_deps, and if / else if / else on the build arguments
below; arguments not set here are taken false.  Libraries found elsewhere are
not followed.  It is run once for each of macOS, Linux and Windows; sources
all three build are listed once, the others by platform.

Usage: Tools/GeneratePdfiumSources.py [PDFIUM-DIRECTORY] > ThirdParty/PdfiumBuild/PdfiumSources.cmake
"""
import pathlib
import posixpath
import re
import sys

ARGUMENTS = {
    "pdf_enable_xfa": False, "pdf_enable_v8": False, "pdf_use_skia": False, "pdf_use_agg": True,
    "pdf_enable_freetype": True, "pdf_bundle_freetype": False, "pdf_enable_brotli": False,
    "pdf_use_libyuv": False, "pdf_use_partition_alloc": False, "pdf_enable_fontations": False,
    "pdf_enable_rust_bmp": False, "pdf_enable_rust_jpeg": False, "pdf_enable_rust_png": False,
    "is_component_build": False, "use_system_freetype": True, "use_system_harfbuzz": True,
    "use_system_lcms2": False, "use_system_libopenjpeg2": False, "use_system_libpng": True,
    "use_system_libtiff": False, "use_system_zlib": True, "use_system_libjpeg": True,
    "build_with_chromium": False, "is_clang": True, "is_debug": False,
}

PLATFORMS = {
    "apple": {"is_mac": True, "is_apple": True, "is_posix": True},
    "linux": {"is_linux": True, "is_posix": True},
    "windows": {"is_win": True},
}

# Libraries the build takes from the system or from other submodules.
EXTERNAL = (
    "//build/", "//third_party/abseil-cpp", "//third_party/dragonbox", "//third_party/fast_float",
    "//third_party/harfbuzz", "//third_party/highway", "//third_party/icu", "//third_party/libjpeg_turbo",
    "//third_party/libpng", "//third_party/zlib", "//third_party:jpeg", "//third_party:png",
    "//third_party:zlib", "//third_party:freetype_common",
)

STATEMENT = re.compile(
    r'\s*(?:'
    r'(?P<target>\w+)\("(?P<name>[^"]*)"\)\s*\{'
    r'|if\s*\((?P<if>[^{]*)\)\s*\{'
    r'|else\s+if\s*\((?P<elif>[^{]*)\)\s*\{'
    r'|(?P<else>else)\s*\{'
    r'|(?P<variable>\w+)\s*(?P<operator>\+=|-=|=)\s*(?P<value>\[[^\]]*\]|"[^"]*"|\w+)'
    r'|[^\n]*\n?)', re.S)


def evaluate(expression, arguments):
    """The truth of a GN condition: names, !, &&, || and brackets."""
    python = re.sub(r"defined\([^)]*\)", "false", expression)
    python = python.replace("&&", " and ").replace("||", " or ")
    python = re.sub(r"!(?!=)", " not ", python)
    names = set(re.findall(r"[A-Za-z_]\w*", python)) - {"and", "or", "not"}
    values = {name: arguments.get(name, name == "true") for name in names}
    return bool(eval(python, {"__builtins__": {}}, values))


def closing(text, start):
    """The index of the brace that closes the one at start."""
    depth = 0
    for index in range(start, len(text)):
        if text[index] == "{":
            depth += 1
        elif text[index] == "}":
            depth -= 1
            if depth == 0:
                return index
    raise ValueError("unbalanced braces")


def targets(path, arguments):
    """The targets of one BUILD.gn: name -> {"sources", "deps", "public_deps"}."""
    text = re.sub(r"#[^\n]*", "", path.read_text())
    found = {}

    def walk(body, target, active):
        taken = False
        index = 0
        while index < len(body):
            match = STATEMENT.match(body, index)
            if match.end() == index:
                index += 1
                continue
            if match["target"]:
                end = closing(body, match.end() - 1)
                inner = found.setdefault(match["name"], {"sources": [], "deps": [], "public_deps": []}) if active else None
                walk(body[match.end():end], inner, active)
                index = end + 1
                continue
            if match["if"] is not None or match["elif"] is not None or match["else"]:
                end = closing(body, match.end() - 1)
                if match["if"] is not None:
                    taken = evaluate(match["if"], arguments)
                    condition = taken
                elif match["elif"] is not None:
                    condition = not taken and evaluate(match["elif"], arguments)
                    taken = taken or condition
                else:
                    condition = not taken
                walk(body[match.end():end], target, active and condition)
                index = end + 1
                continue
            name = match["variable"]
            if name in ("sources", "deps", "public_deps") and active and target is not None:
                key = name
                values = re.findall(r'"([^"]*)"', match["value"])
                if match["operator"] == "-=":
                    target[key] = [value for value in target[key] if value not in values]
                elif match["operator"] == "=":
                    target[key] = values
                else:
                    target[key] += values
            index = match.end()

    walk(text, None, True)
    return found


def label(dependency, directory):
    """A dependency's (directory, target), relative to PDFium's top."""
    if dependency.startswith("//"):
        folder, _, name = dependency[2:].partition(":")
    else:
        relative, _, name = dependency.partition(":")
        folder = posixpath.normpath(posixpath.join(directory, relative)) if relative else directory
    folder = "" if folder == "." else folder
    return folder, name or (posixpath.basename(folder) if folder else "pdfium")


def sources(root, arguments):
    """The C and C++ sources of //:pdfium and what it depends on."""
    files = {}
    out = set()
    seen = set()
    pending = [("", "pdfium")]
    while pending:
        folder, name = pending.pop()
        if (folder, name) in seen:
            continue
        seen.add((folder, name))
        if any(f"//{folder}:{name}".startswith(prefix) or f"//{folder}".startswith(prefix) for prefix in EXTERNAL):
            continue
        path = root / folder / "BUILD.gn"
        if path not in files:
            files[path] = targets(path, arguments)
        target = files[path].get(name)
        if target is None:
            raise SystemExit(f"no target //{folder}:{name}")
        for source in target["sources"]:
            if source.endswith((".c", ".cc", ".cpp")):
                out.add(source[2:] if source.startswith("//") else posixpath.normpath(posixpath.join(folder, source)))
        pending += [label(dependency, folder) for dependency in target["deps"] + target["public_deps"]]
    return out


def listing(name, files):
    return f"set({name}\n" + "".join(f"    {file}\n" for file in sorted(files)) + ")\n"


def main():
    root = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "ThirdParty/pdfium")
    by_platform = {platform: sources(root, ARGUMENTS | values) for platform, values in PLATFORMS.items()}
    common = set.intersection(*by_platform.values())
    print("# Generated by Tools/GeneratePdfiumSources.py from ThirdParty/pdfium's BUILD.gn")
    print("# files; regenerate it when the submodule moves rather than editing it.")
    print("# Paths are relative to ThirdParty/pdfium.")
    print()
    print(listing("pdfium_sources", common))
    for platform, files in by_platform.items():
        print(listing(f"pdfium_{platform}_sources", files - common))


if __name__ == "__main__":
    main()
