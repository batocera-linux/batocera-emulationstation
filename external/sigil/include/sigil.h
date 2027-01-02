// SPDX-License-Identifier: MPL-2.0
#ifndef SIGIL_H
#define SIGIL_H

#include <stddef.h>
#include <stdint.h>

/* SIGIL_EXPORTS is defined when building the shared library itself;
 * consumers of the DLL define SIGIL_SHARED (CMake propagates it). Static
 * builds need neither and the macro is empty. */
#ifndef SIGIL_API
#if defined(_WIN32)
#if defined(SIGIL_EXPORTS)
#define SIGIL_API __declspec(dllexport)
#elif defined(SIGIL_SHARED)
#define SIGIL_API __declspec(dllimport)
#else
#define SIGIL_API
#endif
#elif defined(SIGIL_EXPORTS)
#define SIGIL_API __attribute__((visibility("default")))
#else
#define SIGIL_API
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define SIGIL_RESULT_V1   1u
#define SIGIL_RESULT_V2   2u
#define SIGIL_RESULT_V3   3u
#define SIGIL_RESULT_V4   4u
#define SIGIL_SAVE_REQUEST_V1 1u
#define SIGIL_SAVE_UNIT_V1    1u
#define SIGIL_CARD_LISTING_V1 1u
/* The only struct_version values the sync calls accept for
 * sigil_sync_request and sigil_sync_result. Sync calls refuse any other
 * struct_version with SIGIL_ERR_INVALID_ARG. */
#define SIGIL_SYNC_REQUEST_V5 5u
#define SIGIL_SYNC_RESULT_V4  4u
#define SIGIL_UNIT_SINK_V1    1u
#define SIGIL_SUPPORT_V1  1u
#define SIGIL_OPTIONS_V1  1u

#define SIGIL_OK                       0
#define SIGIL_ERR_INVALID_ARG         -1
#define SIGIL_ERR_IO                  -2
#define SIGIL_ERR_UNKNOWN_PLATFORM    -3
#define SIGIL_ERR_UNSUPPORTED_FORMAT  -4
#define SIGIL_ERR_NOT_FOUND           -5
#define SIGIL_ERR_NEEDS_KEY           -6
#define SIGIL_ERR_CRYPTO              -7
#define SIGIL_ERR_OOM                 -8
#define SIGIL_ERR_CONFLICT            -9   /* the saves on disk changed since the last sync */
#define SIGIL_ERR_EXISTS              -10  /* a save with that name is already there */
#define SIGIL_ERR_NO_SPACE            -11  /* the card or volume has too few free blocks or slots */
#define SIGIL_ERR_UNCOLLECTED         -12  /* a shared volume changed since the last collect or restore saw it */
#define SIGIL_ERR_DAMAGED             -13  /* a file the saves are in is damaged. The request's `repair` rebuilds
                                                 a damaged structure sigil can rebuild (a .vmp signature, a PCSX2
                                                 index); a file that isn't a card sigil can read, or one holding a
                                                 corrupt save that may be the game's or a companion's, stays
                                                 refused, since reading on would take that save as deleted.
                                                 sigil_card_repair fixes such a card where its records prove
                                                 the fix */
#define SIGIL_ERR_REGION              -14  /* a save belongs to another region than the game, which can't read it */
#define SIGIL_ERR_NO_TARGET           -15  /* the unit holds a volume or member with no file to go in: the
                                                 emulator's settings keep none, no profile is there for an
                                                 account save, or its folder lies outside the save root;
                                                 `problem` names it */
#define SIGIL_ERR_AMBIGUOUS           -16  /* more than one file could be the card the emulator uses and the
                                                 options don't say which, more than one profile could take
                                                 the saves and none is picked, more than one emulator
                                                 folder sits under the save root, or the options make one
                                                 file two of the game's volumes; `problem` names them, one
                                                 per line */
#define SIGIL_ERR_KEYS_INCOMPATIBLE   -17  /* the keys given don't open this content: the key file lacks the key
                                                 for its key generation, or its header key is wrong. Without
                                                 prod.keys a Switch NSP or XCI gives only the game its tickets
                                                 name (SIGIL_ERR_NEEDS_KEY when they name none) */

/* SIGIL_FLAG_FILENAME_FALLBACK: when the binary parser fails, scan the
 * filename for community naming patterns ([ULUS10064] etc.). Only the named
 * platform's pattern is read, whether the caller or the file's extension
 * named it, and the result keeps that platform; a platform with no pattern
 * gets no id. Every pattern is tried only when nothing names the platform.
 * On by default when sigil_options is NULL.
 *
 * SIGIL_FLAG_3DS_ALLOW_HOMEBREW: disable the "0004" retail-only filter for
 * 3DS extractions, accepting CIA / homebrew title IDs. Off by default. */
#define SIGIL_FLAG_FILENAME_FALLBACK   (1u << 0)
#define SIGIL_FLAG_3DS_ALLOW_HOMEBREW  (1u << 1)

typedef enum {
    SIGIL_PLATFORM_AUTO = 0,
    SIGIL_PLATFORM_PSP,
    SIGIL_PLATFORM_PSX,
    SIGIL_PLATFORM_PS2,
    SIGIL_PLATFORM_PSVITA,
    SIGIL_PLATFORM_SWITCH,
    SIGIL_PLATFORM_3DS,
    SIGIL_PLATFORM_WII,
    SIGIL_PLATFORM_WIIU,
    SIGIL_PLATFORM_GAMECUBE,
    SIGIL_PLATFORM_PS3,
    SIGIL_PLATFORM_XBOX360,
    SIGIL_PLATFORM_DREAMCAST,
    SIGIL_PLATFORM_XBOX,
    /* Cartridge platforms whose saves key on the content file's stem rather
     * than an id inside the ROM. Extraction reads the cart header only for
     * SIGIL_FEATURE_* facts; title_id and save_id stay empty. */
    SIGIL_PLATFORM_GB,
    SIGIL_PLATFORM_GBC,
    SIGIL_PLATFORM_SNES,
    /* title_id and raw_serial are the cart header's game code (NSME), empty
     * on a cart without one. N64 emulators name saves after the content
     * file, not the code. */
    SIGIL_PLATFORM_N64,
    /* Like GB: saves key on the content file's stem, and extraction reads
     * the ROM only for SIGIL_FEATURE_* facts. */
    SIGIL_PLATFORM_GBA,
    /* title_id and raw_serial are the disc header's product number. Saturn
     * and Sega CD emulators name saves after the content file; the save-name
     * table reads the id to give a shared volume's saves their game. */
    SIGIL_PLATFORM_SATURN,
    /* raw_serial is the disc header's type and product field as it is
     * spelled (`GM G-6005  -00`); title_id is that product field without
     * its spaces (`G-6005-00`). */
    SIGIL_PLATFORM_SEGACD
} sigil_platform;

/* Cart facts read from the ROM header that change what a save unit holds.
 * RTC: the cart carries a real-time clock. On GB and SNES a libretro core
 * exposes it as RETRO_MEMORY_RTC and the frontend persists it beside the
 * SRAM (RetroArch writes `<stem>.rtc`). GB: header byte 0x147 in {0x0F,
 * 0x10, 0xFD, 0xFE}. SNES: (ROMType << 8 | ROMSpeed) is 0x5535 (S-RTC) or
 * 0xF93A (SPC7110 RTC). GBA: the ROM carries Nintendo's clock library id
 * (SIIRTC_Vnnn). No libretro GBA core exposes a clock region; mGBA keeps
 * the clock as 16 bytes at the chip's size, after the chip in standalone
 * mGBA's `.sav` and inside the libretro core's 128 KiB save RAM, where a
 * 128 KiB flash chip leaves no room. Collect reads that clock from a
 * 128 KiB file only when this bit and a GBA save chip's bit are set and
 * the chip isn't 128 KiB flash. */
