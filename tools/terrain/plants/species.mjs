// species.mjs GENERATOR OUT.json: the generator's species with their kind, for a page to pick from. Runs inside `node --permission` (plant_make.mjs --list starts it).
import { writeFileSync } from 'node:fs'
import { pathToFileURL } from 'node:url'
const G = await import(pathToFileURL(process.argv[2] + '/index.js')), kindOf = (n) => G.plantKind[n] ?? "tree"
const all = Object.keys(G.presets).map((name) => ({ name, kind: kindOf(name) })).sort((a, b) => (a.name < b.name ? -1 : 1)), kinds = {}
for (const s of all) kinds[s.kind] = (kinds[s.kind] ?? 0) + 1
writeFileSync(process.argv[3], JSON.stringify({ count: all.length, kinds, species: all })); console.log(all.length, 'species', JSON.stringify(kinds))
