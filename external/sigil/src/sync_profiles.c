// SPDX-License-Identifier: MPL-2.0
/* Collect and restore on layouts whose saves are folders kept per user
 * profile. The unit is a zip of the game's save folders named as the layout's
 * area rows say, never with a profile's id, so it restores under any profile.
 * The state keeps one hash per area: the account area's per profile, the
 * device area's for the whole device.
 *
 * Files move as streams, read and written in chunks, so a save of any size
 * up to the unit's 4 GiB passes through. Xbox 360 content headers are the
 * exception: restore rewrites each in the form its emulator keeps, so each
 * is read whole, up to PROFILE_MAX_MEMBER bytes. */
#include "sync_internal.h"

#define PROFILE_MAX_MEMBER (512u * 1024u * 1024u)

/* The most bytes one file may hold: sigil_collect and sigil_restore, which
 * hold units in memory, cap each file at PROFILE_MAX_MEMBER; the streaming
 * calls hold no file whole and take any that fits the unit. */
static uint64_t member_cap(const sigil_sync_ctx *x) {
    return x->streaming ? UINT64_MAX : PROFILE_MAX_MEMBER;
}

/* A file of the save root, through save.open: SIGIL_ERR_IO when it won't
 * open, since the listing holds it. */
static int open_file(const sigil_sync_ctx *x, const char *path, sigil_io **out) {
    *out = sigil_save_open(x->req->save.open, x->req->save.open_ctx, path);
    return *out ? SIGIL_OK : SIGIL_ERR_IO;
}

/* A file of a folder whose headers convert, read whole. */
static int read_header(const sigil_sync_ctx *x, const char *path, uint8_t **data, size_t *len) {
    int rc = sigil_sync_read_file(x->req, path, PROFILE_MAX_MEMBER, data, len);
    return rc == SIGIL_ERR_NOT_FOUND ? SIGIL_ERR_IO : rc;
}

static const int AREAS[] = { SIGIL_SAVE_AREA_ACCOUNT, SIGIL_SAVE_AREA_DEVICE };
#define AREA_COUNT (sizeof(AREAS) / sizeof(AREAS[0]))

typedef struct {
    sigil_profile_root root;
    char               area_keys[AREA_COUNT][SYNC_KEY_MAX];   /* the state key of each area, by AREAS */
} profile_sync;

/* Settles the root and profile, gives the result the profiles listed, and
 * keys the game's state by the profile. */
static int open_sync(sigil_sync_ctx *x, const sigil_layout_profiles *row, profile_sync *s, sigil_sync_result *r) {
    const sigil_result *game = x->req->save.result;
    if (!game || !game->save_id[0]) return SIGIL_ERR_INVALID_ARG;
    int rc = sigil_profile_root_open(&x->req->save, row, &s->root, r->problem);
    if (rc != SIGIL_OK) return rc;
    if (s->root.profile_count) {
        r->profiles = (sigil_save_profile *)calloc(s->root.profile_count, sizeof(*r->profiles));
        if (!r->profiles) return SIGIL_ERR_OOM;
        memcpy(r->profiles, s->root.profiles, s->root.profile_count * sizeof(*r->profiles));
        r->profile_count = s->root.profile_count;
    }
    snprintf(r->profile, sizeof(r->profile), "%s", s->root.profile);
    char device[SYNC_KEY_MAX];
    snprintf(device, sizeof(device), "%s", x->game);
    if (s->root.profile[0]) {
        char escaped[SYNC_KEY_MAX];
        sigil_sync_escape(s->root.profile, escaped, sizeof(escaped));
        size_t n = strlen(x->game);
        snprintf(x->game + n, sizeof(x->game) - n, "@%s", escaped);
    }
    snprintf(s->area_keys[0], SYNC_KEY_MAX, "%s#account", x->game);
    snprintf(s->area_keys[1], SYNC_KEY_MAX, "%s#device", device);
    return SIGIL_OK;
}

/* The hash over the parts of `area`, or of every part with an area when
 * `area` is negative; "" when there are none. A part restore skips has
 * SIGIL_SAVE_AREA_NONE. */
static void identity_of(const sigil_named_md5 *parts, const int *areas, size_t n, int area, char out[33]) {
    out[0] = '\0';
    sigil_named_md5 *picked = (sigil_named_md5 *)calloc(n ? n : 1, sizeof(*picked));
    size_t m = 0;
    for (size_t i = 0; picked && i < n; i++) {
        if (area < 0 ? areas[i] != SIGIL_SAVE_AREA_NONE : areas[i] == area) picked[m++] = parts[i];
    }
    if (m) sigil_named_hash(picked, m, out);
    free(picked);
}

