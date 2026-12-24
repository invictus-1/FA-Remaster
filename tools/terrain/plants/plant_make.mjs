// plant_make.mjs ORDER.json: makes one plant set (core.mjs) and packs its pictures with texconv.
// core.mjs runs the outside generator's code, so it runs shut in: `node --permission` lets it read the generator, this folder and its order, and write its own folder, nothing else.
// A set is made in <out>/.making_<process> and put in its place when it is whole: blueprints last, the report last of all.
// A run that fails leaves the set that was there as it was; after one that was killed at the very end, the next run of that name puts it back first.
import { spawnSync } from 'node:child_process'
import { readFileSync, writeFileSync, copyFileSync, mkdirSync, existsSync, readdirSync, renameSync, rmSync, statSync, lstatSync, realpathSync } from 'node:fs'
import { createServer } from 'node:net'
import { createHash } from 'node:crypto'
import { basename, dirname, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'
// whatever goes wrong, the last line says what
let making = ''; const clean = () => { if (making) try { rmSync(making, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 }) } catch { } making = '' }
// (never process.exit: right after the start it now and then crashes Node itself; a thrown Stop ends the run as well, and by itself)
class Stop extends Error { }
const fail = (why, code = 1) => { clean(); console.error(why); process.exitCode = code; throw new Stop() }, reason = (s) => { const l = s.split(/\r?\n/).map((x) => x.trim()).filter(Boolean); return l.find((x) => /^(Uncaught )?([A-Za-z]*Error\b.*?:|FATAL ERROR)/.test(x)) ?? l.find((x) => /FAILED|ERROR/.test(x)) ?? l.at(-1) }
process.on('uncaughtException', (e) => { if (e instanceof Stop) return; clean(); console.error(`${e.stack}\n${e.name}: ${e.message.split('\n')[0]}`); process.exitCode = 1 })
const start = (what, cmd, args, out = 'inherit') => { const r = spawnSync(cmd, args, { stdio: ['ignore', out, 'pipe'], encoding: 'utf8', maxBuffer: 1 << 26 }), said = (r.stdout ?? '') + (r.stderr ?? ''); if (said) (r.status === 0 ? console.log : console.error)(said.trimEnd()); if (r.status !== 0) fail(`${what}: ${(r.error ? r.error.message : said && reason(said)) || `ended with ${r.status ?? r.signal}`}`) }
const here = dirname(fileURLToPath(import.meta.url)), file = process.argv[2], slash = (p) => resolve(p).replace(/\\/g, '/'), bad = (why) => fail(why, 2)
const use = 'node plant_make.mjs ORDER.json   or   node plant_make.mjs --list GENERATOR OUT.json'
if (+process.versions.node.split('.')[0] < 24) bad(`needs Node 24 or newer, this is ${process.versions.node}`)
if (!file || (file === '--list' && process.argv.length < 5)) bad(use)
if (file === '--list') {   // the species there are
  const [gen, to] = [slash(process.argv[3]), slash(process.argv[4])]; mkdirSync(dirname(to), { recursive: true })
  start('the species', process.execPath, ['--permission', `--allow-fs-read=${gen}/`, `--allow-fs-read=${gen}/../`, `--allow-fs-read=${slash(here)}/`, `--allow-fs-write=${to}`, `${slash(here)}/species.mjs`, gen, to]); throw new Stop()
}

