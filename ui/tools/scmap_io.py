"""SupCom Lab visuals: read, change and write a stock .scmap (version 56 / 60) WITHOUT touching what is not changed.
The file is parsed once into named sections (byte ranges); writing = the original bytes with the changed sections
swapped in, so everything this tool does not understand survives bit for bit.
Layout after fa-remaster-render/render/scmap.cpp and _scratch/render/tools/scmapdump.py (renderer session).

    m = ScMap(path)
    m.heights                      (H+1, W+1) float64 world heights (read)      m.set_heights(array)
    m.layers                       [(albedo path, scale)] x 10 + [(normal path, scale)] x 9   m.set_layers(list)
    m.blob('normalmap' | 'maskLow' | 'maskHigh' | 'watermap')  -> bytes (a DDS)   m.set_blob(name, dds bytes)
    m.props                        [(blueprint, pos(3), axes(9), scale(3))]      m.set_props(list)
    m.decals                       [dict(id, type, tex, scale, pos, rot, cutoff, near, army)]   m.set_decals(list)
    m.terrain_types                (H, W) uint8                                  m.set_terrain_types(array)
    m.write(path)
What the SIM reads (engine session, src/sim/terrain.cpp): heights + scale, water flag + three elevations, terrain
types, props. Everything else is the picture."""
import struct
import numpy as np