#define SIGIL_FEATURE_RTC  (1u << 0)
/* MBC2: a GB cart whose RAM is 512 four-bit cells inside the mapper, which
 * emulators store as 256, 512 or 8192 bytes. GB: header byte 0x147 in
 * {0x05, 0x06}. */
#define SIGIL_FEATURE_MBC2 (1u << 1)
/* The GBA save chip the ROM's Nintendo save library id names: SRAM_Vnnn or
 * SRAM_F_Vnnn (32 KiB SRAM), FLASH_Vnnn or FLASH512_Vnnn (64 KiB flash),
 * FLASH1M_Vnnn (128 KiB flash), EEPROM_Vnnn (512 bytes or 8 KiB: the size is
 * chosen in the game's code, not named in the ROM). At most one is set; a
 * ROM naming two kinds of chip, or none, sets none. */
#define SIGIL_FEATURE_GBA_SRAM    (1u << 2)
#define SIGIL_FEATURE_GBA_FLASH   (1u << 3)
#define SIGIL_FEATURE_GBA_FLASH1M (1u << 4)
#define SIGIL_FEATURE_GBA_EEPROM  (1u << 5)
/* A GB cart whose game keeps scratch buffers in its RAM, which the save's
 * identity leaves out: header destination 0x14A is 0x01 and the title and
 * manufacturer code at 0x134-0x142 are Pokemon Red, Blue or Yellow (GEN1),
 * Gold or Silver (GOLD_SILVER), or Crystal (CRYSTAL), as the international
 * releases have them. At most one is set. See docs/platforms/gb.md,
 * "Scratch RAM". */
#define SIGIL_FEATURE_GB_SCRATCH_GEN1        (1u << 6)
#define SIGIL_FEATURE_GB_SCRATCH_GOLD_SILVER (1u << 7)
#define SIGIL_FEATURE_GB_SCRATCH_CRYSTAL     (1u << 8)
/* Switch, read with prod.keys from the game's control data (control.nacp):
 * the saves the game may keep. ACCOUNT_SAVE is one per user, DEVICE_SAVE one
 * every user of the console shares; a game can declare both, or neither.
 * SAVES_DECLARED says the control data was read, so a kind whose bit is unset
 * is one the game doesn't declare; without it nothing is known. A dump that
 * holds the game beside its update sets what either declares. They say what
 * to expect, not what is on disk: collect carries the saves it finds. */
#define SIGIL_FEATURE_SAVES_DECLARED (1u << 9)
#define SIGIL_FEATURE_ACCOUNT_SAVE   (1u << 10)
#define SIGIL_FEATURE_DEVICE_SAVE    (1u << 11)

/* ID: the caller supplied the id to sigil_result_from_id; sigil read no file. */
typedef enum {
    SIGIL_SOURCE_BINARY = 0,
    SIGIL_SOURCE_FILENAME = 1,
    SIGIL_SOURCE_ID = 2
} sigil_source;

/* EXACT vs PREFIX is load-bearing — PREFIX platforms have multiple save
 * artifacts per game that consumers must enumerate-and-bundle. SPLIT means
 * save_id is already a '/'-separated nested path rather than a flat folder
 * name (3DS: 00040000/00033500), so the consumer creates the intermediate
 * directories. */
typedef enum {
    SIGIL_USAGE_FOLDER_EXACT = 0,
    SIGIL_USAGE_FOLDER_PREFIX = 1,
    SIGIL_USAGE_FILE_EXACT = 2,
    SIGIL_USAGE_FILE_PREFIX = 3,
    SIGIL_USAGE_FOLDER_SPLIT = 4
} sigil_usage;

/* Switch CNMT content-meta type. Set only for Switch when the content-meta
 * NCA was parsed; UNKNOWN for all other platforms and keyless fallbacks. */
enum sigil_switch_content_type {
    SIGIL_SWITCH_CONTENT_UNKNOWN = 0,
    SIGIL_SWITCH_CONTENT_APPLICATION,
    SIGIL_SWITCH_CONTENT_PATCH,
    SIGIL_SWITCH_CONTENT_ADDON
};

typedef struct {
    uint32_t       struct_version;
    /* The game's id. A Switch update or DLC gives the id of the game it belongs to, whose
     * folder its saves live in; raw_serial keeps the content's own id. */
    char           title_id[32];
    char           raw_serial[32];
    /* Literal on-disk save folder/file name (e.g. PS2 BASLUS-217311). Empty when unknown.
     * With usage FOLDER_SPLIT it is a '/'-separated relative path (3DS: 00040000/00033500),
     * and it is left empty rather than falling back to title_id when the path cannot be
     * resolved, because a flat id is not a valid location on those platforms. */
    char           save_id[32];
    sigil_platform platform;
    sigil_source   source;
    sigil_usage    usage;
    /* 1 if the extractor is unverified against real-world samples; 0 otherwise. */
    int            experimental;
    /* Switch only, from CNMT (struct_version >= SIGIL_RESULT_V2). Values from
     * enum sigil_switch_content_type; 0/UNKNOWN when no CNMT was parsed. */
    int            switch_content_type;
    /* Switch only, per-content version from CNMT; 0 when unavailable. */
    uint32_t       title_version;
    /* SIGIL_FEATURE_* bits (struct_version >= SIGIL_RESULT_V3). */
    uint32_t       features;
    /* N64 only (struct_version >= SIGIL_RESULT_V4); empty elsewhere. Standalone
     * N64 emulators name saves from these, so store them with the result.
     * n64_header: the cart's internal name, trailing spaces dropped; empty
     * when it holds bytes outside printable ASCII. n64_md5: the ROM's MD5 in
     * big-endian (.z64) byte order, uppercase hex, as mupen64plus computes it.
     * n64_md5_n64: the same in 32-bit little-endian word (.n64) order, as
     * Project64 computes it. Filling them reads the whole ROM. */
    char           n64_header[24];
    char           n64_md5[33];
    char           n64_md5_n64[33];
} sigil_result;

typedef struct sigil_io sigil_io;

struct sigil_io {
    /* Returns bytes read (may be < len near EOF) or negative on error. */
    int     (*read)(void *ctx, uint64_t off, void *buf, size_t len);
    /* Total stream size, or -1 if unknown. */
    int64_t (*size)(void *ctx);
    /* Optional teardown; may be NULL. */
    void    (*close)(void *ctx);
    void     *ctx;
};

/* Per-platform external resources. All fields optional; missing context
 * degrades gracefully (encrypted Switch reads only its tickets, then the
 * filename source when the caller asks for it, etc.) rather than failing. */
typedef struct {
    uint32_t       struct_version;

    /* Switch: provide ONE of these for AES-XTS NCA decryption. Resolution
     * priority is raw key > text blob > path. */
    const uint8_t *switch_header_key;       /* 32 bytes, or NULL */
    const char    *switch_prod_keys_path;
    const char    *switch_prod_keys_text;
    size_t         switch_prod_keys_text_len;
} sigil_support;

typedef struct {
    uint32_t              struct_version;
    const sigil_support  *support;       /* may be NULL */
    uint32_t              flags;         /* SIGIL_FLAG_* */
} sigil_options;

/* Every path sigil opens is UTF-8, on Windows too.
 *
 * Extract from a path. `hint=SIGIL_PLATFORM_AUTO` sniffs from the file
 * extension. `opts=NULL` uses defaults (filename fallback ON, no support
 * context, retail-only 3DS).
 *
 * An .m3u playlist, when `hint` is AUTO or a disc platform (PSX, PS2,
 * Dreamcast, Saturn, Sega CD), gives the result of the first disc it lists,
 * which emulators boot: every line but a blank one or one starting with '#'
 * names a disc, relative to the playlist's folder. The disc is read with the
 * same `hint` and `opts`, so it fails as that disc would on its own
 * (SIGIL_ERR_IO when it is missing). SIGIL_ERR_NOT_FOUND for a playlist that
 * lists no disc, SIGIL_ERR_UNSUPPORTED_FORMAT for a first entry that is
 * itself an .m3u. sigil_extract_discs reads every disc. */
