#include "core/fsa.h"
#include "core/util.h"

#include <stdlib.h>
#include <string.h>

#define FSA_VERSION_FSA5 5
#define FSA_VERSION_CFSA 0xc5
#define FSA_VERSION_CFSA2 0xc6
#define CFSA_LABEL_MAPPING_SIZE 32
#define BIT_TARGET_NEXT 0x80
#define BIT_LAST_ARC 0x40
#define BIT_FINAL_ARC 0x20
#define LABEL_INDEX_MASK 0x1f
#define FLAG_NUMBERS 0x0100

void ll_bytes_vec_free(ll_bytes_vec *v) {
    if (!v) return;
    for (size_t i = 0; i < v->n; i++) free(v->items[i].data);
    free(v->items);
    v->items = NULL;
    v->n = v->cap = 0;
}

static int bytes_vec_push(ll_bytes_vec *v, const uint8_t *data, size_t len) {
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 8;
        ll_bytes *ni = (ll_bytes *)realloc(v->items, nc * sizeof(ll_bytes));
        if (!ni) return -1;
        v->items = ni;
        v->cap = nc;
    }
    uint8_t *copy = (uint8_t *)malloc(len ? len : 1);
    if (!copy) return -1;
    if (len) memcpy(copy, data, len);
    v->items[v->n].data = copy;
    v->items[v->n].len = len;
    v->n++;
    return 0;
}

static int read_vint(const uint8_t *a, size_t len, size_t off, size_t *val, size_t *next) {
    if (off >= len) return -1;
    uint8_t b = a[off];
    size_t v = (size_t)(b & 0x7f);
    unsigned shift = 7;
    while (b & 0x80) {
        off++;
        if (off >= len) return -1;
        b = a[off];
        v |= ((size_t)(b & 0x7f)) << shift;
        shift += 7;
        if (shift > 63) return -1;
    }
    if (val) *val = v;
    if (next) *next = off + 1;
    return 0;
}

static size_t skip_vint(const uint8_t *a, size_t len, size_t off) {
    while (off < len && (a[off] & 0x80)) off++;
    return off + 1;
}

static size_t first_arc(const ll_fsa *f, size_t node) {
    if (f->version != FSA_VERSION_CFSA2) {
        if (node >= f->arcs_len) return 0;
        return node + f->node_data_length;
    }
    if (f->has_numbers) {
        if (node >= f->arcs_len) return 0;
        return skip_vint(f->arcs, f->arcs_len, node);
    }
    return node;
}

/* CFSA (v1) arc: the flags byte comes first, with the FSA5 flag bits. When
 * NEXT is set its upper 5 bits index the label mapping (0 = label stored in the
 * following byte); otherwise they are the low bits of the target address. */
static int cfsa_label_mapped(const ll_fsa *f, size_t arc) {
    return (f->arcs[arc] & 0x04) != 0 && (f->arcs[arc] >> 3) != 0;
}

static uint8_t arc_label(const ll_fsa *f, size_t arc) {
    if (arc >= f->arcs_len) return 0;
    if (f->version == FSA_VERSION_FSA5) return f->arcs[arc];
    if (f->version == FSA_VERSION_CFSA) {
        if (cfsa_label_mapped(f, arc)) return f->label_mapping[f->arcs[arc] >> 3];
        return arc + 1 < f->arcs_len ? f->arcs[arc + 1] : 0;
    }
    uint8_t idx = f->arcs[arc] & LABEL_INDEX_MASK;
    if (idx > 0) {
        if (idx < f->label_mapping_len) return f->label_mapping[idx];
        return 0;
    }
    if (arc + 1 < f->arcs_len) return f->arcs[arc + 1];
    return 0;
}

static int arc_is_last(const ll_fsa *f, size_t arc) {
    if (arc >= f->arcs_len) return 0;
    if (f->version == FSA_VERSION_FSA5) return arc + 1 < f->arcs_len && (f->arcs[arc + 1] & 0x02) != 0;
    if (f->version == FSA_VERSION_CFSA) return (f->arcs[arc] & 0x02) != 0;
    return (f->arcs[arc] & BIT_LAST_ARC) != 0;
}

static int arc_is_final(const ll_fsa *f, size_t arc) {
    if (arc >= f->arcs_len) return 0;
    if (f->version == FSA_VERSION_FSA5) return arc + 1 < f->arcs_len && (f->arcs[arc + 1] & 0x01) != 0;
    if (f->version == FSA_VERSION_CFSA) return (f->arcs[arc] & 0x01) != 0;
    return (f->arcs[arc] & BIT_FINAL_ARC) != 0;
}

