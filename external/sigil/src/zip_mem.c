// SPDX-License-Identifier: MPL-2.0
#include "sigil_internal.h"
#include "zlib.h"
#include <stdlib.h>

#define LOCAL_SIG    0x04034b50u
#define CENTRAL_SIG  0x02014b50u
#define END_SIG      0x06054b50u
#define LOCAL_SIZE   30u
#define CENTRAL_SIZE 46u
#define END_SIZE     22u
#define METHOD_STORED  0u
#define METHOD_DEFLATE 8u

void sigil_zip_members_free(sigil_zip_member *members, size_t count) {
    for (size_t i = 0; members && i < count; i++) free(members[i].data);
    free(members);
}

static uint32_t crc_of(const uint8_t *data, size_t len) {
    uLong crc = crc32(0L, Z_NULL, 0);
    return (uint32_t)crc32(crc, data, (uInt)len);
}

/* Sums the zip's stored length first and refuses one past what a zip
 * without zip64 holds (SIGIL_ERR_UNSUPPORTED_FORMAT) before it reads
 * anything; the bytes then go through the streaming writer (zip_stream.c)
 * into a buffer that grows with them. */
int sigil_zip_store(const sigil_zip_member *members, size_t count, uint8_t **out, size_t *len) {
    if (!out || !len || (count && !members)) return SIGIL_ERR_INVALID_ARG;
    uint64_t total = END_SIZE;
    for (size_t i = 0; i < count; i++) {
        size_t name = strlen(members[i].name);
        if (name == 0 || name > 0xFFFF || (uint64_t)members[i].len > 0xFFFFFFFFu) return SIGIL_ERR_INVALID_ARG;
        total += LOCAL_SIZE + CENTRAL_SIZE + 2 * (uint64_t)name + members[i].len;
    }
    if (total > SIGIL_ZIP32_MAX || count > SIGIL_ZIP32_FILES) return SIGIL_ERR_UNSUPPORTED_FORMAT;
    sigil_mem_sink mem;
    sigil_unit_sink sink;
    sigil_mem_sink_init(&mem, &sink, NULL, 0);
    sigil_zip_writer w;
    int rc = sigil_zip_writer_open(&w, &sink, SIGIL_ZIP32_MAX);
    for (size_t i = 0; i < count && rc == SIGIL_OK; i++) {
        sigil_mem_view view;
        sigil_io io;
        sigil_io_over_mem(&io, &view, members[i].data, members[i].len);
        rc = sigil_zip_writer_add(&w, members[i].name, &io, NULL);
    }
    if (rc == SIGIL_OK) rc = sigil_zip_writer_finish(&w);
    sigil_zip_writer_close(&w);
    if (rc != SIGIL_OK) {
        free(mem.data);
        return mem.oom ? SIGIL_ERR_OOM : rc;
    }
    *out = mem.data ? mem.data : (uint8_t *)calloc(1, 1);
    *len = mem.len;
    return *out ? SIGIL_OK : SIGIL_ERR_OOM;
}

static int inflate_member(const uint8_t *in, size_t in_len, uint8_t *out, size_t out_len) {
    z_stream z;
    memset(&z, 0, sizeof(z));
    if (inflateInit2(&z, -MAX_WBITS) != Z_OK) return SIGIL_ERR_OOM;
    z.next_in = (Bytef *)in;
    z.avail_in = (uInt)in_len;
    z.next_out = out;
    z.avail_out = (uInt)out_len;
    int zrc = inflate(&z, Z_FINISH);
    bool whole = zrc == Z_STREAM_END && z.total_out == out_len;
    inflateEnd(&z);
    return whole ? SIGIL_OK : SIGIL_ERR_UNSUPPORTED_FORMAT;
}

/* The end-of-central-directory record, searched back from the end past a
 * comment of up to 64 KiB. */
static const uint8_t *find_end(const uint8_t *zip, size_t len) {
    if (len < END_SIZE) return NULL;
    size_t lowest = len > END_SIZE + 0xFFFF ? len - END_SIZE - 0xFFFF : 0;
    for (size_t at = len - END_SIZE + 1; at-- > lowest;) {
        if (sigil_read_le32(zip + at) == END_SIG && at + END_SIZE + sigil_read_le16(zip + at + 20) == len) return zip + at;
    }
    return NULL;
}

