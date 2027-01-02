// SPDX-License-Identifier: MPL-2.0
/* The request, the saves sync moves, and units. A card platform's unit is
 * one per-game card. A volume platform's unit is the per-game internal
 * volume, or a zip of the game's volumes named by device. A kind whose saves
 * travel as files has the one file, or a zip of them, as its unit. */
#include "sync_internal.h"

/* ---- request ------------------------------------------------------------------ */

static bool in_ids(const char *const *ids, size_t count, const char *owner) {
    for (size_t i = 0; i < count; i++) {
        if (ids[i] && strcmp(ids[i], owner) == 0) return true;
    }
    return false;
}

bool sigil_sync_owned_by_game(const sigil_sync_request *req, const char *owner) {
    if (!owner[0]) return false;
    if (req->save.result && strcmp(req->save.result->title_id, owner) == 0) return true;
    return in_ids(req->game_ids, req->game_id_count, owner);
}

bool sigil_sync_accepted(const sigil_sync_request *req, const char *owner) {
    if (!owner[0]) return false;
    for (size_t c = 0; c < req->companion_count; c++) {
        if (in_ids(req->companions[c].game_ids, req->companions[c].game_id_count, owner)) return true;
    }
    return false;
}

bool sigil_sync_seeds(const sigil_sync_ctx *x, const char *owner) {
    for (size_t i = 0; x->seeds && owner[0] && i < x->seeds->count; i++) {
        const sigil_sync_save *o = &x->seeds->items[i];
        if (o->owner == SYNC_OWN_CARRIED && strcmp(o->owner_id, owner) == 0) return true;
    }
    return false;
}

int sigil_sync_owner_for(const sigil_sync_request *req, int who, const char *owner_id) {
    if (sigil_sync_owned_by_game(req, owner_id)) return SYNC_OWN_GAME;
    bool carried = who == SYNC_WHO_UNIT ? owner_id[0] != '\0' : who == SYNC_WHO_LOCAL && sigil_sync_accepted(req, owner_id);
    return carried ? SYNC_OWN_CARRIED : -1;
}

bool sigil_sync_keep_seeds(sigil_sync_saves *incoming, bool (*present)(const void *ctx, const char *owner_id),
                           const void *ctx) {
    size_t n = 0;
    for (size_t i = 0; i < incoming->count; i++) {
        sigil_sync_save *o = &incoming->items[i];
        if (o->owner == SYNC_OWN_CARRIED && present(ctx, o->owner_id))incoming->kind->free_save(o->save);
        else incoming->items[n++] = *o;
    }
    incoming->count = n;
    return sigil_sync_count_where(incoming, SYNC_OWN_CARRIED, SIZE_MAX) > 0;
}

bool sigil_sync_claimed(const sigil_sync_request *req, const char *name) {
    return in_ids(req->claimed, req->claimed_count, name);
}

bool sigil_sync_listed(const sigil_sync_request *req, const char *path) {
    return sigil_save_listed(&req->save, path);
}

int sigil_sync_read_file(const sigil_sync_request *req, const char *path, size_t cap, uint8_t **out, size_t *len) {
    *out = NULL;
    *len = 0;
    sigil_io *io = sigil_save_open(req->save.open, req->save.open_ctx, path);
    if (!io) return sigil_sync_listed(req, path) ? SIGIL_ERR_IO : SIGIL_ERR_NOT_FOUND;
    int rc = sigil_bram_read_all(io, cap, out, len);
    sigil_io_close(io);
    return rc;
}

bool sigil_sync_file_holds(const sigil_sync_request *req, const char *path, const uint8_t *data, size_t len) {
    uint8_t *have = NULL;
    size_t have_len = 0;
    bool same = sigil_sync_read_file(req, path, len + 1, &have, &have_len) == SIGIL_OK && have_len == len &&
                (len == 0 || memcmp(have, data, len) == 0);
    free(have);
    return same;
}

bool sigil_sync_path_inside(const char *path) {
    if (!path[0] || path[0] == '/' || path[0] == '\\' || path[1] == ':') return false;
    for (const char *s = path; *s;) {
        size_t n = strcspn(s, "/\\");
        if (n == 2 && s[0] == '.' && s[1] == '.') return false;
        s += n;
        if (*s) s++;
    }
    return true;
}

int sigil_sync_put(const sigil_sync_request *req, const char *path, const uint8_t *data, size_t len) {
    if (!sigil_sync_path_inside(path) || req->write(req->write_ctx, path, data, len) != 0 ||
        !sigil_sync_file_holds(req, path, data, len)) {
        return SIGIL_ERR_IO;
    }
    return SIGIL_OK;
}

