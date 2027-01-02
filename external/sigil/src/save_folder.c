// SPDX-License-Identifier: MPL-2.0
/* A folder on a local file system as a save root (sigil.h, "Save folders"). */
#include "sigil_internal.h"
#include "sync_internal.h"
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#define LIST_DEPTH      12
#define BASE_DEPTH      5
#define SUBDIR_CAP      16
#define COPY_CHUNK      (1u << 20)
#define TEMP_ATTEMPTS   64

#ifdef _WIN32
#define SEP '\\'
#else
#define SEP '/'
#endif

enum { KIND_NONE, KIND_FILE, KIND_DIR, KIND_OTHER };

struct sigil_save_folder {
    char  *root;       /* as the caller gave it */
    char  *root_real;  /* resolved; NULL while no folder is there */
    char **listing;
    size_t listing_count;
    size_t listing_cap;
    bool   sweep;      /* the listing deletes the temporary files it passes */
    bool   empty_folders;   /* the layout has profiles, so the listing names empty folders */
};

static char *dup_str(const char *s) {
    size_t n = strlen(s) + 1;
    char *out = (char *)malloc(n);
    if (out) memcpy(out, s, n);
    return out;
}

/* `dir`, a separator, then `rel` with its '/' as this system's separator. */
static char *join(const char *dir, const char *rel) {
    size_t a = strlen(dir), b = strlen(rel);
    char *out = (char *)malloc(a + b + 2);
    if (!out) return NULL;
    memcpy(out, dir, a);
    size_t n = a;
    if (n == 0 || out[n - 1] != SEP) out[n++] = SEP;
    for (size_t i = 0; i < b; i++) out[n++] = rel[i] == '/' ? SEP : rel[i];
    out[n] = '\0';
    return out;
}

/* `real` is `root` or lies under it. */
static bool inside(const char *root, const char *real) {
    size_t n = strlen(root);
#ifdef _WIN32
    if (_strnicmp(root, real, n) != 0) return false;
#else
    if (strncmp(root, real, n) != 0) return false;
#endif
    return real[n] == '\0' || real[n] == SEP || (n > 0 && root[n - 1] == SEP);
}

/* ---- the file system, per system ------------------------------------------- */

typedef bool (*entry_fn)(void *ctx, const char *name);

#ifdef _WIN32

/* Windows paths go to the wide calls in the \\?\ form, which lifts MAX_PATH;
 * the resolved paths sigil keeps already have it. */
static wchar_t *wide(const char *path) {
    return sigil_wide_path(path);
}

static char *narrow(const wchar_t *w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    char *out = n > 0 ? (char *)malloc((size_t)n) : NULL;
    if (out && !WideCharToMultiByte(CP_UTF8, 0, w, -1, out, n, NULL, NULL)) {
        free(out);
        out = NULL;
    }
    return out;
}

/* `path` made absolute in the \\?\ form: \\?\C:\dir or \\?\UNC\server\share\dir. */
static char *long_form(const char *path) {
    if (strncmp(path, "\\\\?\\", 4) == 0) return dup_str(path);
    wchar_t *w = sigil_wide_path(path);
    if (!w) return NULL;
    for (wchar_t *p = w; *p; p++) {
        if (*p == L'/') *p = L'\\';
    }
    DWORD n = GetFullPathNameW(w, 0, NULL, NULL);
    wchar_t *full = n ? (wchar_t *)malloc(((size_t)n + 8) * sizeof(wchar_t)) : NULL;
    char *out = NULL;
    if (full) {
        const wchar_t *prefix = L"\\\\?\\";
        size_t skip = 0;
        DWORD got = GetFullPathNameW(w, n, full + 8, NULL);
        if (got && got < n) {
            if (full[8] == L'\\' && full[9] == L'\\') {
                prefix = L"\\\\?\\UNC\\";
                skip = 2;
            }
            size_t plen = wcslen(prefix);
            memmove(full + plen, full + 8 + skip, (wcslen(full + 8 + skip) + 1) * sizeof(wchar_t));
            memcpy(full, prefix, plen * sizeof(wchar_t));
            out = narrow(full);
        }
        free(full);
    }
    free(w);
    return out;
}

