#!/usr/bin/env python3
"""Builds the offline map tiles the reader's Map screen draws, from OpenStreetMap data.

  pip install osmium shapely
  python3 setup/build_map_tiles.py REGION.osm.pbf OUT_DIR [--bbox W,S,E,N]

REGION.osm.pbf is any OpenStreetMap extract, for example from
https://download.geofabrik.de. Copy the contents of OUT_DIR to a folder named
`maps` on the card, so that the card has /maps/areas, /maps/base and /maps/points. Areas can
share a card, but where two of them meet the last one copied wins a shared tile;
for neighbouring regions, merge the extracts first (osmium merge).

The output is ExplorInk's .tib tile format, version 4, as its reader
(src/activities/map/MapTileReader.cpp) defines it. ExplorInk does not publish
its own tile builder, so this one is written against that reader. Three levels
are written: z13 (streets, buildings), z12 (roads and paths) and z11 (main roads).
Places such as stations and pharmacies go to OUT_DIR/points (map_places.py).

Map data (c) OpenStreetMap contributors, ODbL: https://www.openstreetmap.org/copyright
"""
import argparse
import json
import math
import multiprocessing
import os
import struct
import sys
import time
import zlib
from collections import defaultdict

import osmium
import shapely
from shapely import STRtree
from shapely.geometry import LineString, MultiPolygon, Point, Polygon, box
from shapely.ops import linemerge, polygonize, unary_union

from map_places import (R, SAFETY, TRANSPORT, WORLD, classify, details_of, in_order, join_lines, lround, name_bytes, tile_of,
                        tile_origin, write_places)

FORMAT_VERSION = 4
HEADER_LEN = 37
DIR_ENTRY_LEN = 21
WATER, BUILDINGS, ROADS, PLACES, JUNCTIONS, LANDUSE, RELIEF, ROAD_LABELS = range(1, 9)
LAYER_IDS = (WATER, BUILDINGS, ROADS, PLACES, JUNCTIONS, LANDUSE, RELIEF, ROAD_LABELS)
CELL_GRID = 8
MIN_INDEXED_LAYER_BYTES = 8192
MAX_POINTS = 250  # the reader rejects a record over 256

# MapClassEnum.h
ROAD_CLASS = {
    "motorway": 1, "trunk": 2, "primary": 3, "secondary": 4, "tertiary": 5, "unclassified": 6, "residential": 7,
    "living_street": 8, "service": 9, "pedestrian": 10, "track": 11, "bridleway": 12, "cycleway": 13, "footway": 14,
    "path": 15, "steps": 16, "construction": 17, "ferry": 18, "railway": 19, "aerialway": 20,
}
FLAG_LINK, FLAG_BRIDGE, FLAG_TUNNEL, FLAG_ONEWAY, FLAG_UNPAVED, FLAG_NO_MOTOR, FLAG_NO_BICYCLE, FLAG_NO_FOOT = (
    1 << i for i in range(8))
UNPAVED = {"unpaved", "gravel", "fine_gravel", "compacted", "dirt", "earth", "ground", "grass", "sand", "mud",
           "pebblestone", "rock"}
PUBLIC_ROUTES = {"bus", "trolleybus", "tram", "light_rail", "subway", "train", "monorail", "ferry", "funicular"}
RAILWAY = {"rail", "light_rail", "narrow_gauge", "funicular"}
# MapAreaClass.h
FOREST, BUILT_UP, ROCK = 1, 2, 3
RIVER, STREAM, LAKE = 1, 2, 3
PLACE_RANK = {"city": 0, "town": 1, "village": 2, "suburb": 3, "hamlet": 3, "quarter": 3, "neighbourhood": 4,
              "farm": 4, "isolated_dwelling": 4}


class Lod:
    def __init__(self, z, tolerance, min_area, roads, place_rank, detail):
        self.z = z
        self.tolerance = tolerance  # Mercator metres of simplification
        self.min_area = min_area  # Mercator square metres; smaller areas are left out
        self.roads = frozenset(roads)
        self.place_rank = place_rank
        self.detail = detail  # buildings, streams, street names


