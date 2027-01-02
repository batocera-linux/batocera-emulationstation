// SPDX-License-Identifier: MPL-2.0
/* A restore's writes and removals, staged so that it changes every file or
 * none (sigil.h, sigil_sync_request.rename). */
#include "sync_internal.h"

#define TEMP_PREFIX ".sigil-"
#define TEMP_SUFFIX ".tmp"

bool sigil_sync_temp_name(const char *path) {
    const char *slash = strrchr(path, '/');
    const char *name = slash ? slash + 1 : path;
    size_t n = strlen(name), p = strlen(TEMP_PREFIX), s = strlen(TEMP_SUFFIX);
    return n > p + s && strncmp(name, TEMP_PREFIX, p) == 0 && strcmp(name + n - s, TEMP_SUFFIX) == 0;
}

static sigil_sync_stage_op *find_op(sigil_sync_stage *s, const char *path) {
    for (size_t i = 0; i < s->count; i++) {
        if (strcmp(s->ops[i].path, path) == 0) return &s->ops[i];
    }
    return NULL;
}

static void drop_op(sigil_sync_stage *s, sigil_sync_stage_op *op) {
    size_t at = (size_t)(op - s->ops);
    memmove(&s->ops[at], &s->ops[at + 1], (s->count - at - 1) * sizeof(*op));
    s->count--;
}

static sigil_sync_stage_op *push_op(sigil_sync_stage *s, const char *path, sigil_sync_stage_kind kind) {
    if (s->count == s->cap) {
        size_t cap = s->cap ? s->cap * 2 : 16;
        sigil_sync_stage_op *grown = (sigil_sync_stage_op *)realloc(s->ops, cap * sizeof(*grown));
        if (!grown) return NULL;
        s->ops = grown;
        s->cap = cap;
    }
    sigil_sync_stage_op *op = &s->ops[s->count++];
    memset(op, 0, sizeof(*op));
    op->kind = kind;
    snprintf(op->path, sizeof(op->path), "%s", path);
    return op;
}

static void unstage(sigil_sync_stage *s, const sigil_sync_stage_op *op) {
    if (op->staged[0] && s->caller->remove) s->caller->remove(s->caller->write_ctx, op->staged);
}

static sigil_io *stage_open(void *ctx, const char *path) {
    sigil_sync_stage *s = (sigil_sync_stage *)ctx;
    sigil_sync_stage_op *op = find_op(s, path);
    if (op && op->kind != SIGIL_STAGE_WRITE) return NULL;
    return s->caller->save.open(s->caller->save.open_ctx, op ? op->staged : path);
}

/* The op that writes `path` to a temporary file in its folder, taking the
 * place of a removal of it. */
static sigil_sync_stage_op *write_op(sigil_sync_stage *s, const char *path) {
    sigil_sync_stage_op *op = find_op(s, path);
    if (op && op->kind == SIGIL_STAGE_WRITE) return op;
    if (op) drop_op(s, op);
    op = push_op(s, path, SIGIL_STAGE_WRITE);
    if (!op) return NULL;
    const char *slash = strrchr(path, '/');
    int dir = slash ? (int)(slash - path + 1) : 0;
    int n = snprintf(op->staged, sizeof(op->staged), "%.*s" TEMP_PREFIX "stage-%u" TEMP_SUFFIX, dir, path,
                     s->next_name++);
    if (n < 0 || (size_t)n >= sizeof(op->staged)) {
        s->count--;
        return NULL;
    }
    return op;
}

/* Counts a write, removal or new folder made in place, or names the path it failed on. */
static int noted(sigil_sync_stage *s, const char *path, int rc) {
    if (rc == 0) s->changed++;
    else snprintf(s->failed, sizeof(s->failed), "%s", path);
    return rc;
}

static int stage_write(void *ctx, const char *path, const uint8_t *data, size_t len) {
    sigil_sync_stage *s = (sigil_sync_stage *)ctx;
    const sigil_sync_request *c = s->caller;
    snprintf(s->last, sizeof(s->last), "%s", path);
    if (!s->staging) return noted(s, path, c->write(c->write_ctx, path, data, len));
    sigil_sync_stage_op *op = write_op(s, path);
    int rc = op ? c->write(c->write_ctx, op->staged, data, len) : -1;
    if (rc != 0) snprintf(s->failed, sizeof(s->failed), "%s", path);
    return rc;
}