static int arc_next_set(const ll_fsa *f, size_t arc) {
    if (arc >= f->arcs_len) return 0;
    if (f->version == FSA_VERSION_FSA5) return arc + 1 < f->arcs_len && (f->arcs[arc + 1] & 0x04) != 0;
    if (f->version == FSA_VERSION_CFSA) return (f->arcs[arc] & 0x04) != 0;
    return (f->arcs[arc] & BIT_TARGET_NEXT) != 0;
}

static size_t skip_arc(const ll_fsa *f, size_t off) {
    if (off >= f->arcs_len) return 0;
    if (f->version == FSA_VERSION_FSA5) {
        if (off + 1 >= f->arcs_len) return 0;
        return off + (arc_next_set(f, off) ? 2 : 1 + f->gtl);
    }
    if (f->version == FSA_VERSION_CFSA) {
        if (arc_next_set(f, off)) return off + (cfsa_label_mapped(f, off) ? 1 : 2);
        return off + 1 + f->gtl;
    }
    uint8_t flag = f->arcs[off++];
    if ((flag & LABEL_INDEX_MASK) == 0) off++;
    if ((flag & BIT_TARGET_NEXT) == 0) {
        off = skip_vint(f->arcs, f->arcs_len, off);
    }
    return off;
}

static size_t dest(const ll_fsa *f, size_t arc) {
    if (arc >= f->arcs_len) return 0;
    if (f->version == FSA_VERSION_FSA5) {
        if (arc_next_set(f, arc)) return skip_arc(f, arc);
        size_t v = 0;
        for (size_t k = 0; k < f->gtl; k++) {
            if (arc + 1 + k >= f->arcs_len) return 0;
            v |= ((size_t)f->arcs[arc + 1 + k]) << (8 * k);
        }
        return v >> 3;
    }
    if (f->version == FSA_VERSION_CFSA) {
        if (arc_next_set(f, arc)) return skip_arc(f, arc);
        if (arc + f->gtl >= f->arcs_len) return 0;
        size_t v = f->arcs[arc];
        for (size_t k = 1; k < f->gtl; k++) v |= ((size_t)f->arcs[arc + 1 + k]) << (8 * k);
        return v >> 3;
    }
    if (arc_next_set(f, arc)) {
        while (!arc_is_last(f, arc)) arc = skip_arc(f, arc);
        return skip_arc(f, arc);
    }
    size_t off = arc + 1;
    if ((f->arcs[arc] & LABEL_INDEX_MASK) == 0) off = arc + 2;
    size_t v = 0;
    if (read_vint(f->arcs, f->arcs_len, off, &v, NULL) != 0) return 0;
    return v;
}

static size_t next_arc(const ll_fsa *f, size_t arc) {
    if (arc_is_last(f, arc)) return 0;
    return skip_arc(f, arc);
}

static size_t get_arc(const ll_fsa *f, size_t node, uint8_t label) {
    if (node >= f->arcs_len) return 0;
    for (size_t arc = first_arc(f, node); arc != 0 && arc < f->arcs_len; arc = next_arc(f, arc)) {
        if (arc_label(f, arc) == label) return arc;
    }
    return 0;
}

int ll_fsa_load(const char *path, ll_fsa *out, char *err, size_t errsz) {
    memset(out, 0, sizeof(*out));
    char *buf = NULL;
    size_t len = 0;
    if (ll_read_file(path, &buf, &len, err, errsz) != 0) return -1;
    if (len < 8 || (uint8_t)buf[0] != '\\' || buf[1] != 'f' || buf[2] != 's' || buf[3] != 'a') {
        ll_set_error(err, errsz, "invalid FSA header in %s", path);
        free(buf);
        return -1;
    }
    uint8_t version = (uint8_t)buf[4];
    if (version == FSA_VERSION_CFSA2) {
        uint16_t flags = ((uint16_t)(uint8_t)buf[5] << 8) | (uint8_t)buf[6];
        size_t lm_size = (uint8_t)buf[7];
        if (len < 8 + lm_size) {
            ll_set_error(err, errsz, "truncated label mapping in %s", path);
            free(buf);
            return -1;
        }
        out->data = (uint8_t *)buf;
        out->len = len;
        out->version = FSA_VERSION_CFSA2;
        out->label_mapping = out->data + 8;
        out->label_mapping_len = lm_size;
        out->arcs = out->data + 8 + lm_size;
        out->arcs_len = len - 8 - lm_size;
        out->has_numbers = (flags & FLAG_NUMBERS) != 0;
        if (out->arcs_len == 0) {
            ll_set_error(err, errsz, "empty FSA in %s", path);
            ll_fsa_free(out);
            return -1;
        }
        size_t fa = first_arc(out, 0);
        out->root = dest(out, fa);
        return 0;
    }
    if (version == FSA_VERSION_FSA5 || version == FSA_VERSION_CFSA) {
        size_t lm_size = version == FSA_VERSION_CFSA ? CFSA_LABEL_MAPPING_SIZE : 0;
        if (len < 8 + lm_size) {
            ll_set_error(err, errsz, "truncated label mapping in %s", path);
            free(buf);
            return -1;
        }
        out->data = (uint8_t *)buf;
        out->len = len;
        out->version = version;
        uint8_t hgtl = (uint8_t)buf[7];
        out->node_data_length = (size_t)((hgtl >> 4) & 0x0f);
        out->gtl = (size_t)(hgtl & 0x0f);
        out->has_numbers = (hgtl & 0xf0) != 0;
        out->label_mapping = out->data + 8;
        out->label_mapping_len = lm_size;
        out->arcs = out->data + 8 + lm_size;
        out->arcs_len = len - 8 - lm_size;
        if (out->arcs_len == 0) {
            ll_set_error(err, errsz, "empty FSA in %s", path);
            ll_fsa_free(out);
            return -1;
        }
        /* FSA5/CFSA root: skip the dummy epsilon arc, then follow the epsilon
         * node's first arc to the real root. */
        size_t fa = first_arc(out, 0);
        size_t epsilon = skip_arc(out, fa);
        size_t ea = first_arc(out, epsilon);
        out->root = dest(out, ea);
        return 0;
    }
    ll_set_error(err, errsz, "unsupported FSA version 0x%02x in %s", version, path);
    free(buf);
    return -1;
}