LODS = (
    Lod(13, 1.0, 30.0, range(0, 21), 4, True),
    Lod(12, 4.0, 2500.0, set(range(1, 21)) - {9, 14, 16, 17}, 3, False),
    Lod(11, 10.0, 40000.0, (1, 2, 3, 4, 5, 18, 19), 2, False),
)


def lonlat_to_merc(lon, lat):
    return (math.radians(lon) * R, R * math.log(math.tan(math.pi / 4 + math.radians(lat) / 2)))


def merc_to_lonlat(x, y):
    return math.degrees(x / R), math.degrees(2 * math.atan(math.exp(y / R)) - math.pi / 2)


def way_merc(nodes):
    return [lonlat_to_merc(n.lon, n.lat) for n in nodes if n.location.valid()]


class Reader(osmium.SimpleHandler):
    def __init__(self):
        super().__init__()
        self.roads = []  # (LineString, class, flags, name)
        self.streams = []  # (LineString, class)
        self.water = []  # Polygon
        self.landuse = []  # (Polygon, class)
        self.buildings = []
        self.places = []  # (x, y, rank, name)
        self.coast = []
        self.points = []  # map_places.Place
        self.stops = defaultdict(list)  # ("n" or "w", OpenStreetMap id) -> indexes in points
        self.lines = defaultdict(set)  # the same ids -> the bus, tram... lines that call there
        self.wkb = osmium.geom.WKBFactory()

    def node(self, n):
        if not n.tags:
            return
        rank = PLACE_RANK.get(n.tags.get("place"))
        name = n.tags.get("name")
        if rank is not None and name and n.location.valid():
            x, y = lonlat_to_merc(n.location.lon, n.location.lat)
            self.places.append((x, y, rank, name))
        if n.location.valid():
            x, y = lonlat_to_merc(n.location.lon, n.location.lat)
            self.add_points(classify(n.tags), n.tags, x, y, ("n", n.id))

    def add_points(self, places, tags, x, y, osm_id):
        if not places:
            return
        details = details_of(tags, *merc_to_lonlat(x, y))
        for place in places:
            self.stops[osm_id].append(len(self.points))
            self.points.append(place._replace(x=x, y=y, details=details))

    def relation(self, r):
        t = r.tags
        ref = t.get("ref") or t.get("name")
        if t.get("type") != "route" or t.get("route") not in PUBLIC_ROUTES or not ref:
            return
        for m in r.members:
            if m.type in "nw":
                self.lines[m.type, m.ref].add(" ".join(ref.replace(";", " ").replace(",", " ").split()))

    def points_with_lines(self):
        """The places, with the lines of each stop. Only known once the whole file is read."""
        for osm_id, lines in self.lines.items():
            for i in self.stops.get(osm_id, ()):
                p = self.points[i]
                if (p.kind, p.category) == (SAFETY, TRANSPORT):
                    details = tuple(d for d in p.details if d[0] != "lines") + (("lines", join_lines(lines)),)
                    self.points[i] = p._replace(details=in_order(details))
        return self.points

    def way(self, w):
        t = w.tags
        highway = t.get("highway")
        cls = None
        flags = 0
        if highway:
            if t.get("area") == "yes":
                return
            base = highway
            if base.endswith("_link"):
                base = base[:-5]
                flags |= FLAG_LINK
            if base in ("proposed", "platform", "rest_area", "services", "bus_stop", "elevator", "corridor", "razed",
                        "abandoned", "raceway"):
                return
            cls = ROAD_CLASS.get(base, 0)
        elif t.get("railway") in RAILWAY:
            if t.get("service") in ("yard", "siding", "spur"):
                return
            cls = ROAD_CLASS["railway"]
        elif t.get("route") == "ferry":
            cls = ROAD_CLASS["ferry"]
        elif t.get("aerialway") in ("cable_car", "gondola", "chair_lift", "mixed_lift"):
            cls = ROAD_CLASS["aerialway"]
        waterway = t.get("waterway")
        coast = t.get("natural") == "coastline"
        if cls is None and waterway not in ("river", "stream", "canal", "drain") and not coast:
            return
        pts = way_merc(w.nodes)
        if len(pts) < 2:
            return
        line = LineString(pts)
        if coast:
            self.coast.append(line)
        if cls is not None:
            if t.get("bridge", "no") != "no":
                flags |= FLAG_BRIDGE
            if t.get("tunnel", "no") != "no":
                flags |= FLAG_TUNNEL
                if cls == ROAD_CLASS["railway"]:
                    return
            if t.get("oneway") in ("yes", "1", "-1"):
                flags |= FLAG_ONEWAY
            if t.get("surface") in UNPAVED:
                flags |= FLAG_UNPAVED
            if t.get("motor_vehicle", t.get("access")) in ("no", "private"):
                flags |= FLAG_NO_MOTOR
            if t.get("bicycle") == "no":
                flags |= FLAG_NO_BICYCLE
            if t.get("foot") == "no":
                flags |= FLAG_NO_FOOT
            named = highway and cls not in (ROAD_CLASS["footway"], ROAD_CLASS["steps"])
            self.roads.append((line, cls, flags, t.get("name") if named else None))
        elif waterway and t.get("tunnel", "no") == "no":
            self.streams.append((line, RIVER if waterway == "river" else STREAM))

    def area(self, a):
        t = a.tags
        kind = None
        if "building" in t and t.get("building") != "no":
            kind = "building"
        elif t.get("natural") == "water" or t.get("waterway") == "riverbank" or t.get("landuse") == "reservoir":
            kind = "water"
        elif t.get("natural") == "wood" or t.get("landuse") == "forest":
            kind = FOREST
        elif t.get("landuse") in ("residential", "commercial", "industrial", "retail"):
            kind = BUILT_UP
        elif t.get("natural") in ("bare_rock", "scree"):
            kind = ROCK
        points = classify(t)
        if kind is None and not points:
            return
        try:
            geom = shapely.from_wkb(self.wkb.create_multipolygon(a))
        except (RuntimeError, shapely.errors.GEOSException):
            return  # a broken area: the rest of the map is still good
        geom = shapely.transform(geom, _merc_array)
        if points and not geom.is_empty:
            spot = geom.centroid if geom.contains(geom.centroid) else geom.representative_point()
            self.add_points(points, t, spot.x, spot.y, ("w" if a.from_way() else "r", a.orig_id()))
        if kind is None:
            return
        for poly in polygons(geom):
            if kind == "building":
                self.buildings.append(Polygon(poly.exterior))  # courtyards are left out: outlines are one ring
            elif kind == "water":
                self.water.append(poly)
            else:
                self.landuse.append((poly, kind))


