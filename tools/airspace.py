"""The shapes of airspace, for all countries. An edge is a list, in order, of points [latitude,
longitude], arcs {"round": point, "miles": radius, "from": bearing, "to": bearing}, clockwise if
"to" is the greater, and circles {"round": point, "miles": radius}."""
import json
import math
import struct

import pyproj
import shapely

MILE = 1852
GLOBE = pyproj.Geod(ellps="WGS84")
# what there is, in the words of all countries
KINDS = {"CTR": "control zone", "CTA": "control area", "TMA": "terminal control area", "ATZ": "aerodrome traffic zone",
         "D": "danger area", "P": "prohibited area", "R": "restricted area",
         "TMZ": "transponder mandatory zone", "RMZ": "radio mandatory zone",
         "LFZ": "local flying zone"}
ABOVE = ["sea", "ground", "level"]      # what a height is above; as in src/core/scene.h
# in the order they are drawn, the most important on top; also as there
DRAWN = ["TMZ", "RMZ", "TMA", "CTA", "CTR", "LFZ", "ATZ", "R", "D", "P"]
TOP = 19500                             # feet: what only starts there or higher is not for the moving map


def away(at, bearing, miles):
    lon, lat, _ = GLOBE.fwd(at[1], at[0], bearing, miles * MILE)
    return lat, lon


def metres(a, b):
    return GLOBE.inv(a[1], a[0], b[1], b[0])[2]


def outline(edge, error=50):
    """The edge as points [(lat, lon)], the last not the first again; arcs are less than `error` metres off."""
    out = []
    for part in edge:
        if not isinstance(part, dict):
            new = [tuple(part)]
        else:
            a, b = part.get("from", 0), part.get("to", 360)
            most = 2 * math.degrees(math.acos(1 - error / (part["miles"] * MILE)))
            n = max(1, math.ceil(abs(b - a) / most))
            new = [away(part["round"], a + (b - a) * i / n, part["miles"]) for i in range(n + 1)]
        for p in new:
            if not out or metres(out[-1], p) > 30:
                out.append(p)
    while len(out) > 1 and metres(out[0], out[-1]) < 30:
        out.pop()
    return out


def jumps(edge):
    """How far, in metres, the ends of each arc are from what comes before and after: they should meet."""
    def ends(part):
        if not isinstance(part, dict):
            return part, part
        return tuple(away(part["round"], part[k], part["miles"]) for k in ("from", "to"))

    if any(isinstance(p, dict) and "from" not in p for p in edge):
        return []
    return [metres(ends(edge[i - 1])[1], ends(p)[0]) for i, p in enumerate(edge)
            if isinstance(p, dict) or isinstance(edge[i - 1], dict)]


def faults(airspace, airways, points):
    """What cannot be right."""
    out = []
    for a in airspace:
        ring = outline(a["edge"])
        if len(ring) < 3 or not shapely.Polygon(ring).is_valid:
            out.append(f"{a['name']}: its edge crosses itself")
        if max(jumps(a["edge"]), default=0) > 200:
            out.append(f"{a['name']}: an arc does not meet the rest")
        if a["kind"] not in KINDS or a["low"][1] not in ABOVE or a["high"][1] not in ABOVE or a["low"][0] >= a["high"][0]:
            out.append(f"{a['name']}: kind or heights")
    out += [f"{name}: no point {p}" for name, legs in airways.items() for leg in legs for p in leg[:2] if p not in points]
    return out


def packed(a, kind, shape, corners):
    """One as in the file; its corners go behind the others."""
    ring = shape.exterior.coords[:-1]
    corners += ring
    return struct.pack(">28s4s24s8i", a["name"].encode()[:27], a.get("class", "").encode(), a.get("control", "").encode()[:23],
                       round(a.get("mhz", 0) * 1000), kind, a["low"][0], ABOVE.index(a["low"][1]), a["high"][0],
                       ABOVE.index(a["high"][1]), len(corners) - len(ring), len(ring))


def flat_points(corners):
    return b"".join(struct.pack(">2i", *(round(v * 256) for v in c)) for c in corners)


def pack(folder, project, box):
    """What is in a box on the flat map, from the files of all countries."""
    spaces, corners, legs = [], [], {}
    for path in sorted(folder.glob("*/airspace.json")):
        country = json.loads(path.read_text())
        for a in country["airspace"]:
            shape = shapely.Polygon([project(lon, lat) for lat, lon in outline(a["edge"])]).simplify(50)
            if a["low"][0] < TOP and shape.intersects(box):
                spaces.append((DRAWN.index(a["kind"]), -shape.area, a["name"], a, shape))
        flat = {n: project(lon, lat) for n, (lat, lon) in country["points"].items()}
        for name, parts in country["airways"].items():
            for a, b, low, _ in parts:
                if low[0] < TOP and shapely.LineString([flat[a], flat[b]]).intersects(box):
                    legs.setdefault(tuple(sorted((flat[a], flat[b]))), set()).add(name)
    out = b"".join(packed(a, kind, shape, corners) for kind, _, _, a, shape in sorted(spaces, key=lambda s: s[:3]))
    ways = b"".join(struct.pack(">16s4i", " ".join(sorted(names)).encode()[:15], *(round(v * 256) for p in ends for v in p))
                    for ends, names in sorted(legs.items()))
    print(f"  airspace: {len(spaces)} with {len(corners)} corners, {len(legs)} pieces of airway")
    return struct.pack(">3i", len(spaces), len(corners), len(legs)) + out + flat_points(corners) + ways


def information(folder, project, box):
    """The flight information areas in it, like airspace, each with its squawk code; and the codes for flights by instruments."""
    areas, corners, codes = b"", [], []
    n = 0
    for path in sorted(folder.glob("*/information.json")):
        country = json.loads(path.read_text())
        for a in country["area"]:
            shape = shapely.Polygon([project(lon, lat) for lat, lon in outline(a["edge"])]).simplify(50)
            if shape.intersects(box):
                name = f"{a['service']} INFORMATION"
                areas += packed({"name": name, "control": name, "mhz": a["mhz"], "low": [a["low"], "level"], "high": [a["high"], "level"]},
                                0, shape, corners) + struct.pack(">2i", int(a["squawk"], 8), a["control"])
                n += 1
        codes += [[int(c, 8) for c in pair] for pair in country["ifr_squawk"]]
    print(f"  information: {n} areas with {len(corners)} corners, {len(codes)} ranges of codes")
    return struct.pack(">3i", n, len(corners), len(codes)) + areas + flat_points(corners) + b"".join(struct.pack(">2i", *c) for c in codes)
