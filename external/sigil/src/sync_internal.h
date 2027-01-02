// SPDX-License-Identifier: MPL-2.0
/* Shared by the sync sources: sync.c (collect and restore), sync_state.c,
 * the card kinds in sync_kind_*.c, sync_units.c, and the placement paths in
 * sync_cards.c, sync_folder_cards.c, sync_volumes.c, sync_gci_folder.c,
 * sync_profiles.c and sync_xbox.c. */
#ifndef SIGIL_SYNC_INTERNAL_H
#define SIGIL_SYNC_INTERNAL_H

#include "card_dreamcast.h"
#include "card_gamecube.h"
#include "card_ps1.h"
#include "card_ps2.h"
#include "card_segacd.h"
#include "save_profiles.h"
#include "rzip.h"
#include <stdio.h>
#include <stdlib.h>

#define SYNC_KEY_MAX        (4 * SIGIL_SAVE_PATH_MAX)
#define SYNC_MAX_CARD_FILES (8)
#define SYNC_MAX_SHARED     (8)
#define SYNC_MAX_UNIT_MEMBER (8u * 1024u * 1024u + 64u * 1024u)

/* ---- state (sync_state.c) ---------------------------------------------------- */

typedef struct {
    char  **lines;
    size_t  count;
    size_t  cap;
} sigil_sync_state;

int  sigil_sync_state_parse(sigil_sync_state *s, const uint8_t *blob, size_t len);
void sigil_sync_state_free(sigil_sync_state *s);
int  sigil_sync_state_blob(const sigil_sync_state *s, uint8_t **out, size_t *len);
/** The value of `tag` for `key`, or NULL. */
const char *sigil_sync_state_get(const sigil_sync_state *s, const char *tag, const char *key);
/** Sets `tag` for `key` to `value`; drops it when `value` is NULL. */
int sigil_sync_state_put(sigil_sync_state *s, const char *tag, const char *key, const char *value);
/** The game a save named `name` on volume `volume` belongs to, or NULL. */
const char *sigil_sync_owner_get(const sigil_sync_state *s, const char *volume, const char *name);
int sigil_sync_owner_put(sigil_sync_state *s, const char *volume, const char *name, const char *game);
/** The hash a save with no known owner had at the last collect, or NULL. */
const char *sigil_sync_unowned_get(const sigil_sync_state *s, const char *volume, const char *name);
int sigil_sync_unowned_put(sigil_sync_state *s, const char *volume, const char *name, const char *md5);
/** Forgets every save with no known owner on `volume`. */
int sigil_sync_unowned_clear(sigil_sync_state *s, const char *volume);
/** The state holds a synced or restored record of `game`, or with `areas`
 *  of one of its profile areas. Owner records don't count: another game's
 *  collect writes them for its companions. */
bool sigil_sync_state_has_game(const sigil_sync_state *s, const char *game, bool areas);
/** Files every synced and restored record of game `from` (with `areas`, of
 *  its profile areas too) under `to`, and gives `to` every save an owner
 *  record gives `from`. */
int sigil_sync_state_rekey(sigil_sync_state *s, const char *from, const char *to, bool areas);
/** `in` with '%', tab, CR and newline written as %XX, as state fields need. */
void sigil_sync_escape(const char *in, char *out, size_t cap);

/* ---- card kinds (sync_kind_*.c) ---------------------------------------------- */

/* What sync needs from a card or volume format. `card` and `save` are the
 * format's own types; sync only moves them between these calls. */
