#include "core/internal.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef LL_HAVE_ZLIB
#include <zlib.h>
#endif

#define LL_BUNDLE_MAGIC "LLBD"
#define LL_BUNDLE_VERSION 1u
#define LL_BUNDLE_HEADER_SIZE 32u
#define LL_BUNDLE_FLAG_ZLIB 1u

typedef struct {
    unsigned char *data;
    size_t len, cap;
    int failed;
} bw;

static void bw_reserve(bw *w, size_t extra) {
    if (w->failed || w->len + extra <= w->cap) return;
    size_t nc = w->cap ? w->cap * 2 : 4096;
    while (nc < w->len + extra) nc *= 2;
    unsigned char *nd = (unsigned char *)realloc(w->data, nc);
    if (!nd) { w->failed = 1; return; }
    w->data = nd;
    w->cap = nc;
}

static void bw_bytes(bw *w, const void *p, size_t n) {
    bw_reserve(w, n);
    if (w->failed) return;
    if (n) memcpy(w->data + w->len, p, n);
    w->len += n;
}

static void bw_u32(bw *w, uint32_t v) {
    unsigned char b[4] = {
        (unsigned char)(v & 0xff), (unsigned char)((v >> 8) & 0xff),
        (unsigned char)((v >> 16) & 0xff), (unsigned char)((v >> 24) & 0xff)
    };
    bw_bytes(w, b, 4);
}

static uint32_t bd_u32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t bd_fnv(const unsigned char *data, size_t len) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

static int bd_safe_name(const char *name) {
    if (!name || !*name || name[0] == '/') return 0;
    const char *p = name;
    while (*p) {
        if (*p == '\\') return 0;
        if (p[0] == '.' && p[1] == '.' && (p[2] == '/' || p[2] == '\0')) return 0;
        if (p[0] == '.' && p[1] == '/' && p == name) return 0;
        p++;
    }
    return 1;
}