// ---- the order, looked over before anything is grown ----
// (an order that lies where its copy goes was moved with the set, if a run was stopped in that moment)
const set = basename(file).replace(/_order\.json$/, ''), moved = `${dirname(resolve(file))}/.before_${set}/set/${basename(file)}`, text = readFileSync(!existsSync(file) && existsSync(moved) ? moved : file, 'utf8').replace(/^\uFEFF/, ''); let o; try { o = JSON.parse(text) } catch (e) { bad(`the order is no JSON: ${e.message.split('\n')[0]}`) }
if (!o || typeof o !== 'object' || Array.isArray(o)) bad('the order is no list of words: {"name": ..., "species": ...}')
const num = (lo, hi, whole) => (v) => (typeof v === 'number' && v >= lo && v <= hi && (!whole || Number.isInteger(v)) ? '' : `is ${whole ? 'a whole number' : 'a number'}, ${lo} to ${hi}`)
const list = (one, lo, hi) => (v) => (Array.isArray(v) && v.length >= lo && v.length <= hi && v.every((x) => !one(x)) ? '' : `is a list of ${lo === hi ? lo : `${lo} to ${hi}`}, each of which ${one(NaN)}`)
const words = (v) => (typeof v === 'string' && v.trim() ? '' : 'is a text'), flag = (v) => (typeof v === 'boolean' ? '' : 'is true or false'), part = (v) => (v && typeof v === 'object' && !Array.isArray(v) ? '' : 'is a part, {...}')
const named = (v) => (typeof v === 'string' && /^[a-z0-9_]{1,64}$/.test(v) && !/^(con|prn|aux|nul|com\d|lpt\d)$/.test(v) ? '' : 'has small letters, digits and _ only, 64 at most (and is no name of Windows\' own)')
const path = (v) => (typeof v === 'string' && /^\/[A-Za-z0-9_\/.-]+$/.test(v) && !v.includes('..') && !v.endsWith('/') ? '' : 'is a path of the game, /maps/...'), seed = num(-2147483648, 4294967295, true), colour = list(num(0, 255), 3, 3), shade = num(0, 10)
const look = (v, kinds, needed, where) => {
  for (const k of needed) if (v[k] === undefined || v[k] === '') bad(`${where} has no "${k}"`)
  for (const [k, x] of Object.entries(v)) { if (!Object.hasOwn(kinds, k)) bad(`${where} has a word nobody knows: "${k}"`); const why = kinds[k](x); if (why) bad(`${where}: "${k}" ${why}`) }
}
look(o, { name: named, species: words, out: words, treegen: words, virtual: path, texconv: words, seeds: list(seed, 1, 8), height: num(0.05, 100), heights: list(num(0.1, 10), 1, 8), slim: num(0.3, 1), metres: num(0.1, 200), levels: list(num(4, 30000), 4, 4), px: list(num(4, 1024), 3, 4),
  leaf: colour, bark: colour, groups: list(part, 0, 16), sink: num(0, 20), own: flag, curve: flag, recipe: part, size: (v) => ([512, 1024, 2048, 4096].includes(v) ? '' : 'is 512, 1024, 2048 or 4096'), relief: shade, depth: shade, soft: shade, up: shade, sky: shade, through: shade, rough: shade, grain: shade, tone: list(shade, 3, 3), barkTone: list(shade, 3, 3) },
  ['name', 'species', 'out', 'treegen', 'virtual', 'texconv'], 'the order')
const taken = new Set((o.seeds ?? [1]).map((_, i) => (o.own && !i ? o.name : `${o.name}_${'abcdefgh'[i]}`)))
for (const [i, g] of (o.groups ?? []).entries()) {
  const place = (v) => (Array.isArray(v) && (v.length === 2 || v.length === 3) && v.every((x) => typeof x === 'number' && Math.abs(x) <= 1000) && !(v[2] < 0) ? '' : 'is [x, z] or [x, z, height]')
  look(g, { name: named, count: num(1, 256, true), radius: num(0.01, 1000), apart: num(0, 1000), seed, long: num(0.01, 100), low: num(0.05, 10), high: num(0.05, 10), places: list(place, 1, 256) }, g.places ? ['name'] : ['name', 'count', 'radius'], `group ${i + 1}`)
  if (taken.has(g.name)) bad(`two plants are called ${g.name}`); taken.add(g.name)
}
if (!existsSync(`${slash(o.treegen)}/index.js`)) fail(`the generator is not there: ${slash(o.treegen)}/index.js`)
const licence = [`${slash(o.treegen)}/../LICENSE`, `${slash(o.treegen)}/LICENSE`].find(existsSync); if (!licence) fail('no LICENSE beside the generator: without it no set may be made')
if (!existsSync(o.texconv) || !statSync(o.texconv).isFile()) fail(`texconv is not there: ${o.texconv}`)

