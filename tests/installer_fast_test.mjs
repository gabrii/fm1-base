// SPDX-License-Identifier: MPL-2.0
// Copyright (C) 2026 Charles Vestal
// The web installer's step 2 (web/fm1ota.js Updater.resume -> write) against felucca-bsp's real update loader
// (loader/ldr_core.c, chip/ota.c) on a pipe (bsp/tests/ldr_pipe.c, built here: CC, default cc), on a fake WebMIDI:
// the fast install (the table, only the changed sectors, the bar never back), the classic install (Updater.classic),
// a loader from before the fast install, a power cut and the install resumed, a damaged package refused before anything
// is erased, a loader that waits for another package asked first and left as it is (messages lost and doubled too), and
// the vectors the other hosts share.
//   node tests/installer_fast_test.mjs
import { spawn, execFileSync } from "child_process";
import fs from "fs";
import os from "os";
import path from "path";
import { Updater, isAlsa, FAST_HELLO, sectorTable, parseFrame, pack7, unpack7, ufwCrc16 } from "../web/fm1ota.js";
import { ufwEntries } from "../web/fm1pkg.js";

let fails = 0;
const check = (ok, msg) => { console.log(`${msg.padEnd(78)} ${ok ? "ok" : "FAIL"}`); if (!ok) fails++; };
const hex = (a) => Array.from(a, (x) => x.toString(16).padStart(2, "0")).join("");
const APP_LO = 0x4000, APP_HI = 0x93000, FL_OFF = 0x400, CHUNK = 4096;
const TMP = fs.mkdtempSync(path.join(os.tmpdir(), "fm1-fast-"));