typedef struct {
    const char *platform;     /* the slug the state keys this platform's games under */
    bool        has_ids;      /* saves carry their game's id; else ownership comes from volumes */
    int         main_device;  /* the volume a unit may carry alone, unzipped; SIGIL_DEVICE_NONE on cards */
    /* Reads a card or volume holding `device` (SIGIL_DEVICE_NONE on card platforms). */
    int    (*load)(const sigil_io *io, int device, void **card, int *format);
    /* An empty card or volume for `device`: the size and stored form of `like`
     * when given (a VMU also keeps its layout), else `size` collapsed bytes
     * stored in `form`. A kind with one card size gives that card whatever
     * `size` says. */
    int    (*blank)(void **card, int *format, int device, size_t size, int form, const void *like);
    void   (*free_card)(void *card);
    size_t (*size)(const void *card);
    size_t (*unit_size)(int device, const void *source);
    int    (*list)(const void *card, int format, sigil_card_listing **out);
    int    (*extract)(const void *card, const sigil_card_entry *entry, void **save);
    void   (*free_save)(void *save);
    int    (*inject)(void *card, const void *save);
    /* The blocks inject takes for `save` on `card`, in the unit its listing
     * counts free_blocks in, a directory block it adds included. */
    uint32_t (*cost)(const void *card, const void *save);
    int    (*remove)(void *card, const sigil_card_entry *entry);
    int    (*verify)(const void *card, const void *save);
    int    (*image)(const void *card, uint8_t **out, size_t *len);
    int    (*identity)(const void *save, char out[33]);
    /* Optional. SIGIL_ERR_DAMAGED when the card as read is damaged in a way
     * writing it again repairs (a .vmp whose signature doesn't match). */
    int    (*check)(const void *card);
    /* Optional. The name a save is known by in units and the state, when the
     * card's name alone doesn't identify it (GameCube: game, maker, file). */
    void   (*save_key)(const void *save, char out[SIGIL_CARD_NAME_MAX]);
    /* Optional. The form a new card at `path` for this game is formatted in. */
    int    (*new_form)(const sigil_sync_request *req, const char *path);
    /* Optional. The bytes of a new card for this request, as blank takes
     * `size`; without it a new card is the kind's default size. */
    size_t (*new_size)(const sigil_sync_request *req);
    /* Optional. The extension of a unit that is a raw card: the unit takes it
     * when the game's card file is in another form (a .vmp), or its name has
     * no extension (a folder card named test/). */
    const char *raw_ext;
    /* Optional. Writes the files the emulator needs beside card file `path`
     * after restore wrote it, when they aren't there (POPS's PARAM.SFO). */
    int    (*beside)(const sigil_sync_request *req, const char *path, const void *card);
    /* The unit is the game's saves as files instead of a card: each travels
     * under file_name and reads back through file_to_save. */
    bool        save_files;
    void   (*file_name)(const void *save, char *out, size_t cap);
    int    (*file_to_save)(const uint8_t *data, size_t len, void **save);
    /* Optional. The save can't go beside this game's, as a companion. */
    bool   (*foreign)(const sigil_sync_request *req, const void *save);
    /* A shared card may be a PCSX2 folder card. */
    bool        folder_cards;
} sigil_sync_kind;

extern const sigil_sync_kind sigil_sync_ps1_kind;
extern const sigil_sync_kind sigil_sync_ps2_kind;
extern const sigil_sync_kind sigil_sync_saturn_kind;
extern const sigil_sync_kind sigil_sync_segacd_kind;
extern const sigil_sync_kind sigil_sync_vmu_kind;
extern const sigil_sync_kind sigil_sync_gamecube_kind;

/** The blocks, system blocks included, of the card Dolphin's MemoryCardSize
 * sets: 64 << n for 0 to 4, 2048 otherwise. Its raw card and its GCI folder
 * are both that size. */
uint32_t sigil_gc_card_blocks(const sigil_sync_request *req);

/** The kind for the request's platform, or NULL when sync doesn't cover it. */
const sigil_sync_kind *sigil_sync_kind_for(const sigil_sync_request *req);

/* A save as bytes: .mcs, .BUP, .scd, .dci, .gci. */
typedef struct {
    uint8_t *data;
    size_t   len;
} sigil_sync_blob;

/** Takes ownership of `data`; frees it and returns NULL when out of memory. */
sigil_sync_blob *sigil_sync_blob_new(uint8_t *data, size_t len);
void sigil_sync_blob_free(void *save);
/** Copies a fixed-size raw card image into a malloc'd buffer. */
int sigil_sync_copy_image(const uint8_t *card, size_t size, uint8_t **out, size_t *len);
size_t sigil_sync_no_size(const void *card);
size_t sigil_sync_no_unit_size(int device, const void *source);

/* ---- request and saves (sync_units.c) ---------------------------------------- */

/* Where collect puts the unit. */
enum {
    SYNC_UNIT_RESULT,   /* in the result's data, as sigil_collect returns it */
    SYNC_UNIT_SINK,     /* through the request's sink, as sigil_collect_to writes it */
    SYNC_UNIT_NONE      /* nowhere: a hash-only collect */
};

typedef struct {
    const sigil_sync_request *req;
    const sigil_sync_kind    *kind;
    char                      game[SYNC_KEY_MAX];              /* escaped state key of this game */
    char                    (*companion_keys)[SYNC_KEY_MAX];   /* escaped state key of each request companion */
    sigil_sync_state          state;
    const struct sigil_sync_saves *seeds;  /* restore on a card platform: the carried saves it writes */
    int                       unit_to;     /* collect: SYNC_UNIT_* */
    const sigil_unit_sink    *sink;        /* collect, SYNC_UNIT_SINK: the caller's sink */
    bool                      streaming;   /* the call came through sigil_collect_to or sigil_restore_from, so
                                              a layout with profiles holds no file whole and caps none */
} sigil_sync_ctx;

