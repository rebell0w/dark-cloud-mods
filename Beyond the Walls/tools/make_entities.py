"""Builds the Backrooms' entities: eight of the game's monsters copied under their own names (dun/monstor/btw_<name>),
so the real ones elsewhere stay as they are, with new bodies modelled in Blender. The game keeps their skeletons,
motions, scripts and hit spheres; backrooms.cpp loads the copies on Backrooms levels only.

    blender -b --factory-startup -P make_entities.py -- <game data folder> <mod folder>

  Faceling   the Mummy's skeleton: an office worker (shirt, tie, slacks, shoes, hair) with no face at all
  Smiler     the Ghost's: a pitch black wraith, ragged and trailing, long clawed arms, white eyes and a toothy grin
  Hound      the Werewolf's: gaunt, pale and hairless, ribs and spine showing, black eyes, a jaw full of teeth
  the Stilt  Living Armor's (the boss, drawn 1.7 times bigger by the game): starved charcoal skin over its bones, limbs
             as thin as poles strung with sinew, clawed fingers, talons, a cracked, stained porcelain mask strapped
             to a tall skull, a hanging jaw of needle teeth, lank hair
  Wretch     the Dasher's: a starved grey wanderer in a torn shirt and trousers, lank hair, hollow eyes, a rusty pipe
  Deathmoth  the Hornet's: a moth the size of a man, wings with staring eye-spots, feathered feelers, hanging legs
  Clump      Moon Bug's: a heap of fused flesh on six human arms, a face, more eyes, a second mouth, hands on top
  Partygoer  the Curse Dancer's: all bright yellow, a round smiley head in a party hat, long fingers

A monster's parts are rigid, one or more per bone (the bones are flat siblings in the bundle; the game's motions
move them). Each body (the plans below) is made of pieces placed between the joints of the model's rest pose (tubes
on smooth curves, torsos of shaped sections, ellipsoids, heads built from a skull's parts, hands of jointed fingers),
each given to a bone. A bone's first part carries its pieces (a bone without one hands them to the bone it hangs
from: a hand's to its forearm); every other part becomes a hidden speck.
Each part is sculpted (sculpt): its 'fuse' pieces are voxel-remeshed into one skin and every point moved onto their
smooth union, so they melt together like flesh; its 'cut' pieces are carved out (sockets, mouths, creases, tears),
their colour lining the hollow. It is thinned twice: to a budget for the game, and much less for its picture,
where each point takes the colour of the pieces it lies on and the surface they are made of (Paint: skin, cloth,
hair, rust, ...). 'keep' pieces (teeth, claws, eyeballs, wings, feelers) join as they are.
The model's parts are then unwrapped into one atlas and given a picture (bake): Cycles lights the finer copy (a sky
brighter above, a soft sun overhead, every surface its own material of colour noise and bumps: pores, weave, strands,
pitting, fur, crazing) and bakes that onto the game's parts, so their shadows, folds and occlusion are in it.
Every .chr also holds a shadow model (info.cfg SHADOW_MODEL, e.g. e50s: its own root and bones, which Blender names
.001) that the game extrudes into the ground shadow, every triangle every frame: it gets the same body, coarse
(few points, no teeth, fingers, ribs or cuts, not sculpted), moved bone by bone from the main model's rest pose into
its own. (The port's shadow code reads a replaced shadow part's new triangles only with the mod's visualshadow.cpp
patch.)
The parts name their monster's own texture, which the Backrooms code swaps for textures/backrooms/btw_<name>.png
(white points over it).
Writes into <mod folder>/data:
  dun/monstor/btw_<name>.chr, .gltf, .gltf.bin, .game.json    the copy
  btw_entities.models.json                                   indexes it
  textures/dun/monstor/btw_<name>-*.json                     its baked texture documents under the copy's tags
  dun/monstor/btw_<name>.mod.gltf                            the new parts
  textures/backrooms/btw_<name>.png                          their picture
BTW_PREVIEW=<folder> also renders each entity there (front, side, back, shadow model, face) as the game draws it
(BTW_LIGHT=STUDIO adds light); BTW_ENTITY=<name> makes only that one (a scratch run).
"""
import json
import math
import os
import re
import shutil
import sys

import bmesh
import bpy
from mathutils import Quaternion, Vector, noise
from mathutils.bvhtree import BVHTree

PREFIX = 'btw_'
X, Y, Z = Vector((1, 0, 0)), Vector((0, 1, 0)), Vector((0, 0, 1))



class Paint(tuple):
    """A colour (as the game shows it) and the surface it is painted on, which picks its material when the picture
    is baked: skin, cloth, silk, hair, leather, rust, fur, porcelain, rubber, paper, teeth, wet, dark, eye, wing."""

    def __new__(cls, rgb, surface):
        p = super().__new__(cls, rgb)
        p.surface = surface
        return p


SKIN, HAIR = Paint((0.86, 0.74, 0.64), 'skin'), Paint((0.18, 0.13, 0.10), 'hair')
SHIRT, TIE, BELT = Paint((0.86, 0.86, 0.83), 'cloth'), Paint((0.38, 0.09, 0.09), 'silk'), Paint((0.13, 0.10, 0.08), 'leather')
SLACKS, SHOE = Paint((0.22, 0.23, 0.27), 'cloth'), Paint((0.07, 0.06, 0.06), 'leather')
SOLE, BUCKLE = Paint((0.03, 0.03, 0.03), 'rubber'), Paint((0.55, 0.52, 0.45), 'rust')
BLACK, WHITE = Paint((0.05, 0.05, 0.06), 'dark'), Paint((1.0, 1.0, 1.0), 'eye')
BLACK_SKIN, BLACK_HAIR, ROBE = Paint((0.08, 0.08, 0.09), 'skin'), Paint(BLACK, 'hair'), Paint((0.08, 0.08, 0.09), 'cloth')
PALE, CLAW, TEETH = Paint((0.83, 0.80, 0.75), 'skin'), Paint((0.28, 0.25, 0.23), 'teeth'), Paint((0.93, 0.91, 0.84), 'teeth')
NOSE = Paint((0.14, 0.11, 0.11), 'wet')
MASK = Paint((0.90, 0.88, 0.82), 'porcelain')
GREY, RAG, RAGS = Paint((0.58, 0.58, 0.55), 'skin'), Paint((0.40, 0.42, 0.34), 'cloth'), Paint((0.27, 0.25, 0.22), 'cloth')
ROPE = Paint((0.45, 0.38, 0.25), 'cloth')
RUST, RUST_DARK = Paint((0.40, 0.28, 0.20), 'rust'), Paint((0.28, 0.16, 0.09), 'rust')
MOTH, MOTH_DARK, FUR = Paint((0.63, 0.56, 0.44), 'fur'), Paint((0.30, 0.25, 0.20), 'fur'), Paint((0.76, 0.70, 0.60), 'fur')
EYE_AMBER, EYE_RIM = Paint((0.66, 0.36, 0.13), 'eye'), Paint((0.90, 0.85, 0.70), 'eye')
EYE_WHITE, PUPIL = Paint((0.92, 0.9, 0.82), 'eye'), Paint((0.02, 0.02, 0.02), 'eye')
FLESH, BRUISE, FLESH2 = Paint((0.82, 0.62, 0.56), 'skin'), Paint((0.70, 0.48, 0.47), 'skin'), Paint((0.76, 0.54, 0.50), 'skin')
GUM, MOUTH = Paint((0.42, 0.10, 0.12), 'wet'), Paint((0.10, 0.02, 0.03), 'wet')
PARTY, PARTY_DARK = Paint((0.97, 0.84, 0.12), 'rubber'), Paint((0.86, 0.70, 0.08), 'rubber')
HAT, HAT2 = Paint((0.88, 0.16, 0.46), 'paper'), Paint((0.20, 0.58, 0.92), 'paper')
POM = Paint((1.0, 1.0, 1.0), 'fur')
STILT_SKIN, STILT_BONE = Paint((0.13, 0.12, 0.125), 'skin'), Paint((0.3, 0.28, 0.26), 'skin')
STILT_GUM = Paint((0.2, 0.06, 0.06), 'wet')
STAIN, STRAP = Paint((0.16, 0.09, 0.07), 'wet'), Paint((0.05, 0.045, 0.04), 'leather')
NEEDLE, TALON = Paint((0.8, 0.76, 0.62), 'teeth'), Paint((0.1, 0.09, 0.08), 'teeth')


def V(*c):
    return Vector(c)


def lerp(a, b, t):
    return a + (b - a) * t


def spline(pts, radii, sub):
    """A Catmull-Rom curve through pts, sub points a span, with the radii eased along it."""
    out, rs = [], []
    m = len(pts)
    for i in range(m - 1):
        p0, p1, p2, p3 = pts[max(i - 1, 0)], pts[i], pts[i + 1], pts[min(i + 2, m - 1)]
        for k in range(sub):
            t = k / sub
            t2, t3 = t * t, t * t * t
            out.append(0.5 * (2 * p1 + (p2 - p0) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t2 + (3 * p1 - p0 - 3 * p2 + p3) * t3))
            e = t2 * (3 - 2 * t)
            rs.append(lerp(radii[i], radii[i + 1], e))
    return out + [pts[-1]], rs + [radii[-1]]


