// SPDX-License-Identifier: MPL-2.0
/* Units as streams. A zip goes out file by file into a sink, each file read
 * in chunks and deflated, so neither a file nor the zip is ever held whole;
 * sigil_zip_store (zip_mem.c) writes through the same writer into memory,
 * so both give the same bytes. A zip's files come back through a sigil_io:
 * a stored file as a range of it, a deflated one inflated as it is read. */
#include "sigil_internal.h"
#include <limits.h>
#include <stdlib.h>
#include <zlib.h>

#define LOCAL_SIG           0x04034b50u
#define CENTRAL_SIG         0x02014b50u
#define END_SIG             0x06054b50u
#define LOCAL_SIZE          30u
#define CENTRAL_SIZE        46u
#define END_SIZE            22u
#define LOCAL_CRC_AT        14u
#define METHOD_STORED       0u
#define METHOD_DEFLATE      8u
#define VERSION_20          20u
#define READ_MAX            ((size_t)INT_MAX)
#define SINK_FIRST_ROOM     (64u * 1024u)

/* ---- streams over memory and over part of a stream ---------------------------- */

static int mem_read(void *ctx, uint64_t off, void *buf, size_t len) {
    const sigil_mem_view *m = (const sigil_mem_view *)ctx;
    if (off >= m->len) return 0;
    size_t n = m->len - (size_t)off;
    if (n > len) n = len;
    if (n > READ_MAX) n = READ_MAX;
    memcpy(buf, m->data + off, n);
    return (int)n;
}

static int64_t mem_size(void *ctx) {
    return (int64_t)((const sigil_mem_view *)ctx)->len;
}

void sigil_io_over_mem(sigil_io *io, sigil_mem_view *view, const uint8_t *data, size_t len) {
    view->data = data;
    view->len = len;
    io->read = mem_read;
    io->size = mem_size;
    io->close = NULL;
    io->ctx = view;
}

static int range_read(void *ctx, uint64_t off, void *buf, size_t len) {
    const sigil_range_view *v = (const sigil_range_view *)ctx;
    if (off >= v->len) return 0;
    uint64_t left = v->len - off;
    if (len > left) len = (size_t)left;
    if (len > READ_MAX) len = READ_MAX;
    return v->base->read(v->base->ctx, v->off + off, buf, len);
}

static int64_t range_size(void *ctx) {
    return (int64_t)((const sigil_range_view *)ctx)->len;
}

void sigil_io_over_range(sigil_io *io, sigil_range_view *view, const sigil_io *base, uint64_t off, uint64_t len) {
    view->base = base;
    view->off = off;
    view->len = len;
    io->read = range_read;
    io->size = range_size;
    io->close = NULL;
    io->ctx = view;
}

int sigil_io_md5(const sigil_io *io, uint64_t cap, char out[33], uint64_t *len) {
    if (!io || !io->read || !out) return SIGIL_ERR_INVALID_ARG;
    int64_t stated = io->size ? io->size(io->ctx) : -1;
    if (stated > 0 && (uint64_t)stated > cap) return SIGIL_ERR_UNSUPPORTED_FORMAT;
    uint8_t *buf = (uint8_t *)malloc(SIGIL_STREAM_CHUNK);
    if (!buf) return SIGIL_ERR_OOM;
    sigil_md5 m;
    sigil_md5_init(&m);
    uint64_t off = 0;
    int rc = SIGIL_OK;
    for (;;) {
        int n = io->read(io->ctx, off, buf, SIGIL_STREAM_CHUNK);
        if (n < 0) {
            rc = SIGIL_ERR_IO;
            break;
        }
        if (n == 0) break;
        if ((uint64_t)n > cap - off) {
            rc = SIGIL_ERR_UNSUPPORTED_FORMAT;
            break;
        }
        sigil_md5_update(&m, buf, (size_t)n);
        off += (uint64_t)n;
    }
    free(buf);
    if (rc != SIGIL_OK) return rc;
    uint8_t digest[16];
    sigil_md5_final(&m, digest);
    sigil_md5_hex(digest, out);
    if (len) *len = off;
    return SIGIL_OK;
}

