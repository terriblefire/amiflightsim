#!/usr/bin/env python3.11
"""Keep what a day of adsb.lol's flight recordings says about the air around the scenery.

  tracks.py 2026.07.15 OUT.json.gz

Data: adsb.lol, Open Database License 1.0. A day is some 3 GB for the whole world, so it is
read as it comes and only the points in the area are kept, with the type of aircraft. Who flew
it (registration, address, call sign) is not."""
import gzip
import json
import re
import subprocess
import sys
import tarfile
import zlib

SOUTH, NORTH, WEST, EAST = 54.6, 56.8, -6.2, -2.4
CEILING = 20000                         # feet: those higher up pass over
BREAK = 300                             # seconds without a point end a track
URL = "https://github.com/adsblol/globe_history_{year}/releases/download/v{day}-planes-readsb-prod-0/v{day}-planes-readsb-prod-0.tar.{part}"
NEAR = re.compile(rb",5[456]\.\d+,-[2-6]\.\d+,")        # quick: is it worth reading?


def tracks(raw):
    """Lists of [seconds of the day, latitude, longitude, feet or -1 on the ground, knots, track]."""
    data = json.loads(raw)
    start, now, last = data["timestamp"] % 86400, [], None
    for p in data["trace"]:
        when, lat, lon, feet, knots, track = p[:6]
        inside = SOUTH < lat < NORTH and WEST < lon < EAST and feet is not None and (feet == "ground" or feet < CEILING)
        if now and (not inside or when - last > BREAK):
            yield now
            now = []
        if inside:
            now.append([round(start + when), round(lat, 5), round(lon, 5), -1 if feet == "ground" else feet,
                        round(knots or 0), round(track or 0)])
            last = when
    if now:
        yield now


def main(day, out):
    urls = [URL.format(year=day[:4], day=day, part=part) for part in ("aa", "ab")]
    curl = subprocess.Popen(["curl", "-sfL", "--retry", "3", "-A", "scenery-converter/1.0", *urls], stdout=subprocess.PIPE)
    seen, kept = 0, []
    for member in (tar := tarfile.open(fileobj=curl.stdout, mode="r|")):
        if "trace_full_" not in member.name:
            continue
        seen += 1
        raw = tar.extractfile(member).read()
        try:
            raw = gzip.decompress(raw) if raw[:2] == b"\x1f\x8b" else raw
        except (OSError, EOFError, zlib.error):
            continue
        if not NEAR.search(raw):
            continue
        kind = re.search(rb'"t":"(\w+)"', raw[:600])
        kept += [{"type": kind[1].decode() if kind else "", "points": t} for t in tracks(raw) if len(t) > 5]
    if curl.wait():
        sys.exit(f"tracks.py: the download of {day} failed")
    with gzip.open(out, "wt") as f:
        json.dump({"day": day, "source": "adsb.lol, ODbL 1.0", "tracks": kept}, f, separators=(",", ":"))
    print(f"{day}: {seen} aircraft in the world, {len(kept)} tracks near us")


if __name__ == "__main__":
    main(*sys.argv[1:])
