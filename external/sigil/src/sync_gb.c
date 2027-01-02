// SPDX-License-Identifier: MPL-2.0
/* Collect and restore for Game Boy and Game Boy Color carts. Cart RAM is the
 * same bytes in every emulator; the MBC3 clock is not (clock_gb.h). The unit
 * is the RAM alone for a cart without a clock, and for a cart with one a zip
 * of save.sram and, when the emulator kept a clock, clock.rtc in the 48-byte
 * VBA layout. Its identity covers the RAM only, less the scratch ranges of a
 * game that keeps them there, so a clock that ticked or a menu that opened
 * isn't a new save. A RAM with every byte 0xFF holds no save: it is how the
 * emulators fill RAM no game has written (mGBA src/gb/gb.c GBResizeSram at
 * e31759b2; gambatte initstate.cpp setInitState at c0d68b55; SameBoy
 * Core/mbc.c GB_configure_cart at ea667ad7; TGB Dual gb_core/rom.cpp load_rom
 * at 0392c9c4; Gearboy MBC1MemoryRule and MBC3MemoryRule Reset at c4097072;
 * VBA-M v2.2.3 src/core/gb/gb.cpp gbInitializeRom, which fills a TAMA5
 * cart's with 0x00). */
#include "sync_internal.h"
#include "clock_gb.h"
#include "scratch_gb.h"
#include <time.h>

#define GB_MAX_RAM   (128u * 1024u)
#define GB_SRAM_NAME "save.sram"
#define GB_CLOCK_NAME "clock.rtc"

/* The clock format a core writes, by layout id; -1 when sigil doesn't know the core. */
static int core_clock(const char *layout) {
    static const struct { const char *layout; int format; } CORES[] = {
        { "gambatte", SIGIL_GB_CLOCK_GAMBATTE },
        { "mgba", SIGIL_GB_CLOCK_MGBA },
        { "sameboy", SIGIL_GB_CLOCK_SAMEBOY_LIBRETRO },
        { "tgbdual", SIGIL_GB_CLOCK_TGB_DUAL },
        { "vbam", SIGIL_GB_CLOCK_VBA },
    };
    for (size_t i = 0; layout && i < sizeof(CORES) / sizeof(CORES[0]); i++) {
        if (strcmp(CORES[i].layout, layout) == 0) return CORES[i].format;
    }
    return -1;
}

/* The clock format of an .rtc of `len` bytes: the core's when it writes that
 * size, else the one format of that size (48 bytes: VBA). */
static int clock_format(const char *layout, size_t len) {
    int core = core_clock(layout);
    if (core >= 0 && sigil_gb_clock_size((sigil_gb_clock_format)core) == len) return core;
    static const sigil_gb_clock_format BY_SIZE[] = {
        SIGIL_GB_CLOCK_VBA, SIGIL_GB_CLOCK_VBA32, SIGIL_GB_CLOCK_GAMBATTE, SIGIL_GB_CLOCK_MESEN2,
        SIGIL_GB_CLOCK_SAMEBOY_LIBRETRO, SIGIL_GB_CLOCK_TGB_DUAL,
    };
    for (size_t i = 0; i < sizeof(BY_SIZE) / sizeof(BY_SIZE[0]); i++) {
        if (sigil_gb_clock_size(BY_SIZE[i]) == len) return BY_SIZE[i];
    }
    return -1;
}

/* A game's save: its cart RAM and, when known, its clock. */
typedef struct {
    uint8_t       *ram;
    size_t         ram_len;
    size_t         stored_len;   /* the RAM's length as the file held it, before MBC2's conversion */
    bool           has_clock;
    sigil_gb_clock clock;
} gb_save;

static void gb_free(gb_save *s) {
    free(s->ram);
    memset(s, 0, sizeof(*s));
}

static uint32_t features_of(const sigil_sync_request *req) {
    return req->save.result ? req->save.result->features : req->save.features;
}

static bool clock_cart(const sigil_sync_request *req) {
    return (features_of(req) & SIGIL_FEATURE_RTC) != 0;
}

/* ---- MBC2 ------------------------------------------------------------------------
 * MBC2's RAM is 512 four-bit cells. mGBA packs two to a byte (256 bytes, the
 * even address in the low nibble); SameBoy, VBA-M, Gearboy and Mesen2 keep
 * one per byte in the low nibble (512); gambatte and TGB Dual keep the
 * cart's whole 8 KiB address range (8192), the cells in its first 512
 * bytes. The neutral form is 512 bytes, each cell in the low nibble and
 * 0xF above it, as the cart reads back. */

