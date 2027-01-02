// SPDX-License-Identifier: MPL-2.0
/* Volume platforms (Saturn, Sega CD, Dreamcast): the game's volumes, who
 * each save on them belongs to, and injecting a unit's saves into them. */
#include "sync_internal.h"

typedef struct {
    sigil_volume_target target;
    char                key[SYNC_KEY_MAX];   /* escaped state key of the volume */
    void               *card;                /* NULL when the file doesn't exist yet */
    int                 format;
} volume_file;

typedef struct {
    const sigil_sync_kind *kind;
    volume_file            files[SIGIL_VOLUME_TARGETS_MAX];
    size_t                 count;
} volume_set;

static void volume_set_free(volume_set *s) {
    for (size_t i = 0; i < s->count; i++) {
        if (s->files[i].card) s->kind->free_card(s->files[i].card);
    }
    s->count = 0;
}

/* The game's volume files, loaded. A file there that doesn't read as its
 * volume is SIGIL_ERR_DAMAGED, naming it in r->problem: sigil never formats
 * over saves it can't read, so repair doesn't change that. An empty file is
 * no volume yet. One file the options make two volumes (a content stem that
 * spells the shared cart's name) is SIGIL_ERR_AMBIGUOUS naming it: the
 * emulator opens it for each and each write replaces the other's. */
static int gather_volumes(const sigil_sync_ctx *x, volume_set *s, sigil_sync_result *r) {
    memset(s, 0, sizeof(*s));
    s->kind = x->kind;
    sigil_volume_target targets[SIGIL_VOLUME_TARGETS_MAX];
    size_t count = 0;
    int rc = sigil_save_volume_targets(&x->req->save, targets, &count);
    for (size_t i = 0; i < count && rc == SIGIL_OK; i++) {
        for (size_t j = 0; j < i && rc == SIGIL_OK; j++) {
            if (strcmp(targets[i].path, targets[j].path) != 0) continue;
            snprintf(r->problem, sizeof(r->problem), "%s", targets[i].path);
            rc = SIGIL_ERR_AMBIGUOUS;
        }
    }
    for (size_t i = 0; i < count && rc == SIGIL_OK; i++) {
        volume_file *f = &s->files[s->count++];
        f->target = targets[i];
        char raw[SYNC_KEY_MAX];
        snprintf(raw, sizeof(raw), "%s/%s/%s", x->kind->platform, x->req->save.layout ? x->req->save.layout : "",
                 f->target.path);
        sigil_sync_escape(raw, f->key, sizeof(f->key));
        sigil_io *io = sigil_save_open(x->req->save.open, x->req->save.open_ctx, f->target.path);
        if (!io) {
            if (sigil_sync_listed(x->req, f->target.path)) rc = SIGIL_ERR_IO;
            continue;
        }
        int64_t size = io->size ? io->size(io->ctx) : -1;
        if (size != 0) rc = x->kind->load(io, f->target.device, &f->card, &f->format);
        sigil_io_close(io);
        if (rc == SIGIL_ERR_UNSUPPORTED_FORMAT) {
            snprintf(r->problem, sizeof(r->problem), "%s", f->target.path);
            rc = SIGIL_ERR_DAMAGED;
        }
    }
    if (rc != SIGIL_OK) volume_set_free(s);
    return rc;
}

/* The save-name table gives `name` to the game with `title_id` (or NULL) and `game_ids`. */
static bool named_for(const sigil_sync_ctx *x, const char *name, const char *title_id, const char *const *game_ids,
                      size_t count) {
    const char *ids[1 + 64];
    size_t n = 0;
    if (title_id && title_id[0]) ids[n++] = title_id;
    for (size_t i = 0; i < count && n < sizeof(ids) / sizeof(ids[0]); i++) ids[n++] = game_ids[i];
    return n > 0 && sigil_save_names_match(sigil_save_name_table, sigil_save_name_table_count, x->kind->platform, name,
                                           ids, n);
}

static bool in_name_table(const sigil_sync_ctx *x, const char *name) {
    const sigil_result *game = x->req->save.result;
    return named_for(x, name, game ? game->title_id : NULL, x->req->game_ids, x->req->game_id_count);
}

/* The request companion the save-name table gives `name` to, or SIZE_MAX. */
static size_t named_companion(const sigil_sync_ctx *x, const char *name) {
    for (size_t c = 0; c < x->req->companion_count; c++) {
        const sigil_sync_companion *k = &x->req->companions[c];
        if (named_for(x, name, NULL, k->game_ids, k->game_id_count)) return c;
    }
    return SIZE_MAX;
}