int  sigil_sync_ctx_open(sigil_sync_ctx *x, const sigil_sync_request *req, const sigil_sync_kind *kind);
void sigil_sync_ctx_close(sigil_sync_ctx *x);

bool sigil_sync_owned_by_game(const sigil_sync_request *req, const char *owner);
/** `owner` is one of a request companion's ids: collect carries its saves in the game's unit. */
bool sigil_sync_accepted(const sigil_sync_request *req, const char *owner);
/** The restore writes the carried saves of `owner`: x->seeds holds one. */
bool sigil_sync_seeds(const sigil_sync_ctx *x, const char *owner);
bool sigil_sync_claimed(const sigil_sync_request *req, const char *name);
/** `path` is in the request's listing. */
bool sigil_sync_listed(const sigil_sync_request *req, const char *path);
/**
 * Reads all of `path` through the request's open callback, up to `cap` bytes.
 * SIGIL_ERR_NOT_FOUND when it won't open and isn't listed; SIGIL_ERR_IO when
 * it is listed and won't open, since a file the listing shows is there.
 */
int sigil_sync_read_file(const sigil_sync_request *req, const char *path, size_t cap, uint8_t **out, size_t *len);
/** `path` holds exactly `len` bytes of `data`. */
bool sigil_sync_file_holds(const sigil_sync_request *req, const char *path, const uint8_t *data, size_t len);
/** `path` lies under the save root: relative, with no ".." segment. */
bool sigil_sync_path_inside(const char *path);
/** Writes `path` through the request and reads it back; SIGIL_ERR_IO when
 *  either fails or `path` would leave the save root. */
int sigil_sync_put(const sigil_sync_request *req, const char *path, const uint8_t *data, size_t len);
/**
 * Writes `src`, `len` bytes whose MD5 is `md5`, to `path`: through the
 * request's write_from, else through `write` with `src` read whole, up to
 * `cap` bytes. Then reads `path` back in chunks. SIGIL_ERR_IO when a write
 * fails, `path` would leave the save root, or it doesn't hold `len` bytes
 * with that MD5.
 */
int sigil_sync_put_from(const sigil_sync_request *req, const char *path, const sigil_io *src, uint64_t len,
                        const char md5[33], uint64_t cap);
/** Removes `path` through the request; SIGIL_ERR_IO when that fails or
 *  `path` would leave the save root. */
int sigil_sync_drop(const sigil_sync_request *req, const char *path);
/** Makes folder `path`, with no trailing '/', through the request's make_dir;
 *  SIGIL_ERR_IO when that fails or `path` would leave the save root. */
int sigil_sync_make_dir(const sigil_sync_request *req, const char *path);
/**
 * The name the unit was stored under, with RomM's version tags taken out of
 * it, so it ends as the name the unit was uploaded under. False, `out`
 * empty, when the request gives none.
 */
bool sigil_sync_unit_name(const sigil_sync_request *req, char out[SIGIL_SAVE_ENTRY_MAX]);
/**
 * The length of `unit` without the hardcore marker Argosy appended to
 * uploads before it used sigil ({"h":true,...}, the JSON's length as a
 * little-endian u32, "ARGOSY" 01 00); `len` when it has none. `*marked` is
 * true when it had one.
 */
size_t sigil_sync_unmarked_len(const uint8_t *unit, size_t len, bool *marked);
/** As sigil_sync_unmarked_len for the `len` bytes of `unit`, reading only its
 *  last bytes into `*out`; SIGIL_ERR_IO when they won't read. */
int sigil_sync_unmarked_len_io(const sigil_io *unit, uint64_t len, uint64_t *out, bool *marked);

/* ---- staging a restore's writes (sync_stage.c) ---------------------------------- */

/** `path`'s last segment is a temporary file sigil writes: `.sigil-<...>.tmp`. */
bool sigil_sync_temp_name(const char *path);

typedef enum { SIGIL_STAGE_WRITE, SIGIL_STAGE_REMOVE, SIGIL_STAGE_MAKE_DIR } sigil_sync_stage_kind;

typedef struct {
    sigil_sync_stage_kind kind;
    char path[SIGIL_SAVE_PATH_MAX];
    char staged[SIGIL_SAVE_PATH_MAX];     /* a write's temporary file */
} sigil_sync_stage_op;

