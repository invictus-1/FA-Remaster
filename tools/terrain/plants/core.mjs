// core.mjs: one plant set for the game. Runs inside `node --permission` (plant_make.mjs starts it): reads the generator and its order, writes its own folder.
//   node core.mjs ORDER.json      (what an order holds: README.md)
// The full tree comes from TreeGen Studio (MIT, SamG-Coder; its files are read, never changed). Everything from there on is ours:
//   1. the full tree's leaves are put into groups that lie flat and hang together (split), one card a group;
//   2. a few of those groups, wood and all, are drawn as pictures (the atlas); each card takes the picture that is most like its own group;
//   3. trunk and limbs are built anew as tubes from the generator's own branch lines, the ones that show most first;
//   4. a meter draws the level beside the full tree at the size it is for, from play cameras, and picks how many triangles go to wood and how large the cards are.
import { readFileSync, writeFileSync, mkdirSync } from 'node:fs'
import { deflateSync } from 'node:zlib'
import { pathToFileURL } from 'node:url'
const order = JSON.parse(readFileSync(process.argv[2], 'utf8')), OUT = order.out
const { createTree, presets } = await import(pathToFileURL(order.treegen + '/index.js'))
if (!Object.hasOwn(presets, order.species)) throw new Error(`the generator has no species "${order.species}"`)   // (it would grow some other tree without a word)
const t00 = performance.now(), say = (...a) => console.log(((performance.now() - t00) / 1000).toFixed(1).padStart(6), ...a)

// ---- small vector and number helpers
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2], add = (a, b, k = 1) => [a[0] + b[0] * k, a[1] + b[1] * k, a[2] + b[2] * k], sub = (a, b) => add(a, b, -1), mul = (a, k) => [a[0] * k, a[1] * k, a[2] * k]
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]], len = (a) => Math.hypot(a[0], a[1], a[2]), unit = (a, or = [0, 1, 0]) => { const l = len(a); return l > 1e-9 ? mul(a, 1 / l) : or }
const clamp = (x, a = 0, b = 1) => Math.min(b, Math.max(a, x)), mix = (a, b, t) => a + (b - a) * t, at3 = (A, i) => [A[3 * i], A[3 * i + 1], A[3 * i + 2]]
const chance = (seed) => () => { seed |= 0; seed = (seed + 0x6d2b79f5) | 0; let t = Math.imul(seed ^ (seed >>> 15), 1 | seed); t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t; return ((t ^ (t >>> 14)) >>> 0) / 4294967296 }
const lin = Float32Array.from({ length: 256 }, (_, i) => { const c = i / 255; return c <= 0.04045 ? c / 12.92 : ((c + 0.055) / 1.055) ** 2.4 }), srgb = (x) => { x = clamp(x); return x <= 0.0031308 ? x * 12.92 : 1.055 * x ** (1 / 2.4) - 0.055 }

// ---- the full tree, taken apart: wood by branch, leaves by the branch they hang on; in world units, foot at 0
const mapOf = (tex) => tex && { w: tex.image.width, h: tex.image.height, data: tex.image.data }
function full(recipe, tall) {
  const tree = createTree(recipe), [wg, lg] = tree.children.map((m) => m.geometry), A = (g, k) => g.attributes[k].array
  let top = 0; for (const g of [wg, lg]) { const p = A(g, 'position'); for (let i = 1; i < p.length; i += 3) top = Math.max(top, p[i]) }
  const k = tall / top, slim = order.slim ?? 1, part = (g, m, cut) => ({ P: Float32Array.from(A(g, 'position'), (x, i) => x * k * (i % 3 === 1 ? 1 : slim)), N: A(g, 'normal'), C: A(g, 'color'), U: A(g, 'uv'), I: g.index?.array ?? Uint32Array.from({ length: g.attributes.position.count }, (_, i) => i), tex: mapOf(m.map), rough: mapOf(m.roughnessMap), nrm: mapOf(m.normalMap), ao: mapOf(m.aoMap), cut })
  const wood = part(wg, tree.children[0].material, 0), leaf = part(lg, tree.children[1].material, 110)
  // branches: rows of rings; a ring's middle and half width
  const G = wg.lodGrids, R = wg.rigLinks, B = []; let start = 0
  for (let i = 0; i < (G?.length ?? 0); i += 3) {
    const rows = G[i], sides = G[i + 1], b = { id: i / 3, rows, sides, level: G[i + 2], start, parent: R[i], t: R[i + 1], first: R[i + 2], c: [], r: [], leaves: 0 }
    start += (rows + 1) * (sides + 1)
    for (let q = b.first; q <= rows; q++) { let c = [0, 0, 0]; const f = b.start + q * (sides + 1); for (let s = 0; s < sides; s++) c = add(c, at3(wood.P, f + s), 1 / sides); let r = 0; for (let s = 0; s < sides; s++) r += len(sub(at3(wood.P, f + s), c)) / sides; b.c.push(c); b.r.push(r) }
    b.len = 0; for (let q = 1; q < b.c.length; q++) b.len += len(sub(b.c[q], b.c[q - 1]))
    b.wide = b.r.reduce((x, y) => x + y, 0) / b.r.length; b.ok = b.level !== 4 && b.c.length > 1 && b.len > 1e-5; B.push(b)
  }
  const along = (b, t) => { const f = clamp(t) * (b.c.length - 1), i = Math.min(b.c.length - 2, Math.floor(f)); return { p: add(mul(b.c[i], 1 - f + i), b.c[i + 1], f - i), d: unit(sub(b.c[i + 1], b.c[i])) } }
  // a wood triangle belongs to the branch of its lowest vertex
  const nv = wood.P.length / 3, owner = new Int32Array(nv).fill(-1); for (const b of B) owner.fill(b.id, b.start, b.start + (b.rows + 1) * (b.sides + 1))
  const byBranch = B.map(() => []); for (let f = 0; f < wood.I.length; f += 3) { const o = owner[Math.min(wood.I[f], wood.I[f + 1], wood.I[f + 2])]; if (o >= 0) byBranch[o].push(f) }
  // leaves: pieces that hang together (a crossed or folded leaf is one)
  const n = leaf.P.length / 3, root = Int32Array.from({ length: n }, (_, i) => i), find = (i) => { while (root[i] !== i) i = root[i] = root[root[i]]; return i }
  for (let f = 0; f < leaf.I.length; f += 3) { root[find(leaf.I[f + 1])] = find(leaf.I[f]); root[find(leaf.I[f + 2])] = find(leaf.I[f]) }
  const seen = new Map(), L = []
  for (let f = 0; f < leaf.I.length; f += 3) {
    const [a, b, c] = [at3(leaf.P, leaf.I[f]), at3(leaf.P, leaf.I[f + 1]), at3(leaf.P, leaf.I[f + 2])], q = find(leaf.I[f]); let o = seen.get(q); if (!o) { seen.set(q, (o = { tri: [], area: 0, c: [0, 0, 0], branch: -1 })); L.push(o) }
    const s = len(cross(sub(b, a), sub(c, a))) / 2; o.tri.push(f); o.area += s; o.c = add(o.c, add(add(a, b), c), s / 3)
  }
  for (const l of L) l.c = mul(l.c, 1 / Math.max(l.area, 1e-12))
  // (the generator's list: branch and place along it, a leaf each; without it the nearest branch line)
  const link = lg.rigLinks, even = link && link.length / 2 === L.length, live = B.filter((b) => b.ok), axis = B[0]?.ok ? B[0] : null
  for (let i = 0; i < L.length; i++) {
    const l = L[i]; let b = even ? B[link[2 * i]] : null, t = even ? link[2 * i + 1] : 1
    if (!b?.ok) { let best = 1e9; b = null; if (live.length && L.length * live.length < 3e7) for (const x of live) for (let q = 0; q < x.c.length; q++) { const d = len(sub(x.c[q], l.c)); if (d < best) { best = d; b = x; t = q / (x.c.length - 1) } } }
    if (b) { const a = along(b, t); l.branch = b.id; b.leaves++; l.d = unit(add(a.d, unit(sub(l.c, a.p), a.d), 0.6)); l.foot = b.level > 1 ? b.c[0] : a.p }
    else { l.d = unit(add(unit([l.c[0], 0, l.c[2]], [0, 0, 0]), [0, 0.7, 0])); l.foot = l.c }
  }
  const mid = [0, 0, 0]; let all = 0, low = 1e9, wide = 0; for (const l of L) { all += l.area; low = Math.min(low, l.c[1]); for (let j = 0; j < 3; j++) mid[j] += l.c[j] * l.area }
  for (let j = 0; j < 3; j++) mid[j] /= Math.max(all, 1e-9)
  for (const l of L) wide = Math.max(wide, Math.hypot(l.c[0] - mid[0], l.c[2] - mid[2]))
  for (const p of [wood.P, leaf.P]) for (let i = 0; i < p.length; i += 3) tree.reach = Math.max(tree.reach ?? 0, Math.hypot(p[i], p[i + 2]))
  return { recipe, tall, wood, leaf, B, L, byBranch, mid, low, wide: Math.max(wide, 1e-3), reach: tree.reach, area: all, triangles: (wood.I.length + leaf.I.length) / 3, along, axis }
}