class ScMap:
    # the water block after the three elevations (names as the map editors use them)
    WATER = (("surfaceColor", "fff"), ("colorLerp", "ff"), ("refractionScale", "f"), ("fresnelBias", "f"), ("fresnelPower", "f"),
             ("unitReflection", "f"), ("skyReflection", "f"), ("sunShininess", "f"), ("sunStrength", "f"), ("sunDirection", "fff"),
             ("sunColor", "fff"), ("sunReflection", "f"), ("sunGlow", "f"))

    def __init__(self, path):
        self.d = d = open(path, "rb").read()
        self.p = 0; self.sec = {}; self.new = {}
        assert d[:4] == b"Map\x1a", "not an .scmap"
        self.p = 4
        self._take("i"); self._take("I"); self._take("i"); self._take("ff"); self._take("i"); self._take("h")
        self._blob("preview")
        self.version = self._take("i"); self.W, self.H = self._take("ii"); self.height_scale = self._take("f")
        n = (self.W + 1) * (self.H + 1) * 2
        self.sec["heights"] = (self.p, self.p + n)
        self.heights = np.frombuffer(d, "<u2", n // 2, self.p).reshape(self.H + 1, self.W + 1).astype(np.float64) * self.height_scale
        self.p += n
        if self.version >= 56:
            self._take("B")
        a = self.p; self.shader = self._s(); self.sec["shader"] = (a, self.p)
        self.background, self.sky = self._s(), self._s()
        for i in range(self._take("i")):
            self._s(); self._s()
        a = self.p
        self.light = {"multiplier": self._take("f"), "sunDir": self._take("fff"), "sunAmbience": self._take("fff"), "sunColor": self._take("fff"),
                      "shadowFill": self._take("fff"), "specular": self._take("ffff"), "bloom": self._take("f"), "fogColor": self._take("fff"),
                      "fog": self._take("ff")}
        self.sec["light"] = (a, self.p)
        self.has_water = self._take("B"); self.water_levels = self._take("fff")
        a = self.p
        self.water = {k: self._take(f) for k, f in self.WATER}
        self.water["cubemap"] = self._s(); self.water["ramp"] = self._s(); self.water["normalRepeats"] = self._take("ffff")
        self.water["normals"] = [(self._take("ff"), self._s()) for i in range(4)]            # (movement x, z), texture
        self.sec["water"] = (a, self.p)
        a = self.p
        self.wave_generators = self._take("i")
        for i in range(self.wave_generators):
            self._s(); self._s(); self._take("17f")
        self.sec["waves"] = (a, self.p)
        self._take("i"); self._take("IIIII")
        if self.version > 56:
            self._take("f")
        a = self.p
        self.layers = [(self._s(), self._take("f")) for i in range(10)] + [(self._s(), self._take("f")) for i in range(9)]
        self.sec["layers"] = (a, self.p)
        self._take("ii")
        a = self.p; self.decals = []
        for i in range(self._take("i")):
            did, typ, tc = self._take("iii"); tex = []
            for t in range(tc):
                ln = self._take("i"); tex.append(d[self.p:self.p + ln].decode("latin1")); self.p += ln
            sc = self._take("fff"); pos = self._take("fff"); rot = self._take("fff"); cut, near, army = self._take("ffi")
            self.decals.append({"id": did, "type": typ, "tex": tex, "scale": sc, "pos": pos, "rot": rot, "cutoff": cut, "near": near, "army": army})
        self.sec["decals"] = (a, self.p)
        for i in range(self._take("i")):
            self._take("i"); self._s(); m = self._take("i"); self.p += 4 * m
        self._take("ii")
        for i in range(self._take("i")):
            self._blob("normalmap" if i == 0 else "normalmap%d" % i)
        if self.version < 56:
            self._blob("texturemask")
        else:
            self._blob("maskLow"); self._blob("maskHigh")
        for i in range(self._take("i")):
            self._blob("watermap" if i == 0 else "watermap%d" % i)
        half = (self.W // 2) * (self.H // 2)
        self.sec["foam"] = (self.p, self.p + half); self.sec["flatness"] = (self.p + half, self.p + 2 * half)
        self.sec["depthbias"] = (self.p + 2 * half, self.p + 3 * half); self.p += 3 * half
        self.sec["terrain_types"] = (self.p, self.p + self.W * self.H)
        self.terrain_types = np.frombuffer(d, np.uint8, self.W * self.H, self.p).reshape(self.H, self.W); self.p += self.W * self.H
        if self.version <= 52:
            self.p += 2
        if self.version >= 60:                            # the sky box
            self.p += 4 * 6 + 8 + 4 * 8; self._s(); self._s(); n = self._take("i"); self.p += 40 * max(0, n) + 3 + 16
            self._s(); n = self._take("i"); self.p += 20 * max(0, n) + 4
        a = self.p; self.props = []
        for i in range(self._take("i")):
            self.props.append((self._s(), self._take("fff"), self._take("9f"), self._take("fff")))
        self.sec["props"] = (a, self.p)
        assert self.p == len(d), "trailing bytes: %d of %d read" % (self.p, len(d))

    # ---- reading helpers
    def _take(self, fmt):
        v = struct.unpack_from("<" + fmt, self.d, self.p); self.p += struct.calcsize("<" + fmt)
        return v if len(v) > 1 else v[0]

    def _s(self):
        e = self.d.index(b"\0", self.p); v = self.d[self.p:e].decode("latin1"); self.p = e + 1
        return v

    def _blob(self, name):
        n = self._take("i"); self.sec[name] = (self.p - 4, self.p + n); self.p += n     # the range includes its length field

    def blob(self, name):
        a, b = self.sec[name]
        return self.d[a + 4:b]

    # ---- changes
    def set_heights(self, h):
        h = np.asarray(h, np.float64)
        assert h.shape == (self.H + 1, self.W + 1)
        q = np.clip(np.round(h / self.height_scale), 0, 65535).astype("<u2")
        self.new["heights"] = q.tobytes(); self.heights = q.astype(np.float64) * self.height_scale

    def set_blob(self, name, data):
        self.new[name] = struct.pack("<i", len(data)) + bytes(data)

    def set_layers(self, layers):
        assert len(layers) == 19
        self.new["layers"] = b"".join(nm.encode("latin1") + b"\0" + struct.pack("<f", sc) for nm, sc in layers); self.layers = list(layers)

    def set_shader(self, name):
        """'TTerrain' (5 layers: lower + strata 1-4, gloss = 1 - albedo alpha) or 'TTerrainXP' (all 9, gloss = albedo
        alpha). The renderer's terrain.cpp: under TTerrain the strata 5-8 are OFF."""
        self.new["shader"] = name.encode("latin1") + b"\0"; self.shader = name

    def set_terrain_types(self, t):
        t = np.asarray(t, np.uint8); assert t.shape == (self.H, self.W)
        self.new["terrain_types"] = t.tobytes(); self.terrain_types = t

    def set_water(self, w):
        """the water's look: a dict like self.water (all of its keys)"""
        z = lambda t: t.encode("latin1") + b"\0"
        f = lambda v: struct.pack("<%df" % len(v), *v) if isinstance(v, (tuple, list)) else struct.pack("<f", v)
        out = [f(w[k]) for k, _ in self.WATER] + [z(w["cubemap"]), z(w["ramp"]), f(w["normalRepeats"])]
        assert len(w["normals"]) == 4
        out += [f(mv) + z(tx) for mv, tx in w["normals"]]
        self.new["water"] = b"".join(out); self.water = dict(w)

    def set_bytes(self, name, data):
        a, b = self.sec[name]; assert len(data) == b - a, "section %s must keep its size" % name
        self.new[name] = bytes(data)

    def set_props(self, props):
        out = [struct.pack("<i", len(props))]
        for bp, pos, ax, sc in props:
            out.append(bp.encode("latin1") + b"\0" + struct.pack("<3f", *pos) + struct.pack("<9f", *ax) + struct.pack("<3f", *sc))
        self.new["props"] = b"".join(out); self.props = list(props)

    def set_decals(self, decals):
        out = [struct.pack("<i", len(decals))]
        for x in decals:
            out.append(struct.pack("<iii", x["id"], x["type"], len(x["tex"])))
            for t in x["tex"]:
                b = t.encode("latin1"); out.append(struct.pack("<i", len(b)) + b)
            out.append(struct.pack("<3f", *x["scale"]) + struct.pack("<3f", *x["pos"]) + struct.pack("<3f", *x["rot"]) + struct.pack("<ffi", x["cutoff"], x["near"], x["army"]))
        self.new["decals"] = b"".join(out); self.decals = list(decals)

    def write(self, path):
        out, at = [], 0
        for name, (a, b) in sorted(self.sec.items(), key=lambda kv: kv[1][0]):
            if name in self.new:
                out.append(self.d[at:a]); out.append(self.new[name]); at = b
        out.append(self.d[at:])
        open(path, "wb").write(b"".join(out))
        return sum(len(x) for x in out)
