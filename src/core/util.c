#include "core/util.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void ll_set_error(char *err, size_t errsz, const char *fmt, ...) {
    if (!err || errsz == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errsz, fmt, ap);
    va_end(ap);
}

int ll_temp_file(const char *prefix, char *path, size_t size) {
#ifdef _WIN32
    return ll_win32_temp_file(prefix, path, size);
#else
    const char *dir = getenv("TMPDIR");
    if (!dir || !*dir) dir = "/tmp";
    int n = snprintf(path, size, "%s/%s-XXXXXX", dir, prefix);
    return n > 0 && (size_t)n < size ? mkstemp(path) : -1;
#endif
}

int ll_sbuf_reserve(ll_sbuf *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) return 0;
    size_t nc = b->cap ? b->cap * 2 : 64;
    while (nc < b->len + extra + 1) nc *= 2;
    char *nd = (char *)realloc(b->data, nc);
    if (!nd) {
        b->failed = 1;
        return -1;
    }
    b->data = nd;
    b->cap = nc;
    return 0;
}

int ll_sbuf_append_n(ll_sbuf *b, const char *s, size_t n) {
    if (ll_sbuf_reserve(b, n) != 0) return -1;
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
    return 0;
}

int ll_sbuf_append(ll_sbuf *b, const char *s) { return ll_sbuf_append_n(b, s, strlen(s)); }

char *ll_sbuf_take(ll_sbuf *b) {
    ll_sbuf_append_n(b, "", 0);
    char *out = b->data;
    if (b->failed) {
        free(out);
        out = NULL;
    }
    memset(b, 0, sizeof(*b));
    return out;
}

int ll_read_file(const char *path, char **data, size_t *len, char *err, size_t errsz) {
    int vfs = ll_vfs_read_file(path, data, len, err, errsz);
    if (vfs > 0) return 0;
    if (vfs < 0) return -1;
    FILE *f = fopen(path, "rb");
    if (!f) {
        ll_set_error(err, errsz, "cannot open %s", path);
        return -1;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        ll_set_error(err, errsz, "cannot seek %s", path);
        return -1;
    }
    long sz = ftell(f);
    if (sz < 0) {
        fclose(f);
        ll_set_error(err, errsz, "cannot tell size of %s", path);
        return -1;
    }
    rewind(f);
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) {
        fclose(f);
        ll_set_error(err, errsz, "out of memory reading %s", path);
        return -1;
    }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) {
        free(buf);
        ll_set_error(err, errsz, "short read on %s", path);
        return -1;
    }
    buf[got] = '\0';
    *data = buf;
    if (len) *len = got;
    return 0;
}

/* FNV-1a 64-bit */
static uint64_t map_hash(const char *s) {
    uint64_t h = 1469598103934665603ULL;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        h ^= (uint64_t)*p;
        h *= 1099511628211ULL;
    }
    return h;
}

void ll_strmap_init(ll_strmap *m) {
    m->entries = NULL;
    m->cap = 0;
    m->n = 0;
}

void ll_strmap_free(ll_strmap *m, void (*free_value)(void *)) {
    if (!m) return;
    for (size_t i = 0; i < m->cap; i++) {
        if (m->entries[i].used) {
            free(m->entries[i].key);
            if (free_value) free_value(m->entries[i].value);
        }
    }
    free(m->entries);
    m->entries = NULL;
    m->cap = 0;
    m->n = 0;
}

static int map_resize(ll_strmap *m, size_t newcap) {
    ll_map_entry *ne = (ll_map_entry *)calloc(newcap, sizeof(ll_map_entry));
    if (!ne) return -1;
    for (size_t i = 0; i < m->cap; i++) {
        if (!m->entries[i].used) continue;
        size_t idx = (size_t)(map_hash(m->entries[i].key) & (newcap - 1));
        while (ne[idx].used) idx = (idx + 1) & (newcap - 1);
        ne[idx] = m->entries[i];
    }
    free(m->entries);
    m->entries = ne;
    m->cap = newcap;
    return 0;
}

int ll_strmap_put(ll_strmap *m, const char *key, void *value, void (*free_value)(void *)) {
    if (m->cap == 0 || (m->n + 1) * 10 >= m->cap * 7) {
        size_t nc = m->cap ? m->cap * 2 : 64;
        if (map_resize(m, nc) != 0) return -1;
    }
    size_t idx = (size_t)(map_hash(key) & (m->cap - 1));
    while (m->entries[idx].used) {
        if (strcmp(m->entries[idx].key, key) == 0) {
            if (free_value) free_value(m->entries[idx].value);
            m->entries[idx].value = value;
            return 0;
        }
        idx = (idx + 1) & (m->cap - 1);
    }
    m->entries[idx].key = strdup(key);
    if (!m->entries[idx].key) return -1;
    m->entries[idx].value = value;
    m->entries[idx].used = 1;
    m->n++;
    return 0;
}

int ll_strmap_remove(ll_strmap *m, const char *key) {
    if (!m || m->cap == 0 || !key) return 0;
    if (!ll_strmap_get(m, key)) return 0;
    ll_strmap nm;
    ll_strmap_init(&nm);
    for (size_t i = 0; i < m->cap; i++) {
        if (!m->entries[i].used) continue;
        if (strcmp(m->entries[i].key, key) == 0) continue;
        if (ll_strmap_put(&nm, m->entries[i].key, m->entries[i].value, NULL) != 0) {
            ll_strmap_free(&nm, NULL);
            return 0;
        }
    }
    ll_strmap_free(m, NULL);
    *m = nm;
    return 1;
}

void *ll_strmap_get(const ll_strmap *m, const char *key) {
    if (!m || m->cap == 0) return NULL;
    size_t idx = (size_t)(map_hash(key) & (m->cap - 1));
    while (m->entries[idx].used) {
        if (strcmp(m->entries[idx].key, key) == 0) return m->entries[idx].value;
        idx = (idx + 1) & (m->cap - 1);
    }
    return NULL;
}