int ll_bundle_write(const char *path, const char *const *names,
                    const unsigned char *const *datas, const size_t *sizes,
                    size_t count, int compress, char *err, size_t errsz) {
    if (!path || !names || !datas || !sizes || count > 100000) {
        ll_set_error(err, errsz, "invalid bundle argument");
        return -1;
    }
    if (compress) {
#ifndef LL_HAVE_ZLIB
        ll_set_error(err, errsz, "bundle compression requires zlib (rebuild with ZLIB found)");
        return -1;
#endif
    }
    uint32_t *offsets = (uint32_t *)calloc(count ? count : 1, sizeof(uint32_t));
    uint32_t *cflags = (uint32_t *)calloc(count ? count : 1, sizeof(uint32_t));
    uint32_t *csizes = (uint32_t *)calloc(count ? count : 1, sizeof(uint32_t));
    uint32_t *usizes = (uint32_t *)calloc(count ? count : 1, sizeof(uint32_t));
    uint32_t *checks = (uint32_t *)calloc(count ? count : 1, sizeof(uint32_t));
    if (!offsets || !cflags || !csizes || !usizes || !checks) {
        free(offsets); free(cflags); free(csizes); free(usizes); free(checks);
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    bw out = {0};
    unsigned char zero[LL_BUNDLE_HEADER_SIZE] = {0};
    bw_bytes(&out, zero, sizeof(zero));
    int rc = -1;
    for (size_t i = 0; i < count; i++) {
        if (!names[i] || !bd_safe_name(names[i]) || strlen(names[i]) >= UINT32_MAX) {
            ll_set_error(err, errsz, "invalid bundle entry name");
            goto done;
        }
        if (sizes[i] >= UINT32_MAX) {
            ll_set_error(err, errsz, "bundle entry too large: %s", names[i]);
            goto done;
        }
        const unsigned char *data = datas[i];
        size_t size = sizes[i];
        uint32_t flags = 0;
        const unsigned char *stored = data;
        size_t stored_len = size;
        unsigned char *tmp = NULL;
#ifdef LL_HAVE_ZLIB
        if (compress && size > 0) {
            uLongf bound = compressBound((uLong)size);
            tmp = (unsigned char *)malloc(bound ? bound : 1);
            if (!tmp) {
                ll_set_error(err, errsz, "out of memory");
                goto done;
            }
            uLongf clen = bound;
            if (compress2(tmp, &clen, data, (uLong)size, 6) == Z_OK && clen < size) {
                stored = tmp;
                stored_len = (size_t)clen;
                flags = LL_BUNDLE_FLAG_ZLIB;
            }
        }
#else
        (void)compress;
#endif
        offsets[i] = (uint32_t)out.len;
        cflags[i] = flags;
        csizes[i] = (uint32_t)stored_len;
        usizes[i] = (uint32_t)size;
        checks[i] = bd_fnv(data, size);
        bw_bytes(&out, stored, stored_len);
        free(tmp);
        if (out.failed) {
            ll_set_error(err, errsz, "out of memory building bundle");
            goto done;
        }
    }
    uint32_t index_offset = (uint32_t)out.len;
    for (size_t i = 0; i < count; i++) {
        size_t nl = strlen(names[i]);
        bw_u32(&out, (uint32_t)nl);
        bw_u32(&out, cflags[i]);
        bw_u32(&out, offsets[i]);
        bw_u32(&out, csizes[i]);
        bw_u32(&out, usizes[i]);
        bw_u32(&out, checks[i]);
        bw_bytes(&out, names[i], nl);
    }
    uint32_t index_size = (uint32_t)(out.len - index_offset);
    if (out.failed) {
        ll_set_error(err, errsz, "out of memory building bundle index");
        goto done;
    }
    uint32_t checksum = bd_fnv(out.data + LL_BUNDLE_HEADER_SIZE, out.len - LL_BUNDLE_HEADER_SIZE);
    memcpy(out.data, LL_BUNDLE_MAGIC, 4);
    out.data[4] = (unsigned char)(LL_BUNDLE_VERSION & 0xff);
    out.data[5] = (unsigned char)((LL_BUNDLE_VERSION >> 8) & 0xff);
    out.data[6] = (unsigned char)((LL_BUNDLE_VERSION >> 16) & 0xff);
    out.data[7] = (unsigned char)((LL_BUNDLE_VERSION >> 24) & 0xff);
    unsigned char hdr[LL_BUNDLE_HEADER_SIZE];
    memset(hdr, 0, sizeof(hdr));
    memcpy(hdr, LL_BUNDLE_MAGIC, 4);
    hdr[4] = (unsigned char)(LL_BUNDLE_VERSION & 0xff);
    hdr[5] = (unsigned char)((LL_BUNDLE_VERSION >> 8) & 0xff);
    hdr[6] = (unsigned char)((LL_BUNDLE_VERSION >> 16) & 0xff);
    hdr[7] = (unsigned char)((LL_BUNDLE_VERSION >> 24) & 0xff);
    hdr[12] = (unsigned char)(count & 0xff);
    hdr[13] = (unsigned char)((count >> 8) & 0xff);
    hdr[14] = (unsigned char)((count >> 16) & 0xff);
    hdr[15] = (unsigned char)((count >> 24) & 0xff);
    hdr[16] = (unsigned char)(index_offset & 0xff);
    hdr[17] = (unsigned char)((index_offset >> 8) & 0xff);
    hdr[18] = (unsigned char)((index_offset >> 16) & 0xff);
    hdr[19] = (unsigned char)((index_offset >> 24) & 0xff);
    hdr[20] = (unsigned char)(index_size & 0xff);
    hdr[21] = (unsigned char)((index_size >> 8) & 0xff);
    hdr[22] = (unsigned char)((index_size >> 16) & 0xff);
    hdr[23] = (unsigned char)((index_size >> 24) & 0xff);
    hdr[24] = (unsigned char)(checksum & 0xff);
    hdr[25] = (unsigned char)((checksum >> 8) & 0xff);
    hdr[26] = (unsigned char)((checksum >> 16) & 0xff);
    hdr[27] = (unsigned char)((checksum >> 24) & 0xff);
    memcpy(out.data, hdr, LL_BUNDLE_HEADER_SIZE);
    FILE *f = fopen(path, "wb");
    if (!f) {
        ll_set_error(err, errsz, "cannot create %s", path);
        goto done;
    }
    int ok = fwrite(out.data, 1, out.len, f) == out.len;
    if (fclose(f) != 0) ok = 0;
    if (!ok) {
        ll_set_error(err, errsz, "failed writing %s", path);
        goto done;
    }
    rc = 0;
done:
    free(out.data);
    free(offsets); free(cflags); free(csizes); free(usizes); free(checks);
    return rc;
}

typedef struct {
    char *name;
    uint32_t flags, offset, comp_size, size, checksum;
} bundle_entry;

struct ll_bundle {
    unsigned char *file;
    size_t file_len;
    bundle_entry *entries;
    size_t n_entries;
};

static int raw_read_file(const char *path, unsigned char **out, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
    long sz = ftell(f);
    if (sz < 0) { fclose(f); return -1; }
    rewind(f);
    unsigned char *buf = (unsigned char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return -1; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) { free(buf); return -1; }
    buf[got] = 0;
    *out = buf;
    if (out_len) *out_len = got;
    return 0;
}

int ll_bundle_is_file(const char *path) {
    if (!path || !*path) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    unsigned char m[4] = {0};
    size_t n = fread(m, 1, 4, f);
    fclose(f);
    return n == 4 && memcmp(m, LL_BUNDLE_MAGIC, 4) == 0;
}

int ll_bundle_open(const char *path, ll_bundle **out, char *err, size_t errsz) {
    if (out) *out = NULL;
    if (!path || !out) {
        ll_set_error(err, errsz, "invalid bundle argument");
        return -1;
    }
    unsigned char *buf = NULL;
    size_t len = 0;
    if (raw_read_file(path, &buf, &len) != 0) {
        ll_set_error(err, errsz, "cannot read bundle %s", path);
        return -1;
    }
    if (len < LL_BUNDLE_HEADER_SIZE || memcmp(buf, LL_BUNDLE_MAGIC, 4) != 0) {
        free(buf);
        ll_set_error(err, errsz, "invalid bundle %s (bad magic or truncated header)", path);
        return -1;
    }
    uint32_t version = bd_u32(buf + 4);
    if (version != LL_BUNDLE_VERSION) {
        free(buf);
        ll_set_error(err, errsz, "unsupported bundle version %u in %s", version, path);
        return -1;
    }
    uint32_t n_entries = bd_u32(buf + 12);
    uint32_t index_offset = bd_u32(buf + 16);
    uint32_t index_size = bd_u32(buf + 20);
    uint32_t checksum = bd_u32(buf + 24);
    if (n_entries > 100000 || (size_t)index_offset < LL_BUNDLE_HEADER_SIZE ||
        (size_t)index_offset > len || (size_t)index_size > len - (size_t)index_offset) {
        free(buf);
        ll_set_error(err, errsz, "invalid bundle %s (bad index bounds)", path);
        return -1;
    }
    if (bd_fnv(buf + LL_BUNDLE_HEADER_SIZE, len - LL_BUNDLE_HEADER_SIZE) != checksum) {
        free(buf);
        ll_set_error(err, errsz, "bundle %s checksum mismatch", path);
        return -1;
    }
    ll_bundle *b = (ll_bundle *)calloc(1, sizeof(*b));
    if (!b) { free(buf); ll_set_error(err, errsz, "out of memory"); return -1; }
    b->file = buf;
    b->file_len = len;
    b->n_entries = n_entries;
    if (n_entries > 0) {
        b->entries = (bundle_entry *)calloc(n_entries, sizeof(bundle_entry));
        if (!b->entries) { ll_bundle_free(b); ll_set_error(err, errsz, "out of memory"); return -1; }
    }
    size_t pos = index_offset, end = (size_t)index_offset + index_size;
    for (uint32_t i = 0; i < n_entries; i++) {
        if (pos + 24 > end) {
            ll_bundle_free(b);
            ll_set_error(err, errsz, "truncated bundle index in %s", path);
            return -1;
        }
        uint32_t nl = bd_u32(buf + pos);
        uint32_t flags = bd_u32(buf + pos + 4);
        uint32_t offset = bd_u32(buf + pos + 8);
        uint32_t csize = bd_u32(buf + pos + 12);
        uint32_t usize = bd_u32(buf + pos + 16);
        uint32_t fsum = bd_u32(buf + pos + 20);
        pos += 24;
        if (nl == 0 || nl > 4096 || pos + nl > end) {
            ll_bundle_free(b);
            ll_set_error(err, errsz, "invalid bundle index entry in %s", path);
            return -1;
        }
        char *name = (char *)malloc((size_t)nl + 1);
        if (!name) { ll_bundle_free(b); ll_set_error(err, errsz, "out of memory"); return -1; }
        memcpy(name, buf + pos, nl);
        name[nl] = '\0';
        pos += nl;
        if (!bd_safe_name(name) || (flags & ~LL_BUNDLE_FLAG_ZLIB) ||
            (size_t)offset < LL_BUNDLE_HEADER_SIZE || (size_t)offset + csize > index_offset) {
            free(name);
            ll_bundle_free(b);
            ll_set_error(err, errsz, "invalid bundle entry in %s", path);
            return -1;
        }
        for (uint32_t k = 0; k < i; k++) {
            if (strcmp(b->entries[k].name, name) == 0) {
                free(name);
                ll_bundle_free(b);
                ll_set_error(err, errsz, "duplicate bundle entry in %s", path);
                return -1;
            }
        }
        bundle_entry *e = &b->entries[i];
        e->name = name;
        e->flags = flags;
        e->offset = offset;
        e->comp_size = csize;
        e->size = usize;
        e->checksum = fsum;
    }
    if (pos != end) {
        ll_bundle_free(b);
        ll_set_error(err, errsz, "invalid bundle index size in %s", path);
        return -1;
    }
    *out = b;
    return 0;
}

void ll_bundle_free(ll_bundle *b) {
    if (!b) return;
    for (size_t i = 0; i < b->n_entries; i++) free(b->entries[i].name);
    free(b->entries);
    free(b->file);
    free(b);
}

size_t ll_bundle_entry_count(const ll_bundle *b) { return b ? b->n_entries : 0; }
const char *ll_bundle_entry_name(const ll_bundle *b, size_t index) {
    if (!b || index >= b->n_entries) return NULL;
    return b->entries[index].name;
}
uint32_t ll_bundle_entry_size(const ll_bundle *b, size_t index) {
    if (!b || index >= b->n_entries) return 0;
    return b->entries[index].size;
}

int ll_bundle_has(const ll_bundle *b, const char *name) {
    if (!b || !name) return 0;
    for (size_t i = 0; i < b->n_entries; i++)
        if (strcmp(b->entries[i].name, name) == 0) return 1;
    return 0;
}

int ll_bundle_read(const ll_bundle *b, const char *name, char **data, size_t *len,
                   char *err, size_t errsz) {
    if (data) *data = NULL;
    if (len) *len = 0;
    if (!b || !name || !data) {
        ll_set_error(err, errsz, "invalid bundle read argument");
        return -1;
    }
    const bundle_entry *e = NULL;
    for (size_t i = 0; i < b->n_entries; i++) {
        if (strcmp(b->entries[i].name, name) == 0) { e = &b->entries[i]; break; }
    }
    if (!e) {
        ll_set_error(err, errsz, "bundle entry not found: %s", name);
        return -1;
    }
    unsigned char *out = (unsigned char *)malloc((size_t)e->size + 1);
    if (!out) {
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    if (e->flags & LL_BUNDLE_FLAG_ZLIB) {
#ifdef LL_HAVE_ZLIB
        uLongf dest = (uLongf)e->size;
        if (uncompress(out, &dest, b->file + e->offset, (uLong)e->comp_size) != Z_OK ||
            dest != (uLongf)e->size) {
            free(out);
            ll_set_error(err, errsz, "cannot decompress bundle entry: %s", name);
            return -1;
        }
#else
        free(out);
        ll_set_error(err, errsz, "bundle entry is compressed but zlib is not available: %s", name);
        return -1;
#endif
    } else {
        if (e->comp_size != e->size) {
            free(out);
            ll_set_error(err, errsz, "invalid stored size for bundle entry: %s", name);
            return -1;
        }
        memcpy(out, b->file + e->offset, e->size);
    }
    if (bd_fnv(out, e->size) != e->checksum) {
        free(out);
        ll_set_error(err, errsz, "bundle entry checksum mismatch: %s", name);
        return -1;
    }
    out[e->size] = '\0';
    *data = (char *)out;
    if (len) *len = e->size;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Thread-local virtual file system overlay                           */
/* ------------------------------------------------------------------ */

typedef struct vfs_frame {
    const ll_bundle *bundle;
    char *root;
    size_t root_len;
    struct vfs_frame *prev;
} vfs_frame;

static _Thread_local vfs_frame *vfs_top;

void ll_vfs_push(const void *bundle, const char *root) {
    if (!bundle || !root) return;
    vfs_frame *f = (vfs_frame *)calloc(1, sizeof(*f));
    if (!f) return;
    f->bundle = (const ll_bundle *)bundle;
    size_t rl = strlen(root);
    while (rl > 1 && root[rl - 1] == '/') rl--;
    f->root = (char *)malloc(rl + 1);
    if (!f->root) { free(f); return; }
    memcpy(f->root, root, rl);
    f->root[rl] = '\0';
    f->root_len = rl;
    f->prev = vfs_top;
    vfs_top = f;
}

void ll_vfs_pop(void) {
    if (!vfs_top) return;
    vfs_frame *f = vfs_top;
    vfs_top = f->prev;
    free(f->root);
    free(f);
}

static const char *vfs_rel(const vfs_frame *f, const char *path) {
    if (!f || !path) return NULL;
    if (f->root_len == 1 && f->root[0] == '/') {
        if (path[0] != '/') return NULL;
        return path + 1;
    }
    if (strncmp(path, f->root, f->root_len) != 0) return NULL;
    if (path[f->root_len] != '/') return NULL;
    return path + f->root_len + 1;
}

int ll_vfs_read_file(const char *path, char **data, size_t *len, char *err, size_t errsz) {
    const char *rel = vfs_rel(vfs_top, path);
    if (!rel) return 0;
    if (!*rel) {
        ll_set_error(err, errsz, "not a file: %s", path);
        return -1;
    }
    if (ll_bundle_read(vfs_top->bundle, rel, data, len, err, errsz) != 0) return -1;
    return 1;
}

int ll_vfs_exists(const char *path) {
    const char *rel = vfs_rel(vfs_top, path);
    if (!rel) return 0;
    return ll_bundle_has(vfs_top->bundle, rel) ? 1 : -1;
}