// ---- drawing without a graphics card: every sub-pixel exact. frame = { o, r, u, n (toward the eye), k: pixels a unit, x0, y1 }
const pools = new Map()
function raster(parts, F, W, H, buf = null) {
  const Z = buf?.Z ?? new Float32Array(W * H).fill(-1e9), D = buf?.D ?? new Float32Array(W * H * 8)   // colour 3 (linear), normal 3, light through, occlusion
  for (const g of parts) {
    // (a list: only its own corners are worked out, once each: a mark a corner)
    const nv = g.P.length / 3, use = g.list, pool = use ? (pools.get(g.P) ?? pools.set(g.P, { X: new Float32Array(nv), Y: new Float32Array(nv), Q: new Float32Array(nv), at: new Int32Array(nv), now: 0 }).get(g.P)) : { X: new Float32Array(nv), Y: new Float32Array(nv), Q: new Float32Array(nv) }, { X, Y, Q, at } = pool, now = ++pool.now, count = use ? use.length : g.I.length / 3, tone = g.tone ?? [1, 1, 1]
    const lay = (i) => { const x = g.P[3 * i] - F.o[0], y = g.P[3 * i + 1] - F.o[1], z = g.P[3 * i + 2] - F.o[2]; X[i] = (x * F.r[0] + y * F.r[1] + z * F.r[2] - F.x0) * F.k; Y[i] = (F.y1 - (x * F.u[0] + y * F.u[1] + z * F.u[2])) * F.k; Q[i] = x * F.n[0] + y * F.n[1] + z * F.n[2] }
    if (!use) for (let i = 0; i < nv; i++) lay(i)
    for (let q = 0; q < count; q++) {
      const f = use ? use[q] : 3 * q, a = g.I[f], b = g.I[f + 1], e = g.I[f + 2]; if (use) for (const i of [a, b, e]) if (at[i] !== now) { at[i] = now; lay(i) }
      const x0 = X[a], y0 = Y[a], x1 = X[b], y1 = Y[b], x2 = X[e], y2 = Y[e], d = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0)
      if (Math.abs(d) < 1e-9) continue
      const yb = Math.min(H - 1, Math.floor(Math.max(y0, y1, y2) - 0.5)), xa = Math.max(0, Math.ceil(Math.min(x0, x1, x2) - 0.5)), xb = Math.min(W - 1, Math.floor(Math.max(x0, x1, x2) - 0.5)), ya = Math.max(0, Math.ceil(Math.min(y0, y1, y2) - 0.5))
      if (yb < ya || xb < xa) continue
      const front = d < 0; let tx = g.tex   // (seen from the front its corners run the other way round, since a picture's rows run down)
      if (g.mips) { const ua = Math.abs((g.U[2 * b] - g.U[2 * a]) * (g.U[2 * e + 1] - g.U[2 * a + 1]) - (g.U[2 * e] - g.U[2 * a]) * (g.U[2 * b + 1] - g.U[2 * a + 1])) * tx.w * tx.h; tx = g.mips[Math.round(clamp(0.5 * Math.log2(Math.max(ua / Math.abs(d), 1e-9) * F.s * F.s), 0, g.mips.length - 1))] }
      const { w: tw, h: th, data, nrm } = tx
      for (let y = ya; y <= yb; y++) for (let x = xa; x <= xb; x++) {
        const qx = x + 0.5 - x0, qy = y + 0.5 - y0, w1 = (qx * (y2 - y0) - (x2 - x0) * qy) / d, w2 = ((x1 - x0) * qy - qx * (y1 - y0)) / d, w0 = 1 - w1 - w2
        if (w0 < 0 || w1 < 0 || w2 < 0) continue
        const z = w0 * Q[a] + w1 * Q[b] + w2 * Q[e], o = y * W + x; if (z <= Z[o]) continue
        let u = w0 * g.U[2 * a] + w1 * g.U[2 * b] + w2 * g.U[2 * e], v = w0 * g.U[2 * a + 1] + w1 * g.U[2 * b + 1] + w2 * g.U[2 * e + 1]
        const t = 4 * (Math.min(th - 1, Math.floor((v - Math.floor(v)) * th)) * tw + Math.min(tw - 1, Math.floor((u - Math.floor(u)) * tw)))
        if (g.cut && data[t + 3] <= g.cut) continue
        Z[o] = z; const p = 8 * o; let nx = 0, ny = 0, nz = 0
        const m = (M, j) => w0 * M[3 * a + j] + w1 * M[3 * b + j] + w2 * M[3 * e + j]
        nx = m(g.N, 0); ny = m(g.N, 1); nz = m(g.N, 2)
        if (nrm) { const s = nrm[2 * t / 4] / 127.5 - 1, h = nrm[2 * t / 4 + 1] / 127.5 - 1, c = Math.sqrt(Math.max(0, 1 - s * s - h * h)); const vx = nx, vy = ny, vz = nz; nx = vx * c + m(g.T, 0) * s + m(g.B, 0) * h; ny = vy * c + m(g.T, 1) * s + m(g.B, 1) * h; nz = vz * c + m(g.T, 2) * s + m(g.B, 2) * h }
        if (g.cut && (g.ours ? !front : nx * F.n[0] + ny * F.n[1] + nz * F.n[2] < 0)) { nx = -nx; ny = -ny; nz = -nz }
        const l = 1 / Math.max(1e-6, Math.hypot(nx, ny, nz))
        for (let j = 0; j < 3; j++) D[p + j] = lin[data[t + j]] * (g.C ? m(g.C, j) : 1) * tone[j]
        D[p + 3] = nx * l; D[p + 4] = ny * l; D[p + 5] = nz * l; D[p + 6] = g.cut ? 1 : 0; D[p + 7] = 1
      }
    }
  }
  return { Z, D, W, H }
}

