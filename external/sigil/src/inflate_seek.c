// SPDX-License-Identifier: MPL-2.0
#include "sigil_internal.h"

#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define INFLATE_IO_BUF (64u * 1024u)

struct sigil_inflate {
    FILE     *fp;
    uint64_t  start;
    uint64_t  comp_size;
    int       window_bits;

    z_stream  z;
    bool      active;
    bool      ended;
    uint64_t  pos;
    uint64_t  consumed;
    uint8_t  *in_buf;
    uint8_t  *skip_buf;
};

static void inflate_stop(sigil_inflate *s) {
    if (s->active) {
        inflateEnd(&s->z);
        s->active = false;
    }
}

static int inflate_restart(sigil_inflate *s) {
    inflate_stop(s);
    memset(&s->z, 0, sizeof(s->z));
    if (inflateInit2(&s->z, s->window_bits) != Z_OK) return -1;
    s->active   = true;
    s->ended    = false;
    s->pos      = 0;
    s->consumed = 0;
    return 0;
}

static int inflate_fill(sigil_inflate *s) {
    uint64_t left = s->comp_size - s->consumed;
    size_t n = left < INFLATE_IO_BUF ? (size_t)left : INFLATE_IO_BUF;
    if (fseeko(s->fp, (off_t)(s->start + s->consumed), SEEK_SET) != 0) return -1;
    if (fread(s->in_buf, 1, n, s->fp) != n) return -1;
    s->consumed  += n;
    s->z.next_in  = s->in_buf;
    s->z.avail_in = (uInt)n;
    return 0;
}

/* Produces up to `len` bytes at the current position, or discards them when
 * `buf` is NULL. Input running out before the stream's end is damage, not the
 * end of the data. */
static int64_t inflate_pull(sigil_inflate *s, uint8_t *buf, size_t len) {
    if (len == 0 || s->ended) return 0;

    s->z.next_out  = buf ? buf : s->skip_buf;
    s->z.avail_out = (uInt)(buf ? len : (len < INFLATE_IO_BUF ? len : INFLATE_IO_BUF));
    size_t want = s->z.avail_out;

    while (s->z.avail_out > 0) {
        if (s->z.avail_in == 0) {
            if (s->consumed >= s->comp_size) return -1;
            if (inflate_fill(s) != 0) return -1;
        }
        int zr = inflate(&s->z, Z_NO_FLUSH);
        if (zr == Z_STREAM_END) { s->ended = true; break; }
        if (zr == Z_BUF_ERROR && s->z.avail_in == 0) continue;
        if (zr != Z_OK) return -1;
    }

    size_t produced = want - s->z.avail_out;
    s->pos += produced;
    return (int64_t)produced;
}

sigil_inflate *sigil_inflate_open(FILE *fp, uint64_t start, uint64_t comp_size, int window_bits) {
    if (!fp) return NULL;
    sigil_inflate *s = (sigil_inflate *)calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->fp          = fp;
    s->start       = start;
    s->comp_size   = comp_size;
    s->window_bits = window_bits;
    s->in_buf      = (uint8_t *)malloc(INFLATE_IO_BUF);
    s->skip_buf    = (uint8_t *)malloc(INFLATE_IO_BUF);
    if (!s->in_buf || !s->skip_buf || inflate_restart(s) != 0) {
        sigil_inflate_close(s);
        return NULL;
    }
    return s;
}

int64_t sigil_inflate_read(sigil_inflate *s, uint64_t off, void *buf, size_t len) {
    if (off < s->pos && inflate_restart(s) != 0) return -1;
    while (s->pos < off) {
        uint64_t gap = off - s->pos;
        int64_t got = inflate_pull(s, NULL, gap < INFLATE_IO_BUF ? (size_t)gap : INFLATE_IO_BUF);
        if (got < 0) return -1;
        if (got == 0) return 0;
    }

    size_t total = 0;
    while (total < len) {
        int64_t got = inflate_pull(s, (uint8_t *)buf + total, len - total);
        if (got < 0) return -1;
        if (got == 0) break;
        total += (size_t)got;
    }
    return (int64_t)total;
}

void sigil_inflate_close(sigil_inflate *s) {
    if (!s) return;
    inflate_stop(s);
    free(s->in_buf);
    free(s->skip_buf);
    free(s);
}
