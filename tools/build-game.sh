#!/bin/sh
# Turn a Dragon Quest IX ROM into the PC game. Run by BUILD.bat (inside MSYS2,
# UCRT64) or BUILD.sh; also works on Linux with gcc, make, python3 (+ PyYAML) and SDL3.
#
#   tools/build-game.sh <rom.nds>
#
# Everything is made inside this folder:
#   build/   working files (the extracted code, the generated C, objects)
#   game/    the result: dqix.exe and everything it needs, including a copy
#            of the ROM, so the folder can be moved anywhere
set -e
cd "$(dirname "$0")/.."
# RecompLauncher (DQIX_PROGRESS) shows only the last line of a failed build: run
# the build again into build/build.log, and end a failure with one line saying why
if [ -n "$DQIX_PROGRESS" ] && [ -z "$DQIX_LOG" ]; then
    mkdir -p build && rm -f build/build.status && export DQIX_LOG=build/build.log
    { s=0; "${BASH:-sh}" tools/build-game.sh "$@" 2>&1 || s=$?; echo $s > build/build.status; } | tee "$DQIX_LOG" || true
    s=$(cat build/build.status 2>/dev/null); s=${s:-1}; [ "$s" = 0 ] && exit 0
    at=$(sed -n 's/^progress [0-9.]* //p' "$DQIX_LOG" | tail -n 1)     # step()'s titles only, not an optional part's
    # only what came after the last step title or optional part, so an earlier harmless error isn't blamed
    last=$(tr -d '\r' < "$DQIX_LOG" | awk '/^== |optional/ { b = ""; next } !/^progress / { b = b $0 "\n" } END { printf "%s", b }')
    why=$(printf '%s\n' "$last" | grep -iE "error|undefined reference|no space left|no such file|cannot|couldn.t|not found|denied|doesn.t exist" | grep -viE "warning|collect2|^make(\[[0-9]+\])?: \*\*\*|^ *[0-9]* \| " | tail -n 1)     # last: gcc's copy of the source line
    [ -n "$why" ] || why=$(printf '%s\n' "$last" | grep . | tail -n 1)
    echo
    why=$(printf '%s\n' "$why" | sed 's/^ *//' | cut -c1-200)
    echo "BUILD FAILED${at:+ ($at)}: ${why:-no error message} - full log: build/build.log"
    exit "$s"
fi
ROM="$1"
[ -f "$ROM" ] || { echo "No ROM given (or it doesn't exist): $ROM"; exit 1; }
PY=python3; command -v $PY >/dev/null 2>&1 || PY=python
# BUILD.bat only warns when pacman fails: check Python (and gcc, make, SDL3 under
# MSYS2) here, before anything needs them
NEED=; command -v $PY >/dev/null 2>&1 || NEED=" Python"; FIX='Install them, then run this again'
case "$(uname -s)" in MINGW*|MSYS*)
    for t in gcc make; do command -v $t >/dev/null 2>&1 || NEED="$NEED $t"; done
    [ -f /ucrt64/include/SDL3/SDL.h ] && [ -f /ucrt64/bin/SDL3.dll ] || NEED="$NEED SDL3"
    FIX='MSYS2 could not install them: open "MSYS2 UCRT64" from the Start menu, run pacman -Syu (twice if it closes), then try again' ;;
