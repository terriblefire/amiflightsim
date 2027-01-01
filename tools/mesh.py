"""Meshes as src/core/scene.h has them, and colours."""
import re
import struct
from pathlib import Path

import numpy as np
import shapely

ROOT = Path(__file__).parent.parent
SCALE, FINE = 2, 5             # vertices in quarter metres, and in 32nds for thin lines
LODS = 4
FACE_SKIRT, FACE_ONE_WAY, FACE_PAPI, FACE_FLASH = 0x100, 0x200, 0x400, 0x800       # scene.h


def read_palette():
    """Ramp numbers and end colours, from the C source so that there is one copy of them."""
    names = re.search(r"enum \{(.*?)\}", (ROOT / "src/core/palette.h").read_text(), re.S).group(1)
    ramps = {n: i for i, n in enumerate(re.findall(r"RAMP_(\w+)", names))}
    ends = {}
    for name, body in re.findall(r"\[RAMP_(\w+)\]\s*=\s*\{(.*?)\}\}", (ROOT / "src/core/palette.c").read_text()):
        v = list(map(int, re.findall(r"\d+", body)))
        ends[ramps[name]] = (v[:3], v[3:6])
    return ramps, ends


RAMPS, RAMP_ENDS = read_palette()


def rgb(color):
    lo, hi = RAMP_ENDS[(color & 255) >> 4]
    return tuple(a + (b - a) * (color & 15) // 15 for a, b in zip(lo, hi))


def quarter(v):
    return np.round(np.asarray(v, float) * 4) / 4


class Mesh:
    def __init__(self, cx, cy, scale=SCALE):
        self.cx, self.cy, self.scale, self.per_metre = cx, cy, scale, 1 << scale
        self.verts, self.lookup = [], {}
        self.hosts = {}                         # {number of a face: (first of its decals, how many)}
        self.faces, self.decals = [], []        # (corners, colour, has decals); for a light, (heading, rise) last

    def vert(self, x, y, z):
        v = tuple(round(c * self.per_metre) for c in (x - self.cx, y - self.cy, z))
        if v not in self.lookup:
            self.lookup[v] = len(self.verts)
            self.verts.append(v)
        return self.lookup[v]

    def pack(self):
        index, records = [], []
        for n, (corners, color, host) in enumerate(self.faces + self.decals):
            if isinstance(host, tuple):
                more = (host[0], 0, host[1])
            else:
                first, count = self.hosts.get(n, (0, len(self.decals)))
                more = (len(self.faces) + first, count, 0) if host else (0, 0, 0)
            records.append(struct.pack(">IHHIHH", len(index), len(corners), color, *more))
            index += corners
        head = struct.pack(">5i", self.scale, len(self.verts), len(self.faces), len(self.decals), len(index))
        body = b"".join(b + bytes(-len(b) % 4) for b in (np.array(self.verts, ">i2").tobytes(), b"".join(records),
                                                         np.array(index, ">u2").tobytes()))
        return head, body


SUN = np.array([-7300, -8900, 11650]) / 16384


def shade(p, q, r):
    """0..15, with the slopes made twice as steep as they are to bring the land out."""
    n = np.cross(q - p, r - p) * (2, 2, 1)
    return 3 + int(max(0.0, n @ SUN / (np.linalg.norm(n) or 1)) * 12)


def convex_parts(shape):
    """Cut a shape into convex pieces: triangles, joined up while they stay convex."""
    loops = []
    for part in shapely.get_parts(shapely.constrained_delaunay_triangles(shape)):
        q = [tuple(c) for c in shapely.orient_polygons(part).exterior.coords[:3]]
        if part.area > 4:
            loops.append(q)

    def convex(q):
        v = np.roll(q, -1, axis=0) - np.asarray(q)
        w = np.roll(v, -1, axis=0)
        return np.all(v[:, 0] * w[:, 1] - v[:, 1] * w[:, 0] >= -1e-6)

    k = 0
    while k < len(loops):
        a = loops[k]
        for m in range(k + 1, len(loops)):
            b = loops[m]
            for i, p in enumerate(a):
                q = a[(i + 1) % len(a)]
                if q in b and b[(b.index(q) + 1) % len(b)] == p:
                    j = b.index(q)
                    # a from q round to p, then b from after p round to before q
                    joined = a[i + 1:] + a[:i + 1] + [b[(j + 2 + n) % len(b)] for n in range(len(b) - 2)]
                    if len(set(joined)) == len(joined) and convex(joined):
                        break
            else:
                continue
            loops[k] = joined
            del loops[m]
            break
        else:
            k += 1
    return loops