/* ---- a sink over memory ------------------------------------------------------- */

static bool sink_room(sigil_mem_sink *m, uint64_t end) {
    if (end <= m->cap) return true;
    if (!m->grows || end > SIZE_MAX) return false;
    size_t room = m->cap ? m->cap : SINK_FIRST_ROOM;
    while (room < end) room = room > SIZE_MAX / 2 ? (size_t)end : room * 2;
    uint8_t *bigger = (uint8_t *)realloc(m->data, room);
    if (!bigger) {
        m->oom = true;
        return false;
    }
    m->data = bigger;
    m->cap = room;
    return true;
}

static int mem_sink_write(void *ctx, uint64_t offset, const void *data, size_t len) {
    sigil_mem_sink *m = (sigil_mem_sink *)ctx;
    if (offset > UINT64_MAX - len || !sink_room(m, offset + len)) return -1;
    if (offset > m->len) memset(m->data + m->len, 0, (size_t)offset - m->len);
    if (len) memcpy(m->data + offset, data, len);
    if (offset + len > m->len) m->len = (size_t)(offset + len);
    return 0;
}

void sigil_mem_sink_init(sigil_mem_sink *mem, sigil_unit_sink *sink, uint8_t *fixed, size_t fixed_len) {
    memset(mem, 0, sizeof(*mem));
    mem->data = fixed;
    mem->cap = fixed ? fixed_len : 0;
    mem->grows = fixed == NULL;
    sink->struct_version = SIGIL_UNIT_SINK_V1;
    sink->write_at = mem_sink_write;
    sink->ctx = mem;
}

/* ---- writing a zip -------------------------------------------------------------- */

int sigil_zip_writer_open(sigil_zip_writer *w, const sigil_unit_sink *sink, uint64_t member_cap) {
    memset(w, 0, sizeof(*w));
    w->sink = sink;
    w->member_cap = member_cap;
    w->chunk = (uint8_t *)malloc(SIGIL_STREAM_CHUNK);
    if (sink) w->packed = (uint8_t *)malloc(SIGIL_STREAM_CHUNK);
    return w->chunk && (!sink || w->packed) ? SIGIL_OK : SIGIL_ERR_OOM;
}

void sigil_zip_writer_close(sigil_zip_writer *w) {
    free(w->chunk);
    free(w->packed);
    free(w->files);
    memset(w, 0, sizeof(*w));
}

static int emit(const sigil_zip_writer *w, uint64_t at, const void *data, size_t len) {
    if (!w->sink || !len) return SIGIL_OK;
    return w->sink->write_at(w->sink->ctx, at, data, len) == 0 ? SIGIL_OK : SIGIL_ERR_IO;
}

static void local_header(uint8_t h[LOCAL_SIZE], uint16_t method, uint16_t name) {
    memset(h, 0, LOCAL_SIZE);
    sigil_write_le32(h, LOCAL_SIG);
    sigil_write_le16(h + 4, VERSION_20);
    sigil_write_le16(h + 8, method);
    sigil_write_le16(h + 12, SIGIL_ZIP_DATE);
    sigil_write_le16(h + 26, name);
}

static int note_file(sigil_zip_writer *w, const char *name, uint16_t method, uint32_t crc, uint32_t comp,
                     uint32_t size, uint32_t offset) {
    if (w->count == w->room) {
        size_t room = w->room ? w->room * 2 : 16;
        sigil_zip_written *grown = (sigil_zip_written *)realloc(w->files, room * sizeof(*grown));
        if (!grown) return SIGIL_ERR_OOM;
        w->files = grown;
        w->room = room;
    }
    sigil_zip_written *f = &w->files[w->count++];
    snprintf(f->name, sizeof(f->name), "%s", name);
    f->method = method;
    f->crc = crc;
    f->comp = comp;
    f->size = size;
    f->offset = offset;
    return SIGIL_OK;
}