esac
[ -z "$NEED" ] || { echo "Missing build tools:$NEED. $FIX."; exit 1; }
# SDL3: its flags from pkg-config, unless given (BUILD.sh's linux_tools.py, tests)
SDL_CFLAGS="${SDL_CFLAGS-$(pkg-config --cflags sdl3 2>/dev/null || true)}"   # (no pkg-config: none, MSYS2 finds /ucrt64/include)
SDL_LIBS="${SDL_LIBS:-$(pkg-config --libs sdl3 2>/dev/null || echo -lSDL3)}"
# Windows: the DLLs a program needs from MSYS2 (UCRT64), copied beside it in
# game/, and theirs in turn: MSYS2's SDL3.dll needs libiconv-2.dll, which the
# player doesn't have outside MSYS2 (v4.6: "libiconv-2.dll est introuvable")
UCRT=${DQIX_UCRT:-/ucrt64}
OBJDUMP=${OBJDUMP:-objdump}
msys_dlls() {   # msys_dlls <program or DLL in game/>...
    todo="$*"; seen=" "
    while [ -n "$todo" ]; do
        f=${todo%% *}; [ "$f" = "$todo" ] && todo= || todo=${todo#* }
        [ -f "$f" ] || continue
        for d in $($OBJDUMP -p "$f" 2>/dev/null | sed -n 's/^[[:space:]]*DLL Name: *//p' | tr -d '\r'); do
            case "$seen" in *" $d "*) continue ;; esac
            seen="$seen$d "
            [ -f "$UCRT/bin/$d" ] || continue               # Windows' own
            cmp -s "$UCRT/bin/$d" "game/$d" || cp -f "$UCRT/bin/$d" game/ || echo "   $d: not copied (in use?)"
            todo="${todo:+$todo }game/$d"
        done
    done
}
starts_alone() {   # starts_alone <program>: it starts with only Windows' own folders on the PATH
    if [ -n "${DQIX_SELFTEST_PATH:-}" ]; then sys=$DQIX_SELFTEST_PATH
    else w=$(cygpath -u "${SYSTEMROOT:-C:\\Windows}" 2>/dev/null || echo /c/Windows); sys="$w/System32:$w"; fi
    ( PATH=$sys; export PATH; "./$1" --selftest ) >/dev/null 2>&1
}
# a step's title; with DQIX_PROGRESS (BUILD.bat/BUILD.sh --prepare, for RecompLauncher)
# also a "progress <0-1> <step>" line for the launcher's setup screen
step() {    # step <fraction> <title>
    echo "== $2"
    [ -z "$DQIX_PROGRESS" ] || echo "progress $1 $2"
}

# a zipped ROM: the .nds inside it, taken out into build/
case "$ROM" in *.zip|*.ZIP)
    mkdir -p build
    $PY -c 'import sys, zipfile
z = zipfile.ZipFile(sys.argv[1])
n = [i for i in z.namelist() if i.lower().endswith(".nds")]
if not n: sys.exit("No .nds file in " + sys.argv[1])
open(sys.argv[2], "wb").write(z.read(n[0]))' "$ROM" build/rom-from-zip.nds
    ROM=build/rom-from-zip.nds ;;
esac

step 0.1 "Checking the ROM"
# no checksum: any version can be tried. The game code in the header says which it is.
CODE=$(dd if="$ROM" bs=1 skip=12 count=4 2>/dev/null | tr -cd 'A-Za-z0-9') || true
case "$CODE" in
YDQE) echo "   Dragon Quest IX (USA)" ;;
YDQP) echo "   Dragon Quest IX (Europe)" ;;
YDQJ) echo "   Dragon Quest IX (Japan): only the USA and European versions are supported; trying anyway" ;;
"")   echo "   Couldn't read the ROM file: $ROM"
      echo "   Is it still being copied, or open in another program? Is it a OneDrive file that isn't downloaded"
      echo "   (right-click it, Always keep on this device)? Then run this again."
      exit 1 ;;
*)    echo "   This doesn't look like Dragon Quest IX (game code '$CODE'); trying anyway" ;;
esac

step 0.15 "Extracting the game's code"
$PY tools/extract_rom.py "$ROM" build/extract
step 0.2 "Recompiling it to C (about a minute)"
# the symbol map and address lists are the USA version's; region.py moves them for the European one
REGION=$($PY tools/region.py "$ROM" build/extract build/region)
if [ "$REGION" = eur ]; then CFG=build/region; CONFIG=build/region/arm9; else CFG=.; CONFIG=config/usa/arm9; fi
# code compiled for the other version (or before this check existed) doesn't link with this one: start over
if [ "$(cat build/obj/region.txt 2>/dev/null)" != "$REGION" ]; then
    rm -rf build/recomp build/obj/gen
    mkdir -p build/obj && echo "$REGION" > build/obj/region.txt
fi
$PY recomp/build.py --extract build/extract --config $CONFIG --out build/recomp --hle $CFG/hle.txt --interpret $CFG/interpret.txt --patch $CFG/patches.txt --tags $CFG/tags.txt --hooks $CFG/hooks.txt
$PY recomp/arm7.py --extract build/extract --out build/recomp7 --hle hle7.txt

