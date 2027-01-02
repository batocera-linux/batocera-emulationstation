// SPDX-License-Identifier: MPL-2.0
#include "sigil_internal.h"
#include "save_layout.h"
#include <stdlib.h>
#include <stdio.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

#define SIGIL_DIR_SCAN_MAX_DEPTH 4
/* Matched as a path suffix so the variable app/<TITLEID>/ prefix in a dump
 * does not have to be known ahead of time. */
#define VITA_SFO_MEMBER "sce_sys/param.sfo"

typedef struct {
    sigil_platform p;
    const char    *slug;
} platform_slug;

static const platform_slug PLATFORM_SLUGS[] = {
    { SIGIL_PLATFORM_AUTO,     "auto"     },
    { SIGIL_PLATFORM_PSP,      "psp"      },
    { SIGIL_PLATFORM_PSX,      "psx"      },
    { SIGIL_PLATFORM_PS2,      "ps2"      },
    { SIGIL_PLATFORM_PSVITA,   "psvita"   },
    { SIGIL_PLATFORM_SWITCH,   "switch"   },
    { SIGIL_PLATFORM_3DS,      "3ds"      },
    { SIGIL_PLATFORM_WII,      "wii"      },
    { SIGIL_PLATFORM_WIIU,     "wiiu"     },
    { SIGIL_PLATFORM_GAMECUBE, "gamecube" },
    { SIGIL_PLATFORM_PS3,      "ps3"      },
    { SIGIL_PLATFORM_XBOX360,  "xbox360"  },
    { SIGIL_PLATFORM_DREAMCAST, "dreamcast" },
    { SIGIL_PLATFORM_XBOX,     "xbox"     },
    { SIGIL_PLATFORM_GB,       "gb"       },
    { SIGIL_PLATFORM_GBC,      "gbc"      },
    { SIGIL_PLATFORM_SNES,     "snes"     },
    { SIGIL_PLATFORM_N64,      "n64"      },
    { SIGIL_PLATFORM_GBA,      "gba"      },
    { SIGIL_PLATFORM_SATURN,   "saturn"   },
    { SIGIL_PLATFORM_SEGACD,   "segacd"   },
};
static const size_t PLATFORM_SLUG_COUNT = sizeof(PLATFORM_SLUGS) / sizeof(PLATFORM_SLUGS[0]);

/* Aliases resolve through sigil_layout_platform, the one table of them. */
sigil_platform sigil_platform_from_slug(const char *slug) {
    if (!slug) return SIGIL_PLATFORM_AUTO;
    const char *canonical = sigil_layout_platform(slug);
    for (size_t i = 0; i < PLATFORM_SLUG_COUNT; i++) {
        if (strcmp(canonical, PLATFORM_SLUGS[i].slug) == 0) return PLATFORM_SLUGS[i].p;
    }
    return SIGIL_PLATFORM_AUTO;
}

const char *sigil_platform_to_slug(sigil_platform p) {
    for (size_t i = 0; i < PLATFORM_SLUG_COUNT; i++) {
        if (PLATFORM_SLUGS[i].p == p) return PLATFORM_SLUGS[i].slug;
    }
    return "auto";
}

const char *sigil_version(void) { return SIGIL_VERSION_STRING; }