/*
 * A restore's writes, removals and new folders. With the caller's rename
 * callback they are staged: each write goes to a temporary file beside its
 * target and reads back from there, each removal and folder waits, and commit
 * renames, removes and makes folders in the order the restore asked. Without
 * it they go through as they come.
 */
typedef struct {
    const sigil_sync_request *caller;
    sigil_sync_request        req;       /* the request the restore runs with */
    bool                      staging;
    sigil_sync_stage_op      *ops;
    size_t                    count;
    size_t                    cap;
    unsigned                  next_name;
    size_t                    changed;   /* files changed on disk */
    char                      failed[SIGIL_SAVE_PATH_MAX];  /* the file a callback failed on */
    char                      last[SIGIL_SAVE_PATH_MAX];    /* the file written last */
} sigil_sync_stage;

/** Fills s->req from `caller`, its callbacks routed through `s`. */
void sigil_sync_stage_begin(sigil_sync_stage *s, const sigil_sync_request *caller);
/** Renames, removes and makes what was staged; SIGIL_ERR_IO, s->failed naming the
 *  file, when one fails, having removed the temporary files left. */
int  sigil_sync_stage_commit(sigil_sync_stage *s);
/** Removes the temporary files of a restore that won't commit. */
void sigil_sync_stage_abort(sigil_sync_stage *s);
void sigil_sync_stage_free(sigil_sync_stage *s);

/* ---- a cartridge's save file (sync_cart.c) ------------------------------------ */

/* The game's save file the layout row names, there or expected. */
typedef struct {
    char path[SIGIL_SAVE_PATH_MAX];   /* "" when the row names none */
    bool present;
} sigil_sync_cart_file;

/** The row's primary file for the game: the first one there, else the first expected. */
int sigil_sync_cart_file_of(const sigil_sync_request *req, sigil_sync_cart_file *f);
/**
 * All of `f`'s bytes, up to `cap`. `*data` is NULL when `f` isn't there or is
 * empty, since an empty file holds no save; SIGIL_ERR_IO when it is there
 * and won't open.
 */
int sigil_sync_cart_read(const sigil_sync_request *req, const sigil_sync_cart_file *f, size_t cap, uint8_t **data,
                         size_t *len);
/**
 * Whether the `len` bytes of a save chip are all 0xFF, as emulators fill RAM
 * no game has written: such a chip holds no save, so collect gives no unit
 * for it and it never blocks a restore. False for no bytes at all.
 */
bool sigil_sync_cart_erased(const uint8_t *chip, size_t len);
/** Writes the unit's name `{stem}{ext}` to `out`, the stem the content path's. */
void sigil_sync_cart_name(const sigil_sync_request *req, const char *ext, char *out, size_t cap);
/** Takes one member of a zipped unit into the converter's save; SIGIL_OK, or the refusal. */
typedef int (*sigil_sync_cart_take_fn)(void *ctx, const sigil_zip_member *m);
/**
 * The members of a zipped unit, each up to `max_member` bytes, handed to
 * `take` in the zip's order. Stops at the first refusal and names that
 * member in r->problem. r->shape is the caller's.
 */
int sigil_sync_cart_read_zip(const uint8_t *unit, size_t len, size_t max_member, sigil_sync_cart_take_fn take,
                             void *ctx, sigil_sync_result *r);

/* ---- N64 cartridges (sync_n64.c) ---------------------------------------------- */

/**
 * Collect on N64: the neutral zip of the regions the game uses, or the one
 * region's file when it uses one, from whichever emulator's files hold them.
 */
int sigil_sync_collect_n64(sigil_sync_ctx *x, sigil_sync_result *r);
/**
 * Restore on N64: a neutral zip, a zip of an emulator's files, or one file
 * whose bytes say its kind (the request's unit_name only places a lone pak
 * and picks SRAM's and flash's byte order), written as the request's
 * emulator keeps it.
 */
int sigil_sync_restore_n64(sigil_sync_ctx *x, const uint8_t *unit, size_t len, sigil_sync_result *r,
                           char local_identity[33]);

/* ---- Game Boy and Game Boy Color cartridges (sync_gb.c) ------------------------ */

/** Collect on GB/GBC: the cart RAM, zipped with the neutral clock on a cart with one. */
int sigil_sync_collect_gb(sigil_sync_ctx *x, sigil_sync_result *r);
/**
 * Restore on GB/GBC: the neutral unit, a raw .srm or .sav with its clock
 * footer, or a zip of an emulator's .srm and .rtc, written as the request's
 * core keeps them.
 */