# The program's icon: the game's own (the one the DS menu shows), made from the
# ROM like everything else, so nothing from the game is kept in this project.
# Optional: without it the exe has Windows' plain icon.
make_icon() {    # make_icon <rom> <dir> -> sets RES
    RES=
    mkdir -p "$2"
    if $PY tools/rom_icon.py "$1" "$2/dqix.ico" && command -v windres >/dev/null 2>&1; then
        cat > "$2/dqix.rc" <<'RC'
1 ICON "dqix.ico"
1 VERSIONINFO
FILEVERSION 0,0,0,0
PRODUCTVERSION 0,0,0,0
FILEOS 0x40004
FILETYPE 1
BEGIN
  BLOCK "StringFileInfo"
  BEGIN
    BLOCK "040904B0"
    BEGIN
      VALUE "FileDescription", "Dragon Quest IX"
      VALUE "ProductName", "DQIX Enhanced"
      VALUE "OriginalFilename", "dqix.exe"
    END
  END
  BLOCK "VarFileInfo"
  BEGIN
    VALUE "Translation", 0x409, 1200
  END
END
RC
        if (cd "$2" && windres dqix.rc -O coff -o dqix_res.o); then RES="$2/dqix_res.o"; echo "   icon: the game's own"; fi
    fi
}

step 0.3 "Compiling (the first time takes a while; later builds only redo what changed)"
mkdir -p game
case "$(uname -s)" in
MINGW*|MSYS*)
    # linked in build/, then put in place in one go: Explorer reads the icon of
    # the desktop shortcut from dqix.exe, and reading it while the linker was
    # still writing it left a black square there (cached until Windows forgets)
    EXE=build/pc/dqix.exe
    mkdir -p build/pc
    make_icon "$ROM" build/icon
    # dqixcore.dll: the game again as a library, for the other players' DSes in a session
    make -j"$(nproc)" -f build.mk OS=Windows_NT GEN=build/recomp GEN7=build/recomp7 OBJ=build/obj FRONTEND=sdl OUT="$EXE" CORE=game/dqixcore.dll \
         CFLAGS="-O1 -w" DEFS=-DRECOMP_TRACE SDL_CFLAGS="$SDL_CFLAGS" SDL_LIBS="$SDL_LIBS" \
         LDFLAGS="-static-libgcc -Wl,--stack,67108864" RES="$RES" "$EXE" core
    if ! cmp -s "$EXE" game/dqix.exe; then
        cp "$EXE" game/dqix.exe.new
        mv -f game/dqix.exe.new game/dqix.exe     # two lines: set -e ignores a failure left of &&
        # the shortcuts' icon read again from the new program (Windows 10/11; harmless if missing)
        cmd //c "ie4uinit.exe -show" >/dev/null 2>&1 || true
    fi
    # SDL3.dll beside it, only when it changed (the game left open keeps it
    # locked). The SDL of before v4.5 left in game/ goes; at the top of the
    # folder too once the launcher there no longer needs it (a launcher from
    # an older zip still does: it stays until that launcher is replaced)
    rm -f game/SDL2.dll game/SDL2.dll.broken game/SDL2-before.dll build/SDL2-before.dll 2>/dev/null || true
    if [ -f SDL2.dll ] && [ -f "DQIX Launcher.exe" ] && ! $OBJDUMP -p "DQIX Launcher.exe" 2>/dev/null | grep -qi "DLL Name: SDL2.dll"; then
        $OBJDUMP -p "DQIX Launcher.exe" 2>/dev/null | grep -qi "DLL Name: SDL3.dll" && rm -f SDL2.dll SDL2.dll.broken 2>/dev/null || true
    fi
    [ ! -f game/SDL3.dll ] || cp -f game/SDL3.dll build/SDL3-before.dll    # the one the game ran on, to put back
    cmp -s "$UCRT/bin/SDL3.dll" game/SDL3.dll || cp "$UCRT/bin/SDL3.dll" game/
    msys_dlls game/dqix.exe
    # the game must start (every way of updating comes through here: the
    # launcher, the game's own updater, BUILD.bat): --selftest returns at once
    # once its DLLs load, tested OUTSIDE MSYS2 (only Windows' own folders on
    # the PATH), as the player starts it. A new SDL3.dll that doesn't load
    # (v4.2's 0xc0000142 was such a DLL): the one from before goes back
    if ! starts_alone game/dqix.exe; then
        echo "The game doesn't start with the new SDL3.dll: putting back the one from before"
        [ ! -f build/SDL3-before.dll ] || cp -f build/SDL3-before.dll game/SDL3.dll
        msys_dlls game/dqix.exe
        starts_alone game/dqix.exe || { echo "error: the game doesn't start (a DLL beside it doesn't load: SDL3.dll or one it needs)"; exit 1; }
    fi ;;