/* RomM's content hash of a unit: every member, skipped or not. */
static void content_of(const sigil_named_md5 *parts, size_t n, char out[33]) {
    out[0] = '\0';
    sigil_named_md5 *all = (sigil_named_md5 *)calloc(n ? n : 1, sizeof(*all));
    if (!all) return;
    memcpy(all, parts, n * sizeof(*all));
    if (n) sigil_named_hash(all, n, out);
    free(all);
}

static void artifact_of(const profile_sync *s, sigil_sync_result *r) {
    snprintf(r->artifact, sizeof(r->artifact), "%s.zip", s->root.save_id);
}

/* The save folder a header is for: the header's name without ".header"
 * (Xenia's ComputeHeaderPath and PackageHeaderPath). */
static void header_package(const char *path, char out[SIGIL_SAVE_ENTRY_MAX]) {
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    size_t n = strlen(base);
    if (n > 7 && strcmp(base + n - 7, ".header") == 0) n -= 7;
    snprintf(out, SIGIL_SAVE_ENTRY_MAX, "%.*s", (int)n, base);
}

/* The MD5 identity counts for a file of `folder`: for a content header, over
 * what both header forms carry; else `raw`, the file's own. */
static void identity_md5(const sigil_layout_area *folder, const char *name, const uint8_t *data, size_t len,
                         const char raw[33], char out[33]) {
    char package[SIGIL_SAVE_ENTRY_MAX];
    if (folder && folder->header) {
        header_package(name, package);
        if (sigil_x360_header_md5(data, len, package, out)) return;
    }
    memcpy(out, raw, 33);
}

/* Folds the XUID an account save's header names into `maker`; `*mixed` once
 * two of them name different ones. */
static void note_maker(const sigil_layout_area *folder, int area, const uint8_t *data, size_t len,
                       char maker[SIGIL_PROFILE_ID_MAX], bool *mixed) {
    if (!folder || !folder->header || area != SIGIL_SAVE_AREA_ACCOUNT) return;
    char named[SIGIL_PROFILE_ID_MAX];
    sigil_x360_header_maker(data, len, named);
    if (!named[0]) return;
    if (!maker[0]) snprintf(maker, SIGIL_PROFILE_ID_MAX, "%s", named);
    else if (strcmp(maker, named) != 0) *mixed = true;
}

/* ---- collect ------------------------------------------------------------------ */

/* Writes file `f` into the unit. `raw` gets the MD5 of its bytes, `identity`
 * the MD5 identity counts for it; a content header's maker folds into `maker`. */
static int add_file(const sigil_sync_ctx *x, sigil_zip_writer *w, const sigil_profile_file *f, char raw[33],
                    char identity[33], char maker[SIGIL_PROFILE_ID_MAX], bool *mixed) {
    if (f->folder && f->folder->header) {
        uint8_t *data = NULL;
        size_t len = 0;
        int rc = read_header(x, f->path, &data, &len);
        if (rc != SIGIL_OK) return rc;
        sigil_mem_view view;
        sigil_io io;
        sigil_io_over_mem(&io, &view, data, len);
        rc = sigil_zip_writer_add(w, f->entry, &io, raw);
        if (rc == SIGIL_OK) {
            identity_md5(f->folder, f->entry, data, len, raw, identity);
            note_maker(f->folder, f->area, data, len, maker, mixed);
        }
        free(data);
        return rc;
    }
    sigil_io *io = NULL;
    int rc = open_file(x, f->path, &io);
    if (rc == SIGIL_OK) rc = sigil_zip_writer_add(w, f->entry, io, raw);
    sigil_io_close(io);
    if (rc == SIGIL_OK) memcpy(identity, raw, 33);
    return rc;
}

/* The game's files, then its empty folders, into a zip where x->unit_to
 * says, with each file's MD5 and identity MD5; r->data and r->len take the
 * zip when it goes in the result, and r->unit_size its length in every case. */