/* `path` holds `len` bytes whose MD5 is `md5`, read back in chunks. */
static bool file_matches(const sigil_sync_request *req, const char *path, uint64_t len, const char md5[33]) {
    sigil_io *io = sigil_save_open(req->save.open, req->save.open_ctx, path);
    if (!io) return false;
    char have[33];
    uint64_t have_len = 0;
    bool same = sigil_io_md5(io, len, have, &have_len) == SIGIL_OK && have_len == len && strcmp(have, md5) == 0;
    sigil_io_close(io);
    return same;
}

int sigil_sync_put_from(const sigil_sync_request *req, const char *path, const sigil_io *src, uint64_t len,
                        const char md5[33], uint64_t cap) {
    if (!sigil_sync_path_inside(path)) return SIGIL_ERR_IO;
    sigil_save_write_from_fn write_from = req->write_from;
    int rc = SIGIL_OK;
    if (write_from) {
        rc = write_from(req->write_ctx, path, src) == 0 ? SIGIL_OK : SIGIL_ERR_IO;
    } else {
        uint8_t *data = NULL;
        size_t got = 0;
        rc = sigil_bram_read_all(src, cap < SIZE_MAX / 2 ? (size_t)cap : SIZE_MAX / 2, &data, &got);
        if (rc == SIGIL_OK) rc = req->write(req->write_ctx, path, data, got) == 0 ? SIGIL_OK : SIGIL_ERR_IO;
        free(data);
    }
    if (rc != SIGIL_OK) return rc;
    return file_matches(req, path, len, md5) ? SIGIL_OK : SIGIL_ERR_IO;
}

int sigil_sync_drop(const sigil_sync_request *req, const char *path) {
    return sigil_sync_path_inside(path) && req->remove(req->write_ctx, path) == 0 ? SIGIL_OK : SIGIL_ERR_IO;
}

int sigil_sync_make_dir(const sigil_sync_request *req, const char *path) {
    return sigil_sync_path_inside(path) && req->make_dir(req->write_ctx, path) == 0 ? SIGIL_OK : SIGIL_ERR_IO;
}

/* The key the state keeps a game's sync under: the lowest of its ids, so
 * every disc of a set shares one entry, or `fallback` when it has none. */
static void key_for(const sigil_sync_request *req, const sigil_sync_kind *kind, const char *first,
                    const char *const *ids, size_t count, const char *fallback, char out[SYNC_KEY_MAX]) {
    const char *id = first && first[0] ? first : NULL;
    for (size_t i = 0; i < count; i++) {
        if (ids[i] && ids[i][0] && (!id || strcmp(ids[i], id) < 0)) id = ids[i];
    }
    char raw[SYNC_KEY_MAX];
    snprintf(raw, sizeof(raw), "%s/%s/%s", kind->platform, req->save.layout ? req->save.layout : "", id ? id : fallback);
    sigil_sync_escape(raw, out, SYNC_KEY_MAX);
}

/* A game keyed by its id that has no records yet takes the ones filed under
 * its content stem's key, which a request without ids keys it by, so
 * learned owners and the last sync carry over when the ids appear. The
 * state this call returns holds them under the id alone. A disc set takes
 * the running disc's. */
static int adopt_stem_records(sigil_sync_ctx *x, const char *stem) {
    if (!stem[0]) return SIGIL_OK;
    char stem_key[SYNC_KEY_MAX];
    key_for(x->req, x->kind, NULL, NULL, 0, stem, stem_key);
    bool areas = sigil_layout_find(x->req->save.layout, x->req->save.platform)->profiles != NULL;
    if (strcmp(stem_key, x->game) == 0 || sigil_sync_state_has_game(&x->state, x->game, areas)) return SIGIL_OK;
    return sigil_sync_state_rekey(&x->state, stem_key, x->game, areas);
}

void sigil_sync_ctx_close(sigil_sync_ctx *x) {
    sigil_sync_state_free(&x->state);
    free(x->companion_keys);
    x->companion_keys = NULL;
}

int sigil_sync_ctx_open(sigil_sync_ctx *x, const sigil_sync_request *req, const sigil_sync_kind *kind) {
    memset(x, 0, sizeof(*x));
    x->req = req;
    x->kind = kind;
    char stem[SIGIL_SAVE_ENTRY_MAX];
    sigil_content_stem(req->save.content_path, stem, sizeof(stem));
    key_for(req, kind, req->save.result ? req->save.result->title_id : NULL, req->game_ids, req->game_id_count, stem,
            x->game);
    if (req->companion_count) {
        x->companion_keys = calloc(req->companion_count, SYNC_KEY_MAX);
        if (!x->companion_keys) return SIGIL_ERR_OOM;
        for (size_t c = 0; c < req->companion_count; c++) {
            const sigil_sync_companion *k = &req->companions[c];
            if (!k->game_id_count || !k->game_ids) return SIGIL_ERR_INVALID_ARG;
            key_for(req, kind, NULL, k->game_ids, k->game_id_count, "", x->companion_keys[c]);
        }
    }
    int rc = sigil_sync_state_parse(&x->state, req->state, req->state_len);
    return rc == SIGIL_OK ? adopt_stem_records(x, stem) : rc;
}

