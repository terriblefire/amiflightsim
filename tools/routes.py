#!/usr/bin/env python3.11
"""Boil the tracks that tools/tracks.py kept down to the routes that most flights take.

  routes.py OUT.json cache/tracks-*.json.gz

For each runway, arriving and leaving: the few real tracks that have the most others near
them, with how many flights each stands for; and which types use each airport. Take days with
the wind from both ways. The result is from adsb.lol's data, Open Database License 1.0."""
import collections
import csv
import gzip
import json
import math
import struct
import sys

import numpy as np
from shapely.geometry import LineString

MILE = 1852
REACH = 38 * MILE                       # along the way: where a route begins or ends
SAME = (2.5 * MILE, 5 * MILE, 8 * MILE)  # tracks this near on average are one stream; more where few fly
SAMPLES = 24
MOST = 7                                # routes a runway, each way
SHARE = 0.03                            # of the flights that one must stand for, and never one alone
HOURS = (6, 21)                         # UTC: the busy part of the day

# what they look like, and what a controller calls them
JET, PROP, HEAVY = "jet", "prop", "heavy"
TYPES = {t: (look, name) for look, name, types in (
    (JET, "AIRBUS", "A318 A319 A320 A321 A19N A20N A21N BCS1 BCS3"), (JET, "BOEING", "B733 B734 B735 B736 B737 B738 B739 B38M B39M B37M"),
    (JET, "EMBRAER", "E135 E145 E170 E75L E75S E190 E195 E290 E295"), (HEAVY, "BOEING", "B752 B753 B762 B763 B764 B772 B77L B77W B788 B789 B78X B744 B748"),
    (HEAVY, "AIRBUS", "A306 A332 A333 A339 A343 A346 A359 A35K A388"), (PROP, "ATR", "AT43 AT45 AT46 AT72 AT75 AT76"),
    (PROP, "DASH 8", "DH8A DH8B DH8C DH8D"), (PROP, "TWIN OTTER", "DHC6"), (PROP, "SAAB", "SF34 SB20")) for t in types.split()}


def runways(path):
    ends = []
    for r in csv.DictReader(open(path)):
        if r["airport_ident"] in ("EGPK", "EGPF", "EGPH") and r["closed"] == "0":
            e = [(r[s + "_ident"], float(r[s + "_longitude_deg"]), float(r[s + "_latitude_deg"])) for s in ("le", "he")]
            ends += [(r["airport_ident"], *e[0], *e[1][1:]), (r["airport_ident"], *e[1], *e[0][1:])]
    return ends


class Flat:
    """Metres past the beginning of a runway and to the right of it."""
    def __init__(self, lon, lat, lon2, lat2):
        self.lon, self.lat, self.wide = lon, lat, math.cos(math.radians(lat)) * 60 * MILE
        x, y = (lon2 - lon) * self.wide, (lat2 - lat) * 60 * MILE
        self.length = math.hypot(x, y)
        self.c, self.s = x / self.length, y / self.length

    def __call__(self, points):
        x, y = (points[:, 2] - self.lon) * self.wide, (points[:, 1] - self.lat) * 60 * MILE
        return np.stack([x * self.c + y * self.s, x * self.s - y * self.c], 1)


def steps(xy):
    return np.concatenate([[0], np.cumsum(np.hypot(*np.diff(xy, axis=0).T))])


def cut(points, flat, leaving):
    """The part of a track that is a route of this runway, in order from the runway out; or None."""
    points = points[points[:, 3] > 0]
    points = points if leaving else points[::-1]
    if len(points) < 8:
        return None
    xy = flat(points)
    out = xy[:, 0] - flat.length if leaving else -xy[:, 0]
    # it must go by the place a mile and a half from the runway, on its line
    near = np.flatnonzero((out > 0) & (out < 3 * MILE))
    if not len(near) or near[0] > 25 or np.abs(xy[near[: 3], 1]).max() > 700 or points[near[0], 3] > 3500:
        return None
    points, xy = points[near[0]:], xy[near[0]:]
    if not leaving:                             # it begins where they are all on the final approach
        off = np.flatnonzero(np.abs(xy[:, 1]) > 350)
        if not len(off):
            return None
        points, xy = points[max(off[0] - 1, 0):], xy[max(off[0] - 1, 0):]
    far = steps(xy)
    last = int(np.searchsorted(far, REACH)) + 1
    if len(points[:last]) < 4 or far[min(last, len(far)) - 1] < 15 * MILE:
        return None
    return points[:last], xy[:last]


def resample(xy):
    far = steps(xy)
    # all by the same distances, or a short one would match a long one
    at = np.minimum(np.linspace(0, REACH, SAMPLES), far[-1])
    return np.stack([np.interp(at, far, xy[:, k]) for k in (0, 1)], 1)


def best(tracks):
    for same in SAME:
        out = streams_of(tracks, same)
        if sum(n for _, n in out) >= 0.6 * len(tracks):
            break
    return out