SIGIL_API int sigil_extract_from_path(const char *path,
                                      sigil_platform hint,
                                      const sigil_options *opts,
                                      sigil_result *out);

/* Every disc of a set: for an .m3u that sigil_extract_from_path reads as a
 * playlist, one result per disc it lists, in its order; for any other path,
 * the one result sigil_extract_from_path gives. Pass each title_id that isn't
 * empty in the sync request's `game_ids`.
 *
 * The first result is what sigil_extract_from_path gives for `path`, and
 * when that fails, this returns its error with `*out` NULL and `*count` 0.
 * A later disc that can't be read, or is a playlist itself, gets a result
 * with platform SIGIL_PLATFORM_AUTO and every id empty. Each disc is read
 * on its own with `hint`, so under AUTO a disc's platform comes from its own
 * extension and may differ from the first's; sigil reports it as read. Free
 * `*out` with sigil_discs_free. */
SIGIL_API int  sigil_extract_discs(const char *path, sigil_platform hint, const sigil_options *opts,
                                   sigil_result **out, size_t *count);
SIGIL_API void sigil_discs_free(sigil_result *discs);

/* Extract through a caller-supplied I/O abstraction. `filename_hint` is
 * used for extension sniffing and the filename fallback path; may be NULL. */
SIGIL_API int sigil_extract_from_io(const sigil_io *io,
                                    const char *filename_hint,
                                    sigil_platform hint,
                                    const sigil_options *opts,
                                    sigil_result *out);

/* The result for a game whose id the caller already holds (a library's
 * stored serial), for when its file can't be read. `id` is the whole id in
 * the form the filename fallback reads inside brackets: SLUS-20152 (PSX,
 * PS2), ULUS10064 (PSP, PS3, Vita), a 16-hex title id (Switch, 3DS, Wii U),
 * an 8-hex low half (3DS, Wii U) or a 4-character game id (Wii, GameCube);
 * letters in any case. The result is what the filename fallback gives for
 * that id, with `source` SIGIL_SOURCE_ID, and save_id stays empty where the
 * id alone names no save location (a 3DS low half). Saturn and Sega CD,
 * which have no filename pattern, take the title_id their disc reader gives,
 * as written: printable ASCII holding an uppercase letter or a digit, with
 * no trailing space; for Saturn at most 16 characters and no 'V' followed by
 * a digit (T-17701G, MK-81029), for Sega CD at most 12 and no space
 * (G-6005-00, T-153015-0). title_id, raw_serial and save_id are the id.
 * `platform` must be
 * named: SIGIL_ERR_UNKNOWN_PLATFORM for AUTO, SIGIL_ERR_NOT_FOUND for a
 * platform with no id pattern or an id that isn't wholly one. */
SIGIL_API int sigil_result_from_id(sigil_platform platform, const char *id, sigil_result *out);

/* Returns SIGIL_PLATFORM_AUTO for unknown / NULL slugs. */
SIGIL_API sigil_platform sigil_platform_from_slug(const char *slug);
/* Returns "auto" for invalid values. Pointer is to a static string. */
SIGIL_API const char *sigil_platform_to_slug(sigil_platform p);

SIGIL_API sigil_io *sigil_io_open_file(const char *path);
SIGIL_API sigil_io *sigil_io_open_chd(const char *path);
SIGIL_API sigil_io *sigil_io_open_cso(const char *path);     /* v1 .cso/.ciso and .zso */
SIGIL_API sigil_io *sigil_io_open_raw_cd(const char *path);
/* Presents the archive's largest member as a stream. `out_name` receives that
 * member's name so the caller can resolve the platform from it; pass NULL to
 * ignore. Seeking backwards restarts the decoder, so callers should read
 * ascending offsets where they can. */
SIGIL_API sigil_io *sigil_io_open_zip(const char *path, char *out_name, size_t name_cap);
/* Opens the first member whose path ends with `suffix`, matched
 * case-insensitively with `\` treated as `/`. Use when the wanted file sits
 * under a directory whose name varies per title, such as a Vita dump's
 * app/<TITLEID>/sce_sys/param.sfo. */
SIGIL_API sigil_io *sigil_io_open_zip_member(const char *path, const char *suffix);
/* Presents one file from inside a ZArchive (.zar / .wua) as a stream. Contents
 * are stored in fixed 64 KiB blocks with an offset record for every sixteen,
 * so unlike the zip backend this is true random access and a read costs one
 * block decompression regardless of how far into the archive it lands. */
SIGIL_API sigil_io *sigil_io_open_zar(const char *path, const char *member);
SIGIL_API void      sigil_io_close(sigil_io *io);

SIGIL_API int sigil_load_header_key_from_prod_keys(const char *path, uint8_t out[32]);

/* ---- Save units (docs/save-units.md) -----------------------------------------
 * Sigil never touches the filesystem here: the caller lists the root and the
 * subfolders `sigil_save_layout_subdirs` names, and opens members on request. */

typedef enum {
    SIGIL_SAVE_SHAPE_NONE = 0,   /* nothing present */
    SIGIL_SAVE_SHAPE_SINGLE,     /* raw file */
    SIGIL_SAVE_SHAPE_MULTI,      /* flat zip, members at root */
    SIGIL_SAVE_SHAPE_FOLDER      /* zip of the save_id folder(s) */
} sigil_save_shape;

typedef enum {
    SIGIL_SAVE_ROLE_PRIMARY = 0, /* the member that names the unit */
    SIGIL_SAVE_ROLE_SIDECAR,     /* core-owned companion file */
    SIGIL_SAVE_ROLE_RTC          /* RETRO_MEMORY_RTC, expected only with SIGIL_FEATURE_RTC */
} sigil_save_role;

/* Where a save sits on an emulator that keeps saves per user profile
 * (docs/save-units.md, "Profiles"). */
typedef enum {
    SIGIL_SAVE_AREA_NONE = 0,    /* the layout has no profiles */
    SIGIL_SAVE_AREA_ACCOUNT,     /* one profile's saves */
    SIGIL_SAVE_AREA_DEVICE       /* saves every profile on the device shares: a Switch device save,
                                    Wii U user/common/ and meta/ */
} sigil_save_area;

#define SIGIL_SAVE_PATH_MAX  512
#define SIGIL_SAVE_ENTRY_MAX 256
#define SIGIL_PROFILE_ID_MAX   64
#define SIGIL_PROFILE_NAME_MAX 64

typedef struct {
    char path[SIGIL_SAVE_PATH_MAX];   /* relative to the save root, '/' separated */
    char entry[SIGIL_SAVE_ENTRY_MAX]; /* archive entry name */
    int  role;                        /* sigil_save_role */
    int  present;                     /* 1 when the listing held it */
    int  area;                        /* sigil_save_area */
} sigil_save_member;

/* A user profile the emulator lists. */
typedef struct {
    char id[SIGIL_PROFILE_ID_MAX];       /* as the profile's save folder is named: Switch
                                            125D2DBAEBDEB11000296E1E1ECBF401, Wii U 80000001,
                                            Vita3K 00, RPCS3 00000001 */
    char name[SIGIL_PROFILE_NAME_MAX];   /* the nickname, UTF-8; empty when the emulator keeps none */
} sigil_save_profile;

typedef struct {
    const char *key;   /* core option key, e.g. "genesis_plus_gx_system_bram" */
    const char *value;
} sigil_save_option;

