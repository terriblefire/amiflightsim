#!/usr/bin/env python3.11
"""Make a scenery pack from public data: elevation (Copernicus), land cover (ESA WorldCover)
and airports (FlightGear's apt.dat, OurAirports, OpenStreetMap). See make_world.py --help.

Everything is on a flat metre grid (transverse Mercator, centred on the main runway of the first
airport, which is in the middle of a tile), x east and y north, cut into 8 km tiles. There are none
for open sea. The file format is in src/core/world.c."""
import argparse
import contextlib
import csv
import json
import io
import math
import multiprocessing
import struct
import sys
import tempfile
import time
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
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
from airfield import SHOULDER, airport_objects, read_buildings, read_holds, runway_starts, shoulder_sides  # noqa: E402
from approach import Ground, read_approaches  # noqa: E402
from apt import flat_map, ours, read_airports  # noqa: E402
from nav import FOOT, GLOBE, read_airfields, read_stations  # noqa: E402
import airspace  # noqa: E402
import visual  # noqa: E402
import procedures  # noqa: E402
from routes import pack as pack_routes  # noqa: E402
from mesh import FACE_SKIRT, LODS, RAMPS, Mesh, quarter, rgb, shade  # noqa: E402

ROOT = Path(__file__).parent.parent
TILE = 8000                     # metres
STEP = 40                       # of the elevation and land cover grids
N = TILE // STEP                # steps across a tile
RANGE = (5500, 12000, 24000, 64000)     # metres at which each level gives way to the next
HEIGHT_TOL = (8, 22, 55, 130)           # metres of error allowed, by level
FACES = (400, 160, 50, 16)              # most triangles in a tile, by level
COAST_TOL = (30, 90, 250, 700)          # metres the coast may move
COAST_SEG = (350, 700, 1500, 3000)      # longest piece of coast
LAKE_KM2 = (0.06, 0.3, 1.5, 6.0)        # smallest water kept
COVER_BLUR = (200, 400, 800, 1600)      # land cover patches smaller than this merge
SKIRT = (25, 60, 130, 250)              # how far skirts hang down
VERSION, NAV_VERSION = 14, 15           # as in src/core/world.c
PICTURES = ("EGPK", "EGPF", "EGLL", "EGCC")    # airports to make one of, to look at
MAP_CELL = 160                          # metres, of the picture for the moving map
COUNTRY_CELL = 1600                     # the same for all of the country
MAP_COLORS = (RAMPS["WATER"] * 16 + 9, RAMPS["GRASS"] * 16 + 1, RAMPS["MOOR"] * 16 + 6, 0)
COUNTRY = "uk"                          # its name in the files, and in data/
WATER = 80                              # WorldCover class

# WorldCover class -> palette ramp
RAMP_OF = {10: "FOREST", 20: "MOOR", 30: "GRASS", 40: "CROP", 50: "TOWN", 60: "SAND",
           70: "GREY", 80: "WATER", 90: "MOOR", 95: "FOREST", 100: "MOOR"}


# ---- source data ---------------------------------------------------------------------

# land that is not the UK's: the south of the Republic of Ireland, which cannot be seen from it, the Channel
# Islands and France. West, south, east, north
LEFT_OUT = [(-12, 51.2, -5.8, 53.4), (-5, 48, 3, 50.05), (1.15, 50, 3, 50.8), (1.45, 50, 3, 51.05)]
# The parts of the country, each a pack of its own: what a player has not got is open sea. The first is where flights start.
# A tile belongs to the first whose outline has its middle in it; the last has the rest. Longitude, latitude: the borders on
# land are near enough for tiles of 8 km.
PARTS = [
    ("scotland", [(-20, 57), (-8, 55.5), (-6.3, 55.42), (-5.95, 55.25), (-5.75, 55.2), (-5.4, 54.7), (-5.2, 54.5), (-4.6, 54.5),
                  (-3.6, 54.88), (-3.05, 54.99), (-2.8, 55.13), (-2.69, 55.17), (-2.62, 55.27), (-2.48, 55.35), (-2.15, 55.48),
                  (-2.24, 55.64), (-2.03, 55.81), (3, 55.81), (3, 63), (-20, 63)]),
    ("ireland", [(-20, 57), (-8, 55.5), (-6.3, 55.42), (-5.95, 55.25), (-5.75, 55.2), (-5.4, 54.7), (-5.2, 54.5), (-5.2, 54),
                 (-5.6, 52.5), (-5.9, 51.2), (-20, 51.2)]),
    ("england-wales", None),            # and the Isle of Man
]
PACK = 13                               # tiles across each of the files of a part: with the first airport's tile in the middle of one
BLUR_ROWS = 400                         # at once: each takes 16 bytes a point
STRIP = 8                               # tiles: the grids are made in bands so high, side by side


def left_out(lon, lat):
    return any(w < lon < e and s < lat < n for w, s, e, n in LEFT_OUT)


def part_of(x, y):
    """The number of the part of the country that a place on the map is in."""
    here = shapely.Point(region.lonlat(x, y))
    return next(n for n, (_, outline) in enumerate(PARTS) if not outline or shapely.Polygon(outline).contains(here))


def in_parallel(job, todo, chunksize=1, most=None):
    with ProcessPoolExecutor(most, mp_context=multiprocessing.get_context("fork")) as pool:
        return list(pool.map(job, todo, chunksize=chunksize))


def on_disk(dtype):
    """A grid for the whole region, all 0. In a file without a name, which those we fork can write to as well: in memory they
    would take 10 GB together, and the machines that build this have 16."""
    return np.memmap(tempfile.TemporaryFile(), dtype, shape=region.shape)


def strips_of(grid):
    """Its rows by and by. The country's grids have 650 million points, and NumPy makes numbers of 8 bytes of whatever it looks up
    or counts: not of all of them at once."""
    return [slice(k, k + STRIP * N) for k in range(0, len(grid), STRIP * N)]


def look_up(table, index):
    out = on_disk(table.dtype)
    for rows in strips_of(index):
        out[rows] = table[index[rows]]
    return out


