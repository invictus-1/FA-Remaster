// plant_make.mjs ORDER.json: makes one plant set (core.mjs) and packs its pictures with texconv.
// core.mjs runs the outside generator's code, so it runs shut in: `node --permission` lets it read the generator, this folder and its order, and write its own folder, nothing else.
import { spawnSync } from 'node:child_process'
import { readFileSync, writeFileSync, copyFileSync, mkdirSync, existsSync } from 'node:fs'
import { dirname, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'
// whatever goes wrong, the last line says what
const fail = (why, code = 1) => { console.error(why); process.exit(code) }, reason = (s) => { const l = s.split(/\r?\n/).map((x) => x.trim()).filter(Boolean); return l.find((x) => /^(Uncaught )?([A-Za-z]*Error\b.*?:|FATAL ERROR)/.test(x)) ?? l.find((x) => /FAILED|ERROR/.test(x)) ?? l.at(-1) }
process.on('uncaughtException', (e) => { console.error(e.stack); fail(`${e.name}: ${e.message.split('\n')[0]}`) })
const start = (what, cmd, args, out = 'inherit') => { const r = spawnSync(cmd, args, { stdio: ['ignore', out, 'pipe'], encoding: 'utf8', maxBuffer: 1 << 26 }), said = (r.stdout ?? '') + (r.stderr ?? ''); if (said) (r.status === 0 ? console.log : console.error)(said.trimEnd()); if (r.status !== 0) fail(`${what}: ${(r.error ? r.error.message : said && reason(said)) || `ended with ${r.status ?? r.signal}`}`) }
const here = dirname(fileURLToPath(import.meta.url)), file = process.argv[2], slash = (p) => resolve(p).replace(/\\/g, '/')
if (!file) fail('node plant_make.mjs ORDER.json   or   node plant_make.mjs --list GENERATOR OUT.json', 2)
if (file === '--list') {   // the species there are
  const [gen, to] = [slash(process.argv[3]), slash(process.argv[4])]; mkdirSync(dirname(to), { recursive: true })
  start('the species', process.execPath, ['--permission', `--allow-fs-read=${gen}/`, `--allow-fs-read=${gen}/../`, `--allow-fs-read=${slash(here)}/`, `--allow-fs-write=${to}`, `${slash(here)}/species.mjs`, gen, to]); process.exit(0)
}
const o = JSON.parse(readFileSync(file, 'utf8')); for (const k of ['name', 'species', 'out', 'treegen', 'virtual', 'texconv']) if (!o[k]) fail(`the order has no "${k}"`, 2)
for (const k of ['levels', 'px', 'seeds', 'heights', 'groups', 'leaf', 'bark']) if (o[k] !== undefined && !Array.isArray(o[k])) fail(`the order's "${k}" is no list`, 2)
if (!/^[a-z0-9_]+$/.test(o.name)) fail('name: small letters, digits and _ only', 2)
const out = slash(o.out); mkdirSync(out, { recursive: true }); const own = `${out}/${o.name}_order.json`; writeFileSync(own, JSON.stringify({ ...o, out }, null, 1))
start('the plant', process.execPath, ['--permission', `--allow-fs-read=${slash(o.treegen)}/`, `--allow-fs-read=${slash(o.treegen)}/../`, `--allow-fs-read=${slash(here)}/`, `--allow-fs-read=${out}/`, `--allow-fs-write=${out}/`, `${slash(here)}/core.mjs`, own])
// (written over in place; -m keeps our own smaller pictures, whose leaves do not thin out)
for (const [k, f] of [['albedo', 'BC3_UNORM'], ['normal', 'BC3_UNORM'], ['spec', 'BC3_UNORM'], ['ao', 'BC1_UNORM']]) start('texconv', o.texconv, ['-nologo', '-y', '-nogpu', '-f', f, '-m', String(Math.log2(o.size ?? 2048) + (k === 'spec' || k === 'ao' ? 0 : 1)), '-bc', 'u', '-sepalpha', '-dx9', '-o', out, `${out}/${o.name}_${k}.dds`], 'pipe')
const licence = [`${slash(o.treegen)}/../LICENSE`, `${slash(o.treegen)}/LICENSE`].find(existsSync); if (licence) copyFileSync(licence, `${out}/LICENSE_TreeGen_Studio.txt`); else fail('no LICENSE beside the generator')
console.log('PLANT READY', `${out}/${o.name}.json`)