/* Hands what deflate has made of the input so far to the sink at
 * `data_at + *packed`, until deflate stops filling its output; `flush`
 * Z_FINISH ends the stream. */
static int drain(sigil_zip_writer *w, z_stream *z, int flush, uint64_t data_at, uint64_t *packed) {
    int zrc;
    do {
        z->next_out = w->packed;
        z->avail_out = SIGIL_STREAM_CHUNK;
        zrc = deflate(z, flush);
        if (zrc == Z_STREAM_ERROR) return SIGIL_ERR_IO;
        size_t made = SIGIL_STREAM_CHUNK - z->avail_out;
        if ((uint64_t)made > SIGIL_ZIP32_MAX - data_at - *packed) return SIGIL_ERR_UNSUPPORTED_FORMAT;
        int rc = emit(w, data_at + *packed, w->packed, made);
        if (rc != SIGIL_OK) return rc;
        *packed += made;
    } while (z->avail_out == 0 || (flush == Z_FINISH && zrc != Z_STREAM_END));
    return SIGIL_OK;
}

/* Reads `src` in chunks into the zip from `data_at`: deflated into the sink,
 * or only counted with no sink. `*got` gets the file's length, `*packed` its
 * length in the zip, `*crc` the CRC of its bytes when there is a sink. */
static int copy_file(sigil_zip_writer *w, const sigil_io *src, int64_t stated, uint64_t limit, uint64_t data_at,
                     sigil_md5 *md5, uint32_t *crc, uint64_t *got, uint64_t *packed) {
    uLong sum = crc32(0L, Z_NULL, 0);
    uint64_t have = 0;
    *packed = 0;
    z_stream z;
    memset(&z, 0, sizeof(z));
    if (w->sink && deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        return SIGIL_ERR_OOM;
    }
    int rc = SIGIL_OK;
    while (rc == SIGIL_OK) {
        int n = src->read(src->ctx, have, w->chunk, SIGIL_STREAM_CHUNK);
        if (n < 0) {
            rc = SIGIL_ERR_IO;
            break;
        }
        if (n == 0) break;
        if (stated >= 0 && (uint64_t)n > (uint64_t)stated - have) {
            rc = SIGIL_ERR_IO;
            break;
        }
        if ((uint64_t)n > limit - have) {
            rc = SIGIL_ERR_UNSUPPORTED_FORMAT;
            break;
        }
        if (md5) sigil_md5_update(md5, w->chunk, (size_t)n);
        if (w->sink) {
            sum = crc32(sum, w->chunk, (uInt)n);
            z.next_in = w->chunk;
            z.avail_in = (uInt)n;
            rc = drain(w, &z, Z_NO_FLUSH, data_at, packed);
        } else {
            *packed += (uint64_t)n;
        }
        have += (uint64_t)n;
    }
    if (rc == SIGIL_OK && w->sink) rc = drain(w, &z, Z_FINISH, data_at, packed);
    if (w->sink) deflateEnd(&z);
    if (rc == SIGIL_OK && stated >= 0 && have != (uint64_t)stated) rc = SIGIL_ERR_IO;
    *crc = (uint32_t)sum;
    *got = have;
    return rc;
}

