#!/usr/bin/env python3
"""Generate src/Detail/SpiceDevices.inc from ngspice's device parameter tables.

The SPICE export's semiconductor vocabularies: for each ngspice device the
SPICE netlist export selects, the parameters an instance line and a .model
card can set, in ngspice's declared order, with their aliases (parameters
ngspice marks redundant, which set the same quantity as another), their
identifiers' values and whether each is a flag.  The tables are read from the
ngspice sources in ThirdParty/ngspice (a submodule pinned to a release):

  * IFparm XXXpTable[] (instance) and XXXmPTable[] (model) in each device's
    directory under src/spicelib/devices,
  * the IOP, IP, ... macros of src/include/ngspice/devdefs.h, for which
    entries can be set (IF_SET) and which are redundant (IF_REDUNDANT),
  * the enumerations and #defines of the device's headers, for the values of
    the parameter identifiers (an alias shares its parameter's).

Usage: Tools/GenerateSpiceDevices.py [NGSPICE-DIRECTORY] > src/Detail/SpiceDevices.inc
"""
import pathlib
import re
import subprocess
import sys

# The ngspice devices the export's built-in semiconductor types use.
DEVICES = [
    "dio", "bjt", "vbic", "hicum2", "jfet", "jfet2", "mes", "mesa", "hfet1", "hfet2", "vdmos",
    "mos1", "mos2", "mos3", "mos6", "mos9", "bsim1", "bsim2", "bsim3", "bsim4", "bsimsoi",
    "bsim3soi_fd", "bsim3soi_dd", "bsim3soi_pd", "hisim2", "hisimhv1", "hisimhv2",
]


def without_comments(text):
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    return re.sub(r"//[^\n]*", " ", text)


def macros(root):
    """The table-entry macros: name -> (settable, redundant)."""
    text = (root / "src/include/ngspice/devdefs.h").read_text(errors="replace")
    text = text.replace("\\\n", " ")
    out = {}
    for name, body in re.findall(r"#\s*define\s+(\w+)\s*\(\s*a\s*,\s*b\s*,\s*c\s*,\s*d\s*\)\s*\{([^}]*)\}", text):
        out[name] = ("IF_SET" in body, "IF_REDUNDANT" in body)
    return out


def tables(directory):
    """The device's IFparm tables, by name, each its text."""
    out = {}
    for path in sorted(directory.iterdir()):
        if path.suffix not in (".c", ".cpp"):
            continue
        text = without_comments(path.read_text(errors="replace"))
        for match in re.finditer(r"IFparm\s+(\w+)\s*\[\s*\]\s*=\s*\{", text):
            end = text.index("};", match.end())
            out[match.group(1)] = text[match.end():end]
    return out


def identifiers(directory):
    """The values of the parameter identifiers a device's headers define, by
    #define or in enumerations: name -> int."""
    defines = {}
    enums = []
    for path in sorted(directory.iterdir()):
        if path.suffix != ".h":
            continue
        text = without_comments(path.read_text(errors="replace")).replace("\\\n", " ")
        for name, value in re.findall(r"^\s*#\s*define\s+(\w+)[ \t]+([^\n]+)$", text, flags=re.M):
            defines[name] = value.strip()
        enums += re.findall(r"\benum\s*\w*\s*\{([^}]*)\}", text)
    values = {}

    def evaluate(expression, depth=0):
        expression = expression.strip()
        if depth > 20:
            raise ValueError(expression)
        def name(match):
            word = match.group(0)
            if word in values:
                return str(values[word])
            if word in defines:
                return "(" + str(evaluate(defines[word], depth + 1)) + ")"
            raise ValueError(word)
        python = re.sub(r"\b[A-Za-z_]\w*\b", name, expression)
        if not re.fullmatch(r"[\d\s()+\-*<|]+", python):
            raise ValueError(expression)
        return int(eval(python, {"__builtins__": {}}))

    for body in enums:
        current = -1
        for item in body.split(","):
            item = item.strip()
            if not item:
                continue
            if "=" in item:
                item_name, expression = item.split("=", 1)
                current = evaluate(expression)
            else:
                item_name = item
                current += 1
            values[item_name.strip()] = current
    for name in defines:
        if name not in values:
            try:
                values[name] = evaluate(defines[name])
            except (ValueError, SyntaxError):
                pass
    return values


def entries(text, known, values):
    """A table's settable parameters, in order: (name, id, flag, redundant)."""
    out = []
    seen = set()
    for macro, name, ident, kind in re.findall(r"\b([A-Z]+)\s*\(\s*\"([^\"]*)\"\s*,\s*([^,]+?)\s*,\s*([^,]+?)\s*,", text):
        if macro not in known:
            continue
        settable, redundant = known[macro]
        if not settable or name.lower() in seen:
            continue
        seen.add(name.lower())
        if ident.strip() not in values:
            sys.exit(f"no value for the parameter identifier {ident.strip()}")
        out.append((name.lower(), values[ident.strip()], re.search(r"\bIF_FLAG\b", kind) is not None, redundant))
    return out


def identifier(device, part):
    words = re.split(r"[^A-Za-z0-9]+", device)
    return words[0] + "".join(w[:1].upper() + w[1:] for w in words[1:]) + part


def main():
    root = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parent.parent / "ThirdParty/ngspice")
    known = macros(root)
    try:
        release = subprocess.run(["git", "-C", str(root), "describe", "--tags"], capture_output=True, text=True, check=True).stdout.strip()
        commit = subprocess.run(["git", "-C", str(root), "rev-parse", "HEAD"], capture_output=True, text=True, check=True).stdout.strip()
        source = f"{release} ({commit})"
    except (OSError, subprocess.CalledProcessError):
        source = str(root)

    print(f"// Generated by Tools/GenerateSpiceDevices.py from ngspice {source}.  Do not edit.")
    print("// Each parameter: its name, its ngspice identifier's value, whether it is a flag,")
    print("// and whether ngspice marks it redundant (an alias).")
    print("// clang-format off")
    print()
    devices = []
    for device in DEVICES:
        found = tables(root / "src/spicelib/devices" / device)
        values = identifiers(root / "src/spicelib/devices" / device)
        instance = [v for k, v in found.items() if k.endswith("pTable") and not k.endswith("mPTable")]
        model = [v for k, v in found.items() if k.endswith("mPTable")]
        if len(instance) != 1 or len(model) != 1:
            sys.exit(f"{device}: expected one instance and one model table, found {sorted(found)}")
        for part, text in (("Instance", instance[0]), ("Model", model[0])):
            rows = entries(text, known, values)
            print(f"inline constexpr SpiceDeviceParameter {identifier(device, part)}[] = {{")
            for name, value, flag, redundant in rows:
                print(f'    {{"{name}", {value}, {"true" if flag else "false"}, {"true" if redundant else "false"}}},')
            print("};")
            print()
        devices.append(device)
    print("inline constexpr SpiceDevice spiceDevices[] = {")
    for device in devices:
        print(f'    {{"{device}", {identifier(device, "Instance")}, {identifier(device, "Model")}}},')
    print("};")


if __name__ == "__main__":
    main()
