// plant_make.mjs ORDER.json: makes one plant set (core.mjs) and packs its pictures with texconv.
// core.mjs runs the outside generator's code, so it runs shut in: `node --permission` lets it read the generator, this folder and its order, and write its own folder, nothing else.
import { spawnSync } from 'node:child_process'
import { readFileSync, writeFileSync, copyFileSync, mkdirSync, existsSync } from 'node:fs'
import { dirname, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'
const here = dirname(fileURLToPath(import.meta.url)), file = process.argv[2], slash = (p) => resolve(p).replace(/\\/g, '/')
if (!file) { console.error('node plant_make.mjs ORDER.json   or   node plant_make.mjs --list GENERATOR OUT.json'); process.exit(2) }
if (file === '--list') {   // the species there are
  const [gen, to] = [slash(process.argv[3]), slash(process.argv[4])]; mkdirSync(dirname(to), { recursive: true })
  const r = spawnSync(process.execPath, ['--permission', `--allow-fs-read=${gen}/`, `--allow-fs-read=${gen}/../`, `--allow-fs-read=${slash(here)}/`, `--allow-fs-write=${to}`, `${slash(here)}/species.mjs`, gen, to], { stdio: 'inherit' }); process.exit(r.status ?? 1)
}
const o = JSON.parse(readFileSync(file, 'utf8')); for (const k of ['name', 'species', 'out', 'treegen', 'virtual', 'texconv']) if (!o[k]) { console.error(`the order has no "${k}"`); process.exit(2) }
if (!/^[a-z0-9_]+$/.test(o.name)) { console.error('name: small letters, digits and _ only'); process.exit(2) }
const out = slash(o.out); mkdirSync(out, { recursive: true }); const own = `${out}/${o.name}_order.json`; writeFileSync(own, JSON.stringify({ ...o, out }, null, 1))
const run = (cmd, args) => { const r = spawnSync(cmd, args, { stdio: 'inherit' }); if (r.status !== 0) { console.error(`${args[0] ?? cmd}: exit ${r.status ?? r.signal ?? r.error}`); process.exit(1) } }
run(process.execPath, ['--permission', `--allow-fs-read=${slash(o.treegen)}/`, `--allow-fs-read=${slash(o.treegen)}/../`, `--allow-fs-read=${slash(here)}/`, `--allow-fs-read=${out}/`, `--allow-fs-write=${out}/`, `${slash(here)}/core.mjs`, own])
// (written over in place; -m keeps our own smaller pictures, whose leaves do not thin out)
for (const [k, f] of [['albedo', 'BC3_UNORM'], ['normal', 'BC3_UNORM'], ['spec', 'BC3_UNORM'], ['ao', 'BC1_UNORM']]) run(o.texconv, ['-nologo', '-y', '-nogpu', '-f', f, '-m', String(Math.log2(o.size ?? 2048) + (k === 'spec' || k === 'ao' ? 0 : 1)), '-bc', 'u', '-sepalpha', '-dx9', '-o', out, `${out}/${o.name}_${k}.dds`])
const licence = [`${slash(o.treegen)}/../LICENSE`, `${slash(o.treegen)}/LICENSE`].find(existsSync); if (licence) copyFileSync(licence, `${out}/LICENSE_TreeGen_Studio.txt`); else { console.error('no LICENSE beside the generator'); process.exit(1) }
console.log('PLANT READY', `${out}/${o.name}.json`)
