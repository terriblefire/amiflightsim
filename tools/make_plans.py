#!/usr/bin/env python3
"""Pack the airports of all countries, and the published routes between them (data/*/routes.json), for
planning a flight: what src/core/plan.c reads. Everything is on the flat map of a scenery pack,
whose middle is the airport given.

    tools/make_plans.py EGPK --out build/world/uk.plans"""
import argparse
import json
import struct
from collections import deque
from pathlib import Path

from apt import flat_map, ours, read_airports

ROOT = Path(__file__).parent.parent
VERSION = 1
AIRPORT, POINT = 0, 1
FAR = 3e6                       # metres: the Falkland Islands have the letters EG too
STOPS = 40                      # the most of a route, as in src/core/plan.h


def along(legs, a, b):
    """An airway from a to b: [(point, the lowest there)] after a; None = it does not join them."""
    ways, seen, todo = {}, {a}, deque([(a, [])])
    for p, q, low, _ in legs:
        ways.setdefault(p, []).append((q, low[0]))
        ways.setdefault(q, []).append((p, low[0]))
    while todo:
        p, path = todo.popleft()
        if p == b:
            return path
        for q, low in ways.get(p, []):
            if q not in seen:
                seen.add(q)
                todo.append((q, path + [(q, low)]))
    return None


def expand(departure, route, airways):
    """[(point, airway or "")], and the lowest height in feet its airways have; None = an airway does not lead there."""
    out, low, words = [], 0, route.split()
    if departure:
        out.append((departure, ""))
    way = ""
    for w in words:
        if w == "DCT":
            way = ""
        elif w in airways:
            way = w
        elif not way or not out:
            if not out or out[-1][0] != w:
                out.append((w, ""))
            way = ""
        else:
            path = along(airways[way], out[-1][0], w)
            if path is None:
                return None, 0
            out += [(p, way) for p, _ in path]
            low = max([low, *(l for _, l in path)])
            way = ""
    return out, low


def name(text, n):
    return text.encode("ascii", "ignore")[:n - 1]


def main():
    args = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    args.add_argument("icao")
    args.add_argument("--cache", type=Path, default=ROOT / "cache")
    args.add_argument("--out", type=Path, required=True)
    args = args.parse_args()
    project = flat_map(args.cache / "apt.dat.gz", args.icao)[2]

    routes, points, airways, known = {}, {}, {}, {}
    for path in sorted((ROOT / "data").glob("*/routes.json")):
        country = json.loads(path.read_text())
        air = json.loads(path.with_name("airspace.json").read_text())
        routes.update(country["routes"])
        points.update(air["points"] | country["points"])
        airways.update(air["airways"])
        known.update(json.loads(path.with_name("gazetteer.json").read_text())["aerodromes"])
    ends = set(routes) | {b for d in routes.values() for b in d} | set(known)
    places = {}                 # {code: (name, position, feet)}
    is_ours, letters = ours(args.cache / "airports.csv"), {e[:2] for e in ends}

    def wanted(icao):           # all that the scenery has, and those abroad that have a real code
        return icao in ends or len(icao) <= 4 and is_ours(icao) or len(icao) == 4 and icao.isalpha() and icao[:2] in letters

    for a in read_airports(args.cache / "apt.dat.gz", wanted):
        if a.runways:
            at = [sum(e[i] for r in a.runways for e in r[2]) / len(a.runways) / 2 for i in (1, 2)]
            places[a.icao] = a.name.upper(), at, a.elevation_ft
    places.update({i: (g["name"], g["at"], g.get("elevation") or 0) for i, g in known.items()})
    where = {c: project(at[1], at[0]) for c, (_, at, _) in places.items()}
    codes = sorted(c for c, p in where.items() if max(map(abs, p)) < FAR)
    number = {c: i for i, c in enumerate(codes)}

    packed, stops, used, broken, clash = [], [], {}, [], 0
    lanes = sorted(airways)
    for a in codes:
        for b in codes:
            for departure, least, most, route, arrival, rnav1, _ in routes.get(a, {}).get(b, []):
                way, low = expand(departure, route, airways)
                if way is None:
                    broken.append(f"{a} {b} {route}")
                    continue
                if len(way) > STOPS:
                    raise SystemExit(f"{a} {b}: more than {STOPS} points: raise it here and in src/core/plan.h")
                least = least * 100 or low
                if least > most * 100:          # our lowest of the airways is above the highest of the route
                    least, clash = 0, clash + 1
                packed.append(struct.pack(">2h8s8s2i2h2i", number[a], number[b], name(departure, 8), name(arrival, 8),
                                          least, most * 100, rnav1, 0, len(stops), len(way)))
                stops += [struct.pack(">2h", used.setdefault(p, len(used)), lanes.index(v) if v else -1) for p, v in way]
    homeless = {x for a, d in routes.items() for x in (a, *d)} - set(codes)
    out = [struct.pack(">4s6i", b"AFSR", VERSION, len(codes), len(used), len(lanes), len(packed), len(stops))]
    for c in codes:
        x, y = where[c]
        out.append(struct.pack(">8s24s3i", name(c, 8), name(places[c][0], 24), round(x * 256), round(y * 256), round(places[c][2])))
    for p in used:
        x, y = project(points[p][1], points[p][0])
        out.append(struct.pack(">8s2i", name(p, 8), round(x * 256), round(y * 256)))
    out += [struct.pack(">8s", name(l, 8)) for l in lanes]
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(b"".join(out + packed + stops))
    print(f"  {args.out}: {len(codes)} airports, {len(packed)} routes, {len(used)} points, {args.out.stat().st_size / 1e3:.0f} KB; "
          f"left out: {len(broken)} whose airway has a gap, and those of {', '.join(sorted(homeless)) or 'no airport'}")
    for b in broken[:5]:
        print("   ", b)
    print(f"  {clash} have a highest level below the lowest that we know of their airways: no lowest is given")
    print("  the longest has", max(struct.unpack(">2h8s8s2i2h2i", p)[-1] for p in packed), "points")


if __name__ == "__main__":
    main()
