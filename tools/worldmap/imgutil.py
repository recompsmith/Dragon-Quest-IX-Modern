# Copyright (C) 2026 recompsmith, TitanFr199. SPDX-License-Identifier: GPL-3.0-or-later
"""Small image helpers for the world map generator, on numpy alone (the
build has numpy but not PIL, scipy or OpenCV)."""
import struct, zlib
import numpy as np


def write_png(path, a):
    """a: HxW (grey), HxWx3 (RGB) or HxWx4 (RGBA) uint8."""
    a = np.ascontiguousarray(a, np.uint8)
    h, w = a.shape[:2]
    ch = 1 if a.ndim == 2 else a.shape[2]
    ct = {1: 0, 3: 2, 4: 6}[ch]
    raw = np.zeros((h, 1 + w * ch), np.uint8)
    raw[:, 1:] = a.reshape(h, w * ch)
    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n')
        f.write(chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, ct, 0, 0, 0)))
        f.write(chunk(b'IDAT', zlib.compress(raw.tobytes(), 6)))
        f.write(chunk(b'IEND', b''))


def read_png(path):
    """8-bit grey/RGB/RGBA/palette PNGs (what the HD pack and our own files use)."""
    d = open(path, 'rb').read()
    p = 8; idat = b''; plte = None; trns = None
    while p < len(d):
        n, t = struct.unpack_from('>I4s', d, p); c = d[p + 8:p + 8 + n]; p += 12 + n
        if t == b'IHDR': w, h, bd, ct, _, _, il = struct.unpack('>IIBBBBB', c)
        elif t == b'PLTE': plte = np.frombuffer(c, np.uint8).reshape(-1, 3)
        elif t == b'tRNS': trns = np.frombuffer(c, np.uint8)
        elif t == b'IDAT': idat += c
    if bd != 8 or il: raise ValueError('png: only 8-bit, non-interlaced')
    ch = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ct]
    raw = np.frombuffer(zlib.decompress(idat), np.uint8).reshape(h, 1 + w * ch)
    out = np.zeros((h, w * ch), np.int32); prev = np.zeros(w * ch, np.int32)
    for y in range(h):
        f = raw[y, 0]; x = raw[y, 1:].astype(np.int32)
        if f == 0: r = x
        elif f == 1:
            r = x.copy()
            for i in range(ch, w * ch, ch): r[i:i + ch] = (r[i:i + ch] + r[i - ch:i]) & 255
            r = r if ch else r
        elif f == 2: r = (x + prev) & 255
        elif f == 3:
            r = x.copy()
            for i in range(w * ch):
                a = r[i - ch] if i >= ch else 0; r[i] = (r[i] + ((a + prev[i]) >> 1)) & 255
        else:
            r = x.copy()
            for i in range(w * ch):
                a = r[i - ch] if i >= ch else 0; b = prev[i]; c2 = prev[i - ch] if i >= ch else 0
                pa = abs(b - c2); pb = abs(a - c2); pc = abs(a + b - 2 * c2)
                r[i] = (r[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c2)) & 255
        out[y] = r; prev = r
    a = out.astype(np.uint8).reshape(h, w, ch)
    if ct == 3:
        rgb = plte[a[..., 0]]
        al = np.full(a.shape[:2] + (1,), 255, np.uint8)
        if trns is not None:
            t = np.full(256, 255, np.uint8); t[:len(trns)] = trns; al[..., 0] = t[a[..., 0]]
        return np.concatenate([rgb, al], -1)
    if ct == 0: return np.concatenate([a, a, a, np.full_like(a, 255)], -1)
    if ct == 4: return np.concatenate([a[..., :1]] * 3 + [a[..., 1:]], -1)
    if ct == 2: return np.concatenate([a, np.full(a.shape[:2] + (1,), 255, np.uint8)], -1)
    return a


