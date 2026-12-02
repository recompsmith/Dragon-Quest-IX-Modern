/* Copyright (C) 2026 recompsmith, TitanFr199. SPDX-License-Identifier: GPL-3.0-or-later */
/* The launcher updates itself first, from the latest release, before anything
 * else (lnch_self.h): whatever state the game, its build or an update is in,
 * a launcher with a bug that blocks players (v4.5's update that never built,
 * resumed at every launch) is replaced by the fixed one as soon as it is out.
 *
 * Windows: the release's Windows zip (DQIX-PC/DQIX Launcher.exe and SDL3.dll)
 * is downloaded next to this program, unpacked with Windows' tar, its
 * launcher must start (--selftest), then it takes this program's place (this
 * one renamed .old, as a running program can be) with its SDL3.dll, and is
 * started; the .old files go at its next start. Any failure: this launcher
 * goes on as before. Not when updates are turned off (update_check = 0). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lnch_self.h"
#include "update.h"
#include "version.h"

#ifdef _WIN32
#include <windows.h>

static int run_wait(wchar_t* cmd, const wchar_t* cwd, DWORD ms, DWORD* code) {
    STARTUPINFOW si; memset(&si, 0, sizeof si); si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    UINT em = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);   /* no error window for a DLL that won't load */
    int ok = CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, cwd, &si, &pi);
    SetErrorMode(em);
    if (!ok) return 0;
    CloseHandle(pi.hThread);
    int done = WaitForSingleObject(pi.hProcess, ms) == WAIT_OBJECT_0 && GetExitCodeProcess(pi.hProcess, code);
    if (!done) TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hProcess);
    return done;
}

/* updates turned off in settings.ini (beside us, or in game/) */
static int updates_off(void) {
    const char* files[] = {"settings.ini", "game\\settings.ini"};
    for (int i = 0; i < 2; i++) {
        FILE* f = fopen(files[i], "rb");
        if (!f) continue;
        char l[256]; int off = 0;
        while (fgets(l, sizeof l, f)) {
            char* p = l; while (*p == ' ' || *p == '\t') p++;
            if (!strncmp(p, "update_check", 12)) { p += 12; while (*p == ' ' || *p == '\t' || *p == '=') p++; off = *p == '0'; }
        }
        fclose(f);
        if (off) return 1;
    }
    return 0;
}