def _merc_array(coords):
    import numpy as np
    lat = np.radians(np.clip(coords[:, 1], -85.05, 85.05))
    return np.column_stack((np.radians(coords[:, 0]) * R, R * np.log(np.tan(np.pi / 4 + lat / 2))))


def polygons(geom):
    if geom.is_empty:
        return []
    if geom.geom_type == "Polygon":
        return [geom]
    if hasattr(geom, "geoms"):
        return [p for g in geom.geoms for p in polygons(g)]
    return []


def lines(geom):
    if geom.is_empty:
        return []
    if geom.geom_type == "LineString":
        return [geom]
    if hasattr(geom, "geoms"):
        return [x for g in geom.geoms for x in lines(g)]
    return []


def coast_closures(parts, extent):
    """Joins every loose end of the coast to the edge of the extent. An extract stops the coast where its
    own border does, which is usually short of the edge, and then nothing divides land from sea."""
    coast = unary_union(parts)
    ends = defaultdict(int)
    for line in parts:
        if not line.is_ring:
            ends[line.coords[0]] += 1
            ends[line.coords[-1]] += 1
    w, s, e, n = extent.bounds
    closures = []
    for (x, y), uses in ends.items():
        if uses != 1 or min(x - w, e - x, y - s, n - y) < 0.01:
            continue
        ways = sorted((LineString([(x, y), to]) for to in ((w, y), (e, y), (x, s), (x, n))), key=lambda v: v.length)
        # The shortest way out that does not cross the coast again.
        closures.append(next((v for v in ways if not v.crosses(coast)), ways[0]))
    return closures


