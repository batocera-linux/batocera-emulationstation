// SPDX-License-Identifier: MPL-2.0
#include "sigil_internal.h"

/* A Sega CD disc starts its data track with "SEGADISCSYSTEM" (cdd_load in
 * core/cd_hw/cdd.c, libretro/Genesis-Plus-GX at 51348f6). Genesis Plus GX
 * reads that sector's first 0x210 bytes as a Mega Drive ROM header, whose
 * type is the 2 bytes at 0x180 and product the 12 bytes at 0x182 (ROMTYPE,
 * ROMPRODUCT and getrominfo in core/loadrom.c at 51348f6). Discs pad the
 * product field with spaces in different places (`G-6005  -00`,
 * `G-6034- 00`); RetroArch's database scan removes every space from it
 * before matching (detect_scd_game in tasks/task_database_cue.c,
 * libretro/RetroArch at 090d171), as the save-name table does. A disc that
 * runs its product past 0x18D keeps only what fits, as Genesis Plus GX and
 * RetroArch read it: Loadstar (USA) gives `T-153015-0` and Mansion of Hidden Souls (USA)
 * `T-23015-`. */

#define SEGACD_MAGIC       "SEGADISCSYSTEM"
#define SEGACD_MAGIC_LEN   14
#define SEGACD_TYPE_OFF    0x180
#define SEGACD_PRODUCT_OFF 0x182
#define SEGACD_PRODUCT_LEN SIGIL_SEGACD_PRODUCT_LEN
#define SEGACD_HEADER_LEN  (SEGACD_PRODUCT_OFF + SEGACD_PRODUCT_LEN)

static int squeeze_spaces(const char *field, char *out, size_t cap) {
    size_t n = 0;
    for (; *field; field++) {
        if (*field == ' ') continue;
        if (n + 1 >= cap) return SIGIL_ERR_NOT_FOUND;
        out[n++] = *field;
    }
    out[n] = '\0';
    return SIGIL_OK;
}

int sigil_extract_segacd(const sigil_io *io, const char *filename_hint,
                         const sigil_options *opts, sigil_result *out) {
    (void)filename_hint;
    (void)opts;

    sigil_result_init(out);
    out->platform = SIGIL_PLATFORM_SEGACD;
    out->usage    = SIGIL_USAGE_FILE_PREFIX;

    if (!io || !io->read) return SIGIL_ERR_INVALID_ARG;

    uint8_t header[SEGACD_HEADER_LEN];
    int rc = sigil_io_read_exact(io, 0, header, sizeof(header));
    if (rc != SIGIL_OK) return rc;
    if (memcmp(header, SEGACD_MAGIC, SEGACD_MAGIC_LEN) != 0) return SIGIL_ERR_NOT_FOUND;

    char product[SEGACD_PRODUCT_LEN + 1];
    rc = sigil_sega_product_field(header + SEGACD_PRODUCT_OFF, SEGACD_PRODUCT_LEN, product, sizeof(product));
    if (rc != SIGIL_OK) return rc;
    rc = sigil_sega_product_field(header + SEGACD_TYPE_OFF, SEGACD_HEADER_LEN - SEGACD_TYPE_OFF, out->raw_serial,
                                  sizeof(out->raw_serial));
    if (rc != SIGIL_OK) return rc;
    rc = squeeze_spaces(product, out->title_id, sizeof(out->title_id));
    if (rc != SIGIL_OK) return rc;

    out->source = SIGIL_SOURCE_BINARY;
    return SIGIL_OK;
}