def streams_of(tracks, same):
    """Greedy: the track with the most others near it stands for them; then the next."""
    shape = np.array([resample(xy) for _, xy in tracks])
    apart = np.array([np.hypot(*(shape - s).transpose(2, 0, 1)).mean(1) for s in shape])
    left, out = np.ones(len(tracks), bool), []
    while len(out) < MOST and left.any():
        near = (apart < same) & left
        i = int(np.argmax(np.where(left, near.sum(1), 0)))
        if near[i].sum() < max(2, SHARE * len(tracks)):
            break
        # of that stream, the middle one
        group = np.flatnonzero(near[i])
        out.append((int(group[np.argmin(apart[np.ix_(group, group)].sum(1))]), len(group)))
        left &= ~near[i]
    return out


def simple(points, xy):
    """The corners that matter, and the height and speed at them."""
    line = LineString(xy).simplify(200)
    where = [int(np.argmin(np.hypot(*(xy - c).T))) for c in line.coords]
    # long legs also get a point for their height
    far = steps(xy)
    keep = sorted(set(where))
    for a, b in zip(keep[:], keep[1:]):
        for k in range(1, int((far[b] - far[a]) // (8 * MILE)) + 1):
            keep.append(int(np.searchsorted(far, far[a] + k * 8 * MILE)))
    return [[round(float(points[i, 2]), 4), round(float(points[i, 1]), 4), int(points[i, 3]), int(points[i, 4])] for i in sorted(set(keep))]


LOOKS = {JET: 2, PROP: 3, HEAVY: 4}       # as in src/core/aircraft.h


def pack(data, project, airports):
    """For a world file with those airports: hours, fleets, routes and their points."""
    ways, routes = [], []
    for r in data["routes"]:
        if r["airport"] not in airports:
            continue
        routes.append(struct.pack(">4s4s4i", r["airport"].encode(), r["runway"].encode(), r["leaving"], r["flights"], len(ways), len(r["points"])))
        ways += [struct.pack(">4i", *(round(v * 256) for v in (*project(lon, lat), feet * 0.3048)), max(knots, 100))
                 for lon, lat, feet, knots in r["points"]]
    fleets = [struct.pack(">4s12s2i", f["airport"].encode(), f["name"].encode()[:11], LOOKS[f["look"]], f["flights"])
              for f in data["fleets"] if f["airport"] in airports]
    return struct.pack(">4i", data["hours"], len(fleets), len(routes), len(ways)) + b"".join(fleets + routes + ways)


def main(out, *days):
    ends = runways("cache/runways.csv")
    streams, fleet, sources = collections.defaultdict(list), collections.defaultdict(collections.Counter), []
    for path in days:
        day = json.load(gzip.open(path))
        sources.append(day["day"])
        for t in day["tracks"]:
            if t["type"] not in TYPES:
                continue
            points = np.array(t["points"], float)
            for icao, name, *end in ends:
                flat = Flat(*end)
                for leaving in (False, True):
                    # the runway is at the end of an arrival and the beginning of a departure
                    if (got := cut(points, flat, leaving)) is not None:
                        streams[icao, name, leaving].append(got)
                        if not leaving and HOURS[0] <= points[-1, 0] / 3600 % 24 < HOURS[1]:
                            fleet[icao][TYPES[t["type"]]] += 1
    routes = []
    for (icao, name, leaving), tracks in sorted(streams.items()):
        for i, flights in best(tracks):
            points = simple(*tracks[i])
            routes.append({"airport": icao, "runway": name, "leaving": leaving, "flights": flights, "points": points if leaving else points[::-1]})
        mine = [r for r in routes if (r["airport"], r["runway"], r["leaving"]) == (icao, name, leaving)]
        print(f"{icao} {name} {'out' if leaving else 'in '}: {len(tracks):3} flights, {len(mine)} routes for {sum(r['flights'] for r in mine)}, "
              f"points {[len(r['points']) for r in mine]}")
    hours = len(days) * (HOURS[1] - HOURS[0])
    fleets = [{"airport": a, "look": look, "name": n, "flights": k} for a, c in sorted(fleet.items()) for (look, n), k in c.most_common()]
    for a, c in sorted(fleet.items()):
        print(a, f"{sum(c.values()) / hours:.1f} arrivals an hour", dict((n + " " + look, k) for (look, n), k in c.most_common()))
    with open(out, "w") as f:
        f.write('{"source": "adsb.lol flight recordings, Open Database License (ODbL) 1.0",\n "days": %s, "hours": %d,\n "fleets": [\n' % (json.dumps(sources), hours))
        f.write(",\n".join("  " + json.dumps(x) for x in fleets) + '\n ],\n "routes": [\n' + ",\n".join("  " + json.dumps(x) for x in routes) + "\n ]}\n")


if __name__ == "__main__":
    main(*sys.argv[1:])
