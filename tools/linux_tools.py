#!/usr/bin/env python3
# Copyright (C) 2026 recompsmith. SPDX-License-Identifier: GPL-3.0-or-later
"""The build tools BUILD.sh needs that this Linux doesn't have, fetched into
build/linux-tools/ for this folder only (nothing installed in the system, no
administrator password). It is how the game builds on a Steam Deck, whose
SteamOS has Python and SDL3 but no C compiler, no make and no SDL3 headers.

  tools/linux_tools.py <dir>

Prints shell lines (export ...) for BUILD.sh to run. Each piece is fetched
only when missing, once, and checked against its SHA-256:
  PyYAML     the recompiler reads the symbol map with it (its pure-Python part)
  SDL3       its headers, to compile against the SDL3 the system already has
             (else the one Steam brings, copied beside the game)
  Zig        a C compiler in one folder (about 80 MB), when there's no gcc/cc
"""
import ctypes.util, hashlib, io, os, shutil, stat, subprocess, sys, tarfile, urllib.request, zipfile

D = os.path.abspath(sys.argv[1])
os.makedirs(D, exist_ok=True)

YAML = ("https://files.pythonhosted.org/packages/75/e4/2c27590dfc9992f73aabbeb9241ae20220bd9452df27483b6e56d3975cc5/"
        "PyYAML-6.0.2-cp311-cp311-manylinux_2_17_x86_64.manylinux2014_x86_64.whl",
        "3ad2a3decf9aaba3d29c8f537ac4b243e36bef957511b4766cb0057d32b0be85")
SDL = ("https://github.com/libsdl-org/SDL/releases/download/release-3.4.20/SDL3-3.4.20.tar.gz",
       "f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f")
ZIG = ("https://files.pythonhosted.org/packages/0c/b7/ecfdce6368cc3664d301f7f52db4fe1004aa7da7a12c4a9bf1de534ff6ab/"
       "ziglang-0.13.0-py3-none-manylinux_2_12_x86_64.manylinux2010_x86_64.musllinux_1_1_x86_64.whl",
       "3ce0c9f16547e5d61b32e0d226926e9a2552ef4b91fccf7ab5ea1a623a77824b")


def say(s):
    print(s, file=sys.stderr, flush=True)


def fetch(what, url_sha):
    url, sha = url_sha
    say(f"   downloading {what}...")
    data = urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "dqix-build"}), timeout=120).read()
    if hashlib.sha256(data).hexdigest() != sha:
        sys.exit(f"   {what}: the download is damaged (wrong SHA-256); run BUILD.sh again")
    return data


def have(cmd):
    return shutil.which(cmd) is not None


out = []

# PyYAML: only the .py files (the C speed-up is for one Python version; yaml works without it)
try:
    import yaml  # noqa: F401
except ImportError:
    py = os.path.join(D, "python")
    if not os.path.isfile(os.path.join(py, "yaml", "__init__.py")):
        z = zipfile.ZipFile(io.BytesIO(fetch("PyYAML", YAML)))
        for n in z.namelist():
            if n.startswith("yaml/") and n.endswith(".py"):
                z.extract(n, py)
    out.append(f'export PYTHONPATH="{py}${{PYTHONPATH:+:$PYTHONPATH}}"')

# SDL3: the system's library, with headers from SDL's own source release.
# Not in the system (an older SteamOS): the copy Steam itself brings, put
# beside the game by build-game.sh (DQIX_SDL3_SO)
def pc(args):
    r = subprocess.run("pkg-config " + args, shell=True, capture_output=True, text=True)
    return r.stdout.strip() if r.returncode == 0 else None


