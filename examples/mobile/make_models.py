#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 admiraly
# SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
"""Makes the demo's models as glTF files, the way a modelling program would export them: a hero with a skeleton, a sword
in the hand and animations, an imp, and the arena. Everything is computed here; nothing is downloaded.

    python examples/mobile/make_models.py OUTPUT_DIRECTORY        writes hero.glb, imp.glb, arena.glb

asset_cook turns them into packs (docs/MOBILE.md). Metres, y up, figures look along +z; their right hand is at -x.
"""
import json
import math
import os
import random
import struct
import sys
import zlib

FPS = 30


# ---------- small math ----------

def quat(rx=0.0, ry=0.0, rz=0.0):
    """Degrees; turns about z first, then x, then y."""
    def one(axis, degrees):
        q = [0.0, 0.0, 0.0, math.cos(math.radians(degrees) / 2)]
        q[axis] = math.sin(math.radians(degrees) / 2)
        return q

    def mul(a, b):
        return [a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
                a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]]
    return mul(one(1, ry), mul(one(0, rx), one(2, rz)))


def unit(v):
    size = math.sqrt(sum(x * x for x in v)) or 1.0
    return [x / size for x in v]


def ease(t):
    t = min(max(t, 0.0), 1.0)
    return t * t * (3 - 2 * t)


def path(t, *points):
    """A value that goes smoothly through (time, value) points."""
    for (t0, v0), (t1, v1) in zip(points, points[1:]):
        if t <= t1:
            return v0 + (v1 - v0) * ease((t - t0) / (t1 - t0))
    return points[-1][1]


# ---------- shapes ----------

class Shape:
    """Triangles of one material. Vertices: position, uv, {joint: weight}."""

    def __init__(self):
        self.pos, self.uv, self.weights, self.triangles, self.normals = [], [], [], [], []

    def vertex(self, pos, uv, weights):
        self.pos.append(list(pos))
        self.uv.append(list(uv))
        self.weights.append(weights)
        self.normals.append(None)
        return len(self.pos) - 1

    def smooth(self, first_vertex, first_triangle):
        """Normals shared by all vertices that were added at the same place since first_vertex."""
        total = {}

        def key(i):
            return tuple(round(x, 5) for x in self.pos[i])
        for a, b, c in self.triangles[first_triangle:]:
            u = [self.pos[b][k] - self.pos[a][k] for k in range(3)]
            v = [self.pos[c][k] - self.pos[a][k] for k in range(3)]
            n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]]
            for i in (a, b, c):
                have = total.setdefault(key(i), [0.0, 0.0, 0.0])
                for k in range(3):
                    have[k] += n[k]
        for i in range(first_vertex, len(self.pos)):
            self.normals[i] = unit(total.get(key(i), [0.0, 1.0, 0.0]))

    def tube(self, rings, segments=12, along="y", wrap=1.0, closed=True):
        """rings, from one end to the other: ((x, y, z), radius across, radius deep, weights)."""
        first, first_triangle = len(self.pos), len(self.triangles)
        length = 0.0
        for r, (center, wide, deep, weights) in enumerate(rings):
            if r > 0:
                length += math.dist(center, rings[r - 1][0])
            for s in range(segments + 1):
                a = 2 * math.pi * s / segments
                x, d = math.sin(a) * wide, math.cos(a) * deep
                offset = (x, 0.0, d) if along == "y" else (x, d, 0.0)
                self.vertex([center[k] + offset[k] for k in range(3)], (wrap * s / segments, length), weights)
        rising = rings[-1][0][1 if along == "y" else 2] > rings[0][0][1 if along == "y" else 2]
        flip = rising == (along == "y")
        for r in range(len(rings) - 1):
            for s in range(segments):
                a, b = first + r * (segments + 1) + s, first + (r + 1) * (segments + 1) + s
                for t in ((a, a + 1, b), (a + 1, b + 1, b)):
                    self.triangles.append(t if flip else (t[0], t[2], t[1]))
        if closed:
            for r, outward in ((0, not flip), (len(rings) - 1, flip)):
                center, _, _, weights = rings[r]
                middle = self.vertex(center, (0.5, 0.5), weights)
                for s in range(segments):
                    a = first + r * (segments + 1) + s
                    self.triangles.append((middle, a, a + 1) if outward else (middle, a + 1, a))
        self.smooth(first, first_triangle)

    def ball(self, center, radius, weights, segments=12, rows=7, top=1.0, bottom=-1.0):
        """radius: (across, up, deep). top and bottom cut it: 1 is the pole, 0 the middle, -1 the other pole."""
        rings = []
        for i in range(rows + 1):
            h = math.asin(bottom) + (math.asin(top) - math.asin(bottom)) * i / rows
            w = max(math.cos(h), 0.02)
            rings.append(((center[0], center[1] + math.sin(h) * radius[1], center[2]), w * radius[0], w * radius[2], weights))
        self.tube(rings, segments)

    def box(self, low, high, weights, taper=1.0):
        """taper narrows the far (+z) end."""
        first, first_triangle = len(self.pos), len(self.triangles)
        cx, cy = (low[0] + high[0]) / 2, (low[1] + high[1]) / 2

        def corner(x, y, z):
            t = taper if z else 1.0
            return [cx + ((high if x else low)[0] - cx) * t, cy + ((high if y else low)[1] - cy) * t, (high if z else low)[2]]
        for axis in range(3):
            for side in (0, 1):
                quad = []
                for u, v in ((0, 0), (1, 0), (1, 1), (0, 1)):
                    c = [0, 0, 0]
                    c[axis], c[(axis + 1) % 3], c[(axis + 2) % 3] = side, u, v
                    quad.append(self.vertex(corner(*c), (u, v), weights))
                if not side:
                    quad.reverse()
                self.triangles += [(quad[0], quad[1], quad[2]), (quad[0], quad[2], quad[3])]
                n = [0.0, 0.0, 0.0]
                n[axis] = 1.0 if side else -1.0
                for i in quad:
                    self.normals[i] = n
        return first, first_triangle


