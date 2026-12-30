"""The United Kingdom for tools/gazetteer.py: NATS's digital data set, and its ILS charts as read by
uk_charts.py. With the Channel Islands and the Isle of Man, which are in the same AIP."""
import re

import uk_charts as charts
from aixm import first, lat_lon, read_features
from gazetteer import known, miles
from nav import FOOT, airport_names, equipment, reach_miles, read_frequencies, read_runways

AIP = charts.AIP
SOURCE = ("(c) NATS, from the UK AIP: selected, converted and simplified from its digital data set, and read from its "
          "approach charts by program. NATS has not checked it and does not endorse it.")
TERMS = "https://nats-uk.ead-it.com/cms-nats/opencms/en/agb/"


def place(feature, *path):
    at = lat_lon(feature, *path or ("location",))
    return [round(v, 6) for v in at] if at else None


def feet(text):
    return round(float(text)) if text else None


def approach(chart):
    title = re.sub(r"INSTRUMENT APPROACH CHART|\([^()]*CAT[^()]*\)|RWY ?\d\d[LRC]?|\bICAO\b|[-–] *$", "", chart["title"])
    return known({
        "name": re.sub(r"[\s–-]+$|^[\s–-]+", "", " ".join(title.split())), "for": chart["classes"],
        "from": chart["from"], "out": {k or chart["classes"]: c for c, k in chart["outbound"]}, "then": chart["then"],
        "in": chart["inbound"], "final": [chart["final"], chart["level"]], "distances": chart["marks"],
        "heights": chart["table"], "dme_at_threshold": chart["zero"] if abs(chart["zero"]) >= 0.05 else None,
        "minima": chart["minima"], "missed": chart["missed"], "silent": chart["silent"], "notes": chart["notes"]})


def ils(navaid, parts):
    glide, dme = parts.get("Glidepath", {}), parts.get("DME", {})
    return known({
        "ident": first(navaid, "designator"), "mhz": float(first(parts["Localizer"], "frequency")),
        "localizer": place(parts["Localizer"]), "slope": float(first(glide, "slope", default=0)) or None,
        "rdh": feet(first(glide, "rdh")), "glide": place(glide), "dme": place(dme)})


def gazetteer():
    """What tools/gazetteer.py asks of a country."""
    charts.fetch()
    read, unread = charts.read(())
    data, runways, names = read_features(AIP), read_runways(AIP), airport_names(AIP)
    systems, beacons = {}, []
    for n in charts.navaids():
        parts = equipment(AIP, n)
        main = parts.get("VOR") or parts.get("NDB") or parts.get("DME")
        if "Localizer" in parts:
            systems[first(n, "runwayDirection")] = ils(n, parts)
        elif main:
            kinds = [k for k in ("VOR", "NDB", "DME") if k in parts]
            beacons.append(known({
                "ident": first(n, "designator"), "name": first(n, "name") or first(main, "name"), "kind": "/".join(kinds),
                "frequency": float(first(main, "frequency", default=0)) or None, "channel": first(parts.get("DME"), "channel"),
                "at": place(main), "miles": reach_miles(n, parts) if kinds != ["DME"] else None}))
    # those only on a chart (Luton's NDB); the others must be the same there
    for c in read.values():
        for ident, frequency, at in c["beacons"]:
            same = [b for b in beacons if b["ident"] == ident and miles(b["at"], at) < 1]
            if not same:
                print(f"{ident} {frequency:g}: only on the chart of {c['airport']} {c['runway']}")
                beacons.append({"ident": ident, "kind": "VOR" if frequency < 118 else "NDB", "frequency": frequency,
                                "at": [round(v, 6) for v in at]})
            elif not any(abs(b.get("frequency", frequency) - frequency) < 0.06 for b in same):
                raise SystemExit(f"{ident}: {frequency} on the chart of {c['airport']}, in the data set {same}")
    # the DME of a VOR is there on its own as well
    beacons = [b for b in beacons if b["kind"] != "DME" or not any(
        o is not b and o["ident"] == b["ident"] and "/DME" in o["kind"] and miles(o["at"], b["at"]) < 1 for o in beacons)]
    aerodromes = {}
    for i, a in data["AirportHeliport"].items():
        code = names[i]
        aerodromes[code] = known({
            "name": first(a, "name"), "at": place(a, "ARP"), "elevation": feet(first(a, "fieldElevation")),
            "variation": round(float(first(a, "magneticVariation", default=0)), 1),
            "transition": feet(first(a, "transitionAltitude")),
            "radio": [[f"{khz / 1000:.3f}", who] for khz, who in read_frequencies(AIP, code)]})
    for i, r in sorted(runways.items(), key=lambda r: r[1]["name"]):
        lon, lat = r["lonlat"]
        aerodromes[r["airport"]].setdefault("runways", {})[r["name"]] = known({
            "threshold": [round(lat, 6), round(lon, 6)], "elevation": round(r["z"] / FOOT), "course": r["bearing"],
            "length": round(r["length"]), "ils": systems.pop(i, None),
            "approaches": [approach(c) for c in read.values() if (c["airport"], c["runway"]) == (r["airport"], r["name"])]})
    if systems:
        raise SystemExit(f"ILSs without a runway: {[s['ident'] for s in systems.values()]}")
    return dict(country="United Kingdom", date=f"{charts.AIRAC[:4]}-{charts.AIRAC[4:6]}-{charts.AIRAC[6:]}",
                source=SOURCE, terms=TERMS, charts_not_read=unread, aerodromes=aerodromes, beacons=beacons)
