"""Airports, their frequencies and the radio beacons, from NATS's data set (tools/aixm.py)."""
import json
import math
import re
import struct

import numpy as np
import pyproj

from aixm import first, lat_lon, read_features
from apt import read_airports

NDB, VOR, ILS = 1, 2, 3
FOOT, MILE = 0.3048, 1852
GLOBE = pyproj.Geod(ellps="WGS84")
# miles, for a beacon whose range is not given
RANGE = {NDB: 25, VOR: 60, ILS: 18}
EMERGENCY = 121500
# the order of an airport's frequencies: the GPS starts with the first two
CALLS = ["INFORMATION", "DELIVERY", "GROUND", "TOWER", "RADIO", "APPROACH", "RADAR", "DIRECTOR", "FIRE"]


def direction(a, b):
    """Unit vector on the map."""
    d = np.subtract(b, a)[:2]
    return d / math.hypot(*d)


def grid_course(project, lon, lat, course):
    """A true course as an angle on the flat map, whose north is only true along its middle."""
    far = GLOBE.fwd(lon, lat, course, 10000)
    d = direction(project(lon, lat), project(*far[:2]))
    return math.degrees(math.atan2(*d)) % 360


def airport_names(aip):
    """{id: ICAO code}"""
    return {i: first(a, "locationIndicatorICAO") or first(a, "designator", default="")
            for i, a in read_features(aip)["AirportHeliport"].items()}


def read_runways(aip):
    """Every direction one can land in, {id: ...}: where its threshold is, and how high in metres."""
    data = read_features(aip)
    names, points, out = airport_names(aip), {}, {}
    for p in data["RunwayCentrelinePoint"].values():
        if first(p, "role") in ("THR", "DISTHR") and (at := lat_lon(p, "location")):
            points[first(p, "onRunway")] = at, first(p, "location", "ElevatedPoint", "elevation")
    for i, d in data["RunwayDirection"].items():
        runway = data["Runway"].get(first(d, "usedRunway"))
        if not runway or i not in points or not points[i][1] or "trueBearing" not in d:
            continue
        (lat, lon), feet = points[i]
        out[i] = dict(airport=names.get(first(runway, "associatedAirportHeliport"), ""), name=first(d, "designator"),
                      lonlat=(lon, lat), z=float(feet) * FOOT, bearing=float(first(d, "trueBearing")),
                      length=float(first(runway, "nominalLength", default=0)))
    return out


def _range(navaids):
    """The furthest it is promised to reach, in miles, out of the remarks; None if they do not say."""
    for n in navaids:
        text = json.dumps(n.get("annotation", ""))
        text = re.split(r"(?<!/)DME DOC", text)[0]
        if "DOC" in text and (miles := re.findall(r"(\d+) NM", text)):
            return max(map(int, miles))
        if miles := re.findall(r"Range (\d+) NM", text):
            return max(map(int, miles))
    return None


def equipment(aip, navaid):
    """{kind: feature} of what a beacon or an ILS is made of."""
    data, parts = read_features(aip), {}
    for c in navaid.get("navaidEquipment", []):
        part = first(c, "NavaidComponent", "theNavaidEquipment")
        for k in ("VOR", "NDB", "DME", "Localizer", "Glidepath"):
            if part in data[k]:
                parts[k] = data[k][part]
    return parts


def reach_miles(navaid, parts):
    """How far a VOR or NDB is good for, if that is known."""
    return _range([navaid] + [parts[k] for k in ("VOR", "NDB") if k in parts])