int sigil_sync_restore_gb(sigil_sync_ctx *x, const uint8_t *unit, size_t len, sigil_sync_result *r,
                          char local_identity[33]);
/** The identity collect and restore give a GB/GBC unit, for a cart with the SIGIL_FEATURE_* bits `features`. */
int sigil_sync_identity_gb(uint32_t features, const uint8_t *unit, size_t len, char out[33]);

/* ---- Xbox 360 content headers (sync_xbox360.c) -------------------------------- */

/** The sigil_header_form `h` is in, read from its content; SIGIL_HEADER_NONE for one neither Xenia reads. */
int  sigil_x360_header_form(const uint8_t *h, size_t len);
/**
 * `h` as a folder of `form` keeps it, malloc'd into `*out`: built the way that
 * emulator builds it from the other form, else as it is. `package` is the save
 * folder's name; `profile`, the XUID of the account folder it goes in, or NULL
 * for a device folder. A header in neither form is copied as it is.
 */
int  sigil_x360_header_to(int form, const uint8_t *h, size_t len, const char *package, const char *profile,
                          uint8_t **out, size_t *out_len);
/** The MD5 over what both forms carry; false for a header in neither form. */
bool sigil_x360_header_md5(const uint8_t *h, size_t len, const char *package, char md5[33]);
/** The XUID the header names as the one it was made under, or "". */
void sigil_x360_header_maker(const uint8_t *h, size_t len, char out[SIGIL_PROFILE_ID_MAX]);

/* ---- Nintendo DS cartridges (sync_nds.c) -------------------------------------- */

/** Collect on DS: the save chip's raw bytes, from a raw file or a DeSmuME .dsv. */
int sigil_sync_collect_nds(sigil_sync_ctx *x, sigil_sync_result *r);
/**
 * Restore on DS: the raw save, or a .dsv with DeSmuME's footer as clients
 * uploaded it before sigil, written as the request's emulator keeps it.
 */
int sigil_sync_restore_nds(sigil_sync_ctx *x, const uint8_t *unit, size_t len, sigil_sync_result *r,
                           char local_identity[33]);
/* ---- Mega Drive, 32X, Master System and Game Gear cartridges (sync_genesis.c) -- */

/** Collect on the Sega carts: the save RAM as the emulator's file holds it. */
int sigil_sync_collect_genesis(sigil_sync_ctx *x, sigil_sync_result *r);
/**
 * Restore on the Sega carts: the save RAM from any core's file, or a zip of it
 * as save.sram, written in the form of the request's core (Genesis Plus GX's
 * without trailing 0xFF, PicoDrive's padded with 0xFF to its size where
 * sigil knows it).
 */
int sigil_sync_restore_genesis(sigil_sync_ctx *x, const uint8_t *unit, size_t len, sigil_sync_result *r,
                               char local_identity[33]);

/* ---- Game Boy Advance cartridges (sync_gba.c) --------------------------------- */

/** Collect on GBA: the save chip's bytes at the chip's size, from any emulator's file. */
int sigil_sync_collect_gba(sigil_sync_ctx *x, sigil_sync_result *r);
/**
 * Restore on GBA: sigil's unit, or any emulator's file as clients uploaded
 * it before sigil, written in the form the request's emulator keeps.
 */
int sigil_sync_restore_gba(sigil_sync_ctx *x, const uint8_t *unit, size_t len, sigil_sync_result *r,
                           char local_identity[33]);

/* ---- the Philips CD-i's NVRAM (sync_cdi.c) ------------------------------------ */

/** Collect on CD-i: the player's 8 KiB NVRAM, from OpenCDi's or SAME CDi's file. */
int sigil_sync_collect_cdi(sigil_sync_ctx *x, sigil_sync_result *r);
/**
 * Restore on CD-i: the raw NVRAM, or SAME CDi's NVRAM folder zipped as
 * clients uploaded it before sigil, written to the request's emulator's file.
 */
int sigil_sync_restore_cdi(sigil_sync_ctx *x, const uint8_t *unit, size_t len, sigil_sync_result *r,
                           char local_identity[33]);

/* ---- the original Xbox's hard drive (sync_xbox.c) ------------------------------ */

/** Collect on Xbox: a zip of the game's UDATA and TDATA folders off the drive image's E:. */
int sigil_sync_collect_xbox(sigil_sync_ctx *x, sigil_sync_result *r);
/**
 * Restore on Xbox: the unit's files replace the game's two folders on the
 * drive image, which is written back and read back: only the parts that
 * changed when the request can write part of a file, else the whole file.
 * SIGIL_ERR_NO_TARGET, naming the drive, when the save root holds none.
 */
