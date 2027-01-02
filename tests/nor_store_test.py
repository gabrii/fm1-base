#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Objects replaced together (APP_STORE_STAGE, plat_stage_*) by an app in the host simulator: on the simulator's own
store, and on the FM-1's (host/nor_store.c) with a power cut at every flash write, each run of the simulator after it
one power-on, and a second cut at every write of that power-on.

  tests/nor_store_test.py HOST HOST_NOR OUTDIR      tests/stage_app built with --host, and with FM1B_HOST_NOR=1 too"""
import os
import shutil
import subprocess
import sys
from pathlib import Path

HOST, NOR, OUT = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
CUT = 75                                                   # nor_store.c: the power cut


def run(exe, script, **env):
    OUT.mkdir(parents=True, exist_ok=True)
    s = OUT / "script.txt"
    s.write_text("\n".join(script) + "\n")
    r = subprocess.run([str(exe), str(s), str(OUT)], capture_output=True, text=True,
                       env={**{k: v for k, v in os.environ.items() if not k.startswith("FM1B_")}, **env})
    return r.returncode, r.stdout + r.stderr


def must(what, got, want=0):
    rc, out = got
    if rc != want or "FAIL" in out:
        print(out)
        sys.exit(f"  FAIL {what}: exit {rc}")


def sx(cmd, seed):
    return f"sysex F0 7D 53 54 {cmd:02X} {seed:02X} F7"


BOTH = ["expect set 0", sx(1, 4), "expect rc 100", "expect set 4", sx(2, 5), "expect rc 100", "expect set 5",
        sx(3, 6), "expect rc 100", "expect set 5", sx(5, 0), sx(4, 0), "expect rc 99", "expect set 5",
        sx(2, 6), "expect set 6", sx(2, 7), "expect set 7"]
must("the simulator's own store", run(HOST, BOTH))
flash = OUT / "nor.bin"
flash.unlink(missing_ok=True)
must("the FM-1's store", run(NOR, [*BOTH, sx(6, 9), f"backup {OUT.resolve()}/one.stt", sx(2, 8), "expect set 8", f"restore {OUT.resolve()}/one.stt",
                                   "expect set 7", "expect other 9"], FM1B_NOR=str(flash)))
must("... kept over a power-off", run(NOR, ["expect set 7", "expect other 9"], FM1B_NOR=str(flash)))
print("  ok   three objects replaced together, given up, backed up and restored, on both stores")

base, cut, again = OUT / "base.bin", OUT / "cut.bin", OUT / "again.bin"
shutil.copy(flash, base)
old = new = twice = 0
for torn in "01":
    for k in range(1000):
        shutil.copy(base, cut)
        rc, out = run(NOR, [f"nor_cut {k}", sx(2, 9)], FM1B_NOR=str(cut), FM1B_NOR_TORN=torn)
        if rc != CUT:
            must("replaced with no cut", (rc, out))
            break
        shutil.copy(cut, again)
        ends = [run(NOR, [f"expect set {s}", "expect other 9"], FM1B_NOR=str(cut)) for s in (7, 9)]
        ok = [rc == 0 and "FAIL" not in out for rc, out in ends]
        if sum(ok) != 1:
            sys.exit(f"  FAIL a cut at write {k} ({torn}): mixed\n{ends[0][1]}")
        old, new = old + ok[0], new + ok[1]
        for j in range(100):                               # the power-on after it cut as well
            shutil.copy(again, cut)
            rc, out = run(NOR, [], FM1B_NOR=str(cut), FM1B_NOR_TORN=torn, FM1B_NOR_CUT=str(j))
            if rc != CUT:
                break
            twice += 1
            must(f"a cut at write {k}, then at the start's {j}",
                 run(NOR, [f"expect set {7 if ok[0] else 9}", "expect other 9"], FM1B_NOR=str(cut)))
if not (old and new and twice):
    sys.exit(f"  FAIL the cuts did not cover both ends: {old}, {new}, {twice}")
print(f"  ok   a power cut at every flash write: {old} times the old three, {new} the new, never mixed; "
      f"{twice} more in the next start")