/* Where the \\?\ form's folders start: after \\?\C:\ or \\?\UNC\server\share\. */
static size_t fixed_prefix(const char *path) {
    if (strncmp(path, "\\\\?\\UNC\\", 8) == 0) {
        const char *p = strchr(path + 8, '\\');
        p = p ? strchr(p + 1, '\\') : NULL;
        return p ? (size_t)(p - path) + 1 : strlen(path);
    }
    return strncmp(path, "\\\\?\\", 4) == 0 && path[4] && path[5] == ':' ? 7 : 0;
}

static HANDLE open_handle(const char *path) {
    wchar_t *w = wide(path);
    HANDLE h = w ? CreateFileW(w, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                               FILE_FLAG_BACKUP_SEMANTICS, NULL)
                 : INVALID_HANDLE_VALUE;
    free(w);
    return h;
}

/* `path` with every link followed, or NULL when nothing is there. */
static char *real_path(const char *path) {
    HANDLE h = open_handle(path);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    char *out = NULL;
    DWORD n = GetFinalPathNameByHandleW(h, NULL, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    wchar_t *buf = n ? (wchar_t *)malloc(((size_t)n + 1) * sizeof(wchar_t)) : NULL;
    if (buf && GetFinalPathNameByHandleW(h, buf, n + 1, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS) <= n) {
        out = narrow(buf);
    }
    free(buf);
    CloseHandle(h);
    return out;
}

static int kind_of(const char *path) {
    HANDLE h = open_handle(path);
    if (h == INVALID_HANDLE_VALUE) return KIND_NONE;
    BY_HANDLE_FILE_INFORMATION info;
    int kind = KIND_NONE;
    if (GetFileInformationByHandle(h, &info)) {
        kind = (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? KIND_DIR : KIND_FILE;
    }
    CloseHandle(h);
    return kind;
}

static bool is_link(const char *path) {
    wchar_t *w = wide(path);
    DWORD attrs = w ? GetFileAttributesW(w) : INVALID_FILE_ATTRIBUTES;
    free(w);
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT);
}

static bool lexists(const char *path) {
    wchar_t *w = wide(path);
    DWORD attrs = w ? GetFileAttributesW(w) : INVALID_FILE_ATTRIBUTES;
    free(w);
    return attrs != INVALID_FILE_ATTRIBUTES;
}

/* 0 once every entry went to `fn`, 1 when `dir` isn't a folder, -1 when it can't be read. */
static int each_entry(const char *dir, entry_fn fn, void *ctx) {
    char *pattern = join(dir, "*");
    wchar_t *w = pattern ? wide(pattern) : NULL;
    free(pattern);
    if (!w) return -1;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(w, &fd);
    free(w);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND || e == ERROR_DIRECTORY ? 1 : -1;
    }
    int rc = 0;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        char *name = narrow(fd.cFileName);
        if (!name) {
            rc = -1;
            break;
        }
        bool more = fn(ctx, name);
        free(name);
        if (!more) {
            rc = -1;
            break;
        }
    } while (FindNextFileW(h, &fd));
    if (rc == 0 && GetLastError() != ERROR_NO_MORE_FILES) rc = -1;
    FindClose(h);
    return rc;
}

static int make_dir(const char *path) {
    wchar_t *w = wide(path);
    int rc = w && (CreateDirectoryW(w, NULL) || GetLastError() == ERROR_ALREADY_EXISTS) ? 0 : -1;
    free(w);
    return rc;
}

static int remove_file(const char *path) {
    wchar_t *w = wide(path);
    int rc = w && DeleteFileW(w) ? 0 : -1;
    free(w);
    return rc;
}

static int remove_dir(const char *path) {
    wchar_t *w = wide(path);
    int rc = w && RemoveDirectoryW(w) ? 0 : -1;
    free(w);
    return rc;
}

typedef struct {
    HANDLE h;
    char  *path;
} temp_file;

static unsigned long temp_seed(void) {
    return (unsigned long)GetCurrentProcessId() ^ (unsigned long)GetTickCount() ^ (unsigned long)time(NULL);
}

static bool temp_create(temp_file *t, const char *path) {
    wchar_t *w = wide(path);
    t->h = w ? CreateFileW(w, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL) : INVALID_HANDLE_VALUE;
    free(w);
    return t->h != INVALID_HANDLE_VALUE;
}

