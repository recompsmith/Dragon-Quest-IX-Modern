# Copyright (C) 2026 recompsmith, TitanFr199. SPDX-License-Identifier: GPL-3.0-or-later
"""The 3D maps of the ROM (NSBMD), drawn from above at a slant on numpy:
textures (HD ones from the pack when there), z-buffer, simple light."""
import math, os, re
import numpy as np
import rom, texdec, imgutil
import nsbmd

HDDIR = None          # game/textures/hd-pack, when there
USE_HD = True
_HD = {}


def hd_for(m, mi):
    if not HDDIR: return None
    tn = m.mtex.get(mi)
    if not tn: return None
    f = m._find(tn, m.mpal.get(mi))
    if not f: return None
    d, tx, (pd, po, pb), base = f
    try:
        img = texdec.decode(d, tx, po, base) if pd is d else texdec.decode(d, tx, None, dict(base, paldata=0, _pal=(pd, pb['paldata'] + (po or 0))))
    except Exception:
        return None
    k = '%016x' % texdec.key(img)
    if k in _HD: return _HD[k]
    p = os.path.join(HDDIR, k + '.png'); r = None
    if os.path.exists(p):
        try: r = imgutil.read_png(p)
        except Exception: r = None
    _HD[k] = r; return r


PROXY = re.compile(r'^(mat_|m_)?f\d\d[a-z]?f\d\d', re.I)


def items(name, files=None):
    """-> [(material, P, T, uv, rgba, class)]: class 0 land, 1 inland water, 2 sea"""
    fs = files if files is not None else rom.field_files(name, 'amdj')
    amb = rom.field_files(name[:3], 'ambl')
    tex = [v for k, v in amb.items() if k.endswith('.nsbtx')] + [v for k, v in fs.items() if k.endswith('.nsbtx')]
    out = []
    for k, v in sorted(fs.items()):
        if not k.endswith('.nsbmd') or k[6:8] in ('G1', 'G2') or 'M9998' in k: continue
        m = nsbmd.Model(v)
        for t in tex: m.add_textures(t)
        geo = m.run()
        for mi, shapes in geo.items():
            mn = m.mats[mi][0]
            if PROXY.match(mn) or mn.lower().startswith('f26bgi') or 'sky' in mn.lower(): continue
            t = m.texture(mi); info = m.matinfo(mi)
            if t is not None and USE_HD:
                hd = hd_for(m, mi)
                if hd is not None:
                    img0, (w0, h0), (fs0, ft0), r0, r1 = t
                    if fs0: hd = np.concatenate([hd, hd[:, ::-1]], 1)
                    if ft0: hd = np.concatenate([hd, hd[::-1]], 0)
                    t = (hd, (w0, h0), (fs0, ft0), r0, r1)
            allT = [(P, T) for P, UV, T in shapes if len(T)]
            if allT and not any(w in mn.lower() for w in ('wtr', 'sea')):
                ars = []; fl = []
                for P, T in allT:
                    a, b, c = P[T[:, 0]], P[T[:, 1]], P[T[:, 2]]; n = np.cross(b - a, c - a); nl = np.linalg.norm(n, axis=1) + 1e-9
                    ars.append(nl / 2); fl.append(np.abs(n[:, 1]) / nl)
                ars = np.concatenate(ars); fl = np.concatenate(fl)
                if len(ars) <= 40 and np.median(ars) >= 200 and fl.min() > 0.995: continue   # flat fill under the map
            for P, UV, T in shapes:
                if not len(T): continue
                if t is None:
                    img = np.full((2, 2, 4), 200, np.uint8); uv = np.zeros_like(UV)
                else:
                    img, (w, h), (fs_, ft), _, _ = t; sc, tr = info['sc'], info['tr']
                    uv = np.stack([UV[:, 0] * sc[0] + tr[0] * w, UV[:, 1] * sc[1] + tr[1] * h], 1) / [w * (2 if fs_ else 1), h * (2 if ft else 1)]
                if img[..., 3].max() > 0 and img[..., :3].reshape(-1, 3)[img[..., 3].reshape(-1) > 0].mean() < 14: continue
                cl = 1 if any(w in mn.lower() for w in ('wtr', 'sea', 'umi')) else 0
                out.append((mn, P, T, uv, img, cl))
    # the sea: a big blue material (it is painted on the map instead)
    import collections
    A = collections.Counter(); CC = {}
    for mn, P, T, uv, img, cl in out:
        CC[mn] = img[..., :3].reshape(-1, 3).mean(0)
        a, b, c = P[T[:, 0]], P[T[:, 1]], P[T[:, 2]]; A[mn] += float(np.abs(np.cross(b - a, c - a)[:, 1]).sum() / 2)
    blue = lambda c: c[2] > c[0] + 40 and c[2] >= c[1]
    return [(mn, P, T, uv, img, 2 if ((cl and A[mn] > 7000) or (A[mn] > 9000 and not cl)) and blue(CC[mn]) else cl) for mn, P, T, uv, img, cl in out]