// ---- what is there already ----
mkdirSync(o.out, { recursive: true })
const out = slash(o.out), report = `${o.name}.json`, orderFile = `${o.name}_order.json`, licenceFile = 'LICENSE_TreeGen_Studio.txt', away = `${out}/.before_${o.name}`, there = (f) => { try { return lstatSync(`${out}/${f}`, { bigint: true }) } catch { return null } }
// the files a set of these plants may have (the licence stands beside them, for all sets of the folder together, and is never taken away): only such are ever written over or removed
const model = (n, g = '') => [`${g}${n}_prop.bp`, ...[0, 1, 2, 3].map((i) => `${g}${n}_lod${i}.scm`)], plantsOf = (n, own) => Array.from({ length: n }, (_, i) => (own && !i ? o.name : `${o.name}_${'abcdefgh'[i]}`))
const filesOf = (n, groups, own) => [report, orderFile, `${o.name}_atlas.png`, ...['albedo', 'normal', 'spec', 'ao'].map((k) => `${o.name}_${k}.dds`), ...Array.from({ length: n }, (_, i) => `${o.name}_${'abcdefgh'[i]}_sheet.png`), ...plantsOf(n, own).flatMap((x) => model(x)), ...groups.flatMap((x) => model(x, own ? '' : 'groups/'))]
const again = (what, f) => { for (let k = 0; ; k++) try { return what() } catch (e) { if (k > 20) throw new Error(`${out}/${f} (${e.code}): is it open in another program?`); wait(250) } }, wait = (ms) => Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, ms)   // (a virus scanner holds what is new)
// Named pipes are the locks: they let go by themselves however a run ends. One run a set at a time, and one change of sets at a time in a folder.
const lock = (what, tries) => new Promise((go, no) => {
  const id = createHash('sha256').update(`${realpathSync.native(out)}/${what}`.toLowerCase()).digest('hex').slice(0, 32), s = createServer(); let k = 0
  s.on('error', () => { if (++k < tries) setTimeout(listen, 200); else try { fail(what ? `another run makes ${o.name} in ${out}` : `another run changes the sets in ${out}`) } catch (e) { no(e) } })
  const listen = () => s.listen(process.platform === 'win32' ? `\\\\.\\pipe\\plant_make_${id}` : `\0plant_make_${id}`, () => { s.unref(); go(() => new Promise((done) => s.close(done))) }); listen()
})
await lock(o.name, 1); let letGo = await lock('', 600)
// The change of sets: the old set's files go to .before_<name>/set, the new ones come in, the report last; .before_<name>/changes lists both, the new ones by what the disk knows them by. Wherever that was stopped, settle() puts the old set back, or,
// when the new report is in its place, keeps the new one. The list goes first in the end: a folder without it only waits to be deleted.
const mark = (path) => { const s = lstatSync(path, { bigint: true }); return `${s.ino} ${s.size} ${s.mtimeNs}` }, changesOf = (dir) => { const c = JSON.parse(readFileSync(`${dir}/changes`, 'utf8')), ok = (f) => /^(groups\/)?[a-z0-9_]+\.(json|scm|bp|dds|png)$/.test(f); if (!Array.isArray(c.was) || !c.now || ![...c.was, ...Object.keys(c.now)].every(ok)) throw new Error(`${dir}/changes is no list of this maker's`); return c }
const realGroups = () => { const g = there('groups'); if (g && !g.isDirectory()) throw new Error(`${out}/groups is there and no folder`) }
const settle = () => {
  if (existsSync(`${away}/changes`)) {
    realGroups(); const { was, now } = changesOf(away), moved = (f) => existsSync(`${away}/set/${f}`), ours = (f) => there(f) && mark(`${out}/${f}`) === now[f]
    if (!(there(report) && (!was.includes(report) || moved(report)))) {   // (the older report goes first of all and the new one comes last)
      const f = was.find((x) => moved(x) && there(x) && !ours(x)); if (f) throw new Error(`${out}/${f} is there and not of this maker's set ${o.name}`)
      for (const f of Object.keys(now)) if (ours(f)) again(() => rmSync(`${out}/${f}`), f)
      for (const f of was) if (moved(f)) again(() => renameSync(`${away}/set/${f}`, `${out}/${f}`), f)
    }
    again(() => rmSync(`${away}/changes`), `.before_${o.name}/changes`)
  }
  if (existsSync(away)) again(() => rmSync(away, { recursive: true, force: true }), `.before_${o.name}`)
}
try { settle() } catch (e) { fail(`what an earlier run left in ${away} cannot be put right: ${e.message}`) }
let old = null; if (there(report)) { try { old = JSON.parse(readFileSync(`${out}/${report}`, 'utf8')) } catch { } if (!old?.species || !Array.isArray(old.variants)) fail(`${out}/${report} is there and no report of this maker's: another name, or another folder`) }
const given = (() => { try { return realpathSync.native(file) === realpathSync.native(`${out}/${orderFile}`) } catch { return false } })()   // (the order itself may lie where its copy goes)
const groupsOf = (l) => (Array.isArray(l) ? l.map((g) => g?.name).filter((n) => !named(n)) : [])
const was = [...new Set([...(old ? filesOf(Math.min(8, old.variants.length), groupsOf(old.groups), old.variants[0]?.name === o.name).filter((f) => !Array.isArray(old.files) || old.files.includes(f)) : []), ...(given ? [orderFile] : [])])].filter((f) => there(f)?.isFile())
const mine = filesOf((o.seeds ?? [1]).length, (o.groups ?? []).map((g) => g.name), o.own)
const free = () => {   // is every place this set wants its own, or empty?
  realGroups(); const f = mine.find((x) => !was.includes(x) && there(x)); if (f) throw new Error(`${out}/${f} is there and not of this maker's set ${o.name}: another name, or another folder`)
  for (const d of readdirSync(out)) if (d.startsWith('.before_') && d !== `.before_${o.name}` && existsSync(`${out}/${d}/changes`)) { const c = changesOf(`${out}/${d}`), x = [...c.was, ...Object.keys(c.now)].find((f) => mine.includes(f)); if (x) throw new Error(`the set ${d.slice(8)} in ${out} was stopped while it changed and has ${x} too: make that one again first`) }
}
const tryFree = () => { try { free() } catch (e) { fail(e.message) } }; tryFree()
for (const f of readdirSync(out)) { const m = /^\.making_(\d+)$/.exec(f); if (!m) continue; let runs = +m[1] !== process.pid; if (runs) try { process.kill(+m[1], 0) } catch (e) { runs = e.code === 'EPERM' } if (!runs) try { rmSync(`${out}/${f}`, { recursive: true, force: true }) } catch { } }   // (what a run left that was stopped)
await letGo()