// ---- leaves into `count` groups: always the group cut in two whose leaves lie farthest apart (places, and half as much the twigs' feet, so that a twig stays whole)
function split(T, count) {
  const L = T.L, K = 0.5, F = L.map((l) => [...l.c, ...mul(l.foot, K)])
  const make = (ids) => { const m = new Float64Array(6); let a = 0; for (const i of ids) { a += L[i].area; for (let j = 0; j < 6; j++) m[j] += F[i][j] * L[i].area } for (let j = 0; j < 6; j++) m[j] /= a; let e = 0; for (const i of ids) for (let j = 0; j < 6; j++) e += (F[i][j] - m[j]) ** 2 * L[i].area; return { ids, m, e, a } }
  const cut = (g) => {
    let far = g.ids[0], d = -1; const D = (i, m) => { let s = 0; for (let j = 0; j < 6; j++) s += (F[i][j] - m[j]) ** 2; return s }
    for (const i of g.ids) { const x = D(i, g.m); if (x > d) { d = x; far = i } } let p = F[far]; d = -1; let q = p; for (const i of g.ids) { const x = D(i, p); if (x > d) { d = x; q = F[i] } }
    let A, B; for (let k = 0; k < 5; k++) { A = []; B = []; for (const i of g.ids) (D(i, p) <= D(i, q) ? A : B).push(i); if (!A.length || !B.length) return null; A = make(A); B = make(B); p = A.m; q = B.m }
    return [A, B]
  }
  let S = [make(L.map((_, i) => i))]
  while (S.length < Math.min(count, L.length)) { let b = -1, e = -1; for (let i = 0; i < S.length; i++) if (S[i].ids.length > 1 && !S[i].whole && S[i].e > e) { e = S[i].e; b = i } if (b < 0) break; const two = cut(S[b]); if (two) S.splice(b, 1, ...two); else S[b].whole = true }
  return S.map((g) => ({ ids: g.ids, area: g.a }))
}
// a group's own frame: up = the way its twigs grow, right = where it is widest across that, normal = where it is thinnest, turned to the outside of the crown
const outward = (T, p) => { const h = Math.max(T.tall - T.low, 1e-3); return unit([(p[0] - T.mid[0]) / T.wide, (p[1] - (T.low + 0.3 * h)) / h * 1.3, (p[2] - T.mid[2]) / T.wide]) }
function frame(T, g, rnd, turned = null) {
  let u = [0, 0, 0], c = [0, 0, 0]; for (const i of g.ids) { u = add(u, T.L[i].d, T.L[i].area); c = add(c, T.L[i].c, T.L[i].area / g.area) } u = unit(u)
  let r = unit(cross(u, Math.abs(u[1]) > 0.9 ? [1, 0, 0] : [0, 1, 0])), n = cross(r, u); let a = 0, b = 0, d = 0
  for (const i of g.ids) { const v = sub(T.L[i].c, c), x = dot(v, r), z = dot(v, n), w = T.L[i].area; a += x * x * w; b += x * z * w; d += z * z * w }
  // (the thinnest side, but rather one that looks to the sky: the game is seen from above, and a card seen along its edge is a smear)
  let turn = 0, low = 1e9; if (turned !== null) turn = turned; else for (let i = 0; i < 24; i++) { const w = (Math.PI * i) / 24, C = Math.cos(w), S = Math.sin(w), m = add(mul(n, C), r, -S), v = (a * S * S - 2 * b * S * C + d * C * C) / Math.max(a + d, 1e-12) - (order.sky ?? 0.45) * Math.abs(m[1]) + 0.25 * rnd(); if (v < low) { low = v; turn = w } }
  let n2 = add(mul(n, Math.cos(turn)), r, -Math.sin(turn)); if (n2[1] < -0.25 || (n2[1] < 0.25 && dot(n2, outward(T, c)) < 0)) n2 = mul(n2, -1); r = cross(u, n2)
  let x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9
  // (without its strays: the leaves of the outermost 4 % of its leaf area, if they stand off by more than a fifth of it)
  const far = g.ids.map((i) => [Math.hypot(dot(sub(T.L[i].c, c), r), dot(sub(T.L[i].c, c), u)), i]).sort((p, q) => p[0] - q[0]); let sum = 0, edge = far.at(-1)[0]; for (const [e, i] of far) { sum += T.L[i].area; if (sum > 0.96 * g.area) { if (edge > 1.2 * e) edge = 1.2 * e; break } }
  g.show = far.filter(([e]) => e <= edge).map(([, i]) => i)
  for (const i of g.show) for (const f of T.L[i].tri) for (let q = 0; q < 3; q++) { const v = sub(at3(T.leaf.P, T.leaf.I[f + q]), c), x = dot(v, r), y = dot(v, u); x0 = Math.min(x0, x); x1 = Math.max(x1, x); y0 = Math.min(y0, y); y1 = Math.max(y1, y) }
  return Object.assign(g, { turn, c, r, u, n: n2, x0, x1, y0, y1, w: x1 - x0, h: y1 - y0 })
}
const GRID = 24
function mask(T, g) {   // what the group covers in its own box, GRID x GRID, 4 x 4 looks a cell
  const S = GRID * 4, list = []; for (const i of g.show) list.push(...T.L[i].tri); const kx = S / g.w, m = new Float32Array(GRID * GRID)
  const F = { o: g.c, r: mul(g.r, 1), u: mul(g.u, g.w / g.h), n: g.n, k: kx, x0: g.x0, y1: (g.y1 * g.w) / g.h, s: 1 }, { Z } = raster([{ ...T.leaf, list }], F, S, S)
  for (let y = 0; y < S; y++) for (let x = 0; x < S; x++) if (Z[y * S + x] > -1e8) m[(y >> 2) * GRID + (x >> 2)] += 1 / 16
  g.mask = m; g.fill = m.reduce((a, b) => a + b, 0) / m.length; return g
}
function unlike(a, b) {   // how little two groups' pictures are like each other, as they are and mirrored; [difference, mirrored]
  let s = 0, t = 0; for (let y = 0; y < GRID; y++) for (let x = 0; x < GRID; x++) { const o = y * GRID; s += Math.abs(a.mask[o + x] - b.mask[o + x]); t += Math.abs(a.mask[o + x] - b.mask[o + GRID - 1 - x]) }
  const k = 0.9 * Math.abs(Math.log((a.w / a.h) / (b.w / b.h))) + 0.35 * Math.abs(Math.log((a.w * a.h) / (b.w * b.h))) ; return t < s ? [t / GRID / GRID + k, true] : [s / GRID / GRID + k, false]
}
function choose(groups, count) {   // the `count` groups that stand best for all the others (each by its leaf area)
  const pool = groups.length > 160 ? groups.filter((_, i) => i % Math.ceil(groups.length / 160) === 0) : groups, D = pool.map((a) => pool.map((b) => unlike(a, b)[0])), best = new Float64Array(pool.length).fill(1e3), out = []
  while (out.length < Math.min(count, pool.length)) { let b = -1, e = 1e18; for (let j = 0; j < pool.length; j++) { let s = 0; for (let i = 0; i < pool.length; i++) s += Math.min(best[i], D[i][j]) * pool[i].area; if (s < e) { e = s; b = j } } out.push(pool[b]); for (let i = 0; i < pool.length; i++) best[i] = Math.min(best[i], D[i][b]) }
  return out
}

