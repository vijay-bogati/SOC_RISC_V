#!/usr/bin/env python3
#***************************************************************
# Project name                  : ADR SoC
# File Name                     : gen_macro_views.py
# Module/class Name             : Python script
# Author                        : Vijay Bogati
# Description                   : LEF and Liberty views (pins only) of the memory macros of the sky130 netlist
#***************************************************************
"""gen_macro_views.py <macros.json from yosys write_json> <out prefix> [netlist.v]
LEF and Liberty (pins and capacitance only, no timing arcs) for the memory wrapper modules <top>_mac_<n>,
so that OpenSTA and OpenROAD can link the netlist with its memories in place.
The macro ports carry the names of internal nets. OpenROAD cannot match names with inner brackets (a[0].b[63])
between LEF and Liberty and drops the pins, so every port that is not a plain identifier becomes mp<n>, in both
views, in <out prefix>.v and in the netlist (instance pins only). Running it again changes nothing."""
import json, math, os, re, sys
mods = json.load(open(sys.argv[1]))["modules"]
lef = ["VERSION 5.8 ;", 'BUSBITCHARS "[]" ;', 'DIVIDERCHAR "/" ;', ""]
lib, types = [], set()
names = {n: {p: p if re.fullmatch(r"\w+", p) else f"mp{k}" for k, p in enumerate(m["ports"])}
         for n, m in mods.items() if "_mac_" in n}
for name, m in sorted(mods.items()):
    if "_mac_" not in name:
        continue
    pins, cell = [], []
    for p, d in m["ports"].items():
        n, off, p = len(d["bits"]), d.get("offset", 0), names[name][p]
        io = "input" if d["direction"] == "input" else "output"
        cap = " capacitance : 0.005;" if io == "input" else " max_capacitance : 0.5;"
        if n == 1 and not off:
            pins.append((p, io)); cell.append(f"    pin({p}) {{ direction : {io};{cap} }}")
        else:
            types.add((n, off))
            pins += [(f"{p}[{i+off}]", io) for i in range(n)]
            cell.append(f"    bus({p}) {{ bus_type : bus_{n}_{off}; direction : {io};{cap} }}")
    # Pins on met3 at a 1.36 um pitch, in columns 3 um apart on a square block.
    side = max(20.0, math.sqrt(len(pins)) * 3.0 + 6)
    rows = int((side - 4) / 1.36)
    w = (len(pins) // rows + 1) * 3.0 + 4
    w, h = math.ceil(w / 0.46) * 0.46, math.ceil(side / 2.72) * 2.72
    lef += [f"MACRO {name}", "  CLASS BLOCK ;", "  ORIGIN 0 0 ;", f"  SIZE {w:.3f} BY {h:.3f} ;"]
    for k, (p, io) in enumerate(pins):
        x, y = 2 + 3.0 * (k // rows), 2 + 1.36 * (k % rows)
        lef += [f"  PIN {p}", f"    DIRECTION {io.upper()} ;", "    USE SIGNAL ;", "    PORT", "      LAYER met3 ;",
                f"        RECT {x:.3f} {y:.3f} {x+0.6:.3f} {y+0.3:.3f} ;", "    END", f"  END {p}"]
    lef += [f"END {name}", ""]
    lib += [f"  cell({name}) {{", f"    area : {w*h:.1f}; is_macro_cell : true; dont_touch : true;", *cell, "  }"]
head = ["library(adr_macros) {", "  delay_model : table_lookup;", '  time_unit : "1ns"; voltage_unit : "1V"; current_unit : "1mA";',
        '  capacitive_load_unit(1, pf); pulling_resistance_unit : "1kohm";', "  nom_voltage : 1.8; nom_temperature : 25; nom_process : 1;"]
for e in ("rise", "fall"):
    head.append(f"  input_threshold_pct_{e} : 50; output_threshold_pct_{e} : 50; slew_lower_threshold_pct_{e} : 20; slew_upper_threshold_pct_{e} : 80;")
for n, off in sorted(types):
    head.append(f"  type(bus_{n}_{off}) {{ base_type : array; data_type : bit; bit_width : {n}; bit_from : {n-1+off}; bit_to : {off}; downto : true; }}")
open(sys.argv[2] + ".lef", "w").write("\n".join(lef + ["END LIBRARY", ""]))
open(sys.argv[2] + ".lib", "w").write("\n".join(head + lib + ["}", ""]))


def rewrite(path, start, end, token):
    """Rename the ports inside the blocks that start(line) opens (it returns the macro name) and end(line) closes."""
    cur, count = None, 0
    with open(path) as fi, open(path + ".tmp", "w") as fo:
        for line in fi:
            if cur is None:
                cur = start(line)
            if cur:
                def sub(m, ports=names[cur]):
                    nonlocal count
                    new = ports.get(m[2], m[2])
                    if new == m[2]:
                        return m[0]
                    count += 1
                    return m[1] + new + " "
                line = token.sub(sub, line)
                if end(line):
                    cur = None
            fo.write(line)
    os.replace(path + ".tmp", path)
    print(f"{path}: {count} port names shortened")


def opener(rx):
    return lambda l: (lambda m: m[1] if m and m[1] in names else None)(rx.match(l))


rewrite(sys.argv[2] + ".v", opener(re.compile(r"module (\w+)")), lambda l: l.startswith("endmodule"), re.compile(r"()\\(\S+) "))
if len(sys.argv) > 3:
    rewrite(sys.argv[3], opener(re.compile(r"  (\w+_mac_\d+) ")), lambda l: l.rstrip() == "  );", re.compile(r"^(    \.)\\(\S+) "))
print(len([1 for x in lib if x.startswith("  cell(")]), "macros")