const char *sigil_strerror(int code) {
    switch (code) {
    case SIGIL_OK:                       return "ok";
    case SIGIL_ERR_INVALID_ARG:          return "invalid argument";
    case SIGIL_ERR_IO:                   return "I/O error";
    case SIGIL_ERR_UNKNOWN_PLATFORM:     return "unknown platform";
    case SIGIL_ERR_UNSUPPORTED_FORMAT:   return "unsupported format";
    case SIGIL_ERR_NOT_FOUND:            return "not found";
    case SIGIL_ERR_NEEDS_KEY:            return "decryption key required";
    case SIGIL_ERR_CRYPTO:               return "crypto failure";
    case SIGIL_ERR_OOM:                  return "out of memory";
    case SIGIL_ERR_CONFLICT:             return "the saves changed locally since the last sync";
    case SIGIL_ERR_EXISTS:               return "a save with that name already exists";
    case SIGIL_ERR_NO_SPACE:             return "not enough free space";
    case SIGIL_ERR_UNCOLLECTED:          return "the shared volume changed since the last collect or restore saw it";
    case SIGIL_ERR_DAMAGED:              return "a save structure is damaged";
    case SIGIL_ERR_REGION:               return "the save is from another region";
    case SIGIL_ERR_NO_TARGET:            return "a save in the unit has no file to go in";
    case SIGIL_ERR_AMBIGUOUS:            return "more than one card, profile or emulator folder could hold the saves";
    case SIGIL_ERR_KEYS_INCOMPATIBLE:    return "key file incompatible with this content";
    default:                             return "unknown error";
    }
}

static const char *path_basename(const char *path) {
    if (!path) return NULL;
    const char *slash = strrchr(path, '/');
#ifdef _WIN32
    const char *bslash = strrchr(path, '\\');
    if (bslash && (!slash || bslash > slash)) slash = bslash;
#endif
    return slash ? slash + 1 : path;
}

/* `.7z` is listed as the hook point for a reader that does not exist yet, so
 * today it simply fails to open and falls through to the filename scanner.
 * Adding one means vendoring the LZMA SDK's container sources (7zArcIn.c,
 * 7zDec.c, Lzma2Dec.c and friends); third_party currently carries only the
 * LzmaDec.c that libchdr needs. */
static bool path_is_archive(const char *filename) {
    char ext[16];
    sigil_lower_ext(filename, ext);
    return strcmp(ext, "zip") == 0 || strcmp(ext, "7z") == 0;
}

/* PCSX2 picks its gzip reader by the `.gz` extension alone
 * (pcsx2/CDVD/InputIsoFile.cpp GetFileReader, at edef2c6). */
static bool path_is_gzip(const char *filename) {
    char ext[16];
    sigil_lower_ext(filename, ext);
    return strcmp(ext, "gz") == 0;
}

/* Opens the image inside a zip or a gzip file and names it in `inner`. A gzip
 * file holds one unnamed image, so its name is the file's without `.gz`. */
static sigil_io *open_container(const char *path, char *inner, size_t cap) {
    const char *name = path_basename(path);
    if (path_is_archive(name)) return sigil_io_open_zip(path, inner, cap);
    if (!path_is_gzip(name)) return NULL;
    size_t n = strlen(name) - strlen(".gz");
    if (n >= cap) return NULL;
    memcpy(inner, name, n);
    inner[n] = '\0';
    return sigil_io_open_gz(path);
}