static bool temp_taken(void) {
    return GetLastError() == ERROR_FILE_EXISTS;
}

static int temp_write(temp_file *t, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    while (len) {
        DWORD chunk = len > 0x40000000u ? 0x40000000u : (DWORD)len, wrote = 0;
        if (!WriteFile(t->h, p, chunk, &wrote, NULL) || wrote == 0) return -1;
        p += wrote;
        len -= wrote;
    }
    return 0;
}

static int temp_close(temp_file *t, bool store) {
    int rc = store && !FlushFileBuffers(t->h) ? -1 : 0;
    if (!CloseHandle(t->h)) rc = -1;
    t->h = INVALID_HANDLE_VALUE;
    return rc;
}

/* ReplaceFileW keeps the target's attributes and security; MoveFileExW puts a new file in place. */
static int temp_rename(temp_file *t, const char *target) {
    wchar_t *wt = wide(t->path), *wd = wide(target);
    int rc = -1;
    if (wt && wd) {
        DWORD attrs = GetFileAttributesW(wd);
        if (attrs != INVALID_FILE_ATTRIBUTES) {
            rc = ReplaceFileW(wd, wt, NULL, REPLACEFILE_IGNORE_MERGE_ERRORS, NULL, NULL) ? 0 : -1;
        } else {
            rc = MoveFileExW(wt, wd, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) ? 0 : -1;
        }
    }
    free(wt);
    free(wd);
    return rc;
}

static int write_part(const char *path, uint64_t offset, const uint8_t *data, size_t len) {
    wchar_t *w = wide(path);
    HANDLE h = w ? CreateFileW(w, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL)
                 : INVALID_HANDLE_VALUE;
    free(w);
    if (h == INVALID_HANDLE_VALUE) return -1;
    LARGE_INTEGER at;
    at.QuadPart = (LONGLONG)offset;
    temp_file f = { h, NULL };
    int rc = SetFilePointerEx(h, at, NULL, FILE_BEGIN) ? temp_write(&f, data, len) : -1;
    if (rc == 0 && !FlushFileBuffers(h)) rc = -1;
    if (!CloseHandle(h)) rc = -1;
    return rc;
}

#else

static char *long_form(const char *path) {
    return dup_str(path);
}

static size_t fixed_prefix(const char *path) {
    return path[0] == '/' ? 1 : 0;
}

static char *real_path(const char *path) {
    return realpath(path, NULL);
}

static int kind_of(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return KIND_NONE;
    return S_ISREG(st.st_mode) ? KIND_FILE : S_ISDIR(st.st_mode) ? KIND_DIR : KIND_OTHER;
}

static bool is_link(const char *path) {
    struct stat st;
    return lstat(path, &st) == 0 && S_ISLNK(st.st_mode);
}

static bool lexists(const char *path) {
    struct stat st;
    return lstat(path, &st) == 0;
}

static int each_entry(const char *dir, entry_fn fn, void *ctx) {
    DIR *d = opendir(dir);
    if (!d) return errno == ENOENT || errno == ENOTDIR ? 1 : -1;
    int rc = 0;
    for (;;) {
        errno = 0;
        struct dirent *e = readdir(d);
        if (!e) {
            if (errno) rc = -1;
            break;
        }
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        if (!fn(ctx, e->d_name)) {
            rc = -1;
            break;
        }
    }
    closedir(d);
    return rc;
}

static int make_dir(const char *path) {
    return mkdir(path, 0777) == 0 || errno == EEXIST ? 0 : -1;
}

static int remove_file(const char *path) {
    return unlink(path) == 0 ? 0 : -1;
}

static int remove_dir(const char *path) {
    return rmdir(path) == 0 ? 0 : -1;
}

typedef struct {
    int   fd;
    char *path;
} temp_file;

static unsigned long temp_seed(void) {
    return (unsigned long)getpid() ^ (unsigned long)time(NULL) ^ (unsigned long)clock();
}

static bool temp_create(temp_file *t, const char *path) {
    t->fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
    return t->fd >= 0;
}

static bool temp_taken(void) {
    return errno == EEXIST;
}