*)
    EXE=game/dqix
    # no make (SteamOS on the Steam Deck): tools/build_nomake.py does build.mk's work
    MK="make -j$(nproc) -f build.mk"
    command -v make >/dev/null 2>&1 || MK="$PY tools/build_nomake.py"
    # SDL3 from Steam's folder (linux_tools.py: none in the system): a copy
    # beside the game, found there by the game and the launcher ($ORIGIN)
    RP=; RPMK=
    if [ -n "$DQIX_SDL3_SO" ]; then
        mkdir -p game && cp -f "$DQIX_SDL3_SO" game/libSDL3.so.0
        RP='-Wl,-rpath,$ORIGIN'; RPMK='-Wl,-rpath,\$$ORIGIN'   # (make: $$, then the recipe's shell: \$)
    fi
    case "$MK" in make*) LDF="$RPMK" ;; *) LDF="$RP" ;; esac
    LDF="$LDF ${DQIX_LDFLAGS:-}"                 # (linux_tools.py: Zig and a newer system SDL3)
    $MK GEN=build/recomp GEN7=build/recomp7 OBJ=build/obj FRONTEND=sdl OUT="$EXE" CORE=game/dqixcore.so PIC=-fPIC \
         CFLAGS="-O1 -w" DEFS=-DRECOMP_TRACE SDL_CFLAGS="$SDL_CFLAGS" SDL_LIBS="$SDL_LIBS" LDFLAGS="$LDF" "$EXE" core ;;
esac

