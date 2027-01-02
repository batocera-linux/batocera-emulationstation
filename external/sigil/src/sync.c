// SPDX-License-Identifier: MPL-2.0
/* sigil_collect and sigil_restore: the path each platform takes, the
 * conflict rule, and the state each call leaves. */
#include "sync_internal.h"

static sigil_sync_result *new_result(void) {
    sigil_sync_result *r = (sigil_sync_result *)calloc(1, sizeof(*r));
    if (r) r->struct_version = SIGIL_SYNC_RESULT_V4;
    return r;
}

/* Gives the caller the result on success and with each refusal that reports
 * through it (a conflict, the save, file or volume at fault, the option a
 * request lacks, the unit whose stored name and bytes disagree); frees it
 * otherwise. */
static int hand_back(sigil_sync_result *r, int rc, sigil_sync_result **out) {
    bool reports = rc == SIGIL_OK || rc == SIGIL_ERR_CONFLICT || rc == SIGIL_ERR_NO_SPACE || rc == SIGIL_ERR_REGION ||
                   rc == SIGIL_ERR_DAMAGED || rc == SIGIL_ERR_NO_TARGET || rc == SIGIL_ERR_AMBIGUOUS ||
                   rc == SIGIL_ERR_EXISTS || rc == SIGIL_ERR_UNCOLLECTED ||
                   ((rc == SIGIL_ERR_INVALID_ARG || rc == SIGIL_ERR_UNSUPPORTED_FORMAT || rc == SIGIL_ERR_IO) &&
                    r && r->problem[0]);
    if (reports && r) *out = r;
    else sigil_sync_result_free(r);
    return rc;
}

static bool request_valid(const sigil_sync_request *req) {
    return req && req->struct_version == SIGIL_SYNC_REQUEST_V5 && req->save.open && req->save.content_path &&
           req->save.listing;
}

static bool digit_run(const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return false;
    }
    return true;
}

/* The length of the version tag RomM puts before a save's extension when it
 * starts at `s`, else 0: " [YYYY-MM-DD_HH-MM-SS]" with an optional "-mmm"
 * before the bracket (backend/utils/uploads.py DATETIME_TAG_PATTERN at
 * 11d04bf). */
static size_t romm_tag_at(const char *s) {
    static const char SHAPE[] = " [dddd-dd-dd_dd-dd-dd";
    size_t i = 0;
    for (; SHAPE[i]; i++) {
        if (SHAPE[i] == 'd' ? !digit_run(s + i, 1) : s[i] != SHAPE[i]) return 0;
    }
    if (s[i] == '-' && digit_run(s + i + 1, 3)) i += 4;
    return s[i] == ']' ? i + 1 : 0;
}

bool sigil_sync_unit_name(const sigil_sync_request *req, char out[SIGIL_SAVE_ENTRY_MAX]) {
    out[0] = '\0';
    const char *name = req->unit_name;
    if (!name || !name[0]) return false;
    const char *ext = strrchr(name, '.');
    size_t n = 0;
    for (const char *s = name; *s && n + 1 < SIGIL_SAVE_ENTRY_MAX;) {
        size_t tag = !ext || s < ext ? romm_tag_at(s) : 0;
        if (tag) {
            s += tag;
            continue;
        }
        out[n++] = *s++;
    }
    out[n] = '\0';
    return true;
}

/* ---- collect ------------------------------------------------------------------ */

/* A card unit keeps the artifact name the card file gave it; other units
 * are named for their volume or file, or the content. */
int sigil_sync_finish_collect(sigil_sync_ctx *x, const sigil_sync_saves *saves, const sigil_sync_sources *src,
                              sigil_sync_result *r) {
    char stem[SIGIL_SAVE_ENTRY_MAX], unused[SIGIL_SAVE_ENTRY_MAX];
    sigil_content_stem(x->req->save.content_path, stem, sizeof(stem));
    char *artifact = x->kind->has_ids && !x->kind->save_files ? unused : r->artifact;
    int rc = sigil_sync_build_unit(saves, src, stem, &r->data, &r->len, &r->shape, artifact, r->content_hash);
    if (rc == SIGIL_OK && r->data) rc = sigil_sync_identity_of(saves, r->identity_hash);
    return rc;
}

/* The game's cards and the saves of the game and its companions on them,
 * naming in the result a damaged file they refused on; `artifact` gets the
 * name the game's unit travels under. */
