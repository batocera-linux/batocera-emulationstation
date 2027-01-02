// SPDX-License-Identifier: MPL-2.0
/* Collect and restore for N64 cartridges. The unit is the neutral form, a
 * zip of the regions the game uses (n64_save.h), or for a game using one
 * region that region's own file; the files on disk are the emulator's own:
 * the libretro cores' one .srm, mupen64plus's .eep, .sra, .fla and four-pak
 * .mpk, or Project64's with a .mpk per controller. */
#include "sync_internal.h"
#include "n64_save.h"

/* A .srm with a 64DD disk appended (parallel_n64) */
#define N64_MAX_FILE (N64_BLOB_SIZE + 0x4400000u)

/* What one emulator file holds. */
typedef enum { FILE_OTHER = 0, FILE_BLOB, FILE_REGION, FILE_PAKS } file_kind;

typedef struct {
    char path[SIGIL_SAVE_PATH_MAX];   /* "" when the emulator keeps no such file for the game */
    bool present;
} n64_file;

/* The game's files on disk, one slot per kind: the .srm, each region's own
 * file, and mupen64plus's four-pak .mpk. */
typedef struct {
    n64_file blob;
    n64_file region[N64_REGION_COUNT];
    n64_file paks;
    bool     per_controller;   /* Project64: a .mpk per controller, <name>_Cont_<n>.mpk */
    char     base[SIGIL_SAVE_PATH_MAX];   /* a present file's path without its extension, or "" */
} n64_files;

/* The pak a Project64 <name>_Cont_<n>.mpk holds, or -1. */
static int controller_of(const char *path) {
    size_t n = strlen(path);
    if (n < 11 || !sigil_ends_with_nocase(path, ".mpk") || strncmp(path + n - 11, "_Cont_", 6) != 0) return -1;
    char c = path[n - 5];
    return c >= '1' && c <= '4' ? N64_PAK1 + (c - '1') : -1;
}

static file_kind kind_of(const char *path, int *region) {
    *region = controller_of(path);
    if (*region >= 0) return FILE_REGION;
    if (sigil_ends_with_nocase(path, ".srm")) return FILE_BLOB;
    if (sigil_ends_with_nocase(path, ".mpk")) return FILE_PAKS;
    *region = sigil_ends_with_nocase(path, ".eep") ? N64_EEPROM : sigil_ends_with_nocase(path, ".sra") ? N64_SRAM
            : sigil_ends_with_nocase(path, ".fla") ? N64_FLASH : -1;
    return *region >= 0 ? FILE_REGION : FILE_OTHER;
}

static n64_file *slot_for(n64_files *f, file_kind kind, int region) {
    if (kind == FILE_BLOB) return &f->blob;
    if (kind == FILE_PAKS) return &f->paks;
    return kind == FILE_REGION ? &f->region[region] : NULL;
}

/* The game's files the layout names: present ones from the listing, and the
 * path of each the emulator would create where sigil can spell it. Two
 * present files of one kind are SIGIL_ERR_AMBIGUOUS, both in `problem`. */
static int files_of(const sigil_sync_request *req, n64_files *f, char problem[SIGIL_SAVE_PATH_MAX]) {
    memset(f, 0, sizeof(*f));
    f->per_controller = req->save.layout && strcmp(req->save.layout, "project64") == 0;
    sigil_save_unit *unit = NULL;
    int rc = sigil_save_resolve(&req->save, &unit);
    if (rc != SIGIL_OK) return rc;
    for (size_t i = 0; i < unit->member_count + unit->expected_count && rc == SIGIL_OK; i++) {
        bool present = i < unit->member_count;
        const sigil_save_member *m = present ? &unit->members[i] : &unit->expected[i - unit->member_count];
        int region = -1;
        file_kind kind = kind_of(m->path, &region);
        n64_file *slot = slot_for(f, kind, region);
        if (!slot) continue;
        if (slot->present && present) {
            snprintf(problem, SIGIL_SAVE_PATH_MAX, "%s\n%s", slot->path, m->path);
            rc = SIGIL_ERR_AMBIGUOUS;
        } else if (!slot->present) {
            snprintf(slot->path, sizeof(slot->path), "%s", m->path);
            slot->present = present;
        }
        if (present && !f->base[0]) {
            const char *dot = strrchr(m->path, '.');
            int cut = controller_of(m->path) >= 0 ? 11 : dot ? (int)strlen(dot) : 0;
            snprintf(f->base, sizeof(f->base), "%.*s", (int)strlen(m->path) - cut, m->path);
        }
    }
    sigil_save_unit_free(unit);
    return rc;
}

