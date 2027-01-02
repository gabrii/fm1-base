#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Charles Vestal
"""tools/fm1_install.py at an FM-1 that waits for the rest of an install, against felucca-bsp's real update loader
(loader/ldr_core.c, chip/ota.c) on a pipe (bsp/tests/ldr_pipe.c, built here: CC, default cc): a loader writes only up to
where its own package's app area ends, so it's asked first (loader_ends), and another package is never begun; with a
message lost or doubled too. The web installer's: tests/installer_fast_test.mjs. Run from the repo root:
  python3 tests/install_ends_test.py"""
import itertools
import os
import queue
import shutil
import subprocess
import sys
import tempfile
import threading
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import fm1_install as I  # noqa: E402

I.DELAY.update(open=0, start=0.05, reply=0, retry=0.02, poll=0.05)
ENDS = (0x93000, 0x97000, 0xAD000)               # LOOM-8's before 0.19, LOOM-8's, LOOM-8 SD's
CC = os.environ.get("CC", "cc")
failed = 0


def ok(cond, what):
    global failed
    print(f"{what:<78} {'ok' if cond else 'FAIL'}")
    failed += not cond


def build(end, fast):
    """the loader of a package whose app area ends at end; fast: with the fast install, or from before it"""
    exe = TMP / f"ldr_{end:x}_{fast}"
    text = (ROOT / "bsp/tests/ldr_pipe.c").read_text(encoding="utf-8").replace('"../', f'"{ROOT}/bsp/')
    exe.with_suffix(".c").write_text(text.replace("0x97000u", f"{max(end, 0x97000):#x}u"), encoding="utf-8")   # (its flash)
    subprocess.run([CC, "-std=c11", "-D_DEFAULT_SOURCE", "-O1", "-w", f"-I{ROOT}/bsp/chip", f"-DFL_APP_END={end:#x}u",
                    "-DLDR_SLOT_SWITCH=1", *(["-DLDR_FAST_CHUNK=4096u", "-DOTA_FRAME_MAX=4200u"] if fast else []),
                    str(exe.with_suffix(".c")), "-o", str(exe)], check=True)
    return exe


class FM1:
    """an FM-1 in its update loader: a MIDI backend with one port, and its link. copies(way, i, size): how often a
    message arrives, "in" the FM-1 or "out" of it, i counted from the first upgrade command"""
    lost = property(lambda self: self.proc.poll() is not None)

    def __init__(self, exe, flash, copies=lambda *a: 1):
        self.q, self.copies, self.count, self.begun = queue.Queue(), copies, {"in": 0, "out": 0}, False
        self.proc = subprocess.Popen([exe, "run", flash], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     stderr=subprocess.DEVNULL, env={**os.environ, "LDR_PIPE_TRY_MS": "3000"})
        threading.Thread(target=self.reader, daemon=True).start()

    def times(self, way, size):
        if not self.begun:
            return 1
        self.count[way] += 1
        return self.copies(way, self.count[way] - 1, size)

    def reader(self):
        buf = bytearray()
        while b := self.proc.stdout.read1(65536):
            buf += b
            while (k := buf.find(0xF7)) >= 0:
                pkt, buf = bytes(buf[:k + 1]), buf[k + 1:]
                for _ in range(self.times("out", len(pkt))):
                    self.q.put(pkt)

    def input_names(self):
        return [] if self.lost else ["Felucca Update"]

    output_names = input_names

    def open(self, in_name, out_name):
        return self

    def send(self, pkt):
        self.begun = self.begun or pkt == I.UPGRADE
        try:
            for _ in range(self.times("in", len(pkt))):
                self.proc.stdin.write(pkt)
            self.proc.stdin.flush()
            return True
        except OSError:
            return False

    def read(self, timeout):
        try:
            return self.q.get(timeout=max(timeout, 0))
        except queue.Empty:
            return None

    def drain(self):
        while not self.q.empty():
            self.q.get_nowait()

    def close(self):
        pass


def device(exe, name):
    flash, image = TMP / f"{name}.nor", TMP / f"{name}.img"
    subprocess.run([exe, "init", flash, image], check=True)
    return flash, image.read_bytes()


def install(exe, name, image, end, **port):
    """one install at a loader that ends at end -> "whole", the tool's error when the flash is as it was, or "harmed" """
    flash = device(exe, name)[0]
    was, dev = flash.read_bytes(), FM1(exe, flash, **port)
    up, code = I.Updater(dev), None
    try:
        up.write(up.find(lambda i: i.loader), image, lambda *a: None)
        dev.proc.wait(10)
    except I.InstallError as e:
        code = e.code
    except subprocess.TimeoutExpired:
        pass
    dev.proc.kill()
    now = flash.read_bytes()
    if code is None:
        return "whole" if now[0x4000:end] == image[0x4400:0x400 + end] and now[0xE4F00:0xE4F08] == b"\xFF" * 8 else "harmed"
    return code if now == was else "harmed"


def main():
    exes = {(e, fast): build(e, fast) for e in ENDS for fast in (True, False)}
    fits = {e: device(exes[e, True], f"fits_{e:x}")[1] for e in ENDS}
    with ThreadPoolExecutor(16) as pool:
        def each(cases):                         # (loader, package, **port) -> all as they should be
            jobs = [pool.submit(install, exes[at], f"{at[0]:x}_{at[1]}_{pkg:x}_{k}", fits[pkg], at[0], **port)
                    for k, (at, pkg, port) in enumerate(cases)]
            return all([j.result() == ("whole" if at[0] == pkg else "unfinished") for j, (at, pkg, _) in zip(jobs, cases)])

        pairs = [(at, pkg, {}) for at in exes for pkg in ENDS]
        ok(each(pairs), f"{len(pairs)} pairs of a waiting loader and a package: its own installed, another's not begun")
        ports = [{"copies": lambda way, i, _: 2 if i < 8 else 1}]
        ports += [{"copies": lambda way, i, _, w=w, k=k: 0 if (way, i) == (w, k) else 1} for k in range(8) for w in ("in", "out")]
        lossy = [(at, 0xAD000, port) for port in ports for at in ((0x97000, True), (0x97000, False))]
        lossy += [((0x97000, True), 0x97000, port) for port in ports]
        halves = itertools.count(1)              # (the header's second half lost at each of its three tries: the loader
        lossy.append(((0x97000, True), 0xAD000, {"copies": lambda way, i, size:   # gives up for that, and begins again late)
                                                 0 if way == "in" and size > 500 and 1 < next(halves) < 5 else 1}))
        ok(each(lossy), f"{len(lossy)} installs with a message lost or the first ones doubled: the same")


if not shutil.which(CC):
    print("install_ends_test: skipped (no C compiler)")
    sys.exit(0)
TMP = Path(tempfile.mkdtemp(prefix="fm1-ends-"))
try:
    main()
finally:
    shutil.rmtree(TMP, ignore_errors=True)
print(f"INSTALL ENDS TESTS FAILED ({failed})" if failed else "install ends tests passed")
sys.exit(1 if failed else 0)
