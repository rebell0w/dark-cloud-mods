"""Soft painted shading for the Companions of Terra models, baked into their texture sheets: ambient occlusion (the
creases under the chin, between the legs, where the ears meet the head and the tail the rump go darker), a lighter
belly and a little darkening towards the paws, the way the game's own characters have their shading painted in.

Used by the derive_*.py scripts just before they save their sheets:
    import fur_shade
    fur_shade.bake(P, N, TRI, MAT, UV, [mat_names[m] for m in ...], image_of, pngs, skip={'c04cat05'})
"""
import numpy as np


def _weld(P):
    key = np.round(P / 1e-3).astype(np.int64)
    _, weld = np.unique(key, axis=0, return_inverse=True)
    return weld.reshape(-1)


def _hits(origins, dirs, a, e1, e2, reach):
    """For each ray, the nearest hit distance in (0, reach], or inf (Moller-Trumbore over every triangle)."""
    pvec = np.cross(dirs[:, None, :], e2[None])                    # rays x tris x 3
    det = np.einsum('rtk,tk->rt', pvec, e1)
    ok = np.abs(det) > 1e-9
    inv = np.where(ok, 1.0 / np.where(ok, det, 1.0), 0.0)
    tvec = origins[:, None, :] - a[None]
    u = np.einsum('rtk,rtk->rt', tvec, pvec) * inv
    qvec = np.cross(tvec, e1[None])
    v = np.einsum('rk,rtk->rt', dirs, qvec) * inv
    t = np.einsum('rtk,tk->rt', qvec, e2) * inv
    hit = ok & (u >= 0) & (v >= 0) & (u + v <= 1) & (t > 1e-4) & (t <= reach)
    return np.where(hit, t, np.inf).min(1)


def occlusion(P, N, TRI, rays=40, reach=None, seed=7):
    """Per point, how open it is to the sky round it (1 open, lower in a crease), welded so seams agree."""
    weld = _weld(P)
    count = weld.max() + 1
    wp = np.zeros((count, 3))
    wn = np.zeros((count, 3))
    np.add.at(wp, weld, P)
    np.add.at(wn, weld, N)
    wp /= np.bincount(weld, minlength=count)[:, None]
    wn /= np.maximum(np.linalg.norm(wn, axis=1, keepdims=True), 1e-9)
    size = float(np.linalg.norm(P.max(0) - P.min(0)))
    reach = reach or size * 0.22
    a, b, c = P[TRI[:, 0]], P[TRI[:, 1]], P[TRI[:, 2]]
    e1, e2 = b - a, c - a
    rng = np.random.default_rng(seed)
    # cosine-weighted directions round +z, turned onto each normal
    r1, r2 = rng.random(rays), rng.random(rays)
    local = np.stack([np.sqrt(r1) * np.cos(2 * np.pi * r2), np.sqrt(r1) * np.sin(2 * np.pi * r2), np.sqrt(1 - r1)], 1)
    open_ = np.zeros(count)
    for i in range(count):
        n = wn[i]
        t = np.cross(n, [0, 1, 0] if abs(n[1]) < 0.9 else [1, 0, 0])
        t /= np.linalg.norm(t)
        bt = np.cross(n, t)
        dirs = local[:, :1] * t + local[:, 1:2] * bt + local[:, 2:] * n
        origin = np.repeat((wp[i] + n * size * 0.004)[None], rays, 0)
        d = _hits(origin, dirs, a, e1, e2, reach)
        # a near wall shades more than a far one
        open_[i] = np.mean(np.where(np.isinf(d), 1.0, np.clip(d / reach, 0, 1) ** 0.7))
    return open_[weld]


def bake(P, N, TRI, MAT, UV, mat_names, image_of, pngs, skip=(), strength=1.0, belly=0.12, feet=0.14, rays=96):
    """Multiplies each sheet's colour by the shading of the triangles that use it (alpha untouched)."""
    ao = occlusion(P, N, TRI, rays)
    lo, hi = P[:, 1].min(), P[:, 1].max()
    h = (P[:, 1] - lo) / max(hi - lo, 1e-6)
    up = np.clip(N[:, 1] * 0.5 + 0.5, 0, 1)
    shade = (0.42 + 0.58 * ao) ** strength
    shade *= 1 - belly + belly * (0.35 + 0.65 * up)          # undersides a touch deeper (the game's light is from above)
    shade *= 1 - feet * np.clip(1 - h / 0.28, 0, 1) ** 2      # towards the paws
    shade = np.clip(shade, 0.35, 1.0)

    for k, soft in _raster(TRI, MAT, UV, mat_names, image_of, pngs, shade, skip, np.maximum).items():
        pngs[k][..., :3] *= soft[..., None]
    return ao


