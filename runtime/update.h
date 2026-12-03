/* Updates from the project's GitHub repository (Windows).
 *
 * The repository holds no game: an update downloads the new version of the
 * project (its source), then the one-click build (BUILD.bat) makes the game
 * again from the player's own ROM. The game folder (saves, settings,
 * reports) is kept; the project files it replaces are copied to
 * update\previous first, with update\rollback.bat to go back.
 *
 * stable = the "stable" branch, nightly = "main". The version of each is read
 * from its runtime/version.h. */
#pragma once
#include <stddef.h>

#define UPDATE_REPO "recompsmith/Dragon-Quest-IX-Modern"

typedef struct {
    int ok;                       /* both versions were read */
    char stable[32], nightly[32]; /* e.g. "v27", "v31.2", "v27-nightly9" */
    char error[160];
} UpdateInfo;

/* 1 if a > b (v2.1 > v2.0 > v47 > v33 > v32 > v31.11 > v31.2 > v31.1 > v31 > v31-nightly9 > v30) */
int update_newer(const char* a, const char* b);

/* in the background; update_poll() returns 1 once, when it has finished */
void update_check_async(void);
int update_poll(UpdateInfo* out);
/* now (waits for the answer, a second or two) */
void update_check_now(UpdateInfo* out);
/* a file of the release <tag> (e.g. its Windows zip) into dest, whole or nothing */
int update_download_release(const char* tag, const char* asset, const char* dest, char* err, size_t en);

/* Where the project is (the folder with BUILD.bat, one up from the game's),
 * or NULL: then updating isn't possible (a developer build, say). */
const char* update_project_dir(void);

/* Download `branch` ("stable" or "main") and hand over to the updater, which
 * waits for this program to close. 1: the caller must now quit. */
int update_install(const char* branch, const char* version, char* error, size_t n);

/* For the launcher (launcher/lnch_work.c), Windows: GET https://host/path
 * into memory; the branch's zip into a file (through <file>.part, renamed when
 * whole), on_bytes told how far it is (total -1 if unknown); the text of
 * update/rollback.bat. DQIX_UPDATE_SOURCE (tests) makes the version check read
 * <folder>/<branch>/runtime/version.h and update_download copy <folder>/<branch>.zip;
 * update_https_get ignores it. */
int update_https_get(const char* host, const char* path, char** out, size_t* len, size_t max, char* err, size_t en);
int update_download(const char* branch, const char* zip_path, void (*on_bytes)(long long done, long long total), char* err, size_t en);
const char* update_rollback_bat(void);