def sea_polygons(coast, extent):
    """The sea inside `extent`. OpenStreetMap draws a coastline with the water on its right."""
    if not coast:
        return []
    merged = linemerge(coast) if len(coast) > 1 else coast[0]
    parts = [p for line in lines(merged) for p in lines(line.intersection(extent))]
    if not parts:
        return []
    cells = polygonize(unary_union(parts + coast_closures(parts, extent) + [extent.exterior]))
    # linemerge may reverse a line, so the side is read from the untouched ways.
    segments = []
    for line in coast:
        c = list(line.coords)
        segments += [LineString(c[i:i + 2]) for i in range(len(c) - 1)]
    tree = STRtree(segments)
    sea = []
    for cell in cells:
        water = land = 0.0  # metres of coast seen from its water side and from its land side
        shapely.prepare(cell)
        for i in tree.query(cell, predicate="intersects"):
            (ax, ay), (bx, by) = segments[i].coords
            length = math.hypot(bx - ax, by - ay)
            if length == 0:
                continue
            step = min(0.5, length / 4)
            mx, my = (ax + bx) / 2, (ay + by) / 2
            nx, ny = (by - ay) / length * step, -(bx - ax) / length * step  # right-hand side
            if cell.contains(Point(mx + nx, my + ny)):
                water += length
            if cell.contains(Point(mx - nx, my - ny)):
                land += length
        # Both sides in one cell means the coast did not close: leave it blank rather than flood the land.
        if water > 0 and land < 0.1 * water:
            sea.append(cell)
    return sea


def rings(poly):
    """Splits a polygon into hole-free rings of at most MAX_POINTS points. Areas have no outline, so cuts do not show."""
    todo = [poly]
    while todo:
        p = todo.pop()
        if p.is_empty or p.area < 1:
            continue
        if not p.interiors and len(p.exterior.coords) <= MAX_POINTS:
            yield p.exterior.coords
            continue
        w, s, e, n = p.bounds
        if e - w < 2 and n - s < 2:
            continue
        # Cut through a hole when there is one, so every cut removes at least one.
        c = p.interiors[0].centroid if p.interiors else Point((w + e) / 2, (s + n) / 2)
        if e - w >= n - s:
            halves = (box(w - 1, s - 1, c.x, n + 1), box(c.x, s - 1, e + 1, n + 1))
        else:
            halves = (box(w - 1, s - 1, e + 1, c.y), box(w - 1, c.y, e + 1, n + 1))
        for half in halves:
            todo += polygons(p.intersection(half))


class Layer:
    """Records of one layer, filed by the index cell that holds all of them."""

    def __init__(self, span):
        self.cell = span / CELL_GRID
        self.slots = [[] for _ in range(CELL_GRID * CELL_GRID + 1)]

    def add(self, record, xs, ys):
        c0, c1 = int(max(min(xs), 0) / self.cell), int(max(max(xs), 0) / self.cell)
        r0, r1 = int(max(min(ys), 0) / self.cell), int(max(max(ys), 0) / self.cell)
        inside = min(xs) >= 0 and min(ys) >= 0 and c1 < CELL_GRID and r1 < CELL_GRID
        slot = r0 * CELL_GRID + c0 if inside and c0 == c1 and r0 == r1 else CELL_GRID * CELL_GRID
        self.slots[slot].append(record)

    def data(self):
        return b"".join(b"".join(s) for s in self.slots)

    def index(self):
        out, offset = [struct.pack("<B", len(self.slots))], 0
        for slot in self.slots:
            blob = b"".join(slot)
            out.append(struct.pack("<III", offset, len(blob), zlib.crc32(blob)))
            offset += len(blob)
        return b"".join(out)


def local_points(coords, ox, oy):
    out = []
    for x, y in coords:
        p = (min(max(lround(x - ox), -32768), 32767), min(max(lround(oy - y), -32768), 32767))
        if not out or out[-1] != p:
            out.append(p)
    return out


def add_way(layer, cls, flags, pts, minimum):
    if len(pts) < minimum:
        return
    # Consecutive chunks share a point, so a split line has no gap.
    for start in range(0, len(pts) - 1, MAX_POINTS - 1):
        part = pts[start:start + MAX_POINTS]
        xs, ys = [p[0] for p in part], [p[1] for p in part]
        flat = [v for p in part for v in p]
        layer.add(struct.pack(f"<BBHH{len(flat)}h", cls, 0, flags, len(part), *flat), xs, ys)