static int write_unit(const sigil_sync_ctx *x, const sigil_profile_file *files, size_t n,
                      const sigil_profile_file *empty, size_t empty_count, sigil_named_md5 *raw,
                      sigil_named_md5 *parts, sigil_sync_result *r) {
    sigil_mem_sink mem;
    sigil_unit_sink own;
    sigil_mem_sink_init(&mem, &own, NULL, 0);
    const sigil_unit_sink *sink = x->unit_to == SYNC_UNIT_SINK ? x->sink : x->unit_to == SYNC_UNIT_RESULT ? &own : NULL;
    sigil_zip_writer w;
    int rc = sigil_zip_writer_open(&w, sink, member_cap(x));
    char maker[SIGIL_PROFILE_ID_MAX] = "";
    bool mixed = false;
    for (size_t i = 0; i < n && rc == SIGIL_OK; i++) {
        snprintf(raw[i].name, sizeof(raw[i].name), "%s", files[i].entry);
        snprintf(parts[i].name, sizeof(parts[i].name), "%s", files[i].entry);
        rc = add_file(x, &w, &files[i], raw[i].md5, parts[i].md5, maker, &mixed);
    }
    for (size_t i = 0; i < empty_count && rc == SIGIL_OK; i++) rc = sigil_zip_writer_add_folder(&w, empty[i].entry);
    if (rc == SIGIL_OK) rc = sigil_zip_writer_finish(&w);
    if (rc != SIGIL_OK && mem.oom) rc = SIGIL_ERR_OOM;
    if (rc == SIGIL_OK) {
        snprintf(r->maker_profile, sizeof(r->maker_profile), "%s", mixed ? "" : maker);
        r->unit_size = w.at;
        if (sink == &own) {
            r->data = mem.data;
            r->len = mem.len;
            mem.data = NULL;
        }
    }
    free(mem.data);
    sigil_zip_writer_close(&w);
    return rc;
}

int sigil_sync_collect_profiles(sigil_sync_ctx *x, const sigil_layout_profiles *row, sigil_sync_result *r) {
    profile_sync s;
    int rc = open_sync(x, row, &s, r);
    if (rc == SIGIL_OK && sigil_profile_undecided(&s.root)) {
        sigil_profile_lines(&s.root, r->problem, sizeof(r->problem));
        rc = SIGIL_ERR_AMBIGUOUS;
    }
    sigil_profile_file *files = NULL;
    size_t n = 0;
    if (rc == SIGIL_OK) rc = sigil_profile_files(&s.root, s.root.profile, &files, &n);
    if (rc != SIGIL_OK) return rc;
    sigil_profile_file *empty = NULL;
    size_t empty_count = 0;
    rc = sigil_profile_empty_folders(&s.root, s.root.profile, &empty, &empty_count);
    sigil_named_md5 *parts = (sigil_named_md5 *)calloc(n ? n : 1, sizeof(*parts));
    sigil_named_md5 *raw = (sigil_named_md5 *)calloc(n ? n : 1, sizeof(*raw));
    int *areas = (int *)calloc(n ? n : 1, sizeof(*areas));
    if (!parts || !raw || !areas) rc = SIGIL_ERR_OOM;
    for (size_t i = 0; i < n && rc == SIGIL_OK; i++) areas[i] = files[i].area;
    if (rc == SIGIL_OK && n) rc = write_unit(x, files, n, empty, empty_count, raw, parts, r);
    if (rc == SIGIL_OK && n) {
        identity_of(parts, areas, n, -1, r->identity_hash);
        content_of(raw, n, r->content_hash);
        r->shape = SIGIL_SAVE_SHAPE_FOLDER;
        artifact_of(&s, r);
    }
    for (size_t a = 0; a < AREA_COUNT && rc == SIGIL_OK; a++) {
        char hash[33];
        identity_of(parts, areas, n, AREAS[a], hash);
        rc = sigil_sync_state_put(&x->state, "synced", s.area_keys[a], hash[0] ? hash : NULL);
    }
    free(parts);
    free(raw);
    free(areas);
    free(empty);
    free(files);
    return rc;
}

/* ---- restore ------------------------------------------------------------------ */

typedef struct {
    const sigil_io   *unit;                          /* the unit's saves, read member by member */
    sigil_zip_entry  *members;
    size_t            count;
    uint8_t         **held;                          /* a member restore rewrites, as it writes it; NULL for one it
                                                        writes as it came, straight from the unit */
    size_t           *held_len;
    char            (*paths)[SIGIL_SAVE_PATH_MAX];   /* where each member goes; "" for one restore skips */
    int              *areas;
    const sigil_layout_area **folders;               /* the row's folder each member goes in, or NULL */
    sigil_named_md5  *parts;                         /* under the name collect gives each member */
    char            (*written)[33];                  /* the MD5 of the bytes restore writes for each member */
    char              maker[SIGIL_PROFILE_ID_MAX];   /* the XUID the unit's account headers name, or "" */
    bool              carried[AREA_COUNT];           /* the unit holds files of the area, by AREAS */
    sigil_profile_published published;               /* the save index's new entries for the unit's saves */
    char            (*empty)[SIGIL_SAVE_PATH_MAX];   /* the unit's folder entries with no member in them, each where it
                                                        goes, ending in '/' */
    size_t            empty_count;
} incoming_unit;