int sigil_sync_restore_xbox(sigil_sync_ctx *x, const uint8_t *unit, size_t len, sigil_sync_result *r,
                            char local_identity[33]);

/* Whose a save is. A carried save is another game's that the game's unit
 * holds beside the game's own: a companion's on collect, any id but the
 * game's on restore. */
enum { SYNC_OWN_GAME, SYNC_OWN_OTHER, SYNC_OWN_NONE, SYNC_OWN_CARRIED };

/* Whose saves a unit or card read takes. On a volume platform every save is
 * taken as the game's, and the caller works out a local volume's owners. */
enum {
    SYNC_WHO_GAME,    /* the game's alone */
    SYNC_WHO_LOCAL,   /* a local card: the game's, and each companion's as carried */
    SYNC_WHO_UNIT     /* a unit: the game's, and every other id's as carried */
};

typedef struct {
    char   name[SIGIL_CARD_NAME_MAX];
    int    device;
    void  *save;
    size_t card;                           /* index into the card or volume set it came from, or goes to */
    int    owner;
    char   owner_id[SIGIL_CARD_OWNER_MAX]; /* the id the save carries, on a card platform */
    char   other[SYNC_KEY_MAX];            /* the owning game's key when owner is SYNC_OWN_OTHER */
    char   path[SIGIL_SAVE_PATH_MAX];      /* the file a save in a save folder came from */
} sigil_sync_save;

typedef struct sigil_sync_saves {
    const sigil_sync_kind *kind;
    sigil_sync_save       *items;
    size_t                 count;
    size_t                 cap;
} sigil_sync_saves;

void sigil_sync_saves_init(sigil_sync_saves *l, const sigil_sync_kind *kind);
void sigil_sync_saves_free(sigil_sync_saves *l);
bool sigil_sync_saves_has(const sigil_sync_saves *l, const char *name, int device);
/** A zeroed slot at the end of `l`; count it with l->count++ once filled. NULL when out of memory. */
sigil_sync_save *sigil_sync_saves_push(sigil_sync_saves *l);
/** The owner `who` gives a save carrying `owner_id` on a card platform, or -1 when `who` doesn't take it. */
int sigil_sync_owner_for(const sigil_sync_request *req, int who, const char *owner_id);
/**
 * Leaves out of `incoming` each carried save whose id `present` finds where the restore writes, so a
 * carried save is written only where no save carries its id. True when any carried save is left.
 */
bool sigil_sync_keep_seeds(sigil_sync_saves *incoming, bool (*present)(const void *ctx, const char *owner_id),
                           const void *ctx);
size_t sigil_sync_count_where(const sigil_sync_saves *l, int owner, size_t card);

/**
 * The hash over each save's name and data, so timestamps and block placement
 * don't read as a new save. Only saves whose owner is `owner` (all when
 * negative) count; with `other`, only those of that game; `device` limits it
 * to one device when not negative; `card` to one card when not SIZE_MAX.
 */
int sigil_sync_identity_where(const sigil_sync_saves *l, int owner, const char *other, int device, size_t card,
                              char out[33]);
/** The hash over the game's own saves, carried ones left out. */
int sigil_sync_identity_of(const sigil_sync_saves *l, char out[33]);
/** As sigil_sync_identity_of, or "" when the game has none. */
int sigil_sync_identity_or_empty(const sigil_sync_saves *l, char out[33]);
/** RomM's hash of a zip unit: sigil_named_hash over each member's name and the MD5 of its bytes. */
int sigil_sync_members_hash(const sigil_zip_member *members, size_t n, char out[33]);
/** RomM's identity of a zip unit of `members`, none of them a clock: sigil_identity_hash over them. */
int sigil_sync_members_identity(const sigil_zip_member *members, size_t n, char out[33]);

/** The name each device's volume travels under in a unit; "" for none. */
const char *sigil_sync_device_name(int device);
int sigil_sync_load_bytes(const sigil_sync_kind *kind, const uint8_t *data, size_t len, int device, void **card,
                          int *format);

/** Adds the saves on `card` that `who` (SYNC_WHO_*) takes to `out`, each noted with `device` and card `index`. */
int sigil_sync_add_card_saves(const sigil_sync_ctx *x, const void *card, int format, int device, size_t index,
                              int who, sigil_sync_saves *out);

typedef struct {
    const void *source[SIGIL_DEVICE_COUNT];   /* the card each device's saves came from, by sigil_device */
} sigil_sync_sources;

