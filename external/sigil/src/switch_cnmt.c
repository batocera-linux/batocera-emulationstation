// SPDX-License-Identifier: MPL-2.0
#include "sigil_internal.h"

#include <stdio.h>
#include <stdlib.h>

/* Meta NCA section 0 is a PartitionFs wrapped in HierarchicalSha256. Rather
 * than parse the hash-layer offsets we decrypt from the section start and
 * scan the plaintext for the inner PFS0, then read its single .cnmt entry.
 * Content-meta header (packaged): title_id u64 @0x0, version u32 @0x8,
 * meta_type u8 @0xC. */

#define CNMT_META_APPLICATION  0x80
#define CNMT_META_PATCH        0x81
#define CNMT_META_ADDON        0x82

/* Cap the section read; content-meta sections are a few KB and the PFS0
 * sits within the first hash-layer region regardless of total section size. */
#define CNMT_MAX_SECTION (16u * 1024 * 1024)

static int content_type_from_meta(uint8_t meta_type) {
    switch (meta_type) {
    case CNMT_META_APPLICATION: return SIGIL_SWITCH_CONTENT_APPLICATION;
    case CNMT_META_PATCH:       return SIGIL_SWITCH_CONTENT_PATCH;
    case CNMT_META_ADDON:       return SIGIL_SWITCH_CONTENT_ADDON;
    default:                    return SIGIL_SWITCH_CONTENT_UNKNOWN;
    }
}

/* The game a content belongs to. An update's and a DLC's CNMT name it in the
 * extended header's first field (switchbrew, "CNMT": PatchMetaExtendedHeader
 * and AddOnContentMetaExtendedHeader); without one, an update is its game's
 * id with 0x800 set and a DLC's id is its game's plus 0x1000 and an index, as
 * Eden builds them (at 56e628a: src/core/file_sys/registered_cache.h
 * GetUpdateTitleID, src/core/file_sys/common_funcs.h GetAOCBaseTitleID and
 * GetAOCID). */
static uint64_t application_of(uint64_t id, int content_type, uint64_t extended) {
    if (content_type == SIGIL_SWITCH_CONTENT_PATCH) return extended ? extended : id & ~0xFFFull;
    if (content_type == SIGIL_SWITCH_CONTENT_ADDON) return extended ? extended : (id & ~0xFFFull) - 0x1000;
    return id;
}

void sigil_switch_application_of_id(const char id[17], char out[17]) {
    uint64_t value = strtoull(id, NULL, 16);
    unsigned low = (unsigned)(value & 0xFFF);
    int type = low == 0 ? SIGIL_SWITCH_CONTENT_APPLICATION
             : low == 0x800 ? SIGIL_SWITCH_CONTENT_PATCH : SIGIL_SWITCH_CONTENT_ADDON;
    snprintf(out, 17, "%016llX", (unsigned long long)application_of(value, type, 0));
}

bool sigil_switch_title_keep(sigil_switch_title *best, bool *have, const sigil_switch_title *t) {
    bool application = t->content_type == SIGIL_SWITCH_CONTENT_APPLICATION;
    if (!*have || application) {
        *best = *t;
        *have = true;
    }
    return application;
}

/* Read the content-meta header from a .cnmt entry inside an in-memory PFS0. */
static int parse_inner_pfs0(const uint8_t *buf, size_t len,
                            sigil_switch_title *out) {
    sigil_pfs0_layout lay;
    if (sigil_pfs0_parse_header(buf, &lay) != SIGIL_OK) return SIGIL_ERR_NOT_FOUND;
    if (lay.data_off > len) return SIGIL_ERR_NOT_FOUND;

    const uint8_t *entries = buf + lay.entries_off;
    const uint8_t *strings = buf + lay.string_table_off;

    for (uint32_t i = 0; i < lay.file_count; i++) {
        const uint8_t *e = entries + (size_t)i * 24;
        uint64_t file_offset = sigil_read_le64(e);
        uint64_t file_size   = sigil_read_le64(e + 8);
        uint32_t name_offset = sigil_read_le32(e + 16);
        if (name_offset >= lay.string_table_size) continue;

        uint32_t name_end = name_offset;
        while (name_end < lay.string_table_size && strings[name_end] != 0) name_end++;
        size_t name_len = name_end - name_offset;
        const char *name = (const char *)strings + name_offset;
        if (name_len < 5) continue;
        if (memcmp(name + name_len - 5, ".cnmt", 5) != 0) continue;

        uint64_t abs = lay.data_off + file_offset;
        if (abs + 0x10 > len || file_size < 0x10) continue;

        const uint8_t *cnmt = buf + abs;
        sigil_hex_encode_8(cnmt, out->title_id, true);
        out->version = sigil_read_le32(cnmt + 0x08);
        out->content_type = content_type_from_meta(cnmt[0x0C]);
        out->from_cnmt = true;
        uint64_t extended = sigil_read_le16(cnmt + 0x0E) >= 8 && abs + 0x28 <= len && file_size >= 0x28
                                ? sigil_read_le64(cnmt + 0x20) : 0;
        uint8_t app[8];
        uint64_t app_id = application_of(sigil_read_le64(cnmt), out->content_type, extended);
        for (int b = 0; b < 8; b++) app[b] = (uint8_t)(app_id >> (8 * b));
        sigil_hex_encode_8(app, out->application_id, true);
        return SIGIL_OK;
    }
    return SIGIL_ERR_NOT_FOUND;
}

static int scan_for_cnmt(const uint8_t *buf, size_t len,
                         sigil_switch_title *out) {
    if (len < 16) return SIGIL_ERR_NOT_FOUND;
    for (size_t i = 0; i + 16 <= len; i++) {
        if (memcmp(buf + i, "PFS0", 4) != 0) continue;
        if (parse_inner_pfs0(buf + i, len - i, out) == SIGIL_OK) return SIGIL_OK;
    }
    return SIGIL_ERR_NOT_FOUND;
}

int sigil_cnmt_from_meta_nca(const sigil_io *io, uint64_t nca_offset,
                             const uint8_t decrypted_header[SIGIL_NCA_HEADER_SIZE],
                             const sigil_support *sup,
                             sigil_switch_title *out) {
    if (!io || !decrypted_header || !sup || !out) return SIGIL_ERR_INVALID_ARG;

    uint8_t key[16];
    int rc = sigil_nca_section_key(decrypted_header, sup, NULL, key);
    if (rc != SIGIL_OK) return rc;

    uint64_t sec_size = sigil_nca_section_size(decrypted_header);
    if (sec_size == 0) return SIGIL_ERR_NOT_FOUND;
    if (sec_size > CNMT_MAX_SECTION) sec_size = CNMT_MAX_SECTION;

    uint8_t *buf = (uint8_t *)malloc((size_t)sec_size);
    if (!buf) return SIGIL_ERR_OOM;
    rc = sigil_nca_read_section(io, nca_offset, decrypted_header, key, 0, buf, (size_t)sec_size);
    if (rc == SIGIL_OK) rc = scan_for_cnmt(buf, (size_t)sec_size, out);
    free(buf);
    return rc;
}
