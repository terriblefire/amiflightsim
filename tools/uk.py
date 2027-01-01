"""The United Kingdom for tools/gazetteer.py: NATS's digital data set, and its ILS charts as read by
uk_charts.py. With the Channel Islands and the Isle of Man, which are in the same AIP."""
import csv
import io
import re
import xml.etree.ElementTree as ET
import zipfile

import uk_charts as charts
from uk_routes import ABOUT as ABOUT_ROUTES, routes  # noqa: F401: for gazetteer.py
from uk_services import areas, squawks  # noqa: F401: the same
import shapely
import shapely.ops

from airspace import KINDS, metres
from aixm import HREF, first, lat_lon, read_features
from gazetteer import known, miles
from nav import EMERGENCY, FOOT, airport_names, equipment, reach_miles, read_frequencies, read_runways

AIP = charts.AIP
DATE = f"{charts.AIRAC[:4]}-{charts.AIRAC[4:6]}-{charts.AIRAC[6:]}"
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
    return dict(country="United Kingdom", date=DATE,
                source=SOURCE, terms=TERMS, charts_not_read=unread, aerodromes=aerodromes, beacons=beacons)


def _degrees(text):
    """514645N, 0001328.25W"""
    m = re.fullmatch(r"(\d{2}|\d{3})([0-5]\d)([0-5]\d(?:\.\d+)?)([NSEW])", text.strip())
    if not m or (len(m[1]) == 2) != (m[4] in "NS"):
        raise SystemExit(f"not a position: {text}")
    return round((int(m[1]) + int(m[2]) / 60 + float(m[3]) / 3600) * (-1 if m[4] in "SW" else 1), 6)


def visual_points():
    """What tools/gazetteer.py asks of a country, too: NATS's list of visual reference points."""
    path = max((charts.ROOT / "cache").glob("vrp-*.zip"))          # the latest
    with zipfile.ZipFile(path) as z:
        rows = csv.DictReader(io.StringIO(z.read(next(n for n in z.namelist() if n.endswith(".csv"))).decode("utf-8-sig")))
    out = [{"name": " ".join(r["VRP name"].split()), "at": [_degrees(r["Latitude"]), _degrees(r["Longitude"])],
            "for": [c.strip() for c in r["ICAO Code"].split(",")]} for r in rows]
    day = path.stem.removeprefix("vrp-")
    return dict(country="United Kingdom", date=f"{day[:4]}-{day[4:6]}-{day[6:]}",
                source="(c) NATS, from the UK's list of visual reference points: converted and selected. NATS has not "
                       "checked it and does not endorse it.", terms=TERMS, points=out)


def _kind(a):
    """As in airspace.KINDS; None for what does not concern a pilot here: areas for drones, for planning
    flights, for gas and kites, and those that cover all of the country."""
    kind, name = first(a, "type"), first(a, "name", default="")
    if kind == "R" and re.match(r"EGR\dU", first(a, "designator")):
        return None
    if kind == "RAS":
        if name.endswith("LOCAL FLYING ZONE"):
            return "LFZ"
        return next((k for k in ("ATZ", "TMZ", "RMZ") if re.search(rf"\b{k}\b", name)), None)
    kind = kind.removeprefix("OTHER:")
    return kind if kind in KINDS else None


def _controllers():
    """{airspace: (who answers, MHz)}: the first that is given."""
    data, out = read_features(AIP), {}
    for kind in ("AirTrafficControlService", "InformationService", "AirTrafficManagementService"):
        for service in data[kind].values():
            who = first(service, "call-sign", "CallsignDetail", "callSign")
            channels = [data["RadioCommunicationChannel"].get(c, {}) for c in service.get("radioCommunication", [])]
            mhz = [float(first(c, "frequencyTransmission", default=0)) for c in channels]
            mhz = [m for m in mhz if 118 <= m < 137 and round(m * 1000) != EMERGENCY]
            for a in service.get("clientAirspace", []) if who and mhz else []:
                out.setdefault(a, (who, mhz[0]))
    return out


def _limit(volume, which):
    """In feet, flight levels too; the second is what it is above."""
    value, unit = first(volume, which + "Limit"), first(volume, which + "Limit_uom")
    if value is None:
        return None
    above = {"SFC": "ground", "MSL": "sea", "STD": "level"}[first(volume, which + "LimitReference")]
    return [round(float(value)) * (100 if unit == "FL" else 1), above]


