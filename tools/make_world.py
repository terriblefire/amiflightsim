#!/usr/bin/env python3.11
"""Make a scenery pack from public data: elevation (Copernicus), land cover (ESA WorldCover)
and an airport (FlightGear's apt.dat, OurAirports). See make_world.py --help.

Everything is on a flat metre grid (transverse Mercator, centred on the main runway), x east
and y north, cut into 8 km tiles. The file format is in src/core/world.c."""
import argparse
import csv
import math
import multiprocessing
import re
import struct
import sys
from concurrent.futures import ProcessPoolExecutor
from functools import lru_cache
from pathlib import Path

import numpy as np
import pyproj
import rasterio
import rasterio.features
import rasterio.merge
import rasterio.warp
import shapely
from PIL import Image, ImageDraw
from scipy import ndimage
from scipy.spatial import Delaunay

sys.path.insert(0, str(Path(__file__).parent))
from apt import read_airport  # noqa: E402

ROOT = Path(__file__).parent.parent
TILE = 8000                     # metres
STEP = 40                       # of the elevation and land cover grids
N = TILE // STEP                # steps across a tile
SCALE = 2                       # vertices in quarter metres
LODS = 4
RANGE = (5500, 12000, 24000, 90000)     # metres at which each level gives way to the next
HEIGHT_TOL = (8, 22, 55, 130)           # metres of error allowed, by level
FACES = (400, 160, 50, 16)              # most triangles in a tile, by level
COAST_TOL = (30, 90, 250, 700)          # metres the coast may move
COAST_SEG = (350, 700, 1500, 3000)      # longest piece of coast
LAKE_KM2 = (0.06, 0.3, 1.5, 6.0)        # smallest water kept
COVER_BLUR = (200, 400, 800, 1600)      # land cover patches smaller than this merge
SKIRT = (25, 60, 130, 250)              # how far skirts hang down
FACE_SKIRT = 0x100
WATER = 80                              # WorldCover class

# WorldCover class -> palette ramp
RAMP_OF = {10: "FOREST", 20: "MOOR", 30: "GRASS", 40: "CROP", 50: "TOWN", 60: "SAND",
           70: "GREY", 80: "WATER", 90: "MOOR", 95: "FOREST", 100: "MOOR"}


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


# ---- source data ---------------------------------------------------------------------