step 0.9 "Putting the game folder together"
mkdir -p game/data game/skins game/fonts game/lang
rm -rf game/data/code
cp -r build/extract game/data/code     # the overlays (the game checks which is loaded)
if ! cmp -s "$ROM" game/data/dqix.nds; then cp "$ROM" game/data/dqix.nds; fi
cp skins/*.png skins/*.txt game/skins/ 2>/dev/null || true
cp fonts/*.ttf fonts/*.txt game/fonts/ 2>/dev/null || true             # the HD text's fonts (Graphics > Text font)
cp lang/*.txt game/lang/ 2>/dev/null || true                          # the menus' and messages' translations (Language menu)
rm -rf game/notes && mkdir -p game/notes                              # the release notes, shown after an update (whatsnew.c)
cp release-notes/v*.md game/notes/ 2>/dev/null || true
for l in fr de it es; do [ -d release-notes/$l ] && mkdir -p game/notes/$l && cp release-notes/$l/v*.md game/notes/$l/ 2>/dev/null; done; true
# modern job icons, in the HD texture pack (runtime/hdsprite.h): made from the ROM
# like the program's icon. Optional: without them the game shows its own.
$PY tools/job_icons.py "$ROM" game/textures/jobs || echo "   job icons: not made (optional)"
# the trophies' pictures (runtime/trophies.c): their RetroAchievements badges,
# fetched from the site once, for this computer only (never kept in the project).
# Optional: without them (no Internet) the game shows its cups.
$PY tools/trophy_badges.py game/trophies || echo "   trophy pictures: not fetched (optional)"
# townspeople in 3D (runtime/npc3d.c, Graphics > Townspeople in 3D): made from
# the player's own Dragon Quest VII and/or VIII (3DS), put in rom/3DS (a
# decrypted ROM: .3ds, .cci, .cxi, .cia, or a folder already extracted), or
# folders named in rom/dq7-path.txt and rom/dq8-path.txt; and from this ROM's
# own characters. Remade when those change. Never kept in the project. Optional.
mkdir -p rom/3DS
gamedir() {
    [ -f "rom/$1-path.txt" ] || return 0
    local d; d="$(tr -d '\r' < "rom/$1-path.txt")"
    case "$(uname -s)" in MINGW*|MSYS*) d="$(cygpath -u "$d")" ;; esac
    if [ -d "$d" ]; then echo "$d"; fi
}
DQ7="$(gamedir dq7)"; DQ8="$(gamedir dq8)"
if [ ! -f game/npc3d/map.txt ] || [ -n "$(find tools/npc3d rom/dq7-path.txt rom/dq8-path.txt rom/3DS -newer game/npc3d/map.txt 2>/dev/null)" ]; then
    echo "== Townspeople in 3D (from Dragon Quest VII / VIII / IX)"
    if [ -z "$DQ7" ] || [ -z "$DQ8" ]; then                  # rom/3DS: what the paths don't give
        while read -r g d; do
            case "$g" in dq7) [ -n "$DQ7" ] || DQ7="$d" ;; dq8) [ -n "$DQ8" ] || DQ8="$d" ;; esac
        done <<EOF3DS
$($PY tools/npc3d/rom3ds.py rom/3DS build/npc3d-src)
EOF3DS
    fi
    $PY tools/npc3d/make_all.py "${DQ7:--}" "${DQ8:--}" game/npc3d "$ROM" || echo "   townspeople in 3D: not made (optional; needs Python's numpy)"
fi
# the world map (runtime/worldmap.c, the M key): the game's own model of the
# world drawn from above, with the places, regions, gathering spots and treasure
# map grottos, made from this ROM (and its HD textures when the pack is there).
# Remade when the tools or the ROM change, or once the HD pack has come. Never
# kept in the project. Optional.
WMHD=""; [ -d game/textures/hd-pack ] && WMHD=game/textures/hd-pack
if [ ! -f game/worldmap/worldmap.txt ] || [ -n "$(find tools/worldmap "$ROM" -newer game/worldmap/worldmap.txt 2>/dev/null)" ] \
   || { [ -n "$WMHD" ] && [ ! -f game/worldmap/hd ]; }; then
    echo "== World map (from the ROM)"
    if $PY tools/worldmap/make_worldmap.py "$ROM" game/worldmap $WMHD; then
        if [ -n "$WMHD" ]; then : > game/worldmap/hd; else rm -f game/worldmap/hd; fi
    else
        echo "   world map: not made (optional; needs Python's numpy)"
    fi
fi
# the same plaques for the modern Equip screen (runtime/frontend_sdl.c equip_pieces:
# the bar, the card) and the jobs' coats of arms for the shop's wall; its backdrop, ui/equip-shop.png, if there
mkdir -p game/ui/jobs game/ui/crests && cp tools/job_icons_plate/*.png game/ui/jobs/ 2>/dev/null || true
cp tools/job_crests/*.png game/ui/crests/ 2>/dev/null || true
[ -f game/ui/equip-shop.png ] || cp tools/ui/equip-shop.png game/ui/ 2>/dev/null || true
# HD textures for the whole game, without playing through it: where Real-ESRGAN
# is installed (game/textures-hd-outil), textures-rom takes every 3D texture out
# of the ROM into textures/dump (once per ROM), then textures-hd makes their HD
# versions in the background (only the ones the pack doesn't have yet).
case "$(uname -s)" in MINGW*|MSYS*)
    for t in textures-rom textures-hd; do
        if [ "tools/$t.c" -nt "game/$t.exe" ]; then gcc -O2 -I runtime -o "game/$t.exe" "tools/$t.c" -lm || echo "   $t.exe: not rebuilt (optional)"; fi
    done
    if [ -d game/textures-hd-outil ] && [ -f game/textures-rom.exe ]; then
        ./game/textures-rom.exe --auto || echo "   HD textures from the ROM: not made (optional)"
    fi
    # the HD pack (FatalPixels textures, SeedVR2 movies): hd-pack.exe, which the
    # game starts in the background to download and install it (tools/hd-pack.c;
    # Graphics > Download the HD pack). Built every time, for everyone.
    if [ ! -f game/hd-pack.exe ] || [ tools/hd-pack.c -nt game/hd-pack.exe ] || [ tools/hdpack_core.h -nt game/hd-pack.exe ] || [ runtime/hdpack.h -nt game/hd-pack.exe ]; then
        gcc -O2 -municode -I tools -o game/hd-pack.exe tools/hd-pack.c -lbcrypt -lwinhttp || echo "   hd-pack.exe: not rebuilt (optional: no HD pack download)"
    fi ;;
esac
# the launcher (launcher/):
# dqix started with no arguments hands over to it. Optional: without it the
# game starts as before. It may be running (it starts this build for an
# update): a running .exe can be renamed but not overwritten, so the old one
# becomes dqix-launcher.old and the new one is put in its place.
mkdir -p build/pc
case "$(uname -s)" in
MINGW*|MSYS*) LX=dqix-launcher.exe; LFLAGS="-lwinhttp -lcomdlg32 -mwindows ${RES:-}" ;;   # RES: the game's icon (make_icon)
*)            LX=dqix-launcher;     LFLAGS="${RP:-} ${DQIX_LDFLAGS:-}" ;;
esac
# the launcher's compile line, built word by word (no eval of the whole line):
# CC and SDL's flags named in DQIX_QUOTED were written by linux_tools.py as words
# quoted for a shell (on the Steam Deck: Zig in the game's folder, whose path may
# have spaces: "Recomp Launcher"), read back whole; the others (gcc, pkg-config,
# MSYS2 on Windows) split at spaces as always, a path's \ and ( ) left as they are
# shellcheck disable=SC2086
launcher_cc() {
    set -f                                                       # (no * ? [ expanded in the flags)
    set -- "$@" -std=c99 -D_DEFAULT_SOURCE -O2 -I launcher -I runtime -o "build/pc/$LX" $LSRC
    for v in SDL_CFLAGS SDL_LIBS; do
        eval "w=\${$v-}"
        case " ${DQIX_QUOTED-} " in *" $v "*) eval "set -- \"\$@\" $w" ;; *) set -- "$@" $w ;; esac
    done
    set -- "$@" $LFLAGS -lm
    case " ${DQIX_QUOTED-} " in
    *" CC "*) eval "set -- ${CC:-gcc} \"\$@\"" ;;
    *)        set -- ${CC:-gcc} "$@" ;;
    esac
    set +f
    "$@"
}
LSRC="$(echo launcher/*.c) runtime/update.c runtime/controls.c runtime/uitext.c"
if launcher_cc; then
    if ! cmp -s build/pc/$LX game/$LX; then
        # copied whole first, then two renames (the old one to .old); a failure
        # here (an old .old still locked) never stops the game's build
        { cp build/pc/$LX game/$LX.new && { [ ! -f game/$LX ] || mv -f game/$LX game/dqix-launcher.old; } && mv -f game/$LX.new game/$LX; } \
            || echo "   $LX: not replaced (optional: the one there stays)"
    fi
    case "$(uname -s)" in MINGW*|MSYS*)
        msys_dlls "game/$LX"
        starts_alone "game/$LX" || echo "   $LX: doesn't start on its own (optional: dqix starts the game directly)" ;;
    esac
else
    echo "   $LX: not built (optional: dqix starts the game directly)"
fi
# optional files: the built-in Wi-Fi server's downloads and DQVC schedule
for src in extras/wfc wfc; do
    for g in "$src"/*/; do
        [ -f "$g/_list.txt" ] || continue
        mkdir -p "game/wfc/$(basename "$g")" && cp "$g"* "game/wfc/$(basename "$g")/"
    done