static sigil_platform sniff_from_extension(const char *filename) {
    char ext[16];
    sigil_lower_ext(filename, ext);
    if (ext[0] == '\0') return SIGIL_PLATFORM_AUTO;

    if (strcmp(ext, "nsp") == 0)   return SIGIL_PLATFORM_SWITCH;
    if (strcmp(ext, "xci") == 0)   return SIGIL_PLATFORM_SWITCH;
    if (strcmp(ext, "nsz") == 0)   return SIGIL_PLATFORM_SWITCH;
    if (strcmp(ext, "xcz") == 0)   return SIGIL_PLATFORM_SWITCH;
    if (strcmp(ext, "nup") == 0)   return SIGIL_PLATFORM_SWITCH;
    if (strcmp(ext, "wua") == 0)   return SIGIL_PLATFORM_WIIU;
    if (strcmp(ext, "3ds") == 0)   return SIGIL_PLATFORM_3DS;
    if (strcmp(ext, "cci") == 0)   return SIGIL_PLATFORM_3DS;
    if (strcmp(ext, "z3ds") == 0)  return SIGIL_PLATFORM_3DS;
    if (strcmp(ext, "zcci") == 0)  return SIGIL_PLATFORM_3DS;
    if (strcmp(ext, "cxi") == 0)   return SIGIL_PLATFORM_3DS;
    if (strcmp(ext, "zcxi") == 0)  return SIGIL_PLATFORM_3DS;
    if (strcmp(ext, "app") == 0)   return SIGIL_PLATFORM_3DS;
    if (strcmp(ext, "3dsx") == 0)  return SIGIL_PLATFORM_3DS;
    if (strcmp(ext, "z3dsx") == 0) return SIGIL_PLATFORM_3DS;
    if (strcmp(ext, "cia") == 0)   return SIGIL_PLATFORM_3DS;
    if (strcmp(ext, "zcia") == 0)  return SIGIL_PLATFORM_3DS;
    if (strcmp(ext, "bcci") == 0)  return SIGIL_PLATFORM_3DS;
    if (strcmp(ext, "bcxi") == 0)  return SIGIL_PLATFORM_3DS;
    if (strcmp(ext, "bcia") == 0)  return SIGIL_PLATFORM_3DS;
    /* GameCube dumps use these same extensions, so for `.rvz`/`.wia`/`.wbfs` this
     * picks the shared reader rather than the console. Which console it is
     * comes from the disc header magic, or from the caller when it named one. */
    if (strcmp(ext, "rvz") == 0)   return SIGIL_PLATFORM_WII;
    if (strcmp(ext, "wia") == 0)   return SIGIL_PLATFORM_WII;
    if (strcmp(ext, "wbfs") == 0)  return SIGIL_PLATFORM_WII;
    if (strcmp(ext, "wad") == 0)   return SIGIL_PLATFORM_WII;
    if (strcmp(ext, "cso") == 0)   return SIGIL_PLATFORM_PSP;
    if (strcmp(ext, "ciso") == 0)  return SIGIL_PLATFORM_PSP;
    if (strcmp(ext, "zso") == 0)   return SIGIL_PLATFORM_PS2;
    if (strcmp(ext, "sfo") == 0)  return SIGIL_PLATFORM_PS3;
    if (strcmp(ext, "xex") == 0)   return SIGIL_PLATFORM_XBOX360;
    if (strcmp(ext, "xbe") == 0)   return SIGIL_PLATFORM_XBOX;
    if (strcmp(ext, "xiso") == 0)  return SIGIL_PLATFORM_XBOX;
    /* ZArchive under two names: Cemu writes .wua for Wii U, Xenia writes .zar
     * for the 360, so the extension is what separates them. */
    if (strcmp(ext, "zar") == 0)   return SIGIL_PLATFORM_XBOX360;
    if (strcmp(ext, "gdi") == 0)   return SIGIL_PLATFORM_DREAMCAST;
    if (strcmp(ext, "cdi") == 0)   return SIGIL_PLATFORM_DREAMCAST;
    if (strcmp(ext, "gb") == 0)    return SIGIL_PLATFORM_GB;
    if (strcmp(ext, "sgb") == 0)   return SIGIL_PLATFORM_GB;
    if (strcmp(ext, "gbc") == 0)   return SIGIL_PLATFORM_GBC;
    if (strcmp(ext, "sfc") == 0)   return SIGIL_PLATFORM_SNES;
    if (strcmp(ext, "smc") == 0)   return SIGIL_PLATFORM_SNES;
    if (strcmp(ext, "z64") == 0)   return SIGIL_PLATFORM_N64;
    if (strcmp(ext, "v64") == 0)   return SIGIL_PLATFORM_N64;
    if (strcmp(ext, "n64") == 0)   return SIGIL_PLATFORM_N64;
    if (strcmp(ext, "gba") == 0)   return SIGIL_PLATFORM_GBA;

    /* `Game.xiso.iso` is a real convention in Xbox sets, and the trailing
     * `.iso` alone would throw away what the name already states. */
    if (sigil_ends_with_nocase(filename, ".xiso.iso")) return SIGIL_PLATFORM_XBOX;

    /* `.iso`/`.bin`/`.chd`/`.cue` are ambiguous between
     * PSP/PSX/PS2/Wii/GC/Dreamcast/Saturn/Sega CD/Xbox; refuse to guess
     * without a hint. `.elf`/`.axf` are 3DS homebrew to azahar
     * but generic everywhere else, so they need an explicit platform hint. */
    return SIGIL_PLATFORM_AUTO;
}