def read_strip(k):
    """A band of the height and land cover grids, south first: into the region's."""
    r0, r1 = k * STRIP * N, min((k + 1) * STRIP * N, region.shape[0])
    west, south = region.west - STEP / 2, region.south + r0 * STEP - STEP / 2       # grid points are pixel centres
    east, north = west + region.shape[1] * STEP, south + (r1 - r0) * STEP
    for paths, how, grid in ((region.dem, rasterio.warp.Resampling.bilinear, region.height),
                             (region.land, rasterio.warp.Resampling.mode, region.cover)):
        band = grid[r0:r1]
        # in parts, as the sources' own north is not everywhere up
        for c0 in range(0, region.shape[1], STRIP * N):
            c1 = min(c0 + STRIP * N, region.shape[1])
            box = (west + c0 * STEP, south, west + c1 * STEP, north)
            sources = [rasterio.open(p) for p in paths]
            lonlat = rasterio.warp.transform_bounds(region.crs, sources[0].crs, *box)
            near = [q for q in sources if q.bounds.left < lonlat[2] and q.bounds.right > lonlat[0]
                    and q.bounds.bottom < lonlat[3] and q.bounds.top > lonlat[1]]
            if near:
                data, src = rasterio.merge.merge(near, bounds=lonlat)
                part = np.zeros((r1 - r0, c1 - c0), grid.dtype)
                rasterio.warp.reproject(data[0], part, src_transform=src, src_crs=sources[0].crs, dst_crs=region.crs,
                                        dst_transform=rasterio.transform.from_origin(box[0], north, STEP, STEP), resampling=how)
                band[:, c0:c1] = part[::-1]


def blur_strip(at):
    """The commonest kind of land around each point."""
    lod, r0 = at
    cells = max(3, round(COVER_BLUR[lod] / STEP) | 1)
    r1 = min(r0 + BLUR_ROWS, region.shape[0])
    low = max(0, r0 - cells)
    part = region.cover[low:r1 + cells]
    best, out = np.zeros(part.shape, np.float32) - 1, np.zeros(part.shape, np.uint8)
    for kind in (k for k in RAMP_OF if k != WATER):
        share = ndimage.uniform_filter((part == kind).astype(np.float32), cells)
        more = share > best
        out[more] = kind
        np.maximum(best, share, out=best)
    region.blurred[lod][r0:r1] = out[r0 - low:r1 - low]


def water_outline(lod):
    """The shores, as short lines, for the whole region at once: tiles must agree on them."""
    corner = rasterio.transform.Affine(STEP, 0, region.west - STEP / 2, 0, STEP, region.south - STEP / 2)
    mask = (region.kept > lod).astype(np.uint8)
    pieces = []
    for shape, v in rasterio.features.shapes(mask, mask=mask == 1, transform=corner):
        for ring in shape["coordinates"] if v == 1 else ():
            # a corner-cutting average first, to lose the steps of the grid
            c = np.asarray(ring)
            line = shapely.LineString(np.vstack([(c[:-1] + c[1:]) / 2, (c[0] + c[1]) / 2])).simplify(COAST_TOL[lod])
            if line.length > 4 * COAST_TOL[lod]:
                c = shapely.get_coordinates(shapely.segmentize(line, COAST_SEG[lod]))
                pieces += [c[i:i + 9] for i in range(0, len(c) - 1, 8)]
    return pieces