/* ---- saves -------------------------------------------------------------------- */

void sigil_sync_saves_init(sigil_sync_saves *l, const sigil_sync_kind *kind) {
    memset(l, 0, sizeof(*l));
    l->kind = kind;
}

void sigil_sync_saves_free(sigil_sync_saves *l) {
    for (size_t i = 0; i < l->count; i++) l->kind->free_save(l->items[i].save);
    free(l->items);
    l->items = NULL;
    l->count = 0;
    l->cap = 0;
}

bool sigil_sync_saves_has(const sigil_sync_saves *l, const char *name, int device) {
    for (size_t i = 0; i < l->count; i++) {
        if (l->items[i].device == device && strcmp(l->items[i].name, name) == 0) return true;
    }
    return false;
}

sigil_sync_save *sigil_sync_saves_push(sigil_sync_saves *l) {
    if (l->count == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 16;
        sigil_sync_save *grown = (sigil_sync_save *)realloc(l->items, cap * sizeof(*grown));
        if (!grown) return NULL;
        l->items = grown;
        l->cap = cap;
    }
    sigil_sync_save *o = &l->items[l->count];
    memset(o, 0, sizeof(*o));
    return o;
}

size_t sigil_sync_count_where(const sigil_sync_saves *l, int owner, size_t card) {
    size_t n = 0;
    for (size_t i = 0; i < l->count; i++) {
        if ((owner < 0 || l->items[i].owner == owner) && (card == SIZE_MAX || l->items[i].card == card)) n++;
    }
    return n;
}

/* The name each device's volume travels under in a unit. */
static const char *const DEVICE_NAMES[SIGIL_DEVICE_COUNT] = {
    "", "backup.ram", "cart.ram",
    "vmu_A1.bin", "vmu_A2.bin", "vmu_B1.bin", "vmu_B2.bin", "vmu_C1.bin", "vmu_C2.bin", "vmu_D1.bin", "vmu_D2.bin",
    "", "",
};

const char *sigil_sync_device_name(int device) {
    return device > SIGIL_DEVICE_NONE && device < SIGIL_DEVICE_COUNT ? DEVICE_NAMES[device] : "";
}

/* The part of a layout template's file name after its last variable:
 * ".bcr" for {stem}.bcr, "_cart.brm" for {stem}_{cart_size}_cart.brm, the
 * whole name for one without variables. */
static const char *template_tail(const char *template_) {
    const char *name = strrchr(template_, '/');
    name = name ? name + 1 : template_;
    const char *close = strrchr(name, '}');
    return close ? close + 1 : name;
}

static void longer_tail(const char *name, const char *template_, int device, size_t *best_len, int *best) {
    const char *tail = template_tail(template_);
    size_t n = strlen(name), tn = strlen(tail);
    if (device != SIGIL_DEVICE_NONE && tn && tn <= n && strcmp(name + n - tn, tail) == 0 && tn > *best_len) {
        *best_len = tn;
        *best = device;
    }
}

/* A unit member's device, by the name a unit gives it, or else by the file
 * name the emulator keeps that device under: a zip of files under their
 * on-disk names, as some clients uploaded before they used sigil's units. */
static int device_from_name(const sigil_sync_ctx *x, const char *name) {
    for (int d = SIGIL_DEVICE_INTERNAL; d < SIGIL_DEVICE_COUNT; d++) {
        if (DEVICE_NAMES[d][0] && strcmp(DEVICE_NAMES[d], name) == 0) return d;
    }
    const sigil_layout *layout = sigil_layout_find(x->req->save.layout, x->req->save.platform);
    size_t best_len = 0;
    int best = SIGIL_DEVICE_NONE;
    for (size_t i = 0; i < layout->member_count; i++) {
        longer_tail(name, layout->members[i].template_, layout->members[i].device, &best_len, &best);
    }
    for (size_t i = 0; i < layout->shared_count; i++) {
        longer_tail(name, layout->shared[i].template_, layout->shared[i].device, &best_len, &best);
    }
    return best;
}

/* Volume saves are named by device, as the same name can sit on the internal
 * volume and the cart. */