/* A CD-based console whose dumps come as a sheet (.cue, .gdi) naming raw
 * 2352-byte track files, or as a CHD of those tracks. */
static bool reads_cd_tracks(sigil_platform p) {
    return p == SIGIL_PLATFORM_PSX || p == SIGIL_PLATFORM_PS2 || p == SIGIL_PLATFORM_DREAMCAST
        || p == SIGIL_PLATFORM_SATURN || p == SIGIL_PLATFORM_SEGACD;
}

static sigil_io *open_io_for_platform(const char *path, sigil_platform p) {
    if (!path) return NULL;
    char ext[16];
    sigil_lower_ext(path_basename(path), ext);

    bool can_chd = p == SIGIL_PLATFORM_PSP || reads_cd_tracks(p);

    if (can_chd && strcmp(ext, "chd") == 0) {
        sigil_io *io = sigil_io_open_chd(path);
        if (io) return io;
    }
    bool can_cso = (p == SIGIL_PLATFORM_PSP || p == SIGIL_PLATFORM_PS2);
    if (can_cso && (strcmp(ext, "cso") == 0 || strcmp(ext, "ciso") == 0
                    || strcmp(ext, "zso") == 0)) {
        sigil_io *io = sigil_io_open_cso(path);
        if (io) return io;
    }
    /* A .zar holds the extracted disc filesystem rather than a disc image, so
     * the boot executable is a member and the walker never runs. */
    if (p == SIGIL_PLATFORM_XBOX360 && strcmp(ext, "zar") == 0) {
        sigil_io *io = sigil_io_open_zar(path, "default.xex");
        if (io) return io;
    }
    /* A data track dumped alongside a .cue or .gdi is raw 2352-byte MODE1 or
     * MODE2; the raw-CD layer cooks it and passes a plain 2048-byte image
     * through untouched. */
    if (reads_cd_tracks(p) && strcmp(ext, "bin") == 0) {
        sigil_io *io = sigil_io_open_raw_cd(path);
        if (io) return io;
    }
    return sigil_io_open_file(path);
}

/* Calls `fn` for each entry of `dir` but . and .., with its full path. */
typedef void (*dir_entry_fn)(void *ctx, const char *child, const char *name, bool is_dir);

static bool is_dot_entry(const char *name) {
    return name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'));
}

#ifdef _WIN32
static bool path_is_directory(const char *path) {
    wchar_t *wpath = sigil_wide_path(path);
    DWORD attrs = wpath ? GetFileAttributesW(wpath) : INVALID_FILE_ATTRIBUTES;
    free(wpath);
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY);
}