static void incoming_free(incoming_unit *u) {
    free(u->empty);
    sigil_profile_published_free(&u->published);
    for (size_t i = 0; u->held && i < u->count; i++) free(u->held[i]);
    free(u->held);
    free(u->held_len);
    free(u->members);
    free(u->paths);
    free(u->areas);
    free(u->folders);
    free(u->parts);
    free(u->written);
}

static size_t area_index(int area) {
    for (size_t a = 0; a < AREA_COUNT; a++) {
        if (AREAS[a] == area) return a;
    }
    return 0;
}

/* Two members of `u` before `i` go to the same file. */
static bool placed_twice(const incoming_unit *u, size_t i) {
    for (size_t k = 0; k < i; k++) {
        if (u->paths[k][0] && strcmp(u->paths[k], u->paths[i]) == 0) return true;
    }
    return false;
}

/* Switch titles that keep their save on the device rather than the account.
 * Argosy's uploads from before it used sigil hold one folder rooted at
 * <title>/, and for these titles that folder is the device save
 * (argosy-launcher SwitchSaveHandler DEVICE_SAVE_TITLE_IDS). */
static const char *const SWITCH_DEVICE_TITLES[] = {
    "01006F8002326000", "0100D2F00D5C0000", "01000320000CC000", "01002FF008C24000", "0100C4B0034B2000",
    "01009AB0034E0000", "01001E9003502000", "0100165003504000", "0100C1800A9B6000",
};

/* The unit is such an upload: a Switch device-save title with no device/
 * member, in a zip sigil didn't write. Argosy's carries the time it was
 * zipped (argosy-launcher SaveArchiver zipFolder), sigil's SIGIL_ZIP_DATE,
 * and sigil's with no device/ member holds an account save alone. */
static bool argosy_device_unit(const sigil_sync_ctx *x, const profile_sync *s, const incoming_unit *u) {
    if (!x->kind->platform || strcmp(x->kind->platform, "switch") != 0) return false;
    bool listed = false;
    for (size_t i = 0; i < sizeof(SWITCH_DEVICE_TITLES) / sizeof(SWITCH_DEVICE_TITLES[0]) && !listed; i++) {
        listed = strcasecmp(SWITCH_DEVICE_TITLES[i], s->root.save_id) == 0;
    }
    for (size_t i = 0; i < u->count && listed; i++) {
        if (u->members[i].date == SIGIL_ZIP_DATE || strncmp(u->members[i].name, "device/", 7) == 0) return false;
    }
    return listed;
}

/* Reads the unit and places each member, before anything is written. A
 * member no folder of the game takes, or one with no folder the root
 * reaches, is SIGIL_ERR_NO_TARGET; an account member with several profiles
 * and none picked is SIGIL_ERR_AMBIGUOUS; one whose path leaves the root is
 * SIGIL_ERR_IO; two members for one file are SIGIL_ERR_UNSUPPORTED_FORMAT. */
/* On a row with a save index, folders for the unit's saves of a game the
 * emulator never ran: the unit's <title>/... members are the account save,
 * its device/<title>/... members the device save. */
static int publish_saves(profile_sync *s, incoming_unit *u) {
    if (!s->root.row->index) return SIGIL_OK;
    char account[SIGIL_SAVE_ENTRY_MAX], device[SIGIL_SAVE_ENTRY_MAX];
    snprintf(account, sizeof(account), "%s/", s->root.save_id);
    snprintf(device, sizeof(device), "device/%s/", s->root.save_id);
    bool has_account = false, has_device = false;
    for (size_t i = 0; i < u->count; i++) {
        has_account = has_account || strncmp(u->members[i].name, account, strlen(account)) == 0;
        has_device = has_device || strncmp(u->members[i].name, device, strlen(device)) == 0;
    }
    return sigil_profile_publish(&s->root, has_account, has_device, &u->published);
}

