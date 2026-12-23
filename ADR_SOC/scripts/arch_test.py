#!/usr/bin/env python3
# /***************************************************************
#  Project name                  : ADR SoC
#  File Name                     : arch_test.py
#  Module/class Name             : -
#  Author                        : Vijay Bogati
#  Description                   : RISC-V architecture tests on the ADR SoC, checked against Spike
# ***************************************************************/
"""RISC-V architecture tests (riscv-arch-test) on the ADR SoC, with Spike as the reference model.

For each test, the flow the suite intends, with Spike in place of its usual reference model:
  1. signature build of the test (-DSIGNATURE), run on Spike: the reference signature;
  2. self-checking build (-DRVTEST_SELFCHECK) with that signature as the expected values,
     run on Spike first (it must pass: a check of the flow) and then on the SoC, where every
     result is compared as the test runs. A mismatch prints the failing check through the bench
     print port and ends the run with NAK, so the bench verdict is FAIL.
Our side: tb/common/arch_test/ (rvtest_config.h: what the CPU implements; rvmodel_macros.h:
how a test starts, prints and ends on the SoC and on Spike; link.ld: the SRAM image).

The suite is not part of the project: ARCH_TEST_DIR (default ~/tools/src/riscv-arch-test).
Tests needing an extension the CPU lacks, or bigger than the 512 KiB SRAM, are skipped.
Work files: $BUILD_DIR/arch_test/<test>/; results: results/arch_test/<sim>/<test>/ (result.txt and,
when simulated, sim.log) and results/arch_test/<sim>/summary.txt, which lists every test with a
result there, so groups can be run one at a time.

Usage: arch_test.py [--ext I,M,...] [--tests <substring>] [--sim verilator|none] [--list] [--resume]
  --sim none stops after the Spike steps (no simulation).
  --resume keeps the result of each test that already passed or was skipped, so a stopped batch
  can go on where it stopped.
"""
import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
SUITE = os.environ.get('ARCH_TEST_DIR', os.path.expanduser('~/tools/src/riscv-arch-test'))
BUILD = os.environ.get('BUILD_DIR', os.path.expanduser('~/.cache/adr_soc_build'))
CFG = os.path.join(ROOT, 'tb', 'common', 'arch_test')
SPIKE = os.environ.get('SPIKE', os.path.expanduser('~/tools/spike/bin/spike'))
DTC_DIR = os.path.expanduser('~/tools/dtc/bin')
CROSS = 'riscv64-unknown-elf-'
LIMIT = ['systemd-run', '--user', '--scope', '--quiet', '-p', 'MemoryMax=%s' % os.environ.get('MEM_MAX', '8G'),
         'nice', '-n', '10']

# What the CPU implements (cv64a6_imafdc_sv39_config_pkg.sv), as Spike's ISA string and as the
# extension names the tests list in REQUIRED_EXTENSIONS. The configuration sets ZKN, but this CVA6 version only
# decodes its Zbkb and Zbkc part: no AES, SHA or xperm instructions, so Zbkx, Zknd, Zkne and Zknh are skipped.
SPIKE_ISA = ('rv64imafdc_zicsr_zifencei_zicntr_zihpm_zba_zbb_zbc_zbs_zbkb_zbkc'
             '_zcb_zicond')
SPIKE_ARGS = ['--isa=' + SPIKE_ISA, '--priv=msu', '--pmpregions=8', '--pmpgranularity=8', '-m0x80000000:0x80000']
HAVE = {'I', 'M', 'A', 'F', 'D', 'C', 'Zmmul', 'Zaamo', 'Zalrsc', 'Zca', 'Zcb', 'Zcd', 'Zicsr', 'Zifencei',
        'Zicntr', 'Zihpm', 'Zicond', 'B', 'Zba', 'Zbb', 'Zbc', 'Zbs', 'Zbkb', 'Zbkc',
        'S', 'U', 'Sm', 'Sv39'}
# Unprivileged groups run by default. Counter (Zicntr, Zihpm) and CSR tests read values that
# differ between a model and a design by nature, and the privileged groups need interrupt and
# platform macros that are not written yet.
DEFAULT_EXT = ['I', 'M', 'Zaamo', 'Zalrsc', 'F', 'D', 'Zca', 'Zcb', 'Zcd', 'Zba', 'Zbb', 'Zbc', 'Zbs',
               'Zbkb', 'Zbkc', 'Zbkx', 'Zknd', 'Zkne', 'Zknh', 'Zicond', 'Zifencei']
SRAM_BYTES = 0x80000
# The signature build includes the suite's macros for its usual reference platform; these give
# that platform's CLINT (Spike has one at the same place) and an interrupt device the default
# (unprivileged) tests never touch.
SIG_DEFINES = ['-DSAIL_CLINT_BASE_ADDRESS=0x2000000', '-DSAIL_SIMPLE_INTERRUPT_GENERATOR_BASE_ADDRESS=0x40001000',
               '-DSAIL_HARTID=0']