void ll_fsa_free(ll_fsa *f) {
    if (!f) return;
    free(f->data);
    memset(f, 0, sizeof(*f));
}

typedef struct walk_ctx {
    const ll_fsa *f;
    uint8_t *buf;
    size_t len;
    size_t cap;
    ll_bytes_vec *out;
} walk_ctx;

static int walk_node(walk_ctx *w, size_t node) {
    if (node == 0 || node >= w->f->arcs_len) return 0;
    for (size_t arc = first_arc(w->f, node); arc != 0 && arc < w->f->arcs_len; arc = next_arc(w->f, arc)) {
        uint8_t label = arc_label(w->f, arc);
        if (w->len == w->cap) {
            size_t nc = w->cap ? w->cap * 2 : 32;
            uint8_t *nb = (uint8_t *)realloc(w->buf, nc);
            if (!nb) return -1;
            w->buf = nb;
            w->cap = nc;
        }
        w->buf[w->len++] = label;
        if (arc_is_final(w->f, arc)) {
            if (bytes_vec_push(w->out, w->buf, w->len) != 0) return -1;
        }
        size_t d = dest(w->f, arc);
        if (d != 0) {
            if (walk_node(w, d) != 0) return -1;
        }
        w->len--;
    }
    return 0;
}

int ll_fsa_lookup_encoded_sep(const ll_fsa *f, const char *prefix, char sep, ll_bytes_vec *out) {
    memset(out, 0, sizeof(*out));
    size_t node = f->root;
    if (node == 0) return 0;
    for (const unsigned char *p = (const unsigned char *)prefix; *p; p++) {
        size_t arc = get_arc(f, node, *p);
        if (arc == 0) return 0;
        size_t d = dest(f, arc);
        if (d == 0) return 0;
        node = d;
    }
    size_t sep_arc = get_arc(f, node, (uint8_t)sep);
    if (sep_arc == 0) return 0;
    size_t start = dest(f, sep_arc);
    if (start == 0) return 0;
    walk_ctx w = {.f = f, .buf = NULL, .len = 0, .cap = 0, .out = out};
    int rc = walk_node(&w, start);
    free(w.buf);
    if (rc != 0) {
        ll_bytes_vec_free(out);
        return -1;
    }
    return 0;
}

int ll_fsa_lookup_encoded(const ll_fsa *f, const char *prefix, ll_bytes_vec *out) {
    return ll_fsa_lookup_encoded_sep(f, prefix, '_', out);
}

size_t ll_fsa_root(const ll_fsa *f) { return f ? f->root : 0; }
size_t ll_fsa_first_arc(const ll_fsa *f, size_t node) { return first_arc(f, node); }
size_t ll_fsa_next_arc(const ll_fsa *f, size_t arc) { return next_arc(f, arc); }
uint8_t ll_fsa_arc_label(const ll_fsa *f, size_t arc) { return arc_label(f, arc); }
int ll_fsa_arc_final(const ll_fsa *f, size_t arc) { return arc_is_final(f, arc); }
int ll_fsa_arc_terminal(const ll_fsa *f, size_t arc) { return dest(f, arc) == 0; }
size_t ll_fsa_end_node(const ll_fsa *f, size_t arc) { return dest(f, arc); }
size_t ll_fsa_get_arc(const ll_fsa *f, size_t node, uint8_t label) { return get_arc(f, node, label); }
