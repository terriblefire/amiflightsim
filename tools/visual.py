"""How to get in and out by eye: visual reference points, and entry and exit lanes. For all countries:
visual.json is made by tools/gazetteer.py, lanes.json is kept by hand.

  visual.py                  checks every lanes.json against the points and airspace beside it"""
import json
import math
import struct
from pathlib import Path

import shapely

from airspace import MILE, metres, outline

FAR = 50                        # miles from a point to its aerodrome: more must be a mistake
NAME, AIRPORTS, LANE = 40, 3, 12        # letters with a zero after them, aerodromes of a point; as in src/core/scene.h
CORNERS = 40                    # of all the lanes of an aerodrome, as in src/core/plan.h: one may go on in another
SIDES = ["right", "left"]               # where the centre line is kept; as there


def point_faults(points, aerodromes):
    """What cannot be right."""
    names = [p["name"] for p in points]
    out = [f"{n}: twice" for n in set(names) if names.count(n) > 1]
    for p in points:
        if not p["name"].isascii() or not 0 < len(p["name"]) < NAME or not 0 < len(p["for"]) <= AIRPORTS:
            out.append(f"{p['name']}: its name or its number of aerodromes does not fit src/core/scene.h")
        out += [f"{p['name']}: {metres(p['at'], aerodromes[a]['at']) / MILE:.0f} miles from {a}" for a in p["for"]
                if a in aerodromes and metres(p["at"], aerodromes[a]["at"]) > FAR * MILE]
    return out


def lane_faults(lanes, points, airspace, airport):
    """The same for the lanes of an airport: they lead from its point or the edge of its control zone
    to its traffic zone, or into another of its lanes."""
    out, at = [], {p["name"]: p["at"] for p in points if airport in p["for"]}
    north = 60 * MILE
    east = north * math.cos(math.radians(lanes["lanes"][0]["line"][0][0]))

    def flat(line):
        return [(lon * east, lat * north) for lat, lon in line]

    def off(place, lines):
        return min(shapely.Point(*flat([place])).distance(l) for l in lines)

    zones, traffic = ([shapely.LinearRing(flat(outline(a["edge"], 5))) for a in airspace
                       if a["kind"] == kind and a["ident"].startswith(airport)] for kind in ("CTR", "ATZ"))
    heights = lanes["aip_ceiling"], lanes["cleared"]["feet"]
    if not 0 < heights[0] < 20000 or (heights[1] is not None and not 0 < heights[1] <= heights[0]) or not lanes["cleared"]["source"]:
        out.append(f"{airport}: heights")
    if lanes["centre_line"] not in SIDES or not 0 < lanes["miles_wide"] < 20:
        out.append(f"{airport}: sides or width")
    if sum(len(l["line"]) for l in lanes["lanes"]) > CORNERS:
        out.append(f"{airport}: too many corners: raise it here and in src/core/plan.h")
    for lane in lanes["lanes"]:
        name, line = f"{airport} {lane['name']}", lane["line"]
        if not lane["name"].isascii() or not 0 < len(lane["name"]) < LANE or len(line) < 2:
            out.append(f"{name}: its name does not fit src/core/scene.h, or it has no line")
            continue
        others = [shapely.LineString(flat(o["line"])) for o in lanes["lanes"] if o is not lane]
        if "from" in lane and (lane["from"] not in at or metres(line[0], at[lane["from"]]) > 1000):
            out.append(f"{name}: does not begin at {lane['from']}")
        if off(line[0], zones) > 2000:
            out.append(f"{name}: does not begin at the edge of the zone")
        if off(line[-1], traffic + others) > 100:
            out.append(f"{name}: does not end at the traffic zone or another lane")
        if not shapely.LineString(line).is_simple:
            out.append(f"{name}: crosses itself")
    return out


def miles(line):
    return sum(metres(a, b) for a, b in zip(line, line[1:])) / MILE


def pack(folder, project, reach):
    """What is within reach of the middle of the flat map, from the files of all countries."""
    def flat(at):
        return project(at[1], at[0])

    def packed(places):
        return b"".join(struct.pack(">2i", *(round(v * 256) for v in p)) for p in places)

    box = shapely.box(-reach, -reach, reach, reach)
    points, lanes, corners = [], [], []
    for path in sorted(folder.glob("*/visual.json")):
        points += [p for p in json.loads(path.read_text())["points"] if box.contains(shapely.Point(flat(p["at"])))]
    for path in sorted(folder.glob("*/lanes.json")):
        if wrong := check(path):
            raise SystemExit("\n".join(wrong))
        for airport, a in json.loads(path.read_text())["airports"].items():
            for lane in a["lanes"]:
                line = [flat(p) for p in lane["line"]]
                if shapely.LineString(line).intersects(box):
                    lanes.append(struct.pack(">4s12s6i", airport.encode(), lane["name"].encode(), round(a["miles_wide"] * MILE),
                                             a["aip_ceiling"], a["cleared"]["feet"] or 0, SIDES.index(a["centre_line"]),
                                             len(corners), len(line)))
                    corners += line
    out = struct.pack(">3i", len(points), len(lanes), len(corners))
    for p in points:
        out += struct.pack(f">{NAME}s{4 * AIRPORTS}s", p["name"].encode(), "".join(p["for"]).encode()) + packed([flat(p["at"])])
    out += b"".join(lanes) + packed(corners)
    print(f"  by eye: {len(points)} reference points, {len(lanes)} lanes with {len(corners)} corners, {len(out)} bytes")
    return out


def check(path):
    points, airspace = (json.loads((path.parent / f"{n}.json").read_text())[k] for n, k in (("visual", "points"), ("airspace", "airspace")))
    return [f for airport, lanes in json.loads(path.read_text())["airports"].items() for f in lane_faults(lanes, points, airspace, airport)]


def main():
    for path in sorted((Path(__file__).resolve().parent.parent / "data").glob("*/lanes.json")):
        if wrong := check(path):
            raise SystemExit("\n".join(wrong))
        for airport, a in json.loads(path.read_text())["airports"].items():
            print(f"{airport}:", ", ".join(f"{l['name']} {miles(l['line']):.1f} NM" for l in a["lanes"]))


if __name__ == "__main__":
    main()