int sigil_sync_identity_where(const sigil_sync_saves *l, int owner, const char *other, int device, size_t card,
                              char out[33]) {
    sigil_named_md5 *parts = (sigil_named_md5 *)calloc(l->count ? l->count : 1, sizeof(*parts));
    if (!parts) return SIGIL_ERR_OOM;
    size_t n = 0;
    int rc = SIGIL_OK;
    for (size_t i = 0; i < l->count && rc == SIGIL_OK; i++) {
        const sigil_sync_save *o = &l->items[i];
        if (owner >= 0 && o->owner != owner) continue;
        if (other && strcmp(o->other, other) != 0) continue;
        if (device >= 0 && o->device != device) continue;
        if (card != SIZE_MAX && o->card != card) continue;
        if (o->device == SIGIL_DEVICE_NONE) snprintf(parts[n].name, sizeof(parts[n].name), "%s", o->name);
        else snprintf(parts[n].name, sizeof(parts[n].name), "%s/%s", sigil_sync_device_name(o->device), o->name);
        rc = l->kind->identity(o->save, parts[n].md5);
        n++;
    }
    if (rc == SIGIL_OK) sigil_named_hash(parts, n, out);
    free(parts);
    return rc;
}

int sigil_sync_identity_of(const sigil_sync_saves *l, char out[33]) {
    return sigil_sync_identity_where(l, SYNC_OWN_GAME, NULL, -1, SIZE_MAX, out);
}

int sigil_sync_identity_or_empty(const sigil_sync_saves *l, char out[33]) {
    out[0] = '\0';
    return sigil_sync_count_where(l, SYNC_OWN_GAME, SIZE_MAX) ? sigil_sync_identity_of(l, out) : SIGIL_OK;
}

int sigil_sync_load_bytes(const sigil_sync_kind *kind, const uint8_t *data, size_t len, int device, void **card,
                          int *format) {
    sigil_mem_view view;
    sigil_io io;
    sigil_io_over_mem(&io, &view, data, len);
    return kind->load(&io, device, card, format);
}

/* A local card naming a corrupt save of the game or a companion: reading on
 * would take that save as deleted. */
static bool own_save_corrupt(const sigil_sync_ctx *x, const sigil_card_listing *listing) {
    for (size_t i = 0; i < listing->corrupt_entry_count && x->kind->has_ids; i++) {
        const char *owner = listing->corrupt_entries[i].owner_id;
        if (sigil_sync_owned_by_game(x->req, owner) || sigil_sync_accepted(x->req, owner)) return true;
    }
    return false;
}

/* On a card platform the ids say whose a save is; on a volume platform every
 * save is taken as the game's. A unit (index SIZE_MAX) holding a corrupt save
 * is refused; a local card that won't list, or whose save of the game or a
 * companion is corrupt or doesn't extract, is SIGIL_ERR_DAMAGED. */
int sigil_sync_add_card_saves(const sigil_sync_ctx *x, const void *card, int format, int device, size_t index,
                              int who, sigil_sync_saves *out) {
    sigil_card_listing *listing = NULL;
    int rc = x->kind->list(card, format, &listing);
    if (rc != SIGIL_OK) return who == SYNC_WHO_LOCAL && rc != SIGIL_ERR_OOM ? SIGIL_ERR_DAMAGED : rc;
    if (listing->corrupt_count && index == SIZE_MAX) rc = SIGIL_ERR_UNSUPPORTED_FORMAT;
    if (who == SYNC_WHO_LOCAL && own_save_corrupt(x, listing)) rc = SIGIL_ERR_DAMAGED;
    for (size_t i = 0; i < listing->entry_count && rc == SIGIL_OK; i++) {
        const sigil_card_entry *e = &listing->entries[i];
        int owner = x->kind->has_ids ? sigil_sync_owner_for(x->req, who, e->owner_id) : SYNC_OWN_GAME;
        if (owner < 0) continue;
        sigil_sync_save *o = sigil_sync_saves_push(out);
        if (!o) { rc = SIGIL_ERR_OOM; break; }
        if (x->kind->extract(card, e, &o->save) != SIGIL_OK) {
            if (who == SYNC_WHO_LOCAL) rc = SIGIL_ERR_DAMAGED;
            continue;
        }
        if (x->kind->save_key) x->kind->save_key(o->save, o->name);
        else snprintf(o->name, sizeof(o->name), "%s", e->name);
        if (sigil_sync_saves_has(out, o->name, device)) {
            x->kind->free_save(o->save);
            continue;
        }
        o->device = device;
        o->card = index;
        o->owner = owner;
        snprintf(o->owner_id, sizeof(o->owner_id), "%s", e->owner_id);
        out->count++;
    }
    sigil_card_listing_free(listing);
    return rc;
}

/* ---- building units ------------------------------------------------------------ */

/* The saves a unit holds: the game's and the carried ones. */
static bool in_unit(const sigil_sync_save *o) {
    return o->owner == SYNC_OWN_GAME || o->owner == SYNC_OWN_CARRIED;
}

