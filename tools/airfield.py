"""What stands on the airfield: buildings, runway markings and lights, as objects of their own
so that each is only there when near enough to see."""
import math
from dataclasses import dataclass

import numpy as np
import shapely

from mesh import FACE_FLASH, FACE_ONE_WAY, FACE_PAPI, FINE, LODS, RAMPS, Mesh, convex_parts, shade

SMALLEST = 150          # m2 of building kept
OUTSIDE = 300           # the same for those that are not the airport's
SMALL = 600             # m2: smaller ones (and paving under half that) are for close by only
CLUSTER = 1200          # metres: buildings this near share an object
PIECE = 1000            # metres of runway to an object
SHOULDER = 0.25         # of the runway's width, on each side: apt.dat only says that they are there
LINE = 0.5              # metres: the lines at a holding point, and between them; real ones are thinner
BEHIND = 12             # metres from there to who waits: near enough to see them

WHITE, PAINT = RAMPS["GREY"] * 16 + 15, RAMPS["GREY"] * 16 + 14
YELLOW = RAMPS["YELLOW"] * 16 + 15
RED, GREEN = RAMPS["SIGNAL"] * 16, RAMPS["SIGNAL"] * 16 + 15


# ---- buildings -------------------------------------------------------------------------

@dataclass
class Building:
    id: int
    shape: shapely.Polygon
    height: float
    ramp: str
    roof: str
    on_airfield: bool       # it is mapped as part of the airport


def guess_height(tags, area):
    """Hardly any building there has a height in the map."""
    if "height" in tags:
        return float(tags["height"].split()[0])
    if "building:levels" in tags:
        return float(tags["building:levels"]) * 3.5 + 1
    side = math.sqrt(area)
    if tags.get("aeroway") == "hangar" or tags.get("building") in ("hangar", "industrial"):
        return min(6 + side / 12, 20)
    return min(4 + side / 25, 10)


def shoulder_sides(width):
    """How far right of the centre line each begins."""
    return -width / 2 - width * SHOULDER, width / 2


def compass(d):
    return round(math.atan2(d[0], d[1]) / (2 * math.pi) * 65536) & 0xffff


@dataclass
class Hold:
    at: np.ndarray          # the middle of the line
    ahead: np.ndarray       # along the taxiway to the runway
    width: float
    stand: np.ndarray
    heading: int
    course: int             # of the runway, either way


def read_holds(elements, project, field):
    """Where aircraft hold before a runway, from the same answer. Not those farther back, for
    when the ILS must not be disturbed."""
    if not field.runways:
        return []
    strips = [(shapely.LineString([e[1] for e in ends]), width * (1 + 2 * SHOULDER * (ends[0][0] in field.shoulders)))
              for width, ends in field.runways]
    paved = shapely.union_all([p for _, p in field.pavements] + [s.buffer(w / 2, cap_style="flat") for s, w in strips])
    holds = []
    for e in elements:
        tags = e.get("tags", {})
        if e["type"] != "node" or tags.get("aeroway") != "holding_position" or tags.get("holding_position:type") == "ILS":
            continue
        p = shapely.Point(project(e["lon"], e["lat"]))
        where = f"the holding point {tags.get('ref', '')} at {e['lat']:.5f}, {e['lon']:.5f}"
        strip, _ = min(strips, key=lambda s: s[0].distance(p))
        if paved.distance(p) > 1:
            print(f"  {where} is left out: it is {paved.distance(p):.0f} m from the pavement we have")
            continue
        if next(a for a in shapely.get_parts(paved) if a.distance(p) <= 1).distance(strip) > 0:
            print(f"  {where} is left out: no pavement from it to its runway")
            continue
        across = []                     # the shortest way across is square to the taxiway
        for k in range(60):
            d = np.array([math.cos(k * math.pi / 60), math.sin(k * math.pi / 60)])
            q = np.array(p.coords[0])
            cut = paved.intersection(shapely.LineString([q - d * 200, q + d * 200]))
            across.append(min(shapely.get_parts(cut), key=lambda c: c.distance(p)))
        line = np.array(min(across, key=lambda c: c.length).coords)
        at, d = (line[0] + line[-1]) / 2, (line[-1] - line[0]) / math.dist(line[0], line[-1])
        ahead = np.array([-d[1], d[0]])
        if math.dist(line[0], line[-1]) > 120 or strip.distance(p) > 300:
            continue                    # out on the apron: it is not for the runway
        near = strip.interpolate(strip.project(p)).coords[0]
        if ahead @ (near - at) < 0:
            ahead = -ahead
        stand = at - ahead * BEHIND
        if not paved.contains(shapely.Point(stand).buffer(3)):
            print(f"  {where} is left out: nowhere to stand behind it")
            continue
        holds.append(Hold(at, ahead, math.dist(line[0], line[-1]), stand, compass(ahead),
                          compass(np.subtract(strip.coords[-1], strip.coords[0]))))
    return holds