def street_labels(roads):
    """One (x, y, dx, dy, run, class, name) per about 120 m of each named street."""
    by_name = defaultdict(list)
    for line, cls, _, name in roads:
        if name:
            by_name[(name, cls)].append(line)
    out = []
    for (name, cls), parts in by_name.items():
        merged = linemerge(parts) if len(parts) > 1 else parts[0]
        for line in lines(merged):
            count = max(1, int(line.length / 120))
            for i in range(count):
                best = straight_run(line, line.length * i / count, line.length * (i + 1) / count)
                if best:
                    out.append((*best, cls, name))
    return out


def straight_run(line, start, end):
    """The straightest stretch of `line` between two distances: its middle, direction and length."""
    best = None
    steps = max(1, min(8, int((end - start) / 40)))
    for i in range(steps):
        at = start + (end - start) * (i + 0.5) / steps
        a, b = line.interpolate(max(at - 5, 0)), line.interpolate(min(at + 5, line.length))
        length = math.hypot(b.x - a.x, b.y - a.y)
        if length < 0.5:
            continue
        dx, dy = (b.x - a.x) / length, (b.y - a.y) / length
        m = line.interpolate(at)
        reach = []
        for sign in (-1, 1):
            d = 0
            while d < 200:
                p_at = at + sign * (d + 10)
                if p_at < 0 or p_at > line.length:
                    break
                p = line.interpolate(p_at)
                if abs((p.x - m.x) * dy - (p.y - m.y) * dx) > 5:
                    break
                d += 10
            reach.append(d)
        run = 2 * min(reach)
        if run >= 20 and (best is None or run > best[4]):
            best = (m.x, m.y, dx, dy, run)
    return best


def tile_bytes(z, col, row, layers, epochs):
    ox, oy = tile_origin(z, col, row)
    blobs = []
    for lid in LAYER_IDS:
        layer = layers.get(lid)
        data = layer if isinstance(layer, bytes) else layer.data() if layer else b""
        blobs.append((lid, data, layer))
    offset = HEADER_LEN + DIR_ENTRY_LEN * len(blobs)
    directory, body = [], []
    index_at = offset + sum(len(d) for _, d, _ in blobs)
    tail = []
    for lid, data, layer in blobs:
        ioff = ilen = 0
        if isinstance(layer, Layer) and len(data) >= MIN_INDEXED_LAYER_BYTES:
            idx = layer.index()
            ioff, ilen = index_at, len(idx)
            index_at += ilen
            tail.append(idx)
        directory.append(struct.pack("<BIIIII", lid, offset, len(data), zlib.crc32(data), ioff, ilen))
        body.append(data)
        offset += len(data)
    directory = b"".join(directory)

    def header(crc):
        return struct.pack("<4sHBIIiiIIBIB", b"TIB1", FORMAT_VERSION, z, col, row, ox, oy, *epochs, 0, crc, len(blobs))

    return header(zlib.crc32(header(0) + directory)) + directory + b"".join(body) + b"".join(tail)


def by_tile(items, z):
    """Files items that start with x, y under the tile they are on, in the order given."""
    out = defaultdict(list)
    for item in items:
        out[tile_of(item[0], item[1], z)].append(item)
    return out


_draw_column = None  # set just before the workers are forked, so they share the map data


def _run_column(col):
    return _draw_column(col)


def for_columns(draw, cols):
    """draw(col) for every column, on all processors where the system can fork (Linux)."""
    global _draw_column
    jobs = min(os.cpu_count() or 1, len(cols))
    if jobs < 2 or not sys.platform.startswith("linux"):
        return [draw(col) for col in cols]
    _draw_column = draw
    with multiprocessing.get_context("fork").Pool(jobs) as pool:
        return pool.map(_run_column, cols, chunksize=1)