#define MBC2_CELLS  512u
#define MBC2_PACKED 256u
#define MBC2_SPAN   8192u

/* A 256 or 512-byte RAM is MBC2's whatever the request says: no other cart
 * has RAM of that size. 8 KiB is MBC2's only when the header says so. */
static bool mbc2(const sigil_sync_request *req, size_t len) {
    return (features_of(req) & SIGIL_FEATURE_MBC2) || len == MBC2_PACKED || len == MBC2_CELLS;
}

/* The MBC2 form a core stores. */
static size_t mbc2_form(const char *layout) {
    static const struct { const char *layout; size_t form; } FORMS[] = {
        { "mgba", MBC2_PACKED }, { "mgba_standalone", MBC2_PACKED },
        { "gambatte", MBC2_SPAN }, { "tgbdual", MBC2_SPAN },
    };
    for (size_t i = 0; layout && i < sizeof(FORMS) / sizeof(FORMS[0]); i++) {
        if (strcmp(FORMS[i].layout, layout) == 0) return FORMS[i].form;
    }
    return MBC2_CELLS;
}

/* Turns `s`'s RAM, in any of the three forms, into the neutral 512 bytes. */
static int mbc2_to_neutral(gb_save *s) {
    uint8_t *cells = (uint8_t *)malloc(MBC2_CELLS);
    if (!cells) return SIGIL_ERR_OOM;
    memset(cells, 0xFF, MBC2_CELLS);
    for (size_t i = 0; i < MBC2_CELLS; i++) {
        if (s->ram_len == MBC2_PACKED) {
            uint8_t pair = s->ram[i / 2];
            cells[i] = (uint8_t)(0xF0 | (i % 2 ? pair >> 4 : pair & 0x0F));
        } else if (i < s->ram_len) {
            cells[i] = (uint8_t)(0xF0 | (s->ram[i] & 0x0F));
        }
    }
    free(s->ram);
    s->ram = cells;
    s->ram_len = MBC2_CELLS;
    return SIGIL_OK;
}

/* The neutral cells in `form`; an 8 KiB span holds 0xFF past them. `out` holds `form` bytes. */
static void mbc2_from_neutral(const uint8_t cells[MBC2_CELLS], size_t form, uint8_t *out) {
    if (form == MBC2_PACKED) {
        for (size_t i = 0; i < MBC2_PACKED; i++) {
            out[i] = (uint8_t)((cells[2 * i] & 0x0F) | (cells[2 * i + 1] & 0x0F) << 4);
        }
        return;
    }
    memset(out, 0xFF, form);
    memcpy(out, cells, MBC2_CELLS);
}

/* Takes MBC2 RAM into the neutral form; other RAM as it is. */
static int normalize(const sigil_sync_request *req, gb_save *s) {
    s->stored_len = s->ram_len;
    return s->ram && mbc2(req, s->ram_len) ? mbc2_to_neutral(s) : SIGIL_OK;
}

/* Cart RAM sizes are multiples of 512 bytes; standalone mGBA, VBA-M, SameBoy
 * and Gearboy append the clock to the .sav, and write the clock alone for a
 * cart with a clock and no RAM. The footer's length, or 0. */
static size_t footer_of(size_t len) {
    if (len % 512 == 0) return 0;
    if (len >= 48 && (len - 48) % 512 == 0) return 48;
    if (len >= 44 && (len - 44) % 512 == 0) return 44;
    return 0;
}

/* The pairing a .sav's 48-byte clock footer uses: mGBA's own, VBA's for
 * VBA-M, SameBoy, Gearboy and a .sav from an emulator sigil doesn't know. */
static sigil_gb_clock_format footer_format(const char *layout) {
    return layout && strcmp(layout, "mgba_standalone") == 0 ? SIGIL_GB_CLOCK_MGBA : SIGIL_GB_CLOCK_VBA;
}

/* Takes RAM, with a clock footer in `pairing` when it has one. An empty file
 * (mGBA leaves one for a cart without RAM) holds no save. */