def _segments(curve):
    """The parts of an edge, in the order they come: read_features() does not keep that."""
    out = []
    for segments in (e for e in curve.iter() if e.tag.endswith("}segments")):
        for part in segments:
            at = [[float(v) for v in p.text.split()] for p in part.iter() if p.tag.endswith("}pos")]
            number = {e.tag.split("}")[1]: e for e in part}
            if "radius" not in number:
                out += [p for i, p in enumerate(at) if (i or not out or p != out[-1])]
                continue
            unit = {"[nmi_i]": 1, "m": 1 / 1852, "km": 1 / 1.852, "[ft_i]": 0.3048 / 1852}[number["radius"].get("uom")]
            arc = {"round": at[0], "miles": round(float(number["radius"].text) * unit, 4)}
            if "startAngle" in number:
                arc |= {"from": round(float(number["startAngle"].text), 3), "to": round(float(number["endAngle"].text), 3)}
            out.append(arc)
    return out


def _between(border, a, b):
    """The stretch of a border or coast from near a to near b."""
    line = shapely.LineString(border)
    i, j = (line.project(shapely.Point(p)) for p in (a, b))
    part = [list(p) for p in shapely.ops.substring(line, i, j).coords]      # backwards if i > j
    if max(metres(part[0], a), metres(part[-1], b)) > 1000:
        raise SystemExit(f"the border is not near {a} or {b}")
    return part


def _airways():
    """{name: [from, to, lowest, highest]...} and where the points are."""
    data = read_features(AIP)
    routes, points = {}, {}
    for s in data["RouteSegment"].values():
        ends = []
        for end in ("start", "end"):
            at = first(s, end, "EnRouteSegmentPoint")
            point = data["DesignatedPoint"].get(first(at, "pointChoice_fixDesignatedPoint")) \
                or data["Navaid"][first(at, "pointChoice_navaidSystem")]
            ends.append(first(point, "designator"))
            points[ends[-1]] = place(point)
        r = data["Route"][first(s, "routeFormed")]
        name = "".join(first(r, k, default="") for k in ("designatorPrefix", "designatorSecondLetter", "designatorNumber"))
        routes.setdefault(name, []).append([*ends, _limit(s, "lower"), _limit(s, "upper")])
    return {k: _in_order(v) for k, v in sorted(routes.items())}, dict(sorted(points.items()))


def _in_order(legs):
    """From one end of the airway to the other; there may be gaps."""
    left, out = sorted(legs), []
    while left:
        ends = {g[1] for g in left}
        leg = next((g for g in left if out and g[0] == out[-1][1]), None) or next((g for g in left if g[0] not in ends), left[0])
        left.remove(leg)
        out.append(leg)
    return out


def airspace():
    """What tools/gazetteer.py asks of a country, too."""
    borders, edges = {}, {}
    with zipfile.ZipFile(AIP) as z, z.open(next(n for n in z.namelist() if "_FULL_" in n and n.endswith(".xml"))) as f:
        for _, e in ET.iterparse(f):
            if e.tag.endswith("}hasMember"):
                for feature in e:
                    kind = feature.tag.split("}")[1]
                    if kind in ("Airspace", "GeoBorder"):
                        ident = next(c.text.strip() for c in feature if c.tag.endswith("}identifier"))
                        if kind == "GeoBorder":
                            borders[ident] = _segments(feature)
                        else:
                            edges[ident] = [c.attrib[HREF].removeprefix("urn:uuid:") if HREF in c.attrib else _segments(c)
                                            for c in feature.iter() if c.tag.endswith("}curveMember")]
                e.clear()
    out, controllers = [], _controllers()
    for ident, a in read_features(AIP)["Airspace"].items():
        if not (kind := _kind(a)):
            continue
        parts = [p for p in edges[ident] if p]
        edge = []
        for i, part in enumerate(parts):
            if isinstance(part, str):
                part = _between(borders[part], parts[i - 1][-1], parts[(i + 1) % len(parts)][0])
            edge += [p for p in part if not edge or p != edge[-1]]
        if len(edge) > 1 and edge[0] == edge[-1]:
            edge.pop()
        volume = first(a, "geometryComponent", "AirspaceGeometryComponent", "theAirspaceVolume", "AirspaceVolume")
        out.append(known({
            "ident": first(a, "designator"), "name": first(a, "name"), "kind": kind,
            "class": first(a, "class", "AirspaceLayerClass", "classification"),
            **dict(zip(("control", "mhz"), controllers.get(ident, ()))), "low": _limit(volume, "lower"), "high": _limit(volume, "upper"),
            "edge": [p if isinstance(p, dict) else [round(v, 5) for v in p] for p in edge]}))
    airways, points = _airways()
    return dict(country="United Kingdom", date=DATE, source=SOURCE, terms=TERMS, airspace=out, airways=airways, points=points)