static int stage_write_from(void *ctx, const char *path, const sigil_io *src) {
    sigil_sync_stage *s = (sigil_sync_stage *)ctx;
    const sigil_sync_request *c = s->caller;
    snprintf(s->last, sizeof(s->last), "%s", path);
    if (!s->staging) return noted(s, path, c->write_from(c->write_ctx, path, src));
    sigil_sync_stage_op *op = write_op(s, path);
    int rc = op ? c->write_from(c->write_ctx, op->staged, src) : -1;
    if (rc != 0) snprintf(s->failed, sizeof(s->failed), "%s", path);
    return rc;
}

static int stage_write_at(void *ctx, const char *path, uint64_t offset, const uint8_t *data, size_t len) {
    sigil_sync_stage *s = (sigil_sync_stage *)ctx;
    const sigil_sync_request *c = s->caller;
    snprintf(s->last, sizeof(s->last), "%s", path);
    return noted(s, path, c->write_at(c->write_ctx, path, offset, data, len));
}

static int stage_remove(void *ctx, const char *path) {
    sigil_sync_stage *s = (sigil_sync_stage *)ctx;
    const sigil_sync_request *c = s->caller;
    if (!s->staging) return noted(s, path, c->remove(c->write_ctx, path));
    sigil_sync_stage_op *op = find_op(s, path);
    if (op && op->kind == SIGIL_STAGE_REMOVE) return 0;
    if (op) {
        unstage(s, op);
        drop_op(s, op);
    }
    return push_op(s, path, SIGIL_STAGE_REMOVE) ? 0 : -1;
}

static int stage_make_dir(void *ctx, const char *path) {
    sigil_sync_stage *s = (sigil_sync_stage *)ctx;
    const sigil_sync_request *c = s->caller;
    if (!s->staging) return noted(s, path, c->make_dir(c->write_ctx, path));
    return push_op(s, path, SIGIL_STAGE_MAKE_DIR) ? 0 : -1;
}

void sigil_sync_stage_begin(sigil_sync_stage *s, const sigil_sync_request *caller) {
    memset(s, 0, sizeof(*s));
    s->caller = caller;
    s->req = *caller;
    s->staging = caller->rename != NULL;
    s->req.save.open = caller->save.open ? stage_open : NULL;
    s->req.save.open_ctx = s;
    s->req.write = caller->write ? stage_write : NULL;
    s->req.write_from = caller->write_from ? stage_write_from : NULL;
    s->req.write_at = caller->write_at ? stage_write_at : NULL;
    s->req.remove = caller->remove ? stage_remove : NULL;
    s->req.rename = NULL;
    s->req.make_dir = caller->make_dir ? stage_make_dir : NULL;
    s->req.write_ctx = s;
}

static int commit_op(const sigil_sync_request *c, const sigil_sync_stage_op *op) {
    switch (op->kind) {
    case SIGIL_STAGE_REMOVE: return c->remove(c->write_ctx, op->path);
    case SIGIL_STAGE_MAKE_DIR: return c->make_dir(c->write_ctx, op->path);
    case SIGIL_STAGE_WRITE: break;
    }
    return c->rename(c->write_ctx, op->staged, op->path);
}

int sigil_sync_stage_commit(sigil_sync_stage *s) {
    size_t i = 0;
    int rc = SIGIL_OK;
    for (; i < s->count && rc == SIGIL_OK; i++) {
        const sigil_sync_stage_op *op = &s->ops[i];
        if (noted(s, op->path, commit_op(s->caller, op)) != 0) rc = SIGIL_ERR_IO;
    }
    for (size_t k = rc == SIGIL_OK ? s->count : i - 1; k < s->count; k++) unstage(s, &s->ops[k]);
    s->count = 0;
    return rc;
}

void sigil_sync_stage_abort(sigil_sync_stage *s) {
    for (size_t i = 0; i < s->count; i++) unstage(s, &s->ops[i]);
    s->count = 0;
}

void sigil_sync_stage_free(sigil_sync_stage *s) {
    free(s->ops);
    s->ops = NULL;
    s->count = 0;
    s->cap = 0;
}
