#!/usr/bin/env python3.11
"""The UK's ILS approach charts, from the AIP on the web.

  uk_charts.py fetch            download the chart of every ILS in the UK into cache/
  uk_charts.py read [CODE...]   read them all, or these airports', into cache/, and say what is wrong
  uk_charts.py show FILE.pdf    the text of one, with where it is

What is read from a chart must agree with the rest of the chart and with the digital data set.
NATS does not allow the charts to be passed on as they are: they stay in cache/."""
import concurrent.futures
import ctypes
import html
import json
import math
import re
import statistics
import sys
import urllib.error
import urllib.request
from functools import lru_cache
from pathlib import Path

import pypdfium2
import pypdfium2.raw as pdfium

sys.path.insert(0, str(Path(__file__).resolve().parent))
from aixm import first, lat_lon, read_features  # noqa: E402
from gazetteer import miles  # noqa: E402
from nav import FOOT, MILE, equipment, read_runways  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
AIRAC = re.search(r"^airac=(\d{8})", (ROOT / "tools/fetch.sh").read_text(), re.M)[1]
AIP = ROOT / f"cache/aip-{AIRAC}.zip"
CHARTS = ROOT / f"cache/charts-{AIRAC}"
SITE = f"https://www.aurora.nats.co.uk/htmlAIP/Publications/{AIRAC[:4]}-{AIRAC[4:6]}-{AIRAC[6:]}-AIRAC/"
AT_ONCE = 4                     # downloads: it is somebody else's server


def get(path, url):
    """The file, downloaded if it is not there yet."""
    if not path.exists():
        for left in (2, 1, 0):
            try:
                request = urllib.request.Request(url, headers={"User-Agent": "scenery-converter/1.0"})
                with urllib.request.urlopen(request, timeout=60) as r:
                    data = r.read()
                break
            except (urllib.error.URLError, TimeoutError) as e:
                if not left or getattr(e, "code", 0) == 404:
                    raise SystemExit(f"cannot fetch {url}: {e}")
        part = path.with_suffix(".part")
        part.write_bytes(data)
        part.rename(path)
    return path


@lru_cache(None)
def navaids():
    """All beacons and ILSs of the data set. It has parts that belong to none (Northolt's ILS, an NDB):
    they get one here, an ILS with the parts near it, at the nearest runway of the name in its remarks."""
    data, runways = read_features(AIP), read_runways(AIP)
    out = list(data["Navaid"].values())
    used = {first(c, "NavaidComponent", "theNavaidEquipment") for n in out for c in n.get("navaidEquipment", [])}
    loose = {k: {i: f for i, f in data[k].items() if i not in used} for k in ("Localizer", "Glidepath", "DME", "VOR", "NDB")}

    def navaid(ids, feature, **more):
        return {"designator": feature["designator"], **more,
                "navaidEquipment": [{"NavaidComponent": [{"theNavaidEquipment": [i]}]} for i in ids]}

    for i, f in loose["Localizer"].items():
        at = lat_lon(f, "location")
        near = [j for k in ("Glidepath", "DME") for j, g in loose[k].items() if miles(at, lat_lon(g, "location")) < 3]
        for j in near:
            loose["DME"].pop(j, None)
        name = re.search(r"RWY ?(\d\d[LRC]?)", json.dumps(f.get("annotation", "")))
        runway = min((r for r in runways if name and runways[r]["name"] == name[1]), default=None,
                     key=lambda r: miles(at, runways[r]["lonlat"][::-1]))
        if runway and miles(at, runways[runway]["lonlat"][::-1]) < 3:
            out.append(navaid([i, *near], f, type=["ILS"], runwayDirection=[runway]))
        else:
            print(f"ILS {first(f, 'designator')}: no runway for it")
    return out + [navaid([i], f, type=[k]) for k in ("VOR", "NDB", "DME") for i, f in loose[k].items()]


def ils_runways():
    """{(airport, runway): what the data set knows of it} for all with a localizer."""
    runways, out = read_runways(AIP), {}
    for n in navaids():
        if (first(n, "type") or "").startswith("ILS") and (r := runways.get(first(n, "runwayDirection"))):
            glide = equipment(AIP, n).get("Glidepath", {})
            out[r["airport"], r["name"]] = dict(
                ident=first(n, "designator"), threshold=r["z"] / FOOT, bearing=r["bearing"],
                slope=float(first(glide, "slope", default=0)), rdh=float(first(glide, "rdh", default=0)))
    return out


