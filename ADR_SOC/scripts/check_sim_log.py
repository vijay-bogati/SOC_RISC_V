#!/usr/bin/env python3
#***************************************************************
# Project name                  : ADR SoC
# File Name                     : check_sim_log.py
# Module/class Name             : Python script
# Author                        : Vijay Bogati
# Description                   : Fails a run whose sim.log has an error or assertion message not waived
#***************************************************************

"""Scan a simulation log for errors and assertion messages.

A test passes only if its verdict is PASS and this check is clean. Checked lines:
  Questa:     "** Error", "** Fatal", and "** Warning" (an assertion's $warning, or a tool warning)
  Verilator:  "%Error", "%Fatal" and "%Warning" at run time (assertions need --assert)
A line matching a waiver in scripts/sim_log_waivers.txt is allowed; every waiver has a reason.
Prints each failing line (at most 20) and exits 1 if there is one, 0 if the log is clean.

Usage: check_sim_log.py <sim.log> [more logs...]
"""
import pathlib
import re
import sys

# Not anchored: a message can follow program output on the same line.
CHECKED = re.compile(r"\*\* (Error|Fatal|Warning)\b|%(Error|Fatal|Warning)(-[A-Z0-9_]+)?:")
WAIVERS = pathlib.Path(__file__).with_name("sim_log_waivers.txt")


def load_waivers() -> list[re.Pattern]:
    waivers = []
    for line in WAIVERS.read_text().splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        pattern, sep, reason = line.partition(" :: ")
        if not sep or not reason.strip():
            sys.exit(f"{WAIVERS}: a waiver needs ' :: <reason>': {line}")
        waivers.append(re.compile(pattern.strip()))
    return waivers


def main() -> int:
    waivers = load_waivers()
    bad = 0
    for name in sys.argv[1:]:
        path = pathlib.Path(name)
        if not path.is_file():
            print(f"{name}: no log")
            bad += 1
            continue
        for line in path.read_text(errors="replace").splitlines():
            if CHECKED.search(line) and not any(w.search(line) for w in waivers):
                bad += 1
                if bad <= 20:
                    print(f"{name}: {line.strip()}")
    if bad > 20:
        print(f"... {bad - 20} more")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