/* All of member `i`'s bytes, malloc'd. */
static int read_member(const incoming_unit *u, size_t i, uint8_t **data, size_t *len) {
    *data = NULL;
    *len = 0;
    const sigil_zip_entry *e = &u->members[i];
    if (e->size > PROFILE_MAX_MEMBER) return SIGIL_ERR_UNSUPPORTED_FORMAT;
    sigil_io *io = NULL;
    int rc = sigil_zip_entry_open(u->unit, e, &io);
    uint8_t *buf = rc == SIGIL_OK ? (uint8_t *)malloc(e->size ? (size_t)e->size : 1) : NULL;
    if (rc == SIGIL_OK && !buf) rc = SIGIL_ERR_OOM;
    if (rc == SIGIL_OK && sigil_io_read_exact(io, 0, buf, (size_t)e->size) != SIGIL_OK) rc = SIGIL_ERR_IO;
    sigil_io_close(io);
    if (rc != SIGIL_OK) {
        free(buf);
        return rc;
    }
    *data = buf;
    *len = (size_t)e->size;
    return SIGIL_OK;
}

/* Member `i` as its folder keeps files: a content header as the folder's
 * form says, under `profile` in an account folder, held to be written; any
 * other file as it came, left in the unit. Sets what identity counts for it
 * and the MD5 of what restore writes, and folds an account header's maker
 * into u->maker unless restore `skip`s the member. On entry u->parts[i].md5
 * is the member's own MD5. */
static int in_folder_form(incoming_unit *u, size_t i, const sigil_profile_file *f, bool skip, const char *profile,
                          bool *mixed) {
    const sigil_layout_area *folder = u->folders[i];
    if (!folder || !folder->header) {
        memcpy(u->written[i], u->parts[i].md5, 33);
        return SIGIL_OK;
    }
    uint8_t *data = NULL;
    size_t len = 0;
    int rc = read_member(u, i, &data, &len);
    if (rc != SIGIL_OK) return rc;
    if (!skip) note_maker(f->folder, f->area, data, len, u->maker, mixed);
    char package[SIGIL_SAVE_ENTRY_MAX];
    header_package(f->entry, package);
    rc = sigil_x360_header_to(folder->header, data, len, package,
                              folder->area == SIGIL_SAVE_AREA_ACCOUNT ? profile : NULL, &u->held[i], &u->held_len[i]);
    free(data);
    if (rc != SIGIL_OK) return rc;
    char raw[33];
    sigil_md5_of(u->held[i], u->held_len[i], raw);
    memcpy(u->written[i], raw, sizeof(raw));
    identity_md5(folder, f->entry, u->held[i], u->held_len[i], raw, u->parts[i].md5);
    return SIGIL_OK;
}

/* Puts an Argosy device upload's `name` under device/; false when it won't fit. */
static bool under_device(char name[SIGIL_SAVE_ENTRY_MAX]) {
    char named[SIGIL_SAVE_ENTRY_MAX];
    if (snprintf(named, sizeof(named), "device/%s", name) >= (int)sizeof(named)) return false;
    memcpy(name, named, sizeof(named));
    return true;
}

static bool holds_member(const incoming_unit *u, const char *folder) {
    for (size_t i = 0; i < u->count; i++) {
        if (strncmp(u->paths[i], folder, strlen(folder)) == 0) return true;
    }
    return false;
}

/* Places the unit's empty folders, once its members are placed. One with a
 * member in it, or that no folder of the game takes, is passed over: zip
 * tools write an entry for every folder above a file too. */
static int read_empty_folders(const sigil_sync_ctx *x, const profile_sync *s, incoming_unit *u, bool device) {
    sigil_zip_entry *entries = NULL;
    size_t count = 0;
    int rc = sigil_zip_index_folders(u->unit, member_cap(x), &entries, &count);
    if (rc != SIGIL_OK) return rc;
    u->empty = calloc(count ? count : 1, SIGIL_SAVE_PATH_MAX);
    if (!u->empty) rc = SIGIL_ERR_OOM;
    for (size_t i = 0; i < count && rc == SIGIL_OK; i++) {
        sigil_profile_file f;
        bool skip = false;
        if (device && !under_device(entries[i].name)) continue;
        if (sigil_profile_place(&s->root, entries[i].name, &f, &skip) != SIGIL_OK || skip) continue;
        if (holds_member(u, f.path)) continue;
        if (!sigil_sync_path_inside(f.path)) rc = SIGIL_ERR_IO;
        else snprintf(u->empty[u->empty_count++], SIGIL_SAVE_PATH_MAX, "%s", f.path);
    }
    free(entries);
    return rc;
}

