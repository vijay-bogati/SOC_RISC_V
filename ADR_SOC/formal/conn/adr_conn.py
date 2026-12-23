#!/usr/bin/env python3
# /***************************************************************
#  Project name                  : ADR SoC
#  File Name                     : adr_conn.py
#  Module/class Name             : -
#  Author                        : Vijay Bogati
#  Description                   : Connectivity proofs: runs the table adr_conn_table.csv through Yosys and SymbiYosys
# ***************************************************************/
"""ADR SoC connectivity proofs.

The table (adr_conn_table.csv) lists, per proof level (a top module), rows of the form
    sink == source            (optionally only while a condition holds)
Columns: level, id, each (k=lo..hi repeats the row), when, sink, source, note. Lines starting
with @ set up a level: @blackbox <level> <modules>, @width <level> <name> <bits> (guards a bit
layout the rows rely on), @const <name> <value>, @alias <name> <text> (used as %name%).
$(...) in a field is a Python expression over the header and table constants, with bit(mask).
written as SystemVerilog expressions over the level's ports, the pins of the blackboxed blocks
inside it (as <instance path>.<pin>) and its internal wires. Numbers come from the software
header tb/common/c_lib/adr_soc_map.h (interrupt sources, base addresses, clock-enable bits),
so the proof checks the RTL against what software expects, not against the RTL's own package.

For each level the script:
  1. reads the RTL with yosys-slang, hierarchy kept, with the listed blocks emptied to their port
     lists (a copy of their source file, so their contents are never elaborated; yosys-slang
     cannot blackbox modules with type parameters itself), marks those blocks as blackboxes,
     flattens the rest, and turns every blackbox pin and named wire into a port of the level
     (expose -evert, before any clean-up, which would drop blackboxes whose outputs are unused);
  2. writes a wrapper with one immediate assertion per row; the blackbox outputs become free
     inputs, so a proof holds for every value they can take;
  3. proves the assertions with SymbiYosys (k-induction; --keep-going so that every failing row
     is reported, not only those of the first counterexample).
Results go to results/formal/conn_<level>.txt; work files to the build folder.

Usage: adr_conn.py [--level <top>] [--mutate <row id>[,<row id>...]]
  --mutate inverts those rows' sources (a check of the flow itself: exactly those rows must fail).
"""
import csv
import json
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
TABLE = os.path.join(ROOT, 'formal', 'conn', 'adr_conn_table.csv')
HEADER = os.path.join(ROOT, 'tb', 'common', 'c_lib', 'adr_soc_map.h')
BUILD = os.path.join(os.environ.get('BUILD_DIR', os.path.expanduser('~/.cache/adr_soc_build')), 'formal_conn')
RESULTS = os.path.join(ROOT, 'results', 'formal')
TOOLS = os.path.expanduser('~/tools/oss-cad-suite/bin')
YOSYS = os.path.join(TOOLS, 'yosys') if os.path.exists(os.path.join(TOOLS, 'yosys')) else 'yosys'
SBY = os.path.join(TOOLS, 'sby') if os.path.exists(os.path.join(TOOLS, 'sby')) else 'sby'
SLANG_OPTS = '-DSYNTHESIS --ignore-initial -Wno-error=range-width-oob --unroll-limit=4000000'


def fail(msg):
    print('adr_conn: ' + msg)
    sys.exit(2)


def header_constants(path):
    """#define NAME <integer expression> from the software header."""
    consts = {}
    for line in open(path):
        m = re.match(r'\s*#define\s+([A-Z_][A-Z0-9_]*)\s+([^/]+?)\s*(//.*)?$', line)
        if not m:
            continue
        expr = re.sub(r'(?<=[0-9A-Fa-f])[uU][lL]{0,2}\b', '', m.group(2))
        if not re.fullmatch(r'[0-9A-Fa-fxX()<>|&+\-*~ ]+', expr):
            continue
        try:
            consts[m.group(1)] = int(eval(expr, {'__builtins__': {}}, {}))
        except Exception:
            pass
    return consts


def bit(mask):
    if mask <= 0 or mask & (mask - 1):
        raise ValueError('bit(): %#x is not a single bit' % mask)
    return mask.bit_length() - 1


