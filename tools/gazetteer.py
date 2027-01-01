#!/usr/bin/env python3.11
"""Make the gazetteer of a country, data/<country>/gazetteer.json: its aerodromes, beacons and ILS
approaches; and beside it airspace.json, with its airspace and airways, and visual.json, with its visual
reference points, and information.json, with its flight information areas and squawk codes, which make_world.py uses. All countries have the same form; how to get at the data of
one is in tools/<country>.py, whose gazetteer(), airspace() and visual_points() give what is in main() below.

  gazetteer.py uk            (or `make gazetteer COUNTRY=uk`), for each new edition of its AIP"""
import importlib
import json
import math
import sys
from pathlib import Path

import visual
from airspace import KINDS, faults

ROOT = Path(__file__).resolve().parent.parent
FAR = 40                        # miles from a runway to where its approach starts: more must be a mistake
WARNING = "For AmiFS only. May be wrong, and goes out of date. NEVER USE IT FOR REAL NAVIGATION."
ABOUT_AIRSPACE = {
    "warning": WARNING,
    "units": "Positions are latitude, longitude; distances in nautical miles; bearings are true.",
    "kinds": KINDS,
    "heights": "'low' and 'high' are [feet, above what]: 'sea', 'ground', or 'level' for a flight level (FL85 is 8500)",
    "control": "who answers for it, on 'mhz'; there may be other frequencies",
    "edge": "in order: points; arcs, clockwise if 'to' is the greater bearing; circles",
    "airway": "its legs: [from, to, low, high]. The names are in 'points'",
}
ABOUT_INFORMATION = {
    "warning": WARNING,
    "units": "Positions are latitude, longitude; heights in feet, the high ones flight levels.",
    "areas": "who answers there by day, on 'mhz'; 'control': to flights by instruments it is that service's CONTROL",
    "squawks": "of an airport: 'basic' for those who only want to be known, 'from' and 'to' for others",
    "ifr": "those for flights by instruments, from and to",
}
ABOUT_POINTS = {
    "warning": WARNING,
    "units": "Positions are latitude, longitude.",
    "for": "the aerodromes they belong to",
}
ABOUT = {
    "warning": WARNING,
    "units": "Altitudes and elevations in feet above the sea, distances in nautical miles, lengths in metres, "
             "MHz (NDBs: kHz). Positions are latitude, longitude. 'course' is true, all else magnetic.",
    "beacon": {"miles": "how far it is good for, where the source says so"},
    "approach": {
        "for": "categories of aircraft",
        "from": "beacons where it starts; none: by radar",
        "out": "tracks from the beacon, for each category; 'then': flown next, before turning back",
        "in": "course of the ILS",
        "final": "where the descent begins: [distance, altitude]",
        "distances": "all that are marked on the side view",
        "heights": "altitudes on the glide slope: [distance, altitude]",
        "dme_at_threshold": "what the DME reads there, if not 0",
        "minima": "lowest altitude without sight of the runway, for each category, with the usual climb after it",
        "missed": "the go-around",
        "silent": "the go-around if the radio fails, where it differs",
        "notes": "misprints on the chart",
    },
}


def known(d):
    """Without what there is nothing to say of."""
    return {k: v for k, v in d.items() if v not in (None, "", [], {})}


def text(v, indent=0):
    """JSON with short things on one line, for people and for diffs."""
    line = json.dumps(v, ensure_ascii=False)
    if not isinstance(v, (dict, list)) or len(line) + indent < 116:
        return line
    pad = "\n" + " " * (indent + 1)
    if isinstance(v, dict):
        return "{" + ",".join(f"{pad}{json.dumps(k)}: {text(x, indent + 1)}" for k, x in v.items()) + pad[:-1] + "}"
    return "[" + ",".join(pad + text(x, indent + 1) for x in v) + pad[:-1] + "]"


def miles(a, b):
    """Between two places not far from each other."""
    return 60 * math.hypot(a[0] - b[0], (a[1] - b[1]) * math.cos(math.radians(a[0])))