static int temp_write(temp_file *t, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    while (len) {
        ssize_t wrote = write(t->fd, p, len > 0x40000000u ? 0x40000000u : len);
        if (wrote < 0 && errno == EINTR) continue;
        if (wrote <= 0) return -1;
        p += wrote;
        len -= (size_t)wrote;
    }
    return 0;
}

static int temp_close(temp_file *t, bool store) {
    int rc = store && fsync(t->fd) != 0 ? -1 : 0;
    if (close(t->fd) != 0) rc = -1;
    t->fd = -1;
    return rc;
}

/* The target keeps its permissions; the folder is stored so the rename outlives a power cut. */
static int temp_rename(temp_file *t, const char *target) {
    struct stat st;
    if (stat(target, &st) == 0 && chmod(t->path, st.st_mode & 07777) != 0) return -1;
    if (rename(t->path, target) != 0) return -1;
    const char *slash = strrchr(target, '/');
    if (slash) {
        char *dir = dup_str(target);
        if (dir) {
            dir[slash == target ? 1 : (size_t)(slash - target)] = '\0';
            int fd = open(dir, O_RDONLY);
            if (fd >= 0) {
                fsync(fd);
                close(fd);
            }
            free(dir);
        }
    }
    return 0;
}

static int write_part(const char *path, uint64_t offset, const uint8_t *data, size_t len) {
    int fd = open(path, O_WRONLY);
    if (fd < 0) return -1;
    temp_file f = { fd, NULL };
    int rc = lseek(fd, (off_t)offset, SEEK_SET) == (off_t)offset ? temp_write(&f, data, len) : -1;
    if (rc == 0 && fsync(fd) != 0) rc = -1;
    if (close(fd) != 0) rc = -1;
    return rc;
}

#endif

/* Creates each missing folder of `path` past its first `from` bytes. */
static int make_dirs(char *path, size_t from) {
    size_t len = strlen(path);
    for (size_t i = from; i <= len; i++) {
        if (path[i] != SEP && path[i] != '\0') continue;
        if (i == from || path[i - 1] == SEP) continue;
        char saved = path[i];
        path[i] = '\0';
        int rc = kind_of(path) == KIND_DIR ? 0 : make_dir(path);
        path[i] = saved;
        if (rc != 0) return -1;
    }
    return 0;
}

/* ---- resolving a path under the root ----------------------------------------- */

static bool root_ready(sigil_save_folder *f, bool create) {
    if (f->root_real) return true;
    if (create) {
        char *abs = long_form(f->root);
        int rc = abs ? make_dirs(abs, fixed_prefix(abs)) : -1;
        free(abs);
        if (rc != 0) return false;
    }
    char *abs = long_form(f->root);
    f->root_real = abs ? real_path(abs) : NULL;
    free(abs);
    return f->root_real && kind_of(f->root_real) == KIND_DIR;
}

static bool relative_ok(const char *rel) {
    if (!sigil_sync_path_inside(rel)) return false;
#ifdef _WIN32
    if (strchr(rel, ':')) return false;
#endif
    return true;
}

/* `rel` under the root, every link followed. A path that isn't there yet is
 * its deepest folder that is there, resolved, followed by the rest as given.
 * NULL when `rel` leaves the root or can't be resolved. */
static char *resolve(sigil_save_folder *f, const char *rel, bool create_root) {
    if (!relative_ok(rel) || !root_ready(f, create_root)) return NULL;
    char *full = join(f->root_real, rel);
    if (!full) return NULL;
    char *real = real_path(full);
    if (real) {
        free(full);
        if (inside(f->root_real, real)) return real;
        free(real);
        return NULL;
    }
    if (lexists(full)) {
        free(full);
        return NULL;
    }
    size_t root_len = strlen(f->root_real);
    char *out = NULL;
    for (size_t i = strlen(full); i > root_len; i--) {
        if (full[i - 1] != SEP) continue;
        full[i - 1] = '\0';
        char *base = real_path(full);
        bool there = lexists(full);
        full[i - 1] = SEP;
        if (!base && there) break;
        if (!base) continue;
        if (inside(f->root_real, base)) out = join(base, full + i);
        free(base);
        break;
    }
    free(full);
    return out;
}

/* ---- the callbacks ------------------------------------------------------------ */