/* Who a save on volume file `f` belongs to. A per-game file gives the game
 * every save on it. On a shared file: the user's claim, then the owner the
 * state learned, then the save-name table, the game's ids before each
 * companion's. A companion's save is another game's: it stays on the volume
 * and out of the game's unit. */
static int volume_owner(const sigil_sync_ctx *x, const volume_file *f, const char *name, char other[SYNC_KEY_MAX]) {
    other[0] = '\0';
    if (f->target.per_game || sigil_sync_claimed(x->req, name)) return SYNC_OWN_GAME;
    const char *learned = sigil_sync_owner_get(&x->state, f->key, name);
    if (learned && strcmp(learned, x->game) == 0) return SYNC_OWN_GAME;
    if (learned) {
        snprintf(other, SYNC_KEY_MAX, "%s", learned);
        return SYNC_OWN_OTHER;
    }
    if (in_name_table(x, name)) return SYNC_OWN_GAME;
    size_t c = named_companion(x, name);
    if (c == SIZE_MAX) return SYNC_OWN_NONE;
    snprintf(other, SYNC_KEY_MAX, "%s", x->companion_keys[c]);
    return SYNC_OWN_OTHER;
}

/* A corrupt save on `f` that may be the game's: one the volume no longer
 * names, or one whose name the owner rules give the game (on a per-game
 * volume, every name). Reading on would take it as deleted. */
static int corrupt_own_save(const sigil_sync_ctx *x, const volume_file *f, bool *found) {
    sigil_card_listing *listing = NULL;
    int rc = x->kind->list(f->card, f->format, &listing);
    if (rc != SIGIL_OK) return rc == SIGIL_ERR_OOM ? rc : SIGIL_ERR_DAMAGED;
    *found = listing->corrupt_count > listing->corrupt_entry_count;
    char other[SYNC_KEY_MAX];
    for (size_t i = 0; i < listing->corrupt_entry_count && !*found; i++) {
        *found = volume_owner(x, f, listing->corrupt_entries[i].name, other) == SYNC_OWN_GAME;
    }
    sigil_card_listing_free(listing);
    return SIGIL_OK;
}

/* Every save on the game's volumes, with its owner. A volume holding a
 * corrupt or unreadable save of the game is SIGIL_ERR_DAMAGED naming the
 * volume. */
static int gather_volume_saves(const sigil_sync_ctx *x, const volume_set *s, sigil_sync_saves *out,
                               sigil_sync_result *r) {
    sigil_sync_saves_init(out, s->kind);
    int rc = SIGIL_OK;
    for (size_t v = 0; v < s->count && rc == SIGIL_OK; v++) {
        const volume_file *f = &s->files[v];
        if (!f->card) continue;
        bool corrupt = false;
        rc = corrupt_own_save(x, f, &corrupt);
        if (rc == SIGIL_OK && corrupt) rc = SIGIL_ERR_DAMAGED;
        size_t before = out->count;
        if (rc == SIGIL_OK) rc = sigil_sync_add_card_saves(x, f->card, f->format, f->target.device, v, SYNC_WHO_LOCAL, out);
        for (size_t i = before; i < out->count; i++) {
            sigil_sync_save *o = &out->items[i];
            o->owner = volume_owner(x, f, o->name, o->other);
        }
        if (rc == SIGIL_ERR_DAMAGED) snprintf(r->problem, sizeof(r->problem), "%s", f->target.path);
    }
    if (rc != SIGIL_OK) sigil_sync_saves_free(out);
    return rc;
}

/* The state learns who owns each save on a shared volume, so later collects
 * tell them apart. Collect passes the saves the owner rules give a game.
 * Restore passes the unit's saves, every one the game's except the carried
 * ones, which learn no owner, whatever game the save-name table names. */
static int learn_owners(sigil_sync_ctx *x, const volume_set *s, const sigil_sync_saves *saves) {
    int rc = SIGIL_OK;
    for (size_t i = 0; i < saves->count && rc == SIGIL_OK; i++) {
        const sigil_sync_save *o = &saves->items[i];
        if (o->card == SIZE_MAX || s->files[o->card].target.per_game) continue;
        if (o->owner != SYNC_OWN_GAME && o->owner != SYNC_OWN_OTHER) continue;
        rc =sigil_sync_owner_put(&x->state, s->files[o->card].key, o->name, o->owner == SYNC_OWN_GAME ? x->game : o->other);
    }
    return rc;
}