class Region:
    """The grids for the whole area. Row 0 is the south edge, column 0 the west."""

    def __init__(self, crs, tiles, cache):
        self.tiles = tiles
        self.half = tiles * TILE / 2
        self.size = tiles * N + 1
        shape = (self.size, self.size)
        edge = self.half + STEP / 2             # grid points are pixel centres
        transform = rasterio.transform.from_origin(-edge, edge, STEP, STEP)

        def warp(paths, how, dtype):
            sources = [rasterio.open(p) for p in paths]
            data, src = rasterio.merge.merge(
                sources, bounds=rasterio.warp.transform_bounds(crs, sources[0].crs, -edge, -edge, edge, edge))
            out = np.zeros(shape, dtype)
            rasterio.warp.reproject(data[0], out, src_transform=src, src_crs=sources[0].crs,
                                    dst_transform=transform, dst_crs=crs, resampling=how)
            return out[::-1]

        west, south, east, north = rasterio.warp.transform_bounds(crs, "EPSG:4326", -edge, -edge, edge, edge)
        need = [(la, lo) for la in range(math.floor(south), math.floor(north) + 1)
                for lo in range(math.floor(west), math.floor(east) + 1)]
        dem = [cache / f"Copernicus_DSM_COG_10_{'NS'[la < 0]}{abs(la):02}_00_{'EW'[lo < 0]}{abs(lo):03}_00_DEM.tif"
               for la, lo in need]
        dem = [p for p in dem if p.exists()]    # there are none for open sea
        cover = sorted(cache.glob("ESA_WorldCover_10m_2021_v200_*_Map.tif"))
        if not dem or not cover:
            raise SystemExit("elevation or land cover data is missing from " + str(cache))
        self.height = warp(dem, rasterio.warp.Resampling.bilinear, np.float32)
        self.cover = warp(cover, rasterio.warp.Resampling.mode, np.uint8)
        self.level_water()
        self.blurred = [self.blur(b) for b in COVER_BLUR]
        self.water = [self.water_outline(l) for l in range(LODS)]

    def level_water(self):
        """Flatten lakes, and put the sea at 0."""
        wet = (self.cover == WATER) | (self.cover == 0)
        label, count = ndimage.label(wet)
        ids = np.arange(1, count + 1)
        area = ndimage.sum_labels(wet, label, ids) * STEP * STEP / 1e6
        level = ndimage.median(self.height, label, ids)
        level = np.where((area > 10) & (level < 3), 0, level)
        self.wet_area = np.concatenate([[0], area])[label]
        self.height = np.where(wet, np.concatenate([[0], level])[label], np.maximum(self.height, 1))
        self.wet = wet

    def blur(self, width):
        """The commonest kind of land around each point."""
        cells = max(3, round(width / STEP) | 1)
        kinds = [k for k in RAMP_OF if k != WATER]
        share = [ndimage.uniform_filter((self.cover == k).astype(np.float32), cells) for k in kinds]
        return np.array(kinds, np.uint8)[np.argmax(share, axis=0)]

    def water_outline(self, lod):
        """The shores, as lines, for the whole region at once: tiles must agree on them."""
        mask = (self.wet & (self.wet_area >= LAKE_KM2[lod])).astype(np.uint8)
        corner = rasterio.transform.Affine(STEP, 0, -self.half - STEP / 2, 0, STEP, -self.half - STEP / 2)
        shapes = [shapely.geometry.shape(s) for s, v in
                  rasterio.features.shapes(mask, mask=mask == 1, transform=corner) if v == 1]
        rings = [r for p in shapes for r in (p.exterior, *p.interiors)]
        # a corner-cutting average first, to lose the steps of the grid
        lines = []
        for r in rings:
            c = np.asarray(r.coords)
            line = shapely.LineString(np.vstack([(c[:-1] + c[1:]) / 2, (c[0] + c[1]) / 2])).simplify(COAST_TOL[lod])
            if line.length > 4 * COAST_TOL[lod]:
                lines.append(shapely.segmentize(line, COAST_SEG[lod]))
        return shapely.MultiLineString(lines)

    def at(self, grid, x, y):
        """Bilinear."""
        return ndimage.map_coordinates(grid, [(np.asarray(y, float) + self.half) / STEP,
                                              (np.asarray(x, float) + self.half) / STEP], order=1, mode="nearest")

    def shore_height(self, x, y):
        r = np.clip(np.round((np.asarray(y) + self.half) / STEP).astype(int), 1, self.size - 2)
        c = np.clip(np.round((np.asarray(x) + self.half) / STEP).astype(int), 1, self.size - 2)
        return np.min([self.height[r + i, c + j] for i in (-1, 0, 1) for j in (-1, 0, 1)], axis=0)


# ---- the airport ---------------------------------------------------------------------

class Field:
    """The airport, laid on one sloping plane."""

    def __init__(self, airport, project, ends):
        self.runways = []
        for width, _surface, two in airport.runways:
            self.runways.append((width, [(name, np.array(project(lon, lat)), displaced)
                                         for name, lat, lon, displaced in two]))
        self.runways.sort(key=lambda r: -np.hypot(*(r[1][0][1] - r[1][1][1])))
        self.pavements = []
        for surface, _name, rings in airport.pavements:
            flat = [[project(lon, lat) for lat, lon in ring] for ring in rings]
            shape = shapely.make_valid(shapely.Polygon(flat[0], flat[1:])).simplify(6)
            self.pavements.append((surface, shape))
        outline = shapely.union_all([p for _, p in self.pavements]
                                    + [shapely.LineString([e[1] for e in r]).buffer(w / 2) for w, r in self.runways])
        hull = shapely.segmentize(outline.convex_hull.simplify(40).buffer(70, join_style="mitre"), 250)
        self.hull = shapely.Polygon(np.round(np.asarray(hull.exterior.coords) * 4) / 4)
        # the plane through the surveyed runway ends, as nearly as it goes
        at = np.array([p for p, _ in ends])
        self.surveyed = np.array([z for _, z in ends])
        self.plane = np.linalg.lstsq(np.column_stack([at, np.ones(len(at))]), self.surveyed, rcond=None)[0]
        self.misfit = np.abs(self.z(at[:, 0], at[:, 1]) - self.surveyed)

    def z(self, x, y):
        return self.plane[0] * np.asarray(x) + self.plane[1] * np.asarray(y) + self.plane[2]