static int read_into(const sigil_sync_request *req, const char *path, uint8_t **data, size_t *len) {
    int rc = sigil_sync_read_file(req, path, N64_MAX_FILE, data, len);
    return rc == SIGIL_ERR_NOT_FOUND ? SIGIL_ERR_IO : rc;
}

/* The game's save as the files on disk hold it. */
static int read_local(const sigil_sync_request *req, const n64_files *f, n64_save *s) {
    memset(s, 0, sizeof(*s));
    s->eeprom_len = N64_EEPROM_4K;
    uint8_t *data = NULL;
    size_t len = 0;
    int rc = SIGIL_OK;
    if (f->blob.present) {
        rc = read_into(req, f->blob.path, &data, &len);
        if (rc == SIGIL_OK) n64_take_blob(s, data, len);
        free(data);
    }
    if (rc == SIGIL_OK && f->paks.present) {
        data = NULL;
        rc = read_into(req, f->paks.path, &data, &len);
        for (size_t p = 0; rc == SIGIL_OK && p < N64_PAKS; p++) {
            size_t at = p * N64_PAK_SIZE;
            n64_take(s, N64_PAK1 + (int)p, data + (len > at ? at : 0), len > at ? len - at : 0);
        }
        free(data);
    }
    for (int r = 0; r < N64_REGION_COUNT && rc == SIGIL_OK; r++) {
        if (!f->region[r].present) continue;
        data = NULL;
        rc = read_into(req, f->region[r].path, &data, &len);
        if (rc == SIGIL_OK) n64_take(s, r, data, len);
        free(data);
    }
    return rc;
}

/* The neutral unit's members and RomM's identity and, when `content` is set,
 * content hash over them; `members` borrow `s`. */
static size_t neutral_members(n64_save *s, sigil_zip_member members[N64_REGION_COUNT], char identity[33],
                              char *content) {
    sigil_named_md5 parts[N64_REGION_COUNT];
    size_t n = 0;
    for (int r = 0; r < N64_REGION_COUNT; r++) {
        if (!s->present[r]) continue;
        snprintf(members[n].name, sizeof(members[n].name), "%s", n64_region_name(r));
        members[n].data = n64_region_bytes(s, r, &members[n].len);
        snprintf(parts[n].name, sizeof(parts[n].name), "%s", members[n].name);
        sigil_md5_of(members[n].data, members[n].len, parts[n].md5);
        n++;
    }
    identity[0] = '\0';
    if (n) sigil_identity_hash(parts, n, identity);
    if (n && content) sigil_named_hash(parts, n, content);
    return n;
}

/* The region `s` holds when it holds exactly one, else -1. */
static int lone_region(const n64_save *s) {
    int region = -1;
    for (int r = 0; r < N64_REGION_COUNT; r++) {
        if (!s->present[r]) continue;
        if (region >= 0) return -1;
        region = r;
    }
    return region;
}

/* The name `s` travels under: its lone region's neutral member name, which
 * RomM requires of a neutral N64 unit of one file, else the stem's zip. */
static void unit_artifact(const sigil_sync_request *req, const n64_save *s, sigil_sync_result *r) {
    int region = lone_region(s);
    if (region >= 0) {
        snprintf(r->artifact, sizeof(r->artifact), "%s", n64_region_name(region));
    } else {
        sigil_sync_cart_name(req, ".zip", r->artifact, sizeof(r->artifact));
    }
}

/* A unit of one region: that region's neutral member alone, the bytes the
 * zip would hold under the same name (SRAM and flash in bus order, EEPROM at
 * the length the game uses). */
static int raw_unit(n64_save *s, int region, sigil_sync_result *r) {
    size_t len = 0;
    const uint8_t *bytes = n64_region_bytes(s, region, &len);
    r->data = (uint8_t *)malloc(len);
    if (!r->data) return SIGIL_ERR_OOM;
    memcpy(r->data, bytes, len);
    r->len = len;
    sigil_md5_of(r->data, len, r->content_hash);
    r->shape = SIGIL_SAVE_SHAPE_SINGLE;
    return SIGIL_OK;
}