static int gather_cards(sigil_sync_ctx *x, sigil_sync_cards *cards, sigil_sync_saves *saves,
                        char artifact[SIGIL_SAVE_ENTRY_MAX], sigil_sync_result *r) {
    int rc = sigil_sync_gather_cards(x, cards, artifact);
    if (rc == SIGIL_OK) {
        rc = sigil_sync_gather_card_saves(x, cards, saves);
        if (rc != SIGIL_OK) sigil_sync_cards_free(cards);
    }
    if (rc == SIGIL_ERR_DAMAGED || rc == SIGIL_ERR_AMBIGUOUS) snprintf(r->problem, sizeof(r->problem), "%s", cards->problem);
    return rc;
}

static int collect_cards(sigil_sync_ctx *x, sigil_sync_result *r) {
    sigil_sync_cards cards;
    sigil_sync_saves saves;
    int rc = gather_cards(x, &cards, &saves, r->artifact, r);
    if (rc != SIGIL_OK) return rc;
    rc = sigil_sync_other_ids(x, &cards, r);
    sigil_sync_cards_free(&cards);
    if (rc == SIGIL_OK) rc = sigil_sync_finish_collect(x, &saves, NULL, r);
    sigil_sync_saves_free(&saves);
    return rc;
}

static int collect_folder(sigil_sync_ctx *x, const char *folder, sigil_sync_result *r) {
    sigil_sync_saves saves;
    sigil_sync_paths stale;
    int rc = sigil_sync_folder_saves(x, folder, &saves, &stale);
    if (rc != SIGIL_OK) return rc;
    rc = sigil_sync_finish_collect(x, &saves, NULL, r);
    sigil_sync_saves_free(&saves);
    free(stale.paths);
    return rc;
}

static int collect_any(sigil_sync_ctx *x, sigil_sync_result *r) {
    if (!x->kind->has_ids) return sigil_sync_collect_volumes(x, r);
    if (x->kind->save_files) {
        char folder[SIGIL_SAVE_PATH_MAX];
        int rc = sigil_sync_save_folder_of(x, folder);
        if (rc != SIGIL_OK) return rc;
        if (folder[0]) return collect_folder(x, folder, r);
    }
    return collect_cards(x, r);
}

/* Sets `changed` and the new state. After a restore, a collect that finds
 * the saves the restore replaced, or the files of a restore that stopped
 * part way, asks for the restore again. */
static int finish(sigil_sync_ctx *x, sigil_sync_result *r, bool collecting) {
    const char *last = sigil_sync_state_get(&x->state, "synced", x->game);
    r->changed = strcmp(last ? last : "", r->identity_hash) != 0;
    int rc = SIGIL_OK;
    const char *unfinished = sigil_sync_state_get(&x->state, "unfinished", x->game);
    if (unfinished && collecting && strcmp(unfinished, r->identity_hash) != 0) {
        r->restore_again = 1;
        r->changed = 0;
    } else if (unfinished) {
        r->changed = 0;
        rc = sigil_sync_state_put(&x->state, "unfinished", x->game, NULL);
    }
    const char *restored = collecting && rc == SIGIL_OK ? sigil_sync_state_get(&x->state, "restored", x->game) : NULL;
    if (restored && !r->restore_again) {
        const char *tab = strchr(restored, '\t');
        size_t new_len = tab ? (size_t)(tab - restored) : strlen(restored);
        const char *old = tab ? tab + 1 : "";
        bool survived = new_len == strlen(r->identity_hash) && strncmp(restored, r->identity_hash, new_len) == 0;
        if (!survived && strcmp(old, r->identity_hash) == 0) {
            r->restore_again = 1;
            r->changed = 0;
        } else {
            rc = sigil_sync_state_put(&x->state, "restored", x->game, NULL);
        }
    }
    if (rc == SIGIL_OK && !r->restore_again) {
        rc = sigil_sync_state_put(&x->state, "synced", x->game, r->identity_hash[0] ? r->identity_hash : NULL);
    }
    if (rc == SIGIL_OK) rc = sigil_sync_state_blob(&x->state, &r->state, &r->state_len);
    return rc;
}

/* The platform whose saves sigil converts as one cartridge's file: "n64",
 * "gb", "gbc", "nds", "genesis", "32x", "sms", "gamegear", "gba", or "cdi",
 * whose player keeps them in one NVRAM; NULL for any other platform. */