def write(country, name, data):
    path = ROOT / "data" / country / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text(data) + "\n")
    return path.relative_to(ROOT)


def airspace(source, country):
    a = source.airspace()
    spaces = sorted(a["airspace"], key=lambda s: (s["kind"], s["ident"]))
    if wrong := faults(spaces, a["airways"], a["points"]):
        raise SystemExit("\n".join(wrong))
    path = write(country, "airspace.json", {**{k: a[k] for k in ("country", "date", "source", "terms")}, **ABOUT_AIRSPACE,
                                            "airspace": spaces, "airways": a["airways"], "points": a["points"]})
    print(f"{path}: {len(spaces)} airspaces, {len(a['airways'])} airways")


def routes(source, country):
    a = json.loads((ROOT / "data" / country / "airspace.json").read_text())
    found, points, odd = source.routes(a["airways"], a["points"])
    path = write(country, "routes.json", {**{k: a[k] for k in ("country", "date", "source", "terms", "warning")}, **source.ABOUT_ROUTES,
                                          "points": points, "routes": found})
    print(f"{path}: {sum(len(r) for d in found.values() for r in d.values())} routes between {sum(map(len, found.values()))} pairs of airports; "
          f"{len(odd)} left out: {', '.join(sorted({w for o in odd for w in o[4]}))} not known")


def visual_points(source, country, aerodromes):
    v = source.visual_points()
    points = sorted(v["points"], key=lambda p: p["name"])
    if wrong := visual.point_faults(points, aerodromes):
        raise SystemExit("\n".join(wrong))
    path = write(country, "visual.json", {**{k: v[k] for k in ("country", "date", "source", "terms")}, **ABOUT_POINTS, "points": points})
    print(f"{path}: {len(points)} visual reference points; for aerodromes that are not in the gazetteer:",
          ", ".join(sorted({a for p in points for a in p["for"]} - set(aerodromes))) or "none")


def information(source, country):
    a = json.loads((ROOT / "data" / country / "airspace.json").read_text())
    areas, (squawks, ifr) = source.areas(), source.squawks()
    path = write(country, "information.json", {**{k: a[k] for k in ("country", "date", "source", "terms")}, **ABOUT_INFORMATION,
                                               "area": areas, "squawk": squawks, "ifr_squawk": ifr})
    print(f"{path}: {len(areas)} information areas, squawk codes of {len(squawks)} airports")


def main(country):
    source = importlib.import_module(country)
    airspace(source, country)
    information(source, country)
    routes(source, country)
    g = source.gazetteer()
    aerodromes, beacons = dict(sorted(g["aerodromes"].items())), sorted(g["beacons"], key=lambda b: (b["ident"], b["kind"]))
    visual_points(source, country, aerodromes)
    runways = [(a, n, r) for a, d in aerodromes.items() for n, r in d.get("runways", {}).items()]
    approaches = [(a, n, r, p) for a, n, r in runways for p in r.get("approaches", [])]
    lost = [f"{a} {n} from {i}" for a, n, r, p in approaches for i in p.get("from", [])
            if not any(b["ident"] == i and miles(b["at"], r["threshold"]) < FAR for b in beacons)]
    if lost:
        raise SystemExit(f"no such beacon near: {lost}")
    out = {"country": g["country"], "date": g["date"], "source": g["source"], "terms": g["terms"], **ABOUT,
           "ils_without_approach": [f"{a} {n}" for a, n, r in runways if "ils" in r and "approaches" not in r],
           "charts_not_read": g["charts_not_read"], "aerodromes": aerodromes, "beacons": beacons}
    print(f"{write(country, 'gazetteer.json', out)}: {len(aerodromes)} aerodromes, {len(runways)} runway directions, "
          f"{sum('ils' in r for *_, r in runways)} ILSs, {len(approaches)} approaches, {len(beacons)} beacons")
    print("ILS but no approach:", ", ".join(out["ils_without_approach"]) or "none")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    main(sys.argv[1])