static sigil_io *folder_open(void *ctx, const char *rel) {
    char *path = resolve((sigil_save_folder *)ctx, rel, false);
    sigil_io *io = path && kind_of(path) == KIND_FILE ? sigil_io_open_file(path) : NULL;
    free(path);
    return io;
}

/* Writes a temporary file beside `target`, filled by `fill`, and renames it over `target`. */
static int replace_file(const char *target, int (*fill)(temp_file *t, const void *src), const void *src) {
    if (kind_of(target) == KIND_DIR) return -1;
    const char *slash = strrchr(target, SEP);
    if (!slash) return -1;
    size_t dir_len = (size_t)(slash - target) + 1;
    temp_file t;
    t.path = (char *)malloc(dir_len + 32);
    if (!t.path) return -1;
    unsigned long seed = temp_seed() ^ (unsigned long)(uintptr_t)&t;
    bool made = false;
    for (unsigned long i = 0; i < TEMP_ATTEMPTS && !made; i++) {
        snprintf(t.path, dir_len + 32, "%.*s.sigil-%08lx.tmp", (int)dir_len, target,
                 (seed + i * 2654435761ul) & 0xFFFFFFFFul);
        made = temp_create(&t, t.path);
        if (!made && !temp_taken()) break;
    }
    if (!made) {
        free(t.path);
        return -1;
    }
    int rc = fill(&t, src);
    rc = temp_close(&t, rc == 0) == 0 && rc == 0 ? 0 : -1;
    if (rc == 0) rc = temp_rename(&t, target);
    if (rc != 0) remove_file(t.path);
    free(t.path);
    return rc;
}

/* The path to write `rel` at, with the folders above it made. */
static char *write_target(sigil_save_folder *f, const char *rel) {
    char *path = resolve(f, rel, true);
    if (!path) return NULL;
    char *slash = strrchr(path, SEP);
    if (!slash) {
        free(path);
        return NULL;
    }
    *slash = '\0';
    int dir_kind = make_dirs(path, strlen(f->root_real)) == 0 ? kind_of(path) : KIND_NONE;
    *slash = SEP;
    if (dir_kind != KIND_DIR) {
        free(path);
        return NULL;
    }
    return path;
}

typedef struct {
    const uint8_t *data;
    size_t         len;
} bytes_src;

static int fill_bytes(temp_file *t, const void *src) {
    const bytes_src *b = (const bytes_src *)src;
    return temp_write(t, b->data, b->len);
}

static int fill_stream(temp_file *t, const void *src) {
    const sigil_io *io = (const sigil_io *)src;
    uint8_t *chunk = (uint8_t *)malloc(COPY_CHUNK);
    if (!chunk) return -1;
    int64_t size = io->size ? io->size(io->ctx) : -1;
    uint64_t at = 0;
    int rc = 0;
    while (size < 0 || at < (uint64_t)size) {
        size_t want = COPY_CHUNK;
        if (size >= 0 && (uint64_t)size - at < want) want = (size_t)((uint64_t)size - at);
        int got = io->read(io->ctx, at, chunk, want);
        if (got == 0 && size < 0) break;
        if (got <= 0 || temp_write(t, chunk, (size_t)got) != 0) {
            rc = -1;
            break;
        }
        at += (uint64_t)got;
    }
    free(chunk);
    return rc;
}

static int folder_write(void *ctx, const char *rel, const uint8_t *data, size_t len) {
    char *path = write_target((sigil_save_folder *)ctx, rel);
    bytes_src src = { data, len };
    int rc = path ? replace_file(path, fill_bytes, &src) : -1;
    free(path);
    return rc;
}

static int folder_write_from(void *ctx, const char *rel, const sigil_io *src) {
    if (!src || !src->read) return -1;
    char *path = write_target((sigil_save_folder *)ctx, rel);
    int rc = path ? replace_file(path, fill_stream, src) : -1;
    free(path);
    return rc;
}

static int folder_write_at(void *ctx, const char *rel, uint64_t offset, const uint8_t *data, size_t len) {
    char *path = resolve((sigil_save_folder *)ctx, rel, false);
    int rc = path && kind_of(path) == KIND_FILE ? write_part(path, offset, data, len) : -1;
    free(path);
    return rc;
}