def ils_charts(airport):
    """[(title, address)] of the airport's ILS charts, from its page."""
    page = get(CHARTS / f"{airport}.html", f"{SITE}html/eAIP/EG-AD-2.{airport}-en-GB.html").read_text("utf-8", "replace")
    out, title = [], ""
    for text, link in re.findall(r"([^<>]+)|<a[^>]*href=\"[^\"]*graphics/(\d+\.pdf)", page):
        text = " ".join(html.unescape(text).split())
        if "CHART" in text.upper():
            title = text
        elif link and title:
            # "direct arrivals" are other ways to get to the approach on the airport's main chart
            if re.search(r"INSTRUMENT APPROACH.*\bILS", title, re.I) and "DIRECT" not in title.upper():
                out.append((title, link))
            title = ""
    return out


def fetch():
    CHARTS.mkdir(parents=True, exist_ok=True)
    wanted = ils_runways()
    airports = sorted({a for a, _ in wanted})
    with concurrent.futures.ThreadPoolExecutor(AT_ONCE) as pool:
        found = dict(zip(airports, pool.map(ils_charts, airports)))
        list(pool.map(lambda link: get(CHARTS / link, f"{SITE}graphics/{link}"),
                      [link for charts in found.values() for _, link in charts]))
    (CHARTS / "index.json").write_text(json.dumps(found, indent=1))
    titled = {(a, r) for a, charts in found.items() for t, _ in charts for r in re.findall(r"\b\d\d[LRC]?\b", t.split("RWY", 1)[-1])}
    print(f"{len(wanted)} ILS runways at {len(airports)} airports, {sum(map(len, found.values()))} charts")
    print("no chart for:", ", ".join(" ".join(w) for w in sorted(set(wanted) - titled)) or "none")
    print("charts of other runways:", ", ".join(" ".join(w) for w in sorted(titled - set(wanted))) or "none")


class Text:
    """A run of words on a chart: x, y (from the top) of its start, and right, its end."""

    def __init__(self, c, x, y, right):
        self.text, self.x, self.y, self.right = c, x, y, right
        self.end = None                         # where the last letter is, if it is not level


def letters(path):
    """[(letter, x, y from the top, right end, degrees clockwise)] of all that shows on a chart. The
    white edge around some numbers is text too, at times with the value of an older chart. (If it is
    the same, pdfium only gives one of the two.)"""
    page = pypdfium2.PdfDocument(path)[0]
    high, t = page.get_height(), page.get_textpage()
    x, y = ctypes.c_double(), ctypes.c_double()
    color = [ctypes.c_uint() for _ in range(4)]
    out, edges = [], []
    for i in range(t.count_chars()):
        c = chr(pdfium.FPDFText_GetUnicode(t, i))
        pale = pdfium.FPDFText_GetFillColor(t, i, *color) and min(v.value for v in color[:3]) >= PALE
        if c > " " and c != "\xa0":
            pdfium.FPDFText_GetCharOrigin(t, i, x, y)
            (edges if pale else out).append((c, x.value, high - y.value, t.get_charbox(i, loose=True)[2],
                        round(math.degrees(pdfium.FPDFText_GetCharAngle(t, i))) % 360))
    lone = [e for e in edges if not any(abs(e[1] - c[1]) < 1 and abs(e[2] - c[2]) < 1 for c in out)]
    return out + lone


def runs(placed, apart, space):
    """Join letters (y, x, right, letter) on a line into runs, with gaps less than `apart`."""
    lines = []
    for y, x, right, c in sorted(placed):
        line = next((n for n in lines[:-13:-1] if abs(n[0][0] - y) < 1.2), None)
        if line is None:
            lines.append(line := [])
        # bold is sometimes the same letter printed twice
        if not any(c == k[3] and abs(x - k[1]) < 0.8 for k in line):
            line.append((y, x, right, c))
    out = []
    for line in lines:
        run = None
        for y, x, right, c in sorted(line, key=lambda c: c[1]):
            if run and -3 < x - run.right < apart:
                run.text += " " * (x - run.right > space) + c
                run.right = right
            else:
                out.append(run := Text(c, x, y, right))
    return out