def build_lod(lod, src, sea, extent, shape, out_dir, epochs):
    span = WORLD / (1 << lod.z)
    w, s, e, n = extent.bounds
    c0, r0 = tile_of(w, n, lod.z)
    c1, r1 = tile_of(e, s, lod.z)

    roads = [r for r in src.roads if r[1] in lod.roads]
    road_geoms = [r[0].simplify(lod.tolerance, preserve_topology=False) for r in roads]
    streams = [r for r in src.streams if lod.detail or r[1] == RIVER]
    stream_geoms = [r[0].simplify(lod.tolerance, preserve_topology=False) for r in streams]
    areas, area_kinds = [], []
    for poly, kind in [(p, (WATER, LAKE)) for p in src.water] + [(p, (LANDUSE, k)) for p, k in src.landuse]:
        if poly.area >= lod.min_area:
            simple = poly.simplify(lod.tolerance)
            areas.append(simple if simple.is_valid else simple.buffer(0))
            area_kinds.append(kind)
    for poly in sea:
        areas.append(poly.simplify(lod.tolerance))
        area_kinds.append((WATER, LAKE))
    buildings = [b.simplify(0.7) for b in src.buildings if b.area >= lod.min_area] if lod.detail else []
    places = by_tile(sorted((p for p in src.places if p[2] <= lod.place_rank), key=lambda p: p[2]), lod.z)
    labels = by_tile(sorted(street_labels(src.roads), key=lambda v: (v[5], -v[4])) if lod.detail else [], lod.z)

    trees = [STRtree(g) for g in (road_geoms, stream_geoms, areas, buildings)]

    def draw(col):
        written, total = [], 0
        for row in range(r0, r1 + 1):
            ox, oy = tile_origin(lod.z, col, row)
            tile = box(ox, oy - span, ox + span, oy)
            if shape is not None and not shape.intersects(tile):
                continue
            layers = defaultdict(lambda: Layer(span))
            for i in trees[0].query(tile, predicate="intersects"):
                for part in lines(road_geoms[i].intersection(tile)):
                    add_way(layers[ROADS], roads[i][1], roads[i][2], local_points(part.coords, ox, oy), 2)
            for i in trees[1].query(tile, predicate="intersects"):
                for part in lines(stream_geoms[i].intersection(tile)):
                    add_way(layers[WATER], streams[i][1], 0, local_points(part.coords, ox, oy), 2)
            for i in trees[2].query(tile, predicate="intersects"):
                lid, cls = area_kinds[i]
                for poly in polygons(areas[i].intersection(tile)):
                    for ring in rings(poly):
                        add_way(layers[lid], cls, 0, local_points(ring, ox, oy), 4)
            # A building keeps its outline, so it is written whole to every tile it touches rather than cut.
            for i in trees[3].query(tile, predicate="intersects"):
                pts = local_points(buildings[i].exterior.coords, ox, oy)
                if len(pts) <= MAX_POINTS:
                    add_way(layers[BUILDINGS], 0, 0, pts, 4)
            blob = b""
            for x, y, rank, name in places.get((col, row), ()):
                raw = name_bytes(name)
                blob += struct.pack("<hhBB", lround(x - ox), lround(oy - y), rank, len(raw)) + raw
            if blob:
                layers[PLACES] = blob
            blob = b""
            for x, y, dx, dy, run, cls, name in labels.get((col, row), ()):
                raw = name_bytes(name)
                ground = run * math.cos(math.radians(merc_to_lonlat(x, y)[1]))
                blob += struct.pack("<hhbbBBB", lround(x - ox), lround(oy - y), lround(dx * 127),
                                    lround(-dy * 127), min(255, int(ground)), cls, len(raw)) + raw
            if blob:
                layers[ROAD_LABELS] = blob
            if not layers:
                continue  # the reader hatches a missing tile; an empty one would claim there is nothing there
            data = tile_bytes(lod.z, col, row, layers, epochs)
            path = os.path.join(out_dir, "base", str(lod.z), str(col), f"{row}.tib")
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "wb") as f:
                f.write(data)
            written.append((col, row))
            total += len(data)
        return written, total

    done = for_columns(draw, range(c0, c1 + 1))
    written = {tile for tiles, _ in done for tile in tiles}
    total = sum(size for _, size in done)
    print(f"  z{lod.z}: {len(written)} tiles, {total / 1e6:.1f} MB", flush=True)
    return total, written