int sigil_sync_collect_n64(sigil_sync_ctx *x, sigil_sync_result *r) {
    n64_files f;
    int rc = files_of(x->req, &f, r->problem);
    n64_save *s = rc == SIGIL_OK ? (n64_save *)calloc(1, sizeof(*s)) : NULL;
    if (rc == SIGIL_OK && !s) rc = SIGIL_ERR_OOM;
    if (rc == SIGIL_OK) rc = read_local(x->req, &f, s);
    sigil_zip_member members[N64_REGION_COUNT];
    size_t n = rc == SIGIL_OK ? neutral_members(s, members, r->identity_hash, r->content_hash) : 0;
    if (n == 1) {
        rc = raw_unit(s, lone_region(s), r);
    } else if (n) {
        rc = sigil_zip_store(members, n, &r->data, &r->len);
        r->shape = SIGIL_SAVE_SHAPE_MULTI;
    }
    if (n) unit_artifact(x->req, s, r);
    free(s);
    return rc;
}

/* ---- restore ------------------------------------------------------------------ */

/* An emulator's file named `name` into `s`, as its name says what it holds. */
static int take_file(n64_save *s, const char *name, const uint8_t *data, size_t len) {
    int region = -1;
    switch (kind_of(name, &region)) {
    case FILE_BLOB:
        n64_take_blob(s, data, len);
        return SIGIL_OK;
    case FILE_PAKS:
        for (size_t p = 0; p < N64_PAKS; p++) {
            size_t at = p * N64_PAK_SIZE;
            n64_take(s, N64_PAK1 + (int)p, data + (len > at ? at : 0), len > at ? len - at : 0);
        }
        return SIGIL_OK;
    case FILE_REGION:
        n64_take(s, region, data, len);
        return SIGIL_OK;
    default:
        return SIGIL_ERR_UNSUPPORTED_FORMAT;
    }
}

static int take_member(void *ctx, const sigil_zip_member *m) {
    n64_save *s = (n64_save *)ctx;
    int region = n64_region_of(m->name);
    if (region >= 0) return n64_take_neutral(s, region, m->data, m->len) ? SIGIL_OK : SIGIL_ERR_UNSUPPORTED_FORMAT;
    return take_file(s, m->name, m->data, m->len);
}

/* The kinds of save a lone file can be. */
typedef enum { LONE_ANY = 0, LONE_EEPROM, LONE_PAK, LONE_SRAM, LONE_FLASH } lone_kind;

static lone_kind lone_kind_of(int region) {
    if (region == N64_EEPROM) return LONE_EEPROM;
    if (region >= N64_PAK1 && region <= N64_PAK4) return LONE_PAK;
    return region == N64_SRAM ? LONE_SRAM : region == N64_FLASH ? LONE_FLASH : LONE_ANY;
}

/* What a lone file's stored name hints: the kind it names (a neutral member
 * name or an emulator file's extension; LONE_ANY for a libretro .srm or any
 * other name), the pak a lone pak goes to (a neutral pakN, or Project64's
 * _Cont_<n>.mpk), pak 1 when it names none, and whether the bytes are in the
 * emulators' word-swapped order (an emulator's .sra, .fla or .srm) rather
 * than bus order. */
typedef struct {
    lone_kind kind;
    int       pak;
    bool      swapped;
} name_hint;

static name_hint hint_of(const char *name) {
    name_hint h = { LONE_ANY, N64_PAK1, false };
    if (!name) return h;
    int region = n64_region_of(name);
    if (region < 0) {
        file_kind kind = kind_of(name, &region);
        h.swapped = kind == FILE_BLOB || (kind == FILE_REGION && (region == N64_SRAM || region == N64_FLASH));
        if (kind == FILE_PAKS) h.kind = LONE_PAK;
    }
    if (h.kind == LONE_ANY) h.kind = lone_kind_of(region);
    if (region >= N64_PAK1 && region <= N64_PAK4) h.pak = region;
    return h;
}

/* One region from a lone file, present as the unit holds it, taken out of
 * the word-swapped order when `swapped`. */
static int take_lone(n64_save *s, int region, const uint8_t *data, size_t len, bool swapped) {
    if (!n64_take_neutral(s, region, data, len)) return SIGIL_ERR_UNSUPPORTED_FORMAT;
    if (!swapped) return SIGIL_OK;
    size_t n = 0;
    uint8_t *bytes = n64_region_bytes(s, region, &n);
    n64_swap32(bytes, n);
    return SIGIL_OK;
}

