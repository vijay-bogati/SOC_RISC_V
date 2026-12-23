#!/usr/bin/env python3
"""sdf_ideal_clock.py NETLIST IN.sdf [OUT.sdf]: zero the delays of the clock network (buffers and gates between a clock port and the
clock pins, and the wires to them), so that the timed simulation has the same ideal clocks as STA. No clock tree exists yet (F18).
Without OUT.sdf it only prints the network and its present delays."""
import collections, re, sys
net_of, driver, sinks, typ = {}, {}, collections.defaultdict(list), {}
cur = None
for l in open(sys.argv[1]):
    m = re.match(r'\s*sky130_fd_sc_hd__(\w+)\s+(\S+)\s*\(', l)
    if m: cur = m[2].replace('\\', ''); typ[cur] = m[1]
    elif l.strip() == ');': cur = None
    if cur is None: continue
    for p, n in re.findall(r'\.(\w+)\s*\(\s*([^)]*?)\s*\)', l):
        n = n.replace('\\', '').strip(); net_of[cur, p] = n
        if p in ('X', 'Y', 'Q', 'Q_N', 'GCLK', 'HI', 'LO', 'COUT', 'SUM'): driver[n] = cur
        else: sinks[n].append((cur, p))
roots = {'clk_i', 'eth_tx_clk_i', 'eth_rx_clk_i', 'usb_clk_i', 'jtag_tck_i', 'rtc_i'}
seq = lambda c: re.match(r'(s?e?df|dl[xr])', typ[c])
memo = {}
def clocked(n, depth=0):                       # combinational path back to a clock port
    if n in roots: return True
    if n in memo: return memo[n]
    memo[n] = False; c = driver.get(n)
    if c is None or depth > 40: return False
    if seq(c): return False
    ins = ['CLK'] if typ[c].startswith('dlclk') else [p for (p) in 'A B C D A1 A2 B1 S A_N B_N'.split() if (c, p) in net_of]
    memo[n] = any(clocked(net_of[c, p], depth + 1) for p in ins); return memo[n]
cells, ends = set(), collections.Counter()
def back(n):
    c = driver.get(n)
    if n in roots or c is None or c in cells or seq(c): return
    cells.add(c)
    for p in [p for (i, p) in [(c, q) for q in 'A B C D A1 A2 B1 S A_N B_N CLK'.split()] if (i, p) in net_of]:
        if clocked(net_of[c, p]): back(net_of[c, p])
for (c, p), n in list(net_of.items()):
    if p in ('CLK', 'CLK_N', 'GATE', 'GATE_N') and (seq(c) or typ[c].startswith('dlclk')) and clocked(n): ends[n] += 1; back(n)
print(f'{len(cells)} clock network cells:', dict(collections.Counter(typ[c] for c in cells)), file=sys.stderr)
clknets = {n for n in ends} | {net_of[c, p] for c in cells for p in 'A B C D A1 A2 B1 S A_N B_N CLK'.split() if (c, p) in net_of and clocked(net_of[c, p])}
pins = {f'{c}/{p}' for n in clknets for c, p in sinks[n]}
out = open(sys.argv[3], 'w') if len(sys.argv) > 3 else None
num = re.compile(r'\((-?[\d.]*:?:?-?[\d.]*:?:?-?[\d.]*)\)'); inst = None; ni = nw = 0; worst = []
for l in open(sys.argv[2]):
    m = re.search(r'\(INSTANCE ?([^)]*)\)', l)
    if m: inst = m[1].strip().replace('\\', '')
    s = l.lstrip()
    if s.startswith('(IOPATH') and inst in cells:
        d = [float(x) for x in re.findall(r'(\d+\.\d+)', l)]; worst.append((max(d or [0]), typ[inst], net_of.get((inst, 'X')) or net_of.get((inst, 'Y')) or net_of.get((inst, 'GCLK'))))
        l = num.sub('(0.000::0.000)', l); ni += 1
    elif s.startswith('(INTERCONNECT'):
        a = s.split(); 
        if a[2].replace('\\', '').replace('.', '/') in pins or a[2].replace('\\', '') in pins: l = num.sub('(0.000::0.000)', l); nw += 1
    if out: out.write(l)
print(f'{ni} cell delays and {nw} wire delays zeroed' if out else f'{ni} cell and {nw} wire delays found', file=sys.stderr)
for w in sorted(worst, key=lambda x: -x[0])[:6]: print('  %.2f ns %s %s' % w, file=sys.stderr)