class Region:
    """The grids for the whole area. Row 0 is the south edge, column 0 the west."""

    def __init__(self, crs, cache, reach):
        """reach: tiles each way from the middle one; None = all of the land there is data for."""
        self.crs = crs
        self.project = pyproj.Transformer.from_crs("EPSG:4326", crs, always_xy=True).transform     # made before we fork: PROJ cannot after
        self.lonlat = pyproj.Transformer.from_crs(crs, "EPSG:4326", always_xy=True).transform
        self.dem = sorted(cache.glob("Copernicus_DSM_COG_10_*_DEM.tif"))
        self.land = sorted(cache.glob("ESA_WorldCover_10m_2021_v200_*_Map.tif"))
        if not self.dem or not self.land:
            raise SystemExit("elevation or land cover data is missing from " + str(cache))
        if reach is None:
            boxes = np.array([rasterio.warp.transform_bounds("EPSG:4326", crs, *rasterio.open(p).bounds) for p in self.dem])
            low, high = np.floor(boxes[:, :2].min(0) / TILE + 0.5), np.ceil(boxes[:, 2:].max(0) / TILE + 0.5)
        else:
            low, high = np.array([-reach, -reach]), np.array([reach + 1, reach + 1])
        self.west, self.south = ((low - 0.5) * TILE).tolist()
        self.across, self.up = (int(v) for v in high - low)
        self.shape = (self.up * N + 1, self.across * N + 1)

    def fill(self):
        """Read it all; `region` must be this one."""
        strips = range(math.ceil(self.shape[0] / (STRIP * N)))
        self.height, self.cover = on_disk(np.float32), on_disk(np.uint8)
        with ThreadPoolExecutor(4) as pool:                 # GDAL does not bear being forked on a Mac
            list(pool.map(read_strip, strips))
        self.level_water()
        self.blurred = [on_disk(np.uint8) for _ in range(LODS)]
        in_parallel(blur_strip, [(l, r) for l in range(LODS) for r in range(0, self.shape[0], BLUR_ROWS)])
        self.water = []
        for pieces in in_parallel(water_outline, range(LODS), most=2):
            lines = np.array([shapely.LineString(p) for p in pieces])
            tree = shapely.STRtree(lines)
            tree.query(shapely.Point(0, 0))     # it is only made now: before it is shared
            self.water.append((lines, tree))

    def box(self):
        return shapely.box(self.west, self.south, self.west + self.across * TILE, self.south + self.up * TILE)

    def inside(self, x, y):
        """Is it land we have, or the sea near it?"""
        lon, lat = self.lonlat(x, y)
        return self.west < x < self.west + self.across * TILE and self.south < y < self.south + self.up * TILE and not left_out(lon, lat)

    def shores(self, lod, shape):
        """The corners of the shores within a shape, and where they cross its edge."""
        lines, tree = self.water[lod]
        return shapely.get_coordinates(shapely.intersection(lines[np.sort(tree.query(shape))], shape))

    def level_water(self):
        """Flatten lakes, and put the sea at 0."""
        self.wet = wet = on_disk(bool)
        for rows in strips_of(wet):
            wet[rows] = (self.cover[rows] == WATER) | (self.cover[rows] == 0)
        label = on_disk(np.int32)
        count = ndimage.label(wet, output=label)
        cells = sum(np.bincount(label[rows].ravel(), minlength=count + 1) for rows in strips_of(label))
        cells[0] = 0
        area = cells * (STEP * STEP / 1e6)
        level = np.zeros(count + 1, np.float32)
        inland = (area > 0) & (area < 1000)                 # the largest is the sea, which needs no looking at
        at = look_up(inland, label)
        which, high = label[at], self.height[at]
        order = np.lexsort((high, which))
        which, high = which[order], high[order]
        ids, first, n = np.unique(which, return_index=True, return_counts=True)
        level[ids] = (high[first + (n - 1) // 2] + high[first + n // 2]) / 2
        level[(area > 10) & (level < 3)] = 0
        self.kept = look_up(sum((area >= least).astype(np.uint8) for least in LAKE_KM2), label)     # at how many levels it is shown
        np.maximum(self.height, 1, out=self.height)
        for rows in strips_of(wet):
            self.height[rows][wet[rows]] = level[label[rows][wet[rows]]]

    def at(self, grid, x, y):
        """Bilinear."""
        return ndimage.map_coordinates(grid, [(np.asarray(y, float) - self.south) / STEP,
                                              (np.asarray(x, float) - self.west) / STEP], order=1, mode="nearest")

    def cell(self, x, y):
        return (np.clip(np.round((np.asarray(y) - self.south) / STEP).astype(int), 1, self.shape[0] - 2),
                np.clip(np.round((np.asarray(x) - self.west) / STEP).astype(int), 1, self.shape[1] - 2))

    def moving_map(self):
        """Numbers in MAP_COLORS: water, built-up areas, and the rest dark. Row 0 is the south."""
        step = MAP_CELL // STEP
        rows, columns = (n // step for n in self.shape)
        wet = self.wet[:-1, :-1].reshape(rows, step, columns, step).sum((1, 3), dtype=np.uint8) > step * step // 2
        town = self.blurred[0][step // 2:-1:step, step // 2:-1:step] == 50
        return np.where(wet, 0, np.where(town, 2, 1)).astype(np.uint8)

    def shore_height(self, x, y):
        r, c = self.cell(x, y)
        return np.min([self.height[r + i, c + j] for i in (-1, 0, 1) for j in (-1, 0, 1)], axis=0)


# ---- the airport ---------------------------------------------------------------------

KNOWN = ("longitude_deg", "latitude_deg", "elevation_ft")


def read_ends(path, icao, project):
    """Where one can land, as OurAirports has it: [(name, threshold, metres high, runway's length)].
    Its heights are to the foot. NATS's would do too, but this file is to be free of NATS's data."""
    out = []
    with open(path, encoding="utf-8", newline="") as f:
        for r in csv.DictReader(f):
            if r["airport_ident"] != icao or r["closed"] == "1" or not all(r[f"{e}_{k}"] for e in ("le", "he") for k in KNOWN):
                continue
            le, he = (np.array(project(float(r[f"{e}_longitude_deg"]), float(r[f"{e}_latitude_deg"]))) for e in ("le", "he"))
            for e, at, other in (("le", le, he), ("he", he, le)):
                shift = float(r[f"{e}_displaced_threshold_ft"] or 0) * FOOT
                out.append((r[f"{e}_ident"], at + (other - at) * shift / math.dist(at, other),
                            float(r[f"{e}_elevation_ft"]) * FOOT, float(r["length_ft"] or 0) * FOOT))
    return out


def near_airport(elements, airport):
    """What OpenStreetMap has within some 5 km."""
    lat, lon = airport.runways[0][2][0][1:3]

    def close(e):
        p = e["geometry"][0] if "geometry" in e else e
        return abs(p["lat"] - lat) < 0.045 and abs(p["lon"] - lon) < 0.08

    return [e for e in elements if close(e)]


def read_field(job):
    """An airport with everything on it, checked against a second source. strict: it has to agree."""
    cache, airport, strict = job
    said = io.StringIO()
    with contextlib.redirect_stdout(said):
        field = make_field(cache, airport, strict)
    return field, said.getvalue()


def make_field(cache, airport, strict):
    icao, project = airport.icao, region.project
    surveyed = read_ends(cache / "runways.csv", icao, project)
    own = cache / f"{icao}.osm.json"        # with the buildings around it too
    elements = json.loads((own if own.exists() else cache / "uk.osm.json").read_text(encoding="utf-8"))["elements"]
    elements = elements if own.exists() else near_airport(elements, airport)
    buildings, tower = read_buildings(elements, project)
    field = Field(airport, project, [(p, z) for _, p, z, _ in surveyed], buildings)

    print(f"{icao}:")
    names, bad = {}, 0
    for (_, two), (_, _, raw) in zip(field.runways, sorted(airport.runways, key=lambda r: -math.dist(r[2][0][1:3], r[2][1][1:3]))):
        listed = 0
        for (old, at, shift), (_, other, _) in zip(two, two[::-1]):
            names[old] = old
            if not surveyed:
                continue
            name, p, z, listed = min(surveyed, key=lambda s: math.dist(s[1], at + (other - at) * shift / math.dist(at, other)))
            off = math.dist(p, at + (other - at) * shift / math.dist(at, other))
            dz = abs(float(field.z(*p)) - z)
            if off > 150:                       # it is another
                bad += 1
                continue
            names[old] = name
            print(f"  runway {old} is now {names[old]}: {off:.1f} m between FlightGear's threshold and OurAirports', "
                  f"height {field.z(*p):.1f} m, surveyed {z:.1f} m")
            bad += off > 25 or dz > 2
        real = GLOBE.inv(raw[0][2], raw[0][1], raw[1][2], raw[1][1])[2]
        ours = math.dist(two[0][1], two[1][1])
        print(f"    length {ours:.1f} m here, {real:.1f} m on the globe, {listed:.0f} m by OurAirports")
        bad += abs(ours - real) > 1 or abs(ours - listed) > 100
    if bad and strict:
        raise SystemExit("the runways do not agree with the source data")
    if bad or not surveyed:
        print("  not all of it could be checked against OurAirports")
    field.icao, field.names, field.surveys, field.checked = icao, names, [p for _, p, _, _ in surveyed], not bad and bool(surveyed)
    field.holds = read_holds(elements, project, field)
    field.starts = field.holds + runway_starts(field)
    field.extras = [pack_object(*o) for o in airport_objects(airport, field, names, buildings, tower, project)]
    return field


class Field:
    """The airport, laid on one sloping plane."""

    def __init__(self, airport, project, ends, buildings):
        self.runways = []
        for width, _surface, two in airport.runways:
            self.runways.append((width, [(name, np.array(project(lon, lat)), displaced)
                                         for name, lat, lon, displaced in two]))
        self.shoulders = airport.shoulders
        self.soft = {end[0]: surface for _, surface, two in airport.runways for end in two if surface not in (1, 2)}
        self.runways.sort(key=lambda r: -np.hypot(*(r[1][0][1] - r[1][1][1])))
        self.pavements = []
        for surface, _name, rings in airport.pavements:
            flat = [[project(lon, lat) for lat, lon in ring] for ring in rings]
            if len(flat[0]) < 3:
                continue
            shape = shapely.make_valid(shapely.Polygon(flat[0], [r for r in flat[1:] if len(r) > 2])).simplify(6)
            for width, two in self.runways: # across the shoulder too, or a crack shows from afar
                if two[0][0] in self.shoulders:
                    line, wide = shapely.LineString([e[1] for e in two]), width * SHOULDER
                    side = line.buffer(width / 2 + wide, cap_style="flat").difference(line.buffer(width / 2 - 1, cap_style="flat"))
                    shape = shape.union(shape.buffer(wide + 1, join_style="mitre").intersection(side))
            self.pavements.append((surface, shape))
        paved = shapely.union_all([p for _, p in self.pavements]
                                  + [shapely.LineString([e[1] for e in r]).buffer(w / 2) for w, r in self.runways])
        # a hangar further off is of the next airfield
        outline = shapely.union_all([paved] + [b.shape for b in buildings if b.on_airfield and b.shape.distance(paved) < 250])
        hull = shapely.segmentize(outline.convex_hull.simplify(40).buffer(70, join_style="mitre"), 250)
        self.hull = shapely.Polygon(np.round(np.asarray(hull.exterior.coords) * 4) / 4)
        # the plane through the surveyed runway ends, as nearly as it goes; without them, as the elevation data has them
        if not ends:
            found = [e[1] for _, r in self.runways for e in r]
            ends = [(p, float(region.at(region.height, *p[:, None])[0])) for p in found]
        at = np.array([p for p, _ in ends])
        self.surveyed = np.array([z for _, z in ends])
        self.middle = at.mean(0)                # from there, so that with a single runway it is level across it
        self.plane = np.linalg.lstsq(at - self.middle, self.surveyed - self.surveyed.mean(), rcond=1e-3)[0]
        self.misfit = np.abs(self.z(at[:, 0], at[:, 1]) - self.surveyed)

    def z(self, x, y):
        return self.plane[0] * (np.asarray(x) - self.middle[0]) + self.plane[1] * (np.asarray(y) - self.middle[1]) + self.surveyed.mean()

    def tiles(self):
        """The numbers (east, north) of those it is on."""
        x0, y0, x1, y1 = self.hull.bounds
        return [(i, j) for j in range(int((y0 - region.south) // TILE), int((y1 - region.south) // TILE) + 1)
                for i in range(int((x0 - region.west) // TILE), int((x1 - region.west) // TILE) + 1)]

    def by_tile(self, shape):
        """A shape cut at the edges of the tiles, as polygons."""
        parts = [p for t in self.tiles() for p in shapely.get_parts(shape.intersection(tile_box(*t)))]
        return [p for p in parts if p.geom_type == "Polygon" and p.area > 1]


# ---- tiles -----------------------------------------------------------------------------

def ground_color(kind, height, light):
    ramp = RAMP_OF[kind]
    if ramp == "WATER":
        return RAMPS["WATER"] * 16 + 9
    if ramp == "GRASS" and height > 280:
        ramp = "MOOR"                           # hill grass
    return RAMPS[ramp] * 16 + light


def tile_box(ix, iy):
    x0, y0 = region.west + ix * TILE, region.south + iy * TILE
    return shapely.box(x0, y0, x0 + TILE, y0 + TILE)


@lru_cache(maxsize=None)
def border(axis, line, start, lod):
    """The points on one side of a tile, for both of its neighbours: axis 0 runs east along
    y = line, axis 1 north along x = line. Returns positions and heights, corners included."""
    t = np.arange(N + 1) * STEP + start

    def xy(s):
        s = np.asarray(s, float)
        return (s, np.full(s.shape, line)) if axis == 0 else (np.full(s.shape, line), s)

    h = region.at(region.height, *xy(t))
    ix, iy = (round((v - o) / TILE) for v, o in zip(xy(float(start)), (region.west, region.south)))
    beside = {f.icao: f for at in ((ix, iy), (ix - axis, iy - 1 + axis)) for f in fields_on.get(at, ())} if lod < 3 else {}
    ends = [xy(float(start)), xy(float(start + TILE))]
    side = shapely.LineString([(float(a), float(b)) for a, b in ends])
    hits = region.shores(lod, side)
    flat = []                                   # where it goes over an airfield
    for f in beside.values():
        cut = shapely.get_coordinates(f.hull.intersection(side))
        if len(cut) == 2 and abs(cut[1, axis] - cut[0, axis]) > 1:
            a, b = sorted(quarter(cut[:, axis]).tolist())
            a, b = (next((e for e in (float(start), float(start + TILE)) if abs(e - v) < 2), v) for v in (a, b))
            flat.append((a, b, f))
            over = (t >= a) & (t <= b)
            h[over] = f.z(*xy(t[over]))
    marks = {float(start): h[0], float(start + TILE): h[-1]}
    for a, b, f in flat:
        marks.update({v: float(f.z(*xy(v))) for v in (a, b)})
    for s in sorted(set(quarter(hits[:, axis]).tolist())) if len(hits) else []:
        if min(abs(s - m) for m in marks) > COAST_TOL[lod] and not any(a < s < b for a, b, _ in flat):
            marks[s] = float(region.shore_height(*xy(s)))
    while True:                                 # add the worst point until none is bad
        s = np.array(sorted(marks))
        error = np.abs(h - np.interp(t, s, [marks[k] for k in s]))
        error[np.min(np.abs(t[:, None] - s[None]), axis=1) < 2 * STEP] = 0
        worst = int(np.argmax(error))
        if error[worst] <= HEIGHT_TOL[lod]:
            return s, np.array([marks[k] for k in s])
        marks[float(t[worst])] = h[worst]


def ring_of(host, ring, points):
    """The numbers of the corners of the part of an airfield that is on a tile, anticlockwise; those that
    are not on the tile's edge are new points."""
    piece, field = host
    out = []
    for x, y in np.asarray(shapely.orient_polygons(piece).exterior.coords)[:-1].tolist():
        n, away = min(((n, math.dist(p[:2], (x, y))) for n, p in enumerate(points[:ring])), key=lambda p: p[1])
        if away > 2:
            x, y = quarter((x, y)).tolist()
            n = len(points)
            points.append((x, y, float(field.z(x, y))))
        if n not in out:
            out.append(n)
    return out


def broken_edges(tri, edges_of, hosts, ring):
    """The airfields' edges that are not in the triangles: [((its corners, which), host)], last first."""
    sides = {tuple(sorted((int(t[a]), int(t[b])))) for t in tri.simplices for a, b in ((0, 1), (1, 2), (2, 0))}
    out = []
    for numbers, host in zip(edges_of, hosts):
        for k in reversed(range(len(numbers))):
            u, v = numbers[k], numbers[(k + 1) % len(numbers)]
            if tuple(sorted((u, v))) not in sides and not (u < ring and v < ring):
                out.append(((numbers, k), host))
    return out


def tile_mesh(ix, iy, lod):
    x0, y0 = region.west + ix * TILE, region.south + iy * TILE
    cx, cy = x0 + TILE / 2, y0 + TILE / 2
    mesh = Mesh(cx, cy)
    box = tile_box(ix, iy)
    hosts = [(f.hull.intersection(box), f) for f in fields_on.get((ix, iy), ())] if lod < 3 else []
    hosts = [h for h in hosts if h[0].area > 100]

    # fixed points: the borders, then the airfields' edges, then the shores
    south, north = border(0, y0, x0, lod), border(0, y0 + TILE, x0, lod)
    west, east = border(1, x0, y0, lod), border(1, x0 + TILE, y0, lod)
    ring = ([(s, y0, z) for s, z in zip(*south)][:-1] + [(x0 + TILE, s, z) for s, z in zip(*east)][:-1]
            + [(s, y0 + TILE, z) for s, z in zip(*north)][:0:-1] + [(x0, s, z) for s, z in zip(*west)][:0:-1])
    points = list(ring)
    edges_of = [ring_of(h, len(ring), points) for h in hosts]
    inner = box.buffer(-COAST_TOL[lod] * 1.5)
    keep_off = shapely.union_all([p for p, _ in hosts]).buffer(120) if hosts else None
    shore = region.shores(lod, inner)
    if len(shore):
        shore = np.unique(quarter(shore), axis=0)
        z = region.shore_height(shore[:, 0], shore[:, 1])
        ok = shapely.contains_xy(inner, shore[:, 0], shore[:, 1])
        if hosts:
            ok &= ~shapely.contains_xy(keep_off, shore[:, 0], shore[:, 1])
        points += [(x, y, h) for (x, y), h, o in zip(shore.tolist(), z.tolist(), ok) if o]

    # the samples the triangles are fitted to
    stride = (1, 1, 2, 4)[lod]
    r0, c0 = iy * N, ix * N
    window = (slice(r0, r0 + N + 1, stride), slice(c0, c0 + N + 1, stride))
    h = region.height[window].ravel()
    wet = (region.kept[window] > lod).ravel()
    square = region.blurred[lod][window]
    kinds = np.where(wet, WATER, square.ravel())
    change = (ndimage.maximum_filter(square, 3) != ndimage.minimum_filter(square, 3)).ravel() & ~wet
    gy, gx = np.mgrid[0:N + 1:stride, 0:N + 1:stride]
    sx, sy = gx.ravel() * STEP + x0, gy.ravel() * STEP + y0
    samples = np.column_stack([sx, sy])
    free = shapely.contains_xy(box.buffer(-3 * STEP * stride), sx, sy) & ~wet
    if hosts:
        free &= ~shapely.contains_xy(keep_off, sx, sy)
    limit = FACES[lod] * (3 if hosts and lod == 0 else 1)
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
            split = broken_edges(tri, edges_of, hosts, len(ring))
            if not split:
                break
            for (numbers, k), (_, field) in split:      # an airfield's edge must be the triangles' too: halve it
                u, v = points[numbers[k]], points[numbers[(k + 1) % len(numbers)]]
                x, y = quarter(((u[0] + v[0]) / 2, (u[1] + v[1]) / 2)).tolist()
                numbers.insert(k + 1, len(points))
                points.append((x, y, float(field.z(x, y))))
            continue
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
        if any(shapely.contains_xy(p, middle[0], middle[1]) for p, _ in hosts):
            continue
        mine = kinds[order[bounds[s]:bounds[s + 1]]]
        if len(mine) == 0:
            r, c = region.cell(middle[0], middle[1])
            mine = np.array([WATER if region.wet[r, c] else region.blurred[lod][r, c]])
        kind = int(np.bincount(mine).argmax())
        color = ground_color(kind, middle[2], shade(*q))
        mesh.faces.append(([mesh.vert(*v) for v in q], color, False))
        for u, v in zip(corners, np.roll(corners, -1)):
            edges[int(u), int(v)] = color

    missing = 0
    grass = RAMPS["GRASS"] * 16 + 11
    for numbers, (piece, field) in zip(edges_of, hosts):
        for u, v in zip(numbers, numbers[1:] + numbers[:1]):
            if v == (u + 1) % len(ring) and u < len(ring):
                edges[u, v] = grass                 # on the edge of the tile
            else:
                missing += (v, u) not in edges
        mesh.faces.append(([mesh.vert(*points[n]) for n in numbers], grass, True))
        first = len(mesh.decals)
        add_decals(mesh, lod, field, box)
        mesh.hosts[len(mesh.faces) - 1] = first, len(mesh.decals) - first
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


def add_decals(mesh, lod, field, box):
    def flat(corners, color):
        cut = shapely.Polygon(corners).intersection(box)
        if cut.geom_type != "Polygon" or cut.area < 1:
            return
        q = np.asarray(cut.exterior.coords)[:-1]
        if np.sum(q[:, 0] * np.roll(q[:, 1], -1) - np.roll(q[:, 0], -1) * q[:, 1]) < 0:
            q = q[::-1]
        mesh.decals.append(([mesh.vert(x, y, float(field.z(x, y))) for x, y in q], color, False))

    tar = RAMPS["TARMAC"] * 16
    soft = {3: RAMPS["GRASS"] * 16 + 14}
    for number, (width, ends) in enumerate(field.runways):
        if lod == 2 and number:
            break
        (_, a, _), (_, b, _) = ends
        length = np.hypot(*(b - a))
        along = (b - a) / length
        across = np.array([along[1], -along[0]])

        def bar(s, d, long, wide, color):       # s along from a, d to the right of the centre line
            o = a + along * s + across * d
            flat([o, o + across * wide, o + across * wide + along * long, o + along * long], color)

        surface = field.soft.get(ends[0][0])
        bar(0, -width / 2, length, width, soft.get(surface, RAMPS["SAND"] * 16 + 9) if surface else tar + 6)
        if lod < 2 and ends[0][0] in field.shoulders:
            for side in shoulder_sides(width):
                bar(0, side, length, width * SHOULDER, tar + 9)


# ---- putting it together -----------------------------------------------------------------

ALL = set()                             # airports
region = None
fields_on = {}                          # {number of a tile, east and north: the airports on it}


def make_tile(at):
    return pack_object([tile_mesh(*at, lod) for lod in range(LODS)], 0)


def pack_object(meshes, detail):
    radius = max((math.hypot(*v) / m.per_metre for m in meshes for v in m.verts), default=0) + 1
    packed = [m.pack() for m in meshes]
    head = struct.pack(">5i", round(meshes[0].cx * 256), round(meshes[0].cy * 256), 0, math.ceil(radius * 256), detail)
    outline = [[([(mesh.cx + mesh.verts[c][0] / mesh.per_metre, mesh.cy + mesh.verts[c][1] / mesh.per_metre) for c in corners], color)
                for corners, color, _ in mesh.faces + mesh.decals if not color & FACE_SKIRT and len(corners) > 2]
               for mesh in meshes[:1]][0]
    return (head, packed,
            [(len(m.verts), len(m.faces), len(m.decals)) for m in meshes], outline)


def choose_airports(cache, everywhere):
    """Those in the UK that have a layout: [Airport]."""
    is_ours = ours(cache / "airports.csv")
    box = region.box().buffer(-2000)
    out = []
    for a in read_airports(cache / "apt.dat.gz", lambda icao: len(icao) <= 4 and (icao in everywhere or everywhere is ALL and is_ours(icao))):
        ends = [region.project(e[2], e[1]) for r in a.runways for e in r[2]]
        if ends and all(map(math.isfinite, np.ravel(ends))) and shapely.MultiPoint(ends).within(box):
            out.append(a)
    return out


def tiles_of_land():
    """The numbers of the tiles that are not all open sea, by rows from the south."""
    dry = ~region.wet[:-1, :-1].reshape(region.up, N, region.across, N).all((1, 3))
    out = []
    for j, i in zip(*np.nonzero(dry)):
        lon, lat = region.lonlat(region.west + (i + 0.5) * TILE, region.south + (j + 0.5) * TILE)
        if not left_out(lon, lat):
            out.append((int(i), int(j)))
    return out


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
    global region
    args = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    args.add_argument("icao", help="in the middle, where the flight starts")
    args.add_argument("--around", type=int, help="only so many tiles each way from it, and not all the country: to try things")
    args.add_argument("--only", nargs="*", help="build only these airports besides it")
    args.add_argument("--cache", type=Path, default=ROOT / "cache")
    args.add_argument("--out", type=Path, required=True, help="the drawer for the packs, .world, their .nav, pictures and credits")
    args = args.parse_args()
    began = time.monotonic()

    def done(what):
        print(f"[{time.monotonic() - began:.0f} s] {what}", flush=True)

    (lat, lon), crs, project = flat_map(args.cache / "apt.dat.gz", args.icao)
    print(f"centre {lat:.5f}, {lon:.5f}")
    aip, ifp = (max(args.cache.glob(f"{kind}-*.zip")) for kind in ("aip", "ifp"))        # the latest
    region = Region(crs, args.cache, args.around)
    ground = Ground(args.cache, region.lonlat)
    stations = read_stations(aip, project, ground, region.inside)
    print("  radio:", ", ".join(f"{s['ident']} {s['runway']}".strip() + f" {s['frequency']} {s['miles']} NM" for _, _, _, s in stations))
    squawks = {k: v for p in ROOT.glob("data/*/information.json") for k, v in json.loads(p.read_text())["squawk"].items()}
    places = read_airfields(args.cache / "apt.dat.gz", aip, project, (lat, lon), region.inside, squawks)
    order = [a[:4].rstrip(b"\0").decode() for a in places[0]]
    flown = procedures.pack(read_approaches((aip, ifp), project, ground, [s for _, _, _, s in stations if s["airport"] in order or not s["airport"]])
                            + procedures.read_procedures(aip, ifp, project, order), order)
    args.out.mkdir(parents=True, exist_ok=True)
    with open(args.out / f"{COUNTRY}.nav", "wb") as out:
        out.write(struct.pack(">4s2i", b"AFSN", NAV_VERSION, len(stations)))
        for _, _, record, _ in stations:
            out.write(record)
        out.write(struct.pack(">3i", *(len(p) for p in places)) + b"".join(b"".join(p) for p in places))
        out.write(flown)
        out.write(airspace.pack(ROOT / "data", project, region.box()))
        out.write(visual.pack(ROOT / "data", project, region.box()))
        out.write(airspace.information(ROOT / "data", project, region.box()))
    done("the .nav file")

    region.fill()
    done(f"the land: {region.across} by {region.up} tiles")

    wanted = ALL if args.only is None else {args.icao, *args.only}
    fields = []
    for f, said in in_parallel(read_field, [(args.cache, a, a.icao == args.icao) for a in choose_airports(args.cache, wanted)], 4):
        print(said, end="")
        fields.append(f)
    fields.sort(key=lambda f: (f.icao != args.icao, -f.checked, -f.hull.area))
    apart = []
    for f in fields:
        if other := next((o for o in apart if o.hull.distance(f.hull) < 20), None):
            print(f"  {f.icao} is left out: it overlaps {other.icao}")
        else:
            apart.append(f)
    fields = apart
    for f in fields:
        for at in f.tiles():
            fields_on.setdefault(at, []).append(f)
    done(f"{len(fields)} airports, {sum(f.checked for f in fields)} of them checked against a second source")

    todo = tiles_of_land()
    tiles = in_parallel(make_tile, todo, 8)
    done(f"{len(tiles)} tiles")

    cells = region.moving_map()
    in_part = [part_of(region.west + (i + 0.5) * TILE, region.south + (j + 0.5) * TILE) for i, j in todo]
    of_field = [part_of(*f.hull.centroid.coords[0]) for f in fields]
    routes = json.loads((ROOT / f"data/{args.icao}-routes.json").read_text())
    home = [int((v - low) // TILE) for v, low in zip(fields[0].hull.centroid.coords[0], (region.west, region.south))]
    for old in args.out.glob("**/*.world"):
        old.unlink()                    # what is not made again must not stay
    for n, (name, _) in enumerate(PARTS):
        packs = {}                      # {number of the pack, east and north: (tiles, airports)}
        for at, t, k in zip(todo, tiles, in_part):
            if k == n:
                packs.setdefault(tuple(pack_of(v, h) for v, h in zip(at, home)), ([], []))[0].append((at, t))
        for f, k in zip(fields, of_field):
            if k == n:
                x, y = f.hull.centroid.coords[0]
                at = int((x - region.west) // TILE), int((y - region.south) // TILE)
                packs[tuple(pack_of(v, h) for v, h in zip(at, home))][1].append(f)
        if not packs:
            continue
        (args.out / name).mkdir(exist_ok=True)
        # flights start at the first airport of the first
        first = next((f for f, k in zip(fields, of_field) if k == n), None)
        order = sorted(packs, key=lambda p: (first not in packs[p][1], p[1], p[0]))
        east, north = (min(p[k] for p in packs) for k in (0, 1))
        sizes = [write_pack(args.out / name / f"{p[0] - east + 1:02}-{p[1] - north + 1:02}.world", n * 1000 + i, *packs[p], cells, routes, lat, project)
                 for i, p in enumerate(order)]
        print(f"  {name}: {len(sizes)} files, {sum(sizes) / 1e6:.1f} MB, the largest {max(sizes) / 1e6:.1f}; start at {first.icao if first else 'no airport'}")
    counts = np.array([t[2] for t in tiles])
    for l in range(LODS):
        print(f"  level {l}: {counts[:, l, 1].mean():.0f} faces a tile, at most {counts[:, l, 1].max()}; "
              f"{counts[:, l, 0].mean():.0f} vertices")
    Image.fromarray(np.array([rgb(c) for c in range(256)], np.uint8)[country_map(cells)[::-1]]).save(args.out / f"{COUNTRY}.map.png")
    polygons = {at: t[3] for at, t in zip(todo, tiles)}
    for f in fields:
        if f.icao in PICTURES or args.only is not None:
            x, y = f.hull.centroid.coords[0]
            shapes = [p for at in f.tiles() for p in polygons.get(at, ())] + [p for t in f.extras for p in t[3]]
            picture(args.out / f"{f.icao.lower()}.png", shapes, x - 2500, y - 2500, 5000, 1300)
    # the last of all: the Makefile takes it for a sign that everything is there
    (args.out / f"{COUNTRY}.credits.txt").write_text(CREDITS)
    done("written")


def pack_of(tile, home):
    """Which pack a tile is in, one way."""
    return (tile - home + PACK // 2) // PACK


def country_map(cells):
    """The moving map in less detail, in palette colours."""
    per = COUNTRY_CELL // MAP_CELL
    blocks = cells.reshape(len(cells) // per, per, -1, per).swapaxes(1, 2).reshape(len(cells) // per, -1, per * per)
    return np.array(MAP_COLORS, np.uint8)[np.argmax([(blocks == k).sum(2) for k in range(3)], axis=0)]


def write_pack(path, number, tiles, fields, cells, routes, lat, project):
    """One pack, as at the top of src/core/world.c. tiles: [(where it is in the region's grid, the packed tile)]; the first of
    the fields is where to start."""
    todo = [at for at, _ in tiles]
    i0, j0 = (min(at[k] for at in todo) for k in (0, 1))
    across, up = (max(at[k] for at in todo) + 1 - low for k, low in ((0, i0), (1, j0)))
    side = TILE // MAP_CELL
    cells = cells[j0 * side:(j0 + up) * side, i0 * side:(i0 + across) * side]
    extras = [o for f in fields for o in f.extras]
    everything = [t for _, t in tiles] + extras
    start, height, heading = np.zeros(2), 0, 0
    if fields:
        field = fields[0]
        first, other = sorted(field.runways[0][1], key=lambda e: field.names[e[0]])
        d = (other[1] - first[1]) / math.dist(other[1], first[1])
        start = first[1] + d * (first[2] + 60)
        height = field.z(*start) + 2
        heading = round(math.atan2(d[0], d[1]) / (2 * math.pi) * 65536) & 0xffff
    corners = max(len(f[0]) for t in everything for f in t[3])
    # how far true north is turned from the map's, for a kilometre east: 65536ths of a turn, times 65536; and the
    # change of that for a kilometre north
    turn = 65536 * 65536 / (2 * math.pi) / 6371
    grid = np.full((up, across), -1, ">i2")
    for n, (x, y) in enumerate(todo):
        grid[y - j0, x - i0] = n
    country = country_map(cells)
    rest = struct.pack(">3i", *country.shape[::-1], COUNTRY_CELL) + country.tobytes()
    rest += struct.pack(">i", sum(len(f.starts) for f in fields))
    for f in fields:
        for h in f.starts:
            x, y = h.stand
            rest += struct.pack(">5i", *(round(v * 256) for v in (x, y, f.z(x, y))), h.heading, h.course)
    rest += pack_routes(routes, project, {f.icao for f in fields})
    with open(path, "wb") as out:
        out.write(struct.pack(">4s3i", b"AFSW", VERSION, len(everything), len(tiles)))
        out.write(struct.pack(">4i", *(round(v * 256) for v in (*start, height)), heading))
        out.write(struct.pack(f">{LODS}i", *(r * 256 for r in RANGE)))
        out.write(struct.pack(">5i", round(region.west) + i0 * TILE, round(region.south) + j0 * TILE, across, up, corners))
        out.write(struct.pack(">2i", round(turn * math.tan(math.radians(lat))), round(turn / math.cos(math.radians(lat)) ** 2 / 6371)))
        out.write(struct.pack(">i8s", number, COUNTRY.encode()) + grid.tobytes())
        at = out.tell() + len(MAP_COLORS) + 8 + len(rest) + sum(len(t[0]) + sum(len(h) + 4 for h, _ in t[1]) for t in everything)
        parts_at = at + sum(len(body) for t in everything for _, body in t[1])
        out.write(bytes(MAP_COLORS) + struct.pack(">2i", MAP_CELL, parts_at) + rest)
        for head, levels, _, _ in everything:
            out.write(head)
            for h, body in levels:
                out.write(h + struct.pack(">i", at))
                at += len(body)
        for _, levels, _, _ in everything:
            for _, body in levels:
                out.write(body)
        for x, y in todo:
            part = cells[(y - j0) * side:(y - j0 + 1) * side, (x - i0) * side:(x - i0 + 1) * side].reshape(-1, 4)
            out.write((part @ np.array([64, 16, 4, 1], np.uint8)).astype(np.uint8).tobytes())
    return path.stat().st_size


CREDITS = """This scenery was made by AmiFS's tools/make_world.py from:

Copernicus DEM GLO-30: (c) DLR e.V. 2010-2014 and (c) Airbus Defence and Space GmbH 2014-2018,
provided under COPERNICUS by the European Union and ESA; all rights reserved.
Read from https://registry.opendata.aws/copernicus-dem

ESA WorldCover 2021 (CC BY 4.0): (c) ESA WorldCover project 2021 / Contains modified Copernicus
Sentinel data (2021) processed by ESA WorldCover consortium. doi:10.5281/zenodo.7254221

Airport layout: FlightGear's apt.dat, (c) 2013 Robin A. Peel and the FlightGear team, GPL v2 or later.

The names, ends and elevations of the runways in the landscape: OurAirports, https://ourairports.com,
public domain.

Radio beacons, airports and their frequencies, runway thresholds, waypoints, airspace, airways, visual
reference points, flight information areas, squawk codes, and the departures, arrivals and GPS approaches: (c) NATS, from the UK AIP digital data sets, selected, converted and
simplified. They are only in the file whose name ends in .nav, with the small airports that NATS
does not list, which are from FlightGear's apt.dat. The set with the procedures is published for
evaluation. NATS has not checked this scenery and does not endorse it. Its terms:
https://nats-uk.ead-it.com/cms-nats/opencms/en/agb/

The ILS approaches were worked out from the beacons and the elevation. They are not the published
ones.

Buildings and holding points: (c) OpenStreetMap contributors, https://www.openstreetmap.org/copyright. They are
available under the Open Database License (ODbL) 1.0, and so is their simplified form in this pack.
Few have a height there: most heights are guesses from the size of the building.

The entry and exit lanes: described in the UK AIP, (c) NATS; their lines are traced from the coast, rivers,
railway and roads of OpenStreetMap, (c) OpenStreetMap contributors, and are available under the ODbL 1.0.

The routes of other aircraft: flight recordings by adsb.lol and its contributors, https://adsb.lol.
They are available under the Open Database License (ODbL) 1.0, and so are the routes in this pack.

The data has been simplified and changed, may be wrong, and goes out of date. NEVER USE IT FOR REAL
NAVIGATION.
"""

if __name__ == "__main__":
    main()
