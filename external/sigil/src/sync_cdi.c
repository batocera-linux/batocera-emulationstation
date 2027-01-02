// SPDX-License-Identifier: MPL-2.0
/* Collect and restore for the Philips CD-i, whose saves live in the player's
 * NVRAM: the 8 KiB of an MK48T08 timekeeper, the last 8 bytes its clock
 * registers. OpenCDi and SAME CDi keep the same bytes at the same offsets.
 *
 * - OpenCDi (12b4a2b, v0.4.4) maps the timekeeper at 0x320000-0x323FFF on
 *   the even addresses, the offset being (address - 0x320000) >> 1
 *   (src/bus.rs), into an 8192-byte array with the clock at 8184-8191
 *   (src/nvram.rs Timekeeper), and hands that array to the frontend as its
 *   save RAM, which RetroArch keeps as {stem}.srm
 *   (crates/opencdi-libretro/src/lib.rs retro_get_memory_data).
 * - SAME CDi (5c1e80d) maps the same range with umask16(0xff00), the same
 *   offsets (src/mame/drivers/cdi.cpp), and writes the timekeeper's 0x2000
 *   bytes whole (src/devices/machine/timekpr.cpp nvram_write) to
 *   cdimono1/mk48t08 in its NVRAM folder (src/emu/machine.cpp
 *   nvram_filename; the core forces cdimono1, retro_init.cpp).
 *
 * Both set the clock registers when the game starts, OpenCDi from the host's
 * clock on its first frame (lib.rs retro_run, seed_rtc_from_host) and SAME
 * CDi from the system time after reading the file (timekpr.cpp nvram_read,
 * counters_to_ram), so the identity leaves them out: a start that sets
 * only the clock keeps it. The unit is the 8 KiB as the file holds them,
 * and restore writes it unchanged for either emulator. */
#include "sync_internal.h"

#define CDI_NVRAM      0x2000u   /* the MK48T08's size, timekpr.cpp */
#define CDI_CLOCK      0x1FF8u   /* the first clock register, nvram.rs and timekpr.cpp */
#define CDI_SAME_NAME  "cdimono1/mk48t08"

static void identity_of(const uint8_t *nvram, char out[33]) {
    sigil_md5_of(nvram, CDI_CLOCK, out);
}

/* SAME CDi's file as a zip of its NVRAM folder holds it, as clients
 * uploaded the folder before sigil: `<stem>/cdimono1/mk48t08`. */
static bool same_cdi_member(const char *name) {
    size_t n = strlen(name), k = strlen(CDI_SAME_NAME);
    return n == k ? strcmp(name, CDI_SAME_NAME) == 0
                  : n > k && name[n - k - 1] == '/' && strcmp(name + n - k, CDI_SAME_NAME) == 0;
}

/* Takes the one member of a zipped SAME CDi folder into `*ctx`, a
 * malloc'd copy of the NVRAM; refuses a second member, another name, or a
 * size but 8 KiB. */
static int take_member(void *ctx, const sigil_zip_member *m) {
    uint8_t **nvram = (uint8_t **)ctx;
    if (*nvram || !same_cdi_member(m->name)) return SIGIL_ERR_UNSUPPORTED_FORMAT;
    if (!m->len) return SIGIL_ERR_NOT_FOUND;
    if (m->len != CDI_NVRAM) return SIGIL_ERR_UNSUPPORTED_FORMAT;
    *nvram = (uint8_t *)malloc(CDI_NVRAM);
    if (!*nvram) return SIGIL_ERR_OOM;
    memcpy(*nvram, m->data, CDI_NVRAM);
    return SIGIL_OK;
}

/* The NVRAM a unit carries: the raw 8 KiB, or a zip of SAME CDi's NVRAM
 * folder holding the one file. Any other size is a player sigil hasn't
 * read (the CD-i 490's 32 KiB) and is refused. `*nvram` is malloc'd. */