def read_stations(aip, project, ground, inside):
    """Beacons and ILSs where inside(x, y) says so: ILSs first, then the nearest. Each has its name,
    runway, what src/core/world.c reads, and for an ILS or another beacon what read_approaches wants."""
    data, runways = read_features(aip), read_runways(aip)

    def place(feature):
        lat, lon = lat_lon(feature, "location")
        return lon, lat, np.array(project(lon, lat))

    found = []
    for i, n in data["Navaid"].items():
        parts = equipment(aip, n)
        main = next((parts[k] for k in ("Localizer", "VOR", "NDB") if k in parts), None)
        if not main:
            continue                    # a DME alone: there is no radio for it
        lon, lat, xy = place(main)
        if not inside(*xy):
            continue
        kind = ILS if "Localizer" in parts else VOR if "VOR" in parts else NDB
        s = dict(kind=kind, ident=first(n, "designator"), course=0.0, runway="", airport="", slope=0.0,
                 frequency=round(float(first(main, "frequency")) * (1 if kind == NDB else 100)))
        if kind == ILS:
            r = runways[first(n, "runwayDirection")]
            threshold = np.array(project(*r["lonlat"]))
            s.update(at=(*xy, r["z"]), glide=(*xy, r["z"]), threshold=(*threshold, r["z"]), length=r["length"],
                     course=grid_course(project, *r["lonlat"], r["bearing"]), runway=r["name"], airport=r["airport"])
            if (glide := parts.get("Glidepath")) and "slope" in glide:
                antenna = place(glide)[2]
                s["slope"] = math.tan(math.radians(float(first(glide, "slope"))))
                # as high as it takes to cross the threshold at the height given
                back = np.dot(antenna - threshold, direction(threshold, xy))
                s["glide"] = (*antenna, r["z"] + float(first(glide, "rdh")) * FOOT - back * s["slope"])
        else:
            s["at"] = (*xy, max(0.0, ground.height(lon, lat)))
            s["glide"] = s["at"]
        dme = parts.get("DME")
        s["dme"] = (*place(dme)[2], float(first(dme, "location", "ElevatedPoint", "elevation", default=0)) * FOOT) if dme else None
        s["miles"] = kind != ILS and reach_miles(n, parts) or RANGE[kind]
        found.append(s)
    out = []
    for s in sorted(found, key=lambda s: (-s["kind"], math.hypot(*s["at"][:2]))):
        fix = [[round(v * 256) for v in p] for p in (s["at"], s["glide"], s["dme"] or s["at"])]
        out.append((s["ident"], s["runway"], struct.pack(
            ">15i4s4s4s", s["kind"], s["frequency"], *fix[0], round(s["course"] / 360 * 65536) & 0xffff,
            round(s["slope"] * 16384), s["miles"] * MILE, *fix[1], s["dme"] is not None, *fix[2],
            *(s[k].encode()[:4] for k in ("ident", "runway", "airport"))), s))
    return out


def read_frequencies(aip, icao):
    """[(kHz, who answers)]"""
    data, names = read_features(aip), airport_names(aip)
    found, towers = {}, set()
    for service in [*data["AirTrafficControlService"].values(), *data["InformationService"].values()]:
        if icao not in (names.get(a) for a in service.get("clientAirport", [])):
            continue
        calls = [first(c, "CallsignDetail", "callSign", default="").split()[-1:] for c in service.get("call-sign", [])]
        # some go by the name of the place alone: "Biggin"
        usual = {"TWR": "TOWER", "APP": "APPROACH"}.get(first(service, "type", default=""))
        calls = [c[0] if c[0] in CALLS else usual for c in calls if c and (c[0] in CALLS or usual)]
        for i in service.get("radioCommunication", []) if calls else []:
            channel = data["RadioCommunicationChannel"][i]
            text = first(channel, "channel") or first(channel, "frequencyTransmission")
            if not text or not 118 <= float(text) < 137 or (khz := round(float(text) * 1000)) == EMERGENCY:
                continue
            # one service can be both tower and ground: the remarks tell which is which
            remarks = json.dumps(channel.get("annotation", "")).upper()
            # the tower is promised some way up, the ground no more than the height of a building
            height = re.search(r"NM/([\d,]+) ?FT", remarks)
            ground = "GROUND" in calls and not (height and int(height[1].replace(",", "")) > 500)
            who = "GROUND" if ground else "TOWER" if "TOWER" in calls else calls[0]
            found.setdefault(khz, set()).add(who)
            if "TOWER" in calls:
                towers.add(khz)
    # one frequency can be several: the tower first, whose hours information fills
    out = [(khz, "TOWER" if "TOWER" in who else min(who, key=CALLS.index)) for khz, who in found.items()]
    if towers and "TOWER" not in (who for _, who in out):
        raise ValueError(f"{icao} has a tower, but on none of {out}")
    return sorted(out, key=lambda f: (CALLS.index(f[1]), f[0]))


