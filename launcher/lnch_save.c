/* Copyright (C) 2026 recompsmith. SPDX-License-Identifier: GPL-3.0-or-later */
/* A save dropped on the launcher's window (launcher.c): checked, then put in
 * place of the save of the slot the game will load (settings.ini save_slot:
 * 1 dqix.sav, 2-3 saves/slot<N>.sav), the old one copied first to
 * save-backups as the game names its own copies (card.c backup_copy). Never
 * while the game runs: it holds the save and would write its own back.
 * No SDL here (tests/launcher). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <sys/stat.h>
#include "lnch.h"
#include "savefile.h"
#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#include <direct.h>
#define mkdir_one(d) _mkdir(d)
#else
#include <dirent.h>
#include <unistd.h>
#include <limits.h>
#define mkdir_one(d) mkdir(d, 0755)
#endif

#define SAVE_SIZE 0x10000                 /* the chip: two 32 KB slots */
#define SLOT_SIZE 0x8000
#define MAX_IN    (4u << 20)              /* larger: not a DS save (emulators pad to 512 KB at most) */

static uint32_t crc32_of(const uint8_t* p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1))); }
    return ~c;
}
static uint32_t rd32le(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* a 32 KB slot as the game writes it: its name, then three CRC-32s right (card.c slot_valid) */
static int slot_ok(const uint8_t* b) {
    static const int ck[3][3] = { { 16, 20, 36 }, { 36, 40, 132 }, { 132, 136, 28644 } };
    if (memcmp(b, "DRAGON QUEST IX", 15)) return 0;
    for (int i = 0; i < 3; i++) if (rd32le(b + ck[i][0]) != crc32_of(b + ck[i][1], (size_t)(ck[i][2] - ck[i][1]))) return 0;
    return 1;
}

int save_bytes_ok(const unsigned char* d, size_t n) {
    if (n < SAVE_SIZE || n > MAX_IN) return 0;    /* (a DeSmuME .dsv or a padded file: the chip is its first 64 KB) */
    return slot_ok(d) || slot_ok(d + SLOT_SIZE);
}

/* the file at a path the system gave (UTF-8), whole; NULL if unreadable or too big */
static uint8_t* read_all(const char* path, size_t* n) {
#ifdef _WIN32
    wchar_t w[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024)) return NULL;
    FILE* f = _wfopen(w, L"rb");
#else
    FILE* f = fopen(path, "rb");
#endif
    if (!f) return NULL;
    uint8_t* d = NULL;
    if (fseek(f, 0, SEEK_END) == 0) {
        long len = ftell(f);
        if (len > 0 && (unsigned long)len <= MAX_IN && fseek(f, 0, SEEK_SET) == 0 && (d = malloc((size_t)len))) {
            if (fread(d, 1, (size_t)len, f) == (size_t)len) *n = (size_t)len;
            else { free(d); d = NULL; }
        } else if (len > 0 && (unsigned long)len > MAX_IN) *n = (size_t)len;   /* (too big: told apart from unreadable) */
    }
    fclose(f);
    return d;
}

/* the slot's save, copied to save-backups/<name> <its date>.sav (as card.c names them); 1 done or nothing to copy */
static int backup_old(const char* path) {
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size <= 0) return 1;   /* no save there yet */
    FILE* in = fopen(path, "rb");
    if (!in) return 0;
    const char* slash = strrchr(path, '/'), *bs = strrchr(path, '\\');
    if (bs > slash) slash = bs;
    char dir[600], name[80], out[700];
    snprintf(dir, sizeof dir, "%.*ssave-backups", slash ? (int)(slash - path + 1) : 0, path);
    mkdir_one(dir);
    const char* base = slash ? slash + 1 : path, *dot = strrchr(base, '.');
    int blen = dot ? (int)(dot - base) : (int)strlen(base);
    struct tm* tm = localtime(&st.st_mtime);
    char when[32] = "unknown";
    if (tm) strftime(when, sizeof when, "%Y-%m-%d_%H-%M-%S", tm);
    snprintf(name, sizeof name, "%.*s %s.sav", blen > 30 ? 30 : blen, base, when);
    snprintf(out, sizeof out, "%s/%s", dir, name);
    FILE* o = fopen(out, "wb");
    if (!o) { fclose(in); return 0; }
    char buf[8192]; size_t k; int ok = 1;
    while ((k = fread(buf, 1, sizeof buf, in)) > 0) if (fwrite(buf, 1, k, o) != k) ok = 0;
    if (ferror(in)) ok = 0;
    fclose(in);
    if (fclose(o) != 0) ok = 0;
    if (!ok) remove(out);
    return ok;
}

