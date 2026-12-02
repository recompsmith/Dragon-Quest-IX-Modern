#!/bin/sh
# Copyright (C) 2026 recompsmith. SPDX-License-Identifier: GPL-3.0-or-later
# The launcher's work (launcher/lnch_work.c) on Windows, with
# DQIX_LAUNCHER_HEADLESS=1 (no window) and DQIX_UPDATE_SOURCE (no network):
#   sh tests/launcher/t_work_wine.sh <SDL3 mingw folder: include/SDL3, lib, bin/SDL3.dll>
# Under Wine in a Linux cloud session, or on a GitHub Actions Windows runner
# (MSYS2, DQIX_CI_WINDOWS=1: there tar and robocopy are the real ones). Never on
# a player's PC. Folders made by mktemp -d; a fake BUILD.bat stands for the build.
set -eu
SDL=${1:?usage: t_work_wine.sh <SDL3 mingw folder>}
case "$(uname -s)" in
Linux) WINE=wine; GCC=x86_64-w64-mingw32-gcc; winpath() { winepath -w "$1" 2>/dev/null; } ;;
MINGW*|MSYS*) [ -n "${DQIX_CI_WINDOWS:-}" ] || { echo "t_work_wine.sh: Windows only on a CI runner (DQIX_CI_WINDOWS=1)" >&2; exit 2; }
              WINE=; GCC=gcc; winpath() { cygpath -w "$1"; } ;;