def _area1(a, n, axis):
    N = a.shape[axis]
    if n == N: return a
    pad = [(1, 0) if i == axis else (0, 0) for i in range(a.ndim)]
    cs = np.cumsum(np.pad(a, pad), axis=axis, dtype=np.float64)
    pos = np.arange(n + 1) * N / n
    i0 = np.floor(pos).astype(int); f = pos - i0; i1 = np.minimum(i0 + 1, N)
    shp = [1] * a.ndim; shp[axis] = -1; f = f.reshape(shp)
    c = np.take(cs, i0, axis=axis) * (1 - f) + np.take(cs, i1, axis=axis) * f
    return (np.diff(c, axis=axis) * (n / N)).astype(np.float32)


def resize_area(a, w, h):
    """Exact box filter (shrinking); fine for growing too."""
    a = np.asarray(a, np.float32)
    return _area1(_area1(a, h, 0), w, 1)


def resize_nearest(a, w, h):
    H, W = a.shape[:2]
    ry = np.minimum((np.arange(h) + 0.5) * H / h, H - 1).astype(int); rx = np.minimum((np.arange(w) + 0.5) * W / w, W - 1).astype(int)
    return a[ry][:, rx]


def resize_bilinear(a, w, h):
    a = np.asarray(a, np.float32); H, W = a.shape[:2]
    y = np.clip((np.arange(h) + 0.5) * H / h - 0.5, 0, H - 1); x = np.clip((np.arange(w) + 0.5) * W / w - 0.5, 0, W - 1)
    y0 = np.floor(y).astype(int); x0 = np.floor(x).astype(int); y1 = np.minimum(y0 + 1, H - 1); x1 = np.minimum(x0 + 1, W - 1)
    fy = (y - y0)[:, None]; fx = (x - x0)[None, :]
    if a.ndim == 3: fy = fy[..., None]; fx = fx[..., None]
    t = a[y0][:, x0] * (1 - fx) + a[y0][:, x1] * fx
    b = a[y1][:, x0] * (1 - fx) + a[y1][:, x1] * fx
    return t * (1 - fy) + b * fy


def _box1(a, r, axis):
    if r < 1: return a
    n = a.shape[axis]
    c = np.cumsum(np.pad(a, [(r + 1, r) if i == axis else (0, 0) for i in range(a.ndim)], mode='edge'), axis=axis)
    hi = np.take(c, np.arange(2 * r + 1, 2 * r + 1 + n), axis=axis); lo = np.take(c, np.arange(0, n), axis=axis)
    return (hi - lo) / (2 * r + 1)


def blur(a, sigma):
    """~Gaussian blur: three box passes per axis."""
    a = np.asarray(a, np.float32)
    if sigma <= 0: return a
    r = max(1, int(round(np.sqrt(4 * sigma * sigma + 1) / 2 - 0.5 + 0.5)))
    r = max(1, int(round((np.sqrt(12 * sigma * sigma / 3 + 1) - 1) / 2)))
    for ax in (0, 1):
        for _ in range(3): a = _box1(a, r, ax)
    return a


def _shift(m, dy, dx, fill):
    o = np.full_like(m, fill)
    H, W = m.shape[:2]
    if abs(dy) >= H or abs(dx) >= W: return o
    ys, yd = (slice(0, H - dy), slice(dy, H)) if dy >= 0 else (slice(-dy, H), slice(0, H + dy))
    xs, xd = (slice(0, W - dx), slice(dx, W)) if dx >= 0 else (slice(-dx, W), slice(0, W + dx))
    o[yd, xd] = m[ys, xs]; return o


def dilate(m, it=1):
    m = m.astype(bool)
    for _ in range(it):
        m = m | _shift(m, 1, 0, False) | _shift(m, -1, 0, False) | _shift(m, 0, 1, False) | _shift(m, 0, -1, False)
    return m


def erode(m, it=1):
    return ~dilate(~m.astype(bool), it)