def read_text(path):
    """The level text of a chart, from the top, as runs. The charts' own spaces cannot be relied on."""
    return runs([(y, x, right, c) for c, x, y, right, angle in letters(path) if angle == 0], 3.2, 0.7)


def read_sloping(path):
    """The text along the lines of the drawing: runs without spaces, placed where they begin. The
    letters can be tilted differently from their line, but come in order."""
    out, last = [], None
    for c, x, y, right, angle in letters(path):
        if last and math.dist(last, (x, y)) < 8:
            out[-1].text += c
            out[-1].end = x, y
        elif angle:
            out.append(Text(c, x, y, right))
        else:
            last = None
            continue
        last = x, y
    return out


class Unread(Exception):
    """Why a chart, or a part of it, cannot be read."""


ALTITUDE = r"(\d{2,5}) ?\((\d{1,5})\)"         # above the sea (above the threshold)


PALE = 180                      # red, green and blue of what is not to be seen
OFFSET = 6                      # degrees: the most between an ILS and its runway
ROUNDED = 10                    # feet: altitudes and heights in tables


def find(texts, pattern, what):
    for t in texts:
        if m := re.search(pattern, t.text):
            return t, m
    raise Unread(f"no {what}")


def right_of(texts, label):
    return sorted((t for t in texts if abs(t.y - label.y) < 3 and t.x > label.right - 1), key=lambda t: t.x)


def numbers(texts, label, pattern):
    """All that match in the rest of the label's row."""
    return re.findall(pattern, "  ".join(t.text for t in right_of(texts, label)))


def paragraph(texts, inside):
    """All lines of the block of text that this run is in: they have the same left edge, and there can
    be some space between paragraphs."""
    lines = {}
    for t in texts:
        lines.setdefault(next((k for k in lines if abs(k - t.y) < 1.5), t.y), []).append(t)
    rows = []                                   # (y, words) of those that start at the edge
    for y in sorted(lines):
        words, end = [], inside.x
        for t in sorted(lines[y], key=lambda t: t.x):
            if t.x > inside.x - 3 and t.x - end < (8 if words else 4):
                words.append(t.text)
                end = t.right
        if words:
            rows.append((y, " ".join(words)))
    at = next(i for i, (y, _) in enumerate(rows) if abs(y - inside.y) < 1.5)
    a = b = at
    while a and rows[a][0] - rows[a - 1][0] < 15:
        a -= 1
    while b + 1 < len(rows) and rows[b + 1][0] - rows[b][0] < 15:
        b += 1
    return spaced(" ".join(w for _, w in rows[a:b + 1]))


def spaced(text):
    """With the spaces that get lost where bold begins or ends."""
    for gap in (r"(?<=[a-z,.)])(?=[A-Z]{2}|I-)", r"(?<=[a-z]{2})(?=\d)|(?<=At)(?=\d)", r"(?<=\d)(?=[a-z])", r"(?<=[A-Z]{2})(?=[a-z])",
                r"(?<=[A-Z]{2})(?=DME)", r"(?<=DME)(?=\d)", r"(?<=I-[A-Z]{3})(?=D\d)", r"(?<=[A-Z]{3})(?=R\d{3})",
                r"(?<=ahead)(?=not)", r"(?<=[:.])(?=[A-Z][a-z])", r"(?<=[\d)])(?=if )"):
        text = re.sub(gap, " ", text)
    return " ".join(text.split())


def altitudes(texts, threshold):
    """[(altitude, height, run)] of 2000(1900), or with the height below the altitude."""
    out = [(int(a), int(h), t) for t in texts for a, h in re.findall(ALTITUDE, t.text)]
    for t in texts:
        if re.fullmatch(r"\d{3,5}", t.text):
            out += [(int(t.text), int(u.text[1:-1]), t) for u in texts if re.fullmatch(r"\(\d{3,5}\)", u.text)
                    and 3 < u.y - t.y < 9 and abs(u.x + u.right - t.x - t.right) < 16]
    return [(a, h, t) for a, h, t in out if abs(a - h - threshold) <= ROUNDED]