static const char *cart_platform(const sigil_sync_request *req) {
    static const char *const CARTS[] = { "n64", "gb", "gbc", "nds", "genesis", "32x", "sms", "gamegear", "gba", "cdi" };
    const char *slug = req->save.platform ? sigil_layout_platform(req->save.platform) : NULL;
    for (size_t i = 0; slug && i < sizeof(CARTS) / sizeof(CARTS[0]); i++) {
        if (strcmp(slug, CARTS[i]) == 0) return CARTS[i];
    }
    return NULL;
}

int sigil_unit_identity(const char *platform, uint32_t features, const uint8_t *unit, size_t unit_len,
                        char out[33]) {
    if (!out || (!unit && unit_len)) return SIGIL_ERR_INVALID_ARG;
    out[0] = '\0';
    const char *slug = platform ? sigil_layout_platform(platform) : NULL;
    if (!slug || (strcmp(slug, "gb") != 0 && strcmp(slug, "gbc") != 0)) return SIGIL_ERR_UNSUPPORTED_FORMAT;
    return sigil_sync_identity_gb(features, unit, unit_len, out);
}

static bool n64_cart(const sigil_sync_request *req) {
    const char *cart = cart_platform(req);
    return cart && strcmp(cart, "n64") == 0;
}

static bool nds_cart(const sigil_sync_request *req) {
    const char *cart = cart_platform(req);
    return cart && strcmp(cart, "nds") == 0;
}

/* A Mega Drive, 32X, Master System or Game Gear cart. */
static bool sega_cart(const sigil_sync_request *req) {
    const char *cart = cart_platform(req);
    return cart && (strcmp(cart, "genesis") == 0 || strcmp(cart, "32x") == 0 || strcmp(cart, "sms") == 0 ||
                    strcmp(cart, "gamegear") == 0);
}

static bool gba_cart(const sigil_sync_request *req) {
    const char *cart = cart_platform(req);
    return cart && strcmp(cart, "gba") == 0;
}

static bool cdi_nvram(const sigil_sync_request *req) {
    const char *cart = cart_platform(req);
    return cart && strcmp(cart, "cdi") == 0;
}

/* Saves kept as plain files: a layout with profiles, a cartridge's, or the
 * folders on an Xbox drive image. */
static bool plain_files(const sigil_sync_request *req, const sigil_layout *layout) {
    return layout->profiles || layout->xbox_drive || cart_platform(req);
}

/* The kind for the request: saves kept as plain files need nothing from a
 * card format but the platform, and take no companions. */
static const sigil_sync_kind *kind_for(const sigil_sync_request *req, const sigil_layout *layout,
                                       sigil_sync_kind *files) {
    if (!plain_files(req, layout)) return sigil_sync_kind_for(req);
    memset(files, 0, sizeof(*files));
    files->platform = layout->profiles || layout->xbox_drive ? layout->platform : cart_platform(req);
    files->has_ids = true;
    return req->companion_count ? NULL : files;
}

/* SIGIL_ERR_INVALID_ARG, naming the option in `problem`, when a file the
 * row applies is named from an option the request doesn't send and the
 * emulator has no default for: sigil can't say which file it is. */
static int options_given(const sigil_sync_request *req, sigil_sync_result *r) {
    char key[64];
    if (!sigil_save_unset_option(&req->save, key)) return SIGIL_OK;
    snprintf(r->problem, sizeof(r->problem), "%s", key);
    return SIGIL_ERR_INVALID_ARG;
}

/* A unit a path built whole in r->data goes where x->unit_to says; a unit
 * the path already wrote (a layout with profiles, through a sink or for
 * hashes only) left data NULL and set unit_size itself. */
static int place_unit(const sigil_sync_ctx *x, sigil_sync_result *r) {
    if (!r->data) return SIGIL_OK;
    r->unit_size = r->len;
    if (x->unit_to == SYNC_UNIT_RESULT) return SIGIL_OK;
    int rc = SIGIL_OK;
    if (x->unit_to == SYNC_UNIT_SINK && x->sink->write_at(x->sink->ctx, 0, r->data, r->len) != 0) rc = SIGIL_ERR_IO;
    free(r->data);
    r->data = NULL;
    r->len = 0;
    return rc;
}