static size_t unit_count(const sigil_sync_saves *saves) {
    return sigil_sync_count_where(saves, SYNC_OWN_GAME, SIZE_MAX) +
           sigil_sync_count_where(saves, SYNC_OWN_CARRIED, SIZE_MAX);
}

static int build_card_sized(const sigil_sync_saves *saves, int device, size_t size, uint8_t **out, size_t *len) {
    const sigil_sync_kind *kind = saves->kind;
    void *card = NULL;
    int format = 0;
    int rc = kind->blank(&card, &format, device, size, SIGIL_FORM_RAW, NULL);
    if (rc != SIGIL_OK) return rc;
    for (size_t i = 0; i < saves->count && rc == SIGIL_OK; i++) {
        const sigil_sync_save *o = &saves->items[i];
        if (!in_unit(o) || o->device != device) continue;
        rc = kind->inject(card, o->save);
    }
    if (rc == SIGIL_OK) rc = kind->image(card, out, len);
    kind->free_card(card);
    return rc;
}

/* One card holding the unit's saves on `device`, sized for the unit.
 * `source` is the card they came from: a unit whose saves overflow the
 * platform's standard volume takes its size, such as a game's many saves on
 * Yaba Sanshiro's 4 MiB volume. */
static int build_card(const sigil_sync_saves *saves, int device, const void *source, uint8_t **out, size_t *len) {
    const sigil_sync_kind *kind = saves->kind;
    size_t standard = kind->unit_size(device, source);
    size_t whole = source ? kind->size(source) : 0;
    int rc = build_card_sized(saves, device, standard, out, len);
    if (rc == SIGIL_ERR_NO_SPACE && whole > standard) rc = build_card_sized(saves, device, whole, out, len);
    return rc;
}

/* A unit of one file: `data` itself, named `name`. Takes `data`. */
static void single_unit(uint8_t *data, size_t len, const char *name, uint8_t **out, size_t *out_len, int *shape,
                        char artifact[SIGIL_SAVE_ENTRY_MAX], char content[33]) {
    *out = data;
    *out_len = len;
    *shape = SIGIL_SAVE_SHAPE_SINGLE;
    snprintf(artifact, SIGIL_SAVE_ENTRY_MAX, "%s", name);
    sigil_md5_of(data, len, content);
}

static int members_hash(const sigil_zip_member *members, size_t n, void (*combine)(sigil_named_md5 *, size_t, char *),
                        char out[33]) {
    sigil_named_md5 *parts = (sigil_named_md5 *)calloc(n ? n : 1, sizeof(*parts));
    if (!parts) return SIGIL_ERR_OOM;
    for (size_t i = 0; i < n; i++) {
        snprintf(parts[i].name, sizeof(parts[i].name), "%s", members[i].name);
        sigil_md5_of(members[i].data, members[i].len, parts[i].md5);
    }
    combine(parts, n, out);
    free(parts);
    return SIGIL_OK;
}

int sigil_sync_members_hash(const sigil_zip_member *members, size_t n, char out[33]) {
    return members_hash(members, n, sigil_named_hash, out);
}

int sigil_sync_members_identity(const sigil_zip_member *members, size_t n, char out[33]) {
    return members_hash(members, n, sigil_identity_hash, out);
}

/* A zip of `members` named `<stem>.zip`, its content hash over each member's
 * name and bytes. */
static int zip_unit(const sigil_zip_member *members, size_t n, const char *stem, uint8_t **out, size_t *len, int *shape,
                    char artifact[SIGIL_SAVE_ENTRY_MAX], char content[33]) {
    int rc = sigil_sync_members_hash(members, n, content);
    if (rc == SIGIL_OK) rc = sigil_zip_store(members, n, out, len);
    if (rc != SIGIL_OK) return rc;
    *shape = SIGIL_SAVE_SHAPE_MULTI;
    snprintf(artifact, SIGIL_SAVE_ENTRY_MAX, "%s.zip", stem);
    return SIGIL_OK;
}

/* The unit of a kind whose saves travel as files: the one file, or a zip of
 * them. Such kinds keep each save as a sigil_sync_blob. */
static int build_file_unit(const sigil_sync_saves *saves, const char *stem, uint8_t **out, size_t *len, int *shape,
                           char artifact[SIGIL_SAVE_ENTRY_MAX], char content[33]) {
    size_t n = unit_count(saves);
    sigil_zip_member *members = (sigil_zip_member *)calloc(n, sizeof(*members));
    if (!members) return SIGIL_ERR_OOM;
    size_t m = 0;
    for (size_t i = 0; i < saves->count; i++) {
        const sigil_sync_save *o = &saves->items[i];
        if (!in_unit(o)) continue;
        const sigil_sync_blob *b = (const sigil_sync_blob *)o->save;
        saves->kind->file_name(o->save, members[m].name, sizeof(members[m].name));
        members[m].data = b->data;
        members[m].len = b->len;
        m++;
    }
    int rc = SIGIL_OK;
    if (n == 1) {
        uint8_t *copy = (uint8_t *)malloc(members[0].len);
        if (!copy) rc = SIGIL_ERR_OOM;
        else {
            memcpy(copy, members[0].data, members[0].len);
            single_unit(copy, members[0].len, members[0].name, out, len, shape, artifact, content);
        }
    } else {
        rc = zip_unit(members, n, stem, out, len, shape, artifact, content);
    }
    free(members);
    return rc;
}