# ---- tiles -----------------------------------------------------------------------------

def quarter(v):
    return np.round(np.asarray(v, float) * 4) / 4


class Mesh:
    def __init__(self, cx, cy):
        self.cx, self.cy = cx, cy
        self.verts, self.lookup = [], {}
        self.faces, self.decals = [], []        # (corners, colour, has decals)

    def vert(self, x, y, z):
        v = (round((x - self.cx) * 4), round((y - self.cy) * 4), round(z * 4))
        if v not in self.lookup:
            self.lookup[v] = len(self.verts)
            self.verts.append(v)
        return self.lookup[v]

    def pack(self):
        index, records = [], []
        for corners, color, host in self.faces + self.decals:
            records.append(struct.pack(">IHHIHH", len(index), len(corners), color,
                                       len(self.faces) if host else 0, len(self.decals) if host else 0, 0))
            index += corners
        head = struct.pack(">5i", SCALE, len(self.verts), len(self.faces), len(self.decals), len(index))
        body = (np.array(self.verts, ">i2").tobytes() + b"".join(records) + np.array(index, ">u2").tobytes())
        return head, body


SUN = np.array([-7300, -8900, 11650]) / 16384


def shade(p, q, r):
    """0..15, with the slopes made twice as steep as they are to bring the land out."""
    n = np.cross(q - p, r - p) * (2, 2, 1)
    return 3 + int(max(0.0, n @ SUN / (np.linalg.norm(n) or 1)) * 12)


def ground_color(kind, height, light):
    ramp = RAMP_OF[kind]
    if ramp == "WATER":
        return RAMPS["WATER"] * 16 + 9
    if ramp == "GRASS" and height > 280:
        ramp = "MOOR"                           # hill grass
    return RAMPS[ramp] * 16 + light


@lru_cache(maxsize=None)
def border(axis, line, start, lod):
    """The points on one side of a tile, for both of its neighbours: axis 0 runs east along
    y = line, axis 1 north along x = line. Returns positions and heights, corners included."""
    t = np.arange(N + 1) * STEP + start

    def xy(s):
        s = np.asarray(s, float)
        return (s, np.full(s.shape, line)) if axis == 0 else (np.full(s.shape, line), s)

    h = region.at(region.height, *xy(t))
    ends = [xy(float(start)), xy(float(start + TILE))]
    side = shapely.LineString([(float(a), float(b)) for a, b in ends])
    hits = shapely.get_coordinates(region.water[lod].intersection(side))
    marks = {float(start): h[0], float(start + TILE): h[-1]}
    for s in sorted(set(quarter(hits[:, axis]).tolist())) if len(hits) else []:
        if min(abs(s - m) for m in marks) > COAST_TOL[lod]:
            marks[s] = float(region.shore_height(*xy(s)))
    while True:                                 # add the worst point until none is bad
        s = np.array(sorted(marks))
        error = np.abs(h - np.interp(t, s, [marks[k] for k in s]))
        error[np.min(np.abs(t[:, None] - s[None]), axis=1) < 2 * STEP] = 0
        worst = int(np.argmax(error))
        if error[worst] <= HEIGHT_TOL[lod]:
            return s, np.array([marks[k] for k in s])
        marks[float(t[worst])] = h[worst]