int lnch_self_update(void) {
    wchar_t me[MAX_PATH], dir[MAX_PATH], old[MAX_PATH + 8], sdl[MAX_PATH + 16], sdl_old[MAX_PATH + 24];
    DWORD n = GetModuleFileNameW(NULL, me, MAX_PATH);
    if (!n || n >= MAX_PATH) return 0;
    wcscpy(dir, me);
    wchar_t* s = wcsrchr(dir, L'\\'); if (!s) return 0; *s = 0;
    _snwprintf(old, MAX_PATH + 8, L"%ls.old", me);
    _snwprintf(sdl, MAX_PATH + 16, L"%ls\\SDL3.dll", dir);
    _snwprintf(sdl_old, MAX_PATH + 24, L"%ls\\SDL3.dll.old", dir);
    DeleteFileW(old); DeleteFileW(sdl_old);                     /* left by the last self-update */
    wchar_t rm[MAX_PATH * 2 + 64]; DWORD rc;
    _snwprintf(rm, MAX_PATH * 2 + 64, L"cmd.exe /c if exist launcher-update rmdir /s /q launcher-update");
    run_wait(rm, dir, 10000, &rc);                               /* its download and unpacked files */
    if (getenv("DQIX_LAUNCHER_SELFUPDATED") || getenv("DQIX_LAUNCHER_NOSELF")) return 0;
    if (updates_off()) return 0;

    UpdateInfo u; update_check_now(&u);
    if (!u.stable[0] || !update_newer(u.stable, DQIX_VERSION)) return 0;   /* offline, or already the latest (or newer: nightly) */

    char asset[128], zip[MAX_PATH + 32], err[160] = "";
    snprintf(asset, sizeof asset, "Dragon-Quest-IX-Modern-%s-Windows-x64.zip", u.stable);
    char dira[MAX_PATH * 3];
    if (!WideCharToMultiByte(CP_UTF8, 0, dir, -1, dira, sizeof dira, NULL, NULL)) return 0;
    wchar_t tmp[MAX_PATH + 32], cmd[MAX_PATH * 2 + 128], newexe[MAX_PATH + 96], newsdl[MAX_PATH + 96];
    _snwprintf(tmp, MAX_PATH + 32, L"%ls\\launcher-update", dir);
    CreateDirectoryW(tmp, NULL);
    snprintf(zip, sizeof zip, "launcher-update\\release.zip");   /* (we are in our own folder) */
    if (!update_download_release(u.stable, asset, zip, err, sizeof err)) { fprintf(stderr, "launcher: self-update to %s: %s\n", u.stable, err); return 0; }

    DWORD code = 1;
    wchar_t sys[MAX_PATH]; GetSystemDirectoryW(sys, MAX_PATH);
    _snwprintf(cmd, MAX_PATH * 2 + 128, L"\"%ls\\tar.exe\" -xf release.zip", sys);
    if (!run_wait(cmd, tmp, 60000, &code) || code != 0) { fprintf(stderr, "launcher: self-update to %s: couldn't unpack (Windows' tar)\n", u.stable); return 0; }
    _snwprintf(newexe, MAX_PATH + 96, L"%ls\\DQIX-PC\\DQIX Launcher.exe", tmp);
    _snwprintf(newsdl, MAX_PATH + 96, L"%ls\\DQIX-PC\\SDL3.dll", tmp);
    if (GetFileAttributesW(newexe) == INVALID_FILE_ATTRIBUTES || GetFileAttributesW(newsdl) == INVALID_FILE_ATTRIBUTES) {
        fprintf(stderr, "launcher: self-update to %s: no launcher in the release's zip\n", u.stable); return 0;
    }
    wchar_t newdir[MAX_PATH + 64]; _snwprintf(newdir, MAX_PATH + 64, L"%ls\\DQIX-PC", tmp);
    _snwprintf(cmd, MAX_PATH * 2 + 128, L"\"%ls\" --selftest", newexe);
    code = 1;
    if (!run_wait(cmd, newdir, 20000, &code) || code != 0) { fprintf(stderr, "launcher: self-update to %s: the new launcher doesn't start\n", u.stable); return 0; }

    /* in our place, with its SDL3.dll: put back as they were on any failure */
    int have_sdl = GetFileAttributesW(sdl) != INVALID_FILE_ATTRIBUTES;
    if (!MoveFileExW(me, old, MOVEFILE_REPLACE_EXISTING)) return 0;
    if (!CopyFileW(newexe, me, FALSE)) { MoveFileExW(old, me, MOVEFILE_REPLACE_EXISTING); return 0; }
    if (have_sdl && !MoveFileExW(sdl, sdl_old, MOVEFILE_REPLACE_EXISTING)) { DeleteFileW(me); MoveFileExW(old, me, MOVEFILE_REPLACE_EXISTING); return 0; }
    if (!CopyFileW(newsdl, sdl, FALSE)) {
        DeleteFileW(me); MoveFileExW(old, me, MOVEFILE_REPLACE_EXISTING);
        if (have_sdl) MoveFileExW(sdl_old, sdl, MOVEFILE_REPLACE_EXISTING);
        return 0;
    }
    fprintf(stderr, "launcher: updated itself to %s\n", u.stable);
    run_wait(rm, dir, 10000, &rc);

    /* the new one, started where we were (it doesn't try again: one step a launch) */
    SetEnvironmentVariableW(L"DQIX_LAUNCHER_SELFUPDATED", L"1");
    STARTUPINFOW si; memset(&si, 0, sizeof si); si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    _snwprintf(cmd, MAX_PATH * 2 + 128, L"\"%ls\"", me);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, dir, &si, &pi)) return 0;   /* in place for next time; this one goes on */
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return 1;
}
#else
int lnch_self_update(void) { return 0; }   /* Linux: the launcher comes with the zip (static); an update by hand */
#endif
