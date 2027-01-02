// SPDX-License-Identifier: MPL-2.0
#include "sigil_internal.h"

#include <stdlib.h>
#include <zlib.h>

/* PCSX2 opens a `.gz` disc through GzippedFileReader (pcsx2/CDVD/InputIsoFile.cpp
 * GetFileReader, at edef2c6), whose index builder reads one stream with
 * inflateInit2(&strm, 47), zlib or gzip header detected automatically, ends
 * at that stream's Z_STREAM_END and fails when the input runs out before it
 * (pcsx2/CDVD/zlib_indexed.h build_index, same commit). Bytes after the
 * first stream are never read. */
#define GZ_WINDOW_BITS (MAX_WBITS + 32)

typedef struct {
    FILE          *fp;
    sigil_inflate *inflate;
} gz_ctx;

static int gz_io_read(void *ctx, uint64_t off, void *buf, size_t len) {
    return (int)sigil_inflate_read(((gz_ctx *)ctx)->inflate, off, buf, len);
}

static int64_t gz_io_size(void *ctx) {
    (void)ctx;
    return -1;
}

static void gz_io_close(void *ctx) {
    gz_ctx *c = (gz_ctx *)ctx;
    if (!c) return;
    sigil_inflate_close(c->inflate);
    if (c->fp) fclose(c->fp);
    free(c);
}

sigil_io *sigil_io_open_gz(const char *path) {
    if (!path) return NULL;
    FILE *fp = sigil_fopen(path, "rb");
    if (!fp) return NULL;
    if (fseeko(fp, 0, SEEK_END) != 0) { fclose(fp); return NULL; }
    off_t end = ftello(fp);
    if (end <= 0) { fclose(fp); return NULL; }

    gz_ctx *c = (gz_ctx *)calloc(1, sizeof(*c));
    if (!c) { fclose(fp); return NULL; }
    c->fp = fp;
    c->inflate = sigil_inflate_open(fp, 0, (uint64_t)end, GZ_WINDOW_BITS);
    if (!c->inflate) { gz_io_close(c); return NULL; }

    sigil_io *io = (sigil_io *)calloc(1, sizeof(*io));
    if (!io) { gz_io_close(c); return NULL; }
    io->read  = gz_io_read;
    io->size  = gz_io_size;
    io->close = gz_io_close;
    io->ctx   = c;
    return io;
}