def read_chart(path, known):
    """What one chart says. known: the runway in the data set."""
    texts = read_text(path)
    out = {}
    label, _ = find(texts, r"THR ELEV", "threshold elevation")
    out["threshold"] = threshold = int(numbers(texts, label, r"-?\d+")[0])
    label, _ = find(texts, r"TRANSITION ALT", "transition altitude")
    label, m = find([t for t in texts if 0 <= t.y - label.y < 14 and t.x > label.x - 3], r"(\d{4,5})", "transition altitude")
    out["transition"] = int(m[1])
    label, m = find(texts, r"RDH ?(\d+)", "reference datum height")
    out["rdh"], top = int(m[1]), label.y - 2
    foot, _ = find([t for t in texts if t.y > label.y], r"Aircraft Category", "table of categories")
    side = [t for t in texts if top < t.y < foot.y - 3]
    _, m = find(side, r"GLIDE ?PATH ?(\d(?:\.\d+)?) ?°", "glide path")
    out["slope"] = float(m[1])
    per_mile = math.tan(math.radians(out["slope"])) * MILE / FOOT
    # the table of altitudes: there is none if the ILS has no DME
    above = [t for t in texts if label.y - 36 < t.y < label.y - 3]
    zero, table, miles = 0.0, [], []
    if any("PROFILE" in t.text for t in above):
        label, _ = find(above, r"^ALT ?\(", "row of altitudes")
        table = [(int(a), int(h)) for a, h in numbers(texts, label, ALTITUDE)]
        label, m = find([t for t in above if 6 < label.y - t.y < 15 and t.x < label.right],
                        r"^NM$|\bI ?- ?([A-Z]{2,3})\b", "row of distances")
        if m[1]:
            out["ident"] = "I" + m[1]
        miles = [float(d) for d in numbers(texts, label, r"(\d+(?:\.\d+)?)(?: ?\([\w.]+\))?")]
        if len(miles) != len(table) or len(miles) < 2:
            raise Unread(f"{len(miles)} distances but {len(table)} altitudes")
        zero = statistics.median(d - (h - out["rdh"]) / per_mile for d, (_, h) in zip(miles, table))
    out["zero"] = round(zero, 2)                # what the DME reads at the threshold
    # a step on the way down, not where the descent begins
    steps = [int(a) for t in right_of(texts, label) if "SDF" in t.text
             for u in texts if 6 < u.y - t.y < 15 and abs(u.x + u.right - t.x - t.right) < 20
             for a, _ in re.findall(ALTITUDE, u.text)] if table else []
    out["table"] = [(d, a) for d, (a, _) in zip(miles, table)]
    box = next((t for t in side if re.search(r"climb", t.text, re.I)), None)
    if not box:
        raise Unread("no go-around")
    text = paragraph(side, box)
    # without a radio one cannot be told where to go
    out["missed"], _, out["silent"] = (p.strip() for p in re.sub(r"\b(RCF|RADIO FAILURE):", "\0", text).partition("\0"))
    # where the level leg meets the slope: the pair of a distance and a height that lie on it.
    # The distances are in a row under the ground, with the threshold's 0
    axis = [t for t in side if re.fullmatch(r"0|THR", t.text) and t.y > foot.y - 40]
    marks = sorted({float(d) for t in side for d in re.findall(r"(?:^|\s)D ?(\d+(?:\.\d+)?)\b", t.text)
                    if t.y > foot.y - 40 and not re.search("[()]", t.text)} |
                   {float(t.text) for t in side if re.fullmatch(r"\d+(\.\d+)?", t.text)
                    and any(abs(t.y - a.y) < 2 for a in axis)} - {0.0})
    gp = [t for t in side if t.text == "GP"]
    levels = {(a, h) for a, h, t in altitudes(side, threshold)
              if a not in steps and not any(0 < t.y - g.y < 9 and abs(t.x - g.x) < 25 for g in gp)}
    # with two (London City) the nearer is that of the full procedure. Jersey's is 70 feet off its slope
    pairs = sorted((d, off, a) for d in marks for a, h in levels
                   if (off := abs(h - out["rdh"] - (d - zero) * per_mile)) < 75)
    if not pairs:
        raise Unread(f"no final approach fix: distances {marks}, levels {sorted(levels)}")
    out["final"], _, out["level"] = pairs[0]
    out["fixes"] = [(d, a) for d, _, a in pairs]
    out["marks"], out["levels"] = marks, sorted(a for a, _ in levels)
    # the lowest one may go without seeing the runway, in the first row: with the usual climb after it
    low = [(int(a), int(h), t) for t in texts if foot.y < t.y < foot.y + 24 for a, h in re.findall(ALTITUDE, t.text)]
    columns = {t.text: t for t in right_of(texts, foot) if re.fullmatch("[A-D]", t.text)}
    out["minima"], out["notes"] = {}, []        # notes: what is misprinted
    for k, c in columns.items():
        for a, h, t in low:
            if t.y - min(m[2].y for m in low) < 1.5 and abs(t.x + t.right - c.x - c.right) < 24:
                if abs(a - h - threshold) > ROUNDED:
                    out["notes"].append(f"minimum for {k}: the chart has {a}({h}), {threshold + h} would agree")
                    a = threshold + h
                out["minima"][k] = a
    out["classes"] = "".join(columns)
    # courses are magnetic, and written along the lines
    sloping = read_sloping(path)
    _, m = find(sloping, r"VAR(\d+(?:\.\d+)?)°?([EW])", "magnetic variation")
    out["variation"] = float(m[1]) * (1 if m[2] == "E" else -1)
    inbound = known["bearing"] - out["variation"]
    tracks = []
    # (?!\.): R242.9 is a place on a radial. All tracks in the text of the go-around belong to that
    away = {int(c) for c in re.findall(r"(?<!\d)\d{3}(?=°)|(?<=\bR)\d{3}(?!\.)", text)}
    # which aircraft a track is for can be a text of its own, before or after it
    classes, plain = [], []
    for t in sloping + side:
        if top < t.y < foot.y - 25:
            cats = re.search(r"(?:AT|^T) ?([A-D](?:, ?[A-D])*)", t.text)
            numbers_here = re.findall(r"(?<![\d.])([0-3]\d\d) ?(?:°|(?=CAT))|R([0-3]\d\d)(?![\d.])", t.text)
            for number in numbers_here:
                tracks.append([int(number[0] or number[1]), re.sub("[, ]", "", cats[1]) if cats else ""])
                if not cats:
                    plain.append((t, tracks[-1]))
            if cats and not numbers_here:
                classes.append((t, re.sub("[, ]", "", cats[1])))

    def gap(a, b):
        return min(math.dist(p.end or (p.right, p.y), (q.x, q.y)) for p, q in ((a, b), (b, a)))

    for _, i, k in sorted((gap(t, c), i, k) for i, (t, _) in enumerate(plain) for k, (c, _) in enumerate(classes)
                          if gap(t, c) < 20):
        if classes[k] and not plain[i][1][1]:
            plain[i][1][1] = classes[k][1]
            classes[k] = None

    def apart(a, b):
        return abs((a - b + 180) % 360 - 180)

    out["inbound"] = min((c for c, _ in tracks), key=lambda c: apart(c, inbound), default=None)
    # out from the beacon to where one turns back: not more than so far from the reverse of the way in
    # Cambridge has these in a box on the map
    tracks += [(int(m[2]), re.sub("[, ]", "", m[1])) for t in texts
               if (m := re.search(r"CAT ?([A-D](?:, ?[A-D])*) QDR (\d{3})", t.text))]
    tracks = sorted({(c, k) for c, k in tracks if apart(c, inbound + 180) < 60 and c not in away},
                    key=lambda t: (apart(t[0], inbound + 180), t))
    # of two for the same aircraft, the second is flown before turning back
    out["outbound"] = [t for i, t in enumerate(tracks) if t[1] or not i]
    out["then"] = [c for i, (c, k) in enumerate(tracks) if not k and i]
    # the beacon where it starts: named under "IAF", or else at the top of its cone
    heads = [t for t in side if any(0 < t.y - i.y < 16 and abs(t.x + t.right - i.x - i.right) < 120
                                    for i in side if "IAF" in i.text)]
    heads = heads or [t for t in side if out["outbound"] and t.y < top + 30 and abs(t.x - box.x) > 12]
    out["from"] = sorted(set(re.findall(r"(?:NDB(?: ?\(L\))?|VOR(?: ?/? ?DME)?|DME) ?([A-Z]{2,3})\b", " ".join(
        t.text for t in sorted(heads, key=lambda t: (round(t.x / 60), t.y))))) - {"DME", "NDB", "VOR", "IAF"})
    # the beacons on the map, in boxes: name and frequency, below that where it is
    out["beacons"] = []
    for t in texts:
        if m := re.fullmatch(r"([A-Z]{2,3}) (\d{3}(?:\.\d+)?).?", t.text):
            for u in texts:
                if 0 < u.y - t.y < 26 and abs(u.x + u.right - t.x - t.right) < 30:
                    if p := re.fullmatch(r"(\d\d)(\d\d)(\d\d)N ?(\d{3})(\d\d)(\d\d)([EW])", u.text):
                        d = [int(p[i]) for i in range(1, 7)]
                        out["beacons"].append((m[1], float(m[2]), (d[0] + d[1] / 60 + d[2] / 3600,
                                                                 (d[3] + d[4] / 60 + d[5] / 3600) * (1 if p[7] == "E" else -1))))
    # the checks
    bad = []
    for d, (a, h) in zip(miles, table):
        if abs(a - h - threshold) > ROUNDED:
            bad.append(f"at {d} miles {a} is not {h} above the threshold")
        if ROUNDED // 2 < abs(a - h - threshold) <= ROUNDED:
            out["notes"].append(f"at {d:g} miles: the chart has {a}({h}), ({a - threshold}) would agree")
        if abs(a - threshold - out["rdh"] - (d - zero) * per_mile) > 25 and not (d >= out["final"] and a == out["level"]):
            bad.append(f"{a} feet at {d} miles is off the slope")
    if out["inbound"] is None or apart(out["inbound"], inbound) > OFFSET:
        bad.append(f"course {out['inbound']}, the runway is {inbound:.1f}")
    if abs(zero) > 1.5:
        bad.append(f"distance at the threshold {zero:.1f}")
    for k, most in (("threshold", 1.5), ("slope", 0.01), ("rdh", 3)):
        if known[k] and abs(known[k] - out[k]) > most:
            bad.append(f"{k} {out[k]}, in the data set {known[k]:.4g}")
    if out.setdefault("ident", known["ident"]) != known["ident"]:
        bad.append(f"ident {out['ident']}, in the data set {known['ident']}")
    if not re.search(r"\d{4}", out["missed"]) or not out["missed"].endswith((".", ")", "ATC", "directed")):
        bad.append(f"go-around: {out['missed']!r}")
    minima = [out["minima"].get(k, 0) for k in columns]
    if not minima or minima != sorted(minima) or not threshold + 100 < minima[0] < threshold + 1000:
        bad.append(f"minima {out['minima']}")
    if len(out["from"]) and not out["outbound"]:
        bad.append(f"no track out from {out['from']}")
    if bad:
        raise Unread("; ".join(bad))
    return out


