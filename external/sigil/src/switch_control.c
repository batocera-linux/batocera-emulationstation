// SPDX-License-Identifier: MPL-2.0
#include "sigil_internal.h"

#include <stdlib.h>

/* The saves a game declares, from control.nacp in its Control NCA.
 *
 * The NCA's section 0 is a RomFS under an IVFC hash tree, whose header sits at
 * 0x8 of the section's FS header; the tree's sixth level is the RomFS (hactool
 * at 1d64a83: nca.h nca_header_t and nca_fs_header_t, ivfc.h ivfc_hdr_t,
 * romfs_hdr_t and romfs_fentry_t, nca.c nca_process_ivfc_section).
 *
 * control.nacp is ns's ApplicationControlProperty, whose
 * UserAccountSaveDataSize is at 0x3080 and DeviceSaveDataSize at 0x3090 (libnx
 * at 846b36e: nx/include/switch/nacp.h NacpStruct). A size of 0 declares no
 * save of that kind. */

#define NCA_CONTENT_TYPE_OFFSET 0x205
#define NCA_CONTENT_CONTROL     2
#define NCA_PROGRAM_ID_OFFSET   0x210
#define NCA_RIGHTS_ID_OFFSET    0x230

#define NCA_IVFC_OFFSET        0x408   /* section 0's FS header, past its first 8 bytes */
#define IVFC_LEVELS_OFFSET     0x10
#define IVFC_LEVEL_SIZE        0x18
#define IVFC_ROMFS_LEVEL       5

#define ROMFS_HEADER_SIZE      0x50
#define ROMFS_FILE_META_OFFSET 0x38
#define ROMFS_FILE_META_SIZE   0x40
#define ROMFS_DATA_OFFSET      0x48
#define ROMFS_FILE_HEADER      0x20
/* A control RomFS holds control.nacp and an icon per language. */
#define ROMFS_FILE_META_MAX    0x10000u

#define NACP_NAME              "control.nacp"
#define NACP_ACCOUNT_SIZE      0x3080
#define NACP_DEVICE_SIZE       0x3090
#define NACP_SIZE              0x4000u

/* Where control.nacp starts in the section whose RomFS is at `romfs`. */
static int find_nacp(const sigil_io *io, uint64_t nca_offset, const uint8_t *header, const uint8_t key[16],
                     uint64_t romfs, uint64_t *out) {
    uint8_t h[ROMFS_HEADER_SIZE];
    int rc = sigil_nca_read_section(io, nca_offset, header, key, romfs, h, sizeof h);
    if (rc != SIGIL_OK) return rc;
    uint64_t meta = sigil_read_le64(h + ROMFS_FILE_META_OFFSET);
    uint64_t meta_size = sigil_read_le64(h + ROMFS_FILE_META_SIZE);
    uint64_t data = sigil_read_le64(h + ROMFS_DATA_OFFSET);
    if (sigil_read_le64(h) != ROMFS_HEADER_SIZE || meta_size > ROMFS_FILE_META_MAX) return SIGIL_ERR_NOT_FOUND;

    uint8_t *files = (uint8_t *)malloc(meta_size ? (size_t)meta_size : 1);
    if (!files) return SIGIL_ERR_OOM;
    rc = sigil_nca_read_section(io, nca_offset, header, key, romfs + meta, files, (size_t)meta_size);
    for (uint64_t at = 0; rc == SIGIL_OK;) {
        if (at + ROMFS_FILE_HEADER > meta_size) {
            rc = SIGIL_ERR_NOT_FOUND;
            break;
        }
        const uint8_t *f = files + at;
        uint64_t name_len = sigil_read_le32(f + 0x1C);
        if (name_len > meta_size - at - ROMFS_FILE_HEADER) {
            rc = SIGIL_ERR_NOT_FOUND;
            break;
        }
        if (name_len == sizeof(NACP_NAME) - 1 && memcmp(f + ROMFS_FILE_HEADER, NACP_NAME, (size_t)name_len) == 0) {
            if (sigil_read_le64(f + 0x10) < NACP_SIZE) rc = SIGIL_ERR_NOT_FOUND;
            *out = romfs + data + sigil_read_le64(f + 0x08);
            break;
        }
        at += ROMFS_FILE_HEADER + ((name_len + 3) & ~3ull);
    }
    free(files);
    return rc;
}

static uint32_t declared_saves(const sigil_io *io, uint64_t nca_offset, const uint8_t *header, const uint8_t key[16]) {
    const uint8_t *ivfc = header + NCA_IVFC_OFFSET;
    if (memcmp(ivfc, "IVFC", 4) != 0) return 0;
    uint64_t romfs = sigil_read_le64(ivfc + IVFC_LEVELS_OFFSET + IVFC_ROMFS_LEVEL * IVFC_LEVEL_SIZE);
    uint64_t nacp = 0;
    uint8_t sizes[NACP_DEVICE_SIZE + 8 - NACP_ACCOUNT_SIZE];
    if (find_nacp(io, nca_offset, header, key, romfs, &nacp) != SIGIL_OK ||
        sigil_nca_read_section(io, nca_offset, header, key, nacp + NACP_ACCOUNT_SIZE, sizes, sizeof sizes) != SIGIL_OK) {
        return 0;
    }
    uint32_t features = SIGIL_FEATURE_SAVES_DECLARED;
    if (sigil_read_le64(sizes)) features |= SIGIL_FEATURE_ACCOUNT_SAVE;
    if (sigil_read_le64(sizes + NACP_DEVICE_SIZE - NACP_ACCOUNT_SIZE)) features |= SIGIL_FEATURE_DEVICE_SAVE;
    return features;
}

uint32_t sigil_switch_declared_saves(const sigil_io *io, const sigil_switch_files *files, const uint8_t header_key[32],
                                     const sigil_support *sup, const char application_id[17]) {
    uint32_t features = 0;
    for (uint32_t i = 0; i < files->count; i++) {
        uint64_t off, size;
        const char *name;
        size_t name_len;
        if (!sigil_switch_file(files, i, &off, &size, &name, &name_len)) continue;
        if (!sigil_switch_name_is_nca(name, name_len) || size < SIGIL_NCA_HEADER_SIZE) continue;

        uint8_t raw[SIGIL_NCA_HEADER_SIZE], header[SIGIL_NCA_HEADER_SIZE];
        if (sigil_io_read_exact(io, off, raw, sizeof raw) != SIGIL_OK ||
            sigil_nca_decrypt_header(raw, header_key, header) != SIGIL_OK ||
            header[NCA_CONTENT_TYPE_OFFSET] != NCA_CONTENT_CONTROL) {
            continue;
        }
        char id[17];
        sigil_hex_encode_8(header + NCA_PROGRAM_ID_OFFSET, id, true);
        if (strcmp(id, application_id) != 0) continue;

        uint8_t title_key[16], key[16];
        bool ticketed = sigil_switch_ticket_key(io, files, header + NCA_RIGHTS_ID_OFFSET, title_key);
        if (sigil_nca_section_key(header, sup, ticketed ? title_key : NULL, key) != SIGIL_OK) continue;
        features |= declared_saves(io, off, header, key);
    }
    return features;
}