// ---- the atlas. Rows from the top: bark (its length along the picture, once round the trunk across it), twigs, boughs, whole trees
const S = order.size ?? 2048, A = { rgb: new Float32Array(S * S * 3), a: new Float32Array(S * S), n: new Float32Array(S * S * 2).fill(0.5), rough: new Float32Array(S * S).fill(0.85), ao: new Float32Array(S * S).fill(1), thru: new Float32Array(S * S), S }
const GAP = Math.round(S / 256)
// the colour a part shall show (linear): the order's; without one the generator's own, less strong and darker, since the game's sun is brighter than the light those were made for. (With tone / barkTone the generator's own is kept, times that)
const colours = {}
function wanted(part, own, keep, dim, most) {
  let c = null; if (order[part]) c = order[part].map((x) => lin[x]); else if (!order[part === 'bark' ? 'barkTone' : 'tone']) { const l = 0.2126 * own[0] + 0.7152 * own[1] + 0.0722 * own[2]; c = own.map((x) => mix(l, x, keep) * Math.min(dim, most / Math.max(l, 1e-6))) }
  if (c && !order[part] && part === 'leaf') c[2] = Math.min(c[2], 0.26 * Math.max(c[0], c[1]))   // (the sky gives leaves their blue)
  const bytes = (v) => v.map((x) => Math.round(255 * srgb(x))); colours[part] = bytes(c ?? own); say(part, 'the generator\'s', bytes(own).join(' '), 'here', colours[part].join(' ')); return c
}
function bark(T, h, all) {
  const { tex, rough, nrm, ao } = T.wood; let c = [0, 0, 0], n = 0; for (let i = 0; i < T.wood.C.length; i += 3) { c = add(c, at3(T.wood.C, i / 3)); n++ } c = mul(c, 1 / n)
  { const m = [0, 0, 0]; for (let i = 0; i < tex.w * tex.h; i++) for (let j = 0; j < 3; j++) m[j] += lin[tex.data[4 * i + j]] / tex.w / tex.h; const own = m.map((x, j) => x * c[j]), want = wanted('bark', own, 0.5, 0.65, 0.3); if (want) for (const Q of all) Q.wood.tone = Q.barkTone = want.map((x, j) => x / Math.max(own[j], 1e-6)) }
  const box = (M, x, y, j, kx, ky) => { let s = 0; const m = 4; for (let b = 0; b < m; b++) for (let a = 0; a < m; a++) s += M.data[4 * (Math.floor(((y + (b + 0.5) / m) * ky) % M.h) * M.w + Math.floor(((x + (a + 0.5) / m) * kx) % M.w)) + j]; return s / m / m / 255 }
  const rep = Math.round(S / h)
  for (let y = 0; y < h; y++) for (let x = 0; x < S; x++) {
    // across the strip = round the trunk (the generator's u), along it = up the trunk (its v)
    const o = y * S + x, U = y, V = x, ku = tex.w / h, kv = (tex.h * rep) / S, get = (M, j) => box(M, U, V, j, ku * (M.w / tex.w), kv * (M.h / tex.h))
    for (let j = 0; j < 3; j++) A.rgb[3 * o + j] = lin[Math.round(255 * get(tex, j))] * c[j] * T.barkTone[j]
    A.a[o] = 1; A.rough[o] = rough ? get(rough, 1) : 0.9; A.ao[o] = ao ? get(ao, 0) : 1
    if (nrm) { A.n[2 * o] = get(nrm, 1); A.n[2 * o + 1] = get(nrm, 0) }   // along x: the generator's v, along y: its u
  }
  return { v0: (GAP / 2) / S, v1: (h - GAP / 2) / S, rep }
}
const tubeWood = (T, thin) => T.B.filter((b) => b.ok && b.wide >= thin)
function woodOf(T, g, thin) {   // the thin branches whose leaves are mostly this group's: they come into its picture
  const c = new Map(); for (const i of g.ids) if (T.L[i].branch >= 0) c.set(T.L[i].branch, (c.get(T.L[i].branch) ?? 0) + 1)
  const out = []; for (const [b, n] of c) if (n * 2 >= T.B[b].leaves && T.B[b].wide < thin) out.push(...T.byBranch[b]); return out
}
function picture(parts, g, X, Y, w, h, tone, ss = 2, want = null) {   // draws what lies in g's box into the atlas at X, Y (w x h with the gap round it); answers with its place in the atlas
  const iw = w - 2 * GAP, ih = h - 2 * GAP, k = Math.min(iw / g.w, ih / g.h), pw = Math.max(4, Math.round(g.w * k)), ph = Math.max(4, Math.round(g.h * k)), W = pw * ss, H = ph * ss
  const kx = W / g.w, F = { o: g.c, r: g.r, u: mul(g.u, (H / g.h) / kx), n: g.n, k: kx, x0: g.x0, y1: (g.y1 * (H / g.h)) / kx, s: 1 }, { Z, D } = raster(parts, F, W, H)
  // how deep a place lies under the leaves in front of it: a blurred front, for a little shade between the leaves
  const front = new Float32Array(pw * ph).fill(-1e9); for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) { const o = Math.floor(y / ss) * pw + Math.floor(x / ss); front[o] = Math.max(front[o], Z[y * W + x]) }
  const near = (x, y) => { let m = -1e9; const R = Math.max(2, Math.round(Math.min(pw, ph) / 40)); for (let b = -R; b <= R; b += R) for (let a = -R; a <= R; a += R) { const q = clamp(y + b, 0, ph - 1) * pw + clamp(x + a, 0, pw - 1); m = Math.max(m, front[q]) } return m }
  const deep = Math.max(g.w, g.h) * 0.16
  for (let y = 0; y < ph; y++) for (let x = 0; x < pw; x++) {
    let n = 0, c = [0, 0, 0], N = [0, 0, 0], t = 0, z = 0; for (let b = 0; b < ss; b++) for (let a = 0; a < ss; a++) { const q = (y * ss + b) * W + x * ss + a; if (Z[q] < -1e8) continue; n++; z += Z[q]; for (let j = 0; j < 3; j++) { c[j] += D[8 * q + j]; N[j] += D[8 * q + 3 + j] } t += D[8 * q + 6] }
    const o = (Y + GAP + y) * S + X + GAP + x; if (!n) continue
    A.a[o] = n / ss / ss; for (let j = 0; j < 3; j++) A.rgb[3 * o + j] = (c[j] / n) * mix(1, tone[j], t / n)
    let v = unit(N); v = [dot(v, g.r), -dot(v, g.u), dot(v, g.n)]; const flat = order.relief ?? 0.9; A.n[2 * o] = 0.5 + 0.5 * v[0] * flat; A.n[2 * o + 1] = 0.5 + 0.5 * v[1] * flat   // along x, along y (down the picture)
    A.rough[o] = mix(0.9, order.rough ?? 0.62, t / n); A.thru[o] = t / n; A.ao[o] = mix(1, 0.4, clamp((near(x, y) - z / n) / deep)); { const c = mix(1, 0.45, (order.depth ?? 1) * (t / n) * clamp((near(x, y) - z / n) / deep)); for (let j = 0; j < 3; j++) A.rgb[3 * o + j] *= c }
  }
  if (want) {   // the leaves as light as those one sees on the full tree (the ones on its outside), in every picture alike
    const m = [0, 0, 0]; let s = 0; for (let y = 0; y < ph; y++) for (let x = 0; x < pw; x++) { const o = (Y + GAP + y) * S + X + GAP + x, k = A.a[o] * A.thru[o]; s += k; for (let j = 0; j < 3; j++) m[j] += A.rgb[3 * o + j] * k }
    for (let y = 0; y < ph; y++) for (let x = 0; x < pw; x++) { const o = (Y + GAP + y) * S + X + GAP + x; for (let j = 0; j < 3; j++) A.rgb[3 * o + j] *= mix(1, clamp((want[j] * tone[j] * s) / Math.max(m[j], 1e-9), 0.5, 2.5), A.thru[o]) }
  }
  return { u0: (X + GAP) / S, v0: (Y + GAP) / S, u1: (X + GAP + pw) / S, v1: (Y + GAP + ph) / S }
}
function spread() {   // the colour under the holes: the leaves' own, carried outward, so that small pictures pull no black in
  const Ms = [[A.rgb, 3], [A.n, 2], [A.rough, 1], [A.ao, 1], [A.thru, 1]], K = 8, s1 = S >> 1; let cur = { s: s1, v: new Float32Array(s1 * s1 * K), w: new Float32Array(s1 * s1) }; const chain = [null, cur]
  for (let y = 0; y < S; y++) for (let x = 0; x < S; x++) { const i = y * S + x, w = A.a[i]; if (w <= 0.3) continue; const o = (y >> 1) * s1 + (x >> 1); cur.w[o] += w / 4; let q = K * o; for (const [M, k] of Ms) for (let j = 0; j < k; j++) cur.v[q++] += (M[k * i + j] * w) / 4 }
  while (cur.s > 1) { const s = cur.s >> 1, nx = { s, v: new Float32Array(s * s * K), w: new Float32Array(s * s) }; for (let y = 0; y < cur.s; y++) for (let x = 0; x < cur.s; x++) { const i = y * cur.s + x, o = (y >> 1) * s + (x >> 1); if (!cur.w[i]) continue; nx.w[o] += cur.w[i] / 4; for (let j = 0; j < K; j++) nx.v[K * o + j] += cur.v[K * i + j] / 4 } chain.push(nx); cur = nx }
  for (let y = 0; y < S; y++) for (let x = 0; x < S; x++) { const o = y * S + x; if (A.a[o] > 0.3) continue; for (let l = 1; l < chain.length; l++) { const c = chain[l], i = (y >> l) * c.s + (x >> l), w = c.w[i]; if (w > 0.02) { let q = K * i; for (const [M, k] of Ms) for (let j = 0; j < k; j++) M[k * o + j] = c.v[q++] / w; break } } }
}
// smaller pictures of the atlas; a leaf's edge (cut at one half) keeps as much of each part of the picture as the full one has
let regions = []
function chain() {
  const lv = [{ w: S, h: S, rgb: A.rgb, a: A.a, n: A.n, rough: A.rough, ao: A.ao, thru: A.thru }]
  // (grain: a smaller picture keeps part of one of its four points besides their mean, or many small leaves melt into a few large ones)
  const grain = order.grain ?? 0.5, dice = chance(3), BARK = 1 / 8
  while (lv.at(-1).w > 1) { const p = lv.at(-1), w = p.w >> 1, q = { w, h: w }, one = Uint8Array.from({ length: w * w }, () => dice() * 4); for (const [k, c] of [['rgb', 3], ['a', 1], ['n', 2], ['rough', 1], ['ao', 1], ['thru', 1]]) { const M = p[k], O = (q[k] = new Float32Array(w * w * c)); for (let y = 0; y < w; y++) for (let x = 0; x < w; x++) for (let j = 0; j < c; j++) { const i = (2 * y * p.w + 2 * x) * c + j, d = p.w * c; const m = (M[i] + M[i + c] + M[i + d] + M[i + d + c]) / 4; O[(y * w + x) * c + j] = grain && (k === 'a' || k === 'rgb') && y >= BARK * w ? mix(m, M[i + (one[y * w + x] & 1) * c + (one[y * w + x] >> 1) * d], k === 'a' ? grain : grain * 0.6) : m } } lv.push(q) }
  for (const R of regions) { const want = share(lv[0], R, 1); for (let l = 1; l < lv.length; l++) { const q = lv[l], x0 = Math.floor(R.u0 * q.w), x1 = Math.ceil(R.u1 * q.w); if (x1 - x0 < 4) break; let a = 0.4, b = 6; for (let i = 0; i < 12; i++) { const k = Math.sqrt(a * b); if (share(q, R, k) < want) a = k; else b = k } const k = Math.sqrt(a * b); each(q, R, (o) => { q.a[o] = clamp(q.a[o] * k) }) } }
  function each(q, R, f) { for (let y = Math.floor(R.v0 * q.h); y < Math.ceil(R.v1 * q.h); y++) for (let x = Math.floor(R.u0 * q.w); x < Math.ceil(R.u1 * q.w); x++) f(y * q.w + x) }
  function share(q, R, k) { let n = 0, s = 0; each(q, R, (o) => { n++; s += clamp((q.a[o] * k - 0.5) * 3 + 0.5) }); return s / n }   // (soft: a leaf's edge is a pixel wide in the game)
  return lv.map((q) => { const N = q.w * q.h, data = new Uint8Array(N * 4), nrm = new Uint8Array(N * 2); for (let i = 0; i < N; i++) { for (let j = 0; j < 3; j++) data[4 * i + j] = Math.round(255 * srgb(q.rgb[3 * i + j])); data[4 * i + 3] = Math.round(255 * clamp(q.a[i])); nrm[2 * i] = Math.round(255 * q.n[2 * i]); nrm[2 * i + 1] = Math.round(255 * q.n[2 * i + 1]) } return { w: q.w, h: q.h, data, nrm, q } })
}

