// SPDX-License-Identifier: MPL-2.0
#include "sigil_internal.h"

/* A Saturn disc boots from the IP.BIN header in the first sector of its data
 * track, which starts with the hardware id "SEGA SEGASATURN" and holds the
 * product number at 0x20 (Cs2GetIP in yabause/src/cs2.c, libretro/yabause
 * at 80f30eb). The product number's width varies: the version that follows
 * it ("V1.000") starts at 0x2A on most discs, at 0x28 on Battle Arena
 * Toshinden Remix (USA) ("MK-81029V1.000"), and is missing on Swagman
 * (Europe). Beetle Saturn takes the 16 bytes from 0x20, cuts them at the
 * last 'V' and trims what precedes it (CalcGameID in disc.c,
 * libretro/beetle-saturn-libretro at 0094b49); sigil does the same, and
 * trims the whole 16 bytes when there is no 'V'. */

#define SATURN_MAGIC       "SEGA SEGASATURN"
#define SATURN_MAGIC_LEN   15
#define SATURN_PRODUCT_OFF 0x20
#define SATURN_ID_LEN      SIGIL_SATURN_PRODUCT_LEN

static size_t up_to_version(const uint8_t *field) {
    size_t len = 0;
    while (len < SATURN_ID_LEN && field[len] != '\0') len++;
    for (size_t i = len; i > 0; i--) {
        if (field[i - 1] == 'V') return i - 1;
    }
    return len;
}

int sigil_extract_saturn(const sigil_io *io, const char *filename_hint,
                         const sigil_options *opts, sigil_result *out) {
    (void)filename_hint;
    (void)opts;

    sigil_result_init(out);
    out->platform = SIGIL_PLATFORM_SATURN;
    out->usage    = SIGIL_USAGE_FILE_PREFIX;

    if (!io || !io->read) return SIGIL_ERR_INVALID_ARG;

    uint8_t header[SATURN_PRODUCT_OFF + SATURN_ID_LEN];
    int rc = sigil_io_read_exact(io, 0, header, sizeof(header));
    if (rc != SIGIL_OK) return rc;
    if (memcmp(header, SATURN_MAGIC, SATURN_MAGIC_LEN) != 0) return SIGIL_ERR_NOT_FOUND;

    const uint8_t *field = header + SATURN_PRODUCT_OFF;
    rc = sigil_sega_product_field(field, up_to_version(field), out->title_id, sizeof(out->title_id));
    if (rc != SIGIL_OK) return rc;

    memcpy(out->raw_serial, out->title_id, strlen(out->title_id) + 1);
    out->source = SIGIL_SOURCE_BINARY;
    return SIGIL_OK;
}
