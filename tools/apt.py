"""Airport layouts from FlightGear's apt.dat (X-Plane 1000 format)."""
import gzip
from dataclasses import dataclass, field

CURVE_STEPS = 4


@dataclass
class Airport:
    icao: str
    elevation_ft: float
    runways: list = field(default_factory=list)    # width, surface, ((name, lat, lon, displaced), (...))
    pavements: list = field(default_factory=list)  # surface, name, [ring, ...]: the first is the outside
    approach: dict = field(default_factory=dict)   # runway name: kind of approach lights
    papis: list = field(default_factory=list)      # lat, lon, kind, landing heading, glide angle
    tower: tuple = None                            # lat, lon, height of the eyes in it (feet)


def _curve(a, b):
    """The points after node a, up to and including b. A node is (lat, lon, control or None);
    the control is for the way out, and its mirror image for the way in."""
    p, q = a[:2], b[:2]
    controls = []
    if a[2]:
        controls.append(a[2])
    if b[2]:
        controls.append((2 * q[0] - b[2][0], 2 * q[1] - b[2][1]))
    if not controls:
        return [q]
    points = [p, *controls, q]
    out = []
    for i in range(1, CURVE_STEPS + 1):
        t, level = i / CURVE_STEPS, points
        while len(level) > 1:
            level = [tuple(u + (v - u) * t for u, v in zip(m, n)) for m, n in zip(level, level[1:])]
        out.append(level[0])
    return out


def _ring(nodes):
    out = []
    for a, b in zip(nodes, nodes[1:] + nodes[:1]):
        out += _curve(a, b)
    return out


def read_airport(path, icao):
    airport, nodes, rings = None, [], None
    with gzip.open(path, "rt", encoding="latin-1") as lines:
        for line in lines:
            f = line.split()
            if not f:
                continue
            code = f[0]
            if code in ("1", "16", "17", "99"):
                if airport:
                    return airport
                if len(f) > 4 and f[4] == icao:
                    airport = Airport(icao, float(f[1]))
                continue
            if not airport:
                continue
            if code == "100":
                ends = tuple((f[i], float(f[i + 1]), float(f[i + 2]), float(f[i + 3])) for i in (8, 17))
                airport.runways.append((float(f[1]), int(f[2]), ends))
                airport.approach.update({f[i]: int(f[i + 6]) for i in (8, 17)})
            elif code == "21" and int(f[3]) in (2, 3):
                airport.papis.append((float(f[1]), float(f[2]), int(f[3]), float(f[4]), float(f[5])))
            elif code == "14":
                airport.tower = float(f[1]), float(f[2]), float(f[3])
            elif code == "110":
                rings = []
                airport.pavements.append((int(f[1]), " ".join(f[4:]), rings))
            elif code in ("120", "130"):
                rings = None            # lines and the boundary: their nodes are not pavement
            elif code in ("111", "112", "113", "114") and rings is not None:
                control = (float(f[3]), float(f[4])) if code in ("112", "114") else None
                nodes.append((float(f[1]), float(f[2]), control))
                if code in ("113", "114"):
                    rings.append(_ring(nodes))
                    nodes = []
    if airport:
        return airport
    raise SystemExit(f"{icao} is not in {path}")