int sigil_zip_read_mem(const uint8_t *zip, size_t len, size_t max_member, sigil_zip_member **out, size_t *count) {
    if (!zip || !out || !count) return SIGIL_ERR_INVALID_ARG;
    *out = NULL;
    *count = 0;
    const uint8_t *end = find_end(zip, len);
    if (!end) return SIGIL_ERR_UNSUPPORTED_FORMAT;
    size_t entries = sigil_read_le16(end + 10);
    size_t dir_size = sigil_read_le32(end + 12), dir_off = sigil_read_le32(end + 16);
    if (dir_off > len || dir_size > len - dir_off) return SIGIL_ERR_UNSUPPORTED_FORMAT;

    sigil_zip_member *members = (sigil_zip_member *)calloc(entries ? entries : 1, sizeof(*members));
    if (!members) return SIGIL_ERR_OOM;
    int rc = SIGIL_OK;
    size_t n = 0, at = dir_off;
    for (size_t i = 0; i < entries && rc == SIGIL_OK; i++) {
        rc = SIGIL_ERR_UNSUPPORTED_FORMAT;
        if (at + CENTRAL_SIZE > dir_off + dir_size || sigil_read_le32(zip + at) != CENTRAL_SIG) break;
        const uint8_t *c = zip + at;
        uint16_t flags = sigil_read_le16(c + 8), method = sigil_read_le16(c + 10);
        uint32_t crc = sigil_read_le32(c + 16), comp = sigil_read_le32(c + 20), size = sigil_read_le32(c + 24);
        size_t name_len = sigil_read_le16(c + 28), extra = sigil_read_le16(c + 30), comment = sigil_read_le16(c + 32);
        size_t local = sigil_read_le32(c + 42);
        at += CENTRAL_SIZE + name_len + extra + comment;
        if (at > dir_off + dir_size || name_len == 0 || name_len >= SIGIL_SAVE_ENTRY_MAX) break;
        if ((flags & 0x1) || (method != METHOD_STORED && method != METHOD_DEFLATE) || size > max_member) break;
        if (local > len || len - local < LOCAL_SIZE || sigil_read_le32(zip + local) != LOCAL_SIG) break;
        size_t data = local + LOCAL_SIZE + sigil_read_le16(zip + local + 26) + sigil_read_le16(zip + local + 28);
        if (data > len || comp > len - data) break;
        if (c[CENTRAL_SIZE + name_len - 1] == '/') { rc = SIGIL_OK; continue; }

        sigil_zip_member *m = &members[n];
        memcpy(m->name, c + CENTRAL_SIZE, name_len);
        m->name[name_len] = '\0';
        m->len = size;
        m->data = (uint8_t *)malloc(size ? size : 1);
        if (!m->data) { rc = SIGIL_ERR_OOM; break; }
        if (method == METHOD_STORED) rc = comp == size ? (memcpy(m->data, zip + data, size), SIGIL_OK) : SIGIL_ERR_UNSUPPORTED_FORMAT;
        else rc = inflate_member(zip + data, comp, m->data, size);
        if (rc == SIGIL_OK && crc_of(m->data, size) != crc) rc = SIGIL_ERR_UNSUPPORTED_FORMAT;
        if (rc != SIGIL_OK) { free(m->data); m->data = NULL; break; }
        n++;
    }
    if (rc != SIGIL_OK) { sigil_zip_members_free(members, n); return rc; }
    *out = members;
    *count = n;
    return SIGIL_OK;
}

/* Walks the central directory, calling `each` with every file entry's record
 * and its number among the file entries. */
static int each_file_entry(const uint8_t *zip, size_t len, void (*each)(void *ctx, const uint8_t *central, size_t i),
                           void *ctx, size_t *count) {
    const uint8_t *end = zip ? find_end(zip, len) : NULL;
    if (!end) return SIGIL_ERR_UNSUPPORTED_FORMAT;
    size_t entries = sigil_read_le16(end + 10);
    size_t dir_size = sigil_read_le32(end + 12), dir_off = sigil_read_le32(end + 16);
    if (dir_off > len || dir_size > len - dir_off) return SIGIL_ERR_UNSUPPORTED_FORMAT;
    size_t at = dir_off, n = 0;
    for (size_t i = 0; i < entries; i++) {
        if (at + CENTRAL_SIZE > dir_off + dir_size || sigil_read_le32(zip + at) != CENTRAL_SIG) return SIGIL_ERR_UNSUPPORTED_FORMAT;
        const uint8_t *c = zip + at;
        size_t name_len = sigil_read_le16(c + 28);
        at += CENTRAL_SIZE + name_len + sigil_read_le16(c + 30) + sigil_read_le16(c + 32);
        if (at > dir_off + dir_size || name_len == 0) return SIGIL_ERR_UNSUPPORTED_FORMAT;
        if (c[CENTRAL_SIZE + name_len - 1] == '/') continue;
        if (each) each(ctx, c, n);
        n++;
    }
    *count = n;
    return SIGIL_OK;
}

typedef struct {
    uint8_t               *zip;
    size_t                 len;
    const sigil_zip_stamp *stamps;
    size_t                 count;
} stamp_writer;

static void write_stamp(void *ctx, const uint8_t *central, size_t i) {
    stamp_writer *w = (stamp_writer *)ctx;
    size_t local = sigil_read_le32(central + 42);
    if (i >= w->count || local > w->len || w->len - local < LOCAL_SIZE) return;
    uint8_t *c = w->zip + (central - w->zip);
    sigil_write_le16(c + 12, w->stamps[i].time);
    sigil_write_le16(c + 14, w->stamps[i].date);
    sigil_write_le16(w->zip + local + 10, w->stamps[i].time);
    sigil_write_le16(w->zip + local + 12, w->stamps[i].date);
}

int sigil_zip_set_stamps(uint8_t *zip, size_t len, const sigil_zip_stamp *stamps, size_t count) {
    stamp_writer w = { zip, len, stamps, count };
    size_t files = 0;
    return each_file_entry(zip, len, write_stamp, &w, &files);
}

static void read_stamp(void *ctx, const uint8_t *central, size_t i) {
    sigil_zip_stamp *stamps = (sigil_zip_stamp *)ctx;
    stamps[i].time = sigil_read_le16(central + 12);
    stamps[i].date = sigil_read_le16(central + 14);
}

int sigil_zip_get_stamps(const uint8_t *zip, size_t len, sigil_zip_stamp **out, size_t *count) {
    *out = NULL;
    *count = 0;
    size_t files = 0;
    int rc = each_file_entry(zip, len, NULL, NULL, &files);
    if (rc != SIGIL_OK) return rc;
    sigil_zip_stamp *stamps = (sigil_zip_stamp *)calloc(files ? files : 1, sizeof(*stamps));
    if (!stamps) return SIGIL_ERR_OOM;
    rc = each_file_entry(zip, len, read_stamp, stamps, &files);
    if (rc != SIGIL_OK) {
        free(stamps);
        return rc;
    }
    *out = stamps;
    *count = files;
    return SIGIL_OK;
}