def nearest(seed):
    """Jump flooding: for every pixel, the nearest True pixel of seed.
    Returns (distance, iy, ix); distance is inf where seed has none."""
    H, W = seed.shape
    big = np.int32(1 << 29)
    iy = np.where(seed, np.arange(H)[:, None], big).astype(np.int32)
    ix = np.where(seed, np.arange(W)[None, :], big).astype(np.int32)
    yy = np.arange(H, dtype=np.int32)[:, None]; xx = np.arange(W, dtype=np.int32)[None, :]
    def d2(by, bx): return (by - yy).astype(np.int64) ** 2 + (bx - xx).astype(np.int64) ** 2
    k = 1 << int(np.ceil(np.log2(max(H, W))))
    steps = []
    while k >= 1: steps.append(k); k //= 2
    steps += [2, 1]
    for k in steps:
        best = d2(iy, ix)
        for dy in (-k, 0, k):
            for dx in (-k, 0, k):
                if dy == 0 and dx == 0: continue
                cy = _shift(iy, dy, dx, big); cx = _shift(ix, dy, dx, big)
                dd = d2(cy, cx); u = dd < best
                iy = np.where(u, cy, iy); ix = np.where(u, cx, ix); best = np.where(u, dd, best)
    dist = np.sqrt(d2(iy, ix).astype(np.float64)); dist[iy >= big] = np.inf
    return dist, np.minimum(iy, H - 1), np.minimum(ix, W - 1)


def fill_polys(H, W, tris, values=None, out=None):
    """Rasterize triangles (N,3,2 in pixels) into an HxW array (value 1, or values[i])."""
    if out is None: out = np.zeros((H, W), np.float32 if values is not None else bool)
    for i, t in enumerate(tris):
        x0 = int(max(np.floor(t[:, 0].min()), 0)); x1 = int(min(np.ceil(t[:, 0].max()), W - 1))
        y0 = int(max(np.floor(t[:, 1].min()), 0)); y1 = int(min(np.ceil(t[:, 1].max()), H - 1))
        if x1 < x0 or y1 < y0: continue
        ys, xs = np.mgrid[y0:y1 + 1, x0:x1 + 1]; px = xs + 0.5; py = ys + 0.5
        (ax, ay), (bx, by), (cx, cy) = t
        e0 = (bx - ax) * (py - ay) - (by - ay) * (px - ax)
        e1 = (cx - bx) * (py - by) - (cy - by) * (px - bx)
        e2 = (ax - cx) * (py - cy) - (ay - cy) * (px - cx)
        inside = ((e0 >= 0) & (e1 >= 0) & (e2 >= 0)) | ((e0 <= 0) & (e1 <= 0) & (e2 <= 0))
        sub = out[y0:y1 + 1, x0:x1 + 1]
        sub[inside] = 1 if values is None else values[i]
    return out


def sobel(a):
    """gradient magnitude, like skimage.filters.sobel"""
    p = np.pad(np.asarray(a, np.float64), 1, mode='symmetric')
    gy = (p[2:, :-2] + 2 * p[2:, 1:-1] + p[2:, 2:] - p[:-2, :-2] - 2 * p[:-2, 1:-1] - p[:-2, 2:]) / 4
    gx = (p[:-2, 2:] + 2 * p[1:-1, 2:] + p[2:, 2:] - p[:-2, :-2] - 2 * p[1:-1, :-2] - p[2:, :-2]) / 4
    return np.sqrt((gx * gx + gy * gy) / 2)


def watershed(elev, markers, mask):
    """marker flooding by rising elevation (4-neighbours): each pixel of mask takes
    the label of the region that reaches it first, like skimage's watershed"""
    import heapq
    H, W = elev.shape; lab = np.where(mask, markers, 0).astype(np.int32).ravel(); e = elev.ravel(); m = mask.ravel()
    heap = []; age = 0; done = lab > 0
    ys, xs = np.nonzero((lab.reshape(H, W) > 0))
    for p in (ys * W + xs):
        y, x = divmod(int(p), W)
        for q, ok in ((p - W, y > 0), (p + W, y < H - 1), (p - 1, x > 0), (p + 1, x < W - 1)):
            if ok and m[q] and not done[q]:
                heapq.heappush(heap, (e[q], age, q, lab[p])); age += 1
    while heap:
        _, _, p, l = heapq.heappop(heap)
        if done[p]: continue
        done[p] = True; lab[p] = l; y, x = divmod(p, W)
        for q, ok in ((p - W, y > 0), (p + W, y < H - 1), (p - 1, x > 0), (p + 1, x < W - 1)):
            if ok and m[q] and not done[q]:
                heapq.heappush(heap, (e[q], age, q, l)); age += 1
    return lab.reshape(H, W)