static int read_unit(const sigil_sync_ctx *x, profile_sync *s, const sigil_io *unit, incoming_unit *u,
                     sigil_sync_result *r) {
    memset(u, 0, sizeof(*u));
    u->unit = unit;
    bool mixed = false;
    int rc = sigil_zip_index(unit, member_cap(x), &u->members, &u->count);
    if (rc != SIGIL_OK) return rc;
    bool device = argosy_device_unit(x, s, u);
    for (size_t i = 0; i < u->count && device; i++) {
        if (!under_device(u->members[i].name)) return SIGIL_ERR_UNSUPPORTED_FORMAT;
    }
    u->paths = calloc(u->count ? u->count : 1, SIGIL_SAVE_PATH_MAX);
    u->areas = (int *)calloc(u->count ? u->count : 1, sizeof(*u->areas));
    u->folders = (const sigil_layout_area **)calloc(u->count ? u->count : 1, sizeof(const sigil_layout_area *));
    u->parts = (sigil_named_md5 *)calloc(u->count ? u->count : 1, sizeof(*u->parts));
    u->written = calloc(u->count ? u->count : 1, sizeof(*u->written));
    u->held = (uint8_t **)calloc(u->count ? u->count : 1, sizeof(*u->held));
    u->held_len = (size_t *)calloc(u->count ? u->count : 1, sizeof(*u->held_len));
    if (!u->paths || !u->areas || !u->folders || !u->parts || !u->written || !u->held || !u->held_len) {
        return SIGIL_ERR_OOM;
    }
    for (size_t i = 0; i < u->count && rc == SIGIL_OK; i++) {
        snprintf(u->parts[i].name, sizeof(u->parts[i].name), "%s", u->members[i].name);
        rc = sigil_zip_entry_md5(unit, &u->members[i], u->parts[i].md5);
    }
    if (rc != SIGIL_OK) return rc;
    rc = publish_saves(s, u);
    if (rc != SIGIL_OK && rc != SIGIL_ERR_NO_TARGET) return rc;
    for (size_t i = 0; i < u->count; i++) {
        sigil_profile_file f;
        bool skip = false;
        rc = sigil_profile_place(&s->root, u->members[i].name, &f, &skip);
        if (rc == SIGIL_ERR_NO_TARGET && f.area == SIGIL_SAVE_AREA_ACCOUNT && s->root.several) {
            sigil_profile_lines(&s->root, r->problem, sizeof(r->problem));
            return SIGIL_ERR_AMBIGUOUS;
        }
        if (rc != SIGIL_OK) {
            snprintf(r->problem, sizeof(r->problem), "%s", u->members[i].name);
            return SIGIL_ERR_NO_TARGET;
        }
        snprintf(u->paths[i], SIGIL_SAVE_PATH_MAX, "%s", f.path);
        snprintf(u->parts[i].name, sizeof(u->parts[i].name), "%s", f.entry);
        u->areas[i] = skip ? SIGIL_SAVE_AREA_NONE : f.area;
        u->folders[i] = skip ? NULL : f.folder;
        if (!skip) u->carried[area_index(f.area)] = true;
        if (u->paths[i][0] && !sigil_sync_path_inside(u->paths[i])) return SIGIL_ERR_IO;
        if (u->paths[i][0] && placed_twice(u, i)) return SIGIL_ERR_UNSUPPORTED_FORMAT;
        rc = in_folder_form(u, i, &f, skip, s->root.profile, &mixed);
        if (rc != SIGIL_OK) return rc;
    }
    if (mixed) u->maker[0] = '\0';
    return read_empty_folders(x, s, u, device);
}

typedef struct {
    sigil_profile_file *files;
    size_t              count;
    char              (*raw)[33];   /* each file's own MD5 */
    sigil_named_md5    *parts;
    int                *areas;
    int                *compared;   /* areas, SIGIL_SAVE_AREA_NONE for a file restore keeps whatever the unit holds */
} local_files;

static void local_free(local_files *l) {
    free(l->files);
    free(l->raw);
    free(l->parts);
    free(l->areas);
    free(l->compared);
}

static bool carries_folder(const incoming_unit *u, const sigil_layout_area *folder) {
    for (size_t i = 0; i < u->count; i++) {
        if (u->folders[i] == folder) return true;
    }
    return false;
}

/* A file in an optional folder the unit leaves out: restore keeps it. */
static bool kept(const incoming_unit *u, const sigil_profile_file *f) {
    return f->folder && f->folder->optional && !carries_folder(u, f->folder);
}