def _raster(TRI, MAT, UV, mat_names, image_of, pngs, value_of, skip=(), reduce=np.maximum, empty=1.0):
    """A per-point value drawn into the texels of each sheet its triangles use (reduce: where several triangles
    share texels, np.maximum keeps the largest, np.add their mean), softened and spread past the islands' edges
    so filtering never pulls in undrawn texels. Sheet index -> field (`empty` where nothing was drawn)."""
    sums = {k: np.zeros(p.shape[:2]) for k, p in enumerate(pngs)}
    cover = {k: np.zeros(p.shape[:2]) for k, p in enumerate(pngs)}
    for tri, m in zip(TRI, MAT):
        name = mat_names[m]
        if name in skip or name not in image_of:
            continue
        k = image_of[name]
        H, W = pngs[k].shape[:2]
        uv = UV[tri] * [W, H] - 0.5
        x0, y0 = np.floor(uv.min(0)).astype(int)
        x1, y1 = np.ceil(uv.max(0)).astype(int)
        ys, xs = np.mgrid[y0 - 1:y1 + 2, x0 - 1:x1 + 2]
        (ax, ay), (bx, by), (cx, cy) = uv
        den = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
        if abs(den) < 1e-12:
            continue
        w0 = ((by - cy) * (xs - cx) + (cx - bx) * (ys - cy)) / den
        w1 = ((cy - ay) * (xs - cx) + (ax - cx) * (ys - cy)) / den
        w2 = 1 - w0 - w1
        inside = (w0 >= -0.02) & (w1 >= -0.02) & (w2 >= -0.02)
        value = w0 * value_of[tri[0]] + w1 * value_of[tri[1]] + w2 * value_of[tri[2]]
        yy, xx = ys[inside] % H, xs[inside] % W
        reduce.at(sums[k], (yy, xx), value[inside])
        np.add.at(cover[k], (yy, xx), 1)

    def blur(x, r):
        g = np.exp(-0.5 * (np.arange(-3 * int(np.ceil(r)), 3 * int(np.ceil(r)) + 1) / r) ** 2)
        g /= g.sum()
        out = sum(w * np.roll(x, s - len(g) // 2, 0) for s, w in enumerate(g))
        return sum(w * np.roll(out, s - len(g) // 2, 1) for s, w in enumerate(g))
    fields = {}
    for k in sums:
        if not cover[k].any():
            continue
        m = (cover[k] > 0).astype(np.float64)
        f = np.where(m > 0, sums[k] / (np.maximum(cover[k], 1) if reduce is np.add else 1), 0)
        fb, mb = blur(f * m, 1.8), blur(m, 1.8)
        soft = np.where(mb > 1e-3, fb / np.maximum(mb, 1e-3), empty)
        for _ in range(4):
            fb, mb = blur(soft * (mb > 1e-3), 2.0), blur((mb > 1e-3).astype(np.float64), 2.0)
            soft = np.where(m > 0, soft, np.where(mb > 1e-3, fb / np.maximum(mb, 1e-3), empty))
        fields[k] = soft
    return fields


def paint(TRI, MAT, UV, mat_names, image_of, pngs, amount, colour, skip=()):
    """Blends each sheet towards `colour` (rgb 0..1, or a function of the sheet's rgb) by a per-point amount 0..1,
    drawn through the triangles: markings that follow the body (a pale belly, dark stockings), not the sheets."""
    for k, f in _raster(TRI, MAT, UV, mat_names, image_of, pngs, np.clip(amount, 0, 1), skip, np.add, 0.0).items():
        f = np.clip(f, 0, 1)
        rgb = pngs[k][..., :3]
        c = colour(rgb) if callable(colour) else np.asarray(colour)
        pngs[k][..., :3] = rgb * (1 - f[..., None]) + c * f[..., None]