def sdl3_usable():
    """pkg-config knows SDL3 and its headers are really there (Linux Mint: a
    sdl3.pc without the headers, so pkg-config answers and the build then
    stops at "SDL3/SDL.h: No such file or directory")"""
    cflags = pc("--cflags sdl3")
    if cflags is None:
        return False
    dirs = [f[2:] for f in cflags.split() if f.startswith("-I")]
    inc = pc("--variable=includedir sdl3")
    if inc:
        dirs.append(inc)
    dirs += ["/usr/include", "/usr/local/include"]
    return any(os.path.isfile(os.path.join(d, "SDL3", "SDL.h")) for d in dirs)


if not sdl3_usable():
    lib = ctypes.util.find_library("SDL3")
    path = None
    if lib:
        for d in ("/usr/lib/x86_64-linux-gnu", "/usr/lib64", "/usr/lib", "/lib/x86_64-linux-gnu", "/lib64", "/lib", "/usr/local/lib"):
            if os.path.exists(os.path.join(d, lib)):
                path = os.path.join(d, lib)
                break
    libdir = pc("--variable=libdir sdl3")                     # (else its sdl3.pc's library; not one in a folder that goes away: /tmp)
    if not path and libdir and not libdir.startswith("/tmp") and os.path.isfile(os.path.join(libdir, "libSDL3.so.0")):
        path = os.path.join(libdir, "libSDL3.so.0")
    steam = None
    if not path:
        home = os.path.expanduser("~")
        for d in (".steam/root/ubuntu12_64", ".steam/steam/ubuntu12_64", ".local/share/Steam/ubuntu12_64",
                  ".steam/root/ubuntu12_64/steam-runtime-sniper", ".local/share/Steam/ubuntu12_64/steam-runtime-sniper"):
            f = os.path.join(home, d, "libSDL3.so.0")
            if os.path.isfile(f):
                path = steam = f
                break
    if not path:
        sys.exit("   SDL3 isn't on this computer: install your distribution's SDL3 package (libsdl3 / sdl3), then run BUILD.sh again")
    inc = os.path.join(D, "SDL3", "include")
    if not os.path.isfile(os.path.join(inc, "SDL3", "SDL.h")):
        t = tarfile.open(fileobj=io.BytesIO(fetch("SDL3's headers", SDL)), mode="r:gz")
        os.makedirs(os.path.join(inc, "SDL3"), exist_ok=True)
        for m in t.getmembers():
            parts = m.name.split("/")
            if len(parts) == 4 and parts[1] == "include" and parts[2] == "SDL3" and m.isfile() and parts[3].endswith(".h"):
                with open(os.path.join(inc, "SDL3", parts[3]), "wb") as f:
                    f.write(t.extractfile(m).read())
    out.append(f'export SDL_CFLAGS="-I{inc} -D_REENTRANT"')
    out.append(f'export SDL_LIBS="{path} -lpthread -ldl"')
    if steam:
        out.append(f'export DQIX_SDL3_SO="{steam}"')

# a C compiler
if not (have("gcc") or have("cc") or have("clang")):
    zig = os.path.join(D, "ziglang", "zig")
    if not os.path.isfile(zig):
        z = zipfile.ZipFile(io.BytesIO(fetch("the Zig C compiler (about 80 MB)", ZIG)))
        for n in z.namelist():
            if n.startswith("ziglang/"):
                z.extract(n, D)
        os.chmod(zig, os.stat(zig).st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)
    # its cache stays in this folder too
    out.append(f'export ZIG_GLOBAL_CACHE_DIR="{D}/zig-cache" ZIG_LOCAL_CACHE_DIR="{D}/zig-cache"')
    out.append(f'export CC="{zig} cc"')
    # Zig 0.13 knows glibc's symbols up to 2.39: a newer system SDL3 (SteamOS
    # with glibc 2.43: log10f@GLIBC_2.43...) is refused at link time though the
    # system has them; the system's libm gives them when the game starts
    out.append('export DQIX_LDFLAGS="-Wl,--allow-shlib-undefined"')
elif not have("gcc"):
    out.append(f'export CC="{"cc" if have("cc") else "clang"}"')

print("\n".join(out))