static int for_each_entry(const char *dir, dir_entry_fn fn, void *ctx) {
    char pattern[1024];
    int pn = snprintf(pattern, sizeof(pattern), "%s\\*", dir);
    if (pn <= 0 || (size_t)pn >= sizeof(pattern)) return SIGIL_ERR_IO;
    wchar_t *wpattern = sigil_wide_path(pattern);
    if (!wpattern) return SIGIL_ERR_IO;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(wpattern, &fd);
    free(wpattern);
    if (h == INVALID_HANDLE_VALUE) return SIGIL_ERR_IO;
    do {
        char name[MAX_PATH * 3];
        if (!WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, (int)sizeof(name), NULL, NULL)) continue;
        if (is_dot_entry(name)) continue;
        char child[1024];
        int n = snprintf(child, sizeof(child), "%s\\%s", dir, name);
        if (n <= 0 || (size_t)n >= sizeof(child)) continue;
        fn(ctx, child, name, (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return SIGIL_OK;
}
#else
static bool path_is_directory(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return false;
    return S_ISDIR(st.st_mode);
}

static int for_each_entry(const char *dir, dir_entry_fn fn, void *ctx) {
    DIR *dp = opendir(dir);
    if (!dp) return SIGIL_ERR_IO;
    struct dirent *e;
    while ((e = readdir(dp)) != NULL) {
        const char *name = e->d_name;
        if (is_dot_entry(name)) continue;
        char child[1024];
        int n = snprintf(child, sizeof(child), "%s/%s", dir, name);
        if (n <= 0 || (size_t)n >= sizeof(child)) continue;
        struct stat st;
        if (stat(child, &st) != 0) continue;
        if (S_ISREG(st.st_mode) || S_ISDIR(st.st_mode)) fn(ctx, child, name, S_ISDIR(st.st_mode));
    }
    closedir(dp);
    return SIGIL_OK;
}
#endif

typedef struct {
    const char *target;
    int         depth_left;
    char       *best;
    size_t      cap;
    bool       *found;
} dir_scan;

/* Keeps the matching file `depth_left` folders down with the smallest path,
 * so the pick never depends on the order the file system lists entries in. */
static void scan_entry(void *ctx, const char *child, const char *name, bool is_dir) {
    dir_scan *s = (dir_scan *)ctx;
    if (s->depth_left > 0) {
        if (!is_dir) return;
        dir_scan below = *s;
        below.depth_left--;
        for_each_entry(child, scan_entry, &below);
        return;
    }
    if (is_dir || strcasecmp(name, s->target) != 0 || strlen(child) >= s->cap) return;
    if (*s->found && strcmp(child, s->best) >= 0) return;
    memcpy(s->best, child, strlen(child) + 1);
    *s->found = true;
}

/* The shallowest file named `target_name` (any case) under `dir`, at most
 * SIGIL_DIR_SCAN_MAX_DEPTH folders down: a title's own metadata sits above
 * the saves, updates and trophies a dump carries beside it. */
static int find_file_in_dir(const char *dir, const char *target_name, char *out, size_t out_cap) {
    for (int depth = 0; depth <= SIGIL_DIR_SCAN_MAX_DEPTH; depth++) {
        bool found = false;
        dir_scan s = { target_name, depth, out, out_cap, &found };
        if (for_each_entry(dir, scan_entry, &s) != SIGIL_OK) return SIGIL_ERR_IO;
        if (found) return SIGIL_OK;
    }
    return SIGIL_ERR_NOT_FOUND;
}

static const char *directory_target_for_platform(sigil_platform p) {
    switch (p) {
    case SIGIL_PLATFORM_PS3:     return "PARAM.SFO";
    case SIGIL_PLATFORM_XBOX360: return "default.xex";
    case SIGIL_PLATFORM_XBOX:    return "default.xbe";
    default:                      return NULL;
    }
}

/* `named` is false when p came from the file extension rather than from the
 * caller. Only the Nintendo disc reader can tell the difference from the
 * content, and it is the only one that gets to. */
static int dispatch(const sigil_io *io, const char *filename_hint,
                    sigil_platform p, bool named, const sigil_options *opts,
                    sigil_result *out) {
    switch (p) {
    case SIGIL_PLATFORM_PSP:      return sigil_extract_psp(io, filename_hint, opts, out);
    case SIGIL_PLATFORM_PSX:      return sigil_extract_psx(io, filename_hint, opts, out);
    case SIGIL_PLATFORM_PS2:      return sigil_extract_ps2(io, filename_hint, opts, out);
    case SIGIL_PLATFORM_WII:
    case SIGIL_PLATFORM_GAMECUBE:
        return sigil_extract_nintendo_disc(io, named ? p : SIGIL_PLATFORM_AUTO, opts, out);
    case SIGIL_PLATFORM_3DS:      return sigil_extract_3ds(io, filename_hint, opts, out);
    case SIGIL_PLATFORM_SWITCH:   return sigil_extract_switch(io, filename_hint, opts, out);
    case SIGIL_PLATFORM_WIIU:     return sigil_extract_wiiu(io, filename_hint, opts, out);
    case SIGIL_PLATFORM_PSVITA:   return sigil_extract_psvita(io, filename_hint, opts, out);
    case SIGIL_PLATFORM_PS3:      return sigil_extract_ps3(io, filename_hint, opts, out);
    case SIGIL_PLATFORM_XBOX360:  return sigil_extract_xbox360(io, filename_hint, opts, out);
    case SIGIL_PLATFORM_DREAMCAST: return sigil_extract_dreamcast(io, filename_hint, opts, out);
    case SIGIL_PLATFORM_XBOX:     return sigil_extract_xbox(io, filename_hint, opts, out);
    case SIGIL_PLATFORM_GB:       return sigil_extract_gb(io, filename_hint, opts, out);
    case SIGIL_PLATFORM_GBC: {
        int rc = sigil_extract_gb(io, filename_hint, opts, out);
        if (rc == SIGIL_OK) out->platform = SIGIL_PLATFORM_GBC;
        return rc;
    }
    case SIGIL_PLATFORM_SNES:     return sigil_extract_snes(io, filename_hint, opts, out);
    case SIGIL_PLATFORM_N64:      return sigil_extract_n64(io, filename_hint, opts, out);
    case SIGIL_PLATFORM_GBA:      return sigil_extract_gba(io, filename_hint, opts, out);
    case SIGIL_PLATFORM_SATURN:   return sigil_extract_saturn(io, filename_hint, opts, out);
    case SIGIL_PLATFORM_SEGACD:   return sigil_extract_segacd(io, filename_hint, opts, out);
    default:                       return SIGIL_ERR_UNKNOWN_PLATFORM;
    }
}

/* Default save_id to title_id when no platform-specific value was set.
 * A folder-split platform is excluded: its save location is a nested path
 * and a flat title id is not one, so backfilling would turn "no save
 * location was resolved" into a wrong directory name. There save_id stays
 * empty, which the header documents as unknown. */
void sigil_default_save_id(sigil_result *out) {
    if (out->save_id[0] != '\0' || out->usage == SIGIL_USAGE_FOLDER_SPLIT) return;
    size_t len = strlen(out->title_id);
    if (len < sizeof(out->save_id)) {
        memcpy(out->save_id, out->title_id, len + 1);
    }
}

/* The id a naming pattern for `p` finds in `name`, when the caller allows the
 * filename fallback (SIGIL_FLAG_FILENAME_FALLBACK, on for opts == NULL).
 * Otherwise `failed`, the binary read's own result, and `out` is untouched. */
static int from_filename(const char *name, sigil_platform p,
                         const sigil_options *opts, int failed,
                         sigil_result *out) {
    bool allowed = !opts || (opts->flags & SIGIL_FLAG_FILENAME_FALLBACK);
    sigil_result fb;
    if (!allowed || !name || sigil_filename_fallback(name, p, &fb) != SIGIL_OK) {
        return failed;
    }
    sigil_default_save_id(&fb);
    *out = fb;
    return SIGIL_OK;
}

int sigil_extract_from_io(const sigil_io *io,
                          const char *filename_hint,
                          sigil_platform hint,
                          const sigil_options *opts,
                          sigil_result *out) {
    if (!io || !io->read || !out) return SIGIL_ERR_INVALID_ARG;

    bool named = (hint != SIGIL_PLATFORM_AUTO);
    if (!named) {
        hint = sniff_from_extension(filename_hint);
    }
    if (hint == SIGIL_PLATFORM_AUTO) return SIGIL_ERR_UNKNOWN_PLATFORM;

    int rc = dispatch(io, filename_hint, hint, named, opts, out);
    if (rc != SIGIL_OK) return from_filename(filename_hint, hint, opts, rc, out);
    sigil_default_save_id(out);
    return rc;
}

/* A playlist the disc consoles' emulators load: an .m3u, read when nothing
 * names the platform or the named one reads CD tracks. */
static bool reads_playlist(const char *path, sigil_platform hint) {
    char ext[16];
    sigil_lower_ext(path_basename(path), ext);
    return strcmp(ext, "m3u") == 0 && (hint == SIGIL_PLATFORM_AUTO || reads_cd_tracks(hint));
}

/* The disc at `index` of a playlist. An entry that is itself a playlist is
 * refused: only Beetle follows one (ReadM3U in disc.c,
 * libretro/beetle-saturn-libretro at 0094b49); the other readers open it as
 * a disc image and fail. */
static int playlist_disc(const char *path, size_t index, char *out, size_t cap, size_t *count) {
    int rc = sigil_playlist_disc(path, index, out, cap, count);
    if (rc != SIGIL_OK) return rc;
    char ext[16];
    sigil_lower_ext(path_basename(out), ext);
    return strcmp(ext, "m3u") == 0 ? SIGIL_ERR_UNSUPPORTED_FORMAT : SIGIL_OK;
}

int sigil_extract_from_path(const char *path, sigil_platform hint,
                            const sigil_options *opts, sigil_result *out) {
    if (!path || !out) return SIGIL_ERR_INVALID_ARG;

    /* Every reader boots a playlist's first disc, so that disc is the game. */
    if (reads_playlist(path, hint)) {
        char disc[1024];
        size_t count = 0;
        int prc = playlist_disc(path, 0, disc, sizeof(disc), &count);
        if (prc != SIGIL_OK) return prc;
        return sigil_extract_from_path(disc, hint, opts, out);
    }

    sigil_platform resolved = hint;
    if (resolved == SIGIL_PLATFORM_AUTO) {
        resolved = sniff_from_extension(path_basename(path));
    }

    /* An archive or gzip extension names the container, never the console, so
     * the platform has to be resolved a second time from the image inside it.
     * That also makes this branch platform-agnostic: a zipped .nsp or .wbfs
     * takes the same route as a zipped Xbox image, and a gzipped PS2 .iso the
     * same as a zipped one.
     *
     * PS Vita is excluded because its id is in one member, addressed by path
     * below, rather than in the member the container reader picks.
     * Every other failure falls through rather than returning, leaving the
     * filename scanner its chance at an archive sigil cannot read. */
    if (resolved != SIGIL_PLATFORM_PSVITA) {
        char inner[512];
        inner[0] = '\0';
        sigil_io *aio = open_container(path, inner, sizeof(inner));
        if (aio) {
            sigil_platform inner_p = (hint != SIGIL_PLATFORM_AUTO)
                                   ? hint : sniff_from_extension(inner);
            if (inner_p != SIGIL_PLATFORM_AUTO) {
                /* `hint`, not `inner_p`: a platform read off the member's
                 * extension is still nobody's request. */
                int arc = sigil_extract_from_io(aio, inner, hint, opts, out);
                sigil_io_close(aio);
                if (arc == SIGIL_OK) return arc;
            } else {
                sigil_io_close(aio);
            }
        }
    }

    /* Vita dumps keep their identifier in sce_sys/param.sfo under a directory
     * named for the title, so the member is addressed by path suffix rather
     * than by the largest-member rule the generic archive branch uses.
     *
     * The probe also runs without a hint, because a .zip names no platform and
     * a Vita serial has the PSP shape: the filename scanner tells the two
     * apart only by a retail Vita id's prefix. Finding that member is what
     * identifies the dump, so detection is by content rather than by name. */
    if (resolved == SIGIL_PLATFORM_PSVITA || resolved == SIGIL_PLATFORM_AUTO) {
        sigil_io *vio = NULL;
        if (path_is_archive(path_basename(path))) {
            vio = sigil_io_open_zip_member(path, VITA_SFO_MEMBER);
        } else if (resolved == SIGIL_PLATFORM_PSVITA) {
            char found[1024];
            if (path_is_directory(path)) {
                if (find_file_in_dir(path, "param.sfo", found, sizeof(found)) == SIGIL_OK) {
                    vio = sigil_io_open_file(found);
                }
            } else {
                vio = sigil_io_open_file(path);
            }
        }

        int vrc = SIGIL_ERR_NOT_FOUND;
        if (vio) {
            sigil_result vr;
            vrc = sigil_extract_psvita(vio, path_basename(path), opts, &vr);
            sigil_io_close(vio);
            if (vrc == SIGIL_OK) {
                *out = vr;
                return SIGIL_OK;
            }
        }
        if (resolved == SIGIL_PLATFORM_PSVITA) {
            return from_filename(path_basename(path), SIGIL_PLATFORM_PSVITA, opts, vrc, out);
        }
    }

    if (resolved == SIGIL_PLATFORM_AUTO) {
        return from_filename(path_basename(path), SIGIL_PLATFORM_AUTO, opts,
                             SIGIL_ERR_UNKNOWN_PLATFORM, out);
    }

    char resolved_path[1024];
    const char *effective_path = path;
    const char *dir_target = directory_target_for_platform(resolved);
    if (dir_target && path_is_directory(path)) {
        if (find_file_in_dir(path, dir_target, resolved_path, sizeof(resolved_path)) != SIGIL_OK) {
            return SIGIL_ERR_NOT_FOUND;
        }
        effective_path = resolved_path;
    }

    sigil_io *io = NULL;
    char sheet_ext[16];
    sigil_lower_ext(path_basename(effective_path), sheet_ext);
    bool reads_sheet = reads_cd_tracks(resolved)
                       && (strcmp(sheet_ext, "cue") == 0 || strcmp(sheet_ext, "gdi") == 0);
    if (reads_sheet) {
        char track_path[1024];
        int src = sigil_sheet_data_track(effective_path, resolved == SIGIL_PLATFORM_DREAMCAST,
                                         track_path, sizeof(track_path));
        if (src != SIGIL_OK) return src;
        io = sigil_io_open_raw_cd(track_path);
    } else {
        io = open_io_for_platform(effective_path, resolved);
    }
    if (!io) return SIGIL_ERR_IO;

    /* `resolved` picked the reader and the io layer; the platform handed on is
     * the caller's, so an extension-derived one does not pass as a request. */
    int rc = sigil_extract_from_io(io, path_basename(effective_path), hint, opts, out);
    sigil_io_close(io);
    return rc;
}

int sigil_extract_discs(const char *path, sigil_platform hint, const sigil_options *opts,
                        sigil_result **out, size_t *count) {
    if (!path || !out || !count) return SIGIL_ERR_INVALID_ARG;
    *out = NULL;
    *count = 0;

    size_t n = 1;
    if (reads_playlist(path, hint)) {
        int rc = sigil_playlist_disc(path, 0, NULL, 0, &n);
        if (rc != SIGIL_OK) return rc;
    }
    sigil_result *discs = (sigil_result *)calloc(n, sizeof(*discs));
    if (!discs) return SIGIL_ERR_OOM;

    int rc = sigil_extract_from_path(path, hint, opts, &discs[0]);
    for (size_t i = 1; rc == SIGIL_OK && i < n; i++) {
        char disc[1024];
        size_t listed = 0;
        if (playlist_disc(path, i, disc, sizeof(disc), &listed) != SIGIL_OK
            || sigil_extract_from_path(disc, hint, opts, &discs[i]) != SIGIL_OK) {
            sigil_result_init(&discs[i]);
        }
    }
    if (rc != SIGIL_OK) {
        free(discs);
        return rc;
    }
    *out = discs;
    *count = n;
    return SIGIL_OK;
}

void sigil_discs_free(sigil_result *discs) { free(discs); }