/* A card platform's unit is one card holding the game's saves and the
 * carried ones. A volume platform's unit holding saves on one device alone
 * is that one volume, named for its device (backup.ram, cart.ram,
 * vmu_B1.bin), so the name the unit is stored under (the request's
 * unit_name) places it on restore; with saves on two or more devices it
 * is a zip of them under those names. */
int sigil_sync_build_unit(const sigil_sync_saves *saves, const sigil_sync_sources *src, const char *stem,
                          uint8_t **out, size_t *len, int *shape, char artifact[SIGIL_SAVE_ENTRY_MAX],
                          char content[33]) {
    *out = NULL;
    *len = 0;
    if (sigil_sync_count_where(saves, SYNC_OWN_GAME, SIZE_MAX) == 0) return SIGIL_OK;
    if (saves->kind->save_files) return build_file_unit(saves, stem, out, len, shape, artifact, content);
    if (saves->kind->has_ids) {
        int rc = build_card(saves, SIGIL_DEVICE_NONE, NULL, out, len);
        if (rc != SIGIL_OK) return rc;
        *shape = SIGIL_SAVE_SHAPE_SINGLE;
        sigil_md5_of(*out, *len, content);
        return SIGIL_OK;
    }
    sigil_zip_member members[SIGIL_DEVICE_COUNT];
    size_t n = 0;
    int rc = SIGIL_OK;
    for (int device = SIGIL_DEVICE_INTERNAL; device < SIGIL_DEVICE_COUNT && rc == SIGIL_OK; device++) {
        bool any = false;
        for (size_t i = 0; i < saves->count && !any; i++) any = saves->items[i].device == device && in_unit(&saves->items[i]);
        if (!any) continue;
        snprintf(members[n].name, sizeof(members[n].name), "%s", sigil_sync_device_name(device));
        rc = build_card(saves, device, src->source[device], &members[n].data, &members[n].len);
        if (rc == SIGIL_OK) n++;
    }
    if (rc == SIGIL_OK && n == 1) {
        single_unit(members[0].data, members[0].len, members[0].name, out, len, shape, artifact, content);
        return SIGIL_OK;
    }
    if (rc == SIGIL_OK) rc = zip_unit(members, n, stem, out, len, shape, artifact, content);
    for (size_t i = 0; i < n; i++) free(members[i].data);
    return rc;
}

/* ---- reading units ------------------------------------------------------------- */

static int compare_member_names(const void *a, const void *b) {
    return strcmp((*(const sigil_zip_member *const *)a)->name, (*(const sigil_zip_member *const *)b)->name);
}

/* A unit of save files: each goes onto a scratch card, which lists the
 * game's saves as any card does. A full scratch card hands its saves over
 * and a fresh one takes the rest, so a unit isn't held to one card's
 * directory: a GCI folder can hold more saves of a game than Dolphin loads,
 * and the restore's folder check names the one it wouldn't. The files are
 * taken in name order and a later one of an identity already taken is
 * dropped, as Dolphin loads a GCI folder (a zip of one a client made from
 * the folder carries the stale copies Dolphin skips). */