def evaluate(text, names):
    """Replace every $(python expression) with its integer value."""
    out, i = '', 0
    while True:
        j = text.find('$(', i)
        if j < 0:
            return out + text[i:]
        depth, k = 0, j + 1
        while True:
            if text[k] == '(':
                depth += 1
            elif text[k] == ')':
                depth -= 1
                if depth == 0:
                    break
            k += 1
        value = eval(text[j + 2:k], {'__builtins__': {}, 'bit': bit}, names)
        out += text[i:j] + str(int(value))
        i = k + 1


def read_table(path, consts):
    levels, rows, alias = {}, [], {}
    with open(path, newline='') as f:
        for rec in csv.reader(f):
            if not rec or not rec[0].strip() or rec[0].lstrip().startswith('#'):
                continue
            rec = [re.sub(r'%(\w+)%', lambda m: alias[m.group(1)], c.strip()) for c in rec] + [''] * 8
            kind = rec[0]
            if kind == '@alias':
                alias[rec[1]] = rec[2]
            elif kind == '@const':
                consts[rec[1]] = int(evaluate(rec[2], consts), 0)
            elif kind == '@blackbox':
                levels.setdefault(rec[1], {'bb': [], 'width': []})['bb'] += rec[2].split()
            elif kind == '@width':
                levels.setdefault(rec[1], {'bb': [], 'width': []})['width'].append((rec[2], int(rec[3])))
            elif kind == 'level':
                continue  # column titles
            else:
                level, rid, each, when, sink, source, note = rec[:7]
                levels.setdefault(level, {'bb': [], 'width': []})
                values = [None]
                if each:
                    var, rng = each.split('=')
                    lo, hi = rng.split('..')
                    values = [(var.strip(), v) for v in range(int(lo), int(hi) + 1)]
                for v in values:
                    names = dict(consts)
                    if v:
                        names[v[0]] = v[1]
                    rows.append({'level': level, 'id': rid + ('_%d' % v[1] if v else ''),
                                 'when': evaluate(when, names), 'sink': evaluate(sink, names),
                                 'source': evaluate(source, names), 'note': note})
    return levels, rows


def skip_space(text, i):
    """Index of the next character that is not blank or inside a comment."""
    while i < len(text):
        if text[i].isspace():
            i += 1
        elif text.startswith('//', i):
            i = text.find('\n', i)
            i = len(text) if i < 0 else i
        elif text.startswith('/*', i):
            i = text.index('*/', i) + 2
        else:
            break
    return i


def statement_end(text, i):
    """Index just past the next ';' outside brackets, comments and strings."""
    depth = 0
    while True:
        i = skip_space(text, i)
        c = text[i]
        if c == '"':
            i = text.index('"', i + 1) + 1
            continue
        if c in '([{':
            depth += 1
        elif c in ')]}':
            depth -= 1
        elif c == ';' and depth == 0:
            return i + 1
        i += 1


def empty_modules(text, names):
    """Remove the bodies of the named modules: keep the header (imports, parameters, ports)."""
    for name in names:
        m = re.search(r'^\s*module\s+(?:automatic\s+|static\s+)?%s\b' % re.escape(name), text, re.M)
        i = skip_space(text, m.end())
        while text.startswith('import', i):
            i = skip_space(text, statement_end(text, i))
        head = statement_end(text, i)
        end = re.compile(r'\bendmodule\b').search(text, head)
        text = text[:head] + '\n  // body removed for the connectivity proof\n' + text[end.start():]
    return text


def rewrite_list(src, work, stubs, done):
    """Copy a file list, without bench files, with emptied copies of the files that define stubs."""
    out, in_comment = [], False
    for line in open(src):
        s = line.strip()
        if in_comment or s.startswith('/*'):
            in_comment = '*/' not in s
            out.append(line)
            continue
        if '/tb/' in s:
            continue
        path = s.replace('${ADR_ROOT}', ROOT)
        if s.startswith('-f '):
            out.append('-f %s\n' % rewrite_list(path[3:].strip(), work, stubs, done))
            continue
        if s and s[0] not in '+-/#' and os.path.isfile(path):
            text = open(path).read()
            names = set(re.findall(r'^\s*module\s+(?:automatic\s+|static\s+)?(\w+)', text, re.M)) & stubs
            if names:
                copy = os.path.join(work, 'empty_' + os.path.basename(path))
                open(copy, 'w').write(empty_modules(text, names))
                out.append('+incdir+%s\n%s\n' % (os.path.dirname(path), copy))
                done.update(names)
                continue
        out.append(line)
    new = os.path.join(work, 'list_' + os.path.basename(src))
    open(new, 'w').writelines(out)
    return new