/* The kind a lone file's bytes hold: EEPROM by its size, a controller pak
 * where 0x8000 bytes carry a pak's id block and SRAM where they don't, four
 * paks where 0x20000 bytes start with a pak and flash where they don't;
 * LONE_ANY for any other size. */
static lone_kind lone_bytes_kind(const uint8_t *unit, size_t len) {
    if (len == N64_EEPROM_4K || len == N64_EEPROM_MAX) return LONE_EEPROM;
    if (len == N64_PAK_SIZE) return n64_pak_valid(unit) ? LONE_PAK : LONE_SRAM;
    if (len == N64_FLASH_SIZE) return n64_pak_valid(unit) ? LONE_PAK : LONE_FLASH;
    return LONE_ANY;
}

/* A unit of one file, its kind read from its bytes (lone_bytes_kind), or a
 * libretro .srm by its size. The stored `name` places a lone pak and picks
 * SRAM's and flash's byte order. A name of another kind than the bytes
 * hold (a pakN or .mpk on bytes with no pak id, sram or .sra on a pak) and
 * any other size are refused: sigil can't tell which of the two is wrong. */
static int read_lone(const uint8_t *unit, size_t len, const char *name, n64_save *s) {
    name_hint h = hint_of(name);
    if (len >= N64_BLOB_SIZE) {
        n64_take_blob(s, unit, len);
        return SIGIL_OK;
    }
    lone_kind kind = lone_bytes_kind(unit, len);
    if (kind == LONE_ANY || (h.kind != LONE_ANY && h.kind != kind)) return SIGIL_ERR_UNSUPPORTED_FORMAT;
    switch (kind) {
    case LONE_EEPROM:
        n64_take(s, N64_EEPROM, unit, len);
        return SIGIL_OK;
    case LONE_SRAM:
        return take_lone(s, N64_SRAM, unit, len, h.swapped);
    case LONE_FLASH:
        return take_lone(s, N64_FLASH, unit, len, h.swapped);
    default:
        if (len == N64_PAK_SIZE) return take_lone(s, h.pak, unit, len, false);
        for (size_t p = 0; p < N64_PAKS; p++) n64_take(s, N64_PAK1 + (int)p, unit + p * N64_PAK_SIZE, N64_PAK_SIZE);
        return SIGIL_OK;
    }
}

static bool is_zip(const uint8_t *unit, size_t len) {
    return len >= 4 && sigil_read_le32(unit) == 0x04034b50u;
}

/* A unit of one file of one save type, not a zip or a whole libretro .srm. */
static bool is_lone(const uint8_t *unit, size_t len) {
    return !is_zip(unit, len) && len < N64_BLOB_SIZE;
}

/* The save a unit carries: the neutral zip, a zip of an emulator's files, or
 * one file. */
static int read_unit(const uint8_t *unit, size_t len, const char *name, n64_save *s, sigil_sync_result *r) {
    memset(s, 0, sizeof(*s));
    s->eeprom_len = N64_EEPROM_4K;
    if (is_zip(unit, len)) return sigil_sync_cart_read_zip(unit, len, N64_MAX_FILE, take_member, s, r);
    return read_lone(unit, len, name, s);
}

static bool any_present(const n64_save *s, int first, int last) {
    for (int r = first; r <= last; r++) {
        if (s->present[r]) return true;
    }
    return false;
}

/* A file restore writes or removes. */
typedef struct {
    char     path[SIGIL_SAVE_PATH_MAX];
    uint8_t *data;   /* NULL: remove the file */
    size_t   len;
} n64_write;

typedef struct {
    n64_write items[N64_REGION_COUNT + 2];
    size_t    count;
} n64_writes;

static void writes_free(n64_writes *w) {
    for (size_t i = 0; i < w->count; i++) free(w->items[i].data);
}

/* The path of a file restore creates: the layout's own, else `base` with `tail`. */
static bool new_path(const n64_file *file, const char *base, const char *tail, char out[SIGIL_SAVE_PATH_MAX]) {
    if (file->path[0]) return snprintf(out, SIGIL_SAVE_PATH_MAX, "%s", file->path) < SIGIL_SAVE_PATH_MAX;
    return base[0] && snprintf(out, SIGIL_SAVE_PATH_MAX, "%s%s", base, tail) < SIGIL_SAVE_PATH_MAX;
}