/* The MD5 of local file `f` into `raw` and the MD5 identity counts for it
 * into `identity`: a content header read whole, any other file in chunks. */
static int hash_local(const sigil_sync_ctx *x, const sigil_profile_file *f, char raw[33], char identity[33]) {
    if (f->folder && f->folder->header) {
        uint8_t *data = NULL;
        size_t len = 0;
        int rc = read_header(x, f->path, &data, &len);
        if (rc != SIGIL_OK) return rc;
        sigil_md5_of(data, len, raw);
        identity_md5(f->folder, f->entry, data, len, raw, identity);
        free(data);
        return SIGIL_OK;
    }
    sigil_io *io = NULL;
    int rc = open_file(x, f->path, &io);
    if (rc == SIGIL_OK) rc = sigil_io_md5(io, member_cap(x), raw, NULL);
    sigil_io_close(io);
    if (rc == SIGIL_OK) memcpy(identity, raw, 33);
    return rc;
}

static int read_local(const sigil_sync_ctx *x, const profile_sync *s, const incoming_unit *u, local_files *l) {
    memset(l, 0, sizeof(*l));
    int rc = sigil_profile_files(&s->root, s->root.profile, &l->files, &l->count);
    if (rc != SIGIL_OK) return rc;
    l->raw = calloc(l->count ? l->count : 1, sizeof(*l->raw));
    l->parts = (sigil_named_md5 *)calloc(l->count ? l->count : 1, sizeof(*l->parts));
    l->areas = (int *)calloc(l->count ? l->count : 1, sizeof(*l->areas));
    l->compared = (int *)calloc(l->count ? l->count : 1, sizeof(*l->compared));
    if (!l->raw || !l->parts || !l->areas || !l->compared) return SIGIL_ERR_OOM;
    for (size_t i = 0; i < l->count; i++) {
        rc = hash_local(x, &l->files[i], l->raw[i], l->parts[i].md5);
        if (rc != SIGIL_OK) return rc;
        snprintf(l->parts[i].name, sizeof(l->parts[i].name), "%s", l->files[i].entry);
        l->areas[i] = l->files[i].area;
        l->compared[i] = kept(u, &l->files[i]) ? SIGIL_SAVE_AREA_NONE : l->files[i].area;
    }
    return SIGIL_OK;
}

/* The conflict rule per area the unit carries; `*already` is true when each
 * of them already holds what the unit brings. */
static int check_areas(const sigil_sync_ctx *x, const profile_sync *s, const incoming_unit *u, const local_files *l,
                       sigil_sync_result *r, bool *already) {
    bool blocked = false;
    *already = true;
    for (size_t a = 0; a < AREA_COUNT; a++) {
        if (!u->carried[a]) continue;
        char mine[33], theirs[33];
        identity_of(l->parts, l->compared, l->count, AREAS[a], mine);
        identity_of(u->parts, u->areas, u->count, AREAS[a], theirs);
        bool same = false;
        const char *last = sigil_sync_state_get(&x->state, "synced", s->area_keys[a]);
        blocked = sigil_sync_blocks_restore(x, mine, theirs, last, &same) || blocked;
        *already = *already && same;
    }
    if (!blocked) return SIGIL_OK;
    r->conflict = 1;
    return SIGIL_ERR_CONFLICT;
}

static bool placed(const incoming_unit *u, const char *path) {
    for (size_t i = 0; i < u->count; i++) {
        if (u->paths[i][0] && strcmp(u->paths[i], path) == 0) return true;
    }
    return false;
}

/* A local file of an area the unit carries that the unit lacks. */
static bool goes(const incoming_unit *u, const local_files *l, size_t i) {
    return l->compared[i] != SIGIL_SAVE_AREA_NONE && u->carried[area_index(l->compared[i])] &&
           !placed(u, l->files[i].path);
}

/* The local file at `path` holds exactly the bytes whose MD5 is `md5`. */
static bool holds(const local_files *l, const char *path, const char *md5) {
    for (size_t i = 0; i < l->count; i++) {
        if (strcmp(l->files[i].path, path) == 0) return strcmp(l->raw[i], md5) == 0;
    }
    return false;
}

/* Writes member `i` to its file: a held one from memory, any other as a
 * stream over the unit, never held whole when the request writes from a
 * stream. */