def tile_mesh(ix, iy, lod):
    x0, y0 = ix * TILE - region.half, iy * TILE - region.half
    cx, cy = x0 + TILE / 2, y0 + TILE / 2
    mesh = Mesh(cx, cy)
    box = shapely.box(x0, y0, x0 + TILE, y0 + TILE)
    host = field.hull if lod < 3 and box.contains(field.hull) else None

    # fixed points: the borders, then the airfield's edge, then the shores
    south, north = border(0, y0, x0, lod), border(0, y0 + TILE, x0, lod)
    west, east = border(1, x0, y0, lod), border(1, x0 + TILE, y0, lod)
    ring = ([(s, y0, z) for s, z in zip(*south)][:-1] + [(x0 + TILE, s, z) for s, z in zip(*east)][:-1]
            + [(s, y0 + TILE, z) for s, z in zip(*north)][:0:-1] + [(x0, s, z) for s, z in zip(*west)][:0:-1])
    points = list(ring)
    if host:
        edge = np.asarray(host.exterior.coords)[:-1]
        if not host.exterior.is_ccw:
            edge = edge[::-1]
        points += [(x, y, float(field.z(x, y))) for x, y in edge]
    inner = box.buffer(-COAST_TOL[lod] * 1.5)
    keep_off = host.buffer(120) if host else None
    shore = shapely.get_coordinates(region.water[lod].intersection(inner))
    if len(shore):
        shore = np.unique(quarter(shore), axis=0)
        z = region.shore_height(shore[:, 0], shore[:, 1])
        ok = shapely.contains_xy(inner, shore[:, 0], shore[:, 1])
        if keep_off:
            ok &= ~shapely.contains_xy(keep_off, shore[:, 0], shore[:, 1])
        points += [(x, y, h) for (x, y), h, o in zip(shore.tolist(), z.tolist(), ok) if o]

    # the samples the triangles are fitted to
    stride = (1, 1, 2, 4)[lod]
    r0, c0 = iy * N, ix * N
    window = (slice(r0, r0 + N + 1, stride), slice(c0, c0 + N + 1, stride))
    h = region.height[window].ravel()
    wet = (region.wet & (region.wet_area >= LAKE_KM2[lod]))[window].ravel()
    square = region.blurred[lod][window]
    kinds = np.where(wet, WATER, square.ravel())
    change = (ndimage.maximum_filter(square, 3) != ndimage.minimum_filter(square, 3)).ravel() & ~wet
    gy, gx = np.mgrid[0:N + 1:stride, 0:N + 1:stride]
    sx, sy = gx.ravel() * STEP + x0, gy.ravel() * STEP + y0
    samples = np.column_stack([sx, sy])
    free = shapely.contains_xy(box.buffer(-3 * STEP * stride), sx, sy) & ~wet
    if host:
        free &= ~shapely.contains_xy(keep_off, sx, sy)
    limit = FACES[lod] * (3 if host and lod == 0 else 1)
    apart = (150, 300, 700, 1800)[lod]
    big = TILE * TILE / FACES[lod] / 2

    while True:
        p = np.array(points)
        tri = Delaunay(p[:, :2])
        where = tri.find_simplex(samples)
        count = len(tri.simplices)
        inside = where >= 0
        t = tri.transform[where]
        b = np.einsum("nij,nj->ni", t[:, :2], samples - t[:, 2])
        corners = tri.simplices[where]
        fit = (b * p[corners[:, :2], 2]).sum(1) + (1 - b.sum(1)) * p[corners[:, 2], 2]
        a = p[tri.simplices]
        area = np.abs(np.cross(a[:, 1, :2] - a[:, 0, :2], a[:, 2, :2] - a[:, 0, :2])) / 2
        score = np.abs(h - fit) / HEIGHT_TOL[lod] + 1.2 * (change & (area[where] > big))
        score[~(free & inside)] = 0
        if count >= limit or score.max() <= 1:
            break
        # the worst sample of each triangle, worst first, but none too close together
        order = np.argsort(-score, kind="stable")
        order = order[score[order] > 1]
        _, first = np.unique(where[order], return_index=True)
        added = []
        for k in order[np.sort(first)]:
            q = samples[k]
            if len(added) >= max(1, min((limit - count) // 2, count // 3)):
                break
            if all((q[0] - m[0]) ** 2 + (q[1] - m[1]) ** 2 > apart ** 2 for m in added):
                added.append((float(q[0]), float(q[1]), float(h[k])))
        near = np.array([np.min(np.hypot(p[:, 0] - m[0], p[:, 1] - m[1])) for m in added])
        fresh = [m for m, d in zip(added, near) if d > apart / 3]
        for m, d in zip(added, near):
            if d <= apart / 3:                  # too close to a corner there is already
                free[(sx == m[0]) & (sy == m[1])] = False
        points += fresh

    # colours, by what most of each triangle's samples are
    order = np.argsort(where, kind="stable")
    bounds = np.searchsorted(where[order], np.arange(count + 1))
    edges = {}
    for s, corners in enumerate(tri.simplices):
        q = p[corners].copy()
        q[:, 2] = quarter(q[:, 2])
        if np.cross(q[1, :2] - q[0, :2], q[2, :2] - q[0, :2]) < 0:
            corners, q = corners[::-1], q[::-1]
        if area[s] < 1:
            continue                            # corners in line on the tile's edge
        middle = q.mean(0)
        if host and shapely.contains_xy(host, middle[0], middle[1]):
            continue
        mine = kinds[order[bounds[s]:bounds[s + 1]]]
        if len(mine) == 0:
            r, c = round((middle[1] + region.half) / STEP), round((middle[0] + region.half) / STEP)
            mine = np.array([WATER if region.wet[r, c] else region.blurred[lod][r, c]])
        kind = int(np.bincount(mine).argmax())
        color = ground_color(kind, middle[2], shade(*q))
        mesh.faces.append(([mesh.vert(*v) for v in q], color, False))
        for u, v in zip(corners, np.roll(corners, -1)):
            edges[int(u), int(v)] = color

    missing = 0
    if host:
        n = len(edge)
        first = len(ring)
        missing = sum((first + (k + 1) % n, first + k) not in edges for k in range(n))
        mesh.faces.append(([mesh.vert(*points[first + k]) for k in range(n)], RAMPS["GRASS"] * 16 + 11, True))
        add_decals(mesh, lod)
    for k in range(len(ring)):
        m = (k + 1) % len(ring)
        color = edges.get((k, m))
        if color is None:
            missing += 1
            continue
        a, b = points[k], points[m]
        if a[2] == 0 and b[2] == 0:
            continue                            # sea level on both sides
        low = SKIRT[lod]
        mesh.faces.append(([mesh.vert(a[0], a[1], a[2] - low), mesh.vert(b[0], b[1], b[2] - low),
                            mesh.vert(*b), mesh.vert(*a)], color | FACE_SKIRT, False))
    if missing:
        raise SystemExit(f"tile {ix},{iy} level {lod}: {missing} edges are not in the triangles")
    return mesh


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


def add_decals(mesh, lod):
    def flat(corners, color):
        q = np.asarray(corners, float)
        if np.sum(q[:, 0] * np.roll(q[:, 1], -1) - np.roll(q[:, 0], -1) * q[:, 1]) < 0:
            q = q[::-1]
        mesh.decals.append(([mesh.vert(x, y, float(field.z(x, y))) for x, y in q], color, False))

    tar, white = RAMPS["TARMAC"] * 16, RAMPS["GREY"] * 16 + 14
    if lod == 0:
        for surface, shape in field.pavements:
            for part in convex_parts(shape):
                flat(part, tar + (12 if surface == 2 else 9))
    for number, (width, ends) in enumerate(field.runways):
        if lod == 2 and number:
            break
        (_, a, shift_a), (_, b, shift_b) = ends
        length = np.hypot(*(b - a))
        along = (b - a) / length
        across = np.array([along[1], -along[0]])

        def bar(s, d, long, wide, color):       # s along from a, d to the right of the centre line
            o = a + along * s + across * d
            flat([o, o + across * wide, o + across * wide + along * long, o + along * long], color)

        bar(0, -width / 2, length, width, tar + 6)
        if lod:
            continue
        for near in (shift_a + 6, length - shift_b - 36):
            for k in range(4):
                for d in (2.5 + k * 5, -5.5 - k * 5):
                    bar(near, d, 30, 3, white)
        for near in (shift_a + 400, length - shift_b - 450):
            for d in (6, -14):
                bar(near, d, 50, 8, white)
        s = shift_a + 90
        while s + 30 < length - shift_b - 80:
            bar(s, -0.5, 30, 1, white)
            s += 60


# ---- putting it together -----------------------------------------------------------------

region = field = None


def make_tile(at):
    ix, iy = at
    meshes = [tile_mesh(ix, iy, lod) for lod in range(LODS)]
    top = max(abs(v[2]) for m in meshes for v in m.verts) / 4
    packed = [m.pack() for m in meshes]
    radius = math.hypot(TILE / math.sqrt(2), top) + 1
    head = struct.pack(">4i", round(meshes[0].cx * 256), round(meshes[0].cy * 256), 0, math.ceil(radius * 256))
    outline = [[([(meshes[0].cx + mesh.verts[c][0] / 4, meshes[0].cy + mesh.verts[c][1] / 4) for c in corners], color)
                for corners, color, _ in mesh.faces + mesh.decals if not color & FACE_SKIRT]
               for mesh in meshes[:1]][0]
    return (head + b"".join(h for h, _ in packed), b"".join(b for _, b in packed),
            [(len(m.verts), len(m.faces), len(m.decals)) for m in meshes], outline)


def picture(path, polygons, x0, y0, metres, pixels):
    scale = pixels / metres
    image = Image.new("RGB", (pixels, pixels))
    draw = ImageDraw.Draw(image)
    for corners, color in polygons:
        q = [((x - x0) * scale, pixels - (y - y0) * scale) for x, y in corners]
        if max(c[0] for c in q) >= 0 and min(c[0] for c in q) <= pixels:
            draw.polygon(q, fill=rgb(color))
    image.save(path)


def main():
    global region, field
    args = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    args.add_argument("icao")
    args.add_argument("--cache", type=Path, default=ROOT / "cache")
    args.add_argument("--tiles", type=int, default=13, help="across; odd, so the airport is mid-tile")
    args.add_argument("--out", type=Path, required=True, help="the pack; pictures and credits go beside it")
    args = args.parse_args()
    if args.tiles % 2 == 0:
        raise SystemExit("--tiles must be odd")

    airport = read_airport(args.cache / "apt.dat.gz", args.icao)
    with open(args.cache / "runways.csv", encoding="utf-8") as f:
        now = [r for r in csv.DictReader(f) if r["airport_ident"] == args.icao and r["closed"] == "0"]
    main_ends = max(airport.runways, key=lambda r: math.dist(r[2][0][1:3], r[2][1][1:3]))[2]
    lat, lon = (sum(e[i] for e in main_ends) / 2 for i in (1, 2))
    crs = pyproj.CRS(f"+proj=tmerc +lat_0={lat} +lon_0={lon} +k=1 +x_0=0 +y_0=0 +ellps=WGS84")
    project = pyproj.Transformer.from_crs("EPSG:4326", crs, always_xy=True).transform
    surveyed = [(e, r, project(float(r[f"{e}_longitude_deg"]), float(r[f"{e}_latitude_deg"])),
                 float(r[f"{e}_elevation_ft"]) * 0.3048) for r in now for e in ("le", "he")]
    field = Field(airport, project, [(p, z) for _, _, p, z in surveyed])

    print(f"{args.icao}: centre {lat:.5f}, {lon:.5f}")
    geod = pyproj.Geod(ellps="WGS84")
    names, bad = {}, 0
    for (_, two), (_, _, raw) in zip(field.runways, sorted(airport.runways, key=lambda r: -math.dist(r[2][0][1:3], r[2][1][1:3]))):
        for (old, at, shift), (_, other, _) in zip(two, two[::-1]):
            e, r, p, z = min(surveyed, key=lambda s: math.dist(s[2], at))
            # OurAirports has some ends where the tarmac starts, some at a displaced threshold
            threshold = at + (other - at) * shift / math.dist(at, other)
            off, what = min((math.dist(p, at), "end"), (math.dist(p, threshold), f"threshold ({shift:.0f} m in)"))
            dz = abs(float(field.z(*p)) - z)
            names[old] = r[f"{e}_ident"]
            print(f"  runway {old} is now {names[old]}: {off:.0f} m between FlightGear's {what} and OurAirports, "
                  f"height {field.z(*p):.1f} m, surveyed {z:.1f} m")
            bad += off > 25 or dz > 2
        real = geod.inv(raw[0][2], raw[0][1], raw[1][2], raw[1][1])[2]
        ours = math.dist(two[0][1], two[1][1])
        listed = float(r["length_ft"]) * 0.3048
        print(f"    length {ours:.1f} m here, {real:.1f} m on the globe, {listed:.0f} m in OurAirports")
        bad += abs(ours - real) > 1 or abs(ours - listed) > 100
    if bad:
        raise SystemExit("the runways do not agree with the source data")

    region = Region(crs, args.tiles, args.cache)
    at = np.array([p for _, _, p, _ in surveyed])
    print("  ground at the runway ends in the elevation data:",
          ", ".join(f"{v:.1f} m" for v in region.at(region.height, at[:, 0], at[:, 1])))

    todo = [(x, y) for y in range(args.tiles) for x in range(args.tiles)]
    with ProcessPoolExecutor(mp_context=multiprocessing.get_context("fork")) as pool:
        tiles = list(pool.map(make_tile, todo, chunksize=4))

    width, ends = field.runways[0]
    first, other = sorted(ends, key=lambda e: names[e[0]])
    d = (other[1] - first[1]) / math.dist(other[1], first[1])
    start = first[1] + d * (first[2] + 60)
    heading = round(math.atan2(d[0], d[1]) / (2 * math.pi) * 65536) & 0xffff
    args.out.parent.mkdir(parents=True, exist_ok=True)
    with open(args.out, "wb") as out:
        out.write(struct.pack(">4s2i", b"AFSW", 1, len(tiles)))
        out.write(struct.pack(">4i", *(round(v * 256) for v in (*start, field.z(*start) + 2)), heading))
        out.write(struct.pack(f">{LODS}i", *(r * 256 for r in RANGE)))
        for head, _, _, _ in tiles:
            out.write(head)
        for _, body, _, _ in tiles:
            out.write(body)
    counts = np.array([t[2] for t in tiles])
    for l in range(LODS):
        print(f"  level {l}: {counts[:, l, 1].mean():.0f} faces a tile, at most {counts[:, l, 1].max()}; "
              f"{counts[:, l, 0].mean():.0f} vertices")
    print(f"  {args.out}: {args.out.stat().st_size / 1e6:.1f} MB, start {names[first[0]]}, heading {heading * 360 / 65536:.1f}")
    polygons = [p for t in tiles for p in t[3]]
    picture(args.out.with_suffix(".map.png"), polygons, -region.half, -region.half, region.half * 2, 1300)
    picture(args.out.with_suffix(".airport.png"), polygons, -2500, -2500, 5000, 1300)
    args.out.with_suffix(".credits.txt").write_text(CREDITS)


CREDITS = """This scenery was made by AmiFS's tools/make_world.py from:

Copernicus DEM GLO-30: (c) DLR e.V. 2010-2014 and (c) Airbus Defence and Space GmbH 2014-2018,
provided under COPERNICUS by the European Union and ESA; all rights reserved.
Read from https://registry.opendata.aws/copernicus-dem

ESA WorldCover 2021 (CC BY 4.0): (c) ESA WorldCover project 2021 / Contains modified Copernicus
Sentinel data (2021) processed by ESA WorldCover consortium. doi:10.5281/zenodo.7254221

Airport layout: FlightGear's apt.dat, (c) 2013 Robin A. Peel and the FlightGear team, GPL v2 or later.

Runway names and elevations: OurAirports (public domain), https://ourairports.com/data/

The data has been simplified and changed. It is not for real navigation.
"""

if __name__ == "__main__":
    main()