// ---- a level's mesh
const mesh = () => ({ P: [], N: [], T: [], B: [], U: [], I: [] })
function put(m, p, n, t, b, uv) { m.P.push(...p); m.N.push(...n); t = unit(sub(t, mul(n, dot(t, n))), [1, 0, 0]); b = unit(sub(sub(b, mul(n, dot(b, n))), mul(t, dot(b, t))), cross(n, t)); m.T.push(...t); m.B.push(...b); m.U.push(...uv); return m.P.length / 3 - 1 }
function tubes(T, budget, m, strip) {   // the branches that show most for their triangles
  const sidesOf = (b) => (b.id === 0 ? (budget >= 200 ? 8 : budget >= 70 ? 6 : budget >= 24 ? 4 : 3) : b.wide > 0.35 * T.B[0].wide && budget >= 150 ? 5 : 3), rowsOf = (b) => (b.id === 0 ? (budget >= 200 ? 7 : budget >= 70 ? 4 : budget >= 24 ? 3 : 1) : clamp(Math.round((b.len / T.tall) * (budget >= 150 ? 7 : 3)), 1, budget >= 150 ? 4 : 2))
  const costOf = (b) => (2 * rowsOf(b) - 1) * sidesOf(b), done = new Set(); let left = budget, used = 0
  const list = T.B.filter((b) => b.ok).map((b) => ({ b, v: b.id === 0 ? 1e9 : (b.wide * b.len) / costOf(b) })).sort((x, y) => y.v - x.v)
  for (const { b } of list) { const c = costOf(b); if (c > left || (b.id && !done.has(b.parent) && T.B[b.parent]?.ok)) continue; done.add(b.id); left -= c; used += c; tube(T, b, rowsOf(b), sidesOf(b), m, strip) }
  return used
}
function tube(T, b, rows, sides, m, strip) {
  // rows where the line bends or narrows most: the first and last, then always the row farthest off
  const n = b.c.length, pick = [0, n - 1], off = (i) => { let k = pick.findIndex((x) => x > i); const a = pick[k - 1], e = pick[k], t = (i - a) / (e - a); return len(sub(b.c[i], add(mul(b.c[a], 1 - t), b.c[e], t))) + 1.5 * Math.abs(b.r[i] - mix(b.r[a], b.r[e], t)) }
  while (pick.length < rows + 1 && pick.length < n) { let w = -1, e = -1; for (let i = 0; i < n; i++) if (!pick.includes(i)) { const d = off(i); if (d > e) { e = d; w = i } } pick.push(w); pick.sort((x, y) => x - y) }
  let run = 0, last = null, side = Math.abs(unit(sub(b.c[n - 1], b.c[0]))[1]) > 0.9 ? [1, 0, 0] : [0, 1, 0]; const round = 2 * Math.PI * b.wide, rings = []
  for (let k = 0; k < pick.length; k++) {
    const i = pick[k], c = b.c[i], d = unit(sub(b.c[Math.min(n - 1, i + 1)], b.c[Math.max(0, i - 1)])), x = unit(sub(side, mul(d, dot(side, d))), [1, 0, 0]), y = cross(d, x); if (last) run += len(sub(c, last)); last = c
    const tip = k === pick.length - 1 && b.id !== 0 || (k === pick.length - 1 && b.r[i] < 0.3 * b.r[0]), v = run / Math.max(round, 1e-6) / strip.rep, r = b.r[i] / Math.cos(Math.PI / sides) ** 0.5
    if (tip) { rings.push([put(m, c, unit(add(d, x, 0.2)), d, y, [v, (strip.v0 + strip.v1) / 2])]); continue }
    const wide = b.id === 0 && k === 0 && rows < 6 ? r * clamp((1.12 * b.r[Math.min(n - 1, Math.ceil(n * 0.1))]) / b.r[0]) : r, ring = []; for (let s = 0; s <= sides; s++) { const a = (2 * Math.PI * s) / sides, o = add(mul(x, Math.cos(a)), y, Math.sin(a)), g = add(mul(x, -Math.sin(a)), y, Math.cos(a)); ring.push(put(m, add(c, o, wide), o, d, g, [v, mix(strip.v0, strip.v1, s / sides)])) } rings.push(ring)
  }
  for (let k = 1; k < rings.length; k++) { const a = rings[k - 1], b2 = rings[k]; for (let s = 0; s < sides; s++) if (b2.length === 1) m.I.push(a[s], a[s + 1], b2[0]); else m.I.push(a[s], a[s + 1], b2[s], a[s + 1], b2[s + 1], b2[s]) }
}
function cards(T, groups, protos, m, grow) {
  const soft = order.soft ?? 0.9   // (an upright card keeps its own normal: seen from behind the renderer turns it round, and light from the sky would come from below)
  for (const g of groups) {
    const p = g.proto, k = grow * clamp(Math.sqrt(g.fill / Math.max(p.fill, 0.05)), 0.8, 1.3), cx = (g.x0 + g.x1) / 2, cy = (g.y0 + g.y1) / 2, hw = (g.w / 2) * k, hh = (g.h / 2) * k, q = []
    for (const [sx, sy] of [[-1, 1], [1, 1], [-1, -1], [1, -1]]) {
      const at = add(add(g.c, g.r, cx + sx * hw), g.u, cy + sy * hh), even = soft * clamp(g.n[1] * 1.5), n = unit(add(mul(g.n, 1 - even), add(mul(outward(T, at), 1 - (order.up ?? 0.7)), [0, order.up ?? 0.7, 0]), even)), s = g.mirror ? -sx : sx, t = mul(g.r, g.mirror ? -1 : 1)
      q.push(put(m, at, n, t, mul(g.u, -1), [s < 0 ? p.uv.u0 : p.uv.u1, sy > 0 ? p.uv.v0 : p.uv.v1]))
    }
    m.I.push(q[0], q[2], q[1], q[1], q[2], q[3])
  }
}
function whole(T, far, m) {   // the far level: the whole tree from two sides, crossed, and once from above through the crown
  for (const p of far) for (let k = 0; k < (p.above ? 1 : 1); k++) {
    const g = p.g, q = []; for (const [sx, sy] of [[-1, 1], [1, 1], [-1, -1], [1, -1]]) { const at = add(add(g.c, g.r, sx < 0 ? g.x0 : g.x1), g.u, sy > 0 ? g.y1 : g.y0), n = p.above ? [0, 1, 0] : unit(add([0, 0.9, 0], g.n, 0.35)); q.push(put(m, at, n, g.r, mul(g.u, -1), [sx < 0 ? p.uv.u0 : p.uv.u1, sy > 0 ? p.uv.v0 : p.uv.v1])) }
    m.I.push(q[0], q[2], q[1], q[1], q[2], q[3])
  }
}
const typed = (m) => ({ P: Float32Array.from(m.P), N: Float32Array.from(m.N), T: Float32Array.from(m.T), B: Float32Array.from(m.B), U: Float32Array.from(m.U), I: Uint32Array.from(m.I) })