/**
 * The game's unit: its saves in `saves` and the carried ones beside them. *out is NULL when the game has
 * none, whatever is carried.
 */
int sigil_sync_build_unit(const sigil_sync_saves *saves, const sigil_sync_sources *src, const char *stem,
                          uint8_t **out, size_t *len, int *shape, char artifact[SIGIL_SAVE_ENTRY_MAX],
                          char content[33]);
/**
 * The unit's saves into `out`, the game's and the carried ones; `sizes` gets each device's volume size.
 * SIGIL_ERR_NOT_FOUND when it holds none of the game's; SIGIL_ERR_REGION, naming the save in r->problem,
 * for a carried save the game can't read.
 */
int sigil_sync_request_saves(const sigil_sync_ctx *x, const uint8_t *unit, size_t len, sigil_sync_saves *out,
                             size_t sizes[SIGIL_DEVICE_COUNT], sigil_sync_result *r);

/** Names the save that didn't fit on `card` in r->problem and the blocks it lacked in r->blocks_short. */
void sigil_sync_note_overflow(const sigil_sync_ctx *x, const void *card, int format, const sigil_sync_save *o,
                              sigil_sync_result *r);
/** Writes `card` to `path`, reads it back and verifies every save in `placed` on card `index`. */
int sigil_sync_write_and_verify(const sigil_sync_ctx *x, const char *path, int device, const void *card,
                                const sigil_sync_saves *placed, size_t index);

typedef struct {
    char (*paths)[SIGIL_SAVE_PATH_MAX];
    size_t count;
} sigil_sync_paths;

/* ---- card files (sync_cards.c, sync_folder_cards.c) -------------------------- */

typedef struct {
    char  path[SIGIL_SAVE_PATH_MAX];
    void *card;
    int   format;
    bool  primary;
    bool  changed;
    bool  folder;   /* a PCSX2 folder card: `path` is its directory */
} sigil_sync_card_file;

typedef struct {
    const sigil_sync_kind    *kind;
    const sigil_sync_request *req;
    sigil_sync_card_file      files[SYNC_MAX_CARD_FILES];
    size_t                 count;
    char                   primary_path[SIGIL_SAVE_PATH_MAX];   /* where the game's own card goes */
    bool                   own_card;                            /* primary_path is a layout member row's card,
                                                                   not a shared one */
    char                   problem[SIGIL_SAVE_PATH_MAX];        /* the damaged file, with SIGIL_ERR_DAMAGED */
} sigil_sync_cards;

void sigil_sync_cards_free(sigil_sync_cards *s);
/** The game's card files and the shared ones beside them; `artifact` gets the unit's name. */
int sigil_sync_gather_cards(const sigil_sync_ctx *x, sigil_sync_cards *s, char artifact[SIGIL_SAVE_ENTRY_MAX]);
/** The game's and its companions' saves across the cards, the first card holding a name winning.
 * SIGIL_ERR_DAMAGED, naming the card in s->problem, when one of those saves is corrupt there. */
int sigil_sync_gather_card_saves(const sigil_sync_ctx *x, sigil_sync_cards *s, sigil_sync_saves *out);
/** A save on one of the cards carries `owner_id`; `cards` is a sigil_sync_cards. */
bool sigil_sync_cards_hold_id(const void *cards, const char *owner_id);
/** The ids on the game's own card that are neither the game's nor a companion's, each with its save count. */
int sigil_sync_other_ids(const sigil_sync_ctx *x, const sigil_sync_cards *cards, sigil_sync_result *r);
int sigil_sync_place_on_cards(const sigil_sync_ctx *x, sigil_sync_cards *cards, sigil_sync_saves *incoming,
                              sigil_sync_result *r);

/** The listing holds files under `dir`/: it is a PCSX2 folder card. */
bool sigil_sync_is_folder_card(const sigil_sync_request *req, const char *dir);
/**
 * Loads folder card `dir` into the next slot of `s` as a card holding the save folders the game sees.
 * SIGIL_ERR_DAMAGED, naming the index in s->problem, for a folder whose _pcsx2_index doesn't parse
 * unless the request says to repair; with repair, that folder is packed without its index.
 */
int sigil_sync_load_folder_card(const sigil_sync_ctx *x, const char *dir, sigil_sync_cards *s);
/** The listing holds a save folder carrying `owner_id` on folder card `dir`, shown to the game or not. */
bool sigil_sync_folder_card_holds_id(const sigil_sync_request *req, const char *dir, const char *owner_id);
/**
 * Checks a restore to folder card `f` can run: `removes` gets the files it would remove, and
 * SIGIL_ERR_DAMAGED, naming the superblock in r->problem, when the card holds saves behind an
 * unusable superblock and the request doesn't say to repair.
 */