/* A file in the save root that the layout would take under other option
 * values: the game's own file, or a shared one, that the options the request
 * sent leave out. A save kept under another mode or by an older build of the
 * core (Beetle Saturn's `.bkr` before its save-method option existed) shows
 * up here; sending `options` reads it. */
typedef struct {
    char              path[SIGIL_SAVE_PATH_MAX];
    int               shared;        /* 1 for a file every game shares, as in `unkeyed` */
    sigil_save_option options[2];    /* the values that select it; key and value are static strings */
    size_t            option_count;
} sigil_save_alternate;

/* Returns a stream for one member of the save root, or NULL. */
typedef sigil_io *(*sigil_save_open_fn)(void *ctx, const char *relative_path);

typedef struct {
    uint32_t                  struct_version;   /* SIGIL_SAVE_REQUEST_V1 */
    const char               *layout;           /* core or emulator id; unknown ids use the libretro default */
    const char               *platform;         /* platform slug, may be NULL */
    const char               *content_path;     /* path the emulator loaded, verbatim; archive.zip#member.ext for a member */
    const sigil_result       *result;           /* may be NULL when the platform has no title id */
    uint32_t                  features;         /* SIGIL_FEATURE_* when result is NULL (persisted earlier) */
    const sigil_save_option  *options;
    size_t                    option_count;
    const char *const        *listing;          /* relative paths of the files under the root. On a layout with
                                                   profiles a path ending in '/' is a folder with nothing in it:
                                                   collect carries one inside a save folder in the unit as a zip
                                                   folder entry, which no hash covers (docs/save-units.md,
                                                   "Profiles"). A folder that holds anything isn't listed */
    size_t                    listing_count;
    sigil_save_open_fn        open;             /* NULL resolves names only; see sigil_save_hash */
    void                     *open_ctx;
    const char               *root_path;        /* the save root's own path, '/' or '\' separated, or NULL. On a
                                                   layout with profiles it says where the root sits in the
                                                   emulator's folders: a root inside a profile's folder picks
                                                   that profile, and saves outside the root are out of reach */
    const char               *profile;          /* layouts with profiles: the profile whose saves to take, by
                                                   sigil_save_profile.id, or NULL to take the one the root path
                                                   names, else the only one the emulator lists. An id names a
                                                   listed profile ignoring case. One that names none and that the
                                                   emulator could never list (Xenia: anything but 16 uppercase
                                                   hex digits, or the all-zero XUID) is SIGIL_ERR_INVALID_ARG */
    const char               *n64_goodname;     /* mupen64plus_standalone: the ROM's goodname as mupen64plus-core
                                                   holds it (src/main/rom.c), the GoodName from mupen64plus.ini,
                                                   or for a ROM the database lacks the header name followed by
                                                   " (unknown rom)". With it a save no file is there for yet is
                                                   named as mupen64plus names it; NULL or "" leaves those saves
                                                   to the game's files already there */
} sigil_save_request;

typedef struct {
    uint32_t           struct_version;      /* SIGIL_SAVE_UNIT_V1 */
    char               key[SIGIL_SAVE_ENTRY_MAX]; /* stem, or save_id for folder layouts */
    int                shape;               /* sigil_save_shape */
    sigil_save_member *members;             /* present, in archive order */
    size_t             member_count;
    sigil_save_member *expected;            /* absent: every applicable primary, and the rtc member when the cart has a clock */
    size_t             expected_count;
    char             (*unkeyed)[SIGIL_SAVE_PATH_MAX]; /* shared files seen in the root, also when a member's
                                                           template spells one; never bundled */
    size_t             unkeyed_count;
    char               artifact[SIGIL_SAVE_ENTRY_MAX]; /* file name the unit travels under */
    char               content_hash[33];    /* RomM content_hash of the artifact; empty when not hashed */
    char               identity_hash[33];   /* content_hash over the non-rtc members; the md5 of the one left, when one is */
    sigil_save_alternate *alternates;       /* files other option values would take; see sigil_save_alternate */
    size_t             alternate_count;
} sigil_save_unit;

SIGIL_API int  sigil_save_resolve(const sigil_save_request *req, sigil_save_unit **out);
SIGIL_API void sigil_save_unit_free(sigil_save_unit *unit);

/* Fills content_hash and identity_hash of a resolved unit by opening its members. */
SIGIL_API int  sigil_save_hash(sigil_save_unit *unit, sigil_save_open_fn open, void *open_ctx);

/* Subfolders under the save root a layout writes into, so the caller knows
 * what to list. Returns the count written to `out` (at most `cap`). */
SIGIL_API size_t sigil_save_layout_subdirs(const char *layout, const char **out, size_t cap);

/* The emulator's base folder for `path` on a folder layout: `path` cut above
 * the layout's top folder (Eden's nand/, Ryujinx's bis/, Cemu's mlc01/,
 * Vita3K's ux0/, RPCS3's dev_hdd0/, a PSP memory stick's PSP/, Azahar's
 * sdmc/) when `path` lies inside it, else `path` itself.
 * `profile` gets the profile folder `path` lies in, or "". Separators are
 * kept as given; a trailing one is dropped. On other layouts `base` is
 * `path`. SIGIL_ERR_INVALID_ARG when either buffer is too small. */
SIGIL_API int sigil_save_base(const char *layout, const char *path, char *base, size_t base_cap, char *profile,
                              size_t profile_cap);

/* The top folder of the emulator's base on a folder layout ("nand", "bis",
 * "mlc01", "ux0", "dev_hdd0", "PSP", "sdmc", ...), for a caller looking under
 * a save root for the base; NULL on other layouts. */
SIGIL_API const char *sigil_save_layout_top(const char *layout);

/* The profiles the emulator lists under the request's root, for a client to
 * show the user when it doesn't know which profile they play as (collect and
 * restore return SIGIL_ERR_AMBIGUOUS when two or more could take a game's
 * saves). The request needs `layout`, `listing`, `root_path` where the root
 * lies inside the emulator's folders, and `open` for the yuzu forks, whose
 * list is a file; the game fields are not read. `*out` is freed with
 * sigil_save_profiles_free; with no profile it is NULL and `*count` 0.
 * SIGIL_ERR_UNSUPPORTED_FORMAT on a layout without profiles;
 * SIGIL_ERR_AMBIGUOUS when the listing shows two emulator folders. */
SIGIL_API int  sigil_save_profiles(const sigil_save_request *req, sigil_save_profile **out, size_t *count);
SIGIL_API void sigil_save_profiles_free(sigil_save_profile *profiles);

/* ---- Layout catalog (docs/platforms/README.md, "Layouts", "Restore targets") ---- */

#define SIGIL_LAYOUT_OPTION_VALUES 8
#define SIGIL_LAYOUT_OPTIONS       16

/* An option the files a layout writes depend on, under the key the emulator
 * uses: a core option, or a setting of a standalone emulator. */
typedef struct {
    char   key[64];
    char   values[SIGIL_LAYOUT_OPTION_VALUES][32]; /* the values the layout's files depend on; none for a
                                                       free-form value, such as a card's file name */
    size_t value_count;
    char   default_value[32];                       /* the value an absent option counts as; "" when the
                                                       layout's files need it set */
} sigil_layout_option;

/* One layout row, as the layout table holds it. */
typedef struct {
    char   id[64];                   /* the layout id: `layout` in C, `core` in the bindings */
    char   platform[16];             /* the platform slug the row is limited to; "" for a row that applies
                                        to any platform without one of its own */
    sigil_layout_option options[SIGIL_LAYOUT_OPTIONS];
    size_t option_count;
    char   region_option[64];        /* the option that picks a shared file by the disc's region, or "" */
    int    profiles;                 /* 1 when an account save needs a user profile */
    int    needs_existing;           /* 1 when restore can name a new file only after one of the game's
                                        files already there (names from a database sigil lacks, unless
                                        the request carries them: n64_goodname), or the emulator's save
                                        index */
} sigil_layout_info;