static int read_unit(const uint8_t *unit, size_t len, uint8_t **nvram, sigil_sync_result *r) {
    *nvram = NULL;
    if (len < 4 || sigil_read_le32(unit) != 0x04034b50u) {
        if (!len) return SIGIL_ERR_NOT_FOUND;
        if (len != CDI_NVRAM) return SIGIL_ERR_UNSUPPORTED_FORMAT;
        r->shape = SIGIL_SAVE_SHAPE_SINGLE;
        *nvram = (uint8_t *)malloc(CDI_NVRAM);
        if (!*nvram) return SIGIL_ERR_OOM;
        memcpy(*nvram, unit, CDI_NVRAM);
        return SIGIL_OK;
    }
    int rc = sigil_sync_cart_read_zip(unit, len, CDI_NVRAM, take_member, nvram, r);
    if (rc == SIGIL_OK && !*nvram) rc = SIGIL_ERR_NOT_FOUND;
    if (rc != SIGIL_OK) {
        free(*nvram);
        *nvram = NULL;
        return rc;
    }
    r->shape = SIGIL_SAVE_SHAPE_FOLDER;
    return SIGIL_OK;
}

/* The game's NVRAM file, NULL when there's none; a file of any size but
 * 8 KiB is refused. */
static int read_local(const sigil_sync_request *req, const sigil_sync_cart_file *f, uint8_t **nvram) {
    size_t len = 0;
    int rc = sigil_sync_cart_read(req, f, CDI_NVRAM + 1, nvram, &len);
    if (rc == SIGIL_OK && *nvram && len != CDI_NVRAM) {
        free(*nvram);
        *nvram = NULL;
        rc = SIGIL_ERR_UNSUPPORTED_FORMAT;
    }
    return rc;
}

int sigil_sync_collect_cdi(sigil_sync_ctx *x, sigil_sync_result *r) {
    sigil_sync_cart_file f;
    uint8_t *nvram = NULL;
    int rc = sigil_sync_cart_file_of(x->req, &f);
    if (rc == SIGIL_OK) rc = read_local(x->req, &f, &nvram);
    if (rc == SIGIL_OK && nvram) {
        identity_of(nvram, r->identity_hash);
        sigil_md5_of(nvram, CDI_NVRAM, r->content_hash);
        r->data = nvram;
        r->len = CDI_NVRAM;
        r->shape = SIGIL_SAVE_SHAPE_SINGLE;
        sigil_sync_cart_name(x->req, ".srm", r->artifact, sizeof(r->artifact));
        nvram = NULL;
    }
    free(nvram);
    return rc;
}

int sigil_sync_restore_cdi(sigil_sync_ctx *x, const uint8_t *unit, size_t len, sigil_sync_result *r,
                           char local_identity[33]) {
    uint8_t *nvram = NULL;
    int rc = read_unit(unit, len, &nvram, r);
    if (rc != SIGIL_OK) return rc;
    identity_of(nvram, r->identity_hash);

    sigil_sync_cart_file f;
    uint8_t *local = NULL;
    rc = sigil_sync_cart_file_of(x->req, &f);
    if (rc == SIGIL_OK) rc = read_local(x->req, &f, &local);
    if (rc == SIGIL_OK && local) identity_of(local, local_identity);
    free(local);
    bool already = false;
    if (rc == SIGIL_OK && sigil_sync_blocks_restore(x, local_identity, r->identity_hash,
                                                    sigil_sync_state_get(&x->state, "synced", x->game), &already)) {
        r->conflict = 1;
        rc = SIGIL_ERR_CONFLICT;
    }
    if (rc == SIGIL_OK && !f.path[0]) {
        sigil_sync_cart_name(x->req, ".srm", r->problem, sizeof(r->problem));
        rc = SIGIL_ERR_NO_TARGET;
    }
    if (rc == SIGIL_OK && !sigil_sync_file_holds(x->req, f.path, nvram, CDI_NVRAM)) {
        rc = sigil_sync_put(x->req, f.path, nvram, CDI_NVRAM);
    }
    free(nvram);
    return rc;
}