/* `from` must be a file; `to` resolves as a write's target does. */
static int folder_rename(void *ctx, const char *from, const char *to) {
    sigil_save_folder *f = (sigil_save_folder *)ctx;
    char *source = resolve(f, from, false);
    char *target = source && kind_of(source) == KIND_FILE ? write_target(f, to) : NULL;
    int rc = -1;
    if (target && kind_of(target) != KIND_DIR) {
        temp_file t;
        memset(&t, 0, sizeof(t));
        t.path = source;
        rc = temp_rename(&t, target);
    }
    free(target);
    free(source);
    return rc;
}

/* The link itself goes, not what it leads to, so only the folder above it is resolved. */
static int folder_remove(void *ctx, const char *rel) {
    sigil_save_folder *f = (sigil_save_folder *)ctx;
    size_t n = strlen(rel);
    bool dir = n > 0 && rel[n - 1] == '/';
    char *trimmed = dup_str(rel);
    if (!trimmed) return -1;
    while (n > 0 && trimmed[n - 1] == '/') trimmed[--n] = '\0';
    const char *slash = strrchr(trimmed, '/');
    char *parent = NULL;
    if (slash) {
        trimmed[slash - trimmed] = '\0';
        parent = resolve(f, trimmed, false);
        trimmed[slash - trimmed] = '/';
    } else if (relative_ok(trimmed) && root_ready(f, false)) {
        parent = dup_str(f->root_real);
    }
    const char *leaf = slash ? slash + 1 : trimmed;
    char *path = parent && relative_ok(trimmed) && kind_of(parent) == KIND_DIR ? join(parent, leaf) : NULL;
    int rc = -1;
    if (path) {
        char *real = is_link(path) ? real_path(path) : NULL;
        bool escapes = real && !inside(f->root_real, real);
        if (!escapes) rc = dir && !is_link(path) ? remove_dir(path) : remove_file(path);
        free(real);
    }
    free(path);
    free(parent);
    free(trimmed);
    return rc;
}

static int folder_make_dir(void *ctx, const char *rel) {
    sigil_save_folder *f = (sigil_save_folder *)ctx;
    char *path = resolve(f, rel, true);
    int rc = path && make_dirs(path, strlen(f->root_real)) == 0 && kind_of(path) == KIND_DIR ? 0 : -1;
    free(path);
    return rc;
}

/* ---- the listing ---------------------------------------------------------------- */

static int add_listed(sigil_save_folder *f, const char *rel) {
    if (f->listing_count == f->listing_cap) {
        size_t cap = f->listing_cap ? f->listing_cap * 2 : 64;
        char **grown = (char **)realloc(f->listing, cap * sizeof(*grown));
        if (!grown) return SIGIL_ERR_OOM;
        f->listing = grown;
        f->listing_cap = cap;
    }
    char *copy = dup_str(rel);
    if (!copy) return SIGIL_ERR_OOM;
    f->listing[f->listing_count++] = copy;
    return SIGIL_OK;
}

/* What `path` is, following a link that stays under the root; a link that
 * leaves it, or leads nowhere, is nothing. */
static int entry_kind(const sigil_save_folder *f, const char *path) {
    if (is_link(path)) {
        char *real = real_path(path);
        bool ok = real && inside(f->root_real, real);
        free(real);
        if (!ok) return KIND_NONE;
    }
    return kind_of(path);
}

typedef struct {
    sigil_save_folder *folder;
    const char        *dir;       /* the folder being read */
    const char        *relative;  /* its root-relative path, "" for the root */
    int                depth;     /* levels left to read, below this one */
    bool               recurse;
    bool               empty;     /* nothing in the folder so far but sigil's temporary files */
    int                rc;
} list_walk;

static int list_dir(sigil_save_folder *f, const char *dir, const char *relative, int depth, bool recurse, bool *empty);

