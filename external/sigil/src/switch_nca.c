// SPDX-License-Identifier: MPL-2.0
#include "sigil_internal.h"

#include "aes.h"
#include <stdio.h>

#define NCA_MAGIC_OFFSET      0x200
#define NCA_PROGRAM_ID_OFFSET 0x210
#define NCA_RIGHTS_ID_OFFSET  0x230
#define NCA_FS_ENTRY0_OFFSET  0x240
#define NCA_KEY_AREA_OFFSET   0x300
#define NCA_FS_HEADER0_OFFSET 0x400
#define NCA_MEDIA_UNIT        0x200

#define FS_HEADER_ENC_OFFSET    0x04
#define FS_HEADER_GEN_OFFSET    0x140
#define FS_HEADER_SECURE_OFFSET 0x144

#define NCA_ENC_TYPE_AES_CTR  3

int sigil_resolve_header_key(const sigil_support *sup, uint8_t out[32]) {
    if (!sup) return SIGIL_ERR_NEEDS_KEY;

    if (sup->switch_header_key) {
        memcpy(out, sup->switch_header_key, 32);
        return SIGIL_OK;
    }
    if (sup->switch_prod_keys_text && sup->switch_prod_keys_text_len > 0) {
        return sigil_decode_header_key_from_text(
            sup->switch_prod_keys_text, sup->switch_prod_keys_text_len, out);
    }
    if (sup->switch_prod_keys_path) {
        return sigil_load_header_key_from_prod_keys(sup->switch_prod_keys_path, out);
    }
    return SIGIL_ERR_NEEDS_KEY;
}

int sigil_nca_extract_title_id(const uint8_t *decrypted_header, char out_title_id[17]) {
    if (memcmp(decrypted_header + NCA_MAGIC_OFFSET, "NCA3", 4) != 0 &&
        memcmp(decrypted_header + NCA_MAGIC_OFFSET, "NCA2", 4) != 0) {
        return SIGIL_ERR_NOT_FOUND;
    }

    /* program_id at 0x210: 8 bytes LE, byte-reverse to hex with "01" gate. */
    char candidate[17];
    sigil_hex_encode_8(decrypted_header + NCA_PROGRAM_ID_OFFSET, candidate, true);
    if (candidate[0] == '0' && candidate[1] == '1') {
        memcpy(out_title_id, candidate, 17);
        return SIGIL_OK;
    }

    return sigil_switch_title_from_rights_id(decrypted_header + NCA_RIGHTS_ID_OFFSET,
                                             out_title_id);
}

int sigil_switch_title_from_rights_id(const uint8_t rights_id[16], char out_title_id[17]) {
    bool nonzero = false;
    for (int i = 0; i < 16; i++) { if (rights_id[i] != 0) { nonzero = true; break; } }
    if (!nonzero) return SIGIL_ERR_NOT_FOUND;

    /* The first 8 bytes, big-endian, no reverse. */
    char candidate[17];
    sigil_hex_encode_8(rights_id, candidate, false);
    if (candidate[0] != '0' || candidate[1] != '1') return SIGIL_ERR_NOT_FOUND;
    memcpy(out_title_id, candidate, 17);
    return SIGIL_OK;
}

/* Plaintext-first: decrypted dumps already carry a valid NCA magic, and
 * XTS-decrypting a plaintext header would scramble it. Only decrypt (a
 * copy, the caller's buffer stays raw) when the plaintext probe fails. */
int sigil_nca_title_from_raw_header(const uint8_t *raw_header,
                                    const uint8_t *header_key_or_null,
                                    char out_title_id[17]) {
    if (sigil_nca_extract_title_id(raw_header, out_title_id) == SIGIL_OK) {
        return SIGIL_OK;
    }
    if (!header_key_or_null) return SIGIL_ERR_NEEDS_KEY;

    uint8_t header[SIGIL_NCA_HEADER_SIZE];
    memcpy(header, raw_header, SIGIL_NCA_HEADER_SIZE);
    sigil_aes_xts_decrypt_nintendo(header_key_or_null, 0, header,
                                   SIGIL_NCA_HEADER_SIZE);
    return sigil_nca_extract_title_id(header, out_title_id);
}

static bool nca_has_magic(const uint8_t *header) {
    return memcmp(header + NCA_MAGIC_OFFSET, "NCA3", 4) == 0 ||
           memcmp(header + NCA_MAGIC_OFFSET, "NCA2", 4) == 0;
}

int sigil_nca_decrypt_header(const uint8_t *raw_header,
                             const uint8_t *header_key_or_null,
                             uint8_t out[SIGIL_NCA_HEADER_SIZE]) {
    memcpy(out, raw_header, SIGIL_NCA_HEADER_SIZE);
    if (nca_has_magic(out)) return SIGIL_OK; /* plaintext dump */
    if (!header_key_or_null) return SIGIL_ERR_NEEDS_KEY;
    sigil_aes_xts_decrypt_nintendo(header_key_or_null, 0, out,
                                   SIGIL_NCA_HEADER_SIZE);
    return nca_has_magic(out) ? SIGIL_OK : SIGIL_ERR_NOT_FOUND;
}

void sigil_aes_ctr_crypt(const uint8_t key[16], uint8_t ctr[16],
                         uint8_t *buf, size_t len) {
    struct AES_ctx c;
    AES_init_ctx_iv(&c, key, ctr);
    AES_CTR_xcrypt_buffer(&c, buf, len);
}

/* prod.keys' `<prefix>_<generation>` key. SIGIL_ERR_NEEDS_KEY without a
 * prod.keys source; SIGIL_ERR_KEYS_INCOMPATIBLE when the source lacks it, as
 * a key file older than the content does. */
