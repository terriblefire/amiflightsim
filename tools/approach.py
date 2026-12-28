"""Instrument approaches, worked out from the ILSs, the named waypoints and the height of the
ground. There are published ones for all these runways, but none in free data: these are not them."""
import gzip
import math
import struct
from functools import lru_cache

import numpy as np
import rasterio

from apt import read_airport
from nav import FOOT, ILS, MILE, direction

LEG = 5 * MILE                  # from joining to the turn, and on to the final approach fix
SIDE = 2.5 * MILE               # ground this near a leg counts
CLEAR, CLEAR_LEVEL = 1000 * FOOT, 500 * FOOT    # over it: joining and going round; level before the slope
USUAL = 2000 * FOOT             # height of the final approach fix over the runway
JOIN = 3000 * FOOT


class Ground:
    """The highest ground (or trees and roofs) near a line, from the elevation tiles."""

    def __init__(self, cache, lonlat):
        self.cache, self.lonlat = cache, lonlat

    @lru_cache(None)
    def tile(self, lat, lon):
        path = self.cache / (f"Copernicus_DSM_COG_10_{'NS'[lat < 0]}{abs(lat):02}_00_"
                             f"{'EW'[lon < 0]}{abs(lon):03}_00_DEM.tif")
        if not path.exists():
            raise SystemExit(f"approaches need {path.name}: run tools/fetch.sh")
        with rasterio.open(path) as f:
            return f.read(1)

    def highest(self, a, b, side=SIDE):
        a, b = np.array(a[:2]), np.array(b[:2])
        d = direction(a, b)
        along, across = np.meshgrid(np.arange(-side, math.dist(a, b) + side, 60), np.arange(-side, side + 1, 60))
        x, y = (a[i] + d[i] * along + (d[1], -d[0])[i] * across for i in (0, 1))
        lon, lat = self.lonlat(x.ravel(), y.ravel())
        top = 0.0
        cells = np.stack([np.floor(lat), np.floor(lon)], 1).astype(int)
        for la, lo in np.unique(cells, axis=0):
            here = (cells == (la, lo)).all(1)
            t = self.tile(int(la), int(lo))
            row = ((la + 1 - lat[here]) * t.shape[0]).astype(int).clip(0, t.shape[0] - 1)
            col = ((lon[here] - lo) * t.shape[1]).astype(int).clip(0, t.shape[1] - 1)
            top = max(top, float(t[row, col].max()))
        return top


def _hundreds(metres, up):
    return (math.ceil if up else math.floor)(round(metres / FOOT / 100, 3)) * 100 * FOOT


def read_approaches(cache, project, lonlat, stations):
    """One for each ILS, packed: the points are in the order of the enum in src/core/scene.h."""
    ground = Ground(cache, lonlat)
    ils = [s for s in stations if s["kind"] == ILS and s["slope"]]
    beacons = [s for s in stations if s["kind"] != ILS]
    with gzip.open(cache / "fix.dat.gz", "rt", encoding="latin-1") as lines:
        rows = [f for f in map(str.split, lines) if len(f) == 3 and f[0][-1].isdigit() and f[2] != "99"]
    lat, lon = (np.array([float(f[i]) for f in rows]) for i in (0, 1))
    clat, clon = (sum(v) / len(ils) for v in zip(*(lonlat(*s["at"][:2])[::-1] for s in ils)))
    near = np.flatnonzero((abs(lat - clat) < 1.5) & (abs(lon - clon) < 2.5))
    fixes = [(rows[i][2], np.array(project(lon[i], lat[i]))) for i in near]
    out = []
    for s in ils:
        ends = next(r[2] for r in read_airport(cache / "apt.dat.gz", s["airport"]).runways
                    if s["old"] in (r[2][0][0], r[2][1][0]))
        end, other = sorted(ends, key=lambda e: e[0] != s["old"])
        a, b = (np.array(project(e[2], e[1])) for e in (end, other))
        threshold = a + direction(a, b) * end[3]
        c = math.radians(s["course"])
        inward, right = np.array([math.sin(c), math.cos(c)]), np.array([math.cos(c), -math.sin(c)])
        localizer = np.array(s["at"][:2])
        antenna, floor = np.array(s["glide"][:2]), s["glide"][2]

        def on_line(metres):                    # so far out from the runway, on the beam
            return localizer - inward * (np.dot(localizer - threshold, inward) + metres)

        def slope(p):
            return floor + s["slope"] * float(np.dot(antenna - p, inward))

        # the final approach fix: a waypoint that has a name if one is there, high enough on
        # the slope for the level leg before it to clear the ground
        usual = USUAL / s["slope"]
        named = sorted((abs(np.dot(threshold - p, inward) - usual), name, *p) for name, p in fixes
                       if abs(np.dot(p - localizer, right)) < 0.2 * MILE)
        tries = [(n, np.array(p)) for off, n, *p in named if off < 2 * MILE]
        tries += [("FI" + s["runway"], on_line(usual + i * MILE / 2)) for i in range(10)]
        for name, final in tries:
            turn = final - inward * LEG
            level = _hundreds(slope(final), False)
            if level >= ground.highest(turn, final) + CLEAR_LEVEL:
                break
        else:
            raise SystemExit(f"no approach to {s['airport']} {s['runway']} clears the ground")
        turn = on_line(float(np.dot(threshold - final, inward)) + LEG)
        sides = [turn - right * LEG, turn + right * LEG]
        join = [_hundreds(max(JOIN, level, ground.highest(p, turn) + CLEAR), True) for p in sides]
        out_to = threshold + inward * (math.dist(a, b) + 3 * MILE)
        hold = min(beacons, key=lambda h: math.dist(h["at"][:2], threshold))
        away = _hundreds(max(JOIN, ground.highest(threshold, out_to) + CLEAR,
                             ground.highest(out_to, hold["at"]) + CLEAR), True)
        r = s["runway"]
        points = [("IL" + r, sides[0], join[0]), ("IR" + r, sides[1], join[1]), ("CI" + r, turn, level),
                  (name, final, slope(final)), ("RW" + r, threshold, floor + 15), ("MA" + r, out_to, away),
                  (hold["ident"], hold["at"][:2], away)]
        # the beam itself must be clear of the ground, from a mile and a half out
        margin = min(slope(p) - ground.highest(p, p + inward, 300)
                     for p in (threshold - inward * k * MILE / 4
                               for k in range(6, int(np.dot(threshold - final, inward) / MILE * 4))))
        print(f"  approach {s['airport']} {r}: " + ", ".join(f"{n} {z / FOOT:.0f}" for n, _, z in points)
              + f" ft; final fix {np.dot(threshold - final, inward) / MILE:.1f} miles out, slope clears by {margin / FOOT:.0f} ft")
        if margin < 100 * FOOT:
            raise SystemExit("the glide slope is too near the ground")
        out.append(struct.pack(">4s4si", s["airport"].encode(), r.encode(), s["frequency"]) + b"".join(
            struct.pack(">8s3i", n.encode()[:7], *(round(v * 256) for v in (*p, z))) for n, p, z in points))
    return out