def library_dirs(src):
    """The -y library folders of a file list and the lists it includes."""
    dirs = []
    for line in open(src):
        s = line.strip().replace('${ADR_ROOT}', ROOT)
        if s.startswith('-y '):
            dirs.append(s[3:].strip())
        elif s.startswith('-f '):
            dirs += library_dirs(s[3:].strip())
    return dirs


def file_list(work, stubs):
    """The design list as synthesis reads it (no bench files), with the listed modules emptied.
    A module found through a -y library folder is listed explicitly as an emptied copy, ahead of
    everything else, so the library search never reaches the original."""
    done = set()
    top = os.path.join(ROOT, 'sim', 'adr_soc.f')
    path = rewrite_list(top, work, set(stubs), done)
    extra = []
    for name in sorted(set(stubs) - done):
        for d in library_dirs(top):
            src = next((os.path.join(d, name + e) for e in ('.sv', '.v') if os.path.isfile(os.path.join(d, name + e))), None)
            if src:
                copy = os.path.join(work, 'empty_' + os.path.basename(src))
                open(copy, 'w').write(empty_modules(open(src).read(), {name}))
                extra.append('+incdir+%s\n%s\n' % (d, copy))
                done.add(name)
                break
    missing = set(stubs) - done
    if missing:
        fail('no source file defines: ' + ', '.join(sorted(missing)))
    lines = open(path).readlines()
    first = next(i for i, l in enumerate(lines) if l.strip().startswith('-f '))
    open(path, 'w').writelines(lines[:first] + extra + lines[first:])
    return path


def run(cmd, log, cwd):
    with open(log, 'w') as f:
        return subprocess.call(cmd, stdout=f, stderr=subprocess.STDOUT, cwd=cwd, shell=isinstance(cmd, str),
                               env=dict(os.environ, ADR_ROOT=ROOT))


NUM = re.compile(r"\d*'[sS]?[bBoOdDhH][0-9a-fA-F_xXzZ?]+|\b\d+\b")
NAME = re.compile(r'[A-Za-z_]\w*(?:\.[A-Za-z_]\w*)*')
SV_WORDS = {'begin', 'end', 'if', 'else'}
UNKNOWN = []


def to_wires(expr, ports, rid):
    """Map design names in an expression to the wrapper's wire names."""
    held = []

    def hold(m):
        held.append(m.group(0))
        return '\x00%d\x00' % (len(held) - 1)

    text = NUM.sub(hold, expr)

    def name(m):
        n = m.group(0)
        if n in SV_WORDS:
            return n
        if n not in ports:
            UNKNOWN.append('%s (row %s)' % (n, rid))
        return 'w_' + re.sub(r'\W', '_', n)

    text = NAME.sub(name, text)
    return re.sub(r'\x00(\d+)\x00', lambda m: held[int(m.group(1))], text)


