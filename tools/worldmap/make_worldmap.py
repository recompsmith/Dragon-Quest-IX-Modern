# Copyright (C) 2026 recompsmith, TitanFr199. SPDX-License-Identifier: GPL-3.0-or-later
"""The world map (runtime/worldmap.c, the M key): made from the player's ROM
at build time, never kept in the project.

    python make_worldmap.py ROM OUTDIR [HDPACK]

The picture is the game's own model of the world (data/map/O00, the one the
Starflight Express flies over), drawn from above at a slant, with the HD
textures when the pack is there; the sea around it is painted. On it:
  - the places (towns, castles, dungeons, caves, wells), where the game puts
    them on that model (maplist9.bin);
  - the regions, from each field's walkable ground (its .col2);
  - the gathering spots (scenario/flditem.pac) and the 150 treasure map
    grottos (tmap/tdata), from field coordinates: a field's minimap
    (pack_lv5/minimap.gp2) marks its doors where maplist9 puts the same places
    on the model, which gives the exact field -> model formula;
  - the item icons and a medallion picture of each place.

Out: world.png, zones.png, hmap.bin, worldmap.txt, icons/*.png, medals/*.png
(see runtime/worldmap.c for the formats)."""
import math, os, re, struct, sys, time
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rom, model, imgutil as U  # noqa: E402

W, H = 5626, 2948          # the map picture
ZC = 4                     # zones.png: one pixel per ZC x ZC
TILT = 40
LANGS = ('en', 'fr', 'de', 'it', 'es')
T0 = time.time()


