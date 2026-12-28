"""Radio beacons from FlightGear's nav.dat (X-Plane 810 format)."""
import gzip
import math
import struct

import numpy as np
import pyproj

from apt import read_airports

NDB, VOR, ILS = 1, 2, 3
FOOT, MILE = 0.3048, 1852


def direction(a, b):
    """Unit vector on the map."""
    d = np.subtract(b, a)[:2]
    return d / math.hypot(*d)


def grid_course(project, lon, lat, course):
    """A true course as an angle on the flat map, whose north is only true along its middle."""
    far = pyproj.Geod(ellps="WGS84").fwd(lon, lat, course, 10000)
    d = direction(project(lon, lat), project(*far[:2]))
    return math.degrees(math.atan2(*d)) % 360


def read_stations(path, icao, project, names, reach):
    """Beacons and ILSs within `reach` metres, nearest first. names: what the runways of the
    airport itself are called now. Each has its name, runway, what src/core/world.c reads, and
    for an ILS or another beacon what read_approaches wants."""
    beacons, glides, dmes = [], {}, {}
    with gzip.open(path, "rt", encoding="latin-1") as lines:
        for line in lines:
            f = line.split()
            if len(f) < 9 or f[0] not in ("2", "3", "4", "6", "12"):
                continue
            lat, lon = float(f[1]), float(f[2])
            if abs(lat - names["lat"]) > 3 or abs(lon - names["lon"]) > 5:
                continue
            at = (*project(lon, lat), int(f[3]) * FOOT)
            if f[0] == "6":
                glides[f[7]] = at, int(float(f[6]) / 1000) / 100
            elif f[0] == "12":
                dmes[f[7]] = at
            elif f[0] == "4":
                if math.hypot(*at[:2]) < reach:
                    beacons.append((ILS, f[7], at, int(f[4]), int(f[5]), grid_course(project, lon, lat, float(f[6])),
                                    names[f[9]] if f[8] == icao else f[9], f[8], f[9]))
            elif math.hypot(*at[:2]) < reach:
                beacons.append((NDB if f[0] == "2" else VOR, f[7], at, int(f[4]), int(f[5]), 0.0, "", "", ""))
    out = []
    for kind, ident, at, frequency, miles, course, runway, airport, old in sorted(beacons, key=lambda b: (-b[0], math.hypot(*b[2][:2]))):
        glide, angle = glides.get(ident, (at, 0)) if kind == ILS else (at, 0)
        dme = dmes.get(ident) if kind != NDB else None
        out.append((ident, runway, struct.pack(
            ">15i4s4s4s", kind, frequency, *(round(v * 256) for v in at), round(course / 360 * 65536) & 0xffff,
            round(math.tan(math.radians(angle)) * 16384), miles * MILE, *(round(v * 256) for v in glide),
            dme is not None, *(round(v * 256) for v in dme or at), ident.encode()[:4], runway.encode()[:4],
            airport.encode()[:4]),
            dict(kind=kind, ident=ident, at=at, frequency=frequency, course=course, runway=runway,
                 airport=airport, old=old, glide=glide, slope=math.tan(math.radians(angle)))))
    return out


def read_airfields(path, project, near, reach):
    """The airports for the map, nearest first, packed: airports, runways, frequencies."""
    found = []
    for a in read_airports(path, lambda name: True):
        if not a.runways or abs(a.runways[0][2][0][1] - near[0]) > 3:
            continue
        ends = [[project(e[2], e[1]) for e in r[2]] for r in a.runways]
        x, y = np.mean([e for r in ends for e in r], axis=0)
        if math.hypot(x, y) < reach:
            found.append((math.hypot(x, y), a, (x, y, a.elevation_ft * FOOT), ends))
    airports, runways, frequencies = [], [], []
    for _, a, at, ends in sorted(found, key=lambda f: f[0]):
        airports.append(struct.pack(">4s24s7i", a.icao.encode()[:4], a.name.upper().encode("ascii", "ignore")[:23],
                                    *(round(v * 256) for v in at), len(runways), len(ends),
                                    len(frequencies), len(a.frequencies)))
        runways += [struct.pack(">4i", *(round(v * 256) for e in r for v in e)) for r in ends]
        # the name of the place is on the page already
        frequencies += [struct.pack(">i12s", khz, name.upper().replace(a.name.upper(), "").strip().encode("ascii", "ignore")[:11])
                        for khz, name in a.frequencies]
    print("  airports:", ", ".join(a.icao for _, a, _, _ in sorted(found, key=lambda f: f[0])))
    return airports, runways, frequencies
