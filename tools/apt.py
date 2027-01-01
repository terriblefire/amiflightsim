"""Airport layouts from FlightGear's apt.dat (X-Plane 1000 format)."""
import csv
import gzip
import math
from dataclasses import dataclass, field

import pyproj

CURVE_STEPS = 4


@dataclass
class Airport:
    icao: str
    elevation_ft: float
    name: str
    runways: list = field(default_factory=list)    # width, surface, ((name, lat, lon, displaced), (...))
    pavements: list = field(default_factory=list)  # surface, name, [ring, ...]: the first is the outside
    approach: dict = field(default_factory=dict)   # runway name: kind of approach lights
    shoulders: set = field(default_factory=set)    # runway names: those with paved ones
    lit: set = field(default_factory=set)          # the same: those with edge lights
    papis: list = field(default_factory=list)      # lat, lon, kind, landing heading, glide angle
    frequencies: list = field(default_factory=list)  # kHz, kind (50 to 56), name
    tower: tuple = None                            # lat, lon, height of the eyes in it (feet)


def ours(path):
    """Whether an airport is one of the UK and open, by its code. OurAirports tells the country and what has closed; what it
    does not have goes by its letters."""
    with open(path, encoding="utf-8", newline="") as f:
        listed = {r["ident"]: r for r in csv.DictReader(f)}

    def is_ours(icao):
        r = listed.get(icao)
        return r["iso_country"] in ("GB", "IM") and r["type"] != "closed" if r else icao[:2] == "EG" or icao[:1] == "X"

    return is_ours


def _curve(a, b):
    """The points after node a, up to and including b. A node is (lat, lon, control or None);
    the control is for the way out, and its mirror image for the way in."""
    p, q = a[:2], b[:2]
    controls = []
    if a[2]:
        controls.append(a[2])
    if b[2]:
        controls.append((2 * q[0] - b[2][0], 2 * q[1] - b[2][1]))
    if not controls:
        return [q]
    points = [p, *controls, q]
    out = []
    for i in range(1, CURVE_STEPS + 1):
        t, level = i / CURVE_STEPS, points
        while len(level) > 1:
            level = [tuple(u + (v - u) * t for u, v in zip(m, n)) for m, n in zip(level, level[1:])]
        out.append(level[0])
    return out


def _ring(nodes):
    out = []
    for a, b in zip(nodes, nodes[1:] + nodes[:1]):
        out += _curve(a, b)
    return out


def flat_map(path, icao):
    """The middle of an airport's longest runway, and the flat metre map round it: (latitude, longitude), its
    system, and what puts a longitude and latitude on it."""
    longest = max(read_airport(path, icao).runways, key=lambda r: math.dist(r[2][0][1:3], r[2][1][1:3]))[2]
    lat, lon = (sum(e[i] for e in longest) / 2 for i in (1, 2))
    crs = pyproj.CRS(f"+proj=tmerc +lat_0={lat} +lon_0={lon} +k=1 +x_0=0 +y_0=0 +ellps=WGS84")
    return (lat, lon), crs, pyproj.Transformer.from_crs("EPSG:4326", crs, always_xy=True).transform


def read_airport(path, icao):
    for airport in read_airports(path, lambda name: name == icao):
        return airport
    raise SystemExit(f"{icao} is not in {path}")


def read_airports(path, wanted):
    """All the airports (not heliports or seaplane bases) whose code is wanted, one by one."""
    airport, nodes, rings = None, [], None
    with gzip.open(path, "rt", encoding="latin-1") as lines:
        for line in lines:
            f = line.split()
            if not f:
                continue
            code = f[0]
            if code in ("1", "16", "17", "99"):
                if airport:
                    yield airport
                airport, nodes, rings = None, [], None
                if code == "1" and len(f) > 4 and wanted(f[4]):
                    airport = Airport(f[4], float(f[1]), " ".join(f[5:]))
                continue
            if not airport:
                continue
            if code == "100":
                ends = tuple((f[i], float(f[i + 1]), float(f[i + 2]), float(f[i + 3])) for i in (8, 17))
                airport.runways.append((float(f[1]), int(f[2]), ends))
                if f[6] != "0":
                    airport.lit.update((f[8], f[17]))
                if f[3] != "0":
                    airport.shoulders.update((f[8], f[17]))
                airport.approach.update({f[i]: int(f[i + 6]) for i in (8, 17)})
            elif code == "21" and int(f[3]) in (2, 3):
                airport.papis.append((float(f[1]), float(f[2]), int(f[3]), float(f[4]), float(f[5])))
            elif code in ("50", "51", "52", "53", "54", "55", "56"):
                # given in 10 kHz with the rest cut off: channels are 25 kHz apart
                khz = int(f[1]) * 10
                airport.frequencies.append((khz + 5 if khz % 50 == 20 else khz, int(code), " ".join(f[2:])))
            elif code == "14":
                airport.tower = float(f[1]), float(f[2]), float(f[3])
            elif code == "110":
                rings = []
                airport.pavements.append((int(f[1]), " ".join(f[4:]), rings))
            elif code in ("120", "130"):
                rings = None            # lines and the boundary: their nodes are not pavement
            elif code in ("111", "112", "113", "114") and rings is not None:
                control = (float(f[3]), float(f[4])) if code in ("112", "114") else None
                nodes.append((float(f[1]), float(f[2]), control))
                if code in ("113", "114"):
                    rings.append(_ring(nodes))
                    nodes = []
    if airport:
        yield airport