def runway_starts(field):
    """Where a flight begins for want of a holding point: on the end of the runway."""
    out = []
    for _, ends in field.runways:
        for (_, a, _), (_, b, _) in (ends, ends[::-1]):
            course, length = compass(b - a), math.dist(a, b)
            if not any(math.dist(h.stand, a) < length / 2 and abs((h.course - course + 0x4000) % 0x8000 - 0x4000) < 1820 for h in field.holds):
                d = (b - a) / length
                out.append(Hold(a, d, 0, a + d * 20, course, course))
    return out


def hold_objects(field, pavement):
    """Two whole lines on the side where one waits and two broken ones on the runway's, lights
    in the ground along them that take turns, and a pair on each side that does too."""
    ground = [shapely.Polygon(part) for part, _ in pavement]
    for h in field.holds:
        meshes = [Mesh(round(h.at[0]), round(h.at[1]), FINE) for _ in range(LODS)]
        m, right = meshes[0], np.array([h.ahead[1], -h.ahead[0]])
        half = h.width / 2

        near = [g for g in ground if g.distance(shapely.Point(h.at)) < h.width]

        def bar(s, d, wide):
            """Cut where the pieces of pavement meet: then none of them is nearer than what lies on it, and
            drawn over it."""
            q = shapely.Polygon([h.at + h.ahead * u + right * v
                                 for u, v in ((s, d), (s, d + wide), (s + LINE, d + wide), (s + LINE, d))])
            for g in near:
                cut = q.intersection(g)
                if cut.area > LINE / 10:
                    ring = shapely.orient_polygons(cut).exterior.coords[:-1]
                    m.faces.append(([m.vert(x, y, float(field.z(x, y))) for x, y in ring], YELLOW, False))

        def light(s, d, up, turn):
            x, y = h.at + h.ahead * s + right * d
            m.faces.append(([m.vert(float(x), float(y), float(field.z(x, y)) + up)], YELLOW | FACE_ONE_WAY | FACE_FLASH, ((h.heading + 0x8000) & 0xffff, turn)))

        for s in (0, 2 * LINE):
            bar(s, -half, h.width)
        dashes = max(1, round(h.width / 3))
        for s in (4 * LINE, 6 * LINE):
            for k in range(dashes):
                bar(s, (k + 0.25) * h.width / dashes - half, h.width / dashes / 2)
        lamps = max(2, round(h.width / 2))
        for k in range(lamps):
            light(-2.5, (k + 0.5) * h.width / lamps - half, 0.25, k & 1)
        for side in (-1, 1):
            for k in range(2):
                light(-2.5, side * (half + 1.5 + k), 1, k)
        yield meshes, 2


def read_buildings(elements, project):
    """The buildings, and where the control tower is, from what the Overpass API answered."""
    buildings, tower = [], None
    for e in elements:
        tags = e.get("tags", {})
        if e["type"] == "node" and tags.get("aeroway") == "tower":
            tower = project(e["lon"], e["lat"])
        if e["type"] != "way" or "building" not in tags or len(e["geometry"]) < 4:
            continue
        shape = shapely.Polygon([project(p["lon"], p["lat"]) for p in e["geometry"]])
        aero = tags.get("aeroway")
        if not shape.is_valid or shape.area < (SMALLEST if aero else OUTSIDE):
            continue
        ramp = "WALL" if aero == "terminal" else ("TOWN", "WALL", "GREY")[e["id"] % 3]
        buildings.append(Building(e["id"], shape, guess_height(tags, shape.area), ramp, tags.get("roof:shape", "flat"),
                                  aero in ("hangar", "terminal", "tower")))
    return buildings, tower