int sigil_sync_check_folder_card(const sigil_sync_ctx *x, const sigil_sync_card_file *f, size_t *removes,
                                 sigil_sync_result *r);
/** Writes folder card `f`: its superblock when needed, the folders the restore rewrites, and removals. */
int sigil_sync_write_folder_card(const sigil_sync_ctx *x, const sigil_sync_card_file *f);
/**
 * A card holding the save folders of a zip of them, as a client uploaded them before it used sigil's
 * units: members <folder>/<path>, or <card>.ps2/<folder>/<path>. SIGIL_ERR_UNSUPPORTED_FORMAT when a
 * folder doesn't pack.
 */
int sigil_sync_folder_zip_card(const sigil_sync_ctx *x, const sigil_zip_member *members, size_t count, void **card,
                               int *format);

/* ---- volumes (sync_volumes.c) ------------------------------------------------- */

/** Collect on a volume platform: the unit, the unclaimed saves' names and the owners learned. */
int sigil_sync_collect_volumes(sigil_sync_ctx *x, sigil_sync_result *r);
int sigil_sync_restore_volumes(sigil_sync_ctx *x, sigil_sync_saves *incoming, const size_t sizes[SIGIL_DEVICE_COUNT],
                               sigil_sync_result *r, char local_identity[33]);

/* ---- Dolphin's GCI folder (sync_gci_folder.c) --------------------------------- */

/** The save folder the layout row gives the game; "" when it keeps a card. */
int sigil_sync_save_folder_of(const sigil_sync_ctx *x, char folder[SIGIL_SAVE_PATH_MAX]);
/** The game's and companions' saves in `folder`; a second file with an identity already seen goes in `stale`. */
int sigil_sync_folder_saves(const sigil_sync_ctx *x, const char *folder, sigil_sync_saves *out,
                            sigil_sync_paths *stale);
/** A file in GCI folder `folder` carries `owner_id`; `folder` is the folder's path. */
bool sigil_sync_folder_holds_id(const sigil_sync_request *req, const char *folder, const char *owner_id);
/** Writes the incoming saves into `folder` and removes the game's files they replace. SIGIL_ERR_NO_SPACE,
 * writing nothing, when Dolphin wouldn't load one of them; r->problem and r->blocks_short say which. */
int sigil_sync_place_in_folder(const sigil_sync_ctx *x, const char *folder, const sigil_sync_saves *local,
                               const sigil_sync_paths *stale, const sigil_sync_saves *incoming, sigil_sync_result *r);

/* ---- folders per user profile (sync_profiles.c) ------------------------------- */

/**
 * Collect on a layout with profiles: the zip of the game's save folders, without the profile's id, written
 * file by file where x->unit_to says, and r->unit_size.
 */
int sigil_sync_collect_profiles(sigil_sync_ctx *x, const sigil_layout_profiles *row, sigil_sync_result *r);
/**
 * Restore on a layout with profiles from `unit`, the unit's saves with any hardcore marker left out, read
 * member by member: each area the unit carries replaces the game's files in that area, the account area
 * under the chosen profile. `local_identity` gets the identity of the files it found.
 */
int sigil_sync_restore_profiles(sigil_sync_ctx *x, const sigil_layout_profiles *row, const sigil_io *unit,
                                sigil_sync_result *r, char local_identity[33]);

/* ---- collect and restore (sync.c) --------------------------------------------- */

/**
 * Saves on disk that changed since the last sync (`last`) stop a restore
 * that would replace them, unless the user chose to overwrite them. `same`
 * is true when they already are what the restore brings.
 */
bool sigil_sync_blocks_restore(const sigil_sync_ctx *x, const char *local, const char *incoming, const char *last,
                               bool *same);

/** The unit from the game's saves and the carried ones, and its hashes, the identity over the game's alone. */
int sigil_sync_finish_collect(sigil_sync_ctx *x, const sigil_sync_saves *saves, const sigil_sync_sources *src,
                              sigil_sync_result *r);
/**
 * The conflict rule for the game's saves; carried saves never conflict.
 * `local_identity` gets the game's local identity; `already_there` is true
 * when the game's saves already are what the restore brings.
 */
int sigil_sync_check_restore(const sigil_sync_ctx *x, const sigil_sync_saves *local, sigil_sync_result *r,
                             char local_identity[33], bool *already_there);

#endif