def read(airports):
    index, known, good, bad = json.loads((CHARTS / "index.json").read_text()), ils_runways(), {}, []
    for airport, charts in index.items():
        for title, link in charts if not airports or airport in airports else []:
            runway = re.search(r"RWY ?(\d\d[LRC]?)", title)[1]
            name = f"{airport} {runway} {link} {title.replace('INSTRUMENT APPROACH CHART', '').strip(' -')}"
            try:
                good[link] = dict(airport=airport, runway=runway, title=title,
                                  **read_chart(CHARTS / link, known[airport, runway]))
            except Unread as e:
                bad.append(f"{name}: {e}")
    if not airports:
        (CHARTS / "charts.json").write_text(json.dumps(good, indent=1))
    print("\n".join(bad + [f"{c['airport']} {c['runway']}: {n}" for c in good.values() for n in c["notes"]]))
    print(f"{len(good)} charts read, {len(bad)} not")
    return good, bad


def main(what="", *args):
    if what == "fetch":
        fetch()
    elif what == "read":
        read(args)
    elif what == "show" and args:
        for t in read_text(CHARTS / args[0]):
            print(f"{t.y:6.1f} {t.x:6.1f} {t.right:6.1f}  {t.text}")
    else:
        raise SystemExit(__doc__)


if __name__ == "__main__":
    main(*sys.argv[1:])