int sigil_zip_writer_add(sigil_zip_writer *w, const char *name, const sigil_io *src, char md5[33]) {
    size_t name_len = name ? strlen(name) : 0;
    if (!src || !src->read || name_len == 0 || name_len >= SIGIL_SAVE_ENTRY_MAX) return SIGIL_ERR_INVALID_ARG;
    if (w->count >= SIGIL_ZIP32_FILES) return SIGIL_ERR_UNSUPPORTED_FORMAT;
    int64_t stated = src->size ? src->size(src->ctx) : -1;
    uint64_t start = w->at, data_at = start + LOCAL_SIZE + name_len;
    if (data_at > SIGIL_ZIP32_MAX) return SIGIL_ERR_UNSUPPORTED_FORMAT;
    uint64_t room = w->sink ? SIGIL_ZIP32_MAX : SIGIL_ZIP32_MAX - data_at;
    uint64_t limit = room < w->member_cap ? room : w->member_cap;
    if (stated > 0 && (uint64_t)stated > limit) return SIGIL_ERR_UNSUPPORTED_FORMAT;

    uint16_t method = w->sink ? METHOD_DEFLATE : METHOD_STORED;
    uint8_t h[LOCAL_SIZE];
    local_header(h, method, (uint16_t)name_len);
    int rc = emit(w, start, h, sizeof(h));
    if (rc == SIGIL_OK) rc = emit(w, start + LOCAL_SIZE, name, name_len);
    sigil_md5 m;
    sigil_md5_init(&m);
    uint32_t crc = 0;
    uint64_t got = 0, packed = 0;
    if (rc == SIGIL_OK) rc = copy_file(w, src, stated, limit, data_at, md5 ? &m : NULL, &crc, &got, &packed);
    if (rc == SIGIL_OK) {
        uint8_t sums[12];
        sigil_write_le32(sums, crc);
        sigil_write_le32(sums + 4, (uint32_t)packed);
        sigil_write_le32(sums + 8, (uint32_t)got);
        rc = emit(w, start + LOCAL_CRC_AT, sums, sizeof(sums));
    }
    if (rc == SIGIL_OK) rc = note_file(w, name, method, crc, (uint32_t)packed, (uint32_t)got, (uint32_t)start);
    if (rc != SIGIL_OK) return rc;
    w->at = data_at + packed;
    if (md5) {
        uint8_t digest[16];
        sigil_md5_final(&m, digest);
        sigil_md5_hex(digest, md5);
    }
    return SIGIL_OK;
}

int sigil_zip_writer_add_folder(sigil_zip_writer *w, const char *name) {
    size_t name_len = name ? strlen(name) : 0;
    if (name_len == 0 || name_len >= SIGIL_SAVE_ENTRY_MAX || name[name_len - 1] != '/') return SIGIL_ERR_INVALID_ARG;
    uint64_t start = w->at, end = start + LOCAL_SIZE + name_len;
    if (w->count >= SIGIL_ZIP32_FILES || end > SIGIL_ZIP32_MAX) return SIGIL_ERR_UNSUPPORTED_FORMAT;
    uint8_t h[LOCAL_SIZE];
    local_header(h, METHOD_STORED, (uint16_t)name_len);
    int rc = emit(w, start, h, sizeof(h));
    if (rc == SIGIL_OK) rc = emit(w, start + LOCAL_SIZE, name, name_len);
    if (rc == SIGIL_OK) rc = note_file(w, name, METHOD_STORED, 0, 0, 0, (uint32_t)start);
    if (rc == SIGIL_OK) w->at = end;
    return rc;
}

int sigil_zip_writer_finish(sigil_zip_writer *w) {
    uint64_t central = w->at, dir = 0;
    for (size_t i = 0; i < w->count; i++) dir += CENTRAL_SIZE + strlen(w->files[i].name);
    if (central + dir + END_SIZE > SIGIL_ZIP32_MAX) return SIGIL_ERR_UNSUPPORTED_FORMAT;
    uint8_t h[CENTRAL_SIZE + SIGIL_SAVE_ENTRY_MAX];
    int rc = SIGIL_OK;
    for (size_t i = 0; i < w->count && rc == SIGIL_OK; i++) {
        const sigil_zip_written *f = &w->files[i];
        size_t name = strlen(f->name);
        memset(h, 0, CENTRAL_SIZE);
        sigil_write_le32(h, CENTRAL_SIG);
        sigil_write_le16(h + 4, VERSION_20);
        sigil_write_le16(h + 6, VERSION_20);
        sigil_write_le16(h + 10, f->method);
        sigil_write_le16(h + 14, SIGIL_ZIP_DATE);
        sigil_write_le32(h + 16, f->crc);
        sigil_write_le32(h + 20, f->comp);
        sigil_write_le32(h + 24, f->size);
        sigil_write_le16(h + 28, (uint16_t)name);
        sigil_write_le32(h + 42, f->offset);
        memcpy(h + CENTRAL_SIZE, f->name, name);
        rc = emit(w, w->at, h, CENTRAL_SIZE + name);
        w->at += CENTRAL_SIZE + name;
    }
    if (rc != SIGIL_OK) return rc;
    uint8_t e[END_SIZE];
    memset(e, 0, sizeof(e));
    sigil_write_le32(e, END_SIG);
    sigil_write_le16(e + 8, (uint16_t)w->count);
    sigil_write_le16(e + 10, (uint16_t)w->count);
    sigil_write_le32(e + 12, (uint32_t)dir);
    sigil_write_le32(e + 16, (uint32_t)central);
    rc = emit(w, w->at, e, sizeof(e));
    w->at += END_SIZE;
    return rc;
}