static int take_ram(gb_save *s, const uint8_t *data, size_t len, sigil_gb_clock_format pairing) {
    if (!len) return SIGIL_OK;
    size_t footer = footer_of(len);
    free(s->ram);
    s->ram_len = len - footer;
    s->ram = (uint8_t *)malloc(s->ram_len ? s->ram_len : 1);
    if (!s->ram) return SIGIL_ERR_OOM;
    memcpy(s->ram, data, s->ram_len);
    if (!footer) return SIGIL_OK;
    bool lossy = false;
    sigil_gb_clock_format format = footer == 48 ? pairing : SIGIL_GB_CLOCK_VBA32;
    s->has_clock = sigil_gb_clock_read(format, data + s->ram_len, footer, 0, &s->clock, &lossy) == SIGIL_OK;
    return SIGIL_OK;
}

static int take_clock(gb_save *s, int format, const uint8_t *data, size_t len) {
    bool lossy = false;
    if (format < 0) return SIGIL_ERR_UNSUPPORTED_FORMAT;
    int rc = sigil_gb_clock_read((sigil_gb_clock_format)format, data, len, (int64_t)time(NULL), &s->clock, &lossy);
    s->has_clock = rc == SIGIL_OK;
    return rc;
}

/* The game's files: the RAM file and the clock file the layout names. */
typedef struct {
    char ram[SIGIL_SAVE_PATH_MAX];
    bool ram_present;
    char rtc[SIGIL_SAVE_PATH_MAX];   /* "" when the layout keeps no clock file */
    bool rtc_present;
} gb_files;

static int files_of(const sigil_sync_request *req, gb_files *f) {
    memset(f, 0, sizeof(*f));
    sigil_save_unit *unit = NULL;
    int rc = sigil_save_resolve(&req->save, &unit);
    if (rc != SIGIL_OK) return rc;
    for (size_t i = 0; i < unit->member_count + unit->expected_count; i++) {
        bool present = i < unit->member_count;
        const sigil_save_member *m = present ? &unit->members[i] : &unit->expected[i - unit->member_count];
        bool rtc = m->role == SIGIL_SAVE_ROLE_RTC;
        char *path = rtc ? f->rtc : f->ram;
        if (path[0]) continue;
        snprintf(path, SIGIL_SAVE_PATH_MAX, "%s", m->path);
        if (rtc) f->rtc_present = present;
        else f->ram_present = present;
    }
    sigil_save_unit_free(unit);
    return SIGIL_OK;
}

static int read_local(const sigil_sync_request *req, const gb_files *f, gb_save *s) {
    memset(s, 0, sizeof(*s));
    uint8_t *data = NULL;
    size_t len = 0;
    int rc = SIGIL_OK;
    if (f->ram_present) {
        rc = sigil_sync_read_file(req, f->ram, GB_MAX_RAM + 64, &data, &len);
        if (rc == SIGIL_OK) rc = take_ram(s, data, len, footer_format(req->save.layout));
        if (rc == SIGIL_OK) rc = normalize(req, s);
        free(data);
    }
    if (rc == SIGIL_OK && f->rtc_present) {
        data = NULL;
        rc = sigil_sync_read_file(req, f->rtc, 64, &data, &len);
        if (rc == SIGIL_OK) take_clock(s, clock_format(req->save.layout, len), data, len);
        free(data);
    }
    return rc == SIGIL_ERR_NOT_FOUND ? SIGIL_ERR_IO : rc;
}

/* A cart with a clock and no RAM holds one: its clock. */
static bool holds_save(const gb_save *s) {
    return s->ram && !sigil_sync_cart_erased(s->ram, s->ram_len);
}

/* The save's identity: the RAM's md5 with any scratch ranges as zeros
 * (scratch_gb.c), the same for a raw RAM and a clock cart's zip. Empty for
 * an erased RAM, so one never blocks a restore. */
static void identity_of(const sigil_sync_request *req, const gb_save *s, char out[33]) {
    out[0] = '\0';
    if (holds_save(s)) sigil_gb_ram_identity(features_of(req), s->ram, s->ram_len, out);
}