def test_config(path):
    """MARCH and REQUIRED_EXTENSIONS from the test's START_TEST_CONFIG block."""
    text = open(path).read(4096)
    march = re.search(r'#\s*MARCH:\s*(\S+)', text)
    req = re.search(r'#\s*REQUIRED_EXTENSIONS:\s*\[(.*?)\]', text)
    exts = re.findall(r"'([^']+)'", req.group(1)) if req else []
    return (march.group(1) if march else None), exts


def flen(march):
    """The suite's rule: the widest FP extension named in the march string."""
    parts = march.lower().split('_')
    single = re.sub(r'^rv\d+', '', parts[0])
    if 'q' in single or 'q' in parts[1:]:
        return 128
    if 'd' in single or 'g' in single or 'd' in parts[1:]:
        return 64
    return 32


def compiler_march(march):
    """GCC 14 knows A but not its halves Zaamo and Zalrsc: name A instead."""
    parts = march.lower().split('_')
    if not {'zaamo', 'zalrsc'} & set(parts[1:]):
        return march
    letters = re.sub(r'^rv\d+', '', parts[0]) + 'a'
    order = 'iemafdqlcbkjtpvh'
    cluster = parts[0][:4] + ''.join(sorted(set(letters), key=order.index))
    return '_'.join([cluster] + [p for p in parts[1:] if p not in ('zaamo', 'zalrsc')])


def run(cmd, log, cwd=None, timeout=None):
    with open(log, 'w') as f:
        try:
            return subprocess.call(cmd, stdout=f, stderr=subprocess.STDOUT, cwd=cwd, timeout=timeout)
        except subprocess.TimeoutExpired:
            f.write('\n[arch_test] timeout after %d s\n' % timeout)
            return -1


def results_file(sig, out):
    """The reference signature as assembler data, with the labels the self-check looks for."""
    lines = [l.strip() for l in open(sig) if l.strip()]
    text = []
    for n, line in enumerate(lines):
        if n == len(lines) - 1:
            text.append('sig_end_canary:')
        text.append('.quad 0x' + line)
        if '4b8e2d17a6c0f953' in line:
            text.append('final_sig_offset:')
        if '7a110ff5c0def00d' in line:
            text.append('final_trap_sig_offset:')
        if 'd3a91f6c8b47e25d' in line:
            text.append('trap_sigptr:')
    open(out, 'w').write('\n'.join(text) + '\n')


def one_try(binary):
    """SC tests: one LR/SC attempt per case instead of up to 100. The cases with another address fail every time on this CPU
    (allowed), and its cache waits longer after each failure in a row, up to 65,535 cycles (exp_backoff.sv): 100 attempts would
    take about 100 million cycles. The checks stay the same; cases that must succeed get one attempt, which is stricter."""
    b = bytearray(open(binary, 'rb').read())
    count = 0
    for i in range(0, len(b) - 8, 2):
        x, y = struct.unpack_from('<II', b, i)
        if x & 0xfffff07f == 0x06400013 and y & 0x7f == 0x2f and y >> 27 == 2:   # li rd, 100 directly before an LR
            struct.pack_into('<I', b, i, (x & 0xfffff) | (1 << 20))
            count += 1
    if not count:
        sys.exit('arch_test: no retry counters found in ' + binary)
    open(binary, 'wb').write(b)