def add_face(mesh, corners, ramp, darker=0):
    q = np.array(corners, float)
    light = max(6, shade(*(q[:3])) - darker)
    mesh.faces.append(([mesh.vert(*v) for v in corners], RAMPS[ramp] * 16 + light, False))


def prism(mesh, ring, parts, low, high, ramp, roof_ramp):
    """ring: anticlockwise from above; parts: the same area in convex pieces."""
    for a, b in zip(ring, ring[1:] + ring[:1]):
        add_face(mesh, [(*a, low), (*b, low), (*b, high), (*a, high)], ramp)
    for part in parts:
        add_face(mesh, [(*p, high) for p in part], roof_ramp, 3)


def add_building(mesh, b, z, simple):
    box = shapely.orient_polygons(shapely.minimum_rotated_rectangle(b.shape))
    corners = [tuple(c) for c in box.exterior.coords[:4]]
    low, high = z - 0.5, z + b.height
    if not simple and b.shape.area < 0.85 * box.area:
        shape = shapely.orient_polygons(shapely.Polygon(b.shape.exterior).simplify(5))
        prism(mesh, [tuple(c) for c in shape.exterior.coords[:-1]], convex_parts(shape), low, high, b.ramp, "GREY")
    elif simple or b.roof == "flat":
        prism(mesh, corners, [corners], low, high, b.ramp, "GREY")
    else:                               # a ridge along the longer way
        if math.dist(corners[0], corners[1]) < math.dist(corners[1], corners[2]):
            corners = corners[1:] + corners[:1]
        p, q, r, s = corners
        top = high + min(math.dist(q, r) * 0.15, 6)
        e, w = [((u[0] + v[0]) / 2, (u[1] + v[1]) / 2, top) for u, v in ((q, r), (s, p))]
        for u, v, ridge in ((p, q, ()), (q, r, (e,)), (r, s, ()), (s, p, (w,))):
            add_face(mesh, [(*u, low), (*v, low), (*v, high), *ridge, (*u, high)], b.ramp)
        add_face(mesh, [(*p, high), (*q, high), e, w], "GREY", 2)
        add_face(mesh, [(*r, high), (*s, high), w, e], "GREY", 2)


def add_tower(mesh, x, y, z, eyes):
    def square(half):
        return [(x - half, y - half), (x + half, y - half), (x + half, y + half), (x - half, y + half)]

    shaft, cab = square(3), square(4.5)
    prism(mesh, shaft, [], z - 0.5, z + eyes - 2, "WALL", "GREY")
    prism(mesh, cab, [cab], z + eyes - 2, z + eyes + 1.5, "WATER", "WALL")
    mesh.faces.append(([mesh.vert(*p, z + eyes - 2) for p in cab[::-1]], RAMPS["WALL"] * 16 + 5, False))


def building_objects(field, buildings, tower, eyes):
    groups = {}
    for b in buildings:
        if field.hull.contains(b.shape):
            c = b.shape.centroid
            groups.setdefault((round(c.x / CLUSTER), round(c.y / CLUSTER), b.shape.area < SMALL), []).append(b)
    if tower and eyes:
        home = round(tower[0] / CLUSTER), round(tower[1] / CLUSTER), False
        groups.setdefault(home, [])
    for key, members in sorted(groups.items()):
        meshes = [Mesh(key[0] * CLUSTER, key[1] * CLUSTER) for _ in range(LODS)]
        for lod, least in enumerate((SMALLEST, 1000, 3000)):
            for b in members:
                if b.shape.area >= least:
                    c = b.shape.centroid
                    add_building(meshes[lod], b, float(field.z(c.x, c.y)), lod > 0)
        if tower and eyes and key == home:
            for m in meshes[:3]:
                add_tower(m, *tower, float(field.z(*tower)), eyes)
        yield meshes, 2