/* ---- reading a zip's files ------------------------------------------------------ */

typedef struct {
    const sigil_io *zip;
    sigil_zip_entry e;
    z_stream        z;
    bool            inflating;
    bool            ended;    /* inflate reached the end of the entry's stream */
    bool            bad;      /* the entry's bytes don't inflate */
    uint64_t        pos;      /* bytes inflated so far */
    uint64_t        fed;      /* compressed bytes handed to inflate */
    uint8_t        *in;
    uint8_t        *skip;
} entry_stream;

static void stream_stop(entry_stream *s) {
    if (!s->inflating) return;
    inflateEnd(&s->z);
    s->inflating = false;
}

static int stream_start(entry_stream *s) {
    stream_stop(s);
    memset(&s->z, 0, sizeof(s->z));
    if (inflateInit2(&s->z, -MAX_WBITS) != Z_OK) return SIGIL_ERR_OOM;
    s->inflating = true;
    s->ended = false;
    s->pos = 0;
    s->fed = 0;
    return SIGIL_OK;
}

static void stream_free(entry_stream *s) {
    stream_stop(s);
    free(s->in);
    free(s->skip);
}

static int stream_open(entry_stream *s, const sigil_io *zip, const sigil_zip_entry *e) {
    memset(s, 0, sizeof(*s));
    s->zip = zip;
    s->e = *e;
    if (e->method != METHOD_DEFLATE) return SIGIL_OK;
    s->in = (uint8_t *)malloc(SIGIL_STREAM_CHUNK);
    s->skip = (uint8_t *)malloc(SIGIL_STREAM_CHUNK);
    if (!s->in || !s->skip) return SIGIL_ERR_OOM;
    return stream_start(s);
}

/* Inflates up to `len` bytes into `out`: how many it made, or -1 when the
 * zip won't read or the bytes don't inflate (s->bad). */
static int64_t stream_pull(entry_stream *s, uint8_t *out, size_t len) {
    s->z.next_out = out;
    s->z.avail_out = (uInt)len;
    while (s->z.avail_out > 0 && !s->ended) {
        if (s->z.avail_in == 0 && s->fed < s->e.comp) {
            uint64_t left = s->e.comp - s->fed;
            size_t n = left < SIGIL_STREAM_CHUNK ? (size_t)left : SIGIL_STREAM_CHUNK;
            if (sigil_io_read_exact(s->zip, s->e.data_off + s->fed, s->in, n) != SIGIL_OK) return -1;
            s->fed += n;
            s->z.next_in = s->in;
            s->z.avail_in = (uInt)n;
        }
        int zr = inflate(&s->z, Z_NO_FLUSH);
        if (zr == Z_STREAM_END) {
            s->ended = true;
        } else if (zr == Z_BUF_ERROR && s->z.avail_in == 0 && s->fed >= s->e.comp) {
            break;
        } else if (zr != Z_OK) {
            s->bad = true;
            return -1;
        }
    }
    size_t made = len - s->z.avail_out;
    s->pos += made;
    return (int64_t)made;
}