def log(*a):
    mb = ''
    try:                                                     # (Linux, macOS: the memory used so far; not on Windows)
        import resource; mb = '(%d MB)' % (resource.getrusage(resource.RUSAGE_SELF).ru_maxrss // 1024)
    except ImportError:
        pass
    print('   [%4ds]' % (time.time() - T0), *a, mb, flush=True)


K = {"<'e>": 'é', "<'E>": 'É', "<`e>": 'è', "<`E>": 'È', "<^e>": 'ê', "<`a>": 'à', "<^a>": 'â', "<^o>": 'ô', "<^i>": 'î', "<^I>": 'Î',
     "<:i>": 'ï', "<,c>": 'ç', "<,C>": 'Ç', "<1>": "'", "<`u>": 'ù', "<^u>": 'û', "<oe>": 'œ', "<:u>": 'ü', "<:o>": 'ö', "<:a>": 'ä',
     "<ss>": 'ß', "<~n>": 'ñ', "<'a>": 'á', "<'i>": 'í', "<'o>": 'ó', "<'u>": 'ú', "<:U>": 'Ü', "<:O>": 'Ö', "<:A>": 'Ä', "<`o>": 'ò',
     "<`i>": 'ì', "<'A>": 'Á', "<`A>": 'À', "<'O>": 'Ó'}


def clean(s):
    if not isinstance(s, str): return ''
    for k, v in K.items(): s = s.replace(k, v)
    s = re.sub(r'<[^>]*>|\[[^\]]*\]', '', s)
    return s[:1].upper() + s[1:]


# ---------------------------------------------------------------- tables
def tables():
    b = rom.unds(rom.file('data/map/maplist9.bin'))
    code, off, wm = {}, {}, {}
    for t, v in rom.recs(b):
        if t != 0x67 or len(v) < 16: continue
        code[v[0]] = v[4]
        if isinstance(v[14], int) and re.fullmatch(r'F\d\d', v[4]):                  # a field: where its model sits in the world
            off[v[4]] = (rom.s32(v[14]), rom.s32(v[15]), v[11])
        elif isinstance(v[14], float):                                   # a place: where it is on the world model
            k = v[4] if v[4][:1] != 'M' else v[4][:3]
            k = k.split('M')[0] if not k.startswith('M') else k
            wm.setdefault(k, (v[14], v[15]))
    names = {l: {} for l in LANGS}
    g = rom.Gpc(rom.file('data/map/mapname.gp2'))
    for l in LANGS:
        for t, v in rom.recs(g.get('mapname_%s.bin' % l)):
            if t == 103 and len(v) == 2: names[l][v[0]] = clean(v[1])
    return code, off, wm, names


def item_names():
    g = rom.Gpc(rom.file('data/prm/itemname.gp2')); out = {}
    for l in LANGS:
        b = g.get('itemname_%s.nat' % l); cnt = rom.le32(b, 0) & 0xfff; base = 4 + 16 * cnt; d = {}
        for i in range(cnt):
            o = rom.le32(b, 4 + 16 * i); key = rom.le32(b, 4 + 16 * i + 12) & 0xffff; at = base + o
            d[key] = clean(b[at:b.index(b'\0', at)].decode('latin1'))
        out[l] = d
    return out


def item_icon(key, _dt=[None]):
    if _dt[0] is None: _dt[0] = rom.Gpc(rom.file('data/prm/itemdt.gp2')).get('itemdt_en.nat')
    dt = _dt[0]
    for o in range(12, len(dt) - 31, 32):
        if rom.le16(dt, o + 0x18) != key: continue
        w = rom.le32(dt, o + 0x10); c = chr((w >> 20) & 0xff); k = w & 0x3ff
        if k == 999: k = (w >> 10) & 0x3ff
        b = rom.file('data/ani/d_%c%03d.spr' % (c, k))
        if b is None: return None
        Wd, Hd, cells = rom.le16(b, 4), rom.le16(b, 6), rom.le16(b, 8)
        idx = np.zeros((Hd, Wd), np.uint8); p = 12
        for _ in range(cells):
            cx, cy = rom.le16(b, p), rom.le16(b, p + 2); cw = 8 << (rom.le16(b, p + 4) & 3); ch = 8 << (rom.le16(b, p + 6) & 3); p += 8
            raw = np.frombuffer(b, np.uint8, cw * ch // 2, p); px = np.stack([raw & 15, raw >> 4], -1).reshape(ch, cw)
            hh = min(ch, Hd - cy); ww = min(cw, Wd - cx)
            if hh > 0 and ww > 0: idx[cy:cy + hh, cx:cx + ww] = px[:hh, :ww]
            p += cw * ch // 2
        n = min(rom.le32(b, p), 16); p += 4
        pal = np.array([rom.le16(b, p + 2 * i) for i in range(n)] + [0] * (16 - n))
        rgb = np.stack([(pal & 31) * 255 // 31, (pal >> 5 & 31) * 255 // 31, (pal >> 10 & 31) * 255 // 31], -1)
        out = np.zeros((Hd, Wd, 4), np.uint8); out[..., :3] = rgb[idx]; out[..., 3] = np.where((idx > 0) & (idx < n), 255, 0)
        return out
    return None


# ---------------------------------------------------------------- the world model
OBJ = re.compile(r'o00m00(hus|dor|lgt|tre|brg|fie|fir)', re.I)
CLS = {'grs': 1, 'grd': 1, 'gdn': 1, 'fie': 1, 'clf': 2, 'fst': 3, 'hus': 4, 'dor': 4, 'lgt': 4, 'tre': 4, 'brg': 4, 'fir': 4, 'iwa': 5, 'wtr': 6, 'sea': 6}


def group(mn):
    m = re.search(r'o00m00([a-z]{3})', mn, re.I); return m.group(1).lower() if m else ''


class World:
    """the model O00 drawn into the W x H map; .m2px: model (x, z) -> map pixels"""
    def __init__(s):
        fs = {}
        for part in 'ab':
            r = rom.file('data/map/O00%s.amdj' % part)
            if r: fs.update({k: rom.unds(v) for k, v in rom.narc(r).items()})
        s.items = [i for i in model.items('O00', fs) if i[5] != 2]
        PPU = 24
        Q = model.proj(np.concatenate([i[1] for i in s.items]), TILT)
        lo = Q.min(0)
        # where the land is (what a full render at 24 pixels per unit shows)
        hi = Q.max(0); x0 = y0 = 1 << 30; x1 = y1 = -1; band = 600
        for ya in range(0, int((hi[2] - lo[2]) * PPU) + 1, band):
            l = lo.copy(); l[2] += ya / PPU; h = hi.copy(); h[2] = lo[2] + (ya + band - 1) / PPU
            _, al, _, _, tsz = model.render(s.items, PPU, TILT, lo=l, hi=h)
            ys, xs = np.nonzero((al > 0) & (tsz < 1000))
            if len(xs): x0, x1, y0, y1 = min(x0, xs.min()), max(x1, xs.max()), min(y0, ys.min() + ya), max(y1, ys.max() + ya)
            del al, tsz
        cx, cy = (x0 + x1) / 2, (y0 + y1) / 2; h = (y1 - y0) + 260; w = h * W / H
        if w < (x1 - x0) + 260: w = (x1 - x0) + 260; h = w * H / W
        s.bx = (int(cx - w / 2), int(cy - h / 2), int(cx + w / 2), int(cy + h / 2))
        s.lo = lo; s.PPU = PPU; s.SC = W / (s.bx[2] - s.bx[0])
        s.ppu = PPU * s.SC                                # the map's pixels per model unit
        s.org = np.array([lo[0] + s.bx[0] / PPU, 0, lo[2] + s.bx[1] / PPU])

    def draw(s, its, light=True, bands=4):
        """render straight into the map frame, in horizontal bands (memory)"""
        col = np.zeros((H, W, 3), np.float32); al = np.zeros((H, W), np.float32); cls = np.zeros((H, W), np.uint8); tsz = np.full((H, W), 1e9, np.float32)
        step = H // bands + 1
        for b in range(bands):
            ya, yb = b * step, min(H, (b + 1) * step)
            lo = np.array([s.org[0], -1e9, s.org[2] + ya / s.ppu]); hi = np.array([s.org[0] + (W + 1) / s.ppu, 1e9, s.org[2] + (yb + 1) / s.ppu])
            c, a, k, _, t = model.render(its, s.ppu, TILT, lo=lo, hi=hi, light=light)
            hh = min(c.shape[0], yb - ya); ww = min(c.shape[1], W)
            col[ya:ya + hh, :ww] = c[:hh, :ww]; al[ya:ya + hh, :ww] = a[:hh, :ww]; cls[ya:ya + hh, :ww] = k[:hh, :ww]; tsz[ya:ya + hh, :ww] = t[:hh, :ww]
        return col, al, cls, tsz

    def wells(s):
        """the wells' models (o00m00hus42), each as its middle (x, y, z)"""
        P = np.concatenate([i[1] for i in s.items if 'o00m00hus42' in i[0].lower()] or [np.zeros((0, 3))])
        out = []
        while len(P):
            near = np.hypot(P[:, 0] - P[0, 0], P[:, 2] - P[0, 2]) < 2.5
            q = P[near]; out.append(((q[:, 0].min() + q[:, 0].max()) / 2, (q[:, 1].min() + q[:, 1].max()) / 2, (q[:, 2].min() + q[:, 2].max()) / 2)); P = P[~near]
        return np.array(out)

    def proj_px(s, x, y, z):
        c, sn = math.cos(math.radians(TILT)), math.sin(math.radians(TILT))
        return (x - s.org[0]) * s.ppu, (z * c - y * sn - s.org[2]) * s.ppu

    def heights(s):
        """the ground's height under the model's (x, z): buildings left out"""
        its = [i for i in s.items if i[5] == 0 and not re.search(r'o00m00(hus|dor|lgt|tre|brg|fie|fir|iwa)', i[0], re.I)]
        P = np.concatenate([i[1] for i in its]); s.hx0, s.hz0 = P[:, 0].min(), P[:, 2].min(); R = 20
        Wh, Hh = int((P[:, 0].max() - s.hx0) * R) + 2, int((P[:, 2].max() - s.hz0) * R) + 2
        tris = []
        for mn, Pv, T, uv, img, cl in its:
            a = Pv[T]; area = np.abs(np.cross(a[:, 1] - a[:, 0], a[:, 2] - a[:, 0]))[:, 1] / 2
            tris.append(a[area <= 40])
        t = np.concatenate(tris); t = t[np.argsort(t[:, :, 1].mean(1))]
        xy = np.stack([(t[:, :, 0] - s.hx0) * R, (t[:, :, 2] - s.hz0) * R], -1)
        s.hm = U.fill_polys(Hh, Wh, xy, values=t[:, :, 1].mean(1), out=np.full((Hh, Wh), -99.0, np.float32)); s.HR = R

    def height(s, xm, zm):
        i = np.clip(((np.asarray(zm) - s.hz0) * s.HR).astype(int), 0, s.hm.shape[0] - 1)
        j = np.clip(((np.asarray(xm) - s.hx0) * s.HR).astype(int), 0, s.hm.shape[1] - 1)
        v = s.hm[i, j]; return np.where(v < -90, 0.0, v)

    def height_n(s, xm, zm, how='med'):
        xm = np.atleast_1d(np.asarray(xm, float)); zm = np.atleast_1d(np.asarray(zm, float))
        r, n = (2.5, 11) if how == 'low' else (0.6, 7)
        S = np.stack([s.height(xm + dx, zm + dz) for dx in np.linspace(-r, r, n) for dz in np.linspace(-r, r, n) if dx * dx + dz * dz <= r * r * 1.01], -1)
        return S.min(-1) if how in ('min', 'low') else np.median(S, -1)

    def m2px_y(s, xm, zm, ym):
        c, sn = math.cos(math.radians(TILT)), math.sin(math.radians(TILT))
        xm, zm, ym = (np.atleast_1d(np.asarray(v, float)) for v in (xm, zm, ym))
        return (xm - s.org[0]) * s.ppu, (zm * c - ym * sn - s.org[2]) * s.ppu

    def m2px(s, xm, zm, how='med'):
        xm = np.atleast_1d(np.asarray(xm, float)); zm = np.atleast_1d(np.asarray(zm, float)); y = s.height_n(xm, zm, how)
        c, sn = math.cos(math.radians(TILT)), math.sin(math.radians(TILT))
        return (xm - s.org[0]) * s.ppu, (zm * c - y * sn - s.org[2]) * s.ppu


def field_to_model(code, off, wm):
    """the exact affine field world (x, z) -> model (x, z), from the minimaps'
    door marks of the places maplist9 puts on the model"""
    g = rom.Gpc(rom.file('data/pack_lv5/minimap.gp2')); S = []; Dd = []
    for n in g.names:
        if not (n.startswith('F') and n.endswith('.bmmp')) or n[:3] not in off: continue
        for t, v in rom.recs(g.get(n)):
            if t != 108: continue
            for pid in v[2:]:
                c = code.get(pid)
                if not c or c.startswith('F'): continue
                k = c.split('M')[0] if not c.startswith('M') else c[:3]
                if k in wm:
                    ox, oz = off[n[:3]][:2]; S.append((v[0] + ox, v[1] + oz)); Dd.append(wm[k]); break
    S = np.array(S); Dd = np.array(Dd); A = np.c_[S, np.ones(len(S))]
    X, *_ = np.linalg.lstsq(A, Dd, rcond=None)
    err = np.hypot(*(A @ X - Dd).T); log('field->model: %d marks, error median %.3f max %.3f' % (len(S), np.median(err), err.max()))
    return X


def col2(F):
    T = []
    for k, b in rom.field_files(F, 'amdj').items():
        if not k.endswith('.col2'): continue
        n = struct.unpack_from('<I', b, 0x14)[0]
        T.append(np.frombuffer(b[0x3c:0x3c + n * 28], '<i2').reshape(n, 14)[:, :9].reshape(n, 3, 3) / 256.0)
    return np.concatenate(T) if T else np.zeros((0, 3, 3))


# ---------------------------------------------------------------- the sea
def paint(col, land):
    """the sea around the land: deep far out, shallow and foamy along the coast,
    ripples, the land's soft shadow (float32, in place: the map is big)"""
    f32 = np.float32
    small = land[::2, ::2]
    dist = U.nearest(small)[0].astype(f32); dist = np.repeat(np.repeat(dist, 2, 0), 2, 1)[:H, :W] * f32(2 / 8.0)
    rng = np.random.default_rng(3)
    def octave(sc, sig):
        g = U.blur(rng.random((H // sc + 2, W // sc + 2)), sig); g = U.resize_bilinear(g, (W // sc + 2) * sc, (H // sc + 2) * sc)[:H, :W].astype(f32)
        g -= g.mean(); g /= g.std() + 1e-9; return g
    n = octave(64, 1.2); n *= 0.6; n += 0.3 * octave(16, 1.0); n += 0.1 * octave(4, 1.0)
    yy = np.arange(H, dtype=f32)[:, None]; xx = np.arange(W, dtype=f32)[None, :]
    rip = octave(32, 1.5); rip *= 6; rip += yy * f32(0.9); rip += xx * f32(0.18); rip /= f32(3.2); np.sin(rip, out=rip)
    o24 = octave(24, 1.2); o24 -= 0.3; np.clip(o24, 0, None, out=o24); rip *= o24; del o24
    np.clip(rip, 0, None, out=rip); rip *= np.clip(dist / 3 - 0.5, 0, 1)
    t = np.clip(dist / 40, 0, 1); a = np.clip(dist / 6, 0, 1)
    rip *= 1 - 0.6 * t
    vg = np.clip(np.minimum(np.minimum(xx, W - 1 - xx) / W, np.minimum(yy, H - 1 - yy) / H) * 6, 0, 1); vg *= 0.18; vg += 0.82
    sh = np.zeros((H, W), f32); sh[10:, 6:] = land[:-10, :-6]; sh = U.blur(sh, 6); sh *= -0.35; sh += 1
    foam = (dist > 0) & (dist < 1.0)
    deep, mid, shal = (22, 58, 96), (36, 98, 140), (82, 170, 190)
    for c in range(3):
        oc = shal[c] * (1 - a) + mid[c] * a * (1 - t) + deep[c] * t
        oc += n * (3, 5, 7)[c]; oc += rip * (10, 16, 18)[c]; oc *= vg
        oc[foam] = oc[foam] * 0.45 + (235, 245, 245)[c] * 0.55
        oc *= sh
        col[..., c] = np.where(land, col[..., c], oc)
    return col


# ---------------------------------------------------------------- snapping
class Part:
    """a mask of the map kept only where it is set (a field's ground is a
    small part of the map); reads like the whole one: part[y0:y1, x0:x1]"""
    def __init__(s, full=None, y0=0, x0=0, a=None):
        if full is not None:
            ys, xs = np.nonzero(full.any(1))[0], np.nonzero(full.any(0))[0]
            if not len(ys): ys = xs = np.array([0])
            s.y0, s.x0 = int(ys[0]), int(xs[0]); s.a = full[ys[0]:ys[-1] + 1, xs[0]:xs[-1] + 1].copy()
        else:
            s.y0, s.x0, s.a = y0, x0, a

    def __getitem__(s, k):
        ys, xs = k; ya, yb = ys.start or 0, min(ys.stop if ys.stop is not None else H, H); xa, xb = xs.start or 0, min(xs.stop if xs.stop is not None else W, W)
        out = np.zeros((max(yb - ya, 0), max(xb - xa, 0)), bool)
        h, w = s.a.shape; y0, y1 = max(ya, s.y0), min(yb, s.y0 + h); x0, x1 = max(xa, s.x0), min(xb, s.x0 + w)
        if y1 > y0 and x1 > x0: out[y0 - ya:y1 - ya, x0 - xa:x1 - xa] = s.a[y0 - s.y0:y1 - s.y0, x0 - s.x0:x1 - s.x0]
        return out

    def dilate(s, n):
        a = np.pad(s.a, n); return Part(y0=s.y0 - n, x0=s.x0 - n, a=U.dilate(a, n))

    def small(s, c, h, w):
        """the share of each c x c cell that is set, on the h x w grid"""
        ya, xa = (s.y0 // c) * c, (s.x0 // c) * c; yb = -(-(s.y0 + s.a.shape[0]) // c) * c; xb = -(-(s.x0 + s.a.shape[1]) // c) * c
        r = U.resize_area(s[ya:yb, xa:xb].astype(np.float32), (xb - xa) // c, (yb - ya) // c) if yb - ya >= c and xb - xa >= c else None
        out = np.zeros((h, w), np.float32)
        if r is not None:
            hh, ww = min(r.shape[0], h - ya // c), min(r.shape[1], w - xa // c); out[ya // c:ya // c + hh, xa // c:xa // c + ww] = r[:hh, :ww]
        return out


class Ground:
    def __init__(s, K, FL):
        obj = U.dilate(K == 4, 6)
        s.ground = ((K == 1) | (K == 3) | (K == 5)) & FL & ~obj
        s.gin = U.erode(s.ground, 3)
        s.cliff = K == 2
        up = np.zeros_like(s.cliff)
        for dy in range(2, 12): up[dy:] |= s.cliff[:-dy]
        s.foot = s.ground & up
        s.wide = U.erode(((K == 1) | (K == 3)) & FL & ~U.dilate(K == 4, 10), 5)

    @staticmethod
    def near(mask, x, y, R, within=None):
        x = min(max(int(x), 0), W - 1); y = min(max(int(y), 0), H - 1)
        y0, x0 = max(y - R, 0), max(x - R, 0); v = mask[y0:y + R + 1, x0:x + R + 1]
        if within is not None: v = v & within[y0:y + R + 1, x0:x + R + 1]
        if v[y - y0, x - x0]: return x, y
        ys, xs = np.nonzero(v)
        if not len(xs): return None
        d = np.hypot(xs + x0 - x, ys + y0 - y); j = d.argmin()
        return (int(xs[j] + x0), int(ys[j] + y0)) if d[j] <= R else None

    def drop(s, x, y):
        """onto the foot of the cliff face just under (a cave's mouth)"""
        x = min(max(int(x), 0), W - 1); y = min(max(int(y), 0), H - 1)
        if s.cliff[max(y - 12, 0):y, x].any() and not s.cliff[y, x]: return x, y
        col = s.cliff[y:min(y + 140, H), x]; g = s.ground[y:min(y + 140, H), x]
        hit = np.nonzero(col)[0]
        if not len(hit) or hit[0] > 14: return None
        after = np.nonzero(g[hit[0]:])[0]
        if not len(after): return None
        return x, int(min(y + hit[0] + after[0] + 3, H - 1))


# ---------------------------------------------------------------- the cave mouths
def mouths(img, K, places):
    cliff = K == 2; WA = img
    def wall_spot(x, y, R=45):
        y0, x0 = max(y - R, 0), max(x - R, 0); m = cliff[y0:y + R, x0:x + R]; ys, xs = np.nonzero(m)
        if not len(xs): return None
        d = np.hypot(xs + x0 - x, ys + y0 - y) + np.where(ys + y0 > y, 25, 0); j = d.argmin(); cx, cy = int(xs[j] + x0), int(ys[j] + y0)
        # walk down the face to its foot, then back up to stand on it
        c = cliff[cy:cy + 80, cx]; k = int(np.argmin(c)) if not c.all() else 79
        return cx, cy + k
    def face(cx, by):
        pts = []
        for x in range(cx - 18, cx + 19):
            c = cliff[max(by - 90, 0):by + 15, x]; idx = np.nonzero(c)[0]
            if len(idx): pts.append((x, max(by - 90, 0) + idx.max() + 1))
        if len(pts) < 8: return 0.0, 26
        pts = np.array(pts, float); A = np.c_[pts[:, 0], np.ones(len(pts))]; (a, b), *_ = np.linalg.lstsq(A, pts[:, 1], rcond=None)
        c = cliff[max(by - 90, 0):by, cx]; top = np.nonzero(~c[::-1])[0]
        return float(np.clip(a, -0.8, 0.8)), int(top[0]) if len(top) else 60
    cliff_d = U.dilate(cliff, 1)
    def foot_line(cx, by, half):
        """for each map column around cx: the row just under the cliff face
        nearest to by (the mouth's sill sits on it), smoothed"""
        xs = np.arange(cx - half, cx + half + 1); fy = np.full(len(xs), np.nan)
        for i, x in enumerate(xs):
            if not 0 <= x < W: continue
            c = cliff[max(by - 20, 0):min(by + 21, H), x]
            e = np.nonzero(c[:-1] & ~c[1:])[0]                             # bottom edges of the face
            if len(e): fy[i] = max(by - 20, 0) + e[np.abs(max(by - 20, 0) + e + 1 - by).argmin()] + 1
        ok = ~np.isnan(fy)
        if ok.sum() < 4: return xs, np.zeros(len(xs))
        fy = np.interp(xs, xs[ok], fy[ok]) - by
        k = np.ones(5) / 5; fy = np.convolve(np.pad(fy, 2, mode='edge'), k, 'valid')
        return xs, np.clip(fy, -12, 12)
    def stamp(cx, by, slope, fh):
        h = int(np.clip(fh * 0.62, 13, 24)); w = int(np.clip(h * 0.9, 12, 21)); S = 8; pad = 7
        Wc, Hc = (w + 2 * pad) * S, (h + 2 * pad) * S
        m = cliff[max(by - h, 0):by, cx - w:cx + w]; rc = WA[max(by - h, 0):by, cx - w:cx + w][m].mean(0) if m.any() else np.array([150, 120, 90.])
        yy, xx = np.mgrid[0:Hc, 0:Wc].astype(float)
        x0 = int(round(cx - (Wc // S) / 2)); y0 = int(round(by - (h + pad) + 1))
        # glued to the face: every column of the mouth follows the foot of the cliff
        fx, fdy = foot_line(cx, by, Wc // S // 2 + 2)
        dy = np.interp(x0 + (np.arange(Wc) + 0.5) / S, fx + 0.5, fdy)
        yy = yy - dy[None, :] * S
        ox, oy = pad * S, pad * S; R = w * S / 2; ccx = ox + R; ccy = oy + R; bot = oy + h * S
        def arch(r):
            dc = np.hypot(xx - ccx, yy - ccy) - (R + r); dx = np.abs(xx - ccx) - (R + r)
            return np.where(yy < ccy, np.maximum(dc, yy - bot), np.maximum(dx, yy - bot))
        rng = np.random.default_rng(cx * 7 + by)
        ang = np.arctan2(yy - ccy, xx - ccx)
        jag = sum(rng.uniform(0.4, 1.0) * np.sin(k * ang + rng.uniform(0, 6.3)) for k in (5, 9, 13)) * S * 0.55
        aa = lambda d: np.clip(0.5 - d / (S * 0.9), 0, 1)
        a_rim = aa(arch(2.6 * S) + jag); d_in = arch(0); a_in = aa(d_in)
        lt = np.clip(0.75 + 0.45 * (-(xx - ccx) / (R * 1.6) - (yy - ccy) / (R * 1.6)), 0.55, 1.25)[..., None]
        rgb = np.clip(rc * 0.78 * lt, 0, 255)
        t = np.clip((yy - oy) / (h * S), 0, 1)[..., None]
        hole = np.array([6, 5, 8]) * (1 - t) + np.array([28, 22, 18]) * t
        lip = (np.clip(1 - np.abs(d_in + S * 0.6) / (S * 0.9), 0, 1) * (yy < ccy + R * 0.3))[..., None]
        rgb = rgb * (1 - a_in[..., None]) + hole * a_in[..., None]
        rgb = rgb * (1 - 0.5 * lip) + np.clip(rc * 1.25, 0, 255) * 0.5 * lip * (1 - a_in[..., None])
        al = np.maximum(a_rim * 0.95, a_in)
        shadow = np.clip(1 - np.hypot((xx - ccx) / (R + 1.5 * S), (yy - bot) / (1.6 * S)), 0, 1) * 0.43 * (yy >= bot - S)
        # down to the map's scale
        n_w, n_h = Wc // S, Hc // S
        rgb_s = U.resize_area(rgb * al[..., None], n_w, n_h); al_s = U.resize_area(al, n_w, n_h); sh_s = U.resize_area(shadow, n_w, n_h)
        y1, x1 = min(y0 + n_h, H), min(x0 + n_w, W)
        # the mouth only on the face (the shadow falls on the ground under it)
        clip = cliff_d[y0:y1, x0:x1].astype(np.float32)
        am = (al_s[:y1 - y0, :x1 - x0] * clip)[..., None]; rgbm = rgb_s[:y1 - y0, :x1 - x0] * clip[..., None]
        ash = (sh_s[:y1 - y0, :x1 - x0])[..., None] * (1 - am)
        img[y0:y1, x0:x1] = (img[y0:y1, x0:x1] * (1 - ash)) * (1 - am) + rgbm
    n = 0
    for p in places:
        if p['k'] != 'grotte' and not (p['k'] == 'donjon' and p['code'][:3] in CAVE_D): continue
        r = wall_spot(p['x'], p['y'])
        if r is None: continue
        s, fh = face(*r); stamp(r[0], r[1], s, fh); p['x'], p['y'] = r[0], r[1] + 6; n += 1
    log('cave mouths:', n)


CAVE_D = ('D06', 'D09', 'D14', 'D16')
HOUSE = {'H05', 'H06', 'H10', 'H11', 'H15'}
PLACE_H = {'H01', 'H04', 'H07', 'H09', 'H12'}
WELL = {'H02', 'H14', 'H16', 'H17', 'H18', 'H19'}


def kind(code):
    c = code[0]
    if code[:3] in WELL: return 'puits'
    if c == 'M': return 'village'
    if c == 'C': return 'chateau'
    if c in 'DT': return 'donjon'
    if c == 'H': return 'maison' if code[:3] in HOUSE else ('lieu' if code[:3] in PLACE_H else 'grotte')
    return 'lieu'


# ---------------------------------------------------------------- medallions
SKIP = ('sky', 'bgi', 'smo', 'sdw', 'kage', 'shadow')


def place_picture(code, ppu=10, pct=82):
    fs = rom.field_files(code, 'amdj')
    if not fs: return None
    try: its = model.items(code, fs)
    except Exception: return None
    its = [i for i in its if not any(k in i[0].lower() for k in SKIP)]
    res = []
    import collections
    A = collections.Counter(); C = {}
    for mn, P, T, uv, img, cl in its:
        a, b, c = P[T[:, 0]], P[T[:, 1]], P[T[:, 2]]; A[mn] += float(np.linalg.norm(np.cross(b - a, c - a), axis=1).sum() / 2)
        C[mn] = img[..., :3].reshape(-1, 3).mean(0)
    for mn, P, T, uv, img, cl in its:
        c = C[mn]
        if A[mn] > 4000 and c.min() > 180 and c.max() - c.min() < 60: continue     # sky, clouds
        a, b, c3 = P[T[:, 0]], P[T[:, 1]], P[T[:, 2]]; n = np.cross(b - a, c3 - a); nl = np.linalg.norm(n, axis=1); ar = nl / 2
        keep = ~((ar > 150) & (np.abs(n[:, 1]) >= 0.99 * nl)) & ~((ar > 300) & (np.abs(n[:, 1]) < 0.3 * nl))
        if keep.any(): res.append((mn, P, T[keep], uv, img, cl))
    if not res: return None
    col, al, cls, lo, _ = model.render(res, ppu, TILT)
    pts = []
    for mn, P, T, uv, img, cl in res:
        Q = model.proj(P, TILT); a, b, c = P[T[:, 0]], P[T[:, 1]], P[T[:, 2]]; ar = np.linalg.norm(np.cross(b - a, c - a), axis=1) / 2
        pts.append(((Q[T[:, 0]] + Q[T[:, 1]] + Q[T[:, 2]]) / 3)[ar < 12])
    pts = np.concatenate(pts)
    if not len(pts): return None
    cx, cz = np.median(pts[:, 0]), np.median(pts[:, 2])
    r = np.percentile(np.hypot(pts[:, 0] - cx, (pts[:, 2] - cz) * 1.25), pct)
    px, py, R = (cx - lo[0]) * ppu, (cz - lo[2]) * ppu, r * ppu
    # the medallion: a disc of the picture around the detail, a gold ring
    D = 160; S = 2; N = D * S; sq = R * 2.1
    ys = py - sq / 2 + (np.arange(N) + 0.5) * sq / N; xs = px - sq / 2 + (np.arange(N) + 0.5) * sq / N
    iy = np.clip(ys.astype(int), 0, al.shape[0] - 1); ix = np.clip(xs.astype(int), 0, al.shape[1] - 1)
    inside = ((ys >= 0) & (ys < al.shape[0]))[:, None] & ((xs >= 0) & (xs < al.shape[1]))[None, :]
    pic = col[iy][:, ix]; pa = al[iy][:, ix] * inside
    ground = np.array([46, 70, 44], np.float32)
    rgb = pic * pa[..., None] + ground * (1 - pa[..., None])
    yy, xx = np.mgrid[0:N, 0:N]; d = np.hypot(xx - N / 2 + 0.5, yy - N / 2 + 0.5) / (N / 2)
    rgb = rgb * (1 - 0.45 * np.clip((d - 0.7) / 0.3, 0, 1))[..., None]                # a soft vignette
    ring = (d > 0.9) & (d <= 1.0); rgb[ring] = np.array([236, 196, 92]); rgb[(d > 0.86) & (d <= 0.9)] = np.array([40, 28, 8])
    a = np.clip((1.0 - d) * N / 2, 0, 1)
    out = np.dstack([rgb * a[..., None], a * 255])
    out = U.resize_area(out, D, D); rgbf = out[..., :3] / np.maximum(out[..., 3:] / 255, 1e-6)
    return np.dstack([np.clip(rgbf, 0, 255), out[..., 3]]).astype(np.uint8)


# ---------------------------------------------------------------- main
def main():
    romf, outd = sys.argv[1], sys.argv[2]
    print('   (a few minutes, once: the world map is drawn from the ROM)', flush=True)
    hd = sys.argv[3] if len(sys.argv) > 3 else None
    rom.open_rom(romf)
    model.HDDIR = hd if hd and os.path.isdir(hd) else None
    os.makedirs(os.path.join(outd, 'icons'), exist_ok=True); os.makedirs(os.path.join(outd, 'medals'), exist_ok=True)
    code, off, wm, pnames = tables()
    INAME = item_names()
    log('tables: %d places on the model, %d fields' % (len(wm), len(off)))
    XE = field_to_model(code, off, wm)
    Wd = World(); log('world model: %d parts, box' % len(Wd.items), Wd.bx)
    Wd.heights(); log('heights')

    def w2px(F, x, z, how='med'):
        ox, oz = off[F][:2]; P = np.c_[np.atleast_1d(x) + ox, np.atleast_1d(z) + oz, np.ones(np.size(x))]
        r = P @ XE; return Wd.m2px(r[:, 0], r[:, 1], how)

    # the picture, and what each pixel is (class, flat)
    col, al, cls, tsz = Wd.draw(Wd.items); log('picture')
    land = (al > 0) & (tsz < 1000)
    land = U.dilate(U.erode(land, 1), 1) & land                           # no lone pixels
    def tag(mn): return CLS.get(group(mn), 7)
    flat_its = []
    for mn, P, T, uv, img, c in Wd.items:
        k = tag(mn); a = P[T]; nrm = np.cross(a[:, 1] - a[:, 0], a[:, 2] - a[:, 0]); ny = np.abs(nrm[:, 1]) / (np.linalg.norm(nrm, axis=1) + 1e-9)
        for fl in (0, 1):
            sel = (ny > 0.85) == bool(fl)
            if sel.any():
                im = np.zeros((2, 2, 4), np.uint8); im[..., 0] = k * 16 + fl * 8; im[..., 3] = 255
                flat_its.append((mn, P, T[sel], uv, im, 1))
    kc, ka, _, kt = Wd.draw(flat_its, light=False)
    v = np.rint(kc[..., 0]).astype(np.int32); K = (v // 16).astype(np.uint8); FL = (v % 16) >= 4
    K[(ka <= 0) | (kt >= 1000)] = 0
    del kc, ka, kt, v, al, cls, tsz
    log('classes')
    img = paint(col, land); del col
    G = Ground(K, FL)

    # each field's walkable ground on the map (regions, and where its things may go)
    fields = sorted(off)
    fmask = {}
    for F in fields:
        t = col2(F)
        if not len(t): continue
        nrm = np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]); t = t[np.abs(nrm[:, 1]) / (np.linalg.norm(nrm, axis=1) + 1e-9) > 0.7]
        v3 = t.reshape(-1, 3); px, py = w2px(F, v3[:, 0], v3[:, 2])
        tri = np.stack([px, py], -1).reshape(-1, 3, 2); x0, y0 = max(int(tri[..., 0].min()) - 1, 0), max(int(tri[..., 1].min()) - 1, 0)
        x1, y1 = min(int(tri[..., 0].max()) + 2, W), min(int(tri[..., 1].max()) + 2, H)
        fmask[F] = Part(y0=y0, x0=x0, a=U.fill_polys(y1 - y0, x1 - x0, tri - [x0, y0]))
        if len(fmask) % 15 == 0: log('fields\' ground: %d...' % len(fmask))
    log('fields\' ground: %d' % len(fmask))
    # a field's heights on the model: y / 6 + its own offset (its flat ground's against the model's)
    YS = 1 / 6.0; yoff = {}
    for F in off:
        t = col2(F)
        if not len(t): continue
        nrm = np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]); t = t[np.abs(nrm[:, 1]) / (np.linalg.norm(nrm, axis=1) + 1e-9) > 0.9]
        if not len(t): continue
        cc = t.mean(1); ox, oz = off[F][:2]; r = np.c_[cc[:, 0] + ox, cc[:, 2] + oz, np.ones(len(cc))] @ XE
        yoff[F] = float(np.median(Wd.height_n(r[:, 0], r[:, 1], 'med') - YS * cc[:, 1]))

    def w2px_y(F, x, y, z):
        """a field's x, y, z -> the map, at that height (not the model's ground there: a cliff's top or foot)"""
        if F not in yoff: return w2px(F, x, z)
        ox, oz = off[F][:2]; P = np.c_[np.atleast_1d(x) + ox, np.atleast_1d(z) + oz, np.ones(np.size(x))]
        r = P @ XE; return Wd.m2px_y(r[:, 0], r[:, 1], YS * np.atleast_1d(np.asarray(y, float)) + yoff[F])

    # places
    places = []; seen = set()
    doors = {}
    for F in off:
        for k, b in rom.field_files(F, 'ambl').items():
            if not k.endswith('.bmbl'): continue
            for t, v in rom.recs(b):
                if t == 0x72 and len(v) > 8 and isinstance(v[8], str): doors.setdefault(F, []).append((v[8], v[0], v[2]))
            break
    g = rom.Gpc(rom.file('data/pack_lv5/minimap.gp2'))
    for n in sorted(g.names):
        F = n[:3]
        if not (n.startswith('F') and n.endswith('.bmmp')) or F not in off: continue
        for t, v in rom.recs(g.get(n)):
            if t != 108: continue
            pid = v[2]; c = code.get(pid)
            if not c or c.startswith('F'): continue
            key = c.split('M')[0] if not c.startswith('M') else c[:3]
            if (key, F if c[0] == 'H' else '') in seen: continue
            seen.add((key, F if c[0] == 'H' else ''))
            k = kind(c)
            x, z = v[0], v[1]                                             # (where it is on its field: the way in, for the guide)
            for c2, x2, z2 in doors.get(F, ()):                           # the door itself, when the field has it
                if c2[0] == c[0] and c2.split('M')[0] == c.split('M')[0]: x, z = x2, z2; break
            if c[0] != 'H' and key in wm: px, py = Wd.m2px(*wm[key], how='low' if c[:3] in CAVE_D else 'med')
            else: px, py = w2px(F, x, z)
            nm = {l: pnames[l].get(pid, '') for l in LANGS}
            if c[0] == 'H':
                region = {l: pnames[l].get(20000 + int(F[1:]), '') for l in LANGS}
                nm = region
            places.append(dict(k=k, code=c[:3] if c[0] in 'H' else key, full=c, x=int(px[0]), y=int(py[0]), z=F, n=nm, fx=int(round(x)), fz=int(round(z))))
    WL = Wd.wells()
    for p in places:
        if p['code'] == 'D03': p['k'] = 'chateau'                        # Mortepeine: a castle in ruins
        if p['k'] == 'puits' and len(WL):                                # on the well the world model shows
            wx, wy = Wd.proj_px(WL[:, 0], WL[:, 1], WL[:, 2]); d = np.hypot(wx - p['x'], wy - p['y']); j = d.argmin()
            if d[j] < 4 * Wd.ppu: p['x'], p['y'] = int(round(wx[j])), int(round(wy[j]))
    log('places:', len(places))

    # gathering spots
    spots = []; icons = {}
    for k, b in rom.narc(rom.file('data/scenario/flditem.pac')).items():
        m = re.fullmatch(r'(F\d\d)flditem\.bin', k)
        if not m or m.group(1) not in off: continue
        F = m.group(1)
        for t, v in rom.recs(rom.unds(b)):
            if t != 0x66: continue
            pl = [(rom.s32(v[8 + 3 * i]), rom.s32(v[9 + 3 * i]), rom.s32(v[10 + 3 * i])) for i in range(8) if 10 + 3 * i < len(v) and (v[8 + 3 * i], v[10 + 3 * i]) != (0, 0)]
            if not pl: continue
            item = v[1]
            if item not in icons:
                ic = item_icon(item); icons[item] = ic is not None
                if ic is not None: U.write_png(os.path.join(outd, 'icons', '%d.png' % item), ic)
            px, py = w2px_y(F, [q[0] for q in pl], [q[1] for q in pl], [q[2] for q in pl])
            spots.append(dict(num=v[0], i=item, z=F, al=[[int(a), int(b_)] for a, b_ in zip(px, py)], f=[(int(q[0]), int(q[2])) for q in pl]))
    log('gathering spots:', len(spots))

    # the treasure maps' grottos
    tb = rom.Gpc(rom.file('data/tmap/tdata.gp2')).get('tdata_en.pac'); grottos = []
    i = tb.find(b'mapt_001')
    while i >= 0 and tb[i:i + 5] == b'mapt_':
        gid = int(tb[i + 5:i + 8]); fid = rom.le32(tb, i + 8)
        x, y, z = [struct.unpack_from('<i', tb, i + 12 + 4 * j)[0] / 4096 for j in range(3)]
        F = 'F%02d' % (fid - 20000)
        if F in off:
            px, py = w2px_y(F, x, y, z); grottos.append(dict(id=gid, z=F, x=int(px[0]), y=int(py[0]), fx=int(round(x)), fz=int(round(z))))
        i += 28
    log('grottos:', len(grottos))

    # onto the right ground: stars on flat walkable ground of their own field,
    # caves at the foot of a cliff
    def within(F):
        return fmask[F].dilate(3) if F in fmask else None
    # (the stars: at their own height, right already; checked below, after the caves)
    for gr in grottos:
        r = G.drop(gr['x'], gr['y']) or G.near(G.foot, gr['x'], gr['y'], 30) or G.near(G.ground, gr['x'], gr['y'], 30)
        if r: gr['x'], gr['y'] = r
    for p in places:
        if p['k'] == 'grotte' or p['code'][:3] in CAVE_D:
            r = G.drop(p['x'], p['y']) or G.near(G.foot, p['x'], p['y'], 40) or G.near(G.ground, p['x'], p['y'], 30)
            if r: p['x'], p['y'] = r
    mouths(img, K, places)
    # (a star under another mark stays where it is: the stars are drawn over the marks in the game)
    # every star checked: on land, on walkable ground of its own field, not on a cliff's face; else the nearest such
    moved = 0
    for s_ in spots:
        F = s_['z']
        for a_ in s_['al']:
            x, y = min(max(a_[0], 0), W - 1), min(max(a_[1], 0), H - 1)
            inf = F not in fmask or fmask[F][y:y + 1, x:x + 1][0, 0]
            swamp = K[y, x] == 6 and img[y, x, 0] > img[y, x, 2] - 20       # (water: a swamp's (poison, mud) yes, the sea's or a river's no)
            if land[y, x] and (K[y, x] in (1, 3) or swamp) and inf: continue
            r = G.near(G.wide, x, y, 30, fmask[F].dilate(2) if F in fmask else None) or G.near(G.ground, x, y, 60, fmask[F].dilate(2) if F in fmask else None) or G.near(G.ground, x, y, 60)
            if r: a_[0], a_[1] = r; moved += 1
        s_['x'], s_['y'] = s_['al'][0]
    log('stars put back on their ground: %d' % moved)

    # regions: each field's ground, the variants (F41...) with the field of the same name
    zname = {}
    for F in list(fmask):
        zname[F] = pnames['en'].get(20000 + int(F[1:]))
        if not zname[F]: del fmask[F], zname[F]                           # F99: no region
    order = []
    for F in sorted(fmask):
        if zname[F] not in order: order.append(zname[F])
    zid = {n: i + 1 for i, n in enumerate(order)}
    h, w = H // ZC, W // ZC
    cnt = np.zeros((len(order) + 1, h, w), np.float32)
    for F, m in fmask.items(): cnt[zid[zname[F]]] += m.small(ZC, h, w)
    cov = U.resize_area(land[:h * ZC, :w * ZC].astype(np.float32), w, h) > 0.3
    best = cnt.argmax(0); share = cnt.max(0) / np.maximum(cnt.sum(0), 1e-6)
    seed = cov & (cnt.max(0) > 0.5) & (share > 0.75)
    # each region grows from where it is sure, up to the terrain's edges (cliffs, shores, the
    # edges of the picture): a watershed on the picture's gradient
    mk = np.where(seed, best, 0)
    for k in range(1, len(order) + 1): mk[(mk == k) & ~U.erode(mk == k, 1)] = 0
    grey = U.resize_area(img[:h * ZC, :w * ZC].mean(-1) / 255, w, h)
    el = U.sobel(U.blur(grey, 0.8)) + 0.3 * (K[ZC // 2::ZC, ZC // 2::ZC][:h, :w] == 2)
    Z = U.watershed(el, mk, cov)
    for _ in range(2):                                                    # a majority filter: no specks
        pad = np.pad(Z, 1, mode='edge'); st = np.stack([pad[a:a + h, b:b + w] for a in range(3) for b in range(3)], -1)
        cnts = np.stack([(st == k).sum(-1) for k in range(len(order) + 1)], -1); Z = np.where(cov, cnts.argmax(-1), 0)
    zones = []
    for n_, k in zid.items():
        m = Z == k
        if not m.any(): continue
        dt = U.nearest(~m)[0]; yy, xx = np.unravel_index(dt.argmax(), dt.shape)
        fs_ = sorted(F for F in fmask if zname[F] == n_)
        F0 = fs_[0]
        zones.append(dict(k=k, x=int(xx * ZC + 2), y=int(yy * ZC + 2), fs=fs_, n={l: pnames[l].get(20000 + int(F0[1:]), F0) for l in LANGS}))
    remap = np.zeros(256, np.uint8)
    for j, z in enumerate(zones): remap[z['k']] = j + 1
    U.write_png(os.path.join(outd, 'zones.png'), remap[Z])
    log('regions:', len(zones))

    # medallions
    done = set()
    for p in places:
        c = p['code']
        if c in done: continue
        done.add(c)
        pct = {'D': 92, 'T': 88, 'S': 88, 'H': 95}.get(c[0], 82); pic = None
        for m in (p['full'], c + 'M0100', c + 'M0000', c + 'M01', c):         # the place's outside map
            if rom.file('data/map/%s.amdj' % m):
                pic = place_picture(m, 10, pct)
                if pic is not None: break
        if pic is not None: U.write_png(os.path.join(outd, 'medals', c + '.png'), pic)
        else: log('no medallion for', c, p['full'])
        if len(done) % 10 == 0: log('medallions: %d...' % len(done))    # (a sign of life: this part is long)
    log('medallions')

    # the field -> map formula for the hero (runtime): model x,z = [x z 1] @ XE
    with open(os.path.join(outd, 'hmap.bin'), 'wb') as f:
        hm = np.clip(np.where(Wd.hm < -90, 0, Wd.hm) * 256, -32768, 32767).astype('<i2')
        f.write(struct.pack('<4sII', b'WMH1', hm.shape[1], hm.shape[0]))
        f.write(struct.pack('<8f', Wd.hx0, Wd.hz0, Wd.HR, Wd.org[0], Wd.org[2], Wd.ppu, TILT, 0))
        f.write(hm.tobytes())

    U.write_png(os.path.join(outd, 'world.png'), np.clip(img, 0, 255).astype(np.uint8))
    with open(os.path.join(outd, 'worldmap.txt'), 'w', encoding='utf-8') as f:
        f.write('# DQIX world map, made from the ROM by tools/worldmap (not to be shared)\n')
        f.write('size\t%d\t%d\t%d\n' % (W, H, ZC))
        f.write('langs\t%s\n' % '\t'.join(LANGS))
        f.write('affine\t%s\n' % '\t'.join('%.9g' % v for v in XE.ravel()))
        for F in sorted(off): f.write('field\t%s\t%d\t%d\n' % (F, off[F][0], off[F][1]))
        for j, z in enumerate(zones): f.write('zone\t%d\t%d\t%d\t%s\t%s\n' % (j + 1, z['x'], z['y'], ','.join(z['fs']), '\t'.join(z['n'][l] for l in LANGS)))
        # (each line's last field: where the thing is on its own field (x,z), for the guide)
        for p in places: f.write('place\t%s\t%s\t%d\t%d\t%s\t%s\t%d,%d\n' % (p['k'], p['code'], p['x'], p['y'], p['z'], '\t'.join(p['n'][l] for l in LANGS), p['fx'], p['fz']))
        for s in spots:
            f.write('spot\t%d\t%d\t%s\t%s\t%s\t%s\n' % (s['num'], s['i'], s['z'], ' '.join('%d,%d' % tuple(a) for a in s['al']), '\t'.join(INAME[l].get(s['i'], '') for l in LANGS), ' '.join('%d,%d' % q for q in s['f'])))
        for gr in grottos: f.write('grotto\t%d\t%s\t%d\t%d\t%d,%d\n' % (gr['id'], gr['z'], gr['x'], gr['y'], gr['fx'], gr['fz']))
    log('done')


if __name__ == '__main__':
    try:
        main()
    except Exception:                                       # (what went wrong, kept for the report: game/worldmap/error.txt)
        import traceback, platform
        err = traceback.format_exc()
        print(err, file=sys.stderr)
        try:
            os.makedirs(sys.argv[2], exist_ok=True)
            with open(os.path.join(sys.argv[2], 'error.txt'), 'w', encoding='utf-8') as f:
                f.write('Python %s, numpy %s, %s\n\n%s' % (platform.python_version(), np.__version__, platform.platform(), err))
        except Exception:
            pass
        sys.exit(1)
