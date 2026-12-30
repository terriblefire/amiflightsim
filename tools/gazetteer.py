#!/usr/bin/env python3.11
"""Make the gazetteer of a country, data/<country>/gazetteer.json: its aerodromes, beacons and ILS
approaches. All countries have the same form; how to get at the data of one is in tools/<country>.py,
whose gazetteer() gives what is in main() below.

  gazetteer.py uk            (or `make gazetteer COUNTRY=uk`), for each new edition of its AIP"""
import importlib
import json
import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FAR = 40                        # miles from a runway to where its approach starts: more must be a mistake
ABOUT = {
    "warning": "For AmiFS only. May be wrong, and goes out of date. NEVER USE IT FOR REAL NAVIGATION.",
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


def main(country):
    g = importlib.import_module(country).gazetteer()
    aerodromes, beacons = dict(sorted(g["aerodromes"].items())), sorted(g["beacons"], key=lambda b: (b["ident"], b["kind"]))
    runways = [(a, n, r) for a, d in aerodromes.items() for n, r in d.get("runways", {}).items()]
    approaches = [(a, n, r, p) for a, n, r in runways for p in r.get("approaches", [])]
    lost = [f"{a} {n} from {i}" for a, n, r, p in approaches for i in p.get("from", [])
            if not any(b["ident"] == i and miles(b["at"], r["threshold"]) < FAR for b in beacons)]
    if lost:
        raise SystemExit(f"no such beacon near: {lost}")
    out = {"country": g["country"], "date": g["date"], "source": g["source"], "terms": g["terms"], **ABOUT,
           "ils_without_approach": [f"{a} {n}" for a, n, r in runways if "ils" in r and "approaches" not in r],
           "charts_not_read": g["charts_not_read"], "aerodromes": aerodromes, "beacons": beacons}
    path = ROOT / "data" / country / "gazetteer.json"
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text(out) + "\n")
    print(f"{path.relative_to(ROOT)}: {len(aerodromes)} aerodromes, {len(runways)} runway directions, "
          f"{sum('ils' in r for *_, r in runways)} ILSs, {len(approaches)} approaches, {len(beacons)} beacons")
    print("ILS but no approach:", ", ".join(out["ils_without_approach"]) or "none")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    main(sys.argv[1])