static int collect_unit(const sigil_sync_request *req, int unit_to, const sigil_unit_sink *sink,
                        sigil_sync_result **out) {
    if (!out) return SIGIL_ERR_INVALID_ARG;
    *out = NULL;
    if (!request_valid(req)) return SIGIL_ERR_INVALID_ARG;
    const sigil_layout *layout = sigil_layout_find(req->save.layout, req->save.platform);
    sigil_sync_kind files;
    const sigil_sync_kind *kind = kind_for(req, layout, &files);
    if (!kind) return plain_files(req, layout) ? SIGIL_ERR_INVALID_ARG : SIGIL_ERR_UNSUPPORTED_FORMAT;
    sigil_sync_ctx x;
    int rc = sigil_sync_ctx_open(&x, req, kind);
    x.unit_to = unit_to;
    x.sink = sink;
    x.streaming = unit_to != SYNC_UNIT_RESULT;
    sigil_sync_result *r = rc == SIGIL_OK ? new_result() : NULL;
    if (rc == SIGIL_OK && !r) rc = SIGIL_ERR_OOM;
    if (rc == SIGIL_OK) rc = options_given(req, r);
    if (rc == SIGIL_OK) rc = sigil_save_alternates(&req->save, &r->alternates, &r->alternate_count);
    if (rc == SIGIL_OK) {
        rc = layout->profiles ? sigil_sync_collect_profiles(&x, layout->profiles, r)
           : layout->xbox_drive ? sigil_sync_collect_xbox(&x, r)
           : n64_cart(req)    ? sigil_sync_collect_n64(&x, r)
           : nds_cart(req)    ? sigil_sync_collect_nds(&x, r)
           : sega_cart(req)   ? sigil_sync_collect_genesis(&x, r)
           : gba_cart(req)    ? sigil_sync_collect_gba(&x, r)
           : cdi_nvram(req)   ? sigil_sync_collect_cdi(&x, r)
           : cart_platform(req) ? sigil_sync_collect_gb(&x, r)
                              : collect_any(&x, r);
    }
    if (rc == SIGIL_OK) rc = place_unit(&x, r);
    if (rc == SIGIL_OK) rc = finish(&x, r, true);
    sigil_sync_ctx_close(&x);
    return hand_back(r, rc, out);
}

int sigil_collect(const sigil_sync_request *req, sigil_sync_result **out) {
    return collect_unit(req, SYNC_UNIT_RESULT, NULL, out);
}

int sigil_collect_to(const sigil_sync_request *req, const sigil_unit_sink *sink, sigil_sync_result **out) {
    if (sink && (sink->struct_version != SIGIL_UNIT_SINK_V1 || !sink->write_at)) {
        if (out) *out = NULL;
        return SIGIL_ERR_INVALID_ARG;
    }
    return collect_unit(req, sink ? SYNC_UNIT_SINK : SYNC_UNIT_NONE, sink, out);
}

/* ---- restore ------------------------------------------------------------------ */

bool sigil_sync_blocks_restore(const sigil_sync_ctx *x, const char *local, const char *incoming, const char *last,
                               bool *same) {
    *same = strcmp(local, incoming) == 0;
    bool changed = local[0] && strcmp(local, last ? last : "") != 0;
    bool unfinished = sigil_sync_state_get(&x->state, "unfinished", x->game) != NULL;
    return !*same && changed && !unfinished && !x->req->overwrite_local;
}

int sigil_sync_check_restore(const sigil_sync_ctx *x, const sigil_sync_saves *local, sigil_sync_result *r,
                             char local_identity[33], bool *already_there) {
    int rc = sigil_sync_identity_or_empty(local, local_identity);
    if (rc == SIGIL_OK && sigil_sync_blocks_restore(x, local_identity, r->identity_hash,
                                                    sigil_sync_state_get(&x->state, "synced", x->game), already_there)) {
        r->conflict = 1;
        rc = SIGIL_ERR_CONFLICT;
    }
    return rc;
}

static int restore_cards(sigil_sync_ctx *x, sigil_sync_saves *incoming, sigil_sync_result *r,
                         char local_identity[33]) {
    sigil_sync_cards cards;
    sigil_sync_saves local;
    char unused[SIGIL_SAVE_ENTRY_MAX];
    int rc = gather_cards(x, &cards, &local, unused, r);
    if (rc != SIGIL_OK) return rc;
    bool already_there = false;
    rc = sigil_sync_check_restore(x, &local, r, local_identity, &already_there);
    sigil_sync_saves_free(&local);
    bool seeding = sigil_sync_keep_seeds(incoming, sigil_sync_cards_hold_id, &cards);
    bool repairing = false;
    for (size_t c = 0; c < cards.count; c++) repairing = repairing || cards.files[c].changed;
    x->seeds = incoming;
    if (rc == SIGIL_OK && (!already_there || seeding || repairing)) rc = sigil_sync_place_on_cards(x, &cards, incoming, r);
    x->seeds = NULL;
    sigil_sync_cards_free(&cards);
    return rc;
}