class Body:
    """An entity's pieces in the main model's rest pose (world space), each with the bone it belongs to. A coarse body (for the shadow model,
    whose every triangle the game extrudes each frame) has few points per piece and none of the small ones
    (plans skip those unless self.fine)."""

    def __init__(self, joints, coarse=False):
        self.joints = joints
        self.fine = not coarse
        self.shapes = []  # (bone, verts, faces, colour, kind, size, blend)

    def J(self, bone):
        return self.joints[bone].copy()

    def lathe(self, bone, rings, colour, first=None, last=None, kind='fuse', size=None, blend=None):
        """Rings of points (all the same count) joined into a skin, closed by a pole at each end. kind: 'fuse' (merged
        with the bone's other fused pieces into one sculpted surface), 'keep' (left as it is: teeth, claws, hair) or
        'cut' (carved out of that surface: sockets, mouths; its colour lines the hollow). size: its thickness (half),
        which sets how fine the sculpt is; blend: how far it melts into its neighbours (default from size)."""
        if kind == 'cut' and not self.fine:
            return
        n = len(rings[0])
        verts = [p for ring in rings for p in ring]
        faces = []
        for i in range(len(rings) - 1):
            for k in range(n):
                a, b = i * n + k, i * n + (k + 1) % n
                faces.append((a, b, b + n, a + n))
        if first is not None:
            verts.append(first)
            faces += [(len(verts) - 1, (k + 1) % n, k) for k in range(n)]
        if last is not None:
            verts.append(last)
            base = (len(rings) - 1) * n
            faces += [(len(verts) - 1, base + k, base + (k + 1) % n) for k in range(n)]
        if size is None:
            size = min(max(p[i] for p in verts) - min(p[i] for p in verts) for i in range(3)) / 2
        if blend is None:
            blend = min(max(size * 0.45, 0.03), 0.4)
        self.shapes.append((bone, verts, faces, colour, kind, size, blend))

    def tube(self, bone, points, radii, colour, flat=1.0, side=None, n=14, cap=4, kind='fuse', blend=None):
        """A tube along points with a radius at each, rounded at both ends; its section is squashed to flat along the
        axis square to side (default: the world's x, or z for a tube along x). A fine sculpted tube follows a smooth
        curve through its points."""
        if not self.fine:
            n, cap = 6, 2
        pts = [Vector(p) for p in points]
        radii = list(radii)
        if self.fine and kind != 'keep':
            n, cap = max(n, 24), max(cap, 6)
            if len(pts) >= 3:
                pts, radii = spline(pts, radii, 4)
        m = len(pts)
        tangents = [(pts[min(i + 1, m - 1)] - pts[max(i - 1, 0)]).normalized() for i in range(m)]
        ref = side if side is not None else (X if abs(tangents[0].dot(X)) < 0.9 else Z)
        u = (ref - tangents[0] * ref.dot(tangents[0])).normalized()
        frames = []
        for t in tangents:
            u = (u - t * u.dot(t)).normalized()  # carried along the tube, so it doesn't twist
            frames.append((t, u, t.cross(u)))

        def ring(c, frame, r):
            _, fu, fv = frame
            return [c + fu * math.cos(a) * r + fv * math.sin(a) * r * flat for a in (2 * math.pi * k / n for k in range(n))]

        rings = []
        for k in range(1, cap):
            a = k / cap * math.pi / 2
            rings.append(ring(pts[0] - tangents[0] * radii[0] * math.cos(a), frames[0], radii[0] * math.sin(a)))
        rings += [ring(p, f, r) for p, f, r in zip(pts, frames, radii)]
        for k in range(cap - 1, 0, -1):
            a = k / cap * math.pi / 2
            rings.append(ring(pts[-1] + tangents[-1] * radii[-1] * math.cos(a), frames[-1], radii[-1] * math.sin(a)))
        rs = sorted(radii)
        self.lathe(bone, rings, colour, pts[0] - tangents[0] * radii[0], pts[-1] + tangents[-1] * radii[-1], kind,
                   max(rs[0], rs[len(rs) // 2] * 0.5) * min(flat, 1.0), blend)

    def limb(self, bone, a, b, profile, colour, bulge=None, flat=1.0, side=None, kind='fuse', blend=None):
        """A tube from a to b shaped by profile [(fraction along, radius, how far its middle is pushed towards
        bulge)]: a calf, a forearm, a thigh."""
        bulge = bulge if bulge is not None else Vector((0, 0, 0))
        self.tube(bone, [lerp(a, b, t) + bulge * o for t, _, o in profile], [r for _, r, _ in profile], colour, flat,
                  side, kind=kind, blend=blend)

    def trunk(self, bone, sections, colour, cap=(0.6, 0.6), kind='fuse', blend=None):
        """A torso through sections [(centre, half-width, half-depth in front, half-depth behind)] (bottom to top;
        front is -y), on a smooth curve, its ends rounded cap[0] and cap[1] of their half-width."""
        n = 32 if self.fine else 8
        cs = [Vector(c) for c, *_ in sections]
        cols = [list(t) for t in zip(*[(w, f, bk) for _, w, f, bk in sections])]
        if self.fine and len(cs) >= 3:
            pts, w = spline(cs, cols[0], 4)
            _, f = spline(cs, cols[1], 4)
            _, bk = spline(cs, cols[2], 4)
        else:
            pts, (w, f, bk) = cs, cols
        m = len(pts)
        rings = []
        for i in range(m):
            t = (pts[min(i + 1, m - 1)] - pts[max(i - 1, 0)]).normalized()
            u = (X - t * X.dot(t)).normalized()
            v = t.cross(u)  # towards the back
            rings.append([pts[i] + u * math.cos(a) * w[i] + v * math.sin(a) * (bk[i] if math.sin(a) > 0 else f[i])
                          for a in (2 * math.pi * k / n for k in range(n))])
        out = []
        for end, (i, sign) in enumerate(((0, -1), (m - 1, 1))):
            t = (pts[min(i + 1, m - 1)] - pts[max(i - 1, 0)]).normalized() * sign
            depth = w[i] * cap[end]
            caps = []
            for k in range(1, 4 if self.fine else 2):
                a = k / (4 if self.fine else 2) * math.pi / 2
                caps.append([pts[i] + (p - pts[i]) * math.cos(a) + t * depth * math.sin(a) for p in rings[i]])
            out.append((caps, pts[i] + t * depth))
        (low, low_pole), (high, high_pole) = out
        self.lathe(bone, list(reversed(low)) + rings + high, colour, low_pole, high_pole, kind,
                   min(min(w), min(f), min(bk)), blend)

    def skull(self, bone, c, s, colour, fwd=None, eyes=None, mouth=None, nose=1.0, brow=1.0, cheek=1.0, jaw=1.0,
              ears=1.0, gaunt=0.0, eye_colour=BLACK, mouth_colour=GUM, width=1.0, length=1.0):
        """A head round c, s its cranium's half-height, facing fwd (default -y): cranium, a face below its front,
        jaw and chin, cheekbones, a brow, a nose, ears (each scaled by its weight, 0 for none); eyes (their
        sockets' depth) and mouth (how open) are carved in, lined with eye_colour and mouth_colour; gaunt hollows the
        cheeks. Returns where things are: {'eye': [left, right], 'mouth', 'nose', 'top', 'chin'}."""
        F = (fwd or -Y).normalized()
        R = Z.cross(F).normalized()  # the head's left (+x when it faces -y)
        U = F.cross(R).normalized()

        def at(x, y, z):
            return c + (R * x * width + F * y * length + U * z) * s

        def blob(x, y, z, rx, ry, rz, col=colour, kind='fuse', blend=None, taper=0.0):
            self.ellipsoid(bone, at(x, y, z), R * rx * s * width, F * ry * s * length, U * rz * s, col, taper,
                           kind=kind, blend=blend)

        blob(0, -0.12, 0.12, 0.84, 0.98, 0.92, taper=0.08)  # cranium
        blob(0, 0.36, -0.42, 0.6, 0.5, 0.55)  # the face's mass
        if jaw:
            for sx in (1, -1):
                self.tube(bone, [at(sx * 0.58, -0.05, -0.4), at(sx * 0.52, 0.15, -0.78), at(sx * 0.22, 0.5, -0.98)],
                          [0.2 * s * jaw, 0.19 * s * jaw, 0.17 * s * jaw], colour, blend=0.3 * s)
            blob(0, 0.58, -0.98, 0.24 * jaw, 0.2, 0.17 * jaw, blend=0.2 * s)  # chin
        if cheek:
            for sx in (1, -1):
                blob(sx * 0.5, 0.46, -0.2, 0.26, 0.12 + 0.08 * cheek, 0.14, blend=0.22 * s)
        if brow:
            for sx in (1, -1):
                blob(sx * 0.33, 0.66 + 0.06 * brow, 0.22, 0.3, 0.16, 0.11, blend=0.2 * s)
        if nose:
            self.ellipsoid(bone, at(0, 0.74 + 0.14 * nose, -0.2), R * s * 0.12 * width,
                           (F * 0.4 - U * 0.2).normalized() * s * 0.24, (U + F * 0.35).normalized() * s * 0.3,
                           colour, blend=0.12 * s)
            for sx in (1, -1):
                blob(sx * 0.11, 0.8 + 0.16 * nose, -0.44, 0.09, 0.09, 0.07, blend=0.07 * s)
        if ears:
            for sx in (1, -1):
                blob(sx * 0.86, -0.05, -0.12, 0.08 * ears, 0.2 * ears, 0.3 * ears, blend=0.08 * s)
        spots = {'eye': [at(sx * 0.33, 0.78, -0.02) for sx in (1, -1)], 'mouth': at(0, 0.94, -0.66),
                 'nose': at(0, 1.1, -0.42), 'top': at(0, -0.1, 1.04), 'chin': at(0, 0.7, -1.15),
                 'frame': (R, F, U)}
        if eyes:
            for e in spots['eye']:
                self.ellipsoid(bone, e + F * s * 0.1, R * s * 0.25 * width, F * s * 0.16 * eyes, U * s * 0.19,
                               eye_colour, kind='cut', blend=0.06 * s)
        if mouth:
            self.ellipsoid(bone, spots['mouth'] + F * s * 0.05, R * s * 0.28 * width, F * s * 0.24,
                           U * s * (0.035 + 0.07 * mouth), mouth_colour, kind='cut', blend=0.05 * s)
        if gaunt:
            for sx in (1, -1):
                self.ellipsoid(bone, at(sx * 0.62, 0.5, -0.55), R * s * 0.22, F * s * 0.12 * gaunt, U * s * 0.3,
                               colour, kind='cut', blend=0.25 * s)
        return spots

    def folds(self, bone, a, b, radius, colour, at=(0.5,), facing=None, arc=150, depth=0.07):
        """Creases carved round a limb from a to b (its radius there) at fractions at, each an arc of `arc` degrees
        round the side facing `facing` (default: all round): cloth bunched at an elbow, a knee, a waist."""
        if not self.fine:
            return
        t = (b - a).normalized()
        face = facing if facing is not None else (X if abs(t.dot(X)) < 0.9 else Z)
        u = (face - t * face.dot(t)).normalized()
        v = t.cross(u)
        for k, f in enumerate(at):
            c = lerp(a, b, f)
            tilt = t * radius * 0.25 * (1 if k % 2 else -1)
            pts = [c + (u * math.cos(q) + v * math.sin(q)) * radius + tilt * math.sin(q)
                   for q in (math.radians(-arc / 2 + arc * j / 8) for j in range(9))]
            self.tube(bone, pts, [depth * 0.6] + [depth] * 7 + [depth * 0.6], colour, kind='cut', blend=depth * 1.2)

    def ellipsoid(self, bone, centre, ax, ay, az, colour, taper=0.0, n=16, rings=10, kind='fuse', blend=None):
        """An ellipsoid with half-axes ax, ay, az (vectors); taper > 0 widens its +az end (an egg)."""
        if not self.fine:
            n, rings = 8, 5
        elif kind != 'keep':
            n, rings = max(n, 32), max(rings, 20)
        c = Vector(centre)
        rs = []
        for i in range(1, rings):
            phi = math.pi * i / rings
            k = math.sin(phi) * (1 + taper * math.cos(phi))
            rs.append([c + az * math.cos(phi) + (ax * math.cos(a) + ay * math.sin(a)) * k
                       for a in (2 * math.pi * q / n for q in range(n))])
        self.lathe(bone, rs, colour, c + az, c - az, kind, min(ax.length, ay.length, az.length), blend)

    def ball(self, bone, centre, rx, ry=None, rz=None, colour=BLACK, taper=0.0, fine=False, kind='fuse', blend=None):
        """An ellipsoid along the world's axes (fine: more points, for a head)."""
        self.ellipsoid(bone, centre, X * rx, Y * (ry or rx), Z * (rz or rx), colour, taper,
                       *((28, 18) if fine else (16, 10)), kind=kind, blend=blend)

    def hand(self, bone, wrist, along, palm_to, colour, palm=(0.5, 0.42, 0.18), fingers=(0.5, 0.58, 0.55, 0.42),
             fr=0.1, curl=0.3, thumb=0.45, claw=0.0, claw_colour=CLAW, spread=8.0):
        """A palm from wrist along `along`, its inside facing palm_to, four fingers of three joints each curling that
        way and fanning out spread degrees apart, a thumb on the front (-y) side; claw > 0 tips each with a claw that
        long."""
        d = along.normalized()
        nrm = palm_to - d * palm_to.dot(d)
        nrm = nrm.normalized() if nrm.length > 1e-4 else (Z - d * Z.dot(d)).normalized()
        w = d.cross(nrm)
        length, width, thick = palm
        if not self.fine:  # a mitten
            self.tube(bone, [wrist, wrist + d * (length * 1.7 + max(fingers) * 0.8)], [width * 0.8, width * 0.6],
                      colour, flat=max(thick / width, 0.4), side=w)
            return
        # the palm: wider at the knuckles, thinner at the wrist, its back a little domed
        self.ellipsoid(bone, wrist + d * length * 0.95 - nrm * thick * 0.15, d * length * 1.05, w * width,
                       nrm * thick, colour, blend=min(fr * 0.8, 0.1))
        self.tube(bone, [wrist - d * 0.1, wrist + d * length * 0.6], [width * 0.62, width * 0.8], colour,
                  flat=max(thick * 1.1 / width, 0.35), side=w, blend=min(fr * 0.8, 0.1))
        tips = []
        count = len(fingers)
        for i, flen in enumerate(fingers):
            f = (i - (count - 1) / 2) / ((count - 1) / 2)
            base = wrist + d * length * 1.75 + w * f * width * 0.78 - nrm * thick * 0.1
            way = Quaternion(nrm, math.radians(-spread * f * 1.5)) @ d
            segs = (0.45, 0.32, 0.23)
            pts, rad, p, bend = [base], [fr * 1.05], base, 0.0
            for j, sl in enumerate(segs):
                bend += curl * (0.45 + 0.3 * j)
                step = (way * math.cos(bend) + nrm * math.sin(bend)) * flen * sl
                p = p + step
                pts.append(p)
                rad.append(fr * (1.0 - 0.1 * (j + 1)))
            self.tube(bone, pts, rad, colour, blend=fr * 0.6)
            tips.append((pts[-1], (pts[-1] - pts[-2]).normalized()))
        if thumb:
            t = 1 if w.dot(-Y) > 0 else -1
            base = wrist + d * length * 0.55 + w * t * width * 0.8 + nrm * thick * 0.3
            way = (d * 0.55 + w * t * 0.6 + nrm * 0.5).normalized()
            mid = base + way * thumb * 0.5
            tip = mid + (way + nrm * curl).normalized() * thumb * 0.5
            self.tube(bone, [base, mid, tip], [fr * 1.35, fr * 1.15, fr * 0.95], colour, blend=fr * 0.8)
            tips.append((tip, (tip - mid).normalized()))
        if claw:
            for tip, dirn in tips:
                end = tip + (dirn + nrm * 0.6).normalized() * claw
                self.tube(bone, [tip - dirn * fr * 0.5, end], [fr * 0.75, 0.012], claw_colour, n=8, cap=2, kind='keep')

    def wing(self, bone, root, along, across, outline, colour, thick=0.16, rings=20, steps=28):
        """A thin wing out from root in the plane of along and across (unit, square to each other): outline is its
        edge, [(degrees from along towards across, length)] in order; colour is a colour or a pattern, a function of
        (u, v), the distances along and across from root."""
        if not self.fine:
            rings, steps = 5, 8
        nrm = along.cross(across)

        def edge(s):  # the outline at fraction s of the way round
            x = s * (len(outline) - 1)
            i = min(int(x), len(outline) - 2)
            (a0, l0), (a1, l1) = outline[i], outline[i + 1]
            return math.radians(lerp(a0, a1, x - i)), lerp(l0, l1, x - i)

        edges = [edge(j / (steps - 1)) for j in range(steps)]
        out = []
        for i in range(1, rings + 1):
            t = i / rings
            h = thick / 2 * (1 - 0.85 * t)
            top = [root + (along * math.cos(a) + across * math.sin(a)) * ln * t + nrm * h for a, ln in edges]
            out.append(top + [p - nrm * 2 * h for p in reversed(top)])
        paint = colour
        if callable(colour):
            def paint(p):
                d = p - root
                return colour(d.dot(along), d.dot(across))
        self.lathe(bone, out, paint, root.copy(), kind='keep')


SIDES = (('l', 1), ('r', -1))


def flat_dir(v):
    """v level with the floor, unit length."""
    return V(v.x, v.y, 0).normalized()


def faceling(b):
    """The Mummy's skeleton (hunched, arms forward): an office worker in a shirt and tie, slacks and shoes, his hair
    neatly cut, and where his face should be, smooth skin over the bones of one: no eyes, no nose, no mouth."""
    head = V(0, -2.7, 14.45)
    spots = b.skull('face', head, 1.22, SKIN, fwd=V(0, -1, -0.12), nose=0.3, brow=0.6, cheek=0.7, width=0.92)
    R, F, U = spots['frame']
    # hair: a cap over the crown and back, a side parting, the hairline above the brow
    b.ellipsoid('face', head + U * 0.3 - F * 0.28, R * 1.1, F * 1.24, U * 1.08, HAIR, taper=0.12, blend=0.05)
    b.ellipsoid('face', head + U * 0.92 + F * 0.3 + R * 0.22, R * 0.72, F * 0.55, U * 0.28, HAIR, blend=0.2)
    b.tube('spine', [V(0, -1.5, 12.3), V(0, -1.8, 12.95), V(0, -2.3, 13.6)], [0.56, 0.52, 0.5], SKIN)
    if b.fine:  # the collar, open at the throat
        ring = [V(0.66 * math.cos(a), -1.68 + 0.64 * math.sin(a), 12.6 + 0.1 * math.sin(a)) for a in
                (math.radians(d) for d in range(-60, 250, 31))]
        b.tube('spine', ring, [0.12] * len(ring), SHIRT, blend=0.1)
        for _, sx in SIDES:
            b.tube('spine', [V(sx * 0.32, -2.05, 12.55), V(sx * 0.15, -2.15, 12.05)], [0.12, 0.05], SHIRT,
                   flat=0.4, blend=0.04)
    # the shirt over his chest and back, a little slack at the belly
    chest = [(V(0, 0.05, 8.3), 1.2, 0.85, 0.75), (V(0, -0.25, 9.4), 1.3, 0.95, 0.72),
             (V(0, -0.75, 10.6), 1.45, 0.98, 0.78), (V(0, -1.2, 11.6), 1.55, 0.88, 0.82),
             (V(0, -1.45, 12.25), 1.25, 0.65, 0.62)]
    b.trunk('spine', chest, SHIRT, cap=(0.3, 0.35))
    for _, sx in SIDES:  # the slope from neck to shoulder
        b.tube('spine', [V(sx * 0.5, -1.4, 12.6), V(sx * 1.4, -1.45, 12.35), V(sx * 2.15, -1.5, 12.1)],
               [0.5, 0.52, 0.5], SHIRT, blend=0.35)
    b.folds('spine', V(0, 0.1, 8.25), V(0, -0.2, 9.3), 1.2, SHIRT, at=(0.25, 0.6), arc=300, depth=0.06)
    # a tie down the shirt front, knotted under the collar
    front = []
    for k in range(7):
        t = k / 6
        z = lerp(12.05, 9.2, t)
        i = min(int((z - 8.3) / 1.1), 3)
        lo_, hi_ = chest[i], chest[i + 1]
        f = (z - lo_[0].z) / (hi_[0].z - lo_[0].z)
        y = lerp(lo_[0].y - lo_[2], hi_[0].y - hi_[2], f)
        front.append((V(0, y - 0.02, z), 0.16 + 0.14 * t))
    b.ball('spine', front[0][0] + V(0, -0.06, 0), 0.2, 0.12, 0.18, TIE, kind='fuse', blend=0.03)
    b.tube('spine', [p for p, _ in front], [w * 1.25 for _, w in front], TIE, flat=0.3, side=X, blend=0.03)
    # slacks, a belt
    b.trunk('hip', [(V(0, 0.45, 6.4), 1.15, 0.75, 0.8), (V(0, 0.25, 7.2), 1.42, 0.82, 0.88),
                    (V(0, 0.1, 8.2), 1.32, 0.84, 0.82), (V(0, 0.05, 8.7), 1.22, 0.85, 0.76)], SLACKS, cap=(0.5, 0.2))
    if b.fine:
        b.trunk('hip', [(V(0, 0.06, 8.05), 1.37, 0.89, 0.86), (V(0, 0.06, 8.35), 1.35, 0.89, 0.85)], BELT,
                cap=(0.05, 0.05), blend=0.02)
        b.ball('hip', V(0, -0.86, 8.2), 0.2, 0.08, 0.16, BUCKLE, blend=0.02)
    for side, s in SIDES:
        upleg, leg, foot, toe = (b.J(f'{side}_{n}') for n in ('upleg', 'leg', 'foot', 'toe'))
        b.limb(f'{side}_upleg', upleg, leg, [(0, 0.85, 0), (0.35, 0.8, 0.12), (0.75, 0.66, 0.05), (1, 0.58, 0)],
               SLACKS, bulge=-Y * 0.5)
        ankle = foot + V(0, 0.15, 0.45)
        b.limb(f'{side}_leg', leg, ankle, [(0, 0.58, 0), (0.3, 0.6, 0.1), (0.75, 0.5, 0.03), (1, 0.5, 0)],
               SLACKS, bulge=Y * 0.6)
        # a shoe: heel, instep, rounded toe, a darker sole
        fwd = flat_dir(toe - foot)
        heel = V(foot.x, foot.y, 0.0) - fwd * 0.45
        tip = V(toe.x, toe.y, 0.0) + fwd * 0.75
        across = Z.cross(fwd)
        b.tube(f'{side}_foot', [heel + Z * 0.38, lerp(heel, tip, 0.45) + Z * 0.5, tip + Z * 0.28],
               [0.38, 0.45, 0.32], SHOE, flat=0.72, side=across)
        b.tube(f'{side}_foot', [heel + Z * 0.12, tip + Z * 0.12], [0.41, 0.35], SOLE, flat=0.3,
               side=across, blend=0.03)
        arm, farm, hand = (b.J(f'{side}_{n}') for n in ('arm', 'farm', 'hand'))
        b.ball(f'{side}_arm', arm, 0.56, colour=SHIRT)  # the shoulder, round its joint so it turns in place
        b.limb(f'{side}_arm', arm, farm, [(0, 0.55, 0), (0.4, 0.55, 0.05), (1, 0.45, 0)], SHIRT, bulge=-Z * 0.3)
        b.folds(f'{side}_arm', arm, farm, 0.5, SHIRT, at=(0.78, 0.92), facing=(hand - farm), arc=180, depth=0.06)
        d = (hand - farm).normalized()
        b.limb(f'{side}_farm', farm, hand - d * 0.15, [(0, 0.45, 0), (0.3, 0.47, 0.05), (1, 0.4, 0)], SHIRT)
        if b.fine:
            b.tube(f'{side}_farm', [hand - d * 0.45, hand - d * 0.05], [0.42, 0.42], SHIRT, blend=0.04)  # cuff
            b.tube(f'{side}_hand', [hand - d * 0.2, hand + d * 0.3], [0.27, 0.25], SKIN)
        b.hand(f'{side}_hand', hand + d * 0.15, d, V(-s, 0, 0), SKIN, palm=(0.42, 0.36, 0.13),
               fingers=(0.62, 0.72, 0.68, 0.52), fr=0.085, thumb=0.6, curl=0.35)


def smiler(b):
    """The Ghost's skeleton: a black wraith whose robe hangs in folds and trails off into rags, long thin arms with
    claws, smoke trailing back from its head, and a face: two white eyes set in it and a wide grin cut into it, full
    of white teeth."""
    head = V(0, -0.4, 9.75)
    rx, ry, rz = 2.05, 1.9, 1.95
    b.ball('neck', head, rx, ry, rz, BLACK_SKIN, taper=0.08, fine=True)

    def on_face(x, z, out=0.0):  # a point on the head's front
        k = 1 - (x / rx) ** 2 - ((z - head.z) / rz) ** 2
        return V(x, head.y - ry * math.sqrt(max(k, 0.0)) - out, z)

    if b.fine:
        for _, sx in SIDES:  # eyes: white, a little sunk
            e = on_face(sx * 0.75, 10.4)
            b.ellipsoid('neck', e + V(0, 0.1, 0), X * 0.42, Y * 0.3, Z * 0.34, BLACK, kind='cut', blend=0.08)
            b.ellipsoid('neck', e + V(0, 0.12, 0), V(1, 0, 0.25 * sx).normalized() * 0.33, Y * 0.12,
                        V(-0.25 * sx, 0, 1).normalized() * 0.25, WHITE, kind='keep', n=24, rings=14)
        # the grin: a crescent cut deep, white teeth top and bottom
        curve = [(a * 1.45, 9.05 + a * a * 0.62) for a in (i / 10 - 1 for i in range(21))]
        b.tube('neck', [on_face(x, z, 0.1) for x, z in curve], [0.06] + [0.24] * 19 + [0.06], MOUTH,
               flat=0.5, side=X, kind='cut', blend=0.05)
        for i in range(1, 20):
            x, z = curve[i]
            tooth = 0.16 * (1 - 0.45 * abs(i - 10) / 10)
            for sz in (1, -1):  # top row points down, bottom row up, a dark gap between
                root = on_face(x, z + sz * 0.17, 0.0)
                b.tube('neck', [root + Y * 0.06, root - Z * sz * tooth * 1.05 - Y * 0.01], [0.075, 0.012], TEETH,
                       flat=0.55, side=X, n=8, cap=2, kind='keep')
    b.tube('spine', [V(0, 0.1, 8.3), V(0, 0.3, 6.6), V(0, 0.6, 5.4)], [1.55, 1.85, 1.95], BLACK_SKIN, flat=0.85)
    # the robe: wider and trailing back further down, hanging in folds, its hem torn into rags, closed underneath
    rings = []
    steps = 12 if b.fine else 3
    points = 48 if b.fine else 10
    for i in range(steps + 1):
        t = i / steps
        z, cy, rr = 5.8 - t * 4.9, 0.4 + t * 1.6, 1.95 + t * 1.5
        ring = []
        for q in range(points):
            a = 2 * math.pi * q / points
            fold = 1 + t * 0.07 * math.sin(9 * a + 0.7) * (1 if b.fine else 0)
            rag = 1 + t ** 3 * 0.13 * math.sin(7 * a + 0.5)
            back = t * 0.9 * max(0.0, math.sin(a))
            ring.append(V(math.cos(a) * rr * rag * fold, cy + math.sin(a) * rr * (1 + 0.3 * t) * rag * fold + back,
                          z + t ** 3 * (0.4 * math.sin(5 * a + 1.3) + (0.35 * math.sin(13 * a) if b.fine else 0))))
        rings.append(ring)
    b.lathe('hip', rings, ROBE, V(0, 0.4, 6.1), V(0, 2.0, 1.8))
    b.tube('hip', [V(0, 2.2, 2.4), V(0, 4.6, 1.4), V(0, 7.2, 0.9)], [1.35, 0.85, 0.2], ROBE, flat=0.45)
    for side, s in SIDES:
        arm, farm, hand = (b.J(f'{side}_{n}') for n in ('arm', 'farm', 'hand'))
        b.tube(f'{side}_arm', [V(s * 1.3, 0.1, 7.6), arm], [0.6, 0.45], BLACK_SKIN)
        b.limb(f'{side}_arm', arm, farm, [(0, 0.45, 0), (0.4, 0.36, 0.05), (1, 0.3, 0)], BLACK_SKIN, bulge=-Z * 0.3)
        b.ball(f'{side}_arm', farm, 0.3, colour=BLACK_SKIN)
        b.limb(f'{side}_farm', farm, hand, [(0, 0.3, 0), (0.3, 0.3, 0.04), (1, 0.2, 0)], BLACK_SKIN)
        b.hand(f'{side}_hand', hand, hand - farm, -Z, BLACK_SKIN, palm=(0.4, 0.33, 0.12), fingers=(1.2, 1.45, 1.35, 1.0),
               fr=0.075, curl=0.45, thumb=0.7, claw=0.38, claw_colour=BLACK_SKIN, spread=10)
        # smoke trailing back off the head (the Ghost's ears)
        m1, m2, m3, m4 = (b.J(f'{side}_mimi0{k}') for k in range(1, 5))
        b.tube(f'{side}_mimi01', [m1 - Z * 0.5 + Y * 0.3, m1 + Y * 0.6 - Z * 0.1, m2], [0.42, 0.45, 0.45], BLACK_SKIN)
        b.tube(f'{side}_mimi02', [m2, lerp(m2, m3, 0.5) + Z * 0.15, m3], [0.45, 0.4, 0.34], BLACK_SKIN)
        b.tube(f'{side}_mimi03', [m3, lerp(m3, m4, 0.5) + Z * 0.1, m4], [0.34, 0.28, 0.22], BLACK_SKIN)
        b.tube(f'{side}_mimi04', [m4, m4 + (m4 - m3).normalized() * 1.2 - Z * 0.2,
                                  m4 + (m4 - m3).normalized() * 2.2 - Z * 0.7], [0.22, 0.12, 0.04], BLACK_SKIN)


def hound(b):
    """The Werewolf's skeleton (hunched, reaching): gaunt and hairless, ribs, spine and shoulder blades showing, a long
    skull of a head with deep black sockets, slit nostrils, a hinged jaw full of teeth, clawed hands and feet, a bare
    tail."""
    cran = V(0, -4.85, 15.7)
    b.ball('face', cran, 1.35, 1.5, 1.3, PALE, taper=0.1, fine=True)
    snout_a, snout_b = V(0, -5.6, 14.85), V(0, -8.0, 14.4)
    b.tube('face', [V(0, -4.9, 15.0), snout_a, lerp(snout_a, snout_b, 0.55), snout_b], [1.15, 1.0, 0.7, 0.36], PALE,
           flat=0.72)
    b.ball('face', V(0, -8.12, 14.72), 0.36, 0.3, 0.24, NOSE, blend=0.1)  # the nose's pad, on top of the tip
    b.tube('face', [V(0, -5.5, 15.9), V(0, -6.6, 15.25), V(0, -7.9, 14.75)], [0.4, 0.32, 0.24], PALE, blend=0.35)
    for _, sx in SIDES:
        b.ball('face', V(sx * 0.62, -5.95, 16.25), 0.48, 0.32, 0.22, PALE, blend=0.25)  # brow
        b.ball('face', V(sx * 0.95, -5.4, 14.95), 0.32, 0.65, 0.32, PALE, blend=0.3)  # cheekbone
        b.ellipsoid('face', V(sx * 1.05, -4.3, 16.4), V(sx * 0.25, 0.1, 0.1), Y * 0.4, V(sx * 0.25, 0.25, 1).normalized()
                    * 0.75, PALE, taper=-0.3, blend=0.12)  # a pointed ear
        if b.fine:
            b.ellipsoid('face', V(sx * 0.58, -6.25, 15.85), X * 0.32, Y * 0.4, Z * 0.26, BLACK, kind='cut', blend=0.06)
            b.ellipsoid('face', V(sx * 0.13, -8.35, 14.68), V(1, 0, -0.6 * sx).normalized() * 0.04, Y * 0.18,
                        V(0.6 * sx, 0, 1).normalized() * 0.1, BLACK, kind='cut', blend=0.02)
    # the mouth: dark gums along the snout's underside and the jaw's top, teeth set in them
    if b.fine:
        for _, sx in SIDES:
            b.tube('face', [V(sx * 0.5, -5.6, 14.2), V(sx * 0.48, -6.8, 14.0), V(sx * 0.32, -7.9, 13.95)],
                   [0.17, 0.15, 0.12], GUM, blend=0.04)
        b.ball('face', V(0, -6.6, 14.15), 0.55, 1.3, 0.25, MOUTH, blend=0.05)  # the mouth's roof
    jaw_a, jaw_b = V(0, -5.6, 13.95), V(0, -7.8, 13.7)
    b.tube('jaw', [V(0, -5.0, 14.2), jaw_a, jaw_b], [0.62, 0.62, 0.38], PALE, flat=0.6)
    if b.fine:
        for _, sx in SIDES:
            b.tube('jaw', [V(sx * 0.45, -5.6, 14.2), V(sx * 0.3, -7.7, 13.95)], [0.12, 0.1], GUM, blend=0.04)
        b.ball('jaw', V(0, -6.6, 14.05), 0.4, 1.1, 0.12, MOUTH, blend=0.05)  # a tongue's bed
    for i in range(8 if b.fine else 0):  # teeth
        f = 0.05 + i * 0.125
        long = 1.7 if i == 6 else 1.0  # fangs
        for _, sx in SIDES:
            top = V(sx * lerp(0.6, 0.32, f), lerp(-5.4, -7.9, f), lerp(14.15, 13.92, f))
            b.tube('face', [top + Z * 0.12, top - Z * 0.34 * long - Y * 0.04], [0.08 + 0.02 * (long > 1), 0.01],
                   TEETH, n=8, cap=2, kind='keep')
            bot = V(sx * lerp(0.44, 0.3, f), lerp(-5.6, -7.7, f), lerp(14.15, 13.92, f))
            b.tube('jaw', [bot - Z * 0.1, bot + Z * 0.28 * long - Y * 0.04], [0.07 + 0.02 * (long > 1), 0.01], TEETH,
                   n=8, cap=2, kind='keep')
    b.tube('spine', [V(0, -2.4, 13.0), V(0, -3.5, 13.9), V(0, -4.3, 14.9)], [0.85, 0.7, 0.66], PALE)
    for _, sx in SIDES:  # the neck's cords
        b.tube('spine', [V(sx * 0.35, -4.6, 14.4), V(sx * 0.4, -3.4, 13.4), V(sx * 0.3, -2.6, 12.4)],
               [0.16, 0.2, 0.22], PALE, blend=0.2)
    # a deep chest, a tucked belly, the spine and shoulder blades
    b.trunk('spine', [(V(0, 0.75, 7.3), 0.85, 0.6, 0.7), (V(0, -0.2, 9.4), 0.95, 0.65, 0.75),
                      (V(0, -1.2, 10.8), 1.4, 1.35, 0.85), (V(0, -2.1, 12.1), 1.6, 1.4, 0.95),
                      (V(0, -2.6, 13.1), 1.3, 0.95, 0.85)], PALE, cap=(0.4, 0.4))
    ribs(b, 'spine', V(0, -1.95, 12.1), V(0, 0.55, -1), 1.56, 1.36, 6, PALE, gap=0.38, r=0.13, arc=(-50, 80),
         back=0.85)
    if b.fine:
        for k in range(12):  # the spine's knobs
            f = k / 11
            p_ = lerp(V(0, -1.75, 13.35), V(0, 1.25, 8.1), f)
            b.ball('spine', p_ + V(0, 0.08 * math.sin(f * 3), 0), 0.17, 0.16, 0.2, PALE, blend=0.12)
        for _, sx in SIDES:  # shoulder blades
            b.ellipsoid('spine', V(sx * 0.8, -1.55, 12.55), V(sx * 0.15, 0.9, 0.3).normalized() * 0.14,
                        V(sx * 0.3, 0.15, -1).normalized() * 0.85, X * sx * 0.5, PALE, blend=0.3)
    b.trunk('hip', [(V(0, 0.85, 6.2), 0.8, 0.55, 0.65), (V(0, 0.8, 7.0), 1.05, 0.62, 0.78),
                    (V(0, 0.7, 7.8), 0.86, 0.6, 0.7)], PALE, cap=(0.5, 0.3))
    for _, sx in SIDES:
        if b.fine:
            b.ball('hip', V(sx * 1.15, 0.3, 7.45), 0.34, colour=PALE, blend=0.2)  # hip bones
    b.tube('tail', [b.J('tail'), V(0, 3.4, 7.3), V(0, 5.0, 6.0), V(0.3, 6.0, 4.4), V(0.5, 6.4, 3.0)],
           [0.36, 0.28, 0.2, 0.12, 0.05], PALE)
    for side, s in SIDES:
        sdr = V(s * 0.9, -3.1, 13.5)
        arm, farm, hand = (b.J(f'{side}_{n}') for n in ('arm', 'farm', 'hand'))
        b.tube('spine', [sdr, lerp(sdr, arm, 0.6), arm], [0.6, 0.62, 0.66], PALE, blend=0.4)
        b.ball(f'{side}_arm', arm, 0.66, colour=PALE)
        b.limb(f'{side}_arm', arm, farm, [(0, 0.66, 0), (0.35, 0.58, 0.1), (0.85, 0.4, 0), (1, 0.44, 0)], PALE,
               bulge=V(0, -1, 0.3))
        b.ball(f'{side}_arm', farm, 0.42, colour=PALE)  # elbow
        b.limb(f'{side}_farm', farm, hand, [(0, 0.44, 0), (0.25, 0.46, 0.08), (0.85, 0.28, 0), (1, 0.27, 0)], PALE,
               bulge=V(s, 0, 0))
        b.hand(f'{side}_hand', hand, hand - farm, -Z, PALE, palm=(0.6, 0.48, 0.18), fingers=(1.1, 1.3, 1.25, 0.95),
               fr=0.11, curl=0.4, thumb=0.6, claw=0.45)
        upleg, leg, foot, toe = (b.J(f'{side}_{n}') for n in ('upleg', 'leg', 'foot', 'toe'))
        b.ball(f'{side}_upleg', upleg, 0.8, colour=PALE)
        b.limb(f'{side}_upleg', upleg, leg, [(0, 0.85, 0), (0.3, 0.78, 0.12), (0.85, 0.48, 0), (1, 0.5, 0)], PALE,
               bulge=V(s * 0.3, -1, 0))
        b.ball(f'{side}_upleg', leg, 0.5, colour=PALE)  # knee
        b.limb(f'{side}_leg', leg, foot, [(0, 0.5, 0), (0.25, 0.52, 0.1), (0.8, 0.3, 0), (1, 0.32, 0)], PALE,
               bulge=Y)
        b.ball(f'{side}_leg', foot, 0.34, colour=PALE)  # heel
        b.tube(f'{side}_foot', [foot, lerp(foot, toe, 0.5) - Z * 0.1, toe], [0.36, 0.34, 0.36], PALE, flat=0.75,
               side=X)
        fwd = flat_dir(toe - foot)
        w = Z.cross(fwd)
        if not b.fine:
            b.tube(f'{side}_toe', [toe, toe + fwd * 0.75 - Z * 0.2], [0.4, 0.25], PALE, flat=0.6)
        for k in range(4 if b.fine else 0):
            base = toe + w * (k - 1.5) * 0.24
            mid = base + fwd * 0.4 + Z * 0.05
            tip = base + fwd * 0.75 - Z * 0.2
            b.tube(f'{side}_toe', [base, mid, tip], [0.14, 0.12, 0.09], PALE, blend=0.06)
            b.tube(f'{side}_toe', [tip, tip + (fwd - Z * 0.6).normalized() * 0.32], [0.08, 0.012], CLAW, n=8, cap=2,
                   kind='keep')


def stilt(b):
    """Living Armor's skeleton (weapon and shield gone): a starved, towering thing in charcoal skin pulled tight over
    its bones (ribs, breastbone, collarbones, a knobbed spine, shoulder blades and hip crests showing), limbs as thin
    as poles strung with sinew, bone spurs at the elbows, twin-boned forearms, hands with very long clawed fingers,
    taloned feet. Its face is a long porcelain mask strapped to a tall skull: cracked, chipped at the brow, stained
    with dark streaks running from two deep drooping eye holes, a pinprick of light far back in each; below it the
    jaw hangs open on rows of needle teeth. Lank black hair hangs down its back."""
    MC, MX, MY, MZ, MT = V(0, -0.45, 19.75), 1.0, 0.55, 2.05, 0.15

    def on_mask(x, z, out=0.0):  # a point on the mask's front (out: that far in front of it)
        t = (z - MC.z) / MZ
        k = math.sqrt(max(1 - t * t, 0.0)) * (1 + MT * t)
        q = math.sqrt(max(k * k - (x / MX) ** 2, 0.0))
        return V(x, MC.y - MY * q - out, z)

    SC, SR = V(0, 0.3, 19.55), (0.95, 1.05, 2.05)  # the skull

    def round_skull(z, a, grow=1.03):  # a point round the skull at height z, a radians from +x towards the back
        t = (z - SC.z) / SR[2]
        k = math.sqrt(max(1 - t * t, 0.0)) * (1 + 0.12 * t) * grow
        return V(SR[0] * k * math.cos(a), SC.y + SR[1] * k * math.sin(a), z)

    b.ball('face', SC, *SR, STILT_SKIN, taper=0.12, fine=True)
    b.ellipsoid('face', MC, X * MX, Y * MY, Z * MZ, MASK, taper=MT, blend=0.04)
    if b.fine:
        for _, sx in SIDES:
            e = on_mask(sx * 0.42, 20.25)  # deep eye holes, drooping outwards, a pale pinprick far back in each
            b.ellipsoid('face', e + Y * 0.05, V(1, 0, 0.35 * sx).normalized() * 0.23, Y * 0.62,
                        V(-0.35 * sx, 0, 1).normalized() * 0.58, BLACK, kind='cut', blend=0.04)
            b.ball('face', V(sx * 0.4, e.y + 0.48, 20.15), 0.075, 0.05, 0.085, WHITE, kind='keep')
            for j, (dx, length) in enumerate(((-0.06, 1.75), (0.07, 1.05), (0.0, 1.95))):  # dark streaks down
                if sx < 0 and j == 2:
                    continue
                pts = [on_mask(sx * (0.42 + dx) + 0.035 * math.sin(i * 1.7 + j * 2 + sx), 19.72 - length * i / 5, -0.012)
                       for i in range(6)]
                b.tube('face', pts, [0.06, 0.065, 0.055, 0.05, 0.04, 0.02], STAIN, flat=0.35, side=X, blend=0.025)
        for crack in (((0.1, 21.78), (0.2, 21.35), (0.08, 20.98), (0.3, 20.78)),
                      ((-0.88, 18.95), (-0.62, 19.2), (-0.56, 19.55), (-0.3, 19.62), (-0.22, 19.92)),
                      ((0.6, 18.25), (0.46, 18.62), (0.64, 18.98), (0.58, 19.3))):
            b.tube('face', [on_mask(x, z) for x, z in crack], [0.03] + [0.042] * (len(crack) - 2) + [0.02], BLACK,
                   kind='cut', blend=0.01)
        b.ball('face', on_mask(0.7, 21.25, -0.1), 0.3, 0.34, 0.24, BLACK, kind='cut', blend=0.03)  # a chip out of it
        for z0, rise in ((20.95, 0.25), (18.55, -0.15)):  # straps from the mask's edges round the back of the skull
            pts = [round_skull(z0 + rise * math.sin(a), a) for a in (math.radians(-12 + 204 * k / 10) for k in range(11))]
            b.tube('face', pts, [0.075] * len(pts), STRAP, flat=0.45, blend=0.03)
            for p in (pts[0], pts[-1]):
                b.ball('face', p + (p - V(0, SC.y, p.z)).normalized() * 0.05, 0.08, colour=RUST, blend=0.02)
    for k in range(15 if b.fine else 4):  # lank black hair from the crown, down its back
        a = math.radians(15 + 150 * k / 14) if b.fine else math.radians(30 + 40 * k)
        way = V(math.cos(a), math.sin(a), 0)
        crown = SC + Z * 1.95 + way * 0.2
        over = round_skull(20.6, a, 1.06)
        mid = round_skull(19.4, a, 1.12)
        hang = 3.0 + 0.8 * ((k * 5) % 3) + (0.6 if abs(math.cos(a)) < 0.5 else 0.0)
        b.tube('face', [crown, over, mid, mid + way * 0.25 - Z * hang * 0.5, mid + way * 0.35 - Z * hang],
               [0.2, 0.24, 0.22, 0.16, 0.05], BLACK_HAIR, flat=0.45, side=V(-way.y, way.x, 0), blend=0.05)
    # the jaw hanging open below the mask: needle teeth above and below, dark gums, black inside
    jaw = [V(0.7, 0.15, 18.2), V(0.5, -0.38, 17.15), V(0.25, -0.74, 16.42), V(0, -0.84, 16.18)]
    jaw = jaw + [V(-p.x, p.y, p.z) for p in reversed(jaw[:-1])]
    b.tube('face', jaw, [0.2, 0.18, 0.16, 0.17, 0.16, 0.18, 0.2], STILT_SKIN, flat=0.8)
    b.ellipsoid('face', V(0, -0.25, 17.2), X * 0.46, Y * 0.42, Z * 0.85, MOUTH, blend=0.08)  # the throat
    if b.fine:
        gum = [V(0.62 * math.cos(t), -0.1 - 0.5 * math.sin(t), 17.88 + 0.1 * (1 - math.sin(t)))
               for t in (math.pi * k / 8 for k in range(9))]
        b.tube('face', gum, [0.08] * 9, STILT_GUM, blend=0.04)
        b.tube('face', [p + Z * 0.13 for p in jaw[1:-1]], [0.07] * 5, STILT_GUM, blend=0.04)
        for k in range(11):  # needles from under the mask
            t = math.pi * (0.1 + 0.8 * k / 10)
            root = V(0.6 * math.cos(t), -0.1 - 0.49 * math.sin(t), 17.85 + 0.1 * (1 - math.sin(t)))
            ln = 0.42 + 0.3 * ((k * 7) % 4) / 3
            b.tube('face', [root + Z * 0.1, root - Z * ln + V(0, -0.06, 0)], [0.05, 0.008], NEEDLE, n=8, cap=2,
                   kind='keep')
        for k in range(10):  # and up from the jaw
            f = 0.08 + 0.84 * k / 9
            x = 0.5 * math.cos(math.pi * f)
            root = V(x, lerp(-0.8, -0.2, abs(x) / 0.6), lerp(16.3, 17.6, (abs(x) / 0.6) ** 1.6))
            ln = 0.3 + 0.25 * ((k * 5) % 3) / 2
            b.tube('face', [root - Z * 0.08, root + Z * ln + V(0, -0.05, 0)], [0.045, 0.008], NEEDLE, n=8, cap=2,
                   kind='keep')
    # a long neck, its cords and the knobs of its spine
    b.tube('head', [V(0, 0.12, 15.9), V(0, 0.15, 16.9), V(0, 0.2, 17.8)], [0.3, 0.23, 0.27], STILT_SKIN)
    if b.fine:
        for _, sx in SIDES:
            b.tube('head', [V(sx * 0.17, -0.12, 15.95), V(sx * 0.13, -0.06, 16.8), V(sx * 0.16, 0.0, 17.55)],
                   [0.08, 0.065, 0.07], STILT_BONE, blend=0.07)
        for k in range(4):
            b.ball('head', V(0, 0.38 + 0.03 * k, 16.15 + 0.45 * k), 0.09, 0.08, 0.11, STILT_BONE, blend=0.07)
    # a starved trunk: ribs, a breastbone, collarbones, a sunken belly, a knobbed spine and shoulder blades
    chest = [(V(0, -0.7, 10.3), 0.55, 0.38, 0.42), (V(0, -0.72, 11.4), 0.42, 0.22, 0.38),
             (V(0, -0.68, 12.5), 0.62, 0.42, 0.45), (V(0, -0.62, 13.7), 0.88, 0.62, 0.52),
             (V(0, -0.55, 14.9), 0.98, 0.66, 0.55), (V(0, -0.45, 15.9), 0.78, 0.45, 0.45)]
    b.trunk('spine', chest, STILT_SKIN, cap=(0.3, 0.4))
    ribs(b, 'spine', V(0, -0.6, 15.15), V(0, -0.04, -1), 0.97, 0.66, 7, STILT_BONE, gap=0.34, r=0.075,
         arc=(-55, 86), back=0.55)
    for _, sx in SIDES:
        b.tube('spine', [V(sx * 0.2, -0.45, 16.15), V(sx * 1.0, -0.4, 16.35), V(sx * 1.9, -0.3, 16.1)],
               [0.22, 0.24, 0.25], STILT_SKIN, blend=0.18)
        if b.fine:
            b.tube('spine', [V(sx * 0.12, -0.92, 15.95), V(sx * 0.9, -0.84, 16.22), V(sx * 1.72, -0.5, 16.25)],
                   [0.085, 0.09, 0.08], STILT_BONE, blend=0.06)  # collarbone
            b.ellipsoid('spine', V(sx * 0.5, -0.06, 15.0), V(sx * 0.15, 0.9, 0.3).normalized() * 0.1,
                        V(sx * 0.3, 0.15, -1).normalized() * 0.72, X * sx * 0.36, STILT_BONE, blend=0.18)
    if b.fine:
        b.tube('spine', [V(0, -1.17, 15.6), V(0, -1.24, 14.6), V(0, -1.16, 13.6)], [0.08, 0.085, 0.06], STILT_BONE,
               blend=0.06)  # breastbone
        for k in range(16):  # the spine's knobs
            z = 16.0 - k * 0.37
            i = min(max(int(z - 10.3), 0), 4)
            lo_, hi_ = chest[i], chest[i + 1]
            f = min(max((z - lo_[0].z) / (hi_[0].z - lo_[0].z), 0.0), 1.0)
            y = lerp(lo_[0].y + lo_[3], hi_[0].y + hi_[3], f)
            b.ball('spine', V(0, y - 0.02, z), 0.085, 0.07, 0.1, STILT_BONE, blend=0.06)
    b.trunk('hip', [(V(0, -0.7, 8.9), 0.7, 0.38, 0.4), (V(0, -0.68, 9.6), 1.05, 0.45, 0.5),
                    (V(0, -0.7, 10.4), 0.62, 0.36, 0.4)], STILT_SKIN, cap=(0.5, 0.3))
    for _, sx in SIDES:
        b.ball('hip', V(sx * 0.86, -0.98, 9.95), 0.2, 0.14, 0.16, STILT_BONE, blend=0.1)  # hip crests
    for side, s in SIDES:
        arm, farm, hand = (b.J(f'{side}_{n}') for n in ('arm', 'farm', 'hand'))
        b.ball(f'{side}_arm', arm, 0.3, 0.28, 0.32, STILT_BONE, blend=0.12)
        b.limb(f'{side}_arm', arm, farm, [(0, 0.26, 0), (0.3, 0.19, 0.03), (0.8, 0.15, 0), (1, 0.19, 0)], STILT_SKIN,
               bulge=-Z * 0.4)
        d = (farm - arm).normalized()
        off = d.cross(Y).normalized()
        if b.fine:  # a cord of sinew down the upper arm
            b.tube(f'{side}_arm', [lerp(arm, farm, 0.12) + off * 0.13, lerp(arm, farm, 0.5) + off * 0.14,
                                   lerp(arm, farm, 0.86) + off * 0.1], [0.055, 0.07, 0.05], STILT_SKIN, blend=0.04)
        b.ball(f'{side}_arm', farm, 0.26, colour=STILT_BONE, blend=0.1)  # elbow
        spur = (d + (farm - hand).normalized()).normalized()
        if b.fine:
            b.tube(f'{side}_arm', [farm + spur * 0.12, farm + spur * 0.8], [0.11, 0.012], TALON, n=10, cap=2,
                   kind='keep')
        df = (hand - farm).normalized()
        across = df.cross(Z).normalized()
        for o in ((-1, 1) if b.fine else (0,)):  # two bones in the forearm
            b.limb(f'{side}_farm', farm + across * o * 0.075, hand + across * o * 0.06,
                   [(0, 0.14, 0), (0.3, 0.11, 0.02), (0.85, 0.085, 0), (1, 0.1, 0)], STILT_SKIN, blend=0.05)
        b.ball(f'{side}_farm', hand, 0.17, colour=STILT_BONE)  # wrist
        b.hand(f'{side}_hand', hand, hand - farm, V(-s, 0, 0), STILT_SKIN, palm=(0.42, 0.3, 0.09),
               fingers=(2.3, 2.7, 2.55, 2.0), fr=0.075, curl=0.38, thumb=1.4, spread=7, claw=0.55, claw_colour=TALON)
        upleg, leg, foot, toe = (b.J(f'{side}_{n}') for n in ('upleg', 'leg', 'foot', 'toe'))
        b.ball(f'{side}_upleg', upleg, 0.38, colour=STILT_SKIN)
        b.limb(f'{side}_upleg', upleg, leg, [(0, 0.36, 0), (0.25, 0.27, 0.04), (0.8, 0.18, 0), (1, 0.24, 0)],
               STILT_SKIN, bulge=-Y * 0.4)
        if b.fine:
            b.tube(f'{side}_upleg', [lerp(upleg, leg, 0.15) + V(-s * 0.18, -0.2, 0), lerp(upleg, leg, 0.55) +
                                     V(-s * 0.14, -0.28, 0), lerp(upleg, leg, 0.9) + V(-s * 0.08, -0.18, 0)],
                   [0.07, 0.08, 0.06], STILT_SKIN, blend=0.05)  # a cord down the thigh
            b.ball(f'{side}_upleg', leg + V(0, -0.22, 0.06), 0.19, 0.14, 0.22, STILT_BONE, blend=0.08)  # kneecap
        b.ball(f'{side}_upleg', leg, 0.27, colour=STILT_BONE)
        b.limb(f'{side}_leg', leg, foot, [(0, 0.24, 0), (0.2, 0.2, 0.03), (0.9, 0.12, 0), (1, 0.15, 0)], STILT_SKIN,
               bulge=Y * 0.3)
        if b.fine:  # the shinbone's edge
            b.tube(f'{side}_leg', [lerp(leg, foot, t) - Y * (0.2 - 0.08 * t) + Y * 0.3 * 0.03 * (t < 0.5)
                                   for t in (0.12, 0.45, 0.8)], [0.07, 0.06, 0.045], STILT_BONE, blend=0.05)
        b.ball(f'{side}_leg', foot, 0.19, colour=STILT_BONE)  # ankle
        fwd = flat_dir(toe - foot)
        w = Z.cross(fwd)
        b.tube(f'{side}_foot', [foot, lerp(foot, toe, 0.6) + Z * 0.05, toe], [0.17, 0.13, 0.1], STILT_SKIN)
        for k in ((-1, 0, 1) if b.fine else (0,)):  # three long toes, each with a talon
            way = (Quaternion(Z, math.radians(22 * k)) @ fwd)
            base = toe + w * k * 0.1
            tip = base + way * (0.85 - 0.15 * abs(k)) - Z * 0.26
            b.tube(f'{side}_toe', [base - fwd * 0.1, base + way * 0.45 - Z * 0.08, tip], [0.09, 0.075, 0.055],
                   STILT_SKIN, blend=0.04)
            if b.fine:
                b.tube(f'{side}_toe', [tip - way * 0.04, tip + (way - Z * 0.5).normalized() * 0.38], [0.05, 0.008],
                       TALON, n=8, cap=2, kind='keep')


def ribs(b, bone, centre, axis, width, depth, count, colour, gap=0.42, r=0.12, arc=(-80, 75), back=None):
    """Ribs curving round both sides of a chest about centre (going down along axis), each a thin arc lying on its
    surface (half-width width, half-depth depth): a starved body's."""
    axis = axis.normalized()
    u = (X - axis * X.dot(axis)).normalized()
    v = axis.cross(u)  # towards the front
    for k in range(count if b.fine else 0):
        c = centre + axis * gap * k
        shrink = 1 - 0.05 * k
        for _, sx in SIDES:
            pts = [c + u * sx * math.cos(a) * width * shrink
                   + v * math.sin(a) * (depth if math.sin(a) > 0 or back is None else back) * shrink
                   - axis * 0.25 * math.sin(a)
                   for a in (math.radians(arc[0] + (arc[1] - arc[0]) * q / 6) for q in range(7))]
            b.tube(bone, pts, [r * 0.8, r, r, r, r, r * 0.9, r * 0.6], colour, blend=0.08)


def wretch(b):
    """The Dasher's skeleton (squat and crouched; its mace gone): a starved grey wanderer, ribs and collarbones
    showing under what is left of a shirt, trousers torn off at the shin, lank black hair over a gaunt face with
    hollow black eyes and a hanging mouth, dragging a rusty pipe."""
    head = V(0, -2.05, 13.7)
    spots = b.skull('face', head, 1.3, GREY, fwd=V(0, -1, -0.15), eyes=1.4, mouth=1.8, nose=0.7, brow=1.3, cheek=1.4,
                    jaw=1.1, gaunt=1.2, eye_colour=BLACK, mouth_colour=MOUTH, width=0.92, length=0.95)
    R, F, U = spots['frame']
    # thinning black hair: a cap and lank strands down the sides, the back and over the face
    b.ellipsoid('face', head + U * 0.45 - F * 0.4, R * 1.16, F * 1.32, U * 1.22, BLACK_HAIR, taper=0.1, blend=0.04)
    for k in range(15 if b.fine else 4):  # clumps lying over the skull, then hanging
        a = math.radians(-50 + 280 * k / 14)
        way = R * math.cos(a) - F * math.sin(a)
        crown = head + U * 1.25 + way * 0.25
        over = head + way * 1.12 * 1.3 + U * 0.35
        hang = 2.0 + 0.7 * ((k * 5) % 3)
        b.tube('face', [crown, head + way * 1.0 * 1.3 + U * 0.95, over, over + way * 0.15 - U * hang * 0.5,
                        over + way * 0.22 - U * hang], [0.26, 0.28, 0.27, 0.2, 0.07], BLACK_HAIR, flat=0.45,
               side=R * math.sin(a) + F * math.cos(a), blend=0.06)
    for _, sx in SIDES:
        if b.fine:  # two over the face
            b.tube('face', [head + U * 1.25 + R * sx * 0.3, head + U * 0.95 + F * 1.0 + R * sx * 0.75,
                            head + U * 0.3 + F * 1.35 + R * sx * 0.85, head - U * 1.2 + F * 1.45 + R * sx * 0.9],
                   [0.2, 0.2, 0.17, 0.06], BLACK_HAIR, flat=0.45, side=R, blend=0.04)
    b.tube('neck', [V(0, -0.5, 11.3), V(0, -1.2, 12.2), V(0, -1.6, 12.7)], [0.5, 0.42, 0.42], GREY)
    for _, sx in SIDES:  # cords of the neck
        if b.fine:
            b.tube('neck', [V(sx * 0.3, -1.85, 12.7), V(sx * 0.2, -1.2, 11.5)], [0.12, 0.14], GREY, blend=0.15)
    # a starved trunk: a deep chest, ribs, a sunken belly, bony shoulders and collarbones
    b.trunk('spine', [(V(0, 0.7, 5.6), 1.35, 0.95, 1.0), (V(0, 0.55, 6.8), 1.1, 0.6, 0.95),
                      (V(0, 0.3, 8.2), 1.25, 0.75, 0.9), (V(0, -0.05, 9.6), 1.6, 1.15, 0.95),
                      (V(0, -0.35, 10.8), 1.7, 1.2, 1.0), (V(0, -0.5, 11.6), 1.45, 0.95, 0.85)], GREY, cap=(0.4, 0.35))
    ribs(b, 'spine', V(0, -0.15, 10.3), V(0, 0.2, -1), 1.62, 1.12, 5, GREY, arc=(-30, 80))
    for _, sx in SIDES:
        b.tube('spine', [V(sx * 0.25, -1.55, 11.75), V(sx * 1.6, -1.3, 11.95), V(sx * 3.2, -0.5, 11.75)],
               [0.16, 0.17, 0.2], GREY, blend=0.15)  # collarbone
        b.tube('spine', [V(sx * 0.4, -0.6, 12.2), V(sx * 1.8, -0.4, 12.0), V(sx * 3.3, -0.4, 11.6)],
               [0.55, 0.6, 0.55], GREY, blend=0.45)  # the slope to the shoulder
    if b.fine:  # the spine's knobs down the back
        for k in range(14):
            z = 11.6 - k * 0.42
            y = lerp(0.95, 1.0, k / 13) - (0.2 if 7.4 < z < 9 else 0)
            b.ball('spine', V(0, y, z), 0.13, 0.1, 0.15, GREY, blend=0.1)
    # what is left of a shirt: the shoulders and back, torn off ragged across the chest
    b.trunk('spine', [(V(0, -0.1, 9.9), 1.72, 1.22, 1.08), (V(0, -0.35, 10.8), 1.82, 1.3, 1.12),
                      (V(0, -0.5, 11.65), 1.6, 1.07, 0.98)], RAG, cap=(0.15, 0.3), blend=0.04)
    for q in range(14 if b.fine else 0):  # its ragged hem
        a = 2 * math.pi * q / 14
        top = V(1.72 * math.cos(a), -0.1 + (1.08 if math.sin(a) > 0 else 1.22) * math.sin(a), 9.95)
        down = 0.6 + 0.9 * ((q * 7) % 4) / 3 + (1.0 if math.sin(a) > 0.3 else 0)
        b.tube('spine', [top, top + V(0.05 * math.cos(a), 0.05 * math.sin(a), -down)], [0.32, 0.08], RAG,
               flat=0.3, side=V(-math.sin(a), math.cos(a), 0), blend=0.05)
    if b.fine:  # tears
        for c_, rx, rz in ((V(0.9, -1.4, 11.0), 0.35, 0.22), (V(-0.6, 0.95, 10.5), 0.28, 0.4),
                           (V(-1.3, -0.95, 10.2), 0.25, 0.18)):
            b.ball('spine', c_, rx, 0.22, rz, GREY, kind='cut', blend=0.03)
    # trousers torn below the knee, a rope for a belt
    b.trunk('hip', [(V(0, 0.9, 4.0), 1.55, 1.0, 1.15), (V(0, 0.7, 4.9), 1.75, 1.15, 1.3),
                    (V(0, 0.55, 5.9), 1.5, 1.0, 1.1)], RAGS, cap=(0.5, 0.4))
    if b.fine:
        b.trunk('hip', [(V(0, 0.55, 5.6), 1.58, 1.08, 1.18), (V(0, 0.55, 5.8), 1.56, 1.06, 1.16)],
                ROPE, cap=(0.1, 0.1), blend=0.02)
    for side, s in SIDES:
        upleg, leg, toe = (b.J(f'{side}_{n}') for n in ('upleg', 'leg', 'toe'))
        ankle, heel = V(s * 1.85, 0.6, 1.0), V(s * 1.9, 1.0, 0.45)
        b.limb(f'{side}_upleg', upleg, leg, [(0, 0.82, 0), (0.4, 0.75, 0.1), (1, 0.62, 0)], RAGS, bulge=-Y * 0.6)
        b.limb(f'{side}_leg', leg, lerp(leg, ankle, 0.5), [(0, 0.66, 0), (0.6, 0.68, 0), (1, 0.64, 0)], RAGS)
        for q in range(6 if b.fine else 0):  # the torn ends
            a = 2 * math.pi * q / 6
            top = lerp(leg, ankle, 0.5) + V(0.55 * math.cos(a), 0.55 * math.sin(a), 0)
            b.tube(f'{side}_leg', [top + Z * 0.2, top - Z * (0.35 + 0.3 * (q % 2))], [0.22, 0.06], RAGS, flat=0.35,
                   side=V(-math.sin(a), math.cos(a), 0), blend=0.04)
        b.limb(f'{side}_leg', leg, ankle, [(0, 0.45, 0), (0.25, 0.42, 0.06), (0.7, 0.3, 0), (1, 0.26, 0)], GREY,
               bulge=Y * 0.5)
        b.ball(f'{side}_leg', ankle, 0.28, colour=GREY)
        # a bare foot: heel, sole, the ball of the foot, four toes
        fwd = flat_dir(toe - heel)
        w = Z.cross(fwd)
        b.tube(f'{side}_leg', [heel, lerp(heel, toe, 0.5) + Z * 0.08, toe], [0.32, 0.3, 0.3], GREY, flat=0.6, side=w)
        if not b.fine:
            b.tube(f'{side}_toe', [toe, toe + fwd * 0.7], [0.34, 0.2], GREY, flat=0.6)
        for k in range(4 if b.fine else 0):
            base = toe + w * (k - 1.5) * 0.19 - Z * 0.05
            b.tube(f'{side}_toe', [base, base + fwd * (0.5 - abs(k - 1.5) * 0.08), base + fwd * (0.75 - abs(k - 1.5) * 0.12) - Z * 0.12],
                   [0.1, 0.09, 0.07], GREY, blend=0.05)
        arm, farm, hand = (b.J(f'{side}_{n}') for n in ('arm', 'farm', 'hand'))
        b.ball(f'{side}_arm', arm, 0.62, colour=RAG)  # the shirt's shoulder
        b.limb(f'{side}_arm', arm, lerp(arm, farm, 0.35), [(0, 0.66, 0), (1, 0.55, 0)], RAG, blend=0.05)
        for q in range(5 if b.fine else 0):  # the sleeve's torn end
            a = 2 * math.pi * q / 5
            t = (farm - arm).normalized()
            u = (Z - t * Z.dot(t)).normalized()
            v = t.cross(u)
            top = lerp(arm, farm, 0.33) + (u * math.cos(a) + v * math.sin(a)) * 0.5
            b.tube(f'{side}_arm', [top, top + t * (0.4 + 0.25 * (q % 3))], [0.2, 0.05], RAG, flat=0.35,
                   side=v * math.cos(a) - u * math.sin(a), blend=0.04)
        b.limb(f'{side}_arm', arm, farm, [(0, 0.46, 0), (0.3, 0.42, 0.05), (0.85, 0.3, 0), (1, 0.33, 0)], GREY,
               bulge=-Z * 0.4)
        b.ball(f'{side}_arm', farm, 0.33, colour=GREY)  # the elbow, all bone
        b.limb(f'{side}_farm', farm, hand, [(0, 0.33, 0), (0.25, 0.36, 0.06), (0.8, 0.24, 0), (1, 0.22, 0)], GREY,
               bulge=V(0, -0.5, 0.5))
        d = (hand - farm).normalized()
        b.hand(f'{side}_hand', hand, d, V(-s, 0, 0) if s > 0 else -Y, GREY, palm=(0.5, 0.4, 0.14),
               fingers=(0.95, 1.1, 1.05, 0.85), fr=0.08, curl=0.45 if s > 0 else 0.95, thumb=0.6)
    # the pipe, held where the mace was (its hit sphere is at the mace's head)
    grip = V(-6.3, -0.2, 5.5)
    along = V(1.1, -7.6, 1.7).normalized()
    start, end = grip - along * 1.6, grip + along * 8.8
    b.tube('r_hand', [start, end], [0.3, 0.3], RUST, blend=0.05)
    if b.fine:
        b.tube('r_hand', [end - along * 0.55, end + along * 0.1], [0.4, 0.4], RUST_DARK, blend=0.04)  # a fitting
        b.tube('r_hand', [end, end + along * 0.35, end + along * 0.45 + X * 0.7], [0.36, 0.36, 0.33], RUST_DARK,
               blend=0.04)


def deathmoth(b):
    """The Hornet's skeleton (hovering; its sting gone): a moth the size of a man, its furred body pale, its wings
    dusty brown with a staring eye on each, black eyes, feathered feelers and long legs hanging."""
    b.ball('null37', V(0, -0.4, 0.3), 1.9, 2.0, 1.85, FUR, fine=True)
    for q in range(12 if b.fine else 0):  # a ruff of fur round the neck
        a = 2 * math.pi * q / 12
        b.ball('null37', V(1.35 * math.cos(a), -1.95, 0.4 + 1.3 * math.sin(a)), 0.5, 0.55, 0.5, FUR)
    b.ball('head', V(0, -3.2, 0.35), 1.15, 1.05, 1.2, MOTH_DARK, fine=True)
    for _, s in SIDES:
        b.ellipsoid('head', V(s * 0.85, -3.75, 0.55), X * 0.62, Y * 0.6, Z * 0.66, PUPIL, n=28, rings=18,
                    kind='keep')
        base = V(s * 0.45, -4.0, 1.25)
        stalk = [base, base + V(s * 0.5, -0.8, 1.2), base + V(s * 1.3, -1.4, 2.3), base + V(s * 2.3, -1.7, 3.0)]
        b.tube('head', stalk, [0.09, 0.08, 0.06, 0.03], MOTH_DARK, n=8, kind='keep')
        for k in range(12 if b.fine else 0):  # feathered
            f = (k + 1) / 13
            i = min(int(f * 3), 2)
            p = lerp(stalk[i], stalk[i + 1], f * 3 - i)
            t = (stalk[i + 1] - stalk[i]).normalized()
            out = t.cross(Z).normalized()
            for side_way in (1, -1):
                b.tube('head', [p, p + out * side_way * 0.55 * (1 - f * 0.6) + t * 0.18], [0.035, 0.012], MOTH_DARK,
                       n=5, cap=2, kind='keep')
    # the abdomen: furred rings tapering back and down
    a, z = V(0, 1.3, -0.4), V(0, 7.4, -4.3)
    axis = (z - a).normalized()
    up = axis.cross(X).normalized()
    for k in range(6):
        f = k / 5
        r = lerp(2.2, 0.85, f ** 1.2)
        b.ellipsoid('hip', lerp(a, z, f), X * r, up * r * 0.92, axis * 1.25, FUR if k % 2 == 0 else MOTH, blend=0.5)
        if b.fine and k < 5:  # the crease to the next segment
            g = (k + 0.5) / 5
            rr = lerp(2.2, 0.85, g ** 1.2) * 0.98
            c = lerp(a, z, g)
            ring = [c + (X * math.cos(q) + up * 0.92 * math.sin(q)) * rr for q in
                    (2 * math.pi * j / 24 * 0.94 for j in range(25))]
            b.tube('hip', ring, [0.14] * 25, MOTH, kind='cut', blend=0.15)
    for side, s in SIDES:  # three long legs a side, hanging
        for dy in (-0.9, 0.0, 0.9):
            top, knee = V(s * 0.9, -0.9 + dy * 0.8, -0.9), V(s * 2.3, -1.2 + dy, -2.9)
            ankle, foot = V(s * 2.0, -1.8 + dy * 1.2, -6.0), V(s * 1.7, -2.4 + dy * 1.3, -7.4)
            b.tube(f'{side}_joe', [top, knee], [0.26, 0.2], FUR, n=8)
            b.tube(f'{side}_joe', [knee, ankle], [0.2, 0.14], MOTH_DARK, n=8)
            b.tube(f'{side}_joe', [ankle, foot], [0.12, 0.05], MOTH_DARK, n=6)

    def eye(u, v, cu, cv, r, base):
        d = math.hypot(u - cu, v - cv) / r
        return BLACK if d < 0.3 else EYE_AMBER if d < 0.62 else BLACK if d < 0.85 else EYE_RIM if d < 1.0 else base

    def ground(rho, inner, outer):  # darker at the root, a wavy band across, paler at the edge
        base = lerp(V(*MOTH_DARK), V(*MOTH), min(1.0, rho / inner))
        if abs(rho - outer) < 0.35:
            base = V(*MOTH_DARK)
        return tuple(base)

    def fore(u, v):
        rho = math.hypot(u, v)
        return eye(u, v, 6.6, 1.4, 2.6, ground(rho + 0.4 * math.sin(v * 1.7), 4.0, 10.2))

    def hind(u, v):
        rho = math.hypot(u, v)
        return eye(u, v, 4.2, 0.9, 2.2, ground(rho, 2.8, 6.9))

    fore.surface = hind.surface = 'wing'
    fore_edge = [(-32, 3.0), (-24, 8.5), (-14, 12.2), (-4, 13.0), (8, 11.8), (24, 9.4), (42, 7.2), (62, 4.6),
                 (75, 2.0)]
    hind_edge = [(-70, 3.0), (-50, 6.0), (-25, 7.8), (0, 8.2), (25, 7.4), (50, 5.6), (75, 3.2), (90, 1.5)]
    for s, fore_bone, hind_bone in ((1, 'l_wing_1', 'r_wing_4'), (-1, 'r_wing_1', 'l_wing_4')):
        along = V(s, 0, 0.1).normalized()
        b.wing(fore_bone, V(s * 1.2, -0.7, 1.0), along, Y, fore_edge, fore, rings=22, steps=30)
        along = V(s * 0.75, 0.66, -0.05).normalized()
        b.wing(hind_bone, V(s * 1.1, 0.2, 0.75), along, (Z.cross(along) * s).normalized(), hind_edge, hind,
               rings=18, steps=26)


def eyeball(b, bone, centre, r, look, iris=EYE_AMBER, white=EYE_WHITE):
    """A wet eye set in a socket carved round it, looking along look: white, an iris, a black pupil."""
    look = look.normalized()
    b.ball(bone, centre + look * r * 0.35, r * 1.18, colour=GUM, kind='cut', blend=r * 0.25)
    b.ellipsoid(bone, centre, X * r, Y * r, Z * r, white, kind='keep', n=20, rings=12)
    b.ellipsoid(bone, centre + look * r * 0.82, X * r * 0.48, Y * r * 0.48, Z * r * 0.48, iris, kind='keep', n=16,
                rings=8)
    b.ellipsoid(bone, centre + look * r * 0.96, X * r * 0.24, Y * r * 0.24, Z * r * 0.24, PUPIL, kind='keep', n=12,
                rings=6)


def clump(b):
    """Moon Bug's skeleton (a dome on six short legs): a heap of fused flesh crawling on six human arms, a face
    pushed out of its front, more eyes and a second mouth opening across it, hands groping out of its top."""
    mass = [(V(0, 0.2, 5.6), 5.6, 7.4, 5.0, FLESH)]
    mass += [(c, r, r * 1.05, r * 0.9, col) for c, r, col in (
        (V(2.8, -2.5, 8.2), 2.6, FLESH), (V(-3.0, -1.0, 8.8), 2.8, FLESH2), (V(0.5, 3.5, 8.9), 3.0, FLESH),
        (V(-2.5, 4.6, 6.2), 2.6, BRUISE), (V(3.6, 3.2, 6.0), 2.5, FLESH2), (V(0, -5.4, 6.2), 2.4, FLESH),
        (V(-4.6, -3.6, 4.6), 2.0, FLESH), (V(4.8, -3.8, 4.2), 2.0, BRUISE))]
    for centre, rx, ry, rz, colour in mass[:None if b.fine else 4]:
        b.ball('spine', centre, rx, ry, rz, colour, fine=True, blend=1.2)

    def surface(x, z, depth=0.0):  # the mass's front at (x, z), seen from -y (and how far into it)
        for k in range(400):
            p = V(x, -12 + k * 0.05, z)
            if any(((p - c).x / rx) ** 2 + ((p - c).y / ry) ** 2 + ((p - c).z / rz) ** 2 < 1 for c, rx, ry, rz, _ in mass):
                return p + Y * depth
        return V(x, 0, z)

    if b.fine:
        for x, z, r in ((2.9, 8.6, 0.5), (-3.2, 9.4, 0.6), (-4.8, 5.0, 0.42), (4.9, 4.6, 0.45), (-0.6, 9.9, 0.38)):
            p = surface(x, z, r * 0.55)
            eyeball(b, 'spine', p, r, V(-x * 0.03, -1, 0.1))
        # a second mouth, across the mass: lips, a deep slot, teeth
        curve = [(-4.3 + 0.4 * i, 7.0 - 0.16 * (i - 5) ** 2 / 4) for i in range(11)]
        b.tube('spine', [surface(x, z, 0.15) for x, z in curve], [0.1] + [0.32] * 9 + [0.1], MOUTH,
               flat=0.55, side=X, kind='cut', blend=0.08)
        for sz in (1, -1):
            b.tube('spine', [surface(x, z + sz * 0.38, -0.02) for x, z in curve], [0.12] + [0.2] * 9 + [0.12], GUM,
                   blend=0.15)  # lips
        for i in range(1, 10):
            x, z = curve[i]
            for sz in (1, -1):
                root = surface(x, z + sz * 0.22, 0.12)
                b.tube('spine', [root, root - Z * sz * 0.32 - Y * 0.05], [0.09, 0.015], TEETH, flat=0.6, side=X, n=8,
                       cap=2, kind='keep')
        for a0, a1 in ((V(-1.5, -6.2, 8.9), V(1.5, -6.0, 9.6)), (V(-5.5, -1.5, 7.8), V(-4.6, 2.2, 9.0)),
                       (V(5.2, -0.5, 7.6), V(4.4, 2.6, 8.8)), (V(-2.0, 2.5, 11.0), V(1.8, 2.8, 11.3))):
            b.tube('spine', [a0, lerp(a0, a1, 0.5) + V(0, 0, 0.3), a1], [0.12, 0.2, 0.12], FLESH2, kind='cut',
                   blend=0.3)  # creases where the lumps meet
    for wrist, reach in ((V(1.6, 1.2, 9.8), V(0.3, 0.35, 1)), (V(-1.9, 2.8, 10.1), V(-0.45, 0.4, 1))):
        if b.fine:  # hands groping out of the top
            b.limb('spine', wrist - reach.normalized() * 2.0, wrist, [(0, 0.5, 0), (0.6, 0.42, 0.05), (1, 0.36, 0)],
                   FLESH)
            b.hand('spine', wrist, reach, -Y, FLESH, palm=(0.55, 0.45, 0.16), fingers=(0.75, 0.85, 0.8, 0.62),
                   fr=0.11, curl=0.7, thumb=0.55)
    # its face, on the Moon Bug's head: a man's, swollen, stretched wide
    face = V(0, -7.0, 4.7)
    spots = b.skull('neck', face, 2.3, FLESH, fwd=V(0, -1, 0.1), nose=1.2, brow=1.0, cheek=1.2, jaw=1.0, ears=0.0,
                    mouth=1.5, mouth_colour=MOUTH, width=1.05, length=0.85)
    R, F, U = spots['frame']
    if b.fine:
        for e in spots['eye']:
            eyeball(b, 'neck', e - F * 0.22, 0.34, F + U * 0.05)
        m = spots['mouth']
        for i in range(7):
            x = (i - 3) * 0.17
            for sz in (1, -1):
                root = m + R * x + U * sz * 0.3 - F * 0.12
                b.tube('neck', [root, root - U * sz * 0.2 + F * 0.03], [0.075, 0.015], TEETH, flat=0.6, side=X, n=8,
                       cap=2, kind='keep')
    for side, s in SIDES:  # six arms to walk on, their hands flat on the floor
        for k in (1, 2, 3):
            up, kn = b.J(f'{side}_upleg{k}'), b.J(f'{side}_leg{k}')
            out = flat_dir(kn - up)
            elbow = kn + Z * 0.3
            b.tube(f'{side}_upleg{k}', [up - out * 1.4, up + out * 0.6 + Z * 1.1, elbow], [0.8, 0.72, 0.58], FLESH)
            b.ball(f'{side}_leg{k}', elbow, 0.58, colour=FLESH)
            wrist = kn + out * 1.6
            wrist.z = 0.6
            b.limb(f'{side}_leg{k}', elbow, wrist, [(0, 0.58, 0), (0.3, 0.6, 0.08), (1, 0.4, 0)], FLESH, bulge=Z * 0.6)
            b.hand(f'{side}_leg{k}', wrist, out, -Z, FLESH, palm=(0.6, 0.5, 0.18), fingers=(0.72, 0.82, 0.77, 0.6),
                   fr=0.12, curl=0.15, thumb=0.55)


def partygoer(b):
    """The Curse Dancer's skeleton (lanky, arched back, dancing): all bright yellow, thin as a rake, a round head with
    a smiley face cut into it (two tall eyes, a wide smile) and a party hat, long fingers."""
    head = V(0.1, 1.0, 15.15)
    b.ball('face', head, 1.6, 1.5, 1.55, PARTY, fine=True)
    b.ball('face', head + V(0, -0.2, -0.7), 1.25, 1.25, 1.0, PARTY, blend=0.5)  # a fuller lower face
    if b.fine:
        front = head.y - 1.5
        for _, sx in SIDES:
            b.ellipsoid('face', V(head.x + sx * 0.55, front + 0.05, 15.65), X * 0.19, Y * 0.2, Z * 0.42, BLACK,
                        kind='cut', blend=0.03)
        def on_face(x, z):  # a point just out of the face's front (the head and its fuller lower half)
            dx, dz = x - head.x, z - (head.z - 0.3)
            return V(x, head.y - 0.12 - math.sqrt(max(1.42 ** 2 - dx * dx - dz * dz, 0.0)) + 0.03, z)

        smile = [on_face(head.x + a * 1.0, 14.4 + a * a * 0.5) for a in (i / 8 - 1 for i in range(17))]
        b.tube('face', smile, [0.06] + [0.1] * 15 + [0.06], BLACK, kind='cut', blend=0.025)
    # the hat, striped, and its pom-pom
    base, tip = V(0.1, 1.25, 16.45), V(0.45, 1.65, 19.1)
    stripes = 5 if b.fine else 1
    for i in range(stripes):
        f0, f1 = i / stripes, (i + 1) / stripes
        b.tube('face', [lerp(base, tip, f0), lerp(base, tip, f1)], [0.95 * (1 - f0) + 0.04, 0.95 * (1 - f1) + 0.04],
               HAT if i % 2 == 0 else HAT2, blend=0.02)
    if b.fine:
        b.ball('face', tip, 0.34, colour=POM, blend=0.05)
        b.trunk('face', [(base - Z * 0.12, 1.0, 1.0, 1.0), (base + Z * 0.06, 0.98, 0.98, 0.98)], HAT2,
                cap=(0.1, 0.1), blend=0.02)  # a rim
    b.tube('neck', [V(0.1, 0.55, 12.4), V(0.1, 0.8, 13.3), V(0.1, 1.0, 14.0)], [0.36, 0.33, 0.34], PARTY)
    # a thin chest, a narrow waist, sharp hips
    b.trunk('spine', [(V(0, -1.2, 7.7), 0.85, 0.6, 0.6), (V(0, -0.9, 8.9), 0.78, 0.55, 0.55),
                      (V(0, -0.5, 10.2), 1.05, 0.8, 0.6), (V(0.05, 0.15, 11.5), 1.25, 0.85, 0.7),
                      (V(0.05, 0.55, 12.35), 1.0, 0.6, 0.55)], PARTY, cap=(0.4, 0.35))
    for side, s in SIDES:
        b.tube('spine', [V(s * 0.3, 0.6, 12.55), V(s * 1.0, 0.65, 12.5), b.J(f'{side}_arm')], [0.38, 0.4, 0.36],
               PARTY, blend=0.3)
    b.trunk('hip', [(V(0, -1.55, 5.9), 0.75, 0.55, 0.62), (V(0, -1.5, 6.7), 1.05, 0.62, 0.7),
                    (V(0, -1.4, 7.6), 0.88, 0.6, 0.62)], PARTY, cap=(0.6, 0.3))
    for side, s in SIDES:
        arm, farm, hand = (b.J(f'{side}_{n}') for n in ('arm', 'farm', 'hand'))
        b.ball(f'{side}_arm', arm, 0.38, colour=PARTY)
        b.limb(f'{side}_arm', arm, farm, [(0, 0.38, 0), (0.35, 0.36, 0.06), (0.85, 0.27, 0), (1, 0.28, 0)], PARTY,
               bulge=-Z * 0.4)
        b.ball(f'{side}_arm', farm, 0.28, colour=PARTY)
        b.limb(f'{side}_farm', farm, hand, [(0, 0.28, 0), (0.25, 0.3, 0.05), (0.85, 0.2, 0), (1, 0.19, 0)], PARTY,
               bulge=V(0, -0.4, 0.3))
        b.hand(f'{side}_hand', hand, hand - farm, V(-s, 0, 0), PARTY, palm=(0.48, 0.36, 0.12),
               fingers=(1.15, 1.35, 1.25, 1.0), fr=0.075, curl=0.35, thumb=0.75, spread=10)
        upleg, leg, foot = (b.J(f'{side}_{n}') for n in ('upleg', 'leg', 'foot'))
        b.ball(f'{side}_upleg', upleg, 0.55, colour=PARTY)
        b.limb(f'{side}_upleg', upleg, leg, [(0, 0.55, 0), (0.3, 0.55, 0.1), (0.85, 0.36, 0), (1, 0.37, 0)], PARTY,
               bulge=-Y * 0.5)
        b.ball(f'{side}_upleg', leg, 0.37, colour=PARTY)  # the knee
        ankle = foot + V(0, -0.1, 0.25)
        b.limb(f'{side}_leg', leg, ankle, [(0, 0.37, 0), (0.25, 0.4, 0.08), (0.75, 0.24, 0), (1, 0.22, 0)], PARTY,
               bulge=Y * 0.6)
        # a long foot, up on its toes
        toe = V(s * 1.05, -2.1, 0.3)
        b.ball(f'{side}_foot', ankle + V(0, 0.15, -0.05), 0.3, 0.32, 0.3, PARTY_DARK)  # the heel
        b.tube(f'{side}_foot', [ankle, lerp(ankle, toe, 0.55) + Z * 0.1, toe], [0.3, 0.3, 0.24], PARTY_DARK,
               flat=0.6, side=X)
        for k in range(3 if b.fine else 0):
            t0 = toe + X * (k - 1) * 0.17
            b.tube(f'{side}_foot', [t0 + Y * 0.2, t0 - Y * 0.35 - Z * 0.05], [0.1, 0.09], PARTY_DARK, blend=0.06)


# monster file: (plan, the texture name its parts draw with)
ENTITIES = {
    'e50a': (faceling, 'e50a01'),
    'e42a': (smiler, 'e42a01'),
    'e07a': (hound, 'e07a01'),
    'e55a': (stilt, 'e55a01'),
    'e06a': (wretch, 'e06a01'),
    'e09a': (deathmoth, 'e09a01'),
    'e57a': (clump, 'e57a01'),
    'e52a': (partygoer, 'e52a01'),
}


def copy_monster(data, mod_data, name):
    """The monster's pack, bundle and sidecar under btw_<name>, its index entries and texture documents."""
    src = os.path.join(data, 'dun', 'monstor')
    out = os.path.join(mod_data, 'dun', 'monstor')
    os.makedirs(out, exist_ok=True)
    new = PREFIX + name
    shutil.copyfile(os.path.join(src, name + '.chr'), os.path.join(out, new + '.chr'))
    shutil.copyfile(os.path.join(src, name + '.gltf.bin'), os.path.join(out, new + '.gltf.bin'))
    shutil.copyfile(os.path.join(src, name + '.game.json'), os.path.join(out, new + '.game.json'))
    with open(os.path.join(src, name + '.gltf'), encoding='utf-8') as f:
        doc = json.load(f)
    for buf in doc.get('buffers', []):
        if buf.get('uri') == name + '.gltf.bin':
            buf['uri'] = new + '.gltf.bin'
    with open(os.path.join(out, new + '.gltf'), 'w', encoding='utf-8') as f:
        json.dump(doc, f, separators=(',', ':'))
    with open(os.path.join(data, 'models.json'), encoding='utf-8') as f:
        index = json.load(f)
    old_key, new_key = f'dun/monstor/{name}.chr/', f'dun/monstor/{new}.chr/'
    added = {}
    for key, entry in index.items():
        if key.startswith(old_key):
            entry = dict(entry)
            if entry.get('bundle') == f'dun/monstor/{name}.gltf':
                entry['bundle'] = f'dun/monstor/{new}.gltf'
            added[new_key + key[len(old_key):]] = entry
    tex = os.path.join(data, 'textures', 'dun', 'monstor')
    tex_out = os.path.join(mod_data, 'textures', 'dun', 'monstor')
    os.makedirs(tex_out, exist_ok=True)
    for f in os.listdir(tex):
        if not f.startswith(name + '-') or not f.endswith('.json'):
            continue
        leaf, old = f[len(name) + 1:-5].rsplit('-', 1)
        member, ext = leaf.rsplit('_', 1)
        if source_tag(f'dun/monstor/{name}.chr/{member}.{ext}') != old:
            continue
        tag = source_tag(f'dun/monstor/{new}.chr/{member}.{ext}')
        with open(os.path.join(tex, f), encoding='utf-8') as s:
            text = s.read()
        with open(os.path.join(tex_out, f'{new}-{leaf}-{tag}.json'), 'w', encoding='utf-8') as d:
            d.write(text.replace(old, tag))
    return added


def source_tag(alias):
    """The engine's Dc1SourceTag: FNV-1a 64 of a texture's source path, which names its baked documents."""
    h = 0xcbf29ce484222325
    for b in alias.encode():
        h = ((h ^ b) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return f'{h:016x}'


def game_name(name):
    """Blender names a repeated name "kao.001"; the game's name is the part before (modelkit.game_name)."""
    return re.sub(r'\.\d{3}$', '', name)


def up_from(bone):
    """The bone a bone hangs from (by name; the bundles keep their bones flat), or None."""
    side, _, base = bone.partition('_') if bone[:2] in ('l_', 'r_') else ('', '', bone)
    pre = side + '_' if side else ''
    if base.startswith('mimi0'):
        k = int(base[-1])
        return f'{pre}mimi0{k - 1}' if k > 1 else 'face'
    if bone.startswith('s_') or base == 'skirt' or bone == 'center_skirt':
        return 'hip'
    chain = {'hand': pre + 'farm', 'farm': pre + 'arm', 'arm': pre + 'sdr', 'sdr': 'spine', 'toe': pre + 'foot',
             'foot': pre + 'leg', 'leg': pre + 'upleg', 'upleg': 'hip', 'face': 'neck', 'neck': 'spine',
             'head': 'spine', 'ago': 'face', 'jaw': 'face', 'tail': 'hip', 'weapon': 'r_hand', 'spine': 'hip'}
    return chain.get(base)


def descendants(ob):
    out, todo = [], [ob]
    while todo:
        o = todo.pop()
        out.append(o)
        todo += list(o.children)
    return out


def bone_of(ob):
    p = ob.parent
    while p is not None and p.type == 'MESH':
        p = p.parent
    return p


def own_mesh(ob):
    if ob.data.users > 1:  # glTF meshes used by several nodes come in shared
        ob.data = ob.data.copy()


def remodel(plan, texture, picture):
    """Every part of the open scene rebuilt: the plan's pieces on each model's carrier parts, specks elsewhere.
    The main model's are sculpted (sculpt), unwrapped and given a baked picture (bake, saved to picture); the shadow
    model's are the coarse pieces as they are. (stats, main model's root, shadow model's root, the main head part,
    the picture)"""
    mat = bpy.data.materials.new(texture)
    roots = [o for o in bpy.context.scene.objects if o.parent is None]
    meshes = {r: [o for o in descendants(r) if o.type == 'MESH'] for r in roots}
    roots = sorted((r for r in roots if meshes[r]), key=lambda r: -len(meshes[r]))
    assert len(roots) == 2, f'expected a model and its shadow model, got {[r.name for r in roots]}'
    main, shadow = roots
    bones = {r: {game_name(o.name): o for o in descendants(r) if o.type == 'EMPTY' and o is not r} for r in roots}
    joints = {k: b.matrix_world.translation.copy() for k, b in bones[main].items()}
    bodies = {main: Body(joints), shadow: Body(joints, coarse=True)}
    for body in bodies.values():
        plan(body)
        for bone, *_ in body.shapes:
            assert bone in bones[main], f'{plan.__name__}: no bone {bone}'
    stats = {}
    for r in roots:
        body = bodies[r]
        carriers = {}
        for ob in sorted(meshes[r], key=lambda o: (bone_of(o) is not o.parent, o.name)):
            carriers.setdefault(game_name(bone_of(ob).name), ob)

        def carrier_of(bone):
            n = bone
            while n is not None and n not in carriers:
                n = up_from(n)
            return n

        pieces = {}  # carrier bone -> [(verts in r's world, faces, colour, kind, size, blend)]
        lost = set()
        for bone, verts, faces, *rest in body.shapes:
            c = carrier_of(bone)
            if c is None:
                lost.add(bone)
                continue
            if r is not main:
                # the main model's rest pose into this one's, through the bone's own frame
                via = bone if bone in bones[r] else c
                move = bones[r][via].matrix_world @ bones[main][via].matrix_world.inverted()
                verts = [move @ p for p in verts]
            pieces.setdefault(c, []).append((verts, faces, *rest))
        built, sources = {}, []  # part -> bmesh in r's world space; the picture's finer copies
        for ob in meshes[r]:
            c = game_name(bone_of(ob).name)
            mine = pieces.get(c) if carriers.get(c) is ob else None
            if mine:
                if r is main:
                    built[ob], fine = sculpt(mine, ob.name)
                    sources.append(fine)
                else:
                    built[ob] = assemble(mine)
        tris = 0
        for ob in meshes[r]:
            own_mesh(ob)
            me = ob.data
            bm = built.get(ob)
            if bm is None:
                # hidden: one speck (a part whose points are the game's would stay the game's)
                bm = bmesh.new()
                layer = bm.loops.layers.float_color.new('Color')
                f = bm.faces.new([bm.verts.new(p) for p in ((0, 0, 0), (0.001, 0, 0), (0, 0.001, 0))])
                for loop in f.loops:
                    loop[layer] = (0, 0, 0, 1)
            else:
                to_local = ob.matrix_world.inverted()
                for v in bm.verts:
                    v.co = to_local @ v.co
                tris += sum(len(f.verts) - 2 for f in bm.faces)
            me.clear_geometry()
            bm.to_mesh(me)
            bm.free()
            me.color_attributes.active_color_name = 'Color'
            me.uv_layers.new(name='UVMap')  # every part has one (the picture's atlas on the main model's, below)
            me.materials.clear()
            me.materials.append(mat)
        stats[r.name] = {'carriers': len(pieces), 'triangles': tris, 'lost': sorted(lost)}
        if r is main:
            head = next((carriers[c] for c in map(carrier_of, ('face', 'head')) if carriers.get(c) in built), None)
            image = bake(list(built), sources, picture)
            for fine in sources:
                fine.free()
    return stats, main, shadow, head, image


def piece_mesh(bm, verts, faces):
    """A piece's points and faces added to bm, facing out, smooth; its new faces."""
    bv = [bm.verts.new(p) for p in verts]
    new = []
    for fi in faces:
        try:
            new.append(bm.faces.new([bv[i] for i in fi]))
        except ValueError:  # a face repeated (a pole on a ring of one point)
            pass
    bmesh.ops.recalc_face_normals(bm, faces=new)
    for f in new:
        f.smooth = True
    return new


def assemble(pieces):
    """The pieces as they are (the coarse shadow model), each in its colour with light from above."""
    bm = bmesh.new()
    layer = bm.loops.layers.float_color.new('Color')
    for verts, faces, colour, *_ in pieces:
        new = piece_mesh(bm, verts, faces)
        bm.normal_update()
        for f in new:
            for loop in f.loops:
                rgb = colour(loop.vert.co) if callable(colour) else colour
                loop[layer] = (*rgb, 1.0)
    return bm


class Solid:
    """A closed piece as a signed distance (outside positive), for the sculpt's smooth joins and its colours."""

    def __init__(self, verts, faces, colour, kind, size, blend):
        bm = bmesh.new()
        piece_mesh(bm, verts, faces)
        bm.normal_update()
        self.tree = BVHTree.FromBMesh(bm)
        bm.free()
        self.colour, self.kind, self.size, self.blend = colour, kind, size, blend
        self.lo = Vector([min(p[i] for p in verts) for i in range(3)])
        self.hi = Vector([max(p[i] for p in verts) for i in range(3)])

    def near(self, p, margin):
        return all(self.lo[i] - margin <= p[i] <= self.hi[i] + margin for i in range(3))

    def distance(self, p):
        """(signed distance, its gradient, the nearest surface point)"""
        loc, nrm, _, dist = self.tree.find_nearest(p)
        v = p - loc
        sign = 1.0 if v.dot(nrm) >= 0 else -1.0
        g = v * (sign / dist) if dist > 1e-6 else nrm
        return dist * sign, g, loc

    def paint(self, p):
        return self.colour(p) if callable(self.colour) else self.colour


def smin(a, ga, b, gb, k):
    """The smooth minimum of two distances and its gradient (k: how wide the joint is)."""
    h = max(k - abs(a - b), 0.0) / k
    w = h / 2 if a <= b else 1 - h / 2  # b's share
    return min(a, b) - h * h * k / 4, ga * (1 - w) + gb * w


def field(p, solids, margin):
    """The sculpt's surface as a distance at p: the fused pieces melted together, the cuts carved out with rounded
    rims. (distance, gradient) or None away from all of them."""
    fused, cuts = [], []
    for s in solids:
        if s.near(p, margin):
            d, g, _ = s.distance(p)
            (cuts if s.kind == 'cut' else fused).append((d, g, s.blend))
    if not fused:
        return None
    fused.sort(key=lambda e: e[0])
    d, g, k0 = fused[0]
    for d2, g2, k2 in fused[1:]:
        d, g = smin(d, g, d2, g2, min(k0, k2))
    for dc, gc, kc in cuts:  # max(d, -dc), smoothly
        nd, ng = smin(-d, -g, dc, gc, kc)
        d, g = -nd, -ng
    return d, g


def sculpt(pieces, name):
    """One part's pieces as a finished surface: the fused ones melted into one skin (voxel remesh, then every point
    moved onto their smooth union, so joins are rounded like flesh), the cuts carved out of it; kept pieces join as
    they are. Returns two bmeshes in world space: the game's (thinned to a budget, white) and the picture's source
    (finer, each point coloured like the pieces it lies on, linear, its surface in the 'surf' layer)."""
    fused = [p for p in pieces if p[3] == 'fuse']
    cuts = [p for p in pieces if p[3] == 'cut']
    kept = [p for p in pieces if p[3] == 'keep']
    bm, mid = bmesh.new(), bmesh.new()
    if fused:
        solids = [Solid(*p) for p in fused + cuts]
        voxel = min(max(min(p[4] for p in fused) * 0.3, 0.018), 0.07)
        lo = Vector([min(s.lo[i] for s in solids) for i in range(3)])
        hi = Vector([max(s.hi[i] for s in solids) for i in range(3)])
        span = hi - lo
        while span.x * span.y * span.z / voxel ** 3 > 6e7:
            voxel *= 1.25
        objs = []

        def obj(name_, piece_list):
            pb = bmesh.new()
            for verts, faces, *_ in piece_list:
                piece_mesh(pb, verts, faces)
            me = bpy.data.meshes.new(name_)
            pb.to_mesh(me)
            pb.free()
            o = bpy.data.objects.new(name_, me)
            bpy.context.scene.collection.objects.link(o)
            objs.append(o)
            return o

        skin = obj('sculpt', fused)
        mod = skin.modifiers.new('fuse', 'REMESH')
        mod.mode, mod.voxel_size, mod.adaptivity = 'VOXEL', voxel, 0.0
        if cuts:
            cutter = obj('cutter', cuts)
            mod = skin.modifiers.new('carve', 'BOOLEAN')
            mod.operation, mod.solver, mod.object = 'DIFFERENCE', 'EXACT', cutter
            mod.use_self = True  # the cuts overlap each other
            mod = skin.modifiers.new('even', 'REMESH')
            mod.mode, mod.voxel_size, mod.adaptivity = 'VOXEL', voxel, 0.0
        dg = bpy.context.evaluated_depsgraph_get()
        sb = bmesh.new()
        sb.from_object(skin, dg)
        # every point onto the smooth union (a few Newton steps along the field's gradient)
        margin = max(s.blend for s in solids) + voxel * 2
        for _ in range(3):
            for v in sb.verts:
                f = field(v.co, solids, margin)
                if f is None:
                    continue
                d, g = f
                gl = g.length_squared
                if gl < 0.09:
                    continue
                step = g * (d / gl)
                if step.length > voxel * 4:
                    step *= voxel * 4 / step.length
                v.co -= step
            bmesh.ops.smooth_vert(sb, verts=sb.verts, factor=0.25, use_axis_x=True, use_axis_y=True,
                                  use_axis_z=True)
        # thinned twice by its area: for the game (finer for a small part, a head, a hand, and where a hollow is
        # lined in its own colour, so its rim keeps its shape) and, much finer, for the picture
        area = sum(f.calc_area() for f in sb.faces)
        lined = any(not callable(c[2]) and c[2] not in [f_[2] for f_ in fused] for c in cuts)
        budget = min(max(area * (90 if area < 25 else 55) * (1.5 if lined else 1), 500), 10000)
        me = bpy.data.meshes.new('fused')
        sb.to_mesh(me)
        sb.free()
        faces = max(len(me.polygons) * 2, 1)
        thin = bpy.data.objects.new('fused', me)
        bpy.context.scene.collection.objects.link(thin)
        objs.append(thin)
        mod = thin.modifiers.new('thin', 'DECIMATE')
        mod.decimate_type = 'COLLAPSE'
        mod.ratio = min(1.0, min(area * 500, 120000) / faces)
        mid.from_object(thin, bpy.context.evaluated_depsgraph_get())
        mod.ratio = min(1.0, budget / faces)
        bm.from_object(thin, bpy.context.evaluated_depsgraph_get())
        for f in bm.faces:
            f.smooth = True
        # the picture's colours: each point's pieces', weighed by how near it is to each (so a seam is soft), and
        # the surface of the nearest
        layer = mid.loops.layers.float_color.get('Color') or mid.loops.layers.float_color.new('Color')
        surf = mid.verts.layers.int.new('surf')
        for v in mid.verts:
            near, inside = [], 1.0
            for s in solids:
                if s.near(v.co, 0.3):
                    d, _, loc = s.distance(v.co)
                    near.append((abs(d), s, loc))
                    if s.kind != 'cut':
                        inside = min(inside, d)
            if inside < -0.015:  # in a hollow carved into the fused pieces: the cuts' colour lines it
                near = [e for e in near if e[1].kind == 'cut'] or near
            if not near:
                near = [(0.0, solids[0], v.co)]
            best = min(near, key=lambda e: e[0])
            tot, acc = 0.0, Vector((0, 0, 0))
            for d, s, loc in near:  # pieces melted widely together (a heap of flesh) blend their colours as widely
                w = math.exp(-(d - best[0]) / max(0.012, min(s.blend, best[1].blend) * 0.3))
                if w > 1e-3:
                    acc += Vector(s.paint(loc)) * w
                    tot += w
            rgb = linear(acc / tot)
            v[surf] = SURFACES.index(surface_of(best[1].colour))
            for loop in v.link_loops:
                loop[layer] = (*rgb, 1.0)
        for o in objs:
            me = o.data
            bpy.data.objects.remove(o)
            bpy.data.meshes.remove(me)
    layer = mid.loops.layers.float_color.get('Color') or mid.loops.layers.float_color.new('Color')
    surf = mid.verts.layers.int.get('surf') or mid.verts.layers.int.new('surf')
    for verts, faces, colour, *_ in kept:
        piece_mesh(bm, verts, faces)
        for f in piece_mesh(mid, verts, faces):
            for loop in f.loops:
                loop[layer] = (*linear(colour(loop.vert.co) if callable(colour) else colour), 1.0)
                loop.vert[surf] = SURFACES.index(surface_of(colour))
    for f in mid.faces:  # each face's material: the surface most of its points are on
        kinds = [v[surf] for v in f.verts]
        f.material_index = max(set(kinds), key=kinds.count)
        f.smooth = True
    white = bm.loops.layers.float_color.get('Color') or bm.loops.layers.float_color.new('Color')
    for f in bm.faces:
        for loop in f.loops:
            loop[white] = (1.0, 1.0, 1.0, 1.0)
    bm.normal_update()
    mid.normal_update()
    if fused and len(bm.faces) < 100:
        raise SystemExit(f'btw entities: the sculpt of {name} came out empty ({len(bm.faces)} faces)')
    print(f'  sculpted {name}: {len(fused)} fused, {len(cuts)} cut, {len(kept)} kept -> '
          f'{sum(len(f.verts) - 2 for f in bm.faces)} triangles ({sum(len(f.verts) - 2 for f in mid.faces)} for the picture)')
    return bm, mid


SURFACES = ('skin', 'cloth', 'silk', 'hair', 'leather', 'rust', 'fur', 'porcelain', 'rubber', 'paper', 'teeth', 'wet',
            'dark', 'eye', 'wing')


def surface_of(colour):
    return getattr(colour, 'surface', 'skin')


def linear(rgb):
    """A colour as the game shows it, in Blender's linear light (so the baked picture comes out the same)."""
    return tuple(max(c, 0.0) ** 2.2 for c in rgb)


def surface_material(kind):
    """A Cycles material for one surface: its points' colours, varied and given texture (pores, weave, strands,
    pitting, fur, crazing) from noise in world space, the same height field bumping its shading."""
    m = bpy.data.materials.new('surface_' + kind)
    m.use_nodes = True
    nt = m.node_tree
    N, L = nt.nodes, nt.links
    N.clear()
    out = N.new('ShaderNodeOutputMaterial')
    bsdf = N.new('ShaderNodeBsdfDiffuse')
    L.new(bsdf.outputs[0], out.inputs['Surface'])
    base = N.new('ShaderNodeVertexColor')
    base.layer_name = 'Color'
    co = N.new('ShaderNodeTexCoord').outputs['Object']

    def stretched(scale):
        mp = N.new('ShaderNodeMapping')
        mp.inputs['Scale'].default_value = scale
        L.new(co, mp.inputs['Vector'])
        return mp.outputs['Vector']

    def noise(scale, detail=4.0, rough=0.55, stretch=None, distort=0.0):
        t = N.new('ShaderNodeTexNoise')
        t.inputs['Scale'].default_value = scale
        t.inputs['Detail'].default_value = detail
        t.inputs['Roughness'].default_value = rough
        t.inputs['Distortion'].default_value = distort
        L.new(stretched(stretch) if stretch else co, t.inputs['Vector'])
        return t.outputs['Fac']

    def voronoi(scale, feature='F1', out='Distance'):
        t = N.new('ShaderNodeTexVoronoi')
        t.feature = feature
        t.inputs['Scale'].default_value = scale
        L.new(co, t.inputs['Vector'])
        return t.outputs[out]

    def wave(scale, direction, distort=2.0):
        t = N.new('ShaderNodeTexWave')
        t.wave_type, t.bands_direction = 'BANDS', direction
        t.inputs['Scale'].default_value = scale
        t.inputs['Distortion'].default_value = distort
        t.inputs['Detail'].default_value = 1.0
        L.new(co, t.inputs['Vector'])
        return t.outputs['Fac']

    def remap(fac, lo, hi, a=0.0, b=1.0):
        r = N.new('ShaderNodeMapRange')
        L.new(fac, r.inputs['Value'])
        r.inputs['From Min'].default_value, r.inputs['From Max'].default_value = a, b
        r.inputs['To Min'].default_value, r.inputs['To Max'].default_value = lo, hi
        return r.outputs['Result']

    def maths(op, x, y):
        n = N.new('ShaderNodeMath')
        n.operation = op
        for i, v in enumerate((x, y)):
            if isinstance(v, (int, float)):
                n.inputs[i].default_value = v
            else:
                L.new(v, n.inputs[i])
        return n.outputs[0]

    colour = base.outputs['Color']

    def shade(fac):  # the colour, scaled by fac
        n = N.new('ShaderNodeVectorMath')
        n.operation = 'SCALE'
        L.new(colour, n.inputs[0])
        L.new(fac, n.inputs['Scale'])
        return n.outputs[0]

    def tint(rgb, fac):  # the colour pulled towards itself times rgb, by fac
        mul = N.new('ShaderNodeVectorMath')
        mul.operation = 'MULTIPLY'
        L.new(colour, mul.inputs[0])
        mul.inputs[1].default_value = rgb
        mix = N.new('ShaderNodeMix')
        mix.data_type = 'VECTOR'
        L.new(fac, mix.inputs['Factor'])
        L.new(colour, mix.inputs[4])
        L.new(mul.outputs[0], mix.inputs[5])
        return mix.outputs[1]

    normal = None

    def bump(height, strength, distance):
        nonlocal normal
        b_ = N.new('ShaderNodeBump')
        b_.inputs['Strength'].default_value = strength
        b_.inputs['Distance'].default_value = distance
        L.new(height, b_.inputs['Height'])
        if normal is not None:
            L.new(normal, b_.inputs['Normal'])
        normal = b_.outputs['Normal']

    if kind == 'skin':
        colour = tint((1.08, 0.86, 0.84), remap(noise(1.3, 3), 0.0, 0.6, 0.35, 0.75))  # blotches, redder
        colour = shade(remap(noise(4.0, 6), 0.84, 1.1, 0.3, 0.7))
        colour = shade(remap(voronoi(70.0), 0.9, 1.0, 0.0, 0.5))  # pores
        bump(voronoi(70.0), 0.25, 0.006)
        bump(noise(9.0, 8, 0.6), 0.3, 0.03)  # lines and lumps
    elif kind in ('cloth', 'silk'):
        weave = maths('MULTIPLY', wave(90.0, 'X', 0.5), wave(90.0, 'Z', 0.5))
        colour = shade(remap(noise(2.5, 5), 0.8, 1.08, 0.3, 0.7))
        colour = shade(remap(noise(0.7, 3), 0.75, 1.0, 0.35, 0.6))  # grime
        colour = shade(remap(weave, 0.86, 1.0))
        bump(weave, 0.18 if kind == 'cloth' else 0.06, 0.008)
        bump(noise(3.5, 6, 0.5, distort=0.6), 0.35, 0.07)  # creases
    elif kind == 'hair':
        strands = noise(30.0, 8, 0.6, stretch=(1.0, 1.0, 0.06))
        colour = shade(remap(strands, 0.55, 1.6, 0.3, 0.7))
        bump(strands, 0.6, 0.03)
    elif kind == 'leather':
        colour = shade(remap(noise(5.0, 6), 0.75, 1.25, 0.3, 0.7))
        bump(noise(40.0, 4), 0.2, 0.01)
        bump(noise(6.0, 3), 0.3, 0.03)
    elif kind == 'rust':
        pits = voronoi(14.0)
        colour = tint((0.7, 0.62, 0.55), remap(noise(3.0, 6), 0.0, 1.0, 0.4, 0.7))
        colour = shade(remap(noise(9.0, 8), 0.55, 1.25, 0.3, 0.7))
        bump(pits, 0.4, 0.02)
        bump(noise(25.0, 6), 0.3, 0.01)
    elif kind in ('fur', 'wing'):
        hairs = noise(90.0, 3, 0.5, stretch=(1.0, 1.0, 0.4))
        colour = shade(remap(hairs, 0.78, 1.15, 0.3, 0.7))
        colour = shade(remap(noise(3.0, 4), 0.85, 1.08, 0.3, 0.7))
        bump(hairs, 0.45 if kind == 'fur' else 0.15, 0.01)
    elif kind == 'porcelain':
        cracks = voronoi(3.0, 'DISTANCE_TO_EDGE')
        colour = shade(remap(cracks, 0.55, 1.0, 0.0, 0.025))
        colour = shade(remap(noise(1.5, 5), 0.86, 1.0, 0.35, 0.7))  # grime
        bump(maths('MINIMUM', cracks, 0.03), 0.4, 0.01)
    elif kind == 'rubber':
        colour = shade(remap(noise(1.6, 4), 0.86, 1.02, 0.35, 0.7))  # smudges
        colour = shade(remap(noise(12.0, 4), 0.95, 1.02, 0.3, 0.7))
        bump(noise(18.0, 3), 0.06, 0.01)
    elif kind == 'paper':
        colour = shade(remap(noise(35.0, 6), 0.9, 1.04, 0.3, 0.7))
        bump(noise(35.0, 6), 0.1, 0.005)
    elif kind == 'teeth':
        colour = tint((0.95, 0.85, 0.62), remap(noise(6.0, 4), 0.0, 0.8, 0.3, 0.7))  # stained
        bump(noise(20.0, 4), 0.1, 0.005)
    elif kind == 'wet':
        colour = shade(remap(noise(8.0, 6), 0.75, 1.2, 0.3, 0.7))
        bump(noise(14.0, 6), 0.35, 0.015)
    L.new(colour, bsdf.inputs['Color'])
    if normal is not None:
        L.new(normal, bsdf.inputs['Normal'])
    return m


def bake(parts, sources, path, size=2048):
    """The main model's picture: its parts unwrapped together into one atlas, then the light on the finer sources
    (all of them, so the parts shade each other) baked onto them in Cycles: a sky brighter above than below, a soft
    sun overhead, each surface's own material. Saved to path."""
    sc = bpy.context.scene
    vl = bpy.context.view_layer
    bpy.ops.object.select_all(action='DESELECT')
    for o in parts:
        o.select_set(True)
    vl.objects.active = parts[0]
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.smart_project(angle_limit=math.radians(66), island_margin=0.003, area_weight=0.0, scale_to_bounds=False)
    bpy.ops.uv.pack_islands(rotate=True, margin=0.003)
    bpy.ops.object.mode_set(mode='OBJECT')
    # the target: the parts together in world space; the source: the finer copies, one material a surface
    tb = bmesh.new()
    for o in parts:
        me = o.data.copy()
        me.transform(o.matrix_world)
        tb.from_mesh(me)
        bpy.data.meshes.remove(me)
    target = bpy.data.objects.new('bake_target', bpy.data.meshes.new('bake_target'))
    tb.to_mesh(target.data)
    tb.free()
    image = bpy.data.images.new('picture', size, size, alpha=False)
    pm = bpy.data.materials.new('bake_target')
    pm.use_nodes = True
    node = pm.node_tree.nodes.new('ShaderNodeTexImage')
    node.image = image
    pm.node_tree.nodes.active = node
    target.data.materials.append(pm)
    sb = bmesh.new()
    for src in sources:
        layer = src.loops.layers.float_color['Color']
        surf = src.verts.layers.int['surf']
        index = {}
        dl = sb.loops.layers.float_color.get('Color') or sb.loops.layers.float_color.new('Color')
        for v in src.verts:
            index[v] = sb.verts.new(v.co)
        for f in src.faces:
            try:
                nf = sb.faces.new([index[v] for v in f.verts])
            except ValueError:
                continue
            nf.material_index, nf.smooth = f.material_index, True
            for a_, b_ in zip(f.loops, nf.loops):
                b_[dl] = a_[layer]
        del surf
    source = bpy.data.objects.new('bake_source', bpy.data.meshes.new('bake_source'))
    sb.to_mesh(source.data)
    sb.free()
    for kind in SURFACES:
        source.data.materials.append(surface_material(kind))
    hidden = [o for o in sc.objects if not o.hide_render]
    for o in hidden:
        o.hide_render = True
    for o in (target, source):
        sc.collection.objects.link(o)
    for flag in ('visible_camera', 'visible_diffuse', 'visible_glossy', 'visible_transmission', 'visible_shadow',
                 'visible_volume_scatter'):
        setattr(target, flag, False)  # it sits on the source: it must not shade it
    sky = bpy.data.worlds.new('sky')
    sky.use_nodes = True
    wn = sky.node_tree.nodes
    direction = wn.new('ShaderNodeTexCoord')
    split = wn.new('ShaderNodeSeparateXYZ')
    sky.node_tree.links.new(direction.outputs['Generated'], split.inputs[0])
    ramp = wn.new('ShaderNodeValToRGB')
    sky.node_tree.links.new(split.outputs['Z'], ramp.inputs['Fac'])
    ramp.color_ramp.elements[0].position, ramp.color_ramp.elements[0].color = 0.0, (0.2, 0.19, 0.17, 1)
    ramp.color_ramp.elements[1].position, ramp.color_ramp.elements[1].color = 1.0, (1.0, 0.98, 0.94, 1)
    mid_ = ramp.color_ramp.elements.new(0.5)
    mid_.color = (0.62, 0.61, 0.58, 1)
    sky.node_tree.links.new(ramp.outputs['Color'], wn['Background'].inputs['Color'])
    wn['Background'].inputs['Strength'].default_value = 1.0
    sc.world = sky
    sun = bpy.data.objects.new('sun', bpy.data.lights.new('sun', 'SUN'))
    sun.data.energy, sun.data.angle = 1.1, math.radians(40)
    sc.collection.objects.link(sun)
    sc.render.engine = 'CYCLES'
    prefs = bpy.context.preferences.addons['cycles'].preferences
    for kind in ('OPTIX', 'CUDA'):
        try:
            prefs.compute_device_type = kind
            prefs.get_devices()
            if any(d.type == kind for d in prefs.devices):
                for d in prefs.devices:
                    d.use = d.type == kind
                sc.cycles.device = 'GPU'
                break
        except TypeError:
            continue
    sc.cycles.samples = 256
    bpy.ops.object.select_all(action='DESELECT')
    source.select_set(True)
    target.select_set(True)
    vl.objects.active = target
    bpy.ops.object.bake(type='DIFFUSE', pass_filter={'DIRECT', 'INDIRECT', 'COLOR'}, use_selected_to_active=True,
                        cage_extrusion=0.08, max_ray_distance=0.4, margin=12, use_clear=True)
    image.filepath_raw = path
    image.file_format = 'PNG'
    os.makedirs(os.path.dirname(path), exist_ok=True)
    image.save()
    for o in hidden:
        o.hide_render = False
    for o in (target, source, sun):
        data = o.data
        bpy.data.objects.remove(o)
        if isinstance(data, bpy.types.Mesh):
            bpy.data.meshes.remove(data)
    return image


def preview(path, objs, view='front', size=420):
    """A render of objs alone (the rest hidden), as the game shows them (picture times point colour, no light by
    default): from the front three-quarter, the side, behind, or the face."""
    sc = bpy.context.scene
    keep = set(objs)
    for o in sc.objects:
        o.hide_render = o.type == 'MESH' and o not in keep
    # the importer leaves the shadow model's collection out of the view layer: in for the render only
    layers = [lc for lc in bpy.context.view_layer.layer_collection.children if lc.exclude]
    for lc in layers:
        lc.exclude = False
    pts = [o.matrix_world @ Vector(c) for o in objs if o.type == 'MESH' and len(o.data.vertices) > 3
           for c in o.bound_box]
    lo = Vector([min(p[i] for p in pts) for i in range(3)])
    hi = Vector([max(p[i] for p in pts) for i in range(3)])
    span = max(hi - lo) * 1.15
    cam = bpy.data.cameras.new('preview')
    cam.type = 'ORTHO'
    cam.ortho_scale = span
    co = bpy.data.objects.new('preview', cam)
    sc.collection.objects.link(co)
    mid = (lo + hi) / 2
    way = {'front': V(0.45, -1.5, 0.2), 'side': V(1.5, 0.0, 0.1), 'back': V(-0.5, 1.5, 0.3), 'face': V(0.15, -1.5, -0.1)}[view]
    co.location = mid + way.normalized() * span * 3
    co.rotation_euler = (mid - co.location).to_track_quat('-Z', 'Y').to_euler()
    sc.camera = co
    sc.render.engine = 'BLENDER_WORKBENCH'
    sc.display.shading.color_type = os.environ.get('BTW_COLOUR', 'TEXTURE')
    sc.display.shading.light = os.environ.get('BTW_LIGHT', 'FLAT')
    sc.render.film_transparent = False
    sc.view_settings.view_transform = 'Standard'
    sc.world = sc.world or bpy.data.worlds.new('w')
    sc.render.resolution_x = sc.render.resolution_y = size
    sc.render.filepath = path
    bpy.ops.render.render(write_still=True)
    bpy.data.objects.remove(co)
    for lc in layers:
        lc.exclude = True
    for o in sc.objects:
        o.hide_render = False


def main():
    args = sys.argv[sys.argv.index('--') + 1:]
    data, mod_dir = args[0], args[1]
    mod_data = os.path.join(mod_dir, 'data')
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(mod_dir))), 'ModManager'))
    import modelkit
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from glb import shading_first

    out_preview = os.environ.get('BTW_PREVIEW')
    index = {}
    temp = os.path.join(bpy.app.tempdir or os.path.dirname(os.path.abspath(__file__)), 'btw_entity.glb')
    only = os.environ.get('BTW_ENTITY')  # a scratch run of one
    for name, (plan, texture) in ENTITIES.items():
        if only and name != only:
            continue
        index.update(copy_monster(data, mod_data, name))
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.import_scene.gltf(filepath=os.path.join(mod_data, 'dun', 'monstor', PREFIX + name + '.gltf'))
        bpy.context.view_layer.update()
        picture = os.path.join(mod_data, 'textures', 'backrooms', f'{PREFIX}{name}.png')
        stats, main_root, shadow_root, head, image = remodel(plan, texture, picture)
        for root, st in stats.items():
            print(f'btw entity {name} ({plan.__name__}) {root}: {st}')
            if st['lost']:
                raise SystemExit(f'btw entity {name}: pieces with no part to carry them on {root}: {st["lost"]}')
        if out_preview:
            body = [o for o in descendants(main_root) if o.type == 'MESH']
            mat = body[0].data.materials[0]  # the picture on it for the previews only (the game finds it by name)
            mat.use_nodes = True
            shown = mat.node_tree.nodes.new('ShaderNodeTexImage')
            shown.image = image
            mat.node_tree.nodes.active = shown
            for view in ('front', 'side', 'back'):
                preview(os.path.join(out_preview, f'{name}_{view}.png'), body, view)
            preview(os.path.join(out_preview, f'{name}_shadow.png'),
                    [o for o in descendants(shadow_root) if o.type == 'MESH'], 'front')
            if head is not None:
                preview(os.path.join(out_preview, f'{name}_head.png'), [head], 'face')
            mat.node_tree.nodes.remove(shown)
        bpy.ops.export_scene.gltf(filepath=temp, export_format='GLB', export_yup=True, export_apply=False,
                                  export_texcoords=True, export_normals=True, export_materials='EXPORT',
                                  export_vertex_color='ACTIVE', export_image_format='NONE', export_animations=False,
                                  export_skins=False, export_morph=False, export_extras=False)
        shading_first(temp)
        modelkit.install(mod_data, mod_dir, f'dun/monstor/{PREFIX}{name}.gltf', temp)
    with open(os.path.join(mod_data, 'btw_entities.models.json'), 'w', encoding='utf-8') as f:
        json.dump(index, f, indent=1, sort_keys=True)
    print(f'btw entities: {len(ENTITIES)} monster(s), {len(index)} index entries')


main()