// ---- the meter
const look1 = (T, parts, yaw, pitch, px) => { const c = Math.cos(yaw), s = Math.sin(yaw), cp = Math.cos(pitch), sp = Math.sin(pitch), r = [c, 0, -s], n = [s * cp, sp, c * cp], u = cross(n, r), R = T.reach * 1.08; return raster(parts, { o: [0, 0, 0], r, u, n, k: px / T.tall, x0: -R, y1: T.tall * cp * 1.02 + R * sp, s: 1 }, Math.ceil((2 * R * px) / T.tall), Math.ceil(((T.tall * cp + 2 * R * sp) * 1.04 * px) / T.tall)) }
const sun = unit([0.45, 0.75, 0.48]), ground = [0.071, 0.087, 0.036]
function see(T, parts, px, yaw, pitch, ss) {   // the tree px pixels high, lit; coverage and colour a pixel
  const c = Math.cos(yaw), s = Math.sin(yaw), cp = Math.cos(pitch), sp = Math.sin(pitch), r = [c, 0, -s], n = [s * cp, sp, c * cp], u = cross(n, r), k = (px * ss) / T.tall, R = Math.max(T.reach, 0.2 * T.tall) * 1.08, w = Math.ceil(2 * R * k / ss) + 2, h = Math.ceil((T.tall * cp + 2 * R * sp) * 1.04 * k / ss) + 2, W = w * ss, H = h * ss
  const F = { o: [0, 0, 0], r, u, n, k, x0: -W / 2 / k, y1: T.tall * cp * 1.02 + R * sp, s: ss }, { Z, D } = raster(parts, F, W, H), A2 = new Float32Array(w * h), C = new Float32Array(w * h * 3), q = 1 / ss / ss
  for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) { const o = y * W + x; if (Z[o] < -1e8) continue; const j = Math.floor(y / ss) * w + Math.floor(x / ss), p = 8 * o, l = D[p + 3] * sun[0] + D[p + 4] * sun[1] + D[p + 5] * sun[2], sky = 0.5 + 0.5 * D[p + 4], light = 0.95 * Math.max(0, l) + 0.32 * sky + 0.1 + (D[p + 6] ? 0.35 * Math.max(0, -l) : 0); A2[j] += q; for (let i = 0; i < 3; i++) C[3 * j + i] += D[p + i] * light * q }
  return { A: A2, C, w, h }
}
const views = [[0.35, 0.7], [2.45, 0.7], [4.55, 0.95], [1.4, 0.2]], mean = (a) => a.reduce((x, y) => x + y, 0) / a.length
const show = (d, i) => [0, 1, 2].map((j) => clamp(d.C[3 * i + j] + (1 - d.A[i]) * ground[j]) ** 0.4545)
// [loss, coverage against the full tree's, light against the full tree's]. Loss: patches of a twentieth of the tree's height, their mean colour (shape, light) and how much it
// varies inside them (grain), as shown on grass, 0..1. Leaf for leaf, point by point, would only say that no leaf lies where it lay, which nobody sees
function patches(d, b) {
  const w = Math.ceil(d.w / b), h = Math.ceil(d.h / b), m = new Float32Array(w * h * 6), n = new Float32Array(w * h), a = new Float32Array(w * h)
  for (let y = 0; y < d.h; y++) for (let x = 0; x < d.w; x++) { const o = Math.floor(y / b) * w + Math.floor(x / b), c = show(d, y * d.w + x); n[o]++; a[o] += d.A[y * d.w + x]; for (let j = 0; j < 3; j++) { m[6 * o + j] += c[j]; m[6 * o + 3 + j] += c[j] * c[j] } }
  for (let o = 0; o < w * h; o++) { a[o] /= n[o]; for (let j = 0; j < 3; j++) { m[6 * o + j] /= n[o]; m[6 * o + 3 + j] = Math.sqrt(Math.max(0, m[6 * o + 3 + j] / n[o] - m[6 * o + j] ** 2)) } } return { m, a, w, h }
}
function compare(T, parts, px, ss, from = views) {
  T.kept ??= new Map(); let e = 0, m = 0, ca = 0, cb = 0, la = 0, lb = 0; const b = Math.max(2, Math.round(px / 20))
  for (const [yaw, pitch] of from) {
    const key = [px, ss, yaw].join(); if (!T.kept.has(key)) { const d = see(T, [T.wood, T.leaf], px, yaw, pitch, Math.max(ss, 3)); T.kept.set(key, { d, p: patches(d, b) }) }
    const { d: f, p } = T.kept.get(key), d = see(T, parts, px, yaw, pitch, ss), q = patches(d, b)
    for (let i = 0; i < f.A.length; i++) { ca += f.A[i]; cb += d.A[i]; for (let j = 0; j < 3; j++) { la += f.C[3 * i + j]; lb += d.C[3 * i + j] } }
    for (let o = 0; o < p.a.length; o++) { if (!p.a[o] && !q.a[o]) continue; m += p.a[o]; for (let j = 0; j < 3; j++) e += (Math.abs(p.m[6 * o + j] - q.m[6 * o + j]) + 0.5 * Math.abs(p.m[6 * o + 3 + j] - q.m[6 * o + 3 + j])) / 3 }
  }
  return [e / m, cb / ca, lb / cb / (la / ca)]
}

// ---- files
function scm(path, m, bones) {   // version 5; bones: [{ name, at }]
  if (bones.length > 256) throw new Error(`${path}: ${bones.length} plants, a model holds 256 bones`)
  const nv = m.P.length / 3, names = bones.map((b) => Buffer.from(b.name + '\0', 'latin1')); if (nv > 65535) throw new Error(`${path}: ${nv} corners, a file holds 65,535`)
  const pad = (o, tag) => { const n = 32 - ((o + 4) % 32 || 32); return Buffer.concat([Buffer.alloc(n, 0xc5), Buffer.from(tag)]) }, out = []; let o = 48; const push = (b) => { out.push(b); o += b.length }
  push(pad(o, 'NAME')); const nameAt = names.map((b) => { const x = o; push(b); return x }); push(pad(o, 'SKEL')); const boneAt = o
  bones.forEach((b, i) => { const q = Buffer.alloc(108), f = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -b.at[0], -b.at[1], -b.at[2], 1, ...b.at, 1, 0, 0, 0]; f.forEach((x, j) => q.writeFloatLE(x, 4 * j)); q.writeInt32LE(nameAt[i], 92); q.writeInt32LE(-1, 96); push(q) })
  push(pad(o, 'VTXL')); const vertAt = o, V = Buffer.alloc(nv * 68)
  for (let i = 0; i < nv; i++) { let p = i * 68; for (const [M, c] of [[m.P, 3], [m.N, 3], [m.T, 3], [m.B, 3], [m.U, 2], [m.U, 2]]) for (let j = 0; j < c; j++, p += 4) V.writeFloatLE(M[c * i + j], p); V[p] = m.bone ? m.bone[i] : 0 }
  push(V); push(pad(o, 'TRIS')); const triAt = o, I = Buffer.alloc(m.I.length * 2); for (let i = 0; i < m.I.length; i++) I.writeUInt16LE(m.I[i], 2 * i); push(I)
  const H = Buffer.alloc(48); H.write('MODL'); [5, boneAt, bones.length, vertAt, 0, nv, triAt, m.I.length, 0, 0, bones.length].forEach((x, i) => H.writeUInt32LE(x, 4 + 4 * i)); writeFileSync(path, Buffer.concat([H, ...out]))
}
function dds(path, levels) {   // 32 bits a pixel with our own smaller pictures; plant_make.mjs lets texconv pack it
  const H = Buffer.alloc(148); H.write('DDS '); H.writeUInt32LE(124, 4); H.writeUInt32LE(0x2100f, 8); H.writeUInt32LE(levels[0].w, 12); H.writeUInt32LE(levels[0].w, 16); H.writeUInt32LE(levels[0].w * 4, 20); H.writeUInt32LE(levels.length, 28); H.writeUInt32LE(32, 76); H.writeUInt32LE(4, 80); H.write('DX10', 84); H.writeUInt32LE(0x401008, 108); H.writeUInt32LE(28, 128); H.writeUInt32LE(3, 132); H.writeUInt32LE(1, 140)
  writeFileSync(path, Buffer.concat([H, ...levels.map((l) => Buffer.from(l.data.buffer))]))
}
const crcT = Int32Array.from({ length: 256 }, (_, n) => { for (let k = 0; k < 8; k++) n = n & 1 ? 0xedb88320 ^ (n >>> 1) : n >>> 1; return n }), crc = (b) => { let c = -1; for (const x of b) c = crcT[(c ^ x) & 255] ^ (c >>> 8); return (c ^ -1) >>> 0 }
function png(path, w, h, rgb) { const raw = Buffer.alloc(h * (w * 3 + 1)); for (let y = 0; y < h; y++) Buffer.from(rgb.buffer, y * w * 3, w * 3).copy(raw, y * (w * 3 + 1) + 1); const ch = (t, d) => { const b = Buffer.concat([Buffer.from(t), d]), l = Buffer.alloc(4), c = Buffer.alloc(4); l.writeUInt32BE(d.length); c.writeUInt32BE(crc(b)); return Buffer.concat([l, b, c]) }, H = Buffer.alloc(13); H.writeUInt32BE(w, 0); H.writeUInt32BE(h, 4); H[8] = 8; H[9] = 2; writeFileSync(path, Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), ch('IHDR', H), ch('IDAT', deflateSync(raw, { level: 5 })), ch('IEND', Buffer.alloc(0))])) }
// (own: file names without a folder, since Takumi copies the set into the map that uses it. Written at the very end: a run that fails leaves no plant that lacks its pictures)
const VP = order.virtual, AT = order.own ? '' : VP + '/', prints = [], blueprint = (path, name, levels, about) => prints.push([path, `PropBlueprint {
    Categories = { },
    Defense = { Health = 50, MaxHealth = 50 },
    Display = {
        Mesh = {
            IconFadeInZoom = 4,
            LODs = {
${levels.map((_, i) => `                {
                    MeshName = '${AT}${about.folder}${name}_lod${i}.scm',
                    AlbedoName = '${AT}${order.name}_albedo.dds',
                    NormalsName = '${AT}${order.name}_normal.dds',
                    SpecularName = '${AT}${order.name}_spec.dds',
                    SecondaryName = '${AT}${order.name}_ao.dds',
                    LODCutoff = ${[45, 120, 320, 1100][Math.min(i, 3)]},
                    ShaderName = 'LabPBRAlpha',
                },`).join('\n')}
            },
        },
        UniformScale = 1,
    },
    Economy = { ReclaimEnergyMax = ${(2.85 * about.trees).toFixed(2)}, ReclaimMassMax = ${(0.27 * about.trees).toFixed(2)}, ReclaimTime = ${5 * about.trees} },
    Interface = { HelpText = '${about.help.replace(/'/g, '')}' },
    Physics = { BlockPath = false },
    ScriptClass = '${about.trees > 1 ? 'TreeGroup' : 'Tree'}',
    ScriptModule = '/lua/proptree.lua',
    CollisionOffsetX = 0, CollisionOffsetY = 0, CollisionOffsetZ = 0,
    SizeX = ${about.size[0].toFixed(2)}, SizeY = ${about.size[1].toFixed(2)}, SizeZ = ${about.size[2].toFixed(2)},
}
`])