/* Dolphin's GCI folder, for sigil_sync_keep_seeds. */
typedef struct {
    const sigil_sync_request *req;
    const char               *folder;
} gci_folder;

static bool folder_holds_id(const void *ctx, const char *owner_id) {
    const gci_folder *f = (const gci_folder *)ctx;
    return sigil_sync_folder_holds_id(f->req, f->folder, owner_id);
}

static int restore_folder(sigil_sync_ctx *x, const char *folder, sigil_sync_saves *incoming, sigil_sync_result *r,
                          char local_identity[33]) {
    sigil_sync_saves local;
    sigil_sync_paths stale;
    int rc = sigil_sync_folder_saves(x, folder, &local, &stale);
    if (rc != SIGIL_OK) return rc;
    bool already_there = false;
    rc = sigil_sync_check_restore(x, &local, r, local_identity, &already_there);
    gci_folder where = { x->req, folder };
    bool seeding = sigil_sync_keep_seeds(incoming, folder_holds_id, &where);
    if (rc == SIGIL_OK && (!already_there || seeding)) {
        rc = sigil_sync_place_in_folder(x, folder, &local, &stale, incoming, r);
    }
    sigil_sync_saves_free(&local);
    free(stale.paths);
    return rc;
}

static int restore_with_ids(sigil_sync_ctx *x, sigil_sync_saves *incoming, sigil_sync_result *r,
                            char local_identity[33]) {
    if (x->kind->save_files) {
        char folder[SIGIL_SAVE_PATH_MAX];
        int rc = sigil_sync_save_folder_of(x, folder);
        if (rc != SIGIL_OK) return rc;
        if (folder[0]) return restore_folder(x, folder, incoming, r, local_identity);
    }
    return restore_cards(x, incoming, r, local_identity);
}

#define MARKER_JSON_MAX 1024u
#define MARKER_MAGIC_LEN 8u
#define MARKER_TAIL (MARKER_MAGIC_LEN + 4u)
#define MARKER_MAX (MARKER_JSON_MAX + MARKER_TAIL)

/* The bytes of the hardcore marker that ends `tail`, the last `len` bytes of
 * a unit, or of the whole unit when shorter; 0 when it ends in none. A marker
 * is at most MARKER_MAX bytes, so the last MARKER_MAX bytes settle it. */
static size_t marker_bytes(const uint8_t *tail, size_t len) {
    static const uint8_t MAGIC[MARKER_MAGIC_LEN] = { 'A', 'R', 'G', 'O', 'S', 'Y', 0x01, 0x00 };
    static const char HARDCORE[] = "\"h\":true";
    if (len < MARKER_TAIL || memcmp(tail + len - MARKER_MAGIC_LEN, MAGIC, MARKER_MAGIC_LEN) != 0) return 0;
    uint32_t json = sigil_read_le32(tail + len - MARKER_TAIL);
    if (json > MARKER_JSON_MAX || json > len - MARKER_TAIL) return 0;
    const uint8_t *start = tail + len - MARKER_TAIL - json;
    bool hardcore = false;
    for (size_t i = 0; i + sizeof(HARDCORE) - 1 <= json && !hardcore; i++) {
        hardcore = memcmp(start + i, HARDCORE, sizeof(HARDCORE) - 1) == 0;
    }
    return hardcore ? MARKER_TAIL + json : 0;
}

size_t sigil_sync_unmarked_len(const uint8_t *unit, size_t len, bool *marked) {
    size_t window = len < MARKER_MAX ? len : MARKER_MAX;
    size_t marker = marker_bytes(unit + len - window, window);
    *marked = marker > 0;
    return len - marker;
}

int sigil_sync_unmarked_len_io(const sigil_io *unit, uint64_t len, uint64_t *out, bool *marked) {
    uint8_t tail[MARKER_MAX];
    size_t window = len < MARKER_MAX ? (size_t)len : MARKER_MAX;
    *out = len;
    *marked = false;
    if (sigil_io_read_exact(unit, len - window, tail, window) != SIGIL_OK) return SIGIL_ERR_IO;
    size_t marker = marker_bytes(tail, window);
    *marked = marker > 0;
    *out = len - marker;
    return SIGIL_OK;
}