int sigil_sync_collect_gb(sigil_sync_ctx *x, sigil_sync_result *r) {
    gb_files f;
    gb_save s;
    memset(&s, 0, sizeof(s));
    int rc = files_of(x->req, &f);
    if (rc == SIGIL_OK) rc = read_local(x->req, &f, &s);
    if (rc == SIGIL_OK && holds_save(&s)) {
        identity_of(x->req, &s, r->identity_hash);
        uint8_t clock[48];
        bool lossy = false;
        bool clocked = clock_cart(x->req) && s.has_clock &&
                       sigil_gb_clock_write(SIGIL_GB_CLOCK_VBA, &s.clock, clock, &lossy) == SIGIL_OK;
        if (!clocked) {
            r->data = (uint8_t *)malloc(s.ram_len ? s.ram_len : 1);
            if (!r->data) rc = SIGIL_ERR_OOM;
            else memcpy(r->data, s.ram, s.ram_len);
            r->len = s.ram_len;
            sigil_md5_of(s.ram, s.ram_len, r->content_hash);
            r->shape = SIGIL_SAVE_SHAPE_SINGLE;
        } else {
            sigil_zip_member members[2] = { { GB_SRAM_NAME, s.ram, s.ram_len }, { GB_CLOCK_NAME, clock, sizeof(clock) } };
            size_t n = 2;
            sigil_named_md5 parts[2];
            for (size_t i = 0; i < n; i++) {
                snprintf(parts[i].name, sizeof(parts[i].name), "%s", members[i].name);
                sigil_md5_of(members[i].data, members[i].len, parts[i].md5);
            }
            sigil_named_hash(parts, n, r->content_hash);
            rc = sigil_zip_store(members, n, &r->data, &r->len);
            r->shape = SIGIL_SAVE_SHAPE_MULTI;
        }
        sigil_sync_cart_name(x->req, r->shape == SIGIL_SAVE_SHAPE_MULTI ? ".zip" : ".srm", r->artifact,
                             sizeof(r->artifact));
    }
    gb_free(&s);
    return rc;
}

/* ---- restore ------------------------------------------------------------------ */

/* One member of a zipped unit: the RAM as save.sram or an emulator's .srm
 * or .sav, the clock as clock.rtc or an emulator's .rtc. */
static int take_zip_member(void *ctx, const sigil_zip_member *m) {
    gb_save *s = (gb_save *)ctx;
    if (strcmp(m->name, GB_SRAM_NAME) == 0 || sigil_ends_with(m->name, ".srm") || sigil_ends_with(m->name, ".sav")) {
        return take_ram(s, m->data, m->len, SIGIL_GB_CLOCK_VBA);
    }
    if (strcmp(m->name, GB_CLOCK_NAME) == 0) return take_clock(s, SIGIL_GB_CLOCK_VBA, m->data, m->len);
    if (sigil_ends_with(m->name, ".rtc")) return take_clock(s, clock_format(NULL, m->len), m->data, m->len);
    return SIGIL_ERR_UNSUPPORTED_FORMAT;
}

/* The save a unit carries: the neutral RAM or zip, a raw .srm or .sav
 * (with its clock footer), or a zip of an emulator's .srm and .rtc. */
static int read_unit(const uint8_t *unit, size_t len, gb_save *s, sigil_sync_result *r) {
    memset(s, 0, sizeof(*s));
    if (len < 4 || sigil_read_le32(unit) != 0x04034b50u) {
        r->shape = SIGIL_SAVE_SHAPE_SINGLE;
        return len ? take_ram(s, unit, len, SIGIL_GB_CLOCK_VBA) : SIGIL_ERR_NOT_FOUND;
    }
    int rc = sigil_sync_cart_read_zip(unit, len, GB_MAX_RAM + 64, take_zip_member, s, r);
    if (rc == SIGIL_OK && !s->ram) rc = SIGIL_ERR_NOT_FOUND;
    r->shape = SIGIL_SAVE_SHAPE_MULTI;
    return rc;
}

/* The clock file the restore writes: the format of the .rtc already there,
 * else the core's. -1 when there's nothing to write. */
static int target_clock(const sigil_sync_request *req, const gb_files *f, const gb_save *in) {
    if (!in->has_clock || !f->rtc[0]) return -1;
    if (f->rtc_present) {
        uint8_t *data = NULL;
        size_t len = 0;
        int format = sigil_sync_read_file(req, f->rtc, 64, &data, &len) == SIGIL_OK ? clock_format(req->save.layout, len) : -1;
        free(data);
        if (format >= 0) return format;
    }
    return core_clock(req->save.layout);
}

/* The bytes of the RAM file: the RAM alone, or on a .sav for a clock cart
 * the RAM and the clock in the emulator's footer, the unit's clock or else
 * the one already there. A cart without a clock never gets a footer: VBA-M
 * stops saving a cart whose file runs past its RAM. */