/* Records, per shared volume, every save on it. */
static int note_volumes(sigil_sync_ctx *x, const volume_set *s, const sigil_sync_saves *saves) {
    int rc = SIGIL_OK;
    for (size_t v = 0; v < s->count && rc == SIGIL_OK; v++) {
        if (s->files[v].target.per_game) continue;
        char all[33];
        rc = sigil_sync_identity_where(saves, -1, NULL, -1, v, all);
        if (rc == SIGIL_OK) rc = sigil_sync_state_put(&x->state, "seen", s->files[v].key, all);
    }
    return rc;
}

/* A save with no known owner that is new or rewritten since the last
 * collect saw its volume. None is, on a volume no collect has seen. */
static bool unowned_changed(const sigil_sync_ctx *x, const volume_set *s, const sigil_sync_save *o, const char *md5) {
    const char *key = s->files[o->card].key;
    if (!sigil_sync_state_get(&x->state, "seen", key)) return false;
    const char *before = sigil_sync_unowned_get(&x->state, key, o->name);
    return !before || strcmp(before, md5) != 0;
}

/* The names of the saves with no known owner, for the user to claim: those
 * new or rewritten since the last collect first, counted in
 * `unowned_changed`. The state keeps each one's hash for the next collect.
 * Call before note_volumes, which records the volumes as seen. */
static int note_unowned(sigil_sync_ctx *x, const volume_set *s, const sigil_sync_saves *saves, sigil_sync_result *r) {
    size_t unowned = sigil_sync_count_where(saves, SYNC_OWN_NONE, SIZE_MAX);
    char (*md5)[33] = unowned ? calloc(saves->count, 33) : NULL;
    if (unowned && (!md5 || !(r->unowned = calloc(unowned, SIGIL_CARD_NAME_MAX)))) {
        free(md5);
        return SIGIL_ERR_OOM;
    }
    int rc = SIGIL_OK;
    for (size_t i = 0; i < saves->count && rc == SIGIL_OK; i++) {
        if (saves->items[i].owner == SYNC_OWN_NONE) rc = x->kind->identity(saves->items[i].save, md5[i]);
    }
    for (int changed = 1; changed >= 0 && rc == SIGIL_OK; changed--) {
        for (size_t i = 0; i < saves->count; i++) {
            const sigil_sync_save *o = &saves->items[i];
            if (o->owner != SYNC_OWN_NONE || unowned_changed(x, s, o, md5[i]) != (changed == 1)) continue;
            snprintf(r->unowned[r->unowned_count++], SIGIL_CARD_NAME_MAX, "%s", o->name);
            r->unowned_changed += changed;
        }
    }
    for (size_t v = 0; v < s->count && rc == SIGIL_OK; v++) {
        if (!s->files[v].target.per_game) rc = sigil_sync_unowned_clear(&x->state, s->files[v].key);
    }
    for (size_t i = 0; i < saves->count && rc == SIGIL_OK; i++) {
        const sigil_sync_save *o = &saves->items[i];
        if (o->owner == SYNC_OWN_NONE) rc = sigil_sync_unowned_put(&x->state, s->files[o->card].key, o->name, md5[i]);
    }
    free(md5);
    return rc;
}

int sigil_sync_collect_volumes(sigil_sync_ctx *x, sigil_sync_result *r) {
    volume_set vols;
    int rc = gather_volumes(x, &vols, r);
    if (rc != SIGIL_OK) return rc;
    sigil_sync_saves saves;
    rc = gather_volume_saves(x, &vols, &saves, r);
    if (rc != SIGIL_OK) { volume_set_free(&vols); return rc; }

    sigil_sync_sources src;
    memset(&src, 0, sizeof(src));
    for (size_t v = 0; v < vols.count; v++) src.source[vols.files[v].target.device] = vols.files[v].card;
    rc = sigil_sync_finish_collect(x, &saves, &src, r);
    if (rc == SIGIL_OK) rc = note_unowned(x, &vols, &saves, r);
    if (rc == SIGIL_OK) rc = learn_owners(x, &vols, &saves);
    if (rc == SIGIL_OK) rc = note_volumes(x, &vols, &saves);
    sigil_sync_saves_free(&saves);
    volume_set_free(&vols);
    return rc;
}

/* A shared volume takes an inject only when nothing on it changed since the
 * last collect or restore saw it: SIGIL_ERR_UNCOLLECTED, naming the volume
 * in r->problem, otherwise. A volume the state has no record of is taken as
 * it stands, as a collect would record it: the conflict check has already
 * weighed the game's saves on it against the unit. After a restore of the
 * game that stopped with some of its files written, the volumes hold
 * sigil's own writes and are taken as they are. */