/* The layout rows for `platform` (a slug, aliases accepted), or every row
 * when it is NULL: the libretro default row first, then each row limited
 * to that platform and each row that applies to any. `*out` is freed with
 * sigil_layouts_free. SIGIL_ERR_OOM is the only failure. */
SIGIL_API int  sigil_layouts(const char *platform, sigil_layout_info **out, size_t *count);
SIGIL_API void sigil_layouts_free(sigil_layout_info *layouts);

/* The base name RetroArch derives for save files (runloop_path_set_basename):
 * the loaded path's file name without its extension, taking the member name
 * for `archive.zip#member.ext`. Returns `out`. */
SIGIL_API const char *sigil_content_stem(const char *content_path, char *out, size_t cap);

/* ---- Memory cards --------------------------------------------------------- */

typedef enum {
    SIGIL_CARD_FORMAT_UNKNOWN = 0,
    SIGIL_CARD_FORMAT_PS1_RAW,        /* .mcr, .mcd, .srm, .bin: the bare 128 KiB card */
    SIGIL_CARD_FORMAT_PS1_GME,        /* DexDrive: 0xF40-byte header, then the card */
    SIGIL_CARD_FORMAT_PS1_VMP,        /* PSP and Vita: 0x80-byte signed header, then the card */
    SIGIL_CARD_FORMAT_PS2,            /* .ps2: PCSX2 file card, with or without ECC */
    SIGIL_CARD_FORMAT_GAMECUBE_RAW,   /* .raw, .gcp: a whole GameCube card image */
    SIGIL_CARD_FORMAT_DREAMCAST_VMU,  /* .bin, .vmu: a 128 KiB VMU flash image */
    SIGIL_CARD_FORMAT_SATURN_BACKUP,  /* .bkr, .bcr, .srm, backup.bin: Saturn backup RAM, internal or cart */
    SIGIL_CARD_FORMAT_SEGACD_BRAM     /* .brm, .srm: Sega CD backup RAM, internal or cart */
} sigil_card_format;

#define SIGIL_CARD_NAME_MAX  64
#define SIGIL_CARD_OWNER_MAX 16

typedef struct {
    char     name[SIGIL_CARD_NAME_MAX];      /* the name stored on the card, e.g. "BASLUSP01041USCHRO00" */
    char     owner_id[SIGIL_CARD_OWNER_MAX]; /* the game id the save carries, as disc identification reports it
                                                (PS1 "SLUS-01041", GameCube "47465A45"); empty when the format has none */
    uint32_t blocks;                         /* blocks the save uses, in the card's own block size */
    uint32_t first_block;                    /* block the save starts at */
} sigil_card_entry;

typedef struct {
    uint32_t          struct_version;   /* SIGIL_CARD_LISTING_V1 */
    int               format;           /* sigil_card_format */
    uint32_t          total_blocks;     /* data blocks the card holds */
    uint32_t          free_blocks;      /* data blocks a new save can use */
    uint32_t          free_slots;       /* directory slots a new save can use */
    uint32_t          corrupt_count;    /* saves left out because their block chain is broken */
    sigil_card_entry *entries;          /* live saves, in directory order */
    size_t            entry_count;
    sigil_card_entry *corrupt_entries;  /* the left-out saves the card still names, with name, owner_id and
                                           first_block; blocks is 0. At most corrupt_count */
    size_t            corrupt_entry_count;
} sigil_card_listing;

/* Lists the saves on a memory card. The format is detected from the content.
 * SIGIL_ERR_UNSUPPORTED_FORMAT when the stream is not a card sigil reads. */
SIGIL_API int  sigil_card_list(const sigil_io *io, sigil_card_listing **out);
SIGIL_API void sigil_card_listing_free(sigil_card_listing *listing);

/* What is wrong with a damaged save or card structure. */
typedef enum {
    SIGIL_CARD_DAMAGE_CHAIN = 1,           /* the save's block chain doesn't hold together; the format gives
                                              nothing to rebuild it from */
    SIGIL_CARD_DAMAGE_CHAIN_UNWRITTEN,     /* the save's blocks are on the card but its chain was never
                                              recorded: the emulator stopped between writing them and the FAT */
    SIGIL_CARD_DAMAGE_CHAIN_BROKEN,        /* the chain loops, leaves the save area, or ends early */
    SIGIL_CARD_DAMAGE_SIZE_MISMATCH,       /* the chain is whole but its length isn't the size the directory
                                              records, so either could be wrong */
    SIGIL_CARD_DAMAGE_BLOCKS_SHARED,       /* the save's blocks also belong to another save */
    SIGIL_CARD_DAMAGE_BLOCKS_IN_USE,       /* the blocks a rebuilt chain would take are used or claimed */
    SIGIL_CARD_DAMAGE_CHECKSUM_MISMATCH,   /* the blocks a rebuilt chain would take fail the save's checksum */
    SIGIL_CARD_DAMAGE_UNVERIFIABLE,        /* the save carries no checksum to confirm a rebuilt chain */
    SIGIL_CARD_DAMAGE_COPY_DAMAGED         /* one of the card's two copies of its directory or block table
                                              fails its checksum; the other is whole */
} sigil_card_damage;

typedef struct {
    char     name[SIGIL_CARD_NAME_MAX];      /* the damaged save, as corrupt_entries names it; empty for the
                                                card's own structures or a save the format can't name */
    char     owner_id[SIGIL_CARD_OWNER_MAX];
    uint32_t first_block;
    int      damage;                         /* sigil_card_damage */
    int      repaired;                       /* 1 when `data` holds the fix, 0 when it can't be recovered */
} sigil_card_repair_entry;

#define SIGIL_CARD_REPAIR_V1 1u

typedef struct {
    uint32_t                 struct_version; /* SIGIL_CARD_REPAIR_V1 */
    int                      format;         /* sigil_card_format */
    uint8_t                 *data;           /* the whole card with every repair applied, in the form it was
                                                read; NULL when nothing was repaired */
    size_t                   len;
    sigil_card_repair_entry *entries;        /* everything damaged on the card, repaired or not */
    size_t                   entry_count;
} sigil_card_repair_report;

/* Repairs what a memory card's own records prove, and reports the rest as
 * unrecoverable. It writes nothing: the client keeps the original and writes
 * `data` back if it chooses, then collects again. A Dreamcast VMU save whose
 * chain was never written is rebuilt when its blocks sit free where the BIOS
 * allocates them and pass the save's header checksum; a GameCube card's
 * damaged directory or block table copy is restored from the whole one, as
 * the console does. Other damage, and other formats, are reported.
 * SIGIL_OK whenever the card reads, with an empty report for a whole card;
 * the errors sigil_card_list gives for one it can't read. */
SIGIL_API int  sigil_card_repair(const sigil_io *io, sigil_card_repair_report **out);
SIGIL_API void sigil_card_repair_report_free(sigil_card_repair_report *report);

/* ---- Sync (docs/sync.md) ------------------------------------------------------
 * collect gathers one game's saves off the emulator's files into the unit that
 * travels to RomM; restore puts a unit back. sigil keeps what it must remember
 * between calls in an opaque state blob the caller stores and passes back. */

/* Writes one file of the save root, whole; returns 0 on success. A write that
 * fails must leave the file as it was, as writing a temporary file beside it
 * and renaming it over does: one file can hold every game's saves (a shared
 * card, a drive image). */
typedef int (*sigil_save_write_fn)(void *ctx, const char *relative_path, const uint8_t *data, size_t len);