static int load_generation_key(const sigil_support *sup, const char *prefix, unsigned generation, uint8_t out[16]) {
    char name[48];
    snprintf(name, sizeof(name), "%s_%02x", prefix, generation);
    int rc = SIGIL_ERR_NEEDS_KEY;
    if (sup->switch_prod_keys_text && sup->switch_prod_keys_text_len > 0) {
        rc = sigil_decode_key16_from_text(sup->switch_prod_keys_text,
                                          sup->switch_prod_keys_text_len,
                                          name, out);
    } else if (sup->switch_prod_keys_path) {
        rc = sigil_load_key16_from_prod_keys(sup->switch_prod_keys_path,
                                             name, out);
    }
    return rc == SIGIL_ERR_NOT_FOUND ? SIGIL_ERR_KEYS_INCOMPATIBLE : rc;
}

int sigil_nca_section_key(const uint8_t header[SIGIL_NCA_HEADER_SIZE], const sigil_support *sup,
                          const uint8_t *title_key_or_null, uint8_t out[16]) {
    /* key_generation lives in two fields for backwards compatibility; the
     * key's slot is one below the generation. */
    uint8_t key_generation = header[0x206];
    if (header[0x220] > key_generation) key_generation = header[0x220];
    unsigned slot = key_generation == 0 ? 0 : (unsigned)key_generation - 1;

    uint8_t wrapping[16];
    int rc = load_generation_key(sup, title_key_or_null ? "titlekek" : "key_area_key_application", slot, wrapping);
    if (rc != SIGIL_OK) return rc;

    /* Slot 2 of the key area is the AES-CTR body key. */
    memcpy(out, title_key_or_null ? title_key_or_null : header + NCA_KEY_AREA_OFFSET + 0x20, 16);
    struct AES_ctx ecb;
    AES_init_ctx(&ecb, wrapping);
    AES_ECB_decrypt(&ecb, out);
    return SIGIL_OK;
}

static uint64_t section_start(const uint8_t *header) {
    return (uint64_t)sigil_read_le32(header + NCA_FS_ENTRY0_OFFSET) * NCA_MEDIA_UNIT;
}

uint64_t sigil_nca_section_size(const uint8_t header[SIGIL_NCA_HEADER_SIZE]) {
    uint64_t start = section_start(header);
    uint64_t end = (uint64_t)sigil_read_le32(header + NCA_FS_ENTRY0_OFFSET + 4) * NCA_MEDIA_UNIT;
    return end > start ? end - start : 0;
}

int sigil_nca_read_section(const sigil_io *io, uint64_t nca_offset, const uint8_t header[SIGIL_NCA_HEADER_SIZE],
                           const uint8_t key[16], uint64_t off, uint8_t *buf, size_t len) {
    uint64_t size = sigil_nca_section_size(header);
    if (off > size || len > size - off) return SIGIL_ERR_NOT_FOUND;
    uint64_t at = section_start(header) + off;
    int rc = sigil_io_read_exact(io, nca_offset + at, buf, len);
    const uint8_t *fsh = header + NCA_FS_HEADER0_OFFSET;
    if (rc != SIGIL_OK || fsh[FS_HEADER_ENC_OFFSET] != NCA_ENC_TYPE_AES_CTR) return rc;

    /* Upper 8 counter bytes: secure_value then generation, both big-endian
     * (hactool section_ctr order); lower 8: the byte offset from the NCA's
     * start >> 4, big-endian. */
    uint32_t generation   = sigil_read_le32(fsh + FS_HEADER_GEN_OFFSET);
    uint32_t secure_value = sigil_read_le32(fsh + FS_HEADER_SECURE_OFFSET);
    uint8_t ctr[16];
    for (int i = 0; i < 4; i++) {
        ctr[3 - i] = (uint8_t)(secure_value >> (8 * i));
        ctr[7 - i] = (uint8_t)(generation >> (8 * i));
    }
    for (int i = 0; i < 8; i++) ctr[15 - i] = (uint8_t)((at >> 4) >> (8 * i));

    /* A read that starts inside a block decrypts behind that block's unread part. */
    size_t skip = (size_t)(at & 15);
    if (skip) {
        uint8_t first[16] = {0};
        size_t n = len < 16 - skip ? len : 16 - skip;
        memcpy(first + skip, buf, n);
        struct AES_ctx c;
        AES_init_ctx_iv(&c, key, ctr);
        AES_CTR_xcrypt_buffer(&c, first, sizeof first);
        memcpy(buf, first + skip, n);
        if (n < len) AES_CTR_xcrypt_buffer(&c, buf + n, len - n);
        return SIGIL_OK;
    }
    sigil_aes_ctr_crypt(key, ctr, buf, len);
    return SIGIL_OK;
}

bool sigil_switch_file(const sigil_switch_files *t, uint32_t i, uint64_t *off, uint64_t *size, const char **name,
                       size_t *name_len) {
    const uint8_t *e = t->entries + (size_t)i * t->entry_size;
    uint32_t start = sigil_read_le32(e + 16);
    if (start >= t->names_size) return false;
    uint32_t end = start;
    while (end < t->names_size && t->names[end] != 0) end++;
    *off = t->data_start + sigil_read_le64(e);
    *size = sigil_read_le64(e + 8);
    *name = (const char *)t->names + start;
    *name_len = end - start;
    return true;
}

bool sigil_switch_name_is_nca(const char *name, size_t len) {
    if (len < 4) return false;
    return name[len - 4] == '.'
        && (name[len - 3] | 0x20) == 'n'
        && (name[len - 2] | 0x20) == 'c'
        && (name[len - 1] | 0x20) == 'a';
}