# ---------- pictures ----------

def png(width, height, pixels):
    rows = b"".join(b"\0" + pixels[y * width * 3:(y + 1) * width * 3] for y in range(height))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b""))


def noise(size, cells, seed):
    """Smooth noise in 0..1 that repeats at the edges."""
    r = random.Random(seed)
    grid = [[r.random() for _ in range(cells)] for _ in range(cells)]
    out = []
    steps = [(int(i * cells / size), ease(i * cells / size % 1.0)) for i in range(size)]
    for iy, fy in steps:
        a, b = grid[iy], grid[(iy + 1) % cells]
        for ix, fx in steps:
            top = a[ix] + (a[(ix + 1) % cells] - a[ix]) * fx
            low = b[ix] + (b[(ix + 1) % cells] - b[ix]) * fx
            out.append(top + (low - top) * fy)
    return out


def picture(size, color):
    """color(x, y) -> (r, g, b) in 0..1"""
    data = bytearray()
    for y in range(size):
        for x in range(size):
            data += bytes(int(min(max(c, 0.0), 1.0) * 255 + 0.5) for c in color(x, y))
    return png(size, size, bytes(data))


def stone_pictures(size=256, across=4):
    """Slabs with bevelled edges, their colour and their normal map."""
    rough, fine = noise(size, 16, 3), noise(size, 64, 4)
    tone = random.Random(5)
    tones = [[0.75 + 0.25 * tone.random() for _ in range(across)] for _ in range(across)]
    slab = size // across

    def edge(x, y):
        row = y // slab
        x = (x + (row % 2) * slab // 2) % size
        gap = min(x % slab, slab - 1 - x % slab, y % slab, slab - 1 - y % slab)
        return min(gap / 5.0, 1.0), tones[row % across][x // slab]

    height = []
    for y in range(size):
        for x in range(size):
            e, t = edge(x, y)
            height.append(e * 1.6 + rough[y * size + x] * 1.2 + fine[y * size + x] * 0.5 + t)

    def color(x, y):
        e, t = edge(x, y)
        v = (0.35 + 0.65 * e) * t * (0.62 + 0.25 * rough[y * size + x] + 0.13 * fine[y * size + x])
        return v * 0.62, v * 0.60, v * 0.66

    def normal(x, y):
        dx = height[y * size + (x + 1) % size] - height[y * size + x - 1 + (size if x == 0 else 0)]
        dy = height[(y + 1) % size * size + x] - height[(y - 1) % size * size + x]
        n = unit([-dx, dy, 1.6])
        return tuple(0.5 + 0.5 * c for c in n)
    return picture(size, color), picture(size, normal)


def cloth_picture(size=64):
    worn = noise(size, 8, 9)

    def color(x, y):
        thread = 0.86 + 0.08 * ((x // 2 + y // 2) % 2) + 0.12 * worn[y * size + x]
        return thread, thread, thread
    return picture(size, color)


# ---------- glTF ----------

class File:
    def __init__(self):
        self.data = bytearray()
        self.doc = {"asset": {"version": "2.0", "generator": "Sutekh examples/mobile/make_models.py"}, "scene": 0,
                    "scenes": [{"nodes": []}], "nodes": [], "meshes": [], "materials": [], "accessors": [], "bufferViews": []}

    def view(self, data):
        while len(self.data) % 4:
            self.data.append(0)
        self.doc["bufferViews"].append({"buffer": 0, "byteOffset": len(self.data), "byteLength": len(data)})
        self.data += data
        return len(self.doc["bufferViews"]) - 1

    def accessor(self, rows, kind="VEC3", component=5126, bounds=False):
        code = {5126: "f", 5125: "I", 5121: "B"}[component]
        flat = [x for row in rows for x in (row if isinstance(row, (list, tuple)) else (row,))]
        a = {"bufferView": self.view(struct.pack("<%d%s" % (len(flat), code), *flat)), "componentType": component,
             "count": len(rows), "type": kind}
        if bounds:
            columns = list(zip(*[row if isinstance(row, (list, tuple)) else (row,) for row in rows]))
            a["min"] = [struct.unpack("<f", struct.pack("<f", min(c)))[0] for c in columns]
            a["max"] = [struct.unpack("<f", struct.pack("<f", max(c)))[0] for c in columns]
        self.doc["accessors"].append(a)
        return len(self.doc["accessors"]) - 1

    def texture(self, name, image):
        d = self.doc
        d.setdefault("images", []).append({"name": name, "mimeType": "image/png", "bufferView": self.view(image)})
        d.setdefault("textures", []).append({"source": len(d["images"]) - 1})
        return len(d["textures"]) - 1

    def material(self, name, color, rough=0.8, metal=0.0, glow=None, texture=None, normal=None, both=False):
        m = {"name": name, "pbrMetallicRoughness": {"baseColorFactor": list(color) + [1.0], "roughnessFactor": rough,
                                                    "metallicFactor": metal}}
        if texture is not None:
            m["pbrMetallicRoughness"]["baseColorTexture"] = {"index": texture}
        if normal is not None:
            m["normalTexture"] = {"index": normal}
        if glow is not None:
            m["emissiveFactor"] = [min(c, 1.0) for c in glow]
            m.setdefault("extensions", {})["KHR_materials_emissive_strength"] = {"emissiveStrength": 4.0}
            self.doc["extensionsUsed"] = ["KHR_materials_emissive_strength"]
        if both:
            m["doubleSided"] = True
        self.doc["materials"].append(m)
        return len(self.doc["materials"]) - 1

    def mesh(self, name, parts, joints=None):
        """parts: {material: Shape}. joints: the names in the skin's order, for a mesh with weights."""
        primitives = []
        for material, s in parts.items():
            attributes = {"POSITION": self.accessor(s.pos, bounds=True), "NORMAL": self.accessor(s.normals),
                          "TEXCOORD_0": self.accessor(s.uv, "VEC2")}
            if joints is not None:
                index, weight = [], []
                for w in s.weights:
                    pairs = (sorted(w.items(), key=lambda p: -p[1]) + [(joints[0], 0.0)] * 4)[:4]
                    index.append([joints.index(j) if v > 0 else 0 for j, v in pairs])
                    weight.append([v / sum(w.values()) for _, v in pairs])
                attributes["JOINTS_0"] = self.accessor(index, "VEC4", 5121)
                attributes["WEIGHTS_0"] = self.accessor(weight, "VEC4")
            primitives.append({"attributes": attributes, "indices": self.accessor([i for t in s.triangles for i in t], "SCALAR", 5125),
                               "material": material})
        self.doc["meshes"].append({"name": name, "primitives": primitives})
        return len(self.doc["meshes"]) - 1

    def node(self, parent=None, **fields):
        self.doc["nodes"].append(fields)
        i = len(self.doc["nodes"]) - 1
        if parent is None:
            self.doc["scenes"][0]["nodes"].append(i)
        else:
            self.doc["nodes"][parent].setdefault("children", []).append(i)
        return i

    def skeleton(self, joints):
        """joints: [(name, parent name or None, position in the model)]. Returns {name: node}."""
        place = {n: p for n, _, p in joints}
        self.rest = {}
        nodes = {}
        for name, parent, p in joints:
            self.rest[name] = [p[k] - (place[parent][k] if parent else 0.0) for k in range(3)]
            nodes[name] = self.node(nodes.get(parent), name=name, translation=self.rest[name])
        inverse = [[1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -p[0], -p[1], -p[2], 1] for _, _, p in joints]
        self.doc["skins"] = [{"joints": list(nodes.values()), "inverseBindMatrices": self.accessor(inverse, "MAT4")}]
        self.joints = nodes
        return nodes

    def animation(self, name, seconds, pose, events=None):
        """pose(t in 0..1) -> {joint: (rx, ry, rz)} in degrees, and {"joint@": (x, y, z)} to move it from its place."""
        count = max(int(round(seconds * FPS)), 1)
        poses = [pose(i / count) for i in range(count + 1)]
        times = self.accessor([seconds * i / count for i in range(count + 1)], "SCALAR", bounds=True)
        samplers, channels = [], []
        for key in poses[0]:
            joint = key.rstrip("@")
            if key.endswith("@"):
                values = self.accessor([[a + b for a, b in zip(self.rest[joint], p[key])] for p in poses])
            else:
                values = self.accessor([quat(*p[key]) for p in poses], "VEC4")
            samplers.append({"input": times, "output": values})
            channels.append({"sampler": len(samplers) - 1,
                             "target": {"node": self.joints[joint], "path": "translation" if key.endswith("@") else "rotation"}})
        a = {"name": name, "samplers": samplers, "channels": channels}
        if events:
            a["extras"] = {"events": events}
        self.doc.setdefault("animations", []).append(a)

    def write(self, path_):
        self.doc["buffers"] = [{"byteLength": len(self.data)}]
        text = json.dumps(self.doc, separators=(",", ":")).encode()
        text += b" " * (-len(text) % 4)
        data = bytes(self.data) + b"\0" * (-len(self.data) % 4)
        with open(path_, "wb") as f:
            f.write(struct.pack("<4sII", b"glTF", 2, 28 + len(text) + len(data)))
            f.write(struct.pack("<I4s", len(text), b"JSON") + text)
            f.write(struct.pack("<I4s", len(data), b"BIN\0") + data)


# ---------- the hero ----------

def hero(path_):
    f = File()
    joints = [
        ("root", None, (0, 0, 0)), ("hips", "root", (0, 0.92, 0)), ("spine", "hips", (0, 1.05, 0)),
        ("chest", "spine", (0, 1.22, 0)), ("neck", "chest", (0, 1.46, 0)), ("head", "neck", (0, 1.54, 0)),
        ("cape1", "chest", (0, 1.42, -0.13)), ("cape2", "cape1", (0, 1.08, -0.18)), ("cape3", "cape2", (0, 0.74, -0.22)),
    ]
    for side, x in (("R", -1), ("L", 1)):
        joints += [("arm." + side, "chest", (x * 0.225, 1.39, 0)), ("forearm." + side, "arm." + side, (x * 0.245, 1.14, 0)),
                   ("hand." + side, "forearm." + side, (x * 0.25, 0.90, 0.01)),
                   ("thigh." + side, "hips", (x * 0.10, 0.90, 0)), ("shin." + side, "thigh." + side, (x * 0.11, 0.50, 0.01)),
                   ("foot." + side, "shin." + side, (x * 0.11, 0.10, -0.01))]
    nodes = f.skeleton(joints)
    weave = f.texture("weave", cloth_picture())
    tunic = f.material("tunic", (0.05, 0.12, 0.42), 0.9, texture=weave)
    dark = f.material("trousers", (0.05, 0.05, 0.08), 0.9, texture=weave)
    cape = f.material("cape", (0.45, 0.03, 0.04), 0.85, texture=weave, both=True)
    steel = f.material("steel", (0.62, 0.66, 0.72), 0.35, 0.9)
    gold = f.material("gold", (0.85, 0.55, 0.15), 0.35, 0.9)
    leather = f.material("leather", (0.16, 0.08, 0.04), 0.7)
    light = f.material("light", (0.1, 0.5, 0.9), 0.4, glow=(0.15, 0.6, 1.0))
    s = {m: Shape() for m in (tunic, dark, cape, steel, gold, leather, light)}

    def half(a, b, t=0.5):
        return {a: 1 - t, b: t}
    # body: tunic, skirt that follows the legs a little, chest plate, belt
    s[tunic].tube([((0, 0.86, 0), 0.15, 0.115, {"hips": 1}), ((0, 0.96, 0), 0.155, 0.115, {"hips": 1}),
                   ((0, 1.06, 0), 0.14, 0.105, half("hips", "spine")), ((0, 1.16, 0), 0.155, 0.115, half("spine", "chest")),
                   ((0, 1.28, 0), 0.19, 0.13, {"chest": 1}), ((0, 1.39, 0), 0.19, 0.12, {"chest": 1}),
                   ((0, 1.46, 0), 0.10, 0.09, {"chest": 0.6, "neck": 0.4}), ((0, 1.54, 0), 0.06, 0.065, {"neck": 1})], 16, wrap=3)
    for side, x in (("R", -1), ("L", 1)):
        first = len(s[tunic].pos)
        thigh = "thigh." + side
        rows = [(0.96, 0.0), (0.84, 0.35), (0.70, 0.6), (0.58, 0.7)]
        for r, (y, t) in enumerate(rows):  # half a skirt, open at the sides
            for k in range(8):
                a = math.pi * (0.03 + 0.94 * k / 7)
                w = 0.165 + 0.05 * r
                s[tunic].vertex((x * math.sin(a) * w, y, math.cos(a) * w * 0.85), (k / 3, y * 2), half("hips", thigh, t))
        start = len(s[tunic].triangles)
        for r in range(3):
            for k in range(7):
                a, b = first + r * 8 + k, first + (r + 1) * 8 + k
                quads = [(a, b, a + 1), (a + 1, b, b + 1)]
                s[tunic].triangles += quads if x > 0 else [(q[0], q[2], q[1]) for q in quads]
        s[tunic].smooth(first, start)
    s[steel].tube([((0, 1.13, 0.005), 0.165, 0.13, half("spine", "chest")), ((0, 1.22, 0.01), 0.195, 0.155, {"chest": 1}),
                   ((0, 1.32, 0.012), 0.205, 0.158, {"chest": 1}), ((0, 1.40, 0.0), 0.175, 0.125, {"chest": 1}),
                   ((0, 1.44, 0.0), 0.12, 0.10, {"chest": 1})], 16)
    s[leather].tube([((0, 0.93, 0), 0.170, 0.130, {"hips": 1}), ((0, 1.0, 0), 0.165, 0.127, {"hips": 1})], 16)
    s[gold].box((-0.04, 0.93, 0.12), (0.04, 1.0, 0.145), {"hips": 1})
    s[light].ball((0, 1.31, 0.155), (0.03, 0.03, 0.025), {"chest": 1}, 8, 4)
    # helmet: visor slit that glows, crest
    head = {"head": 1}
    s[steel].tube([((0, 1.545, 0.005), 0.085, 0.09, head), ((0, 1.60, 0.01), 0.112, 0.125, head), ((0, 1.70, 0.008), 0.118, 0.13, head),
                   ((0, 1.78, 0.0), 0.105, 0.115, head), ((0, 1.835, -0.005), 0.06, 0.07, head), ((0, 1.85, -0.008), 0.015, 0.02, head)], 14)
    s[light].box((-0.075, 1.675, 0.10), (0.075, 1.70, 0.139), head)
    s[gold].box((-0.012, 1.58, 0.11), (0.012, 1.80, 0.146), head)
    s[cape].tube([((0, 1.80, 0.09), 0.012, 0.03, head), ((0, 1.90, 0.05), 0.018, 0.05, head), ((0, 1.93, -0.03), 0.02, 0.06, head),
                  ((0, 1.88, -0.12), 0.018, 0.05, head), ((0, 1.76, -0.18), 0.012, 0.03, head), ((0, 1.66, -0.19), 0.004, 0.01, head)], 8)
    for side, x in (("R", -1), ("L", 1)):
        arm, forearm, hand = "arm." + side, "forearm." + side, "hand." + side
        thigh, shin, foot = "thigh." + side, "shin." + side, "foot." + side
        s[tunic].tube([((x * 0.20, 1.41, 0), 0.05, 0.055, half("chest", arm)), ((x * 0.225, 1.36, 0), 0.058, 0.06, {arm: 1}),
                       ((x * 0.24, 1.20, 0), 0.046, 0.05, {arm: 1}), ((x * 0.245, 1.14, 0), 0.044, 0.048, half(arm, forearm)),
                       ((x * 0.247, 1.06, 0.002), 0.042, 0.045, {forearm: 1})], 10, wrap=2)
        s[steel].tube([((x * 0.246, 1.10, 0), 0.056, 0.058, {forearm: 1}), ((x * 0.248, 1.0, 0.004), 0.048, 0.05, {forearm: 1}),
                       ((x * 0.25, 0.92, 0.008), 0.043, 0.043, {forearm: 1})], 10)
        s[leather].ball((x * 0.25, 0.875, 0.015), (0.038, 0.052, 0.045), {hand: 1}, 8, 5)
        s[steel].ball((x * 0.235, 1.385, 0), (0.105, 0.10, 0.105), half("chest", arm, 0.65), 12, 5, bottom=-0.25)
        s[gold].tube([((x * 0.236, 1.352, 0), 0.107, 0.107, half("chest", arm, 0.65)),
                      ((x * 0.236, 1.37, 0), 0.109, 0.109, half("chest", arm, 0.65))], 12)
        s[dark].tube([((x * 0.085, 0.93, 0), 0.075, 0.09, half("hips", thigh)), ((x * 0.10, 0.84, 0), 0.082, 0.09, {thigh: 1}),
                      ((x * 0.108, 0.60, 0.005), 0.062, 0.068, {thigh: 1}), ((x * 0.11, 0.50, 0.01), 0.056, 0.062, half(thigh, shin)),
                      ((x * 0.11, 0.42, 0.005), 0.052, 0.058, {shin: 1})], 10, wrap=2)
        s[steel].tube([((x * 0.11, 0.53, 0.018), 0.05, 0.05, half(thigh, shin, 0.7)), ((x * 0.11, 0.46, 0.01), 0.066, 0.07, {shin: 1}),
                       ((x * 0.11, 0.34, 0.0), 0.062, 0.068, {shin: 1}), ((x * 0.11, 0.12, -0.005), 0.046, 0.05, {shin: 1})], 10)
        s[leather].tube([((x * 0.11, 0.065, -0.085), 0.03, 0.03, {foot: 1}), ((x * 0.11, 0.075, -0.05), 0.048, 0.07, {foot: 1}),
                         ((x * 0.112, 0.06, 0.05), 0.052, 0.055, {foot: 1}), ((x * 0.114, 0.045, 0.13), 0.045, 0.04, {foot: 1}),
                         ((x * 0.114, 0.035, 0.17), 0.02, 0.02, {foot: 1})], 10, along="z")
    # cape: a sheet, wider and further back towards the ground
    first, start = len(s[cape].pos), len(s[cape].triangles)
    for r in range(10):
        t = r / 9
        y, w = 1.43 - 1.0 * t, 0.17 + 0.13 * t
        at = t * 3 - 0.35
        chain = ["chest", "cape1", "cape2", "cape3"]
        low = min(max(int(math.floor(at)), 0), 2)
        weights = half(chain[low], chain[low + 1], min(max(at - low, 0.0), 1.0))
        for k in range(9):
            u = k / 8 * 2 - 1
            fold = 0.018 * t * math.cos(u * 9)
            s[cape].vertex((u * w, y, -0.135 - 0.10 * t + 0.05 * u * u * (1 - t) + fold), (k / 4, t * 3), weights)
    for r in range(9):
        for k in range(8):
            a, b = first + r * 9 + k, first + (r + 1) * 9 + k
            s[cape].triangles += [(a, a + 1, b), (a + 1, b + 1, b)]
    s[cape].smooth(first, start)
    f.node(name="Hero", mesh=f.mesh("hero", s, [j[0] for j in joints]), skin=0)

    # the sword is an object of its own that hangs from the hand
    sword = {steel: Shape(), gold: Shape(), leather: Shape(), light: Shape()}
    sword[leather].tube([((0, 0, -0.11), 0.016, 0.018, {}), ((0, 0, 0.08), 0.016, 0.018, {})], 8, along="z")
    sword[gold].box((-0.014, -0.10, 0.08), (0.014, 0.10, 0.11), {})
    sword[gold].ball((0, 0, -0.125), (0.026, 0.026, 0.026), {}, 8, 4)
    sword[steel].box((-0.008, -0.036, 0.11), (0.008, 0.036, 0.92), {}, 0.72)
    sword[steel].box((-0.0058, -0.026, 0.92), (0.0058, 0.026, 1.02), {}, 0.1)
    sword[light].box((-0.0095, -0.007, 0.13), (0.0095, 0.007, 0.86), {}, 0.7)
    f.node(nodes["hand.R"], name="Sword", mesh=f.mesh("sword", sword), translation=[0, -0.03, 0.02])

    def idle(t):
        a = 2 * math.pi * t
        breath = math.sin(a)
        return {"hips@": (0, -0.035 + 0.006 * breath, 0), "hips": (0, 14, 0), "spine": (3, 0, 0), "chest": (2 + 1.5 * breath, 4, 0),
                "head": (-3 - breath, -16, 0), "arm.R": (-14 + 2 * breath, 0, -16), "forearm.R": (-34, 0, 0), "hand.R": (28, 14, 0),
                "arm.L": (10, 0, 14 + 1.5 * breath), "forearm.L": (-32, 0, 0), "thigh.R": (13, 0, -7), "shin.R": (12, 0, 0),
                "foot.R": (-20, 0, 0), "thigh.L": (-22, 0, 6), "shin.L": (24, 0, 0), "foot.L": (-3, 0, 0),
                "cape1": (4 + 2 * breath, 0, 0), "cape2": (3 + 2 * math.sin(a - 0.8), 0, 0), "cape3": (3 + 3 * math.sin(a - 1.6), 0, 0)}

    def run(t):
        a = 2 * math.pi * t
        p = {"hips@": (0, -0.05 + 0.035 * math.cos(2 * a + 0.6), 0), "hips": (10, 8 * math.sin(a), 0), "spine": (6, 0, 0),
             "chest": (6, -20 * math.sin(a), 0), "head": (-14, 10 * math.sin(a), 0),
             "arm.R": (12 - 26 * math.sin(a), 0, -14), "forearm.R": (-58, 0, 0), "hand.R": (30, -38, 0),
             "arm.L": (34 * math.sin(a), 0, 12), "forearm.L": (-78, 0, 0),
             "cape1": (38 + 5 * math.sin(2 * a), 0, 4 * math.sin(a)), "cape2": (10 + 9 * math.sin(2 * a - 1), 0, 0),
             "cape3": (6 + 12 * math.sin(2 * a - 2), 0, 0)}
        for side, b in (("L", a), ("R", a + math.pi)):
            p["thigh." + side] = (-16 - 44 * math.sin(b), 0, 0)
            p["shin." + side] = (18 + 72 * max(0.0, math.cos(b)) ** 1.3, 0, 0)
            p["foot." + side] = (8 - 16 * math.sin(b), 0, 0)
        return p

    def slash(direction):
        def pose(t):
            turn = path(t, (0, 0.6), (0.18, 1.0), (0.55, -1.0), (1, -0.75)) * direction
            reach = path(t, (0, 0.3), (0.2, 1.0), (0.7, 1.0), (1, 0.4))
            return {"hips": (4, -14 * turn, 0), "spine": (4, -22 * turn, 0), "chest": (6 * reach, -34 * turn, 0), "head": (-6, 44 * turn, 0),
                    "arm.R": (-78 * reach, -24 * turn, -10 - 12 * turn), "forearm.R": (-16 - 26 * abs(turn) * (turn > 0), 0, 0),
                    "hand.R": (82 * reach, -14 * turn, 78), "arm.L": (18 + 16 * turn, 0, 30), "forearm.L": (-55, 0, 0),
                    "thigh.R": (18, 0, -8), "shin.R": (16, 0, 0), "foot.R": (-20, 0, 0), "thigh.L": (-34, 0, 5), "shin.L": (38, 0, 0),
                    "foot.L": (-4, 0, 0), "hips@": (0, -0.08, 0.03 * reach), "cape1": (12, 10 * turn, 0), "cape2": (8, 8 * turn, 0),
                    "cape3": (6, 6 * turn, 0)}
        return pose

    def throw(t):
        out = path(t, (0, 0), (0.22, -0.35), (0.45, 1.0), (0.75, 1.0), (1, 0))
        return {"spine": (4, -12 * out, 0), "chest": (6 * out, -26 * out, 0), "head": (-4, 34 * out, 0),
                "arm.L": (-88 * max(out, 0) + 40 * min(out, 0), 0, 10), "forearm.L": (-46 + 38 * out, 0, 0), "hand.L": (-60 * max(out, 0), 0, 0),
                "arm.R": (24 * out, 0, -26), "forearm.R": (-40, 0, 0), "hand.R": (40, 10, 0)}

    def dash(t):
        lean = path(t, (0, 0.4), (0.25, 1), (0.7, 1), (1, 0.4))
        return {"hips@": (0, -0.16 * lean, 0), "hips": (34 * lean, 0, 0), "spine": (10, 0, 0), "chest": (8, 0, 0), "head": (-40 * lean, 0, 0),
                "arm.R": (62 * lean, 0, -14), "forearm.R": (-14, 0, 0), "hand.R": (24, 0, 0), "arm.L": (58 * lean, 0, 16),
                "forearm.L": (-20, 0, 0), "thigh.L": (-92 * lean, 0, 0), "shin.L": (78 * lean, 0, 0), "foot.L": (10, 0, 0),
                "thigh.R": (14 * lean, 0, 0), "shin.R": (22 * lean, 0, 0), "foot.R": (34, 0, 0), "cape1": (52 * lean, 0, 0),
                "cape2": (8 + 8 * math.sin(20 * t), 0, 0), "cape3": (6 + 12 * math.sin(20 * t - 1), 0, 0)}

    def hurt(t):
        back = path(t, (0, 0), (0.25, 1), (1, 0))
        return {"hips": (-6 * back, 0, 0), "spine": (-9 * back, 7 * back, 0), "chest": (-13 * back, 9 * back, 0), "head": (-14 * back, 0, 6 * back),
                "arm.L": (-16 * back, 0, 24 * back), "arm.R": (-10 * back, 0, -18 * back)}

    def fall(t):
        down = ease(t * 1.25) ** 1.5
        knees = path(t, (0, 0), (0.35, 1), (0.8, 0.35), (1, 0.3))
        return {"hips@": (0, -0.76 * down, -0.30 * down), "hips": (-86 * down, 0, 0), "spine": (-4 + 6 * knees, 0, 0), "chest": (4 * knees, 0, 0),
                "head": (14 * knees, 24 * down, 0), "arm.R": (-20 * knees, 0, -62 * down), "forearm.R": (-20, 0, 0), "hand.R": (30 + 78 * down, 0, 0),
                "arm.L": (-34 * knees, 0, 74 * down), "forearm.L": (-24, 0, 0), "thigh.R": (-50 * knees, 0, -10 * down),
                "shin.R": (74 * knees, 0, 0), "thigh.L": (-34 * knees, 0, 12 * down), "shin.L": (46 * knees, 0, 0),
                "foot.R": (24 * down, 0, 0), "foot.L": (24 * down, 0, 0), "cape1": (6 * knees, 0, 0), "cape2": (0, 0, 0), "cape3": (0, 0, 0)}

    f.animation("idle", 2.4, idle)
    f.animation("run", 0.6, run, "step 0.12, step 0.42")
    f.animation("slash_a", 0.5, slash(1), "swing 0.1")
    f.animation("slash_b", 0.5, slash(-1), "swing 0.1")
    f.animation("throw", 0.5, throw, "release 0.2")
    f.animation("dash", 0.3, dash)
    f.animation("hurt", 0.3, hurt)
    f.animation("fall", 1.0, fall, "thud 0.7")
    f.write(path_)


# ---------- the imp ----------

def imp(path_):
    f = File()
    joints = [("root", None, (0, 0, 0)), ("body", "root", (0, 0.42, 0)), ("jaw", "body", (0, 0.46, 0.12))]
    for side, x in (("R", -1), ("L", 1)):
        joints += [("leg." + side, "body", (x * 0.16, 0.30, 0)), ("arm." + side, "body", (x * 0.33, 0.55, 0.02))]
    f.skeleton(joints)
    skin = f.material("skin", (0.42, 0.05, 0.035), 0.6)
    horn = f.material("horn", (0.75, 0.66, 0.48), 0.5)
    mouth = f.material("mouth", (0.04, 0.0, 0.0), 0.9)
    eye = f.material("eye", (0.9, 0.6, 0.1), 0.4, glow=(1.0, 0.55, 0.1))
    s = {m: Shape() for m in (skin, horn, mouth, eye)}
    body = {"body": 1}
    s[skin].ball((0, 0.56, 0), (0.37, 0.36, 0.34), body, 16, 9)
    s[skin].tube([((0, 0.36, 0.05), 0.20, 0.16, {"jaw": 1}), ((0, 0.41, 0.12), 0.27, 0.235, {"jaw": 1}), ((0, 0.45, 0.12), 0.265, 0.235, {"jaw": 1})], 14)
    s[mouth].tube([((0, 0.452, 0.12), 0.235, 0.205, {"jaw": 1}), ((0, 0.50, 0.12), 0.235, 0.21, body)], 14)
    for k in range(5):
        a = (k - 2) * 0.42
        s[horn].tube([((math.sin(a) * 0.235, 0.445, 0.12 + math.cos(a) * 0.205), 0.02, 0.02, {"jaw": 1}),
                      ((math.sin(a) * 0.235, 0.51, 0.12 + math.cos(a) * 0.215), 0.003, 0.003, {"jaw": 1})], 6)
    for side, x in (("R", -1), ("L", 1)):
        s[horn].tube([((x * 0.17, 0.84, 0.05), 0.062, 0.062, body), ((x * 0.23, 0.94, 0.05), 0.045, 0.045, body),
                      ((x * 0.26, 1.04, 0.09), 0.024, 0.024, body), ((x * 0.25, 1.11, 0.15), 0.004, 0.004, body)], 8)
        s[eye].ball((x * 0.135, 0.665, 0.275), (0.058, 0.045, 0.045), body, 8, 5)
        leg, arm = {"leg." + side: 1}, {"arm." + side: 1}
        s[skin].tube([((x * 0.15, 0.34, 0), 0.10, 0.10, body), ((x * 0.17, 0.20, 0.0), 0.07, 0.075, leg), ((x * 0.18, 0.07, 0.01), 0.065, 0.07, leg)], 10)
        s[skin].tube([((x * 0.18, 0.05, -0.08), 0.05, 0.035, leg), ((x * 0.18, 0.055, 0.04), 0.075, 0.05, leg), ((x * 0.18, 0.04, 0.16), 0.05, 0.03, leg)],
                     10, along="z")
        s[skin].tube([((x * 0.31, 0.58, 0.0), 0.06, 0.07, {"body": 0.5, "arm." + side: 0.5}), ((x * 0.40, 0.46, 0.04), 0.05, 0.055, arm),
                      ((x * 0.43, 0.32, 0.10), 0.055, 0.06, arm), ((x * 0.43, 0.25, 0.12), 0.03, 0.03, arm)], 8)
    f.node(name="Imp", mesh=f.mesh("imp", s, [j[0] for j in joints]), skin=0)

    def run(t):
        a = 2 * math.pi * t
        return {"body@": (0, 0.05 + 0.05 * math.cos(2 * a), 0), "body": (12, 8 * math.sin(a), 7 * math.sin(a)), "jaw": (12 + 8 * math.sin(2 * a), 0, 0),
                "leg.L": (-46 * math.sin(a), 0, 0), "leg.R": (46 * math.sin(a), 0, 0),
                "arm.L": (-40 + 30 * math.sin(a), 0, 20), "arm.R": (-40 - 30 * math.sin(a), 0, -20)}

    def wait(t):
        a = 2 * math.pi * t
        return {"body@": (0, -0.02 + 0.015 * math.sin(a), 0), "body": (6 + 3 * math.sin(a), 0, 0), "jaw": (6 + 5 * math.sin(a), 0, 0),
                "leg.L": (-6, 0, 6), "leg.R": (-6, 0, -6), "arm.L": (-20 + 6 * math.sin(a), 0, 14), "arm.R": (-20 + 6 * math.sin(a), 0, -14)}

    def hurt(t):
        back = path(t, (0, 0), (0.2, 1), (1, 0))
        return {"body@": (0, 0.05 * back, -0.05 * back), "body": (-34 * back, 0, 8 * back), "jaw": (26 * back, 0, 0),
                "arm.L": (-70 * back, 0, 30 * back), "arm.R": (-70 * back, 0, -30 * back)}
    f.animation("run", 0.5, run)
    f.animation("wait", 1.4, wait)
    f.animation("hurt", 0.25, hurt)
    f.write(path_)


# ---------- the arena ----------

def arena(path_, radius=14.0):
    f = File()
    color, normal = stone_pictures()
    floor = f.material("floor", (0.55, 0.52, 0.62), 0.85, texture=f.texture("slabs", color), normal=f.texture("slabs_normal", normal))
    rock = f.material("rock", (0.30, 0.28, 0.36), 0.9, texture=0, normal=1)
    fire = f.material("fire", (0.9, 0.4, 0.1), 0.5, glow=(1.0, 0.45, 0.1))
    ground = Shape()
    rings, spokes = 12, 48
    middle = ground.vertex((0, 0, 0), (0, 0), {})
    for r in range(1, rings + 1):
        for k in range(spokes):
            a, d = 2 * math.pi * k / spokes, (radius + 10) * r / rings
            x, z = math.sin(a) * d, math.cos(a) * d
            ground.vertex((x, 0 if d < radius + 1.5 else -0.5 * (d - radius - 1.5), z), (x / 4, z / 4), {})
    for r in range(rings):
        for k in range(spokes):
            b, c = 1 + r * spokes + k, 1 + r * spokes + (k + 1) % spokes
            if r == 0:
                ground.triangles.append((middle, b, c))
            else:
                ground.triangles += [(b - spokes, b, c), (b - spokes, c, c - spokes)]
    ground.smooth(0, 0)
    f.node(name="Ground", mesh=f.mesh("ground", {floor: ground}))
    pillar = {rock: Shape(), fire: Shape()}
    pillar[rock].tube([((0, 0, 0), 0.62, 0.62, {}), ((0, 0.25, 0), 0.62, 0.62, {}), ((0, 0.32, 0), 0.45, 0.45, {}), ((0, 1.9, 0), 0.36, 0.36, {}),
                       ((0, 2.0, 0), 0.5, 0.5, {}), ((0, 2.2, 0), 0.55, 0.55, {})], 8, wrap=0.6)
    pillar[fire].ball((0, 2.36, 0), (0.22, 0.24, 0.22), {}, 10, 6)
    stone = {rock: Shape()}
    r = random.Random(11)
    first, start = len(stone[rock].pos), len(stone[rock].triangles)
    stone[rock].ball((0, 0.25, 0), (0.8, 0.62, 0.65), {}, 9, 6)
    move = {}
    for p in stone[rock].pos[first:]:  # the same shift for vertices at the same place, or the seam would open
        d = move.setdefault(tuple(round(c, 5) for c in p), [r.uniform(-0.09, 0.09) for _ in range(3)])
        for k in range(3):
            p[k] += d[k]
    stone[rock].smooth(first, start)
    meshes = [f.mesh("pillar", pillar), f.mesh("rock", stone)]
    for i in range(24):
        a = 2 * math.pi * i / 24
        size = 1.0 if i % 3 == 0 else r.uniform(0.7, 1.4)
        half_turn = r.uniform(0, math.pi)
        f.node(name=("Pillar%d" if i % 3 == 0 else "Rock%d") % i, mesh=meshes[0 if i % 3 == 0 else 1],
               translation=[math.sin(a) * (radius + 0.9), 0, math.cos(a) * (radius + 0.9)],
               rotation=[0, math.sin(half_turn), 0, math.cos(half_turn)], scale=[size, size, size])
    f.write(path_)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    os.makedirs(sys.argv[1], exist_ok=True)
    for make in (hero, imp, arena):
        make(os.path.join(sys.argv[1], make.__name__ + ".glb"))


if __name__ == "__main__":
    main()