def prove_level(level, cfg, rows, mutate):
    work = os.path.join(BUILD, level)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    flist = file_list(work, cfg['bb'])
    script = os.path.join(work, 'expose.ys')
    open(script, 'w').write('\n'.join([
        'plugin -i slang',
        'read_slang -f %s --top %s %s --keep-hierarchy' % (flist, level, SLANG_OPTS)]
        + (['blackbox ' + ' '.join('%s$*' % m for m in cfg['bb'])] if cfg['bb'] else []) + [
        'hierarchy -top %s' % level,
        'proc',
        'flatten',
        'expose -evert',
        'setundef -undriven -anyseq',
        'opt_clean',
        'write_rtlil dut.il',
        'write_json dut.json', '']))
    print('adr_conn: %s: reading the design (%d blackboxed module types)' % (level, len(cfg['bb'])))
    if run([YOSYS, '-q', '-l', 'yosys.log', script], os.path.join(work, 'yosys.out'), work):
        fail('%s: yosys failed, see %s/yosys.log' % (level, work))
    module = json.load(open(os.path.join(work, 'dut.json')))['modules'][level]
    ports = {n: (p['direction'], len(p['bits'])) for n, p in module['ports'].items()}
    for name, width in cfg['width']:
        if name not in ports or ports[name][1] != width:
            fail('%s: %s is %s bits, the table expects %d' % (level, name, ports.get(name, ('', 'no'))[1], width))
    left = [c['type'] for c in module['cells'].values() if not c['type'].startswith('$')]
    if left:
        fail('%s: instances left after expose: %s' % (level, ', '.join(sorted(set(left)))))

    # Wrapper: the level's inputs (its own inputs and the blackbox outputs) stay free.
    out = ['// Generated by formal/conn/adr_conn.py from adr_conn_table.csv. Do not edit.',
           'module conn_top (']
    ins = [n for n, (d, _) in sorted(ports.items()) if d == 'input']
    decl = []
    for n, (d, w) in sorted(ports.items()):
        rng = '[%d:0] ' % (w - 1) if w > 1 else ''
        wn = 'w_' + re.sub(r'\W', '_', n)
        decl.append(('  input  wire %s%s' if d == 'input' else '  wire %s%s;') % (rng, wn))
    out.append(',\n'.join(d for d in decl if 'input' in d))
    out.append(');')
    out += [d for d in decl if 'input' not in d]
    conns = ['    .\\%s (w_%s)' % (n, re.sub(r'\W', '_', n)) for n in sorted(ports)]
    out.append('  %s dut (\n%s\n  );' % (level, ',\n'.join(conns)))
    out.append('  always @* begin')
    lines = {}
    for r in rows:
        sink = to_wires(r['sink'], ports, r['id'])
        source = to_wires(r['source'], ports, r['id'])
        if r['id'] in mutate:
            source = '~(%s)' % source
        cond = to_wires(r['when'], ports, r['id']) if r['when'] else '1\'b1'
        out.append('    if (%s) assert ((%s) == (%s));  // row %s' % (cond, sink, source, r['id']))
    out += ['  end', 'endmodule', '']
    if UNKNOWN:
        fail('%s: no port, pin or wire named:\n  ' % level + '\n  '.join(UNKNOWN))
    text = '\n'.join(out)
    open(os.path.join(work, 'conn_top.sv'), 'w').write(text)
    for number, line in enumerate(text.split('\n'), 1):
        m = re.search(r'// row (\S+)$', line)
        if m:
            lines[number] = m.group(1)
    open(os.path.join(work, 'conn.sby'), 'w').write('\n'.join([
        '[options]', 'mode prove', 'depth 2', '',
        '[engines]', 'smtbmc --keep-going yices', '',
        '[script]', 'read_rtlil dut.il', 'read_verilog -formal -sv conn_top.sv', 'prep -top conn_top', '',
        '[files]', os.path.join(work, 'dut.il'), os.path.join(work, 'conn_top.sv'), '']))
    print('adr_conn: %s: proving %d rows' % (level, len(rows)))
    rc = run([SBY, '-f', 'conn.sby'], os.path.join(work, 'sby.out'), work)
    text = open(os.path.join(work, 'sby.out')).read()
    failed = sorted({lines.get(int(m.group(1)), '?') for m in
                     re.finditer(r'(?:Assert failed in \S+|failed assertion \S+ at) conn_top\.sv:(\d+)', text)})
    passed = rc == 0 and 'DONE (PASS' in text
    os.makedirs(RESULTS, exist_ok=True)
    with open(os.path.join(RESULTS, 'conn_%s.txt' % level), 'w') as f:
        f.write('ADR SoC connectivity proof, level %s: %s\n' % (level, 'PASS' if passed else 'FAIL'))
        f.write('rows %d, blackboxed module types %d, ports after expose %d\n' % (len(rows), len(cfg['bb']), len(ports)))
        if mutate:
            f.write('mutated rows: %s\n' % ', '.join(mutate))
        for r in rows:
            state = 'FAIL' if r['id'] in failed else ('PASS' if passed else '?')
            f.write('%-4s %-22s %s == %s%s\n' % (state, r['id'], r['sink'], r['source'],
                                                ('   when ' + r['when']) if r['when'] else ''))
    print('adr_conn: %s: %s%s' % (level, 'PASS' if passed else 'FAIL',
                                  ('' if passed else ' (failed rows: %s; see %s/sby.out)' % (', '.join(failed) or 'none named', work))))
    return passed


def main():
    args = sys.argv[1:]
    only = args[args.index('--level') + 1] if '--level' in args else None
    mutate = args[args.index('--mutate') + 1].split(',') if '--mutate' in args else []
    consts = header_constants(HEADER)
    levels, rows = read_table(TABLE, consts)
    ok = True
    for level, cfg in levels.items():
        if only and level != only:
            continue
        mine = [r for r in rows if r['level'] == level]
        if mutate and not set(mutate) & {r['id'] for r in mine}:
            continue
        ok &= prove_level(level, cfg, mine, mutate)
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