static bool list_entry(void *ctx, const char *name) {
    list_walk *w = (list_walk *)ctx;
    char *path = join(w->dir, name);
    size_t rlen = strlen(w->relative);
    char *rel = (char *)malloc(rlen + strlen(name) + 3);
    if (!path || !rel) {
        free(path);
        free(rel);
        w->rc = SIGIL_ERR_OOM;
        return false;
    }
    snprintf(rel, rlen + strlen(name) + 3, "%s%s%s", w->relative, rlen ? "/" : "", name);
    int kind = entry_kind(w->folder, path);
    bool temp = kind == KIND_FILE && sigil_sync_temp_name(name);
    if (!temp) w->empty = false;
    if (temp) {
        if (w->folder->sweep) remove_file(path);
    } else if (kind == KIND_FILE) {
        w->rc = add_listed(w->folder, rel);
    } else if (kind == KIND_DIR && w->recurse) {
        bool empty = false;
        w->rc = list_dir(w->folder, path, rel, w->depth - 1, true, &empty);
        if (w->rc == SIGIL_OK && empty && w->folder->empty_folders) {
            strcat(rel, "/");
            w->rc = add_listed(w->folder, rel);
        }
    }
    free(path);
    free(rel);
    return w->rc == SIGIL_OK;
}

/* Lists the files in `dir`, and with `recurse` those in its folders, `depth`
 * levels in all. `*empty` is true when `dir` was read and holds nothing. */
static int list_dir(sigil_save_folder *f, const char *dir, const char *relative, int depth, bool recurse, bool *empty) {
    *empty = false;
    if (depth == 0) return SIGIL_OK;
    list_walk w = { f, dir, relative, depth, recurse, true, SIGIL_OK };
    int rc = each_entry(dir, list_entry, &w);
    if (w.rc != SIGIL_OK) return w.rc;
    if (rc < 0) return SIGIL_ERR_IO;
    *empty = w.empty;
    return SIGIL_OK;
}

typedef struct {
    sigil_save_folder *folder;
    const char        *dir;
    const char        *relative;
    const char        *top;
    int                depth;
    char            ***found;
    size_t            *count;
    int                rc;
} base_walk;

static void find_bases(sigil_save_folder *f, const char *dir, const char *relative, const char *top, int depth,
                       char ***found, size_t *count, int *rc);

static bool base_entry(void *ctx, const char *name) {
    base_walk *w = (base_walk *)ctx;
    char *path = join(w->dir, name);
    if (!path) {
        w->rc = SIGIL_ERR_OOM;
        return false;
    }
    if (!is_link(path) && kind_of(path) == KIND_DIR) {
        size_t rlen = strlen(w->relative);
        if (strcmp(name, w->top) == 0) {
            if (rlen) {
                char **grown = (char **)realloc(*w->found, (*w->count + 1) * sizeof(char *));
                char *copy = dup_str(w->relative);
                if (grown) *w->found = grown;
                if (!grown || !copy) {
                    free(copy);
                    w->rc = SIGIL_ERR_OOM;
                } else {
                    (*w->found)[(*w->count)++] = copy;
                }
            }
        } else {
            char *rel = (char *)malloc(rlen + strlen(name) + 2);
            if (!rel) {
                w->rc = SIGIL_ERR_OOM;
            } else {
                snprintf(rel, rlen + strlen(name) + 2, "%s%s%s", w->relative, rlen ? "/" : "", name);
                find_bases(w->folder, path, rel, w->top, w->depth - 1, w->found, w->count, &w->rc);
                free(rel);
            }
        }
    }
    free(path);
    return w->rc == SIGIL_OK;
}

/* The root-relative folders under `dir`, `depth` levels down, that hold `top`.
 * Links aren't followed; a folder that can't be read is passed over. */
static void find_bases(sigil_save_folder *f, const char *dir, const char *relative, const char *top, int depth,
                       char ***found, size_t *count, int *rc) {
    if (depth == 0 || *rc != SIGIL_OK) return;
    base_walk w = { f, dir, relative, top, depth, found, count, SIGIL_OK };
    each_entry(dir, base_entry, &w);
    *rc = w.rc;
}