def start_view(src, extent):
    """Where the map opens the first time: the most important place nearest the middle."""
    c = extent.centroid
    inside = [p for p in src.places if extent.contains(Point(p[0], p[1]))]
    if inside:
        best = min(inside, key=lambda p: (p[2], math.hypot(p[0] - c.x, p[1] - c.y)))
        return merc_to_lonlat(best[0], best[1])
    return merc_to_lonlat(c.x, c.y)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("input", help="OpenStreetMap extract (.osm.pbf, .osm.gz, .osm)")
    ap.add_argument("output", help="folder to write; copy its contents to /maps on the card")
    ap.add_argument("--bbox", help="only this area: west,south,east,north in degrees")
    ap.add_argument("--shape", help="GeoJSON file with an outline: only the tiles it touches are written")
    ap.add_argument("--name", help="name of the map (default: the input file's name)")
    args = ap.parse_args()

    began = time.time()
    src = Reader()
    src.apply_file(args.input, locations=True, idx="flex_mem")
    if args.bbox:
        w, s, e, n = (float(v) for v in args.bbox.split(","))
        if not (w < e and s < n):
            sys.exit("--bbox must be west,south,east,north")
        extent = box(*lonlat_to_merc(w, s), *lonlat_to_merc(e, n))
    else:
        header = osmium.io.Reader(args.input).header().box()
        if header.valid():
            bl, tr = header.bottom_left, header.top_right
            extent = box(*lonlat_to_merc(bl.lon, bl.lat), *lonlat_to_merc(tr.lon, tr.lat))
        elif src.roads:
            extent = box(*shapely.total_bounds([r[0] for r in src.roads]))
        else:
            sys.exit("no roads in this file, and it names no area: pass --bbox")
    shape = None
    if args.shape:
        with open(args.shape, encoding="utf-8") as f:
            data = json.load(f)
        parts = [v["geometry"] for v in data["features"]] if "features" in data else [data.get("geometry", data)]
        shape = shapely.transform(unary_union([shapely.geometry.shape(p) for p in parts]), _merc_array)
        extent = extent.intersection(box(*shape.bounds))
        if extent.area == 0:
            sys.exit("--shape lies outside the map data")
        shapely.prepare(shape)
    if not src.roads and not src.water and not src.landuse:
        sys.exit("nothing to draw in this file")
    print(f"read {len(src.roads)} roads, {len(src.buildings)} buildings, {len(src.places)} places "
          f"in {time.time() - began:.0f} s", flush=True)

    # Areas outside the extent are left out: the outer tiles would only be half drawn.
    # The format has room for two dates, which the reader does not use. Zero, so that a tile whose map did not change
    # stays the same file and is not fetched again.
    epochs = (0, 0)
    # Out to the edge of the outermost tiles, so the water does not stop halfway across one.
    w, s, e, n = extent.bounds
    first, last = tile_of(w, n, LODS[0].z), tile_of(e, s, LODS[0].z)
    west, north = tile_origin(LODS[0].z, *first)
    east, south = tile_origin(LODS[0].z, last[0] + 1, last[1] + 1)
    sea = sea_polygons(src.coast, box(west, south, east, north))
    built = [build_lod(lod, src, sea, extent, shape, args.output, epochs) for lod in LODS]
    total = sum(size for size, _ in built)
    # Places go where this run drew the map, so that both come from the same extract.
    total += write_places(src.points_with_lines(), built[0][1], args.output)
    lon, lat = start_view(src, extent)
    name = args.name or os.path.basename(args.input).split(".")[0]
    os.makedirs(os.path.join(args.output, "areas"), exist_ok=True)
    slug = "".join(c if c.isalnum() else "-" for c in name).strip("-") or "map"
    with open(os.path.join(args.output, "areas", f"{slug}.area"), "w", encoding="utf-8") as f:
        f.write(f"name={name}\nlat={lat:.6f}\nlon={lon:.6f}\n")
    print(f"done in {time.time() - began:.0f} s, {total / 1e6:.1f} MB")


if __name__ == "__main__":
    main()