function build(name, fast, end) {
  const exe = path.join(TMP, name), src = exe + ".c";
  // (the pipe's flash is open up to 0x97000: for a loader that ends above, up to there)
  fs.writeFileSync(src, fs.readFileSync("bsp/tests/ldr_pipe.c", "utf8").replace(/"\.\.\/(chip|loader)\//g, (_, d) => `"${path.resolve("bsp", d)}/`)
    .replaceAll("0x97000u", `${Math.max(end || 0, 0x97000)}u`));
  execFileSync(process.env.CC || "cc", ["-std=c11", "-D_DEFAULT_SOURCE", "-O1", "-w", "-Ibsp/chip",
    ...(fast ? ["-DLDR_FAST_CHUNK=4096u", "-DOTA_FRAME_MAX=4200u"] : []),
    ...(end ? [`-DFL_APP_END=${end}u`, "-DLDR_SLOT_SWITCH=1"] : []), src, "-o", exe]);
  return exe;
}
function device(exe, name, ...res) {
  const flash = path.join(TMP, name + ".nor"), img = path.join(TMP, name + ".img");
  execFileSync(exe, ["init", flash, img, ...res]);
  return { flash, image: new Uint8Array(fs.readFileSync(img)) };
}
const app = (flash) => fs.readFileSync(flash).subarray(APP_LO, APP_HI);
const done = (flash, image, end = APP_HI) => {
  const nor = fs.readFileSync(flash);
  return Buffer.compare(nor.subarray(APP_LO, end), Buffer.from(image.subarray(FL_OFF + APP_LO, FL_OFF + end))) === 0 &&
    nor.subarray(0xE4000, 0xE5000).every((b) => b === 0xFF);
};
const changed = (cur, image) => {
  let k = 0;
  for (let a = 0; a < APP_HI - APP_LO; a += CHUNK)
    if (Buffer.compare(cur.subarray(a, a + CHUNK), Buffer.from(image.subarray(FL_OFF + APP_LO + a, FL_OFF + APP_LO + a + CHUNK)))) k++;
  return k;
};

// one FM-1 in its update loader on a WebMIDI port "Felucca Update": the pipe process. port.copies(way, i, size): how
// often a message arrives, "in" the FM-1 or "out" of it, i counted from the first upgrade command; port.id: another identity
function loader(exe, flash, cutAfter, port = {}) {
  // (a read's try 3 s: longer than the classic install's 2 s pause after the upgrade command, as the FM-1's 5 s)
  const proc = spawn(exe, ["run", flash], { stdio: ["pipe", "pipe", "pipe"], env: { ...process.env, LDR_PIPE_TRY_MS: "3000" } });
  const L = { proc, reqs: [], checks: [], hellos: 0, exited: null, err: "" }, count = { in: 0, out: 0 };
  let begun = false;
  const times = (way, size) => (begun && port.copies ? port.copies(way, count[way]++, size) : 1);
  const input = { name: "Felucca Update", state: "connected", open: async () => {}, onmidimessage: null };
  const output = { name: "Felucca Update", state: "connected", open: async () => {},
    send: (b) => { if (output.state !== "connected") throw new Error("gone");
      begun ||= b.length === 6;
      for (let n = times("in", b.length); n; n--) proc.stdin.write(Buffer.from(b)); } };
  proc.on("exit", (c) => { L.exited = c; input.state = output.state = "disconnected"; });
  proc.stdin.on("error", () => {});
  proc.stderr.on("data", (d) => { L.err += d; });
  let buf = [];
  proc.stdout.on("data", (d) => {
    for (const x of d) {
      if (x === 0xF0) buf = [];
      buf.push(x);
      if (x === 0xF7 && buf[0] === 0xF0) { got(buf); buf = []; }
    }
  });
  function got(pkt) {
    const u = unpack7(pkt.slice(1, -1)), f = parseFrame(pkt);
    if (u.length === 15 && u[2] === 0x30) {
      const addr = (u[7] | (u[8] << 8) | (u[9] << 16) | (u[10] << 24)) >>> 0, len = u[11] | (u[12] << 8);
      L.reqs.push([addr, len]);
      if (cutAfter != null && L.reqs.filter(([a, n]) => n === CHUNK && a < 0xD0000000).length > cutAfter) { proc.kill("SIGKILL"); return; }
    } else if (f && f.cmd === 0x32) L.checks.push([f.body[0] | (f.body[1] << 8), f.body[2] | (f.body[3] << 8)]);
    else if (f && f.cmd === 0x31) L.hellos++;
    if (port.id && f && f.cmd === 0x11) {
      [...port.id].forEach((c, i) => { u[6 + i] = c.charCodeAt(0); });
      u[33] = ~u.slice(6, 33).reduce((a, b) => a + b) & 0xFF;
      pkt = [0xF0, ...pack7(u), 0xF7];
    }
    for (let n = times("out", pkt.length); n; n--) input.onmidimessage && input.onmidimessage({ data: Uint8Array.from(pkt), target: input });
  }
  L.access = { inputs: new Map([["i0", input]]), outputs: new Map([["o0", output]]) };
  L.output = output;
  L.sectors = () => L.reqs.filter(([a, n]) => n === CHUNK && a < 0xD0000000).map(([a]) => a);
  L.wait = () => new Promise((r) => { if (L.exited !== null) r(L.exited); else { const t = setTimeout(() => { proc.kill(); r(null); }, 5000); proc.on("exit", (c) => { clearTimeout(t); r(c); }); } });
  return L;
}

async function write(L, image, classic = false) {
  const up = new Updater(L.access);
  up.classic = classic;
  up.pause = 0;
  const steps = [];
  let ok = false, code = null;
  try { ok = await up.resume(image, (k, a, b, pct) => steps.push([k, a, b, pct])); } catch (e) { code = e.code || String(e); }
  return { ok, code, steps, bar: steps.filter((s) => s[0] === "write" && s[3] != null).map((s) => s[3]) };
}

const fastExe = build("ldr_fast", true), oldExe = build("ldr_old", false);
const nApp = (APP_HI - APP_LO) / CHUNK;

{
  const { flash, image } = device(fastExe, "fast");
  const want = changed(app(flash), image);
  const L = loader(fastExe, flash);
  const r = await write(L, image);
  const ex = await L.wait();
  check(r.ok && ex === 0 && done(flash, image) && L.hellos === 1 && L.sectors().length === want &&
    L.reqs.some(([a]) => a >= 0xD0000000 && a < 0xE0000000) && r.steps.some((s) => s[0] === "mode" && s[1] === "fast"),
    `fast install: the table, then only the ${want} changed sectors of ${nApp}, 4 KiB each`);
  check(L.checks.length > 0 && L.checks.at(-1)[0] === nApp && r.bar.length > 0 &&
    r.bar.every((v, i) => i === 0 || v > r.bar[i - 1]) && r.bar.at(-1) <= 99,
    `fast install: the loader's 0x32 frames (${L.checks.length}), the bar from them, never back`);
  execFileSync(fastExe, ["rearm", flash]);
  const L2 = loader(fastExe, flash);
  const r2 = await write(L2, image);
  check(r2.ok && (await L2.wait()) === 0 && done(flash, image) && L2.sectors().length === 0,
    "the same package again: the table only, no sector sent");
}
{
  const { flash, image } = device(fastExe, "classic");
  const L = loader(fastExe, flash);
  const r = await write(L, image, true);
  check(r.ok && (await L.wait()) === 0 && done(flash, image) && L.hellos === 0 && Math.max(...L.reqs.filter(([a]) => a < 0xE0000000).map(([, n]) => n)) <= 512 &&
    r.steps.some((s) => s[0] === "write" && s[3] == null && s[2] > 0),
    `Updater.classic, new loader: the classic install (${L.reqs.length} reads of 512 B at most)`);
}
{
  const { flash, image } = device(oldExe, "old");
  const L = loader(oldExe, flash);
  const r = await write(L, image);
  check(r.ok && (await L.wait()) === 0 && done(flash, image) && L.hellos === 0 &&
    r.steps.some((s) => s[0] === "mode" && s[1] === "classic"),
    "a loader from before the fast install: no answer, the classic install");
}
{
  const { flash, image } = device(fastExe, "noloader");
  const plain = image.slice();
  plain.fill(0, 0x200, 0x210);                         // no Felucca loader's mark: as M-VAVE's firmware
  const L = loader(fastExe, flash);
  const r = await write(L, plain);
  check(r.ok && (await L.wait()) === 0 && L.hellos === 0 && !L.reqs.some(([a]) => a >= 0xD0000000 && a < 0xE0000000),
    "a package without a Felucca loader: no hello, the classic install");
}
{
  const { flash, image } = device(fastExe, "cut");
  const all = changed(app(flash), image);
  const L = loader(fastExe, flash, 30);
  const r = await write(L, image);
  await L.wait();
  const rest = changed(app(flash), image);
  check(!r.ok && !done(flash, image) && rest < all, `power cut after 30 sectors: stopped, ${rest} of ${all} left`);
  const L2 = loader(fastExe, flash);                   // the next power-on: the SPL starts the loader again
  const r2 = await write(L2, image);
  check(r2.ok && (await L2.wait()) === 0 && done(flash, image) && L2.sectors().length === rest,
    `... resumed: only the ${rest} sectors still different are sent`);
}
{
  const { flash, image } = device(fastExe, "damaged");
  const before = fs.readFileSync(flash);
  const bad = image.slice();
  bad[FL_OFF + 0x7005] ^= 0x10;                        // flash.bin damaged: its table no longer gives the UFW's CRC16
  const L = loader(fastExe, flash);
  const up = new Updater(L.access);
  up.pause = 0;
  const t0 = Date.now();
  const p = up.resume(bad, () => {});
  await new Promise((r) => setTimeout(r, 3000));
  L.proc.kill();
  await p.catch(() => {});
  check(/session -12/.test(L.err) && Buffer.compare(fs.readFileSync(flash), before) === 0 && Date.now() - t0 < 10000,
    "a damaged package: the table refused (-12), nothing erased or written");
}
// a loader writes up to where its own package's app area ends: one that waits for the rest of a shorter package (to
// 0x97000) would cut a longer one (to 0xAD000) short, and leave an FM-1 that doesn't start. So it's asked first
{
  const end = 0x97000, exe = build("ldr_shorter", true, end);
  const waits = (flash) => fs.readFileSync(flash).subarray(0xE4F00, 0xE4F08).some((b) => b !== 0xFF);   // the update record
  const enc = (b) => {                                 // (the UFW's cipher)
    for (let i = 0, k = 0xFFFF; i < b.length; i++) { b[i] ^= k & 0xFF; k = ((k << 1) ^ (k & 0x8000 ? 0x1021 : 0)) & 0xFFFF; }
    return b;
  };
  // a package with its parts changed: change(image, entries) -> the image, or nothing for the same one; then the checksums
  const remake = (image, change) => {
    const was = Buffer.from(image), plain = (at, n) => enc(Buffer.from(was.subarray(at, at + n)));
    const head = plain(0, 0x40), parts = Array.from({ length: head.readUInt16LE(8) }, (_, i) => plain(0x40 + i * 0x50, 0x50));
    const now = change(was, parts) || was;
    for (const p of parts) {
      const at = p.readUInt32LE(8);
      if ([0, 102].includes(p.readUInt16LE(0))) p.writeUInt16LE(ufwCrc16(now.subarray(at, at + p.readUInt32LE(12))), 4);
    }
    const list = Buffer.concat(parts.map(enc));
    list.copy(now, 0x40);
    head.writeUInt16LE(parts.length, 8); head.writeUInt32LE(now.length, 4); head.writeUInt16LE(ufwCrc16(list), 2);
    head.writeUInt16LE(ufwCrc16(head.subarray(2)), 0);
    enc(head).copy(now);
    return new Uint8Array(now);
  };
  // the package of a loader that ends there (no sector the same as another one's), and the loaders: the fast install's
  // and one from before it
  const ends = [0x93000, end, 0xAD000], fits = [], loaders = [];
  for (const [i, e] of ends.entries()) {
    loaders.push([e, build(`ldr_${i}`, true, e)], [e, build(`ldr_${i}_old`, false, e)]);
    fits.push(remake(device(loaders.at(-2)[1], `fits${i}`).image, (im) => {
      for (let k = FL_OFF + APP_LO + 32; k < im.length; k++) im[k] ^= 0x5A >> i;
    }));
  }
  const longer = fits[2];
  // one install on a loader that ends at at -> the error, the flash as it was, its package whole
  const one = async (ldr, name, image, at, port, classic) => {
    const { flash } = device(ldr, name), was = fs.readFileSync(flash), L = loader(ldr, flash, null, port);
    const r = await write(L, image, classic), ex = r.ok ? await L.wait() : L.proc.kill();
    return { code: r.code, same: was.equals(fs.readFileSync(flash)), whole: r.ok && ex === 0 && done(flash, image, at), L };
  };
  const all = await Promise.all(loaders.flatMap(([at, ldr], i) => fits.map(async (image, k) => {
    const r = await one(ldr, `pair${i}_${k}`, image, at);
    return ends[k] === at ? r.whole : r.code === "unfinished" && r.same;
  })));
  check(all.every(Boolean), `${all.length} pairs of a waiting loader and a package: its own installed, another's not begun`);
  const alsa = await one(exe, "alsa", longer, end, {}, true);
  check(alsa.code === "unfinished" && alsa.same && alsa.L.hellos === 0, "... and where only the classic install is possible (Linux)");

  const { flash, image } = device(exe, "waiting"), data = () => fs.readFileSync(flash).subarray(end, 0xE0000), was = data();
  const L = loader(exe, flash);
  const r = await write(L, longer), r2 = await write(L, longer);
  check(r.code === "unfinished" && r2.code === "unfinished" && waits(flash) && L.sectors().length === 0,
    "a longer package than the loader waits for: not begun, pressed again too");
  const r3 = await write(L, image);
  check(r3.ok && (await L.wait()) === 0 && done(flash, image, end) && data().equals(was),
    "... then its own package: finished, and what the app keeps above it is still there");

  // one of the first messages lost, or all of them doubled: another package is never begun, its own always gets there
  const old = loaders[3][1], ports = [{ copies: (_, k) => (k < 8 ? 2 : 1) }];
  for (let i = 0; i < 8; i++) for (const w of ["in", "out"]) ports.push({ copies: (way, k) => (way === w && k === i ? 0 : 1) });
  // (the header's second half lost at each of its three tries: the loader gives up for that, and begins again late)
  let halves = 0;
  ports.push({ copies: (way, _, size) => (way === "in" && size > 500 && ++halves > 1 && halves < 5 ? 0 : 1), once: true });
  const lost = await Promise.all(ports.flatMap((port, i) => port.once ? [one(exe, `lost${i}`, longer, end, port).then((x) => x.code === "unfinished" && x.same)] : [
    one(exe, `lost${i}`, longer, end, port).then((x) => x.code === "unfinished" && x.same),
    one(old, `lost${i}_old`, longer, end, port).then((x) => x.code === "unfinished" && x.same),
    one(exe, `lost${i}_own`, fits[1], end, port).then((x) => x.whole)]));
  check(lost.every(Boolean), `${lost.length} installs with a message lost or all doubled: the same`);

  // not asked (M-VAVE's loader isn't): the loader's first 0x32 stops it
  const net = device(exe, "net"), N = loader(exe, net.flash, null, { id: "ota-FM-1_015" });
  const r5 = await write(N, longer), few = N.sectors().length, r6 = await write(N, net.image);
  check(r5.code === "unfinished" && few > 0 && few <= 12 && r6.ok && (await N.wait()) === 0 && done(net.flash, net.image, end),
    "a longer package at a loader that wasn't asked: stopped at its first 0x32, then its own");

  // all written, the page gone at the loader's last question: answered, not asked anew
  const last = device(exe, "last"), Z = loader(exe, last.flash), say = Z.output.send;
  Z.output.send = (b) => { if (Z.reqs.some(([a]) => a === 0xF0000000)) throw new Error("gone"); say(b); };
  await write(Z, last.image);
  Z.output.send = say;
  const z2 = await write(Z, last.image);
  check(z2.ok && (await Z.wait()) === 0 && done(last.flash, last.image, end), "a loader at its last question: finished");

  const kept = device(exe, "kept"), K = loader(exe, kept.flash), send = K.output.send;
  K.output.send = (b) => { if (K.sectors().length > 20) throw new Error("unplugged"); send(b); };
  const k = await write(K, kept.image);
  K.output.send = send;                                // back while the loader still asks for the next sector
  const k2 = await write(K, longer), waiting = waits(kept.flash), k3 = await write(K, longer);
  const k4 = await write(K, kept.image);
  check(!k.ok && k2.code === "stopped" && waiting && k3.code === "unfinished" && k4.ok && (await K.wait()) === 0 &&
    done(kept.flash, kept.image, end),
    "... in the install it kept after an unplugged cable: stopped too, then its own");

  // what the loader says is the app area's sectors, whatever else the package brings
  const res = device(exe, "regions", "res"), extra = Buffer.alloc(0x2000, 0x77);
  const regions = remake(res.image, (im, parts) => {
    const p = Buffer.alloc(0x50);
    p.writeUInt16LE(102, 0); p.writeUInt32LE(im.length, 8); p.writeUInt32LE(extra.length, 12);
    p.writeUInt32LE(0xE6000, 0x14);
    parts.push(p);
    return Buffer.concat([im, extra]);
  });
  const R = loader(exe, res.flash), r4 = await write(R, regions);
  check(r4.ok && (await R.wait()) === 0 && done(res.flash, regions, end) &&
    fs.readFileSync(res.flash).subarray(0xE6000, 0xE8000).equals(extra) &&
    R.checks.every(([, all]) => all === (ufwEntries(regions)[0].len - APP_LO) / CHUNK),
    "a package with a resource region and an extra one: the same number, installed");

  const page = fs.readFileSync("web/installer.html", "utf8");
  check((page.match(/^ {4}unfinished: "/gm) || []).length === 2 && /FAILS = new Set\(\[[^\]]*"unfinished"/.test(page),
    "the page says it in both languages");
}
{
  const X = "Mozilla/5.0 (X11; ", A = [X + "Linux x86_64) Chrome/142", X + "CrOS x86_64 14541.0.0) Chrome/142"];
  const B = ["Mozilla/5.0 (Linux; Android 10; K) Chrome/142 Mobile", "Mozilla/5.0 (Windows NT 10.0; Win64; x64)", "Mozilla/5.0 (Macintosh)", undefined];
  check(A.every(isAlsa) && !B.some(isAlsa), "Linux and ChromeOS take the classic install (ALSA's 4096-byte buffer)");
}
check(hex(FAST_HELLO) === "f0003245190000400000203807f7", "the hello: the vector shared with the other hosts");
{
  const d = new Uint8Array(8192);
  for (let i = 0; i < 8192; i++) d[i] = ((i * 31) ^ (i >> 8)) & 0xFF;
  check(hex(sectorTable(d, 0, 2)) === "6204a25f925f5cc59b283583", "the table: the vector shared with the other hosts");
}
fs.rmSync(TMP, { recursive: true, force: true });
console.log(fails ? `FAST INSTALLER TESTS FAILED (${fails})` : "fast installer tests passed");
process.exit(fails ? 1 : 0);