def prepare(src, work):
    """Steps 1 and 2 up to the image: returns (state, detail)."""
    name = os.path.basename(src)[:-2]
    march, _ = test_config(src)
    os.makedirs(work, exist_ok=True)
    common = [CROSS + 'gcc', '-I' + CFG, '-T' + os.path.join(CFG, 'link.ld'), '-O0', '-g', '-mcmodel=medany',
              '-nostdlib', '-I' + os.path.join(SUITE, 'tests', 'env'), '-Wl,--defsym=__stack_size=128',
              '-march=' + compiler_march(march), '-mabi=lp64', '-DTEST_FLEN=%d' % flen(march),
              '-DTEST_FILE="%s.S"' % name]
    sig_elf, sig, res, elf = (os.path.join(work, name + s) for s in ('.sig.elf', '.sig', '.results', '.elf'))
    if run(common + ['-DSIGNATURE'] + SIG_DEFINES + ['-o', sig_elf, src], os.path.join(work, 'build_sig.log')):
        return 'ERROR', 'signature build failed (build_sig.log)'
    if run([SPIKE] + SPIKE_ARGS + ['+signature=' + sig, '+signature-granularity=8', sig_elf],
           os.path.join(work, 'spike_sig.log'), timeout=600) or not os.path.exists(sig):
        return 'ERROR', 'Spike signature run failed (spike_sig.log)'
    results_file(sig, res)
    if run(common + ['-DRVTEST_SELFCHECK', '-DSIGNATURE_FILE="%s"' % res, '-DXLEN=64', '-o', elf, src],
           os.path.join(work, 'build.log')):
        return 'ERROR', 'self-checking build failed (build.log)'
    if run([SPIKE] + SPIKE_ARGS + [elf], os.path.join(work, 'spike.log'), timeout=600):
        return 'ERROR', 'self-checking image fails on Spike (spike.log)'
    binary = os.path.join(work, name + '.bin')
    subprocess.check_call([CROSS + 'objcopy', '-O', 'binary', elf, binary])
    if name.startswith('Zalrsc-sc.'):
        one_try(binary)
    if os.path.getsize(binary) > SRAM_BYTES:
        return 'SKIP', 'image %d KiB, bigger than the SRAM' % (os.path.getsize(binary) // 1024)
    subprocess.check_call([sys.executable, os.path.join(ROOT, 'scripts', 'bin2hex64.py'), binary,
                           os.path.join(work, name + '.hex')])
    return 'READY', ''


def simulate(name, work, out):
    """Step 2 on the SoC, Verilator baseline bench."""
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    vtb = os.path.join(BUILD, 'verilator', 'Vtb_top')
    rom = os.path.join(BUILD, 'sw', 'boot_rom.hex')
    t0 = time.time()
    run(LIMIT + [vtb, '+rom=' + rom, '+sram=' + os.path.join(work, name + '.hex'), '+loopback_none',
                 '+max_cycles=5000000'], os.path.join(out, 'sim.log'), cwd=out, timeout=3600)
    log = open(os.path.join(out, 'sim.log'), errors='replace').read()
    cycles = re.search(r'RESULT: \w+ \((\d+) cycles\)', log)
    passed = re.search(r'^\[TOP\] VERDICT: PASS', log, re.M) is not None
    detail = ' '.join(l.split('C PRINT:', 1)[1].strip() for l in log.splitlines() if 'C PRINT:' in l)[:300]
    return ('PASS' if passed else 'FAIL'), '%s%.0f s%s' % ((cycles.group(1) + ' cycles, ') if cycles else '',
                                                         time.time() - t0, ('; ' + detail) if detail and not passed else '')


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--ext', default=','.join(DEFAULT_EXT))
    ap.add_argument('--tests', default='')
    ap.add_argument('--sim', default='verilator', choices=['verilator', 'none'])
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--resume', action='store_true',
                    help='keep the result of a test that already passed or was skipped in this folder')
    a = ap.parse_args()
    os.environ['PATH'] = DTC_DIR + os.pathsep + os.environ['PATH']
    tests = []
    for ext in a.ext.split(','):
        d = os.path.join(SUITE, 'tests', 'rv64i', ext)
        if not os.path.isdir(d):
            sys.exit('arch_test: no test folder %s' % d)
        for f in sorted(os.listdir(d)):
            if f.endswith('.S') and a.tests in f:
                tests.append((ext, os.path.join(d, f)))
    if a.list:
        print('\n'.join('%s/%s' % (e, os.path.basename(t)) for e, t in tests))
        return
    rev = subprocess.run(['git', '-C', SUITE, 'log', '-1', '--format=%h %cs'], capture_output=True, text=True).stdout.strip()
    outdir = os.path.join(ROOT, 'results', 'arch_test', a.sim)
    os.makedirs(outdir, exist_ok=True)
    failed = 0
    for ext, src in tests:
        name = os.path.basename(src)[:-2]
        _, need = test_config(src)
        missing = [e for e in need if e not in HAVE]
        work = os.path.join(BUILD, 'arch_test', name)
        done = os.path.join(outdir, name, 'result.txt')
        if a.resume and os.path.isfile(done) and open(done).read().split()[0] in ('PASS', 'SKIP', 'SPIKE'):
            print(open(done).read().rstrip('\n') + '  (earlier run)', flush=True)
            continue
        if missing:
            state, detail = 'SKIP', 'needs ' + ', '.join(missing)
        else:
            state, detail = prepare(src, work)
            if state == 'READY':
                if a.sim == 'none':
                    state, detail = 'SPIKE', 'passes on Spike'
                else:
                    state, detail = simulate(name, work, os.path.join(outdir, name))
        failed += state in ('FAIL', 'ERROR')
        row = '%-5s %-8s %-28s %s' % (state, ext, name, detail)
        print(row, flush=True)
        os.makedirs(os.path.join(outdir, name), exist_ok=True)
        open(os.path.join(outdir, name, 'result.txt'), 'w').write(row + '\n')
    # The summary holds every test with a result in this folder, from this run or an earlier one
    # (the groups can be run one at a time), in the order of DEFAULT_EXT.
    rows = []
    for name in sorted(os.listdir(outdir)):
        f = os.path.join(outdir, name, 'result.txt')
        if os.path.isfile(f):
            rows.append(open(f).read().rstrip('\n'))
    order = {e: i for i, e in enumerate(DEFAULT_EXT)}
    rows.sort(key=lambda r: (order.get(r.split()[1], 99), r.split()[2]))
    counts = {}
    for r in rows:
        counts[r.split()[0]] = counts.get(r.split()[0], 0) + 1
    summary = ['RISC-V architecture tests on the ADR SoC (%s), reference Spike %s' % (a.sim, SPIKE_ISA),
               'suite: %s (%s)' % (SUITE, rev),
               ', '.join('%s %d' % kv for kv in sorted(counts.items())), ''] + rows
    open(os.path.join(outdir, 'summary.txt'), 'w').write('\n'.join(summary) + '\n')
    print(summary[2])
    sys.exit(0 if failed == 0 else 1)


if __name__ == '__main__':
    main()