static int put_member(const sigil_sync_ctx *x, const incoming_unit *u, size_t i) {
    if (u->held[i]) {
        sigil_mem_view view;
        sigil_io io;
        sigil_io_over_mem(&io, &view, u->held[i], u->held_len[i]);
        return sigil_sync_put_from(x->req, u->paths[i], &io, u->held_len[i], u->written[i], member_cap(x));
    }
    sigil_io *io = NULL;
    int rc = sigil_zip_entry_open(u->unit, &u->members[i], &io);
    if (rc == SIGIL_OK) {
        rc = sigil_sync_put_from(x->req, u->paths[i], io, u->members[i].size, u->written[i], member_cap(x));
    }
    sigil_io_close(io);
    return rc;
}

/* The save index's counter goes first and the index last: a counter left
 * past an id nothing uses is harmless, an index naming an id the counter
 * hasn't passed gets that folder wiped when the emulator publishes it again. */
static int write_areas(const sigil_sync_ctx *x, const incoming_unit *u, const local_files *l) {
    bool removing = false;
    for (size_t i = 0; i < l->count && !removing; i++) removing = goes(u, l, i);
    if (removing && !x->req->remove) return SIGIL_ERR_INVALID_ARG;
    const sigil_profile_published *pub = &u->published;
    int rc = pub->index ? sigil_sync_put(x->req, pub->counter_path, pub->counter, sizeof(pub->counter)) : SIGIL_OK;
    for (size_t i = 0; i < u->count && rc == SIGIL_OK; i++) {
        if (!u->paths[i][0] || holds(l, u->paths[i], u->written[i])) continue;
        rc = put_member(x, u, i);
    }
    for (size_t i = 0; i < l->count && rc == SIGIL_OK; i++) {
        if (goes(u, l, i)) rc = sigil_sync_drop(x->req, l->files[i].path);
    }
    if (rc == SIGIL_OK && pub->index) rc = sigil_sync_put(x->req, pub->index_path, pub->index, pub->index_len);
    return rc;
}

/* Something listed is folder `path`, which ends in '/', or lies in it. */
static bool folder_listed(const sigil_sync_ctx *x, const char *path) {
    for (size_t i = 0; i < x->req->save.listing_count; i++) {
        const char *listed = x->req->save.listing[i];
        if (listed && strncmp(listed, path, strlen(path)) == 0) return true;
    }
    return false;
}

/* Makes the unit's empty folders the save root lacks. Neither hash covers
 * them, so they can be missing where every file already matches. */
static int make_empty_folders(const sigil_sync_ctx *x, const incoming_unit *u) {
    int rc = SIGIL_OK;
    for (size_t i = 0; i < u->empty_count && x->req->make_dir && rc == SIGIL_OK; i++) {
        if (folder_listed(x, u->empty[i])) continue;
        char path[SIGIL_SAVE_PATH_MAX];
        snprintf(path, sizeof(path), "%.*s", (int)strlen(u->empty[i]) - 1, u->empty[i]);
        rc = sigil_sync_make_dir(x->req, path);
    }
    return rc;
}

int sigil_sync_restore_profiles(sigil_sync_ctx *x, const sigil_layout_profiles *row, const sigil_io *unit,
                                sigil_sync_result *r, char local_identity[33]) {
    profile_sync s;
    incoming_unit u;
    local_files l;
    memset(&u, 0, sizeof(u));
    memset(&l, 0, sizeof(l));
    int rc = open_sync(x, row, &s, r);
    if (rc == SIGIL_OK) rc = read_unit(x, &s, unit, &u, r);
    if (rc == SIGIL_OK) rc = read_local(x, &s, &u, &l);
    bool already = false;
    if (rc == SIGIL_OK) {
        r->problem[0] = '\0';
        snprintf(r->maker_profile, sizeof(r->maker_profile), "%s", u.maker);
        identity_of(u.parts, u.areas, u.count, -1, r->identity_hash);
        identity_of(l.parts, l.areas, l.count, -1, local_identity);
        r->shape = SIGIL_SAVE_SHAPE_FOLDER;
        rc = check_areas(x, &s, &u, &l, r, &already);
    }
    if (rc == SIGIL_OK && !already) rc = write_areas(x, &u, &l);
    if (rc == SIGIL_OK) rc = make_empty_folders(x, &u);
    for (size_t a = 0; a < AREA_COUNT && rc == SIGIL_OK; a++) {
        if (!u.carried[a]) continue;
        char hash[33];
        identity_of(u.parts, u.areas, u.count, AREAS[a], hash);
        rc = sigil_sync_state_put(&x->state, "synced", s.area_keys[a], hash[0] ? hash : NULL);
    }
    incoming_free(&u);
    local_free(&l);
    return rc;
}