*) echo "t_work_wine.sh: Linux (Wine) or a Windows CI runner" >&2; exit 2 ;;
esac
for t in $GCC $WINE; do command -v $t >/dev/null || { echo "$t missing" >&2; exit 2; }; done
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
T=$(mktemp -d)
case "$T" in /tmp/?*) ;; *) echo "unexpected temp folder $T" >&2; exit 2 ;; esac
trap 'rm -rf -- "$T"' EXIT INT TERM
export WINEDEBUG=-all
unset TMPDIR   # Wine 9.0 aborts at start (free(): invalid pointer) with it set in the cloud container
$GCC -std=c99 -O1 -I "$ROOT/launcher" -I "$ROOT/runtime" -I "$SDL/include" \
    -o "$T/dqix-launcher.exe" "$ROOT"/launcher/*.c "$ROOT/runtime/update.c" "$ROOT/runtime/controls.c" "$ROOT/runtime/uitext.c" -L "$SDL/lib" -lSDL3 -lwinhttp -lcomdlg32 -lm
printf 'int main(void){return 0;}\n' > "$T/okgame.c"
$GCC -o "$T/okgame.exe" "$T/okgame.c"
fails=0
set +e   # every case runs and is counted, even under a shell whose set -e stops at a failed && list
check() { if [ "$1" = 0 ]; then echo "ok   $2"; else echo "FAIL $2"; sed 's/^/     /' "$T/out.txt"; fails=$((fails + 1)); fi; }

# a project: runtime/version.h, BUILD.bat (fake), game/ with the launcher
project() {   # project <name> <local version> <BUILD.bat exit code>
    P="$T/$1"; mkdir -p "$P/runtime" "$P/game/data" "$P/game/notes"
    printf '#pragma once\n#define DQIX_VERSION "%s"\n' "$2" > "$P/runtime/version.h"
    printf '@echo off\r\necho %%2> build-rom-arg.txt\r\nif not exist "%%~2" (echo BUILD FAILED ^(rom^): no ROM at %%2& exit /b 2)\r\necho progress 0.1 Checking the ROM\r\necho progress 0.5 Compiling\r\nif "%s"=="0" (copy /y okgame.exe game\\dqix.exe >nul& (if not exist game\\data\\dqix.nds copy /y "%%~2" game\\data\\dqix.nds >nul)& echo progress 1 Done& exit /b 0)\r\necho BUILD FAILED (compiling): gcc missing\r\nexit /b 1\r\n' "$3" > "$P/BUILD.bat"
    cp "$T/dqix-launcher.exe" "$SDL/bin/SDL3.dll" "$P/game/"
    cp "$T/okgame.exe" "$P/"     # what the fake build puts in game/: a program that starts (the launcher tests it after a build)
    echo rom > "$P/game/data/dqix.nds"
    printf 'hd_pack_download = 0\r\n' > "$P/game/settings.ini"
    printf 'Dragon Quest IX Modern v3.2: install fixed.\n' > "$P/game/notes/v3.2.md"
}
source_at() {  # the "GitHub" the launcher sees: stable at <version>
    S="$T/src-$1"; mkdir -p "$S/stable/runtime" "$S/main/runtime"
    printf '#define X\n#define DQIX_VERSION "%s"\n' "$1" > "$S/stable/runtime/version.h"
    printf '#define X\n#define DQIX_VERSION "%s-nightly1"\n' "$1" > "$S/main/runtime/version.h"
    printf '[{"tag_name":"v3.2","name":"v3.2","draft":false,"prerelease":false,"published_at":"2026-11-22T10:00:00Z"}]' > "$S/releases.json"
}
launch() { (cd "$1/game" && DQIX_LAUNCHER_HEADLESS=1 DQIX_UPDATE_SOURCE=$(winpath "$2") $WINE ./dqix-launcher.exe > "$T/out.txt" 2>&1); }
launch_rom() { (cd "$1/game" && DQIX_LAUNCHER_HEADLESS=1 DQIX_LAUNCHER_ROM="$3" DQIX_UPDATE_SOURCE=$(winpath "$2") $WINE ./dqix-launcher.exe > "$T/out.txt" 2>&1); }

# not built yet, nothing newer: the build runs, PLAY lights up, the news comes from "GitHub"
source_at v3.2; project p1 v3.2 0
set +e; launch "$T/p1" "$T/src-v3.2"; r=$?
[ "$r" = 0 ] && grep -q "update=skipped build=done pack=skipped online=1 can_play=1" "$T/out.txt" && grep -q "news: v3.2 2026-11-22 Install fixed." "$T/out.txt"
check $? work_builds_when_not_built

# the build fails: its BUILD FAILED line is shown, PLAY stays off
project p2 v3.2 1
set +e; launch "$T/p2" "$T/src-v3.2"; r=$?
[ "$r" = 1 ] && grep -q "build=failed" "$T/out.txt" && grep -q "BUILD FAILED (compiling): gcc missing" "$T/out.txt"
check $? work_build_failure_shown

# the release zip's launcher, in the project folder (no launcher in game/ yet): it works in
# game/, and PLAY starts game\dqix.exe there (it looked next to itself: "error 2")
project p8 v3.2 0; rm -f "$T/p8/game/dqix-launcher.exe"; cp "$T/dqix-launcher.exe" "$SDL/bin/SDL3.dll" "$T/p8/"
printf '#include <stdio.h>\nint main(int argc,char**argv){(void)argv;if(argc>1)return 0;FILE*f=fopen("played.txt","w");if(f){fputs("played",f);fclose(f);}return 0;}\n' > "$T/fakegame.c"
$GCC -o "$T/p8/game/dqix.exe" "$T/fakegame.c"
set +e; (cd "$T/p8" && DQIX_LAUNCHER_HEADLESS=1 DQIX_LAUNCHER_PLAY=1 DQIX_UPDATE_SOURCE=$(winpath "$T/nowhere") $WINE ./dqix-launcher.exe > "$T/out.txt" 2>&1)
for i in 1 2 3 4 5 6 7 8 9 10; do [ -f "$T/p8/game/played.txt" ] && break; sleep 1; done
grep -q "can_play=1" "$T/out.txt" && grep -q "play=started" "$T/out.txt" && [ -f "$T/p8/game/played.txt" ]
check $? work_root_launcher_plays_the_game_folder

# offline (no source): a built game can be played
project p3 v3.2 0; echo x > "$T/p3/game/dqix.exe"
set +e; launch "$T/p3" "$T/nowhere"; r=$?
[ "$r" = 0 ] && grep -q "online=0 can_play=1" "$T/out.txt"
check $? work_offline_complete_can_play

# a newer stable: downloaded and put in place (update\launcher-apply.bat: robocopy and tar,
# which Wine may not have: then the test says so instead of failing)
source_at v3.3
mkdir -p "$T/zip/DQIX-PC/runtime" "$T/zip/DQIX-PC/game"; cp "$T/p1/BUILD.bat" "$T/zip/DQIX-PC/"; printf '#define DQIX_VERSION "v3.3"\n' > "$T/zip/DQIX-PC/runtime/version.h"
echo "settings from the update: must never land" > "$T/zip/DQIX-PC/game/settings.ini"   # a commit that ships game/ files
(cd "$T/zip" && zip -qr "$T/src-v3.3/stable.zip" DQIX-PC)
project p4 v3.2 0; echo x > "$T/p4/game/dqix.exe"
echo "the player's save" > "$T/p4/game/dqix.sav"; cp "$T/p4/game/settings.ini" "$T/settings-before.ini"
set +e; launch "$T/p4" "$T/src-v3.3"; r=$?
if [ -n "$WINE" ] && grep -qi "tar\|robocopy" "$T/out.txt" && grep -q "update=failed" "$T/out.txt"; then
    echo "skip work_update_then_build (Wine has no tar/robocopy: check on Windows)"
else
    [ "$r" = 0 ] && grep -q "update=done build=done" "$T/out.txt" && [ -f "$T/p4/update/previous/BUILD.bat" ] && [ -f "$T/p4/update/rollback.bat" ] && grep -q v3.3 "$T/p4/runtime/version.h"
    check $? work_update_then_build
    # the player's save and settings: untouched by the update (robocopy /XD game)
    [ "$(cat "$T/p4/game/settings.ini")" = "$(cat "$T/settings-before.ini")" ] && grep -q "the player's save" "$T/p4/game/dqix.sav"
    check $? work_update_keeps_saves_and_settings
fi

# an update download cut short (launcher closed, power cut) left a damaged zip: it goes, and the
# next run plays (a broken download blocks Modern for that run, like a network failure)
project p6 v3.2 0; echo x > "$T/p6/game/dqix.exe"; mkdir -p "$T/p6/update"; printf 'PK\003\004cut' > "$T/p6/update/download.zip"
set +e; launch "$T/p6" "$T/src-v3.2"; r1=$?; launch "$T/p6" "$T/src-v3.2"; r2=$?
if [ -n "$WINE" ] && grep -qi "robocopy\|tar" "$T/out.txt" && [ -f "$T/p6/update/download.zip" ]; then
    echo "skip work_damaged_update_zip_recovers (Wine has no tar/robocopy: check on Windows)"
else
    [ ! -f "$T/p6/update/download.zip" ] && [ "$r2" = 0 ] && grep -q "can_play=1" "$T/out.txt"
    check $? work_damaged_update_zip_recovers
fi

# a run cut after the copy-over, before its build: the next one puts the update in place again
# ("resume") without making a new backup: update/previous stays the version to go back to
project p7 v3.2 0; echo x > "$T/p7/game/dqix.exe"; mkdir -p "$T/p7/update/previous"
cp "$T/src-v3.3/stable.zip" "$T/p7/update/download.zip"
printf 'v3.3' > "$T/p7/update/download-version.txt"          # (what the launcher notes when it downloads)
echo "The copy of the version before this update is whole." > "$T/p7/update/previous/backup-whole.txt"
echo "the version before" > "$T/p7/update/previous/marker.txt"
launch "$T/p7" "$T/src-v3.3"; r=$?
if [ -n "$WINE" ] && grep -qi "robocopy\|tar" "$T/out.txt" && grep -q "update=failed" "$T/out.txt"; then
    echo "skip work_resume_keeps_the_rollback_copy (Wine has no tar/robocopy: check on Windows)"
else
    [ "$r" = 0 ] && grep -q "update=done build=done" "$T/out.txt" && grep -q "the version before" "$T/p7/update/previous/marker.txt" \
        && [ ! -f "$T/p7/update/download.zip" ] && grep -q v3.3 "$T/p7/runtime/version.h"
    check $? work_resume_keeps_the_rollback_copy
fi

# stuck since v4.5: an older zip waits (no version noted: from before v4.8), its build never
# worked, and every launch resumed it. A newer one is out: the old zip goes, the new one comes
project p20 v3.2 0; echo x > "$T/p20/game/dqix.exe"; mkdir -p "$T/p20/update/previous"
(cd "$T/zip" && sed -i 's/v3.3/v3.2/' DQIX-PC/runtime/version.h && zip -qr "$T/old.zip" DQIX-PC && sed -i 's/v3.2/v3.3/' DQIX-PC/runtime/version.h)
cp "$T/old.zip" "$T/p20/update/download.zip"
echo "The copy of the version before this update is whole." > "$T/p20/update/previous/backup-whole.txt"
set +e; launch "$T/p20" "$T/src-v3.3"; r=$?
grep -q "update waiting (version unknown) is older than v3.3: dropped" "$T/out.txt" && ! cmp -s "$T/old.zip" "$T/p20/update/download.zip"
check $? work_stale_update_zip_dropped
if [ -n "$WINE" ] && grep -qi "robocopy\|tar" "$T/out.txt" && grep -q "update=failed" "$T/out.txt"; then
    echo "skip work_stale_update_zip_replaced_by_the_new (Wine has no tar/robocopy: check on Windows)"
else
    [ "$r" = 0 ] && grep -q "update=done build=done" "$T/out.txt" && grep -q v3.3 "$T/p20/runtime/version.h" && [ ! -f "$T/p20/update/download.zip" ]
    check $? work_stale_update_zip_replaced_by_the_new
fi

# the launcher updates itself first, from the release out (lnch_self.c): the release's Windows
# zip holds DQIX-PC/DQIX Launcher.exe and SDL3.dll; the new one must start (--selftest), takes the
# root launcher's place and is started. (Windows' tar unpacks it: Wine has none, the CI checks)
source_at v9.9
printf '#include <stdio.h>\n#include <string.h>\nint main(int c,char**v){if(c>1&&!strcmp(v[1],"--selftest"))return 0;FILE*f=fopen("new-launcher-ran.txt","w");if(f){fputs("ran",f);fclose(f);}return 0;}\n' > "$T/newlnch.c"
mkdir -p "$T/rel/DQIX-PC"; $GCC -o "$T/rel/DQIX-PC/DQIX Launcher.exe" "$T/newlnch.c"; cp "$SDL/bin/SDL3.dll" "$T/rel/DQIX-PC/"
(cd "$T/rel" && zip -qr "$T/src-v9.9/Dragon-Quest-IX-Modern-v9.9-Windows-x64.zip" DQIX-PC)
project p21 v3.2 0; cp "$T/dqix-launcher.exe" "$T/p21/DQIX Launcher.exe"; cp "$SDL/bin/SDL3.dll" "$T/p21/"
set +e; (cd "$T/p21" && DQIX_LAUNCHER_HEADLESS=1 DQIX_UPDATE_SOURCE=$(winpath "$T/src-v9.9") $WINE "./DQIX Launcher.exe" > "$T/out.txt" 2>&1)
for i in 1 2 3 4 5 6 7 8 9 10; do [ -f "$T/p21/new-launcher-ran.txt" ] && break; sleep 1; done
if [ -n "$WINE" ] && grep -q "couldn't unpack" "$T/out.txt"; then
    echo "skip work_launcher_updates_itself_first (Wine has no tar: check on Windows)"
else
    grep -q "updated itself to v9.9" "$T/out.txt" && cmp -s "$T/p21/DQIX Launcher.exe" "$T/rel/DQIX-PC/DQIX Launcher.exe" && [ -f "$T/p21/new-launcher-ran.txt" ]
    check $? work_launcher_updates_itself_first
fi
# a release whose launcher doesn't start: ours stays, untouched
printf '#include <windows.h>\nBOOL WINAPI DllMain(HINSTANCE h,DWORD r,LPVOID p){(void)h;(void)p;return r!=DLL_PROCESS_ATTACH;}\n__declspec(dllexport) int SDL_Init(int f){return f;}\n' > "$T/badsdl.c"
rm -rf "$T/rel2"; mkdir -p "$T/rel2/DQIX-PC"; $GCC -shared -o "$T/rel2/DQIX-PC/SDL3.dll" "$T/badsdl.c"
printf '__declspec(dllimport) int SDL_Init(int);\nint main(void){return SDL_Init(0);}\n' > "$T/badlnch.c"; $GCC -o "$T/rel2/DQIX-PC/DQIX Launcher.exe" "$T/badlnch.c" "$T/rel2/DQIX-PC/SDL3.dll"
rm -f "$T/src-v9.9/Dragon-Quest-IX-Modern-v9.9-Windows-x64.zip"; (cd "$T/rel2" && zip -qr "$T/src-v9.9/Dragon-Quest-IX-Modern-v9.9-Windows-x64.zip" DQIX-PC)
project p22 v3.2 0; cp "$T/dqix-launcher.exe" "$T/p22/DQIX Launcher.exe"; cp "$SDL/bin/SDL3.dll" "$T/p22/"
set +e; (cd "$T/p22" && DQIX_LAUNCHER_HEADLESS=1 DQIX_UPDATE_SOURCE=$(winpath "$T/src-v9.9") $WINE "./DQIX Launcher.exe" > "$T/out.txt" 2>&1)
if [ -n "$WINE" ] && grep -q "couldn't unpack" "$T/out.txt"; then
    echo "skip work_launcher_keeps_itself_if_the_new_one_fails (Wine has no tar: check on Windows)"
else
    grep -q "the new launcher doesn't start" "$T/out.txt" && cmp -s "$T/p22/DQIX Launcher.exe" "$T/dqix-launcher.exe" && cmp -s "$T/p22/SDL3.dll" "$SDL/bin/SDL3.dll"
    check $? work_launcher_keeps_itself_if_the_new_one_fails
fi

# first launch: no ROM copy yet: it waits for one (PLAY off), then builds from the chosen file
project p5 v3.2 0; rm -f "$T/p5/game/data/dqix.nds"
set +e; launch "$T/p5" "$T/src-v3.2"; r=$?
[ "$r" = 1 ] && grep -q "can_play=0" "$T/out.txt" && grep -qi "ROM" "$T/out.txt"
check $? work_first_launch_waits_for_rom
mkdir -p "$T/my roms & co"; echo rom > "$T/my roms & co/Dragon Quest IX (E).nds"
set +e; launch_rom "$T/p5" "$T/src-v3.2" "$(winpath "$T/my roms & co/Dragon Quest IX (E).nds")"; r=$?
[ "$r" = 0 ] && grep -q "build=done" "$T/out.txt" && [ -f "$T/p5/rom/dq9-rom.nds" ] && [ -f "$T/p5/game/data/dqix.nds" ] && grep -q 'rom\\dq9-rom.nds' "$T/p5/build-rom-arg.txt"
check $? work_first_build_from_rom

# A DLL that doesn't load (as v4.2's MSYS2 sdl2-compat SDL2.dll without SDL3.dll,
# 0xc0000142): a stand-in SDL3.dll whose DllMain says no, and a game that needs SDL3
printf '#include <windows.h>\n__declspec(dllexport) int SDL_GetVersion(void){return 1;}\nBOOL WINAPI DllMain(HINSTANCE h,DWORD r,LPVOID p){(void)h;(void)p;return r!=DLL_PROCESS_ATTACH;}\n' > "$T/bad.c"
mkdir -p "$T/bad"; $GCC -shared -o "$T/bad/SDL3.dll" "$T/bad.c"
printf '__declspec(dllimport) int SDL_GetVersion(void);\nint main(void){return SDL_GetVersion() > 0 ? 0 : 1;}\n' > "$T/sdlgame.c"
$GCC -o "$T/sdlgame.exe" "$T/sdlgame.c" "$SDL/bin/SDL3.dll"

# the build puts it in game/ (renamed aside, as a DLL in use can be): the launcher's test
# after the build sees the game doesn't start and puts its own working SDL3.dll there
project p9 v3.2 0; rm -f "$T/p9/game/dqix.exe"; cp "$T/sdlgame.exe" "$T/p9/okgame.exe"; cp "$T/bad/SDL3.dll" "$T/p9/bad-SDL3.dll"
sed -i 's/copy \/y okgame.exe game\\dqix.exe >nul/copy \/y okgame.exe game\\dqix.exe >nul\& move \/y game\\SDL3.dll game\\SDL3-in-use.dll >nul\& copy \/y bad-SDL3.dll game\\SDL3.dll >nul/' "$T/p9/BUILD.bat"
set +e; launch "$T/p9" "$T/src-v3.2"; r=$?
[ "$r" = 0 ] && grep -q "build=done" "$T/out.txt" && grep -q "doesn't start" "$T/out.txt" && grep -q "replaced by a working one" "$T/out.txt" \
    && cmp -s "$T/p9/game/SDL3.dll" "$SDL/bin/SDL3.dll" && cmp -s "$T/p9/game/SDL3.dll.broken" "$T/bad/SDL3.dll"
check $? work_build_puts_back_a_dll_that_loads

# the release zip's launcher (the rescuer), the game folder's launcher not starting
# (that DLL beside it): its own SDL3.dll goes there, and it is handed over to
project p10 v3.2 0; cp "$T/dqix-launcher.exe" "$SDL/bin/SDL3.dll" "$T/p10/"; cp "$T/bad/SDL3.dll" "$T/p10/game/SDL3.dll"
set +e; (cd "$T/p10" && DQIX_LAUNCHER_HEADLESS=1 DQIX_UPDATE_SOURCE=$(winpath "$T/src-v3.2") $WINE ./dqix-launcher.exe > "$T/out.txt" 2>&1)
grep -q "replaced by a working one" "$T/out.txt" && cmp -s "$T/p10/game/SDL3.dll" "$SDL/bin/SDL3.dll" && cmp -s "$T/p10/game/SDL3.dll.broken" "$T/bad/SDL3.dll"
check $? work_rescuer_puts_a_working_dll_and_hands_over

[ "$fails" = 0 ] && echo "all passed" || { echo "$fails failed"; exit 1; }