/* Restore on a card or volume platform. */
static int restore_units(sigil_sync_ctx *x, const uint8_t *unit, size_t unit_len, sigil_sync_result *r,
                         char local_identity[33]) {
    const sigil_sync_kind *kind = x->kind;
    sigil_sync_saves incoming;
    sigil_sync_saves_init(&incoming, kind);
    size_t sizes[SIGIL_DEVICE_COUNT];
    int rc = sigil_sync_request_saves(x, unit, unit_len, &incoming, sizes, r);
    if (rc == SIGIL_OK) rc = sigil_sync_identity_of(&incoming, r->identity_hash);
    if (rc == SIGIL_OK) {
        r->shape = sigil_read_le32(unit) == 0x04034b50u ? SIGIL_SAVE_SHAPE_MULTI : SIGIL_SAVE_SHAPE_SINGLE;
        rc = kind->has_ids ? restore_with_ids(x, &incoming, r, local_identity)
                           : sigil_sync_restore_volumes(x, &incoming, sizes, r, local_identity);
    }
    sigil_sync_saves_free(&incoming);
    return rc;
}

/* All `len` bytes of `io`, malloc'd. */
static int read_whole(const sigil_io *io, uint64_t len, uint8_t **out) {
    *out = NULL;
    if (len >= SIZE_MAX) return SIGIL_ERR_UNSUPPORTED_FORMAT;
    uint8_t *buf = (uint8_t *)malloc(len ? (size_t)len : 1);
    if (!buf) return SIGIL_ERR_OOM;
    if (sigil_io_read_exact(io, 0, buf, (size_t)len) != SIGIL_OK) {
        free(buf);
        return SIGIL_ERR_IO;
    }
    *out = buf;
    return SIGIL_OK;
}

/* The unit's saves as the platform's restore takes them: a layout with
 * profiles reads them through `unit`, every other one from memory, `data`
 * when the caller gave the unit in memory, else `unit` read whole. */
static int restore_saves(sigil_sync_ctx *x, const sigil_layout *layout, const sigil_io *unit, uint64_t len,
                         const uint8_t *data, uint64_t saves_len, sigil_sync_result *r, char local_identity[33]) {
    const sigil_sync_request *req = x->req;
    if (layout->profiles) {
        sigil_range_view view;
        sigil_io saves;
        sigil_io_over_range(&saves, &view, unit, 0, saves_len);
        return sigil_sync_restore_profiles(x, layout->profiles, &saves, r, local_identity);
    }
    uint8_t *held = NULL;
    int rc = data ? SIGIL_OK : read_whole(unit, len, &held);
    const uint8_t *bytes = data ? data : held;
    size_t sl = (size_t)saves_len;
    if (rc == SIGIL_OK) {
        rc = layout->xbox_drive ? sigil_sync_restore_xbox(x, bytes, sl, r, local_identity)
           : n64_cart(req)    ? sigil_sync_restore_n64(x, bytes, sl, r, local_identity)
           : nds_cart(req)    ? sigil_sync_restore_nds(x, bytes, sl, r, local_identity)
           : sega_cart(req)   ? sigil_sync_restore_genesis(x, bytes, sl, r, local_identity)
           : gba_cart(req)    ? sigil_sync_restore_gba(x, bytes, sl, r, local_identity)
           : cdi_nvram(req)   ? sigil_sync_restore_cdi(x, bytes, sl, r, local_identity)
           : cart_platform(req) ? sigil_sync_restore_gb(x, bytes, sl, r, local_identity)
                              : restore_units(x, bytes, sl, r, local_identity);
    }
    free(held);
    return rc;
}

/* A restore that failed with SIGIL_ERR_IO names the file a callback failed
 * on, or else the one it wrote last, whose read-back failed. When it changed
 * files, the state records it as unfinished under the identity it would have
 * left. With a file named, the result carries the state to store. */
static int report_failed_write(sigil_sync_ctx *x, const sigil_sync_stage *stage, sigil_sync_result *r) {
    if (!r->problem[0]) {
        snprintf(r->problem, sizeof(r->problem), "%s", stage->failed[0] ? stage->failed : stage->last);
    }
    if (!r->problem[0]) return SIGIL_ERR_IO;
    int rc = stage->changed ? sigil_sync_state_put(&x->state, "unfinished", x->game, r->identity_hash) : SIGIL_OK;
    if (rc == SIGIL_OK) rc = sigil_sync_state_blob(&x->state, &r->state, &r->state_len);
    return rc == SIGIL_OK ? SIGIL_ERR_IO : rc;
}

