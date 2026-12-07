// Turns the logs of measure.sh into results.md and results.json (medians of
// the rounds). Run again on a results folder at any time:
//
//   node summarize.mjs results/<date>-<target> [build folder with the size output]
//
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Pinscope
import fs from 'node:fs';
import path from 'node:path';

const [out, work] = process.argv.slice(2);
const median = (xs) => { const s = xs.filter(Number.isFinite).sort((a, b) => a - b); return s.length ? s[Math.floor(s.length / 2)] : NaN; };
const kb = (n) => (Number.isFinite(n) ? (n / 1024).toFixed(1) : '-');
const num = (n) => (Number.isFinite(n) ? n : '-');
const names = ['pinscope', 'pinscope-pq', 'tls13', 'tls12', 'pq-frag16', 'pq-frag8', 'pq-frag4'];

// Image and static RAM: from `idf.py size` in the build folder, kept in sizes.json.
const sizesFile = path.join(out, 'sizes.json');
const sizes = fs.existsSync(sizesFile) ? JSON.parse(fs.readFileSync(sizesFile, 'utf8')) : {};
for (const name of names) {
  const file = work && path.join(work, `${name}-size.txt`);
  if (!file || !fs.existsSync(file)) continue;
  const text = fs.readFileSync(file, 'utf8');
  const image = parseInt((text.match(/pq_benchmark\.bin binary size (0x[0-9a-f]+)/) || [])[1], 16);
  const cell = (s) => Number((text.match(new RegExp(`\\.${s}\\s*│\\s*(\\d+)`)) || [])[1]);
  if (Number.isFinite(image)) sizes[name] = { image, static: cell('bss') + cell('data') };
}
fs.writeFileSync(sizesFile, JSON.stringify(sizes, null, 2) + '\n');

const rows = {};
for (const name of names) {
  const file = path.join(out, `${name}.log`);
  if (!fs.existsSync(file)) continue;
  const text = fs.readFileSync(file, 'utf8');
  const rounds = [...text.matchAll(/^MEASURE mode=\S+ .*$/gm)].map(([line]) =>
    Object.fromEntries(line.split(' ').slice(1).map((kv) => kv.split('=')).map(([k, v]) => [k, Number(v)])));
  const hs = [...text.matchAll(/handshake: (\d+) ms in all/g)].map((m) => Number(m[1]));
  const spare = [...text.matchAll(/kem task: (\d+) bytes of stack never used/g)].map((m) => Number(m[1]));
  rows[name] = {
    connected: rounds.filter((r) => r.ok).length, rounds: rounds.length,
    connect_ms: median(rounds.filter((r) => r.ok).map((r) => r.connect_ms)), handshake_ms: median(hs),
    held: median(rounds.map((r) => r.held)), peak: median(rounds.map((r) => r.peak)),
    free_before: median(rounds.map((r) => r.free_before)), largest_block: median(rounds.map((r) => r.largest_block)),
    kem_stack_spare: spare.length ? Math.min(...spare) : NaN,
    image: sizes[name]?.image ?? NaN, static: sizes[name]?.static ?? NaN,
  };
}

let md = `# Connection cost on the board\n\nMedians of the rounds. *Held*: heap the open connection keeps. *Peak*: the most it took at any moment while connecting, sampled every millisecond. *Largest block*: the largest free heap block before connecting (small when the heap was cut into pieces on purpose). Connect times include the network: see the README.\n\n`;
md += '| Variant | Connected | Connect ms | Handshake ms | Held KB | Peak KB | Free before KB | Largest block KB | ML-KEM task stack spare | Image bytes | Static RAM bytes |\n|---|---|---|---|---|---|---|---|---|---|---|\n';
for (const [name, r] of Object.entries(rows)) {
  md += `| ${name} | ${r.connected}/${r.rounds} | ${num(r.connect_ms)} | ${num(r.handshake_ms)} | ${kb(r.held)} | ${kb(r.peak)} | ${kb(r.free_before)} | ${kb(r.largest_block)} | ${num(r.kem_stack_spare)} | ${num(r.image)} | ${num(r.static)} |\n`;
}
const c = rows.pinscope, q = rows['pinscope-pq'];
if (c && q && Number.isFinite(c.image) && Number.isFinite(q.image)) {
  md += `\nThe post-quantum handshake adds ${((q.image - c.image) / 1024).toFixed(1)} KB of flash and ${q.static - c.static} bytes of static RAM.\n`;
}
fs.writeFileSync(path.join(out, 'results.md'), md);
const clean = (o) => JSON.parse(JSON.stringify(o, (k, v) => (typeof v === 'number' && !Number.isFinite(v) ? null : v)));
fs.writeFileSync(path.join(out, 'results.json'), JSON.stringify(clean({ target: process.env.TARGET || null, variants: rows }), null, 2) + '\n');
console.log('\n' + md);