# ---- taxiways and aprons -----------------------------------------------------------------

def pavement_parts(field):
    """Convex ones, with their colours. No two pieces overlap, so that it does not matter which is drawn first. They do go a
    metre over the runways' edges, which hides any crack there."""
    taken = shapely.union_all([shapely.LineString([e[1] for e in ends]).buffer(width / 2 - 1, cap_style="flat")
                               for width, ends in field.runways])
    parts = []
    for surface, shape in field.pavements:
        color = RAMPS["TARMAC"] * 16 + (12 if surface == 2 else 9)
        for area in shapely.get_parts(shape.difference(taken)):
            if area.geom_type != "Polygon":
                continue
            for piece in field.by_tile(area):       # the ground of another tile could hide what crosses its edge
                parts += [(part, color) for part in convex_parts(piece)]
        taken = taken.union(shape)
    return parts


def pavement_objects(field, pavement):
    groups = {}
    for part, color in pavement:
        x, y = np.mean(part, axis=0)
        small = shapely.Polygon(part).area < SMALL / 2
        groups.setdefault((round(x / CLUSTER), round(y / CLUSTER), small), []).append((part, color))
    for (gx, gy, small), parts in sorted(groups.items()):
        meshes = [Mesh(gx * CLUSTER, gy * CLUSTER) for _ in range(LODS)]
        for part, color in parts:
            meshes[0].faces.append(([meshes[0].vert(x, y, float(field.z(x, y))) for x, y in part], color, False))
        yield meshes, 2 if small else 0


# ---- runways -----------------------------------------------------------------------------

# the bars of the usual seven, two in a row joined: x, y, width, height of a digit 3 m by 9 m
BARS = {"A": (0, 8, 3, 1), "D": (0, 0, 3, 1), "G": (0, 4, 3, 1), "B": (2, 4, 1, 5), "C": (2, 0, 1, 5),
        "E": (0, 0, 1, 5), "F": (0, 4, 1, 5), "R": (2, 0, 1, 9), "L": (0, 0, 1, 9), "1": (1, 0, 1, 9)}
DIGITS = {"0": "ADRL", "1": "1", "2": "ABGED", "3": "ARGD", "4": "FGR", "5": "AFGCD", "6": "ALGCD", "7": "AR",
          "8": "ADGRL", "9": "AFGRD"}


class Strip:
    """A runway as the pilot landing on it sees it: s metres past the end, d to the right."""

    def __init__(self, field, start, other):
        self.field, self.start = field, start
        self.length = math.dist(start, other)
        self.along = (other - start) / self.length
        self.across = np.array([self.along[1], -self.along[0]])
        self.heading = compass(self.along)
        self.back = (self.heading + 0x8000) & 0xffff

    def at(self, s, d, up=0.0):
        x, y = self.start + self.along * s + self.across * d
        return float(x), float(y), float(self.field.z(x, y)) + up

    def bar(self, mesh, s, d, long, wide):
        mesh.faces.append(([mesh.vert(*self.at(*p)) for p in ((s, d), (s, d + wide), (s + long, d + wide), (s + long, d))],
                           PAINT, False))

    def light(self, mesh, s, d, color, shines=None, rise=0):
        flag = 0 if shines is None else FACE_ONE_WAY
        mesh.faces.append(([mesh.vert(*self.at(s, d, 0.5))], color | flag, (shines or 0, rise)))

    def number(self, mesh, s, name):
        digits = [c for c in name if c in DIGITS]
        for i, c in enumerate(digits):
            left = (i - len(digits) / 2) * 5 + 1
            for x, y, w, h in (BARS[b] for b in DIGITS[c]):
                self.bar(mesh, s + y, left + x, h, w)

    def object(self, s):
        x, y, _ = self.at(s, 0)
        return [Mesh(round(x), round(y)) for _ in range(LODS)]