def proj(P, tilt):
    c, s = math.cos(math.radians(tilt)), math.sin(math.radians(tilt))
    Q = np.empty_like(P); Q[:, 0] = P[:, 0]; Q[:, 2] = P[:, 2] * c - P[:, 1] * s; Q[:, 1] = P[:, 1] * c + P[:, 2] * s
    return Q


def sample(img, uv):
    h, w = img.shape[:2]
    u = (uv[:, 0] * w - 0.5) % w; v = (uv[:, 1] * h - 0.5) % h
    x0 = np.floor(u).astype(int) % w; y0 = np.floor(v).astype(int) % h; fx = (u - x0)[:, None]; fy = (v - y0)[:, None]
    x1 = (x0 + 1) % w; y1 = (y0 + 1) % h
    I = img.astype(np.float32)
    return I[y0, x0] * (1 - fx) * (1 - fy) + I[y0, x1] * fx * (1 - fy) + I[y1, x0] * (1 - fx) * fy + I[y1, x1] * fx * fy


def render(its, ppu, tilt, lo=None, hi=None, light=True):
    """-> rgb, alpha, class, lo (projected), triangle size; light=False: flat colours"""
    its = [(n, proj(P, tilt), T, uv, img, cl, P) for n, P, T, uv, img, cl in its]
    Q = np.concatenate([x[1] for x in its])
    if lo is None: lo = Q.min(0)
    if hi is None: hi = Q.max(0)
    W = int((hi[0] - lo[0]) * ppu) + 1; H = int((hi[2] - lo[2]) * ppu) + 1
    col = np.zeros((H, W, 3), np.float32); zb = np.full((H, W), -1e9, np.float32); al = np.zeros((H, W), np.float32)
    cls = np.zeros((H, W), np.uint8); tsz = np.full((H, W), 1e9, np.float32)
    L = np.array((-0.5, 0.8, -0.4)); L = L / np.linalg.norm(L)
    for name, Pv, T, uv, img, cl, P0 in its:
        if img[..., 3].max() == 0: continue
        for tri in T:
            a, b, c = Pv[tri]
            pa = ((a[0] - lo[0]) * ppu, (a[2] - lo[2]) * ppu); pb = ((b[0] - lo[0]) * ppu, (b[2] - lo[2]) * ppu); pc = ((c[0] - lo[0]) * ppu, (c[2] - lo[2]) * ppu)
            x0 = max(int(np.floor(min(pa[0], pb[0], pc[0]))), 0); x1 = min(int(np.ceil(max(pa[0], pb[0], pc[0]))), W - 1)
            y0 = max(int(np.floor(min(pa[1], pb[1], pc[1]))), 0); y1 = min(int(np.ceil(max(pa[1], pb[1], pc[1]))), H - 1)
            if x1 < x0 or y1 < y0: continue
            den = (pb[1] - pc[1]) * (pa[0] - pc[0]) + (pc[0] - pb[0]) * (pa[1] - pc[1])
            if abs(den) < 1e-9: continue
            xs, ys = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
            w0 = ((pb[1] - pc[1]) * (xs - pc[0]) + (pc[0] - pb[0]) * (ys - pc[1])) / den
            w1 = ((pc[1] - pa[1]) * (xs - pc[0]) + (pa[0] - pc[0]) * (ys - pc[1])) / den
            w2 = 1 - w0 - w1
            m = (w0 >= -1e-4) & (w1 >= -1e-4) & (w2 >= -1e-4)
            if not m.any(): continue
            z = w0 * a[1] + w1 * b[1] + w2 * c[1]
            iy, ix = np.nonzero(m); iy = iy + y0; ix = ix + x0; zz = z[m]
            ok = zz >= zb[iy, ix] - 1e-3
            if not ok.any(): continue
            iy, ix, zz = iy[ok], ix[ok], zz[ok]
            u = (w0[m][ok, None] * uv[tri[0]] + w1[m][ok, None] * uv[tri[1]] + w2[m][ok, None] * uv[tri[2]])
            cc = sample(img, u)
            a0, b0, c0 = P0[tri]; n = np.cross(b0 - a0, c0 - a0); nl = np.linalg.norm(n); n = n / nl if nl else np.array([0, 1, 0])
            if n[1] < 0: n = -n
            sh = 1.0 if (cl or not light) else 0.55 + 0.6 * max(0, float(n @ L))
            keep = (cc[:, 3] > 127) & ((cc[:, :3].max(1) > 14) | (not light))
            iy, ix, zz, cc = iy[keep], ix[keep], zz[keep], cc[keep]
            col[iy, ix] = np.clip(cc[:, :3] * sh, 0, 255); zb[iy, ix] = zz; al[iy, ix] = 1; cls[iy, ix] = cl; tsz[iy, ix] = nl / 2
    return col, al, cls, lo, tsz