static int stream_seek(entry_stream *s, uint64_t off) {
    if (off < s->pos && stream_start(s) != SIGIL_OK) return -1;
    while (s->pos < off) {
        uint64_t gap = off - s->pos;
        int64_t got = stream_pull(s, s->skip, gap < SIGIL_STREAM_CHUNK ? (size_t)gap : SIGIL_STREAM_CHUNK);
        if (got <= 0) return -1;
    }
    return 0;
}

static int stream_read(entry_stream *s, uint64_t off, void *buf, size_t len) {
    if (off >= s->e.size) return 0;
    uint64_t left = s->e.size - off;
    if (len > left) len = (size_t)left;
    if (len > READ_MAX) len = READ_MAX;
    if (s->e.method != METHOD_DEFLATE) return s->zip->read(s->zip->ctx, s->e.data_off + off, buf, len);
    if (stream_seek(s, off) != 0) return -1;
    size_t total = 0;
    while (total < len) {
        int64_t got = stream_pull(s, (uint8_t *)buf + total, len - total);
        if (got < 0) return -1;
        if (got == 0) break;
        total += (size_t)got;
    }
    return (int)total;
}

/* A deflated entry's stream ends right after its stated size, as inflating
 * it whole into a buffer of that size needs. */
static bool stream_finished(entry_stream *s) {
    if (s->e.method != METHOD_DEFLATE || s->ended) return true;
    uint8_t extra;
    return stream_pull(s, &extra, 1) == 0 && s->ended;
}

int sigil_zip_entry_md5(const sigil_io *zip, const sigil_zip_entry *e, char md5[33]) {
    entry_stream s;
    int rc = stream_open(&s, zip, e);
    uint8_t *buf = rc == SIGIL_OK ? (uint8_t *)malloc(SIGIL_STREAM_CHUNK) : NULL;
    if (rc == SIGIL_OK && !buf) rc = SIGIL_ERR_OOM;
    sigil_md5 m;
    sigil_md5_init(&m);
    uLong crc = crc32(0L, Z_NULL, 0);
    uint64_t got = 0;
    while (rc == SIGIL_OK) {
        int n = stream_read(&s, got, buf, SIGIL_STREAM_CHUNK);
        if (n < 0) {
            rc = s.bad ? SIGIL_ERR_UNSUPPORTED_FORMAT : SIGIL_ERR_IO;
            break;
        }
        if (n == 0) break;
        sigil_md5_update(&m, buf, (size_t)n);
        crc = crc32(crc, buf, (uInt)n);
        got += (uint64_t)n;
    }
    if (rc == SIGIL_OK && (got != e->size || !stream_finished(&s) || (uint32_t)crc != e->crc)) {
        rc = e->method != METHOD_DEFLATE && got != e->size ? SIGIL_ERR_IO : SIGIL_ERR_UNSUPPORTED_FORMAT;
    }
    if (rc == SIGIL_OK) {
        uint8_t digest[16];
        sigil_md5_final(&m, digest);
        sigil_md5_hex(digest, md5);
    }
    free(buf);
    stream_free(&s);
    return rc;
}

static int entry_io_read(void *ctx, uint64_t off, void *buf, size_t len) {
    return stream_read((entry_stream *)ctx, off, buf, len);
}

static int64_t entry_io_size(void *ctx) {
    return (int64_t)((entry_stream *)ctx)->e.size;
}

static void entry_io_close(void *ctx) {
    stream_free((entry_stream *)ctx);
    free(ctx);
}

int sigil_zip_entry_open(const sigil_io *zip, const sigil_zip_entry *e, sigil_io **out) {
    *out = NULL;
    entry_stream *s = (entry_stream *)calloc(1, sizeof(*s));
    sigil_io *io = (sigil_io *)calloc(1, sizeof(*io));
    int rc = s && io ? stream_open(s, zip, e) : SIGIL_ERR_OOM;
    if (rc != SIGIL_OK) {
        if (s) stream_free(s);
        free(s);
        free(io);
        return rc;
    }
    io->read = entry_io_read;
    io->size = entry_io_size;
    io->close = entry_io_close;
    io->ctx = s;
    *out = io;
    return SIGIL_OK;
}