static int ram_file(const sigil_sync_request *req, const char *path, const gb_save *in, const gb_save *local,
                    uint8_t **out, size_t *len) {
    if (mbc2(req, in->ram_len)) {
        bool known = local->stored_len == MBC2_PACKED || local->stored_len == MBC2_CELLS || local->stored_len == MBC2_SPAN;
        *len = known ? local->stored_len : mbc2_form(req->save.layout);
        *out = (uint8_t *)malloc(*len);
        if (!*out) return SIGIL_ERR_OOM;
        mbc2_from_neutral(in->ram, *len, *out);
        return SIGIL_OK;
    }
    const gb_save *timed = in->has_clock ? in : local->has_clock ? local : NULL;
    bool footer = sigil_ends_with(path, ".sav") && clock_cart(req) && timed;
    *len = in->ram_len + (footer ? 48 : 0);
    *out = (uint8_t *)malloc(*len ? *len : 1);
    if (!*out) return SIGIL_ERR_OOM;
    memcpy(*out, in->ram, in->ram_len);
    bool lossy = false;
    return footer ? sigil_gb_clock_write(footer_format(req->save.layout), &timed->clock, *out + in->ram_len, &lossy)
                  : SIGIL_OK;
}

int sigil_sync_restore_gb(sigil_sync_ctx *x, const uint8_t *unit, size_t len, sigil_sync_result *r,
                          char local_identity[33]) {
    gb_save in, local;
    gb_files f;
    memset(&local, 0, sizeof(local));
    int rc = read_unit(unit, len, &in, r);
    if (rc == SIGIL_OK) rc = normalize(x->req, &in);
    if (rc == SIGIL_OK) {
        identity_of(x->req, &in, r->identity_hash);
        rc = files_of(x->req, &f);
    }
    if (rc == SIGIL_OK) rc = read_local(x->req, &f, &local);
    if (rc == SIGIL_OK) identity_of(x->req, &local, local_identity);
    bool already = false;
    if (rc == SIGIL_OK && sigil_sync_blocks_restore(x, local_identity, r->identity_hash,
                                                    sigil_sync_state_get(&x->state, "synced", x->game), &already)) {
        r->conflict = 1;
        rc = SIGIL_ERR_CONFLICT;
    }
    /* An erased unit and no file have the same empty identity; the unit's
     * file is still written. */
    already = already && holds_save(&in);
    if (rc == SIGIL_OK && !f.ram[0]) {
        snprintf(r->problem, sizeof(r->problem), "%s", GB_SRAM_NAME);
        rc = SIGIL_ERR_NO_TARGET;
    }
    uint8_t *file = NULL;
    size_t file_len = 0;
    if (rc == SIGIL_OK && !already) rc = ram_file(x->req, f.ram, &in, &local, &file, &file_len);
    if (rc == SIGIL_OK && !already && !sigil_sync_file_holds(x->req, f.ram, file, file_len)) {
        rc = sigil_sync_put(x->req, f.ram, file, file_len);
    }
    free(file);
    int format = rc == SIGIL_OK && !already ? target_clock(x->req, &f, &in) : -1;
    if (format >= 0) {
        uint8_t clock[64];
        bool lossy = false;
        rc = sigil_gb_clock_write((sigil_gb_clock_format)format, &in.clock, clock, &lossy);
        size_t clock_len = sigil_gb_clock_size((sigil_gb_clock_format)format);
        if (rc == SIGIL_OK && !sigil_sync_file_holds(x->req, f.rtc, clock, clock_len)) {
            rc = sigil_sync_put(x->req, f.rtc, clock, clock_len);
        }
    }
    gb_free(&in);
    gb_free(&local);
    return rc;
}

int sigil_sync_identity_gb(uint32_t features, const uint8_t *unit, size_t len, char out[33]) {
    sigil_sync_request req;
    memset(&req, 0, sizeof(req));
    req.save.features = features;
    sigil_sync_result r;
    memset(&r, 0, sizeof(r));
    gb_save s;
    out[0] = '\0';
    int rc = read_unit(unit, len, &s, &r);
    if (rc == SIGIL_OK) rc = normalize(&req, &s);
    if (rc == SIGIL_OK) identity_of(&req, &s, out);
    gb_free(&s);
    return rc;
}