/* Removes one file of the save root; returns 0 on success. */
typedef int (*sigil_save_remove_fn)(void *ctx, const char *relative_path);

/* Writes `len` bytes at byte `offset` of one file of the save root, which is
 * there already, and returns 0 once they are stored, as after fsync: the rest
 * of the file stays as it is, and it grows when the range ends past its end.
 * A missing file is a failure, not created. Restore orders these writes so
 * that a stop after any of them leaves the file whole, and the order holds
 * through a power cut only when each write is stored before the next. */
typedef int (*sigil_save_write_at_fn)(void *ctx, const char *relative_path, uint64_t offset, const uint8_t *data,
                                      size_t len);

/* Writes one file of the save root, whole, from the stream `src`, reading it
 * from offset 0 to its end in the chunks the callback picks; returns 0 once
 * the file is stored. The contract is `write`'s: a write that fails leaves the
 * file as it was, as a temporary file beside it renamed over it does. `src`
 * stays valid only for the call. */
typedef int (*sigil_save_write_from_fn)(void *ctx, const char *relative_path, const sigil_io *src);

/* Moves the file `from` over the file `to`, both of the save root and in one
 * folder, replacing `to` in one step, as rename(2) and MoveFileExW do;
 * returns 0 once the move is stored. A move that fails leaves both files as
 * they were. */
typedef int (*sigil_save_rename_fn)(void *ctx, const char *from, const char *to);

/* Makes the folder `relative_path` of the save root, with the folders above
 * it; the path has no trailing '/'. Returns 0 once the folder is there, one
 * that was there already included. */
typedef int (*sigil_save_make_dir_fn)(void *ctx, const char *relative_path);

/* Where sigil_collect_to puts the unit. write_at stores `len` bytes at byte
 * `offset` of the unit and returns 0, anything else to stop the collect with
 * SIGIL_ERR_IO. Collect writes the unit front to back, except that it writes
 * a member's CRC and sizes again, 12 bytes inside the member's local header,
 * once the member's bytes are through; the unit is whole only once collect
 * returns SIGIL_OK, and on any other return what the sink holds is not a unit. */
typedef struct {
    uint32_t struct_version;   /* SIGIL_UNIT_SINK_V1 */
    int    (*write_at)(void *ctx, uint64_t offset, const void *data, size_t len);
    void    *ctx;
} sigil_unit_sink;

/* Another game whose saves the game reads, as a sequel reads its prequel's.
 * On a card platform collect carries its saves on the game's card in the
 * game's unit; on a volume platform the save-name table tells its saves on a
 * shared volume from unclaimed ones, and they stay on the volume. */
typedef struct {
    const char *const *game_ids;   /* the companion's ids, as for the game's own game_ids; at least one */
    size_t             game_id_count;
} sigil_sync_companion;

/* An id on the game's own card that is neither the game's nor a companion's. */
typedef struct {
    char   id[SIGIL_CARD_OWNER_MAX];
    size_t saves;                  /* the saves on the card that carry it */
} sigil_sync_other_id;

typedef struct {
    uint32_t              struct_version;   /* SIGIL_SYNC_REQUEST_V5 */
    sigil_save_request    save;            /* the emulator, content, options and save root; save.open is required */
    const char *const    *game_ids;         /* every id the game's saves may carry, as disc identification reports
                                               them: all discs of a set, which sigil_extract_discs reads from
                                               the playlist, and PCSX2's memcardFilters for PS2 */
    size_t                game_id_count;
    const uint8_t        *state;           /* the blob the last call returned, or NULL */
    size_t                state_len;
    int                   overwrite_local;  /* restore: the user chose to replace saves that changed locally */
    sigil_save_write_fn   write;            /* restore: writes a file of the save root. Paths given to write and
                                               remove are relative, with no ".." segment; any other fails the
                                               restore with SIGIL_ERR_IO before the callback runs */
    void                 *write_ctx;
    const char *const    *claimed;          /* Saturn, Sega CD, Dreamcast: names of saves with no known owner that
                                               the user said belong to this game, as collect reported them in `unowned`
                                               or restore in `problem` with SIGIL_ERR_EXISTS */
    size_t                claimed_count;
    sigil_save_remove_fn  remove;           /* restore: removes a file of the save root, called with write_ctx.
                                               Needed where saves are files of their own (Dolphin's GCI folder,
                                               PCSX2 folder cards), so a save the unit lacks can go; restore refuses with
                                               SIGIL_ERR_INVALID_ARG, writing nothing, when it must remove one and
                                               this is NULL. A path ending in '/' names a directory sigil emptied
                                               (a dropped PCSX2 save folder): remove the directory */
    const sigil_sync_companion *companions; /* collect: games whose saves this game reads (sigil_sync_companion).
                                               Restore takes the carried saves from the unit and reads none of
                                               these. On a layout of plain files (a cartridge's, one with
                                               profiles, an Xbox drive image) collect and restore both refuse
                                               a non-empty list with SIGIL_ERR_INVALID_ARG, writing nothing */
    size_t                companion_count;
    int                   repair;           /* 1 to rebuild the damaged structures that SIGIL_ERR_DAMAGED
                                               named, instead of refusing */
    sigil_save_write_at_fn write_at;        /* restore, optional: writes part of a file of the save root, called
                                               with write_ctx. Where every game's saves sit inside one large file (an
                                               Xbox hard-disk image), restore writes only the parts of it that
                                               change, in place, and reads them back. NULL has restore hand the
                                               whole file to `write` instead. A restore that stops between two of these writes (the
                                               process ends, the power goes, or a write fails) leaves every reference
                                               in the image counted and every chain on the drive whole, each of the
                                               game's save folders on it either as it was or as the unit has it; space
                                               nothing refers to is all it can leave behind (docs/platforms/xbox.md,
                                               "Writing in parts") */
    sigil_save_write_from_fn write_from;    /* restore, optional: writes a file of the save root from a stream,
                                               called with write_ctx. On a layout with profiles, restore hands each
                                               unit member to it as a stream over the unit, so no member is held
                                               whole in memory, and reads the file back in chunks to check its
                                               length and MD5. NULL has restore read each member whole and hand it
                                               to `write` */
    const char           *unit_name;        /* restore, optional: the file name the unit was stored under (RomM's
                                               file_name), as the server reports it. A hint: with RomM's version
                                               tag taken out, it is read as an exact neutral member name (`pak2`,
                                               `cart.ram`, `vmu_B1.bin`), an emulator file's extension (`.sra`,
                                               `.bcr`), or the tail of a file name the layout row gives
                                               (`_Cont_2.mpk`, `_cart.brm`, `.B1.bin`). It places a save (a lone
                                               N64 pak in pak n, a raw Saturn, Sega CD or Dreamcast volume on a
                                               device other than the main one) or picks a byte order (N64 SRAM or
                                               flash in the emulators' word-swapped order for `.sra`, `.fla`,
                                               `.srm`). It never decides what kind of save a unit holds: the
                                               unit's bytes do. NULL, or a name that matches none of these, has
                                               a lone pak go to pak 1, SRAM and flash read in bus order, and a
                                               raw volume go to the platform's main device */
    sigil_save_rename_fn  rename;           /* restore, optional: called with write_ctx. With it a restore is all
                                               or nothing: it writes each file to a temporary file beside it
                                               (`.sigil-stage-<n>.tmp`), through write or write_from, and reads it
                                               back; only once every file is written and verified does it rename
                                               each over its file and make the removals, in the order it wrote
                                               them. A restore that fails before then removes its temporary files
                                               through `remove` and leaves every file as it was. NULL has restore
                                               write each file in place, one after another, so a failure can
                                               leave some files new and some old (docs/sync.md, "Writing and
                                               removing") */
    sigil_save_make_dir_fn make_dir;        /* restore, optional: called with write_ctx. On a layout with profiles
                                               restore makes each empty folder the unit carries that the listing
                                               doesn't show, after the files, also when the files on disk already
                                               match the unit. NULL leaves the empty folders out */
} sigil_sync_request;