done
# DQVC's news: the one message that survives (Nintendo's last), from the fans'
# archive of Nintendo's download server. The quests and DQVC's sales are
# built into the game; the news is Square Enix's text, so it is fetched, not kept here.
if [ "$REGION" = eur ]; then GC=YDQP; NEWS=infomes_45.bin; else GC=YDQE; NEWS=infomes_47.bin; fi
if [ ! -f game/wfc/$GC/$NEWS ]; then
    mkdir -p game/wfc/$GC
    if curl -fsSL --max-time 30 -o game/wfc/$GC/$NEWS \
         https://raw.githubusercontent.com/InternalLoss/DLS1-Files/master/$GC/$NEWS; then
        echo "   DQVC news: fetched"
    else
        rm -f game/wfc/$GC/$NEWS; echo "   DQVC news: not fetched (optional; Sellma just has no news)"
    fi
fi
cat > game/play.bat <<'BAT'
@echo off
rem Dragon Quest IX (PC). Keys: arrows = D-pad, X = A, Z = B, S = X, A = Y, Q = L, W = R,
rem Enter = START, Right Shift = SELECT, mouse = touch screen, Tab = fast forward.
rem Every setting is in the menu bar at the top of the window.
cd /d "%~dp0"
dqix.exe data\dqix.nds data\code 0 1 dqix.sav
if errorlevel 1 pause
BAT
cat > game/play.sh <<'SH'
#!/bin/sh
cd "$(dirname "$0")" && exec ./dqix data/dqix.nds data/code 0 1 dqix.sav
SH
chmod +x game/play.sh
echo
[ -z "$DQIX_PROGRESS" ] || echo "progress 1 Done"
case "$(uname -s)" in MINGW*|MSYS*) echo "== Done. The game is in the 'game' folder: double-click dqix.exe." ;; *) echo "== Done. The game is in the 'game' folder: run play.sh." ;; esac