# what FlightGear's words mean, and then its kinds where they say nothing: many a "tower" there is only a radio
WORDS = [(r"\bAIR.?(GND|GROUND)|\bA/G|RADIO|\bRDO", "RADIO"), (r"TOWER|\bTWR", "TOWER"), (r"GROUND|\bGND", "GROUND"),
         (r"DELIVERY|\bDEL\b", "DELIVERY"), (r"DIRECTOR", "DIRECTOR"), (r"RADAR|\bRDR", "RADAR"),
         (r"INFO|ATIS|AFIS", "INFORMATION"), (r"APP|DEPARTURE|\bDEP\b", "APPROACH")]
KINDS = {50: "INFORMATION", 52: "DELIVERY", 53: "GROUND", 55: "APPROACH", 56: "APPROACH"}


def flightgear_calls(frequencies):
    """The same calls as NATS has, one for a frequency: the tower, where it is that and more."""
    found = {}
    for khz, kind, text in frequencies:
        who = next((w for words, w in WORDS if re.search(words, text.upper())), KINDS.get(kind, "RADIO"))
        if khz not in found or who == "TOWER":
            found[khz] = who
    return sorted(((khz, who) for khz, who in found.items()), key=lambda f: (CALLS.index(f[1]), f[0]))


def read_airfields(path, aip, project, near, inside, squawks):
    """The airports for the map, nearest first, packed: airports, runways, frequencies. Those that
    NATS does not have, the small ones, are as FlightGear has them. squawks: {airport: its codes}."""
    known = {first(a, "designator"): a for a in read_features(aip)["AirportHeliport"].values()}
    runways_of = {}
    for r in read_runways(aip).values():
        runways_of.setdefault(r["airport"], []).append(np.array(project(*r["lonlat"])))
    found = []
    for a in read_airports(path, lambda name: True):
        if not a.runways or abs(a.runways[0][2][0][1] - near[0]) > 10 or abs(a.runways[0][2][0][2] - near[1]) > 15 or len(a.icao) > 4:
            continue
        ends = [[np.array(project(e[2], e[1])) for e in r[2]] for r in a.runways]
        if a.icao in runways_of:                # not those closed since
            ends = [r for r in ends if any(math.dist(p, r[0]) + math.dist(p, r[1]) < math.dist(*r) + 100
                                           and min(math.dist(p, e) for e in r) < math.dist(*r) / 4
                                           and max(abs(np.dot(direction(*r)[::-1] * (1, -1), p - r[0])), 0) < 30
                                           for p in runways_of[a.icao])]
        if not ends:
            continue
        x, y = np.mean([e for r in ends for e in r], axis=0)
        if inside(x, y):
            name, high, khz = a.name.upper(), a.elevation_ft, flightgear_calls(a.frequencies)
            if a.icao in known:
                name = first(known[a.icao], "name")
                high = float(first(known[a.icao], "fieldElevation", default=high))
                khz = read_frequencies(aip, a.icao)
            found.append((math.hypot(x, y), a.icao, name, (x, y, high * FOOT), ends, khz))
    airports, runways, frequencies = [], [], []
    found.sort(key=lambda f: f[0])
    for _, icao, name, at, ends, khz in found:
        airports.append(struct.pack(">4s24s10i", icao.encode()[:4], name.encode("ascii", "ignore")[:23],
                                    *(round(v * 256) for v in at), len(runways), len(ends),
                                    len(frequencies), len(khz),
                                    *(int(squawks.get(icao, {}).get(k, "0"), 8) for k in ("basic", "from", "to"))))
        runways += [struct.pack(">4i", *(round(v * 256) for e in r for v in e)) for r in ends]
        frequencies += [struct.pack(">i12s", f, who.encode()) for f, who in khz]
        print(f"  {icao}{'' if icao in known else ' (FlightGear)'}: {len(ends)} runways,", ", ".join(f"{f / 1000:.3f} {who}" for f, who in khz) or "no radio")
    return airports, runways, frequencies
