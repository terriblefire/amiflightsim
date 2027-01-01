"""The UK's flight information areas, from two charts of the AIP, and the squawk codes that its units give out, from NATS's
list of them: for tools/gazetteer.py."""
import re

import pypdfium2
import shapely

import uk_charts as charts
from aixm import first, read_features
from airspace import outline
from apt import read_airports
from nav import CALLS, GLOBE, airport_names
from uk_routes import sheet

CODES = charts.AIP.with_name(charts.AIP.name.replace("aip-", "ssr-"))
# the service, what it is on the chart index, and its code in the list
SERVICES = [("SCOTTISH", "SCOTTISH ACC - FIS SECTORS", "Scottish FIS"), ("LONDON", "LONDON ACC - FIS SECTORS", "London AC (Swanwick) FIS")]
AREA = re.compile(r"(1[123]\d\.\d{3}) \((Control/)?Information Sector\) Available")
POINT = r"\d{6}[NS] \d{7}[EW]"
LEVELS = r"(SFC|FL ?\d+) ?- ?(?:SFC ?- ?)?FL ?(\d+)"


def _degrees(text):
    lat, lon = text.split()
    value = [int(v[:-5]) + int(v[-5:-3]) / 60 + int(v[-3:-1]) / 3600 for v in (lat, lon)]
    return [round(-v if t[-1] in "SW" else v, 6) for v, t in zip(value, (lat, lon))]


def _edge(text):
    """Points, and arcs as in airspace.json."""
    out, arc = [], None
    for m in re.finditer(rf"({POINT})|(anti)?-?clockwise arc of circle radius (\d+) ?NM cent(?:red|ered) on ({POINT})", text):
        if m[3]:
            arc = {"round": _degrees(m[4]), "miles": int(m[3])}, m[2]
            continue
        at = _degrees(m[1])
        if arc:
            part, back = arc
            a, b = (GLOBE.inv(*part["round"][::-1], *p[::-1])[0] % 360 for p in (out[-1], at))
            part.update({"from": round(a, 4), "to": round(b - 360 * (b > a) if back else b + 360 * (b < a), 4)})
            out.append(part)
            arc = None
        out.append(at)
    return out[:-1] if out[0] == out[-1] else out


def _chart(title):
    index = charts.get(charts.CHARTS / "enr-6.html", charts.SITE + "html/eAIP/EG-ENR-6-en-GB.html").read_text()
    name = re.search(re.escape(title) + r".*?graphics/(\d+\.pdf)", index, re.S)[1]
    page = pypdfium2.PdfDocument(charts.get(charts.CHARTS / name, f"{charts.SITE}graphics/{name}"))[0]
    text = page.get_textpage().get_text_range().replace("\r", "").replace("\ufffe", "-").replace("\u2013", "-")
    return re.sub(r"[ \t\xa0]+", " ", text)


def areas():
    """By day: some change hands at night, and AmiFS has no night. The lower ones first."""
    codes = {row.get("F"): row["B"] for row in sheet(CODES) if row.get("F") in [s[2] for s in SERVICES]}
    out = []
    for service, title, code in SERVICES:
        text = _chart(title)
        heads = list(AREA.finditer(text))
        for m, after in zip(heads, [h.start() for h in heads[1:]] + [len(text)]):
            body = text[m.start():after]
            if words := re.search(r"available FL ?(\d+) and below", body):
                parts = [(0, int(words[1]), body)]
            else:
                at = [(a.start(), a) for a in re.finditer(r"Available [^\n]*", body)]
                parts = []
                for (start, a), end in zip(at, [s for s, _ in at[1:]] + [len(body)]):
                    line = a[0].split(" and 2000")[0]
                    if line.startswith("Available 2000"):
                        continue                # only at night
                    above = re.search(r"Above FL ?(\d+) ?- ?FL ?(\d+)", line)
                    low, high = (above or re.search(LEVELS, line)).groups()
                    parts.append((0 if low == "SFC" else int(re.sub(r"\D", "", low)), int(high), body[start:end]))
            for low, high, words in parts:
                edge = _edge(words)
                if not shapely.Polygon(outline(edge)).is_valid or len(edge) < 4:
                    raise SystemExit(f"{service} information {m[1]}: its edge crosses itself")
                out.append({"service": service, "mhz": float(m[1]), "control": bool(m[2]) and service == "SCOTTISH",
                            "squawk": codes[code], "low": low * 100, "high": high * 100, "edge": edge})
    return out


def _places():
    """{how a unit calls itself: airports}: those of NATS, and the air force's by name."""
    data, names, out = read_features(charts.AIP), airport_names(charts.AIP), {}
    for service in data["AirTrafficControlService"].values():
        for call in service.get("call-sign", []):
            words = first(call, "CallsignDetail", "callSign", default="").upper().split()
            if len(words) > 1 and words[-1] in CALLS:
                out.setdefault(" ".join(words[:-1]), set()).update(names[a] for a in service.get("clientAirport", []) if names.get(a))
    for a in read_airports(charts.ROOT / "cache/apt.dat.gz", lambda name: True):
        if a.icao.startswith("EG") and a.name.upper().startswith("RAF "):
            out.setdefault(a.name.upper(), set()).add(a.icao)
    return {k: sorted(v) for k, v in out.items() if v}


def squawks():
    """What each airport gives to those by eye who only want to be known ("basic"), and to others ("from", "to"); and those
    for flights by instruments anywhere."""
    places, airports, ifr = _places(), {}, []
    for row in list(sheet(CODES))[1:]:
        what = " ".join((row.get("F") or "").split())
        codes = re.fullmatch(r"\*?([0-7]{4})(?:-([0-7]{4}))?", row.get("D") or "")
        if not codes or row.get("H"):           # H: for those who only listen
            continue
        low, high = codes[1], codes[2] or codes[1]
        if what == "Assigned by CCAMS" and row.get("A") != "*":
            ifr.append([low, high])
        # Aberdeen (Sumburgh Approach), TC Thames (London City Airport Conspicuity)
        if inner := re.fullmatch(r"[\w ]+ \((?:London )?([\w ]+ (?:Approach|Airport Conspicuity))\)", what):
            what = inner[1]
        if re.search(r"off-?shore|helicopter|ambulance|zone|lars west|lars north|lars east|procedur|\bifr\b|uas|tower|barton|gnss|rnp|area", what, re.I):
            continue
        units = [u.strip() for u in what.upper().replace("TC ", "").split("/")] if what.startswith("TC ") else [what.upper()]
        for unit in units:
            name = max((p for p in places if re.match(re.escape(p) + r"\b", unit)), key=len, default=None)
            for icao in places.get(name, []):
                a = airports.setdefault(icao, {})
                if row.get("A") == "*":
                    if re.search(r"conspic|basic service|vfr", what, re.I):
                        a.setdefault("basic", low)
                elif high > low and int(high, 8) - int(low, 8) > int(a.get("to", "0"), 8) - int(a.get("from", "0"), 8):
                    a.update({"from": low, "to": high})
    return {k: v for k, v in sorted(airports.items()) if v}, ifr