static int check_unchanged(const sigil_sync_ctx *x, const volume_set *s, const sigil_sync_saves *local,
                           sigil_sync_result *r) {
    if (sigil_sync_state_get(&x->state, "unfinished", x->game)) return SIGIL_OK;
    for (size_t v = 0; v < s->count; v++) {
        if (s->files[v].target.per_game || sigil_sync_count_where(local, -1, v) == 0) continue;
        const char *seen = sigil_sync_state_get(&x->state, "seen", s->files[v].key);
        if (!seen) continue;
        char all[33];
        int rc = sigil_sync_identity_where(local, -1, NULL, -1, v, all);
        if (rc != SIGIL_OK) return rc;
        if (strcmp(seen, all) != 0) {
            snprintf(r->problem, sizeof(r->problem), "%s", s->files[v].target.path);
            return SIGIL_ERR_UNCOLLECTED;
        }
    }
    return SIGIL_OK;
}

/* Inject refuses a second save under a name already on the volume
 * (sigil_saturn_inject, sigil_segacd_inject, sigil_dreamcast_inject), so an
 * incoming save whose name a save on its volume holds, one the owner rules
 * don't give the game, can't go in beside it. SIGIL_ERR_EXISTS naming each
 * such save, one per line, as `unowned` spells it: the client asks the user
 * whether it is the game's and passes it in `claimed`, which makes it the
 * game's, so restore replaces it. */
static int check_collisions(const volume_set *s, const sigil_sync_saves *local, const sigil_sync_saves *incoming,
                            sigil_sync_result *r) {
    size_t used = 0;
    bool found = false;
    for (size_t i = 0; i < incoming->count; i++) {
        const sigil_sync_save *in = &incoming->items[i];
        for (size_t j = 0; j < local->count; j++) {
            const sigil_sync_save *o = &local->items[j];
            bool same_volume = s->files[o->card].target.device == in->device;
            if (o->owner == SYNC_OWN_GAME || !same_volume || strcmp(o->name, in->name) != 0) continue;
            int n = snprintf(r->problem + used, sizeof(r->problem) - used, "%s%s", found ? "\n" : "", o->name);
            if (n > 0) used = used + (size_t)n < sizeof(r->problem) ? used + (size_t)n : sizeof(r->problem) - 1;
            found = true;
        }
    }
    return found ? SIGIL_ERR_EXISTS : SIGIL_OK;
}

/* Removes the game's saves from `card`, listing again after each removal,
 * since a Sega CD delete moves the saves after it. */
static int remove_game_saves(const sigil_sync_ctx *x, const volume_file *f, void *card) {
    for (;;) {
        sigil_card_listing *listing = NULL;
        int rc = x->kind->list(card, f->format, &listing);
        if (rc != SIGIL_OK) return rc;
        const sigil_card_entry *found = NULL;
        char other[SYNC_KEY_MAX];
        for (size_t i = 0; i < listing->entry_count && !found; i++) {
            if (volume_owner(x, f, listing->entries[i].name, other) == SYNC_OWN_GAME) found = &listing->entries[i];
        }
        if (found) rc = x->kind->remove(card, found);
        sigil_card_listing_free(listing);
        if (rc != SIGIL_OK || !found) return rc;
    }
}

/* The hash over every save on `card`, as the `seen` record keeps it. */
static int card_identity(const sigil_sync_ctx *x, const void *card, int format, int device, char out[33]) {
    sigil_sync_saves all;
    sigil_sync_saves_init(&all, x->kind);
    int rc = sigil_sync_add_card_saves(x, card, format, device, 0, SYNC_WHO_GAME, &all);
    if (rc == SIGIL_OK) rc = sigil_sync_identity_where(&all, -1, NULL, -1, SIZE_MAX, out);
    sigil_sync_saves_free(&all);
    return rc;
}

/* Builds each volume's next contents: the volume as it is with the game's
 * saves replaced by the incoming ones, or a new volume where there is none.
 * `seen` gets each volume's identity afterwards. */
