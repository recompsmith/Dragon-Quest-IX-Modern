# Copyright (C) 2026 recompsmith, TitanFr199. SPDX-License-Identifier: GPL-3.0-or-later
"""The ROM's files for the world map generator: NARC archives (with their
folders), Level-5 packs (GPC2) and records, DS LZ."""
import os, struct, sys, zlib
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'npc3d'))
import nds  # noqa: E402

le32 = lambda d, o: struct.unpack_from('<I', d, o)[0]
le16 = lambda d, o: struct.unpack_from('<H', d, o)[0]
ROM = None


def open_rom(path):
    global ROM
    ROM = open(path, 'rb').read()


def file(path):
    """bytes of the ROM's file ('data/map/F01.amdj'), or None"""
    return nds.rom_file(ROM, '/' + path.lstrip('/'))


def lz(d, p, size):
    out = bytearray()
    while len(out) < size:
        f = d[p]; p += 1
        for b in range(8):
            if len(out) >= size: break
            if f & (0x80 >> b):
                x = d[p] << 8 | d[p + 1]; p += 2; n = (x >> 12) + 3; dist = (x & 0xfff) + 1
                for _ in range(n):
                    if len(out) >= size: break
                    out.append(out[-dist])
            else:
                out.append(d[p]); p += 1
    return bytes(out)


def unds(b):
    """DS LZ (0x10) compressed -> plain"""
    return lz(b, 4, b[1] | b[2] << 8 | b[3] << 16) if b and b[0] == 0x10 else b


def narc(d):
    """NARC -> {path: bytes}, sub-folders included (flditem.pac has a .svn one,
    which shifts every name in a flat reading)."""
    o = le16(d, 0xc)
    n = le32(d, o + 8); fat = [struct.unpack_from('<II', d, o + 12 + 8 * i) for i in range(n)]
    o += le32(d, o + 4); fnt = o + 8; o += le32(d, o + 4); img = o + 8
    names = {}
    def walk(did, prefix):
        e = fnt + (did & 0xfff) * 8; p = fnt + le32(d, e); fid = le16(d, e + 4)
        while d[p]:
            l = d[p]; nm = d[p + 1:p + 1 + (l & 0x7f)].decode('latin1'); p += 1 + (l & 0x7f)
            if l & 0x80:
                sub = le16(d, p); p += 2; walk(sub, prefix + nm + '/')
            else:
                names[fid] = prefix + nm; fid += 1
    walk(0xf000, '')
    return {names.get(i, str(i)): d[img + s:img + e] for i, (s, e) in enumerate(fat)}


def l5(d, o=0):
    h = le32(d, o); size = h >> 3; p = o + 4; m = h & 7
    if m == 0: return d[p:p + size]
    if m == 1: return lz(d, p, size)
    if m in (2, 3):
        bits = 4 if m == 2 else 8; out = bytearray(); tree = p; q = p + (d[p] + 1) * 2; pos = tree + 1; half = 0
        while len(out) < size:
            w = le32(d, q); q += 4
            for i in range(32):
                if len(out) >= size: break
                bit = (w >> (31 - i)) & 1; node = d[pos]; nxt = (pos & ~1) + (node & 0x3f) * 2 + 2 + bit
                if node & (0x80 >> bit):
                    v = d[nxt]
                    if bits == 8: out.append(v)
                    elif not half: out.append(v & 15); half = 1
                    else: out[-1] |= (v << 4) & 0xff; half = 0
                    pos = tree + 1
                else:
                    pos = nxt
        return bytes(out)
    if m == 4:
        out = bytearray()
        while len(out) < size:
            f = d[p]; p += 1
            if f & 0x80: out += bytes([d[p]]) * ((f & 0x7f) + 3); p += 1
            else: k = (f & 0x7f) + 1; out += d[p:p + k]; p += k
        return bytes(out[:size])
    raise ValueError('l5 mode %d' % m)


class Gpc:
    def __init__(s, d):
        assert d[:4] == b'GPC2'; s.d = d; s.data = le16(d, 10) * 4; s.list = l5(d, 0x14)
        s.names = [n.decode('latin1') for n in l5(d, le16(d, 8) * 4).split(b'\0') if n]
        s.idx = {le32(s.list, i): (s.data + (le32(s.list, i + 4) & 0xffffff) * 4) for i in range(0, len(s.list) - 11, 12)}
    def get(s, name):
        at = s.idx.get(zlib.crc32(name.encode()) & 0xffffffff)
        return None if at is None else l5(s.d, at)


def recs(b):
    """Level-5 record file -> [(tag, [values])]; strings, floats and words."""
    end = le32(b, 4); p = 8; out = []
    while p + 4 <= end:
        tag = le16(b, p); cnt = b[p + 2]
        if tag == 0xffff: break
        nt = (cnt + 3) // 4; q = p + ((3 + nt + 3) & ~3)
        if q + 4 * cnt > len(b): break
        vals = []
        for i in range(cnt):
            t = (b[p + 3 + i // 4] >> (2 * (i % 4))) & 3; v = le32(b, q + 4 * i)
            if t == 2: v = struct.unpack('<f', struct.pack('<I', v))[0]
            elif t == 0:
                e = b.find(b'\0', end + v)
                v = b[end + v:e].decode('latin1') if end + v < len(b) and e >= 0 else v
            vals.append(v)
        out.append((tag, vals)); p = q + 4 * cnt
    return out


def s32(v):
    return v - (1 << 32) if isinstance(v, int) and v >= 1 << 31 else v


def field_files(name, ext):
    """the NARC of data/map/<name>.<ext>, decompressed"""
    r = file('data/map/%s.%s' % (name, ext))
    return {} if r is None else {k: unds(v) for k, v in narc(r).items()}