// ---- made beside its place ----
making = `${out}/.making_${process.pid}`; mkdirSync(making); const own = `${making}/${o.name}_order.json`; writeFileSync(own, JSON.stringify({ ...o, out: making }, null, 1))
start('the plant', process.execPath, ['--permission', `--allow-fs-read=${slash(o.treegen)}/`, `--allow-fs-read=${slash(o.treegen)}/../`, `--allow-fs-read=${slash(here)}/`, `--allow-fs-read=${making}/`, `--allow-fs-write=${making}/`, `${slash(here)}/core.mjs`, own])
// (written over in place; -m keeps our own smaller pictures, whose leaves do not thin out)
for (const [k, f] of [['albedo', 'BC3_UNORM'], ['normal', 'BC3_UNORM'], ['spec', 'BC3_UNORM'], ['ao', 'BC1_UNORM']]) start('texconv', o.texconv, ['-nologo', '-y', '-nogpu', '-f', f, '-m', String(Math.log2(o.size ?? 2048) + (k === 'spec' || k === 'ao' ? 0 : 1)), '-bc', 'u', '-sepalpha', '-dx9', '-o', making, `${making}/${o.name}_${k}.dds`], 'pipe')
for (const k of ['albedo', 'normal', 'spec', 'ao']) if (readFileSync(`${making}/${o.name}_${k}.dds`).toString('latin1', 84, 87) !== 'DXT') fail(`texconv left ${o.name}_${k}.dds as it was`)
copyFileSync(licence, `${making}/LICENSE_TreeGen_Studio.txt`); writeFileSync(own, JSON.stringify({ ...o, out }, null, 1))

// ---- and put there: models and pictures, then the blueprints (core.mjs writes them as .bp.new), then the report ----
const files = readdirSync(making, { recursive: true }).map((f) => f.replace(/\\/g, '/')).filter((f) => f !== licenceFile && statSync(`${making}/${f}`).isFile()), last = `${o.name}.json.new`, plain = (f) => f.replace(/\.new$/, ''), rank = (f) => (f === last ? 2 : f.endsWith('.new') ? 1 : 0)
const more = files.map(plain).find((f) => !mine.includes(f)); if (more) fail(`${more} is no file of a set (a fault of this maker's)`)
const made = JSON.parse(readFileSync(`${making}/${last}`, 'utf8')); made.files = files.map(plain).sort(); writeFileSync(`${making}/${last}`, JSON.stringify(made, null, 1))
letGo = await lock('', 600); tryFree()
try {
  mkdirSync(`${away}/set/groups`, { recursive: true }); if (!there(licenceFile)) renameSync(`${making}/${licenceFile}`, `${out}/${licenceFile}`)
  writeFileSync(`${away}/changes.new`, JSON.stringify({ was, now: Object.fromEntries(files.map((f) => [plain(f), mark(`${making}/${f}`)])) })); renameSync(`${away}/changes.new`, `${away}/changes`)
  for (const f of was.sort((a, b) => (b === report) - (a === report) || b.endsWith('.bp') - a.endsWith('.bp'))) again(() => renameSync(`${out}/${f}`, `${away}/set/${f}`), f)
  for (const f of files.sort((a, b) => rank(a) - rank(b))) { mkdirSync(dirname(`${out}/${f}`), { recursive: true }); again(() => renameSync(`${making}/${f}`, `${out}/${plain(f)}`), plain(f)) }
} catch (e) {
  let back = 'the set that was there stays as it was'; try { settle() } catch (x) { back = `and the older set cannot go back: ${x.message}; the next run tries it again` }
  fail(`cannot be put in its place: ${e.message}; ${back}`)
}
try { settle() } catch { }   // (the older set is cleared away; what cannot be is left to the next run)
clean(); await letGo(); console.log('PLANT READY', `${out}/${report}`)
