"""The UK's aeronautical data sets, from NATS (AIXM 5.1): aerodromes, beacons, frequencies, named
points, and the departures, arrivals and approaches flown by GPS."""
import xml.etree.ElementTree as ET
import zipfile
from functools import lru_cache

HREF = "{http://www.w3.org/1999/xlink}href"
SKIP = {"validTime", "featureLifetime", "boundedBy", "interpretation", "sequenceNumber", "correctionNumber"}


def _plain(e):
    """An element as text, the id of the feature it leads to, or a dict of lists; None = left out."""
    if HREF in e.attrib:
        return e.attrib[HREF].removeprefix("urn:uuid:")
    if not len(e):
        return (e.text or "").strip() or None
    out = {}
    for c in e:
        tag = c.tag.split("}")[1]
        if tag not in SKIP and (v := _plain(c)) is not None:
            out.setdefault(tag, []).append(v)
            if "uom" in c.attrib:
                out.setdefault(tag + "_uom", []).append(c.attrib["uom"])
    return out


@lru_cache(None)
def read_features(path):
    """{kind: {id: what is known}} of the full data set in the file."""
    out = {}
    with zipfile.ZipFile(path) as z:
        name = next(n for n in z.namelist() if "_FULL_" in n and n.endswith(".xml"))
        with z.open(name) as f:
            for _, e in ET.iterparse(f):
                if not e.tag.endswith("}hasMember"):
                    continue
                for feature in e:
                    kind, ident, slices = feature.tag.split("}")[1], None, []
                    for c in feature:
                        if c.tag.endswith("}identifier"):
                            ident = c.text.strip()
                        elif c.tag.endswith("}timeSlice"):
                            slices.append(_plain(c[0]))
                    out.setdefault(kind, {})[ident] = slices[-1]
                e.clear()
    return out


def first(d, *path, default=None):
    """Down through the first of each."""
    for p in path:
        if not isinstance(d, dict) or p not in d:
            return default
        d = d[p][0]
    return d


def lat_lon(d, *path):
    p = first(d, *path)
    text = first(p, "ElevatedPoint", "pos") or first(p, "Point", "pos")
    return tuple(map(float, text.split())) if text else None