static int file_unit_saves(const sigil_sync_ctx *x, const uint8_t *unit, size_t len, sigil_sync_saves *out) {
    sigil_zip_member *members = NULL;
    size_t count = 0;
    bool zip = len >= 4 && sigil_read_le32(unit) == 0x04034b50u;
    int rc = zip ? sigil_zip_read_mem(unit, len, SYNC_MAX_UNIT_MEMBER, &members, &count) : SIGIL_OK;
    size_t files = zip ? count : 1;
    char (*keys)[SIGIL_CARD_NAME_MAX] = rc == SIGIL_OK ? calloc(files + 1, SIGIL_CARD_NAME_MAX) : NULL;
    const sigil_zip_member **order = rc == SIGIL_OK ? calloc(files + 1, sizeof(*order)) : NULL;
    for (size_t i = 0; order && zip && i < count; i++) order[i] = &members[i];
    if (order && zip) qsort(order, count, sizeof(*order), compare_member_names);
    void *card = NULL;
    int format = 0;
    if (rc == SIGIL_OK) rc = keys && order ? x->kind->blank(&card, &format, SIGIL_DEVICE_NONE, 0, SIGIL_FORM_RAW, NULL)
                                           : SIGIL_ERR_OOM;
    size_t taken = 0;
    for (size_t i = 0; i < files && rc == SIGIL_OK; i++) {
        void *save = NULL;
        rc = x->kind->file_to_save(zip ? order[i]->data : unit, zip ? order[i]->len : len, &save);
        if (rc != SIGIL_OK) break;
        x->kind->save_key(save, keys[taken]);
        bool seen = false;
        for (size_t k = 0; k < taken && !seen; k++) seen = strcmp(keys[k], keys[taken]) == 0;
        if (seen) {
            x->kind->free_save(save);
            continue;
        }
        taken++;
        rc = x->kind->inject(card, save);
        if (rc == SIGIL_ERR_NO_SPACE) {
            rc = sigil_sync_add_card_saves(x, card, format, SIGIL_DEVICE_NONE, SIZE_MAX, SYNC_WHO_UNIT, out);
            x->kind->free_card(card);
            card = NULL;
            if (rc == SIGIL_OK) rc = x->kind->blank(&card, &format, SIGIL_DEVICE_NONE, 0, SIGIL_FORM_RAW, NULL);
            if (rc == SIGIL_OK) rc = x->kind->inject(card, save);
        }
        x->kind->free_save(save);
    }
    if (rc == SIGIL_OK) rc = sigil_sync_add_card_saves(x, card, format, SIGIL_DEVICE_NONE, SIZE_MAX, SYNC_WHO_UNIT, out);
    if (card) x->kind->free_card(card);
    free(keys);
    free(order);
    sigil_zip_members_free(members, count);
    return rc == SIGIL_ERR_EXISTS ? SIGIL_ERR_UNSUPPORTED_FORMAT : rc;
}

/* A zip on a card platform, as clients uploaded before they used sigil's
 * units: each member at the top is a card (Beetle PSX's two), and members
 * inside folders are PCSX2 save folders, packed onto one card. */
static int card_zip_saves(const sigil_sync_ctx *x, const uint8_t *unit, size_t len, sigil_sync_saves *out) {
    sigil_zip_member *members = NULL;
    size_t count = 0;
    int rc = sigil_zip_read_mem(unit, len, SYNC_MAX_UNIT_MEMBER, &members, &count);
    bool folders = false;
    for (size_t i = 0; i < count && rc == SIGIL_OK; i++) {
        if (strchr(members[i].name, '/')) {
            folders = true;
            continue;
        }
        void *card = NULL;
        int format = 0;
        rc = sigil_sync_load_bytes(x->kind, members[i].data, members[i].len, SIGIL_DEVICE_NONE, &card, &format);
        if (rc != SIGIL_OK) break;
        rc = sigil_sync_add_card_saves(x, card, format, SIGIL_DEVICE_NONE, SIZE_MAX, SYNC_WHO_UNIT, out);
        x->kind->free_card(card);
    }
    if (rc == SIGIL_OK && folders) {
        void *card = NULL;
        int format = 0;
        rc = x->kind->folder_cards ? sigil_sync_folder_zip_card(x, members, count, &card, &format)
                                   : SIGIL_ERR_UNSUPPORTED_FORMAT;
        if (rc == SIGIL_OK) {
            rc = sigil_sync_add_card_saves(x, card, format, SIGIL_DEVICE_NONE, SIZE_MAX, SYNC_WHO_UNIT, out);
            x->kind->free_card(card);
        }
    }
    sigil_zip_members_free(members, count);
    return rc;
}

/* The device a unit of one volume goes to: the one the request's unit_name
 * places it on, else the platform's main device. The volume's size never
 * places it: Yaba Sanshiro's 4 MiB internal volume is a Kronos cart's size. */
static int unit_device(const sigil_sync_ctx *x) {
    char name[SIGIL_SAVE_ENTRY_MAX];
    int device = sigil_sync_unit_name(x->req, name) ? device_from_name(x, name) : SIGIL_DEVICE_NONE;
    return device != SIGIL_DEVICE_NONE ? device : x->kind->main_device;
}

/* Adds the unit's saves to `out`, every volume's device noted. On a card
 * platform the unit decides whose each save is: one carrying the game's id
 * is the game's, any other id is carried, whatever companions the request
 * lists. `sizes` receives each device's volume size. */