static int add_write(n64_writes *w, const char *path, uint8_t *data, size_t len) {
    n64_write *item = &w->items[w->count++];
    snprintf(item->path, sizeof(item->path), "%s", path);
    item->data = data;
    item->len = len;
    return SIGIL_OK;
}

/* One file holding `region` of `s`, or its removal when `s` lacks it, the
 * file is there and the unit is the game's whole save rather than `lone`. */
static int plan_region(n64_writes *w, const n64_files *f, const n64_save *s, int region, const char *tail, bool lone) {
    const n64_file *file = &f->region[region];
    if (!s->present[region]) return file->present && !lone ? add_write(w, file->path, NULL, 0) : SIGIL_OK;
    char path[SIGIL_SAVE_PATH_MAX];
    if (!new_path(file, f->base, tail, path)) return SIGIL_ERR_NO_TARGET;
    uint8_t *data = (uint8_t *)malloc(N64_FLASH_SIZE);
    if (!data) return SIGIL_ERR_OOM;
    return add_write(w, path, data, n64_give(s, region, data));
}

/* mupen64plus's .mpk: the unit's paks, and for each it lacks the pak already
 * there when the game never used it or the unit is `lone`, else a formatted
 * one. A unit with no pak removes the .mpk only when it is the game's whole
 * save. */
static int plan_paks(const sigil_sync_request *req, n64_writes *w, const n64_files *f, const n64_save *s,
                     const n64_save *local, bool lone) {
    if (!any_present(s, N64_PAK1, N64_PAK4)) {
        return f->paks.present && !lone ? add_write(w, f->paks.path, NULL, 0) : SIGIL_OK;
    }
    char path[SIGIL_SAVE_PATH_MAX];
    if (!new_path(&f->paks, f->base, ".mpk", path)) return SIGIL_ERR_NO_TARGET;
    uint8_t *data = (uint8_t *)malloc(N64_PAKS * N64_PAK_SIZE);
    uint8_t *old = NULL;
    size_t old_len = 0;
    int rc = data ? SIGIL_OK : SIGIL_ERR_OOM;
    if (rc == SIGIL_OK && f->paks.present) rc = read_into(req, f->paks.path, &old, &old_len);
    for (int p = 0; p < (int)N64_PAKS && rc == SIGIL_OK; p++) {
        uint8_t *at = data + (size_t)p * N64_PAK_SIZE;
        bool keep = old && old_len >= (size_t)(p + 1) * N64_PAK_SIZE && (lone || !local->present[N64_PAK1 + p]);
        if (s->present[N64_PAK1 + p]) n64_give(s, N64_PAK1 + p, at);
        else if (keep) memcpy(at, old + (size_t)p * N64_PAK_SIZE, N64_PAK_SIZE);
        else n64_pak_formatted(at);
    }
    free(old);
    if (rc != SIGIL_OK) {
        free(data);
        return rc;
    }
    return add_write(w, path, data, N64_PAKS * N64_PAK_SIZE);
}

/* The libretro .srm: the unit's regions over what is there, a 64DD disk after
 * it kept, and every other region kept when the unit is `lone`. */
static int plan_blob(const sigil_sync_request *req, n64_writes *w, const n64_files *f, const n64_save *s, bool lone) {
    if (!f->blob.path[0]) return SIGIL_ERR_NO_TARGET;
    uint8_t *old = NULL;
    size_t old_len = 0;
    int rc = f->blob.present ? read_into(req, f->blob.path, &old, &old_len) : SIGIL_OK;
    size_t len = old_len > N64_BLOB_SIZE ? old_len : N64_BLOB_SIZE;
    uint8_t *data = rc == SIGIL_OK ? (uint8_t *)malloc(len) : NULL;
    if (rc == SIGIL_OK && !data) rc = SIGIL_ERR_OOM;
    if (rc == SIGIL_OK) rc = n64_give_blob(s, old, old_len, lone, data);
    if (rc == SIGIL_OK && len > N64_BLOB_SIZE) memcpy(data + N64_BLOB_SIZE, old + N64_BLOB_SIZE, len - N64_BLOB_SIZE);
    free(old);
    if (rc != SIGIL_OK) {
        free(data);
        return rc;
    }
    return add_write(w, f->blob.path, data, len);
}