typedef struct {
    uint32_t  struct_version;                  /* SIGIL_SYNC_RESULT_V4 */
    char      artifact[SIGIL_SAVE_ENTRY_MAX];  /* collect: the file name the unit travels under; empty from restore */
    int       shape;                           /* sigil_save_shape of the unit collect built, or restore received */
    uint8_t  *data;                            /* sigil_collect: the unit to upload; NULL when the game has no saves.
                                                  sigil_collect_to: always NULL, the unit went to the sink */
    size_t    len;
    char      content_hash[33];                /* RomM content_hash of the unit collect built, or restore received */
    char      identity_hash[33];               /* hash over the game's saves themselves, unmoved by timestamps and
                                                  placement; carried saves are left out */
    int       changed;                         /* 1 when identity_hash differs from the last sync */
    int       conflict;                        /* restore: 1 when it wrote nothing because local saves changed */
    uint8_t  *state;                           /* store it once every upload succeeded; pass it back next time */
    size_t    state_len;
    char    (*unowned)[SIGIL_CARD_NAME_MAX];   /* collect, Saturn, Sega CD and Dreamcast: the names of the saves on a
                                                  shared volume that no owner rule gives a game, for the user to
                                                  claim (docs/sync.md, "Unclaimed saves"). They stay on the volume */
    size_t    unowned_count;
    int       restore_again;                   /* collect: 1 when the saves the last restore wrote were overwritten,
                                                  as a core does when it unloads after the restore, or when the
                                                  last restore stopped with some of its files written; `changed`
                                                  is then 0 */
    char      problem[SIGIL_SAVE_PATH_MAX];    /* with SIGIL_ERR_IO from restore, the file a write, read-back,
                                                  rename or removal failed on, or empty when none did; with
                                                  SIGIL_ERR_NO_SPACE or _REGION, the save at fault; with
                                                  SIGIL_ERR_DAMAGED, the damaged file; with
                                                  SIGIL_ERR_UNCOLLECTED, the volume; with
                                                  SIGIL_ERR_EXISTS, the saves in the way, one per
                                                  line; with SIGIL_ERR_UNSUPPORTED_FORMAT on N64,
                                                  the unit's stored name; with
                                                  SIGIL_ERR_NO_TARGET, the unit member with no file; with
                                                  SIGIL_ERR_AMBIGUOUS, the candidate files, one per line;
                                                  with SIGIL_ERR_INVALID_ARG, the key of the option the
                                                  request lacks, or empty for any other bad request */
    uint32_t  blocks_short;                    /* SIGIL_ERR_NO_SPACE: blocks the save lacked, in the card's block
                                                  size; 0 when there were enough free blocks but no
                                                  directory slot, or other saves hold the blocks a
                                                  Dreamcast game file must start at */
    sigil_save_profile *profiles;              /* layouts with profiles: every profile the emulator lists */
    size_t    profile_count;
    char      profile[SIGIL_PROFILE_ID_MAX];   /* the profile whose saves collect took or restore wrote; empty
                                                  when none is picked */
    sigil_save_alternate *alternates;          /* files other option values would take; see sigil_save_alternate */
    size_t    alternate_count;
    int       hardcore_marker;                 /* restore: 1 when the unit ended in the hardcore marker Argosy
                                                  appended to uploads before it used sigil. Restore leaves the
                                                  marker out of the saves; content_hash still covers it */
    size_t    unowned_changed;                 /* collect: the first this many of `unowned` are new or rewritten since
                                                  the last collect saw their volume; 0 on a volume no collect has seen */
    char      maker_profile[SIGIL_PROFILE_ID_MAX]; /* layouts with profiles: the profile the account saves' own records name as the one they
                                                  were made under, as Xenia keeps it in a save's header; collect
                                                  reads the saves on disk, restore the unit. Empty when the
                                                  records name none, or name different ones */
    uint64_t  unit_size;                       /* collect: the unit's length in bytes, as `len` gives it or as the
                                                  sink got it; with no sink, the length it would have with every
                                                  file stored uncompressed; 0 when the game has no saves */
    sigil_sync_other_id *other_ids;            /* collect, card platforms: the ids on the game's own card (the
                                                  layout's per-game card, not a shared one) that are neither
                                                  the game's, one of game_ids, nor a companion's, sorted, each
                                                  with its save count. Saves whose name carries no id (PS2's
                                                  BADATA-SYSTEM, BWNETCNF) aren't listed. Pass one in
                                                  `companions` to carry its saves in the game's unit */
    size_t    other_id_count;
} sigil_sync_result;

/* Gathers the game's saves into one unit. Returns SIGIL_ERR_DAMAGED as restore does,
 * SIGIL_ERR_AMBIGUOUS as restore does, and
 * SIGIL_ERR_INVALID_ARG naming an option the request lacks as restore does; *out then names
 * the file, files or option in `problem`. */
SIGIL_API int  sigil_collect(const sigil_sync_request *req, sigil_sync_result **out);
/* sigil_collect, with the unit written to `sink` instead of returned in `data`, which stays NULL.
 * On a layout with profiles the unit goes out member by member, each read from save.open in
 * chunks, so sigil never holds a member or the unit whole; other units are built whole as
 * sigil_collect builds them, then written. A NULL sink is a hash-only collect: every member is read and hashed, nothing is
 * written, and the result is what sigil_collect gives apart from `data` and `len` (NULL, 0);
 * `unit_size` is the unit's length with every file stored, as nothing is compressed. Refusals are
 * sigil_collect's, and also:
 *   SIGIL_ERR_UNSUPPORTED_FORMAT  the unit would reach 4 GiB or hold more than 65535 files, past
 *                                 what a zip without zip64 holds (a file of 4 GiB or more, and with
 *                                 no sink the files stored); nothing past that point is written.
 *   SIGIL_ERR_IO                  a file read through save.open gives more or fewer bytes than its
 *                                 stream's size says, or the sink's write_at fails.
 * A sink with another struct_version or no write_at is SIGIL_ERR_INVALID_ARG. */