static int place_on_volumes(sigil_sync_ctx *x, volume_set *s, const sigil_sync_saves *local,
                            sigil_sync_saves *incoming, const size_t sizes[SIGIL_DEVICE_COUNT], bool already_there,
                            sigil_sync_result *r, char seen[SIGIL_VOLUME_TARGETS_MAX][33]) {
    int rc = SIGIL_OK;
    for (size_t i = 0; i < incoming->count && rc == SIGIL_OK; i++) {
        incoming->items[i].card = SIZE_MAX;
        for (size_t v = 0; v < s->count; v++) {
            if (s->files[v].target.device == incoming->items[i].device) incoming->items[i].card = v;
        }
        if (incoming->items[i].card == SIZE_MAX) {
            snprintf(r->problem, sizeof(r->problem), "%s", sigil_sync_device_name(incoming->items[i].device));
            rc = SIGIL_ERR_NO_TARGET;
        }
    }
    void *next[SIGIL_VOLUME_TARGETS_MAX] = { NULL };
    bool write[SIGIL_VOLUME_TARGETS_MAX] = { false };
    for (size_t v = 0; v < s->count && rc == SIGIL_OK; v++) {
        volume_file *f = &s->files[v];
        bool receives = false;
        for (size_t i = 0; i < incoming->count; i++) receives = receives || incoming->items[i].card == v;
        write[v] = !already_there && (receives || sigil_sync_count_where(local, SYNC_OWN_GAME, v) > 0);
        if (!write[v]) continue;
        int format = 0;
        if (!f->card) {
            int device = f->target.device;
            size_t size = f->target.new_size ? f->target.new_size
                          : sizes[device]    ? sizes[device]
                                             : x->kind->unit_size(device, NULL);
            rc = x->kind->blank(&next[v], &format, device, size, f->target.form, f->card);
        } else {
            uint8_t *image = NULL;
            size_t len = 0;
            rc = x->kind->image(f->card, &image, &len);
            if (rc == SIGIL_OK) rc = sigil_sync_load_bytes(x->kind, image, len, f->target.device, &next[v], &format);
            free(image);
            if (rc == SIGIL_OK) rc = remove_game_saves(x, f, next[v]);
        }
        if (!f->card) f->format = format;
        for (size_t i = 0; i < incoming->count && rc == SIGIL_OK; i++) {
            if (incoming->items[i].card != v) continue;
            rc = x->kind->inject(next[v], incoming->items[i].save);
            if (rc == SIGIL_ERR_NO_SPACE) sigil_sync_note_overflow(x, next[v], format, &incoming->items[i], r);
        }
    }
    for (size_t v = 0; v < s->count && rc == SIGIL_OK; v++) {
        if (write[v]) {
            rc = sigil_sync_write_and_verify(x, s->files[v].target.path, s->files[v].target.device, next[v], incoming, v);
        }
    }
    for (size_t v = 0; v < s->count && rc == SIGIL_OK; v++) {
        const void *final = write[v] ? next[v] : s->files[v].card;
        if (final) rc = card_identity(x, final, s->files[v].format, s->files[v].target.device, seen[v]);
        else sigil_named_hash(NULL, 0, seen[v]);
    }
    for (size_t v = 0; v < SIGIL_VOLUME_TARGETS_MAX; v++) {
        if (next[v]) x->kind->free_card(next[v]);
    }
    return rc;
}

/* After a restore, the state learns the owners of the saves it placed and
 * what each shared volume now holds. */
static int note_restored(sigil_sync_ctx *x, const volume_set *s, const sigil_sync_saves *incoming,
                         char seen[SIGIL_VOLUME_TARGETS_MAX][33]) {
    int rc = learn_owners(x, s, incoming);
    for (size_t v = 0; v < s->count && rc == SIGIL_OK; v++) {
        if (!s->files[v].target.per_game) rc = sigil_sync_state_put(&x->state, "seen", s->files[v].key, seen[v]);
    }
    return rc;
}

int sigil_sync_restore_volumes(sigil_sync_ctx *x, sigil_sync_saves *incoming, const size_t sizes[SIGIL_DEVICE_COUNT],
                               sigil_sync_result *r, char local_identity[33]) {
    volume_set vols;
    int rc = gather_volumes(x, &vols, r);
    if (rc != SIGIL_OK) return rc;
    sigil_sync_saves local;
    rc = gather_volume_saves(x, &vols, &local, r);
    if (rc != SIGIL_OK) { volume_set_free(&vols); return rc; }

    bool already_there = false;
    char seen[SIGIL_VOLUME_TARGETS_MAX][33];
    rc = sigil_sync_check_restore(x, &local, r, local_identity, &already_there);
    if (rc == SIGIL_OK) rc = check_unchanged(x, &vols, &local, r);
    if (rc == SIGIL_OK && !already_there) rc = check_collisions(&vols, &local, incoming, r);
    if (rc == SIGIL_OK) rc = place_on_volumes(x, &vols, &local, incoming, sizes, already_there, r, seen);
    if (rc == SIGIL_OK) rc = note_restored(x, &vols, incoming, seen);
    sigil_sync_saves_free(&local);
    volume_set_free(&vols);
    return rc;
}