/* The writes that put `s` on disk. A `lone` unit, one file of one save type,
 * touches only the files of the type it holds; a zip or a whole .srm is the
 * game's whole save, and removes the files of the types it lacks. */
static int plan(const sigil_sync_request *req, n64_writes *w, const n64_files *f, const n64_save *s,
                const n64_save *local, bool lone) {
    if (f->blob.path[0]) return plan_blob(req, w, f, s, lone);
    static const char *const TAILS[N64_REGION_COUNT] = {
        ".eep", "_Cont_1.mpk", "_Cont_2.mpk", "_Cont_3.mpk", "_Cont_4.mpk", ".sra", ".fla",
    };
    int rc = SIGIL_OK;
    for (int r = 0; r < N64_REGION_COUNT && rc == SIGIL_OK; r++) {
        bool pak = r >= N64_PAK1 && r <= N64_PAK4;
        if (!pak || f->per_controller) rc = plan_region(w, f, s, r, TAILS[r], lone);
    }
    if (rc == SIGIL_OK && !f->per_controller) rc = plan_paks(req, w, f, s, local, lone);
    return rc;
}

/* The first member of the unit, named for SIGIL_ERR_NO_TARGET. */
static void first_member(const n64_save *s, char problem[SIGIL_SAVE_PATH_MAX]) {
    for (int r = 0; r < N64_REGION_COUNT; r++) {
        if (s->present[r]) {
            snprintf(problem, SIGIL_SAVE_PATH_MAX, "%s", n64_region_name(r));
            return;
        }
    }
}

static int apply(const sigil_sync_request *req, const n64_writes *w) {
    for (size_t i = 0; i < w->count; i++) {
        if (!w->items[i].data && !req->remove) return SIGIL_ERR_INVALID_ARG;
    }
    int rc = SIGIL_OK;
    for (size_t i = 0; i < w->count && rc == SIGIL_OK; i++) {
        const n64_write *item = &w->items[i];
        if (!item->data) rc = sigil_sync_drop(req, item->path);
        else if (!sigil_sync_file_holds(req, item->path, item->data, item->len)) {
            rc = sigil_sync_put(req, item->path, item->data, item->len);
        }
    }
    return rc;
}

int sigil_sync_restore_n64(sigil_sync_ctx *x, const uint8_t *unit, size_t len, sigil_sync_result *r,
                           char local_identity[33]) {
    n64_save *in = (n64_save *)calloc(1, sizeof(*in)), *local = (n64_save *)calloc(1, sizeof(*local));
    n64_files f;
    n64_writes w = { 0 };
    char name[SIGIL_SAVE_ENTRY_MAX];
    bool named = sigil_sync_unit_name(x->req, name);
    int rc = in && local ? read_unit(unit, len, named ? name : NULL, in, r) : SIGIL_ERR_OOM;
    if (rc == SIGIL_ERR_UNSUPPORTED_FORMAT && named && !r->problem[0] && is_lone(unit, len)) {
        snprintf(r->problem, sizeof(r->problem), "%s", x->req->unit_name);
    }
    sigil_zip_member members[N64_REGION_COUNT];
    if (rc == SIGIL_OK && !neutral_members(in, members, r->identity_hash, NULL)) rc = SIGIL_ERR_NOT_FOUND;
    if (rc == SIGIL_OK) {
        r->shape = is_zip(unit, len) ? SIGIL_SAVE_SHAPE_MULTI : SIGIL_SAVE_SHAPE_SINGLE;
        rc = files_of(x->req, &f, r->problem);
    }
    if (rc == SIGIL_OK) rc = read_local(x->req, &f, local);
    if (rc == SIGIL_OK) neutral_members(local, members, local_identity, NULL);
    bool already = false;
    if (rc == SIGIL_OK &&
        sigil_sync_blocks_restore(x, local_identity, r->identity_hash,
                                  sigil_sync_state_get(&x->state, "synced", x->game), &already)) {
        r->conflict = 1;
        rc = SIGIL_ERR_CONFLICT;
    }
    if (rc == SIGIL_OK && !already) {
        rc = plan(x->req, &w, &f, in, local, is_lone(unit, len));
        if (rc == SIGIL_ERR_NO_TARGET) first_member(in, r->problem);
        if (rc == SIGIL_OK) rc = apply(x->req, &w);
    }
    writes_free(&w);
    free(in);
    free(local);
    return rc;
}