SaveImport save_import(const char* src, int slot) {
    if (slot < 1 || slot > SAVE_SLOTS) slot = 1;
    size_t n = 0;
    uint8_t* d = read_all(src, &n);
    if (!d) return n > MAX_IN ? SI_BAD : SI_READ;
    if (!save_bytes_ok(d, n)) { free(d); return SI_BAD; }
    char path[600];
    if (save_slot_path(path, sizeof path, "dqix.sav", slot) != 0) { free(d); return SI_WRITE; }
    {   /* already this save: nothing to do */
        FILE* f = fopen(path, "rb");
        if (f) {
            uint8_t* cur = malloc(SAVE_SIZE);
            int same = cur && fread(cur, 1, SAVE_SIZE, f) == SAVE_SIZE && fgetc(f) == EOF && !memcmp(cur, d, SAVE_SIZE);
            free(cur); fclose(f);
            if (same) { free(d); return SI_SAME; }
        }
    }
    if (slot > 1) mkdir_one("saves");
    if (!backup_old(path)) { free(d); return SI_BACKUP; }
    int w = save_file_atomic(path, d, SAVE_SIZE);
    free(d);
    return w == 0 ? SI_OK : SI_WRITE;
}

/* an adventure's save (1 dqix.sav, 2-3 saves/slot<N>.sav): 1 a save is there (when: its date,
 * "dd/mm"), 0 empty (no file, or none the game would load: a new slot's file is not one) */
int save_slot_state(int slot, char* when, size_t n) {
    char path[64];
    if (when && n) when[0] = 0;
    if (save_slot_path(path, sizeof path, "dqix.sav", slot) != 0) return 0;
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    uint8_t* d = malloc(SAVE_SIZE);
    int ok = d && fread(d, 1, SAVE_SIZE, f) == SAVE_SIZE && save_bytes_ok(d, SAVE_SIZE);
    free(d); fclose(f);
    struct stat st;
    if (ok && when && n && stat(path, &st) == 0) { struct tm* tm = localtime(&st.st_mtime); if (tm) strftime(when, n, "%d/%m", tm); }
    return ok;
}

/* ---- is this folder's game running? (dqix.exe here; another install's doesn't count) */
#ifdef _WIN32
int game_running(void) {
    wchar_t mine[MAX_PATH];
    if (!GetFullPathNameW(L"dqix.exe", MAX_PATH, mine, NULL)) return 0;
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W e; e.dwSize = sizeof e;
    int found = 0;
    for (BOOL more = Process32FirstW(s, &e); more && !found; more = Process32NextW(s, &e)) {
        if (_wcsicmp(e.szExeFile, L"dqix.exe")) continue;
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID);
        if (!p) { found = 1; break; }                       /* can't tell where it lives: better safe */
        wchar_t img[MAX_PATH]; DWORD len = MAX_PATH;
        if (QueryFullProcessImageNameW(p, 0, img, &len) && !_wcsicmp(img, mine)) found = 1;
        else if (!QueryFullProcessImageNameW(p, 0, img, &len)) found = 1;
        CloseHandle(p);
    }
    CloseHandle(s);
    return found;
}
#else
int game_running(void) {
    char mine[PATH_MAX];
    if (!realpath("dqix", mine)) return 0;
    DIR* d = opendir("/proc");
    if (!d) return 0;
    struct dirent* e; int found = 0;
    while (!found && (e = readdir(d))) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        char link[300], exe[PATH_MAX];
        snprintf(link, sizeof link, "/proc/%s/exe", e->d_name);
        ssize_t l = readlink(link, exe, sizeof exe - 1);
        if (l <= 0) continue;
        exe[l] = 0;
        if (!strcmp(exe, mine)) found = 1;
    }
    closedir(d);
    return found;
}
#endif