// ---- the work
mkdirSync(OUT, { recursive: true }); const seeds = order.seeds ?? [1], tone = order.tone ?? [1, 1, 1], tall = order.height ?? 2.6, targets = order.levels ?? [850, 250, 64, 6]
const trees = seeds.map((seed, i) => { const T = full({ species: order.species, height: order.metres ?? 12, ...order.recipe, seed }, tall * (order.heights?.[i] ?? 1)); T.leaf.tone = tone; T.barkTone = order.barkTone ?? [1, 1, 1]; T.wood.tone = T.barkTone; say(order.species, 'seed', seed, T.triangles, 'triangles,', T.L.length, 'leaves,', T.B.length, 'branches'); return T })
for (const T of trees) { const C = T.leaf.C, m = [0, 0, 0]; for (let i = 0; i < C.length; i++) m[i % 3] += (3 * C[i]) / C.length; T.even = Float32Array.from(C, (x, i) => mix(m[i % 3], x, 0.6)) }   // (the generator paints the crown's shade into its leaves: a twig that is used anywhere may keep only a little of it)
const T0 = trees[0], rnd = chance(7), barkH = S / 8, strip = bark(T0, barkH, trees), thin = T0.B[0]?.ok ? 0.12 * T0.B[0].wide : 0
const ready = (T, n, two = false) => (two ? split(T, Math.ceil(n / 2)).flatMap((g) => { const a = frame(T, g, rnd); return [a, frame(T, { ids: g.ids, area: g.area }, rnd, a.turn + Math.PI / 2)] }) : split(T, n).map((g) => frame(T, g, rnd))).map((g) => mask(T, g)).filter((g) => g.fill > 0)
// pictures: eight twigs at the first level's size, four boughs at the third's, the whole trees
const n0 = Math.round(targets[0] * 0.36), n2 = Math.max(12, Math.round(targets[2] * 0.42)), protos = []
const lay = (list, X, Y, w, level) => list.forEach((g, i) => { g.level = level; const l = []; for (const j of g.show) l.push(...T0.L[j].tri); g.uv = picture([{ ...T0.wood, list: woodOf(T0, g, Math.max(thin, T0.B[0]?.wide * 0.25 || 0)) }, { ...T0.leaf, C: T0.even, list: l, tone: null }], g, X + i * w, Y, w, w, tone, 2, seenLeaf); regions.push(g.uv); protos.push(g) })
const seenLeaf = [0, 0, 0]; { let n = 0; for (const [yaw, pitch] of views) { const v = look1(T0, [{ ...T0.wood, tone: null }, { ...T0.leaf, tone: null }], yaw, pitch, 200); for (let i = 0; i < v.Z.length; i++) if (v.Z[i] > -1e8 && v.D[8 * i + 6]) { n++; for (let j = 0; j < 3; j++) seenLeaf[j] += v.D[8 * i + j] } } for (let j = 0; j < 3; j++) { seenLeaf[j] /= Math.max(n, 1) } const want = wanted('leaf', seenLeaf, 0.75, 0.6, 0.085); if (want) for (let j = 0; j < 3; j++) tone[j] = want[j] / Math.max(seenLeaf[j], 1e-6) }
for (const T of trees) T.leaf.tone = tone
const q = S / 4, twigs = choose(ready(T0, n0), 8), boughs = choose(ready(T0, n2), 4)
lay(twigs.slice(0, 4), 0, barkH, q, 1); lay(twigs.slice(4), 0, barkH + q, q, 1); lay(boughs, 0, barkH + 2 * q, q, 2)
const fw = S / 8; let slot = 0
// (eight places: one or two trees have two sides and the top each; three share the first one's top; of four the last two show one side twice, and two tops are shared)
// (the fifth to the eighth show the first four's, each at its own size)
for (const [ti, T] of trees.entries()) { T.far = []; for (const v of [0, 1, 2]) { const from = ti > 3 ? trees[ti % 4].far[v] : v === 2 && ti > 1 ? trees[trees.length === 3 ? 0 : ti - 2].far[2] : v === 1 && ti > 1 && trees.length > 3 ? T.far[0] : null; const above = v === 2, r = v === 1 ? [0, 0, -1] : [1, 0, 0], u = above ? [0, 0, -1] : [0, 1, 0], n = cross(r, u), g = above ? { c: [0, T.mid[1], 0], x0: -T.reach, x1: T.reach, y0: -T.reach, y1: T.reach } : { c: [0, 0, 0], x0: -T.reach, x1: T.reach, y0: 0, y1: T.tall }; Object.assign(g, { r, u, n, w: g.x1 - g.x0, h: g.y1 - g.y0 }); const uv = from ? from.uv : picture([{ ...T.wood, tone: null }, { ...T.leaf, tone: null }], g, slot++ * fw, barkH + 3 * q, fw, fw, tone, 3); if (!from) regions.push(uv); T.far.push({ g, uv, above, own: !from }) } }
say('atlas: bark,', twigs.length, 'twigs,', boughs.length, 'boughs,', slot, 'whole trees'); spread(); const mips = chain(), look = { tex: mips[0], mips, cut: 127, ours: true }; say('atlas ready')
const fits = (groups) => { for (const g of groups) { let e = 1e9; for (const p of protos) { const [d, f] = unlike(g, p); if (d < e) { e = d; g.proto = p; g.mirror = f } } } return groups }
const report = { name: order.name, species: order.species, seeds, height: tall, folder: VP, atlas: S, colours, variants: [] }, letters = 'abcdefgh', nameOf = (i) => (order.own ? (i ? `${order.name}_${letters[i]}` : order.name) : `${order.name}_${letters[i]}`), GF = order.own ? '' : 'groups/'   // (own: Takumi's folder for props of one's own, a folder a set, its first plant called as the folder)
// the pictures as light as the full tree looks from where one plays (flat pictures catch the sun otherwise than a round crown), so that no level is lighter or darker than the next
function lighten(uvs, k) { for (const q of mips) for (const uv of uvs) { const x0 = Math.floor(uv.u0 * q.w), x1 = Math.ceil(uv.u1 * q.w); if (x1 - x0 < 2) continue; for (let y = Math.floor(uv.v0 * q.h); y < Math.ceil(uv.v1 * q.h); y++) for (let x = x0; x < x1; x++) { const o = y * q.w + x; for (let j = 0; j < 3; j++) q.data[4 * o + j] = Math.round(255 * srgb(q.q.rgb[3 * o + j] *= k)) } } }
for (const T of trees.slice(0, 4)) for (let i = 0; i < 2; i++) { const m = mesh(); whole(T, T.far, m); lighten(T.far.filter((p) => p.own).map((p) => p.uv), clamp(1 / compare(T, [{ ...typed(m), ...look }], 24, 6)[2], 0.5, 1.6)) }
// one level of a tree: the best of a few ways to share the triangles out
function level(T, ti, target, px, ways = null) {
    let best = null
    if (target <= 6) { const m = mesh(); whole(T, T.far, m); const g = { ...typed(m), ...look }, [e, c, l] = compare(T, [g], px, 6); best = { m: g, wood: 0, grow: 1, e, c, l, cards: m.I.length / 6 } }
    else for (const [two, share] of ways ?? [false, true].flatMap((two) => (T.B[0]?.ok ? (target >= 500 ? [0.18, 0.3] : [0.1, 0.22]) : [0]).map((share) => [two, share]))) {
      const base = mesh(), wood = share ? tubes(T, Math.max(5, Math.round(target * share)), base, strip) : 0, groups = fits(ready(T, Math.floor((target - wood) / 2), two)); let lo = 0.75, hi = 1.7, grow = 1
      const build = (k) => { const m = { P: [...base.P], N: [...base.N], T: [...base.T], B: [...base.B], U: [...base.U], I: [...base.I] }; cards(T, groups, protos, m, k); return { ...typed(m), ...look } }
      for (let i = 0; i < 5; i++) { grow = Math.sqrt(lo * hi); if (compare(T, [build(grow)], Math.min(px, 64), 3, views.slice(0, 2))[1] < 1) lo = grow; else hi = grow }
      const g = build(grow), [e, c, l] = compare(T, [g], Math.min(px, 64), px >= 64 ? 3 : 5); if (!best || e < best.e) best = { m: g, wood, foot: base.P.length / 3, grow, e, c, l, cards: groups.length, two, share }
    }
    if (px > 64) { const [e, c, l] = compare(T, [best.m], px, 3); Object.assign(best, { e, c, l }) }
    return best
}
for (const [li, kind] of [[1, 1], [2, 2]]) for (let i = 0; i < 2; i++) { const l = level(T0, 0, targets[li], (order.px ?? [160, 64, 32])[li], [[false, 0.15]]).l; lighten(protos.filter((p) => p.level === kind).map((p) => p.uv), clamp(1 / l, 0.6, 1.8)) }
say('light evened')
trees.forEach((T, ti) => {
  const levels = []
  targets.forEach((target, li) => {
    const px = Math.round((order.px ?? [160, 64, 32, 16])[li] ?? 16), t0 = performance.now(), best = level(T, ti, target, px)
    levels.push({ ...best, target, px, triangles: best.m.I.length / 3 }); say(`  ${order.name}_${letters[ti]} level ${li}: ${best.m.I.length / 3} triangles (wood ${best.wood}, ${best.cards} cards x${best.grow.toFixed(2)}${best.two ? ' crossed' : ''}), at ${px} px: loss ${(best.e * 100).toFixed(1)} %, cover ${best.c.toFixed(2)}, light ${best.l.toFixed(2)} (${Math.round(performance.now() - t0)} ms)`)
  })
  // (the trunk's lowest ring goes into the ground, so that no tree hangs on a slope)
  if (order.sink) for (const l of levels) for (let i = 0; i < (l.foot ?? 0); i++) if (l.m.P[3 * i + 1] < 0.012 * T.tall) l.m.P[3 * i + 1] -= order.sink
  T.levels = levels; const name = nameOf(ti)
  levels.forEach((l, i) => scm(`${OUT}/${name}_lod${i}.scm`, l.m, [{ name, at: [0, 0, 0] }])); blueprint(`${OUT}/${name}_prop.bp`, name, levels, { folder: '', trees: 1, help: order.species, size: [0.1, T.tall * 0.55, 0.1] })
  report.variants.push({ name, seed: seeds[ti], height: +T.tall.toFixed(3), width: +(2 * T.reach).toFixed(3), full: T.triangles, levels: levels.map((l) => ({ triangles: l.triangles, wood: l.wood, cards: l.cards, px: l.px, loss: +l.e.toFixed(4), cover: +l.c.toFixed(3), light: +l.l.toFixed(3) })) })
})
// what the slider shows: the loss at the first level's size for fewer and for more triangles
if (order.curve !== false) { const w = trees[0].levels[0]; report.curve = [0.25, 0.5, 1, 2, 4].map((k) => { const n = Math.round(targets[0] * k), b = k === 1 ? w : level(trees[0], 0, n, 160, [[w.two, w.share]]); return { triangles: b.m.I.length / 3, loss: +b.e.toFixed(4) } }); say('curve', report.curve.map((c) => `${c.triangles}: ${(c.loss * 100).toFixed(1)} %`).join('  ')) }
// groups: several of the trees in one model, a bone a tree (they sway each on their own)
for (const G of order.groups ?? []) {
  mkdirSync(`${OUT}/${GF}`, { recursive: true }); const r = chance(G.seed ?? 1), at = (G.places ?? []).map(([x, z, high], i) => { const t = (i + Math.max(0, (G.seed ?? 1) - 1)) % trees.length; return { p: [x, 0, z], t, yaw: r() * 2 * Math.PI, k: high ? high / trees[t].tall : 1 } }), reach = at.reduce((a, q) => Math.max(a, len(q.p)), 0); let tries = 0
  while (!G.places && at.length < G.count && tries++ < 20000) { const a = r() * 2 * Math.PI, d = Math.sqrt(r()) * G.radius, p = [Math.cos(a) * d * (G.long ?? 1), 0, Math.sin(a) * d]; if (at.every((q) => len(sub(p, q.p)) > (G.apart ?? 0.8) * (0.8 + 0.5 * r()))) at.push({ p, t: Math.floor(r() * trees.length), yaw: r() * 2 * Math.PI, k: mix(G.low ?? 0.7, G.high ?? 1.1, r()) }) }
  if (!G.places && at.length < G.count) say('group', G.name, 'has room for', at.length, 'of', G.count, 'trees only: a larger radius or a smaller apart holds more')
  const levels = targets.map((_, li) => { const m = { P: [], N: [], T: [], B: [], U: [], I: [], bone: [] }; at.forEach((q, b) => { const s = trees[q.t].levels[li].m, c = Math.cos(q.yaw), z = Math.sin(q.yaw), o = m.P.length / 3, rot = (M, i, k = 1) => [(M[3 * i] * c + M[3 * i + 2] * z) * k, M[3 * i + 1] * k, (M[3 * i + 2] * c - M[3 * i] * z) * k]; for (let i = 0; i < s.P.length / 3; i++) { m.P.push(...add(rot(s.P, i, q.k), q.p)); m.N.push(...rot(s.N, i)); m.T.push(...rot(s.T, i)); m.B.push(...rot(s.B, i)); m.U.push(s.U[2 * i], s.U[2 * i + 1]); m.bone.push(b) } for (const i of s.I) m.I.push(i + o) }); return m })
  levels.forEach((m, i) => scm(`${OUT}/${GF}${G.name}_lod${i}.scm`, m, at.map((q, b) => ({ name: `tree_${b}`, at: q.p })))); blueprint(`${OUT}/${GF}${G.name}_prop.bp`, G.name, levels, { folder: GF, trees: at.length, help: order.species, size: [(G.radius ?? reach) * (G.long ?? 1), tall * 0.5, G.radius ?? reach] })
  ;(report.groups ??= []).push({ name: G.name, trees: at.length, triangles: levels.map((m) => m.I.length / 3) }); say('group', G.name, at.length, 'trees,', levels.map((m) => m.I.length / 3).join(' / '), 'triangles')
}
// the four pictures, in the renderer's layout: normals green = down the picture, alpha = across it; material green = roughness, alpha = light through
const four = (f) => mips.map(({ w, h, q, nrm, data }) => { const d = new Uint8Array(w * h * 4); for (let i = 0; i < w * h; i++) f(d, 4 * i, q, i, nrm, data); return { w, h, data: d } }), by = (x) => Math.round(255 * clamp(x)), thru = order.through ?? 0.5
dds(`${OUT}/${order.name}_albedo.dds`, mips); dds(`${OUT}/${order.name}_normal.dds`, four((d, o, q, i, n) => { d[o] = d[o + 1] = d[o + 2] = n[2 * i + 1]; d[o + 3] = n[2 * i] }))
dds(`${OUT}/${order.name}_spec.dds`, four((d, o, q, i) => { d[o + 1] = by(q.rough[i]); d[o + 3] = by(q.thru[i] * thru) }).slice(1)); dds(`${OUT}/${order.name}_ao.dds`, four((d, o, q, i) => { d[o] = d[o + 1] = d[o + 2] = by(q.ao[i]); d[o + 3] = 255 }).slice(1))
// a sheet to judge by: the full tree and each level, large, and below at the size each level is for
for (const [ti, T] of trees.entries()) {
  const px = 330, pics = [see(T, [T.wood, T.leaf], px, 0.35, 0.35, 3), ...T.levels.map((l) => see(T, [l.m], px, 0.35, 0.35, 3))], W = pics[0].w, H = pics[0].h, small = T.levels.map((l) => [see(T, [T.wood, T.leaf], l.px, 0.35, 0.7, 5), see(T, [l.m], l.px, 0.35, 0.7, 5)]), h2 = Math.max(...small.map((s) => s[0].h)), rgb = new Uint8Array(W * pics.length * (H + h2 + 8) * 3).fill(90), wide = W * pics.length
  const paste = (d, X, Y) => { for (let y = 0; y < d.h; y++) for (let x = 0; x < d.w; x++) { if (X + x >= wide) continue; const c = show(d, y * d.w + x), o = 3 * ((Y + y) * wide + X + x); for (let j = 0; j < 3; j++) rgb[o + j] = Math.round(255 * c[j]) } }
  pics.forEach((d, i) => paste(d, i * W, 0)); small.forEach(([a, b], i) => { paste(a, (i + 1) * W, H + 8); paste(b, (i + 1) * W + Math.min(a.w + 4, W - b.w), H + 8) }); png(`${OUT}/${order.name}_${letters[ti]}_sheet.png`, wide, H + h2 + 8, rgb)
}
{ const m = mips[1], rgb = new Uint8Array(m.w * m.h * 3); for (let i = 0; i < m.w * m.h; i++) for (let j = 0; j < 3; j++) rgb[3 * i + j] = m.data[4 * i + 3] > 127 ? m.data[4 * i + j] : 200; png(`${OUT}/${order.name}_atlas.png`, m.w, m.h, rgb) }
for (const [path, text] of prints) writeFileSync(path + '.new', text)   // (plant_make.mjs gives them their names when all is there)
report.seconds = +((performance.now() - t00) / 1000).toFixed(1); writeFileSync(`${OUT}/${order.name}.json.new`, JSON.stringify(report, null, 1)); say('done')