/* Restore from the `len` bytes of `unit`; `data` holds the same bytes when
 * the caller gave the unit in memory, else NULL. */
static int restore_unit(const sigil_sync_request *req, const sigil_io *unit, uint64_t len, const uint8_t *data,
                        bool streaming, sigil_sync_result **out) {
    const sigil_layout *layout = sigil_layout_find(req->save.layout, req->save.platform);
    sigil_sync_kind files;
    const sigil_sync_kind *kind = kind_for(req, layout, &files);
    if (!kind) return plain_files(req, layout) ? SIGIL_ERR_INVALID_ARG : SIGIL_ERR_UNSUPPORTED_FORMAT;
    sigil_sync_stage stage;
    sigil_sync_stage_begin(&stage, req);
    sigil_sync_ctx x;
    int rc = sigil_sync_ctx_open(&x, &stage.req, kind);
    x.streaming = streaming;
    sigil_sync_result *r = rc == SIGIL_OK ? new_result() : NULL;
    if (rc == SIGIL_OK && !r) rc = SIGIL_ERR_OOM;
    if (rc == SIGIL_OK) rc = options_given(req, r);
    if (rc == SIGIL_OK) rc = sigil_save_alternates(&req->save, &r->alternates, &r->alternate_count);

    char local_identity[33] = "";
    bool marked = false;
    uint64_t saves_len = len;
    if (data) {
        saves_len = sigil_sync_unmarked_len(data, (size_t)len, &marked);
    } else {
        int marker_rc = sigil_sync_unmarked_len_io(unit, len, &saves_len, &marked);
        if (rc == SIGIL_OK) rc = marker_rc;
    }
    if (r) r->hardcore_marker = marked;
    /* RomM hashes the unit as it came, Argosy's hardcore marker included. */
    if (rc == SIGIL_OK) rc = sigil_content_hash_io(unit, r->content_hash);
    if (rc == SIGIL_OK) rc = restore_saves(&x, layout, unit, len, data, saves_len, r, local_identity);
    if (rc == SIGIL_OK) rc = sigil_sync_stage_commit(&stage);
    else sigil_sync_stage_abort(&stage);
    if (rc == SIGIL_OK) {
        char both[80];
        snprintf(both, sizeof(both), "%s\t%s", r->identity_hash, local_identity);
        rc = sigil_sync_state_put(&x.state, "restored", x.game, both);
    }
    if (rc == SIGIL_OK) rc = finish(&x, r, false);
    if (rc == SIGIL_OK) r->changed = 0;
    if (rc == SIGIL_ERR_IO && r) rc = report_failed_write(&x, &stage, r);
    sigil_sync_stage_free(&stage);
    sigil_sync_ctx_close(&x);
    return hand_back(r, rc, out);
}

int sigil_restore(const sigil_sync_request *req, const uint8_t *unit, size_t unit_len, sigil_sync_result **out) {
    if (!out) return SIGIL_ERR_INVALID_ARG;
    *out = NULL;
    if (!request_valid(req) || !req->write || !unit) return SIGIL_ERR_INVALID_ARG;
    sigil_mem_view view;
    sigil_io io;
    sigil_io_over_mem(&io, &view, unit, unit_len);
    return restore_unit(req, &io, unit_len, unit, false, out);
}

int sigil_restore_from(const sigil_sync_request *req, const sigil_io *unit, sigil_sync_result **out) {
    if (!out) return SIGIL_ERR_INVALID_ARG;
    *out = NULL;
    if (!request_valid(req) || !req->write || !unit || !unit->read || !unit->size) return SIGIL_ERR_INVALID_ARG;
    int64_t size = unit->size(unit->ctx);
    if (size < 0) return SIGIL_ERR_INVALID_ARG;
    return restore_unit(req, unit, (uint64_t)size, NULL, true, out);
}

void sigil_sync_result_free(sigil_sync_result *result) {
    if (!result) return;
    free(result->data);
    free(result->state);
    free(result->unowned);
    free(result->other_ids);
    free(result->profiles);
    free(result->alternates);
    free(result);
}
