"""The routes that air traffic control prefers between the UK's airports, from NATS's Standard Route
Document: a spreadsheet, published with every edition of the AIP."""
import re
import xml.etree.ElementTree as ET
import zipfile

import uk_charts as charts
from aixm import first, lat_lon, read_features
from airspace import metres

SRD = charts.AIP.with_name(charts.AIP.name.replace("aip-", "srd-"))
IFP = charts.AIP.with_name(charts.AIP.name.replace("aip-", "ifp-"))
CELL = "{http://schemas.openxmlformats.org/spreadsheetml/2006/main}"
AIRPORT = re.compile("EG[A-Z]{2}")
# of a route, in this order; make_plans.py reads them
PARTS = ["departure", "low", "high", "route", "arrival", "rnav1", "notes"]
ABOUT = {
    "parts": ", ".join(PARTS), "departure": "the point at its end, which its name begins with",
    "levels": "'low' and 'high' are flight levels; low 0 is the lowest that its airways have",
    "route": "points, each after DCT (straight there) or the airway that leads to it",
    "arrival": "its name; it goes on from the last point of the route",
    "rnav1": "1 = only with it, -1 = only without", "notes": "their numbers in the document"}
RNAV1 = {453: 1, 452: -1}


def sheet(path, name=None):
    """The rows of a sheet, the first if it has no name, of the spreadsheet in a zip file: {column: text}."""
    with zipfile.ZipFile(path) as z:
        inner = next(n for n in z.namelist() if n.endswith(".xlsx"))
        with z.open(inner) as f, zipfile.ZipFile(f) as x:
            words = ["".join(t.text or "" for t in s.iter(CELL + "t")) for s in ET.fromstring(x.read("xl/sharedStrings.xml"))]
            names = [s.get("name") for s in ET.fromstring(x.read("xl/workbook.xml")).iter(CELL + "sheet")]
            for row in ET.fromstring(x.read(f"xl/worksheets/sheet{names.index(name) + 1 if name else 1}.xml")).iter(CELL + "row"):
                cells = {}
                for c in row.iter(CELL + "c"):
                    v = c.find(CELL + "v")
                    if v is not None:
                        cells[re.match("[A-Z]+", c.get("r"))[0]] = (words[int(v.text)] if c.get("t") == "s" else v.text or "").strip()
                yield cells


def _places():
    """{name: [(lat, lon), ...]} of all points and beacons."""
    out = {}
    for path in (charts.AIP, IFP):
        data = read_features(path)
        for kind in ("DesignatedPoint", "Navaid"):
            for p in data.get(kind, {}).values():
                name, at = first(p, "designator"), lat_lon(p, "location")
                if name and at and all(metres(at, q) > 2000 for q in out.setdefault(name, [])):
                    out[name].append(at)
    return out


def routes(airways, points):
    """{from: {to: [route, ...]}}, and where those of its points are that `points` does not have."""
    known, more, out, odd = _places(), {}, {}, []
    rows = sheet(SRD, "Routes")
    head = next(rows)
    if [head.get(c) for c in "ABCDEFGH"] != ["ADEP/Entry", "SID", "Min", "Max", "Route", "STAR", "ADES/Exit", "Remarks"]:
        raise SystemExit("the columns of the route document have changed")
    for r in rows:
        start, departure, low, high, way, arrival, end, remarks = (r.get(c, "") for c in "ABCDEFGH")
        if not (AIRPORT.fullmatch(start) and AIRPORT.fullmatch(end)):
            continue
        words = re.sub("<.*?>", " ", way).split()
        wrong = [w for w in words if w != "DCT" and w not in points and w not in airways and w not in known]
        stops = [w for w in [departure, *words] if w and w != "DCT" and w not in airways]
        if wrong or not low or not high or (departure and departure not in points and departure not in known):
            odd.append((start, end, departure, way, wrong))
            continue
        near = None
        for w in stops:
            if w not in points and w not in more:
                more[w] = [round(v, 6) for v in min(known[w], key=lambda p: metres(p, near) if near else 0)]
            near = points.get(w) or more[w]
        notes = sorted(map(int, re.findall(r"\d+", remarks)))
        out.setdefault(start, {}).setdefault(end, []).append(
            [departure, 0 if low == "MC" else int(low), int(high), " ".join(words), arrival, sum(RNAV1.get(n, 0) for n in set(notes)), notes])
    return out, dict(sorted(more.items())), odd