static int list_layout(sigil_save_folder *f, const char *layout) {
    bool empty = false;
    int rc = list_dir(f, f->root_real, "", 1, false, &empty);
    if (rc != SIGIL_OK) return rc;
    const char *subdirs[SUBDIR_CAP];
    size_t subdir_count = layout ? sigil_save_layout_subdirs(layout, subdirs, SUBDIR_CAP) : 0;
    char **bases = NULL;
    size_t base_count = 0;
    const char *top = layout ? sigil_save_layout_top(layout) : NULL;
    f->empty_folders = top != NULL;
    if (top && subdir_count) {
        char *at = join(f->root_real, top);
        if (!at) return SIGIL_ERR_OOM;
        bool here = kind_of(at) == KIND_DIR;
        free(at);
        if (!here) find_bases(f, f->root_real, "", top, BASE_DEPTH, &bases, &base_count, &rc);
    }
    const char *root_base = "";
    const char *const *base_list = base_count ? (const char *const *)bases : &root_base;
    size_t bases_n = base_count ? base_count : 1;
    for (size_t b = 0; b < bases_n && rc == SIGIL_OK; b++) {
        for (size_t s = 0; s < subdir_count && rc == SIGIL_OK; s++) {
            bool seen = false;
            for (size_t k = 0; k < s; k++) seen = seen || strcmp(subdirs[k], subdirs[s]) == 0;
            if (seen) continue;
            size_t blen = strlen(base_list[b]);
            size_t cap = blen + strlen(subdirs[s]) + 2;
            char *rel = (char *)malloc(cap);
            if (!rel) {
                rc = SIGIL_ERR_OOM;
                break;
            }
            snprintf(rel, cap, "%s%s%s", base_list[b], blen ? "/" : "", subdirs[s]);
            char *dir = join(f->root_real, rel);
            char *real = dir ? real_path(dir) : NULL;
            if (!dir) rc = SIGIL_ERR_OOM;
            else if (real && inside(f->root_real, real) && kind_of(dir) == KIND_DIR) {
                rc = list_dir(f, dir, rel, LIST_DEPTH, true, &empty);
            }
            free(real);
            free(dir);
            free(rel);
        }
    }
    for (size_t b = 0; b < base_count; b++) free(bases[b]);
    free(bases);
    return rc;
}

/* ---- opening ---------------------------------------------------------------------- */

void sigil_save_folder_free(sigil_save_folder *folder) {
    if (!folder) return;
    for (size_t i = 0; i < folder->listing_count; i++) free(folder->listing[i]);
    free(folder->listing);
    free(folder->root_real);
    free(folder->root);
    free(folder);
}

static int open_folder(const char *root, sigil_save_request *req, bool sweep, sigil_save_folder **out) {
    if (out) *out = NULL;
    if (!root || !root[0] || !req || !out) return SIGIL_ERR_INVALID_ARG;
    sigil_save_folder *f = (sigil_save_folder *)calloc(1, sizeof(*f));
    if (!f || !(f->root = dup_str(root)) || !(f->listing = (char **)calloc(1, sizeof(char *)))) {
        sigil_save_folder_free(f);
        return SIGIL_ERR_OOM;
    }
    f->listing_cap = 1;
    f->sweep = sweep;
    char *abs = long_form(root);
    if (!abs) {
        sigil_save_folder_free(f);
        return SIGIL_ERR_IO;
    }
    int kind = kind_of(abs);
    free(abs);
    if (kind != KIND_NONE && kind != KIND_DIR) {
        sigil_save_folder_free(f);
        return SIGIL_ERR_IO;
    }
    if (!req->listing) {
        int rc = kind == KIND_DIR && root_ready(f, false) ? list_layout(f, req->layout) : SIGIL_OK;
        if (rc != SIGIL_OK) {
            sigil_save_folder_free(f);
            return rc;
        }
        req->listing = (const char *const *)f->listing;
        req->listing_count = f->listing_count;
    }
    if (!req->root_path) req->root_path = f->root;
    req->open = folder_open;
    req->open_ctx = f;
    *out = f;
    return SIGIL_OK;
}

int sigil_save_folder_open(const char *root, sigil_save_request *req, sigil_save_folder **out) {
    return open_folder(root, req, false, out);
}

int sigil_sync_folder_open(const char *root, sigil_sync_request *req, sigil_save_folder **out) {
    if (out) *out = NULL;
    if (!req) return SIGIL_ERR_INVALID_ARG;
    int rc = open_folder(root, &req->save, true, out);
    if (rc != SIGIL_OK) return rc;
    req->write = folder_write;
    req->write_at = folder_write_at;
    req->write_from = folder_write_from;
    req->remove = folder_remove;
    req->rename = folder_rename;
    req->make_dir = folder_make_dir;
    req->write_ctx = *out;
    return SIGIL_OK;
}
