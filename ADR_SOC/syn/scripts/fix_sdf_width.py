#!/usr/bin/env python3
#***************************************************************
# Project name                  : ADR SoC
# File Name                     : fix_sdf_width.py
# Module/class Name             : Python script
# Author                        : Vijay Bogati
# Description                   : Corrects the swapped pulse-width edges in SDF files written by OpenROAD
#***************************************************************
"""fix_sdf_width.py <file.sdf>...
The OpenSTA (2.6.0) inside OpenROAD 2.0-17598 writes the WIDTH checks with the edges exchanged: the low pulse limit of
RESET_B as (posedge RESET_B), so Questa finds no such check in the cell model and refuses the file, and the clock's high and low
limits swapped. This exchanges posedge and negedge on the WIDTH lines and marks the file, so a second run changes nothing."""
import os
import sys

for path in sys.argv[1:]:
    n = 0
    if os.path.exists(path + ".width_fixed") and os.path.getmtime(path + ".width_fixed") >= os.path.getmtime(path):
        print(path, "already fixed")
        continue
    with open(path) as fi, open(path + ".tmp", "w") as fo:
        for line in fi:
            if "(WIDTH (posedge " in line:
                line, n = line.replace("(posedge ", "(negedge ", 1), n + 1
            elif "(WIDTH (negedge " in line:
                line, n = line.replace("(negedge ", "(posedge ", 1), n + 1
            fo.write(line)
    os.replace(path + ".tmp", path)
    open(path + ".width_fixed", "w").write("%d WIDTH checks\n" % n)
    print(path, n, "WIDTH checks corrected")