SIGIL_API int  sigil_collect_to(const sigil_sync_request *req, const sigil_unit_sink *sink, sigil_sync_result **out);
/* Puts the unit `unit` back into the save root through req->write, then reads it back to verify.
 * On a card platform the unit says whose each save is: one carrying the game's id replaces the
 * game's save, and one carrying any other id is carried, written only when no save on the game's
 * cards carries that id, whatever req->companions lists. Carried saves are left out of
 * identity_hash and the conflict check. A volume platform's unit is the game's saves alone,
 * injected into the volumes as they are. The result describes the unit as received: its
 * content_hash and shape, with `artifact` empty. A unit holding none of the game's saves is
 * SIGIL_ERR_NOT_FOUND. Each of these refusals writes nothing:
 *   SIGIL_ERR_CONFLICT     the saves on disk changed since the last sync and req->overwrite_local is 0.
 *   SIGIL_ERR_UNCOLLECTED  a shared Saturn, Sega CD or Dreamcast volume changed since the last collect
 *                          or restore saw it: call collect for the game that ran last, then restore
 *                          again. `problem` names the volume. A volume the state holds no record of
 *                          is taken as it stands, the game's saves on it weighed by the conflict check.
 *   SIGIL_ERR_NO_SPACE     the saves don't fit; `problem` names the save, `blocks_short` its shortfall.
 *   SIGIL_ERR_REGION       a GameCube carried save belongs to another region than the game;
 *                          `problem` names it.
 *   SIGIL_ERR_DAMAGED      a file the saves go in is damaged and req->repair is 0; it isn't a
 *                          card sigil can read at all; or it holds a corrupt save that may be the
 *                          game's or a companion's. Only the first lifts with
 *                          repair; for a corrupt save, pass the file to sigil_card_repair,
 *                          write back what it repaired, and collect again. `problem` names
 *                          the file.
 *   SIGIL_ERR_NO_TARGET    the unit holds a volume the emulator's settings keep no file for (a cart,
 *                          a VMU port), or on a layout with profiles a member no folder of the game
 *                          takes, an account save with no profile there, or one whose folder lies
 *                          outside the save root; `problem` names the unit member.
 *   SIGIL_ERR_AMBIGUOUS    more than one file could be the emulator's card (Dolphin raw cards of two
 *                          sizes) and the options don't say which, or on a layout with profiles more
 *                          than one profile could take the saves, or the options make one file two
 *                          of the game's volumes (Sega CD content named like genesis_plus_gx's
 *                          shared cart); `problem` names them, one per line.
 *                          When the client doesn't know which profile the user plays as, it asks them
 *                          (`profiles`, or sigil_save_profiles) and passes `profile`.
 *                          Collect refuses the same way.
 *   SIGIL_ERR_UNSUPPORTED_FORMAT  on a layout with profiles, two unit members go to one file. On
 *                          N64, a lone file's stored name names another save type than its bytes
 *                          hold (a pak name on SRAM, an SRAM name on a pak); `problem` names the
 *                          unit as `unit_name` gave it.
 *   SIGIL_ERR_IO           a unit member's path would leave the save root, or a file the listing
 *                          holds won't open through save.open. Collect refuses the same way, so a
 *                          file it can't read never counts as no saves.
 *   SIGIL_ERR_EXISTS       Dolphin's GCI folder holds other games' files under every name Dolphin
 *                          would give a new save, so it would write over one; `problem` names the save.
 *                          Or on a Saturn, Sega CD or Dreamcast volume a save the owner rules don't
 *                          give the game has the name of a unit save, so the unit's can't go beside
 *                          it; `problem` names each such save, one per line. Ask the user whether it
 *                          is the game's and pass it in req->claimed: restore then replaces it.
 *   SIGIL_ERR_INVALID_ARG  a file the layout row names comes from an option the request doesn't
 *                          send, or sends empty, and the emulator has no default for (xemu's
 *                          hdd_path); `problem` names the option's key. Collect refuses the same
 *                          way. Any other bad request returns it with `problem` empty and *out NULL.
 * With these, *out is set as well; free it as usual.
 * A write, read-back, rename or removal that fails is SIGIL_ERR_IO with *out set, `problem`
 * naming the file and `state` filled: store it as after a restore that succeeded. With
 * req->rename nothing was written unless a rename or removal failed. When files were written,
 * the state records the restore as unfinished: the next collect sets `restore_again` instead of
 * `changed`, and the next restore takes the files on disk as sigil's own, raising no conflict. */
SIGIL_API int  sigil_restore(const sigil_sync_request *req, const uint8_t *unit, size_t unit_len,
                             sigil_sync_result **out);
/* sigil_restore, reading the unit through `unit`, whose size must be known. On a layout with
 * profiles sigil reads the unit's central directory and each member in chunks (a stored member
 * as a range of `unit`, a deflated one inflated as it is read), hashes the files on disk in
 * chunks, and writes each member through req->write_from, or `write`
 * with that one member read whole; Argosy's hardcore marker is found by reading the unit's last
 * bytes. Other units are read whole, then restored as sigil_restore restores them. Refusals are
 * sigil_restore's; a stream that won't read is SIGIL_ERR_IO. */
SIGIL_API int  sigil_restore_from(const sigil_sync_request *req, const sigil_io *unit, sigil_sync_result **out);
SIGIL_API void sigil_sync_result_free(sigil_sync_result *result);
/* Writes to `out` the identity_hash that collect and restore give `unit`, a unit as RomM stores it,
 * for a game on `platform` (a slug) whose ROM has the SIGIL_FEATURE_* bits `features`. Only gb and
 * gbc: another platform returns SIGIL_ERR_UNSUPPORTED_FORMAT. A unit sigil can't read returns its
 * error, as restore would. "" for a RAM with every byte 0xFF, which holds no save. */
SIGIL_API int  sigil_unit_identity(const char *platform, uint32_t features, const uint8_t *unit, size_t unit_len,
                                   char out[33]);

/* ---- Save folders (docs/sync.md, "Save folders") -------------------------------
 * A folder on a local file system as a save root: sigil lists it and gives the
 * request the callbacks that read and write it, so a client with a path needs
 * no file code of its own. */

typedef struct sigil_save_folder sigil_save_folder;

/* Opens the folder `root` (UTF-8, '/' or on Windows '\' separated) as the save
 * root of `req` and fills `req`:
 *   listing, listing_count  when `listing` is NULL: the files directly in
 *                           `root`, and those under each folder
 *                           sigil_save_layout_subdirs names for `req->layout`,
 *                           12 levels deep. On a layout with profiles whose
 *                           top folder (sigil_save_layout_top) isn't in `root`,
 *                           the subfolders are listed under each folder up to
 *                           5 levels below `root` that holds the top folder.
 *                           Paths are '/' separated; each name is as the
 *                           directory spells it, under the subfolder as the
 *                           layout spells it, so on a case-insensitive file
 *                           system a subfolder found under another case is
 *                           listed in the layout's case. On a layout with
 *                           profiles an empty folder is listed too, its path
 *                           ending in '/'. The temporary
 *                           files sigil writes, named `.sigil-<...>.tmp`,
 *                           are never listed, and a folder holding only those
 *                           is empty.
 *   open, open_ctx          opens a listed file for reading.
 *   root_path               `root`, when NULL.
 * The folder need not exist: it lists as empty. `root` is taken as given;
 * sigil_save_base gives the folder to open for a path inside an emulator's
 * profile folders. Every path a callback is given resolves under `root`: one
 * with a ".." segment, an absolute one, or one whose symbolic links lead
 * outside `root` fails, and the listing leaves out a link that leads outside.
 * `*out` stays valid, and so do the pointers it filled `req` with, until
 * sigil_save_folder_free. The listing is the folder's contents at open and
 * doesn't follow later writes, so open a folder for each call that reads a
 * listing. SIGIL_ERR_IO when `root` is a file or can't be
 * listed; SIGIL_ERR_INVALID_ARG for a NULL argument. */
SIGIL_API int  sigil_save_folder_open(const char *root, sigil_save_request *req, sigil_save_folder **out);
/* sigil_save_folder_open for `req->save`, also filling write, write_at,
 * write_from, remove, rename, make_dir and write_ctx, and deleting the `.sigil-<...>.tmp`
 * files a write that never finished left in the folders it lists. rename moves
 * the file over its target, which keeps its permissions, and stores the
 * folder. write and write_from write a temporary file
 * in the target's folder, store it (fsync, FlushFileBuffers), then rename it
 * over the target (rename(2), ReplaceFileW), keeping the target's permissions,
 * and make the folders above it. A target that is a link inside `root` is
 * written where the link leads. write_at writes in place and stores before it
 * returns. remove deletes a file, or with a trailing '/' an empty folder; a
 * link is removed itself, not what it leads to. Each callback returns 0, or -1
 * having changed nothing it was asked to keep. */
SIGIL_API int  sigil_sync_folder_open(const char *root, sigil_sync_request *req, sigil_save_folder **out);
SIGIL_API void sigil_save_folder_free(sigil_save_folder *folder);

SIGIL_API const char *sigil_strerror(int code);
SIGIL_API const char *sigil_version(void);

#ifdef __cplusplus
}
#endif

#endif
