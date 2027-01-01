"""The published departures, arrivals and approaches flown by GPS, from NATS's data set, and how
every procedure is packed for src/core/world.c."""
import math
import struct

from aixm import first, lat_lon, read_features
from nav import FOOT, airport_names, grid_course, read_runways

# as in src/core/scene.h
ILS, GPS, DEPARTURE, ARRIVAL = range(4)
NONE, AT, ABOVE, BELOW = range(4)
TRACK, DIRECT, COURSE = range(3)
RULES = {None: NONE, "AT_LOWER": AT, "ABOVE_LOWER": ABOVE, "BELOW_UPPER": BELOW, "BETWEEN": ABOVE}
PATHS = {"IF": TRACK, "TF": TRACK, "RF": TRACK, "DF": DIRECT, "CF": COURSE}
LEGS = ("ArrivalLeg", "InitialLeg", "DepartureLeg", "IntermediateLeg", "MissedApproachLeg", "FinalLeg")
TRANSITION = 6000                       # feet; higher is a flight level


def waypoint(name, at, z=0.0, rule=NONE, knots=0, path=TRACK, course=0.0, over=False):
    return struct.pack(">8s8i", name.encode()[:7], *(round(v * 256) for v in (*at[:2], z)), rule, knots, path,
                       round(course / 360 * 65536) & 0xffff, over)


def procedure(airport, runway, name, kind, points, frequency=0, joins=1, turn=0, land=-1):
    """What to sort by, the record without where its points begin, and the points."""
    return (airport, kind), struct.pack(">4s4s12s5i", airport.encode(), runway.encode(), name.encode()[:11],
                                        kind, frequency, joins, turn, land), points


def pack(procedures, airports):
    """airports: their names in the order of the lists."""
    points, out = [], []
    for (airport, kind), head, mine in sorted(procedures, key=lambda p: (airports.index(p[0][0]), p[0][1], p[1])):
        out.append(head + struct.pack(">2i", len(points), len(mine)))
        points += mine
    return struct.pack(">2i", len(out), len(points)) + b"".join(out + points)


class LeftOut(Exception):
    """Why one procedure cannot be used."""


def _published(aip, ifp):
    data, runways = read_features(ifp), read_runways(aip)
    legs = {i: v for k in LEGS for i, v in data[k].items()}
    fixes = {i: (first(f, "designator"), lat_lon(f, "location"))
             for d in (read_features(aip), data) for f_, features in d.items() if f_ in ("DesignatedPoint", "Navaid")
             for i, f in features.items()}
    return data, runways, legs, fixes


def read_procedures(aip, ifp, project, wanted):
    """Those of the airports wanted."""
    data, runways, legs, fixes = _published(aip, ifp)
    names, out = airport_names(aip), []

    def point(link, high=None):
        """The packed point at the end of a leg and its name, or None if it ends at no place."""
        key = first(link, "ProcedureTransitionLeg", "theSegmentLeg")
        leg = legs[key]
        kind, end = first(leg, "legTypeARINC"), first(leg, "endPoint", "TerminalSegmentPoint", default={})
        fix = first(end, "pointChoice_fixDesignatedPoint") or first(end, "pointChoice_navaidSystem")
        if kind not in PATHS or fix not in fixes or not fixes[fix][1]:
            if kind not in ("CA", "FM"):        # up to a height, or until told: no place to go to
                raise LeftOut(f"a leg {kind} without a point")
            return None
        name, (lat, lon) = fixes[fix]
        rule = RULES[first(leg, "altitudeInterpretation")]
        side = "upper" if rule == BELOW else "lower"
        feet = float(first(leg, side + "LimitAltitude", default=0))
        if first(leg, side + "LimitAltitude_uom") == "FL":
            feet *= 100
        if rule and (feet > TRANSITION) != (first(leg, side + "LimitAltitude_uom") == "FL"):
            raise LeftOut(f"{name}: {feet:.0f} feet is on the wrong side of the transition altitude")
        course = float(first(leg, "course", default=0))
        # an arrival ends at a hold, and the course there is the one in the hold: not the way from the last point
        path = TRACK if key in data["ArrivalLeg"] else PATHS[kind]
        return name, waypoint(name, project(lon, lat), feet * FOOT if high is None else high, rule,
                              round(float(first(leg, "speedLimit", default=0))), path,
                              grid_course(project, lon, lat, course), first(end, "flyOver") == "YES")

    def sequence(transition, high=None):
        found = sorted(transition.get("transitionLeg", []), key=lambda l: int(first(l, "ProcedureTransitionLeg", "seqNumberARINC")))
        return [p for i, l in enumerate(found) if (p := point(l, high if i == len(found) - 1 else None))]

    def leaving_or_coming(p, icao, kind):
        name = first(p, "designator")
        parts = [first(t, "ProcedureTransition") for t in p["flightTransition"]]
        if len(parts) != 1:
            raise LeftOut("it branches")
        points = sequence(parts[0])
        if not points:
            raise LeftOut("it goes to no place")
        for r in _runways(p, runways) if kind == DEPARTURE else [""]:
            out.append(procedure(icao, r, name, kind, [b for _, b in points]))
            print(f"  {icao} {'departure' if kind == DEPARTURE else 'arrival'} {name} {r}:", " ".join(n for n, _ in points))

    def approach(p, icao, kind):
        parts = [first(t, "ProcedureTransition") for t in p["flightTransition"]]
        final, missed = (next((t for t in parts if first(t, "type") == k), None) for k in ("FINAL", "MISSED"))
        to = _runways(p, runways)
        if not final or not missed or len(to) != 1:
            raise LeftOut("not to one runway and out again")
        (r,) = to
        z = next(v["z"] for v in runways.values() if (v["airport"], v["name"]) == (icao, r))
        ways = sorted((sequence(t) for t in parts if first(t, "type") == "APPROACH"), key=lambda w: -len(w))
        turn = {w[-1][0] for w in ways if w}
        if len(turn) != 1 or not all(ways) or len(ways[0]) > 2:
            raise LeftOut("its ways in do not meet at once")
        lead = [w[0] for w in ways if len(w) == 2]
        onward = sequence(final, z + 50 * FOOT)
        points = lead + [ways[0][-1]] + onward + sequence(missed)
        if not onward or len(points) < len(lead) + len(onward) + 2:
            raise LeftOut("no way to go round")
        out.append(procedure(icao, r, f"GPS {r}", GPS, [b for _, b in points], joins=len(ways), turn=len(lead),
                             land=len(lead) + len(onward)))
        print(f"  {icao} approach GPS {r}: {' / '.join(n for n, _ in points[:len(ways)])} then", " ".join(n for n, _ in points[len(lead):]))

    for feature, kind, make in (("StandardInstrumentDeparture", DEPARTURE, leaving_or_coming),
                                ("StandardInstrumentArrival", ARRIVAL, leaving_or_coming),
                                ("InstrumentApproachProcedure", GPS, approach)):
        for p in data[feature].values():
            icao = names.get(first(p, "airportHeliport"))
            if icao in wanted:
                try:
                    make(p, icao, kind)
                except LeftOut as why:
                    print(f"  {icao} {first(p, 'designator') or first(p, 'name') or 'approach'} is left out: {why}")
    return out


def _runways(p, runways):
    """The names of those a procedure is for."""
    def ids(o):
        if isinstance(o, dict):
            o = list(o.values())
        if isinstance(o, list):
            return [i for v in o for i in ids(v)]
        return [o] if o in runways else []

    return sorted({runways[i]["name"] for i in ids(p)})