def runway_pieces(strip, width, shift, shift_far, lit):
    """The centre line and the edge lights."""
    count = max(1, round(strip.length / PIECE))
    pieces = [strip.object(strip.length * (i + 0.5) / count) for i in range(count)]

    def piece(s):
        return pieces[min(count - 1, int(s * count / strip.length))]

    s = shift + 90
    while s + 30 < strip.length - shift_far - 80:
        strip.bar(piece(s)[0], s, -0.5, 30, 1)
        s += 60
    for i in range(int(strip.length // 60) + 1 if lit else 0):
        for d in (-width / 2 - 1.5, width / 2 + 1.5):
            for m in piece(i * 60)[:1 if i % 2 else 2]:
                strip.light(m, i * 60, d, WHITE)
    return [(p, 1) for p in pieces]


def runway_end(strip, width, shift, name, approach, lit):
    """The markings at the threshold, its lights, those before it and those at the far end."""
    near, lights = strip.object(shift), strip.object(shift - 300)
    paint = near[0]
    for k in range(min(4, int((width / 2 - 2.5) / 5) + 1)):
        for d in (2.5 + k * 5, -5.5 - k * 5):
            strip.bar(paint, shift + 6, d, 30, 3)
    strip.number(paint, shift + 48, name)
    for d in (6, -14) if width > 28 and strip.length > 1200 else ():
        strip.bar(paint, shift + 400, d, 50, 8)
    for m in near[:2] if lit else ():
        for k in range(8):
            strip.light(m, shift, (k - 3.5) * width / 8, GREEN, strip.back)
        for k in range(6):
            strip.light(m, 0, (k - 2.5) * width / 6, RED, strip.heading)     # for those going the other way
    # 3 and 4 are the British kind with five bars across, 5 and up shorter ones with one bar
    reach = 900 if approach in (1, 2, 3, 4) else 420 if approach else 0
    bars = {150: 2, 300: 3, 450: 4, 600: 5, 750: 6} if approach in (3, 4) else {300: 4}
    for lod in range(3):
        for s in range(60, reach + 1, 60 if lod < 2 else 120):
            strip.light(lights[lod], shift - s, 0, WHITE, strip.back)
        for s, half in bars.items() if reach and lod < 2 else ():
            for k in range(1, half + 1):
                for side in (-1, 1):
                    strip.light(lights[lod], shift - s, side * k * 4.5, WHITE, strip.back)
    return [(near, 1), (lights, 1)] if reach else [(near, 1)]


def papi_objects(field, papis, project):
    for lat, lon, kind, landing, angle in papis:
        if kind != 2:
            print(f"  a PAPI on the right of its runway is not supported: left out, at {lat}, {lon}")
            continue
        x, y = project(lon, lat)
        meshes = [Mesh(round(x), round(y)) for _ in range(LODS)]
        shines = round((landing + 180) / 360 * 65536) & 0xffff
        for m in meshes[:2]:
            m.faces.append(([m.vert(x, y, float(field.z(x, y)) + 0.5)], WHITE | FACE_ONE_WAY | FACE_PAPI,
                            (shines, round(math.tan(math.radians(angle)) * 16384))))
        yield meshes, 0


def airport_objects(airport, field, names, buildings, tower, project):
    """A list of (meshes, detail); see object_t in scene.h."""
    eyes = airport.tower[2] * 0.3048 if airport.tower else 0
    # of equal depth, the first is drawn first: so what lies flat before what stands
    pavement = pavement_parts(field)
    out = list(pavement_objects(field, pavement)) + list(hold_objects(field, pavement))
    for width, ((a_name, a, a_shift), (b_name, b, b_shift)) in field.runways:
        if a_name in field.soft:
            continue
        lit = a_name in airport.lit
        out += runway_pieces(Strip(field, a, b), width, a_shift, b_shift, lit)
        out += runway_end(Strip(field, a, b), width, a_shift, names[a_name], airport.approach[a_name], lit)
        out += runway_end(Strip(field, b, a), width, b_shift, names[b_name], airport.approach[b_name], lit)
    out += building_objects(field, buildings, tower, eyes)
    return out + list(papi_objects(field, airport.papis, project))