static int unit_saves(const sigil_sync_ctx *x, const uint8_t *unit, size_t len, sigil_sync_saves *out,
                      size_t sizes[SIGIL_DEVICE_COUNT]) {
    bool is_zip = len >= 4 && sigil_read_le32(unit) == 0x04034b50u;
    if (x->kind->save_files || (x->kind->has_ids && is_zip)) {
        return x->kind->save_files ? file_unit_saves(x, unit, len, out) : card_zip_saves(x, unit, len, out);
    }
    sigil_zip_member *members = NULL;
    size_t count = 0;
    bool zip = !x->kind->has_ids && is_zip;
    int rc = SIGIL_OK;
    if (zip) rc = sigil_zip_read_mem(unit, len, SYNC_MAX_UNIT_MEMBER, &members, &count);
    size_t volumes = zip ? count : 1;
    int raw_device = x->kind->has_ids || zip ? SIGIL_DEVICE_NONE : unit_device(x);
    for (size_t v = 0; v < volumes && rc == SIGIL_OK; v++) {
        const uint8_t *data = zip ? members[v].data : unit;
        size_t data_len = zip ? members[v].len : len;
        int device = SIGIL_DEVICE_NONE;
        if (!x->kind->has_ids) {
            device = zip ? device_from_name(x, members[v].name) : raw_device;
            if (device == SIGIL_DEVICE_NONE) { rc = SIGIL_ERR_UNSUPPORTED_FORMAT; break; }
        }
        void *card = NULL;
        int format = 0;
        rc = sigil_sync_load_bytes(x->kind, data, data_len, device, &card, &format);
        if (rc != SIGIL_OK) break;
        if (device != SIGIL_DEVICE_NONE && !sizes[device]) sizes[device] = x->kind->size(card);
        rc = sigil_sync_add_card_saves(x, card, format, device, SIZE_MAX, SYNC_WHO_UNIT, out);
        x->kind->free_card(card);
    }
    sigil_zip_members_free(members, count);
    return rc;
}

int sigil_sync_request_saves(const sigil_sync_ctx *x, const uint8_t *unit, size_t len, sigil_sync_saves *out,
                             size_t sizes[SIGIL_DEVICE_COUNT], sigil_sync_result *r) {
    sigil_sync_saves_init(out, x->kind);
    memset(sizes, 0, SIGIL_DEVICE_COUNT * sizeof(size_t));
    int rc = unit_saves(x, unit, len, out, sizes);
    if (rc == SIGIL_OK && sigil_sync_count_where(out, SYNC_OWN_GAME, SIZE_MAX) == 0) rc = SIGIL_ERR_NOT_FOUND;
    for (size_t i = 0; i < out->count && rc == SIGIL_OK && x->kind->foreign; i++) {
        const sigil_sync_save *o = &out->items[i];
        if (o->owner != SYNC_OWN_CARRIED || !x->kind->foreign(x->req, o->save)) continue;
        snprintf(r->problem, sizeof(r->problem), "%s", o->name);
        rc = SIGIL_ERR_REGION;
    }
    if (rc != SIGIL_OK) sigil_sync_saves_free(out);
    return rc;
}

/* ---- placing ------------------------------------------------------------------- */

/* The blocks it lacked are the blocks it takes on this card, less the card's
 * free blocks; 0 when the card has the blocks and lacks a directory slot. */
void sigil_sync_note_overflow(const sigil_sync_ctx *x, const void *card, int format, const sigil_sync_save *o,
                              sigil_sync_result *r) {
    snprintf(r->problem, sizeof(r->problem), "%s", o->name);
    r->blocks_short = 0;
    sigil_card_listing *have = NULL;
    uint32_t cost = x->kind->cost(card, o->save);
    if (x->kind->list(card, format, &have) == SIGIL_OK && cost > have->free_blocks) {
        r->blocks_short = cost - have->free_blocks;
    }
    sigil_card_listing_free(have);
}

int sigil_sync_write_and_verify(const sigil_sync_ctx *x, const char *path, int device, const void *card,
                                const sigil_sync_saves *placed, size_t index) {
    const sigil_sync_request *req = x->req;
    uint8_t *image = NULL;
    size_t len = 0;
    int rc = x->kind->image(card, &image, &len);
    if (rc == SIGIL_OK) rc = sigil_sync_put(req, path, image, len);
    free(image);
    if (rc != SIGIL_OK) return rc;

    sigil_io *io = req->save.open(req->save.open_ctx, path);
    if (!io) return SIGIL_ERR_IO;
    void *back = NULL;
    int format = 0;
    rc = x->kind->load(io, device, &back, &format);
    sigil_io_close(io);
    if (rc == SIGIL_OK && x->kind->check && x->kind->check(back) != SIGIL_OK) rc = SIGIL_ERR_IO;
    for (size_t i = 0; i < placed->count && rc == SIGIL_OK; i++) {
        if (placed->items[i].card != index) continue;
        if (x->kind->verify(back, placed->items[i].save) != SIGIL_OK) rc = SIGIL_ERR_IO;
    }
    if (back) x->kind->free_card(back);
    return rc == SIGIL_ERR_UNSUPPORTED_FORMAT ? SIGIL_ERR_IO : rc;
}
