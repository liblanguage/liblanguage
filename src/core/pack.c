#include "core/internal.h"
#include "core/utf8.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* Binary writer / reader                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    ll_strmap map;
    char **items;
    size_t n, cap;
} pk_strtab;

static void pk_strtab_init(pk_strtab *t) {
    memset(t, 0, sizeof(*t));
    ll_strmap_init(&t->map);
}

static void pk_strtab_free(pk_strtab *t) {
    ll_strmap_free(&t->map, NULL);
    for (size_t i = 0; i < t->n; i++) free(t->items[i]);
    free(t->items);
    memset(t, 0, sizeof(*t));
}

static uint32_t pk_strtab_intern(pk_strtab *t, const char *s) {
    void *v = ll_strmap_get(&t->map, s);
    if (v) return (uint32_t)((uintptr_t)v - 1);
    if (t->n >= UINT32_MAX - 1) return UINT32_MAX;
    char *copy = strdup(s);
    if (!copy) return UINT32_MAX;
    if (t->n == t->cap) {
        size_t nc = t->cap ? t->cap * 2 : 256;
        char **ni = (char **)realloc(t->items, nc * sizeof(char *));
        if (!ni) { free(copy); return UINT32_MAX; }
        t->items = ni;
        t->cap = nc;
    }
    uint32_t id = (uint32_t)t->n;
    if (ll_strmap_put(&t->map, s, (void *)(uintptr_t)(id + 1), NULL) != 0) {
        free(copy);
        return UINT32_MAX;
    }
    t->items[t->n++] = copy;
    return id;
}

typedef struct {
    unsigned char *data;
    size_t len, cap;
    int failed;
    pk_strtab *tab;
    const ll_pattern **pats;
    size_t n_pats, cap_pats;
} pk_writer;

static void pw_reserve(pk_writer *w, size_t extra) {
    if (w->failed) return;
    if (w->len + extra <= w->cap) return;
    size_t nc = w->cap ? w->cap * 2 : 1024;
    while (nc < w->len + extra) nc *= 2;
    unsigned char *nd = (unsigned char *)realloc(w->data, nc);
    if (!nd) { w->failed = 1; return; }
    w->data = nd;
    w->cap = nc;
}

static void pw_u8(pk_writer *w, uint8_t v) {
    pw_reserve(w, 1);
    if (!w->failed) w->data[w->len++] = v;
}

static void pw_u32(pk_writer *w, uint32_t v) {
    unsigned char buf[5];
    size_t n = 0;
    do {
        unsigned char b = (unsigned char)(v & 0x7fu);
        v >>= 7;
        if (v) b |= 0x80u;
        buf[n++] = b;
    } while (v);
    pw_reserve(w, n);
    if (w->failed) return;
    memcpy(w->data + w->len, buf, n);
    w->len += n;
}

static void pw_i32(pk_writer *w, int v) {
    uint32_t uv = (uint32_t)v;
    uint32_t z = (uv << 1) ^ (uint32_t)(v < 0 ? 0xffffffffu : 0u);
    pw_u32(w, z);
}

static void pw_bytes(pk_writer *w, const void *p, size_t n) {
    pw_reserve(w, n);
    if (w->failed) return;
    if (n) memcpy(w->data + w->len, p, n);
    w->len += n;
}

static void pw_str(pk_writer *w, const char *s) {
    if (!s) { pw_u32(w, UINT32_MAX); return; }
    if (w->tab) {
        uint32_t id = pk_strtab_intern(w->tab, s);
        if (id == UINT32_MAX) { w->failed = 1; return; }
        pw_u32(w, id);
        return;
    }
    size_t n = strlen(s);
    if (n >= UINT32_MAX) { w->failed = 1; return; }
    pw_u32(w, (uint32_t)n);
    pw_bytes(w, s, n);
}

typedef struct {
    const unsigned char *data;
    size_t len, pos;
    ll_parse_ctx *ctx;
    int failed;
    char **strtab;
    size_t n_strtab;
    int use_strtab;
    ll_pattern **pats;
    size_t n_pats, cap_pats;
} pk_reader;

static int pr_fail(pk_reader *r, const char *msg) {
    if (!r->failed) {
        r->failed = 1;
        ll_set_error(r->ctx->err, r->ctx->errsz, "pack: %s", msg);
    }
    return -1;
}

static int pr_u8(pk_reader *r, uint8_t *out) {
    if (r->failed) return -1;
    if (r->pos + 1 > r->len) return pr_fail(r, "truncated data");
    *out = r->data[r->pos++];
    return 0;
}

static int pr_u32(pk_reader *r, uint32_t *out) {
    if (r->failed) return -1;
    uint32_t v = 0;
    int shift = 0;
    for (int i = 0; i < 5; i++) {
        if (r->pos >= r->len) return pr_fail(r, "truncated data");
        unsigned char b = r->data[r->pos++];
        if (shift == 28 && (b & 0xf0u)) return pr_fail(r, "invalid varint");
        v |= (uint32_t)(b & 0x7fu) << shift;
        if (!(b & 0x80u)) {
            *out = v;
            return 0;
        }
        shift += 7;
    }
    return pr_fail(r, "invalid varint");
}

static int pr_i32(pk_reader *r, int *out) {
    uint32_t z;
    if (pr_u32(r, &z) != 0) return -1;
    *out = (int)((z >> 1) ^ (uint32_t)(-(int32_t)(z & 1u)));
    return 0;
}

static char *pr_str(pk_reader *r) {
    uint32_t n;
    if (pr_u32(r, &n) != 0) return NULL;
    if (n == UINT32_MAX) return NULL;
    if (r->use_strtab) {
        if (n >= r->n_strtab) { pr_fail(r, "invalid string id"); return NULL; }
        return r->strtab[n];
    }
    if (r->pos + n > r->len) { pr_fail(r, "truncated string"); return NULL; }
    char *s = ll_arena_strndup(r->ctx->arena, (const char *)(r->data + r->pos), n);
    r->pos += n;
    if (!s) pr_fail(r, "out of memory");
    return s;
}

/* Reads the interned string table at the start of a payload and leaves the
 * reader positioned at the body with string-id mode enabled. */
static int pr_read_strtab(pk_reader *r) {
    uint32_t n = 0;
    if (pr_u32(r, &n) != 0) return -1;
    if (n > 10000000u) return pr_fail(r, "string table too large");
    char **tab = NULL;
    if (n > 0) {
        tab = (char **)ll_arena_alloc(r->ctx->arena, n * sizeof(char *));
        if (!tab) return pr_fail(r, "out of memory");
        for (uint32_t i = 0; i < n; i++) {
            uint32_t len = 0;
            if (pr_u32(r, &len) != 0) return -1;
            if (r->pos + len > r->len) return pr_fail(r, "truncated string table");
            tab[i] = ll_arena_strndup(r->ctx->arena, (const char *)(r->data + r->pos), len);
            if (!tab[i]) return pr_fail(r, "out of memory");
            r->pos += len;
        }
    }
    r->strtab = tab;
    r->n_strtab = n;
    r->use_strtab = 1;
    return 0;
}

static int pack_write_file(const char *path, uint32_t kind, pk_writer *w,
                           char *err, size_t errsz);

static int pack_write_interned(const char *path, uint32_t kind, pk_writer *body,
                               pk_strtab *st, char *err, size_t errsz) {
    if (body->failed) {
        ll_set_error(err, errsz, "out of memory building pack");
        return -1;
    }
    pk_writer out = {0};
    pw_u32(&out, (uint32_t)st->n);
    for (size_t i = 0; i < st->n; i++) {
        size_t l = strlen(st->items[i]);
        if (l >= UINT32_MAX) { out.failed = 1; break; }
        pw_u32(&out, (uint32_t)l);
        pw_bytes(&out, st->items[i], l);
    }
    pw_bytes(&out, body->data, body->len);
    int rc = pack_write_file(path, kind, &out, err, errsz);
    free(out.data);
    return rc;
}

/* ------------------------------------------------------------------ */
/* Header / file helpers                                              */
/* ------------------------------------------------------------------ */

static uint32_t pack_checksum(const unsigned char *data, size_t len) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) {
        h ^= (uint32_t)data[i];
        h *= 16777619u;
    }
    return h;
}

static uint32_t rd32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wr32(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char)(v & 0xff);
    p[1] = (unsigned char)((v >> 8) & 0xff);
    p[2] = (unsigned char)((v >> 16) & 0xff);
    p[3] = (unsigned char)((v >> 24) & 0xff);
}

int ll_pack_exists(const char *path) {
    if (!path || !*path) return 0;
    int vfs = ll_vfs_exists(path);
    if (vfs != 0) return vfs > 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static int pack_read_file(const char *path, uint32_t expect_kind, uint32_t *out_kind,
                          unsigned char **out_buf, const unsigned char **out_payload,
                          uint32_t *out_len, char *err, size_t errsz) {
    char *buf = NULL;
    size_t len = 0;
    if (ll_read_file(path, &buf, &len, err, errsz) != 0) return -1;
    if (len < 20 || memcmp(buf, "LLPK", 4) != 0) {
        free(buf);
        ll_set_error(err, errsz, "invalid ll-data pack (bad magic or truncated header)");
        return -1;
    }
    uint32_t version = rd32((const unsigned char *)buf + 4);
    uint32_t kind = rd32((const unsigned char *)buf + 8);
    uint32_t payload_size = rd32((const unsigned char *)buf + 12);
    uint32_t checksum = rd32((const unsigned char *)buf + 16);
    if (version != LL_PACK_VERSION) {
        free(buf);
        ll_set_error(err, errsz, "unsupported ll-data pack version %u (expected %u)",
                     version, LL_PACK_VERSION);
        return -1;
    }
    if (expect_kind && kind != expect_kind) {
        free(buf);
        ll_set_error(err, errsz, "unexpected ll-data pack kind %u (expected %u)",
                     kind, expect_kind);
        return -1;
    }
    if ((size_t)payload_size != len - 20) {
        free(buf);
        ll_set_error(err, errsz, "truncated or corrupt ll-data pack payload");
        return -1;
    }
    const unsigned char *payload = (const unsigned char *)buf + 20;
    if (pack_checksum(payload, payload_size) != checksum) {
        free(buf);
        ll_set_error(err, errsz, "ll-data pack checksum mismatch");
        return -1;
    }
    *out_buf = (unsigned char *)buf;
    *out_payload = payload;
    if (out_len) *out_len = payload_size;
    if (out_kind) *out_kind = kind;
    return 0;
}

static int pack_write_file(const char *path, uint32_t kind, pk_writer *w,
                           char *err, size_t errsz) {
    if (w->failed) {
        ll_set_error(err, errsz, "out of memory building pack");
        return -1;
    }
    unsigned char header[20];
    memcpy(header, "LLPK", 4);
    wr32(header + 4, LL_PACK_VERSION);
    wr32(header + 8, kind);
    wr32(header + 12, (uint32_t)w->len);
    wr32(header + 16, pack_checksum(w->data, w->len));
    FILE *f = fopen(path, "wb");
    if (!f) {
        ll_set_error(err, errsz, "cannot create %s", path);
        return -1;
    }
    int ok = fwrite(header, 1, sizeof(header), f) == sizeof(header) &&
             (w->len == 0 || fwrite(w->data, 1, w->len, f) == w->len);
    if (fclose(f) != 0) ok = 0;
    if (!ok) {
        ll_set_error(err, errsz, "failed writing %s", path);
        return -1;
    }
    return 0;
}

int ll_pack_get_info(const char *path, uint32_t *version, uint32_t *kind,
                     uint32_t *payload_size, char *err, size_t errsz) {
    unsigned char *buf = NULL;
    const unsigned char *payload = NULL;
    uint32_t k = 0, sz = 0;
    if (pack_read_file(path, 0, &k, &buf, &payload, &sz, err, errsz) != 0) return -1;
    if (version) *version = LL_PACK_VERSION;
    if (kind) *kind = k;
    if (payload_size) *payload_size = sz;
    free(buf);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Regex recompilation helpers                                        */
/* ------------------------------------------------------------------ */

static int pk_compile(pk_reader *r, const char *pattern, int caseless, int full,
                      ll_regex **out) {
    if (!pattern || !*pattern) return 0;
    if (ll_regex_compile(r->ctx->regex_pool, pattern, caseless, full, out,
                         r->ctx->err, r->ctx->errsz) != 0)
        return pr_fail(r, r->ctx->err[0] ? r->ctx->err : "regex compile error");
    return 0;
}

/* ------------------------------------------------------------------ */
/* Match references and templates                                     */
/* ------------------------------------------------------------------ */

static void write_match_ref(pk_writer *w, const ll_match_ref *m) {
    pw_i32(w, m->no);
    pw_str(w, m->regex_match);
    pw_str(w, m->regex_replace);
    pw_i32(w, m->has_regexp);
    pw_str(w, m->case_conversion);
    pw_str(w, m->postag);
    pw_i32(w, m->postag_regexp);
    pw_str(w, m->postag_replace);
    pw_str(w, m->include_skipped);
    pw_i32(w, m->set_pos);
    pw_str(w, m->lemma);
    pw_i32(w, m->suppress_misspelled);
}

static int read_match_ref(pk_reader *r, ll_match_ref **out) {
    ll_match_ref *m = (ll_match_ref *)ll_arena_calloc(r->ctx->arena, sizeof(ll_match_ref));
    if (!m) return pr_fail(r, "out of memory");
    if (pr_i32(r, &m->no) != 0) return -1;
    m->regex_match = pr_str(r);
    m->regex_replace = pr_str(r);
    if (pr_i32(r, &m->has_regexp) != 0) return -1;
    m->case_conversion = pr_str(r);
    m->postag = pr_str(r);
    if (pr_i32(r, &m->postag_regexp) != 0) return -1;
    m->postag_replace = pr_str(r);
    m->include_skipped = pr_str(r);
    if (pr_i32(r, &m->set_pos) != 0) return -1;
    m->lemma = pr_str(r);
    if (pr_i32(r, &m->suppress_misspelled) != 0) return -1;
    if (r->failed) return -1;
    if (m->regex_match && *m->regex_match) {
        m->has_regexp = 1;
        if (pk_compile(r, m->regex_match, 0, 0, &m->regex_re) != 0) return -1;
    }
    if (m->postag && *m->postag && m->postag_regexp) {
        if (pk_compile(r, m->postag, 0, 1, &m->postag_re) != 0) return -1;
    }
    if (m->lemma) {
        m->postag_regexp = 1;
        if (m->postag && *m->postag && !m->postag_re) {
            if (pk_compile(r, m->postag, 0, 1, &m->postag_re) != 0) return -1;
        }
    }
    *out = m;
    return 0;
}

static void write_tpl_items(pk_writer *w, const ll_tpl_item *items, size_t n);

static void write_tpl_item(pk_writer *w, const ll_tpl_item *it) {
    pw_u32(w, (uint32_t)it->kind);
    pw_str(w, it->text);
    pw_i32(w, it->suppress);
    pw_u8(w, it->match ? 1 : 0);
    if (it->match) write_match_ref(w, it->match);
    pw_u32(w, (uint32_t)it->n_children);
    write_tpl_items(w, it->children, it->n_children);
}

static void write_tpl_items(pk_writer *w, const ll_tpl_item *items, size_t n) {
    for (size_t i = 0; i < n; i++) write_tpl_item(w, &items[i]);
}

static void write_template(pk_writer *w, const ll_template *t) {
    pw_u32(w, (uint32_t)t->n_items);
    write_tpl_items(w, t->items, t->n_items);
    pw_i32(w, t->suppress_misspelled);
}

static int read_tpl_items(pk_reader *r, ll_tpl_item **out, size_t *out_n) {
    uint32_t n = 0;
    if (pr_u32(r, &n) != 0) return -1;
    if (n > 10000000u) return pr_fail(r, "template too large");
    ll_tpl_item *arr = NULL;
    if (n > 0) {
        arr = (ll_tpl_item *)ll_arena_calloc(r->ctx->arena, n * sizeof(ll_tpl_item));
        if (!arr) return pr_fail(r, "out of memory");
    }
    for (uint32_t i = 0; i < n; i++) {
        uint32_t kind = 0;
        if (pr_u32(r, &kind) != 0) return -1;
        arr[i].kind = (ll_tpl_kind)kind;
        arr[i].text = pr_str(r);
        if (pr_i32(r, &arr[i].suppress) != 0) return -1;
        uint8_t has_match = 0;
        if (pr_u8(r, &has_match) != 0) return -1;
        if (has_match) {
            if (read_match_ref(r, &arr[i].match) != 0) return -1;
        }
        if (read_tpl_items(r, &arr[i].children, &arr[i].n_children) != 0) return -1;
    }
    *out = arr;
    *out_n = n;
    return 0;
}

static int read_template(pk_reader *r, ll_template *t) {
    memset(t, 0, sizeof(*t));
    if (read_tpl_items(r, &t->items, &t->n_items) != 0) return -1;
    if (pr_i32(r, &t->suppress_misspelled) != 0) return -1;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Pattern tokens and patterns                                        */
/* ------------------------------------------------------------------ */

typedef struct {
    const ll_unify_block **items;
    size_t n, cap;
} blk_table;

static int blk_index(blk_table *bt, const ll_unify_block *b) {
    if (!b) return -1;
    for (size_t i = 0; i < bt->n; i++)
        if (bt->items[i] == b) return (int)i;
    if (bt->n == bt->cap) {
        size_t nc = bt->cap ? bt->cap * 2 : 4;
        const ll_unify_block **ni = (const ll_unify_block **)realloc(bt->items, nc * sizeof(*ni));
        if (!ni) return -1;
        bt->items = ni;
        bt->cap = nc;
    }
    bt->items[bt->n] = b;
    return (int)bt->n++;
}

static void collect_blocks_token(blk_table *bt, const ll_pattern_token *t) {
    if (!t) return;
    if (t->unify) blk_index(bt, t->unify);
    for (size_t i = 0; i < t->n_exceptions; i++)
        collect_blocks_token(bt, t->exceptions[i].tok);
    for (size_t i = 0; i < t->n_and_group; i++)
        collect_blocks_token(bt, t->and_group[i]);
}

static void write_unify_blocks(pk_writer *w, const blk_table *bt) {
    pw_u32(w, (uint32_t)bt->n);
    for (size_t i = 0; i < bt->n; i++) {
        const ll_unify_block *b = bt->items[i];
        pw_u32(w, (uint32_t)b->n_features);
        for (size_t k = 0; k < b->n_features; k++) pw_str(w, b->features[k]);
        pw_i32(w, b->negated);
    }
}

static int read_unify_blocks(pk_reader *r, ll_unify_block ***out, size_t *out_n) {
    uint32_t n = 0;
    if (pr_u32(r, &n) != 0) return -1;
    if (n > 1000000u) return pr_fail(r, "too many unify blocks");
    ll_unify_block **blocks = NULL;
    if (n > 0) {
        blocks = (ll_unify_block **)ll_arena_alloc(r->ctx->arena, n * sizeof(ll_unify_block *));
        if (!blocks) return pr_fail(r, "out of memory");
    }
    for (uint32_t i = 0; i < n; i++) {
        ll_unify_block *b = (ll_unify_block *)ll_arena_calloc(r->ctx->arena, sizeof(ll_unify_block));
        if (!b) return pr_fail(r, "out of memory");
        uint32_t nf = 0;
        if (pr_u32(r, &nf) != 0) return -1;
        if (nf > 100000u) return pr_fail(r, "too many unify features");
        if (nf > 0) {
            b->features = (char **)ll_arena_alloc(r->ctx->arena, nf * sizeof(char *));
            if (!b->features) return pr_fail(r, "out of memory");
            for (uint32_t k = 0; k < nf; k++) {
                b->features[k] = pr_str(r);
                if (r->failed) return -1;
            }
        }
        b->n_features = nf;
        if (pr_i32(r, &b->negated) != 0) return -1;
        blocks[i] = b;
    }
    *out = blocks;
    *out_n = n;
    return 0;
}

static void write_pattern_token(pk_writer *w, const ll_pattern_token *t, const blk_table *bt);

static void write_pattern_token(pk_writer *w, const ll_pattern_token *t, const blk_table *bt) {
    pw_str(w, t->text);
    pw_str(w, t->chunk_tag);
    pw_i32(w, t->is_regexp);
    pw_i32(w, t->inflected);
    pw_i32(w, t->case_sensitive);
    pw_i32(w, t->negation);
    pw_i32(w, t->skip);
    pw_i32(w, t->min_occ);
    pw_i32(w, t->max_occ);
    pw_i32(w, t->whitespace_before);
    pw_i32(w, t->chunk_regexp);
    pw_i32(w, t->chunk_negation);
    pw_i32(w, t->unify_neutral);
    pw_i32(w, t->ref_no);
    pw_i32(w, t->copies_ahead);
    pw_i32(w, t->inside_marker);
    pw_i32(w, t->require_non_empty);
    pw_u8(w, t->pos ? 1 : 0);
    if (t->pos) {
        pw_str(w, t->pos->tag);
        pw_i32(w, t->pos->is_regexp);
        pw_i32(w, t->pos->negation);
        pw_i32(w, t->pos->unknown);
    }
    pw_u32(w, (uint32_t)t->n_exceptions);
    for (size_t i = 0; i < t->n_exceptions; i++) {
        pw_i32(w, t->exceptions[i].scope_next);
        pw_i32(w, t->exceptions[i].scope_prev);
        write_pattern_token(w, t->exceptions[i].tok, bt);
    }
    pw_u32(w, (uint32_t)t->n_and_group);
    for (size_t i = 0; i < t->n_and_group; i++)
        write_pattern_token(w, t->and_group[i], bt);
    int bid = -1;
    if (t->unify) {
        for (size_t i = 0; bt && i < bt->n; i++)
            if (bt->items[i] == t->unify) { bid = (int)i; break; }
    }
    pw_i32(w, bid);
    pw_u8(w, t->ref_match ? 1 : 0);
    if (t->ref_match) write_match_ref(w, t->ref_match);
}

static void write_pattern(pk_writer *w, const ll_pattern *p) {
    pw_i32(w, p->case_sensitive);
    blk_table bt = {0};
    for (size_t i = 0; i < p->n_tokens; i++) collect_blocks_token(&bt, p->tokens[i]);
    write_unify_blocks(w, &bt);
    pw_u32(w, (uint32_t)p->n_tokens);
    for (size_t i = 0; i < p->n_tokens; i++) write_pattern_token(w, p->tokens[i], &bt);
    free(bt.items);
}

static int read_pattern_token(pk_reader *r, ll_unify_block **blocks, size_t n_blocks,
                              ll_pattern_token **out) {
    ll_pattern_token *t = (ll_pattern_token *)ll_arena_calloc(r->ctx->arena, sizeof(ll_pattern_token));
    if (!t) return pr_fail(r, "out of memory");
    t->text = pr_str(r);
    t->chunk_tag = pr_str(r);
    if (pr_i32(r, &t->is_regexp) != 0) return -1;
    if (pr_i32(r, &t->inflected) != 0) return -1;
    if (pr_i32(r, &t->case_sensitive) != 0) return -1;
    if (pr_i32(r, &t->negation) != 0) return -1;
    if (pr_i32(r, &t->skip) != 0) return -1;
    if (pr_i32(r, &t->min_occ) != 0) return -1;
    if (pr_i32(r, &t->max_occ) != 0) return -1;
    if (pr_i32(r, &t->whitespace_before) != 0) return -1;
    if (pr_i32(r, &t->chunk_regexp) != 0) return -1;
    if (pr_i32(r, &t->chunk_negation) != 0) return -1;
    if (pr_i32(r, &t->unify_neutral) != 0) return -1;
    if (pr_i32(r, &t->ref_no) != 0) return -1;
    if (pr_i32(r, &t->copies_ahead) != 0) return -1;
    if (pr_i32(r, &t->inside_marker) != 0) return -1;
    if (pr_i32(r, &t->require_non_empty) != 0) return -1;
    uint8_t has_pos = 0;
    if (pr_u8(r, &has_pos) != 0) return -1;
    if (has_pos) {
        ll_pos_token *p = (ll_pos_token *)ll_arena_calloc(r->ctx->arena, sizeof(ll_pos_token));
        if (!p) return pr_fail(r, "out of memory");
        p->tag = pr_str(r);
        if (pr_i32(r, &p->is_regexp) != 0) return -1;
        if (pr_i32(r, &p->negation) != 0) return -1;
        if (pr_i32(r, &p->unknown) != 0) return -1;
        if (p->is_regexp && p->tag && *p->tag) {
            if (pk_compile(r, p->tag, 0, 1, &p->re) != 0) return -1;
        }
        t->pos = p;
    }
    uint32_t nex = 0;
    if (pr_u32(r, &nex) != 0) return -1;
    if (nex > 100000u) return pr_fail(r, "too many exceptions");
    if (nex > 0) {
        t->exceptions = (ll_exception *)ll_arena_calloc(r->ctx->arena, nex * sizeof(ll_exception));
        if (!t->exceptions) return pr_fail(r, "out of memory");
        for (uint32_t i = 0; i < nex; i++) {
            if (pr_i32(r, &t->exceptions[i].scope_next) != 0) return -1;
            if (pr_i32(r, &t->exceptions[i].scope_prev) != 0) return -1;
            if (read_pattern_token(r, blocks, n_blocks, &t->exceptions[i].tok) != 0) return -1;
        }
        t->n_exceptions = nex;
    }
    uint32_t nag = 0;
    if (pr_u32(r, &nag) != 0) return -1;
    if (nag > 100000u) return pr_fail(r, "too many AND tokens");
    if (nag > 0) {
        t->and_group = (ll_pattern_token **)ll_arena_alloc(r->ctx->arena, nag * sizeof(ll_pattern_token *));
        if (!t->and_group) return pr_fail(r, "out of memory");
        for (uint32_t i = 0; i < nag; i++) {
            if (read_pattern_token(r, blocks, n_blocks, &t->and_group[i]) != 0) return -1;
        }
        t->n_and_group = nag;
    }
    int bid = -1;
    if (pr_i32(r, &bid) != 0) return -1;
    if (bid >= 0) {
        if ((size_t)bid >= n_blocks) return pr_fail(r, "invalid unify block id");
        t->unify = blocks[bid];
    }
    uint8_t has_ref = 0;
    if (pr_u8(r, &has_ref) != 0) return -1;
    if (has_ref) {
        if (read_match_ref(r, &t->ref_match) != 0) return -1;
    }
    if (r->failed) return -1;
    if (t->is_regexp && t->text && *t->text && !strchr(t->text, '\x01')) {
        if (pk_compile(r, t->text, !t->case_sensitive, 1, &t->text_re) != 0) return -1;
    }
    if (t->chunk_regexp && t->chunk_tag && *t->chunk_tag) {
        ll_regex *cre = NULL;
        if (ll_regex_compile(r->ctx->regex_pool, t->chunk_tag, 0, 1, &cre,
                             r->ctx->err, r->ctx->errsz) == 0)
            t->chunk_re = cre;
    }
    *out = t;
    return 0;
}

static int read_pattern(pk_reader *r, ll_pattern **out) {
    ll_pattern *p = (ll_pattern *)ll_arena_calloc(r->ctx->arena, sizeof(ll_pattern));
    if (!p) return pr_fail(r, "out of memory");
    if (pr_i32(r, &p->case_sensitive) != 0) return -1;
    ll_unify_block **blocks = NULL;
    size_t n_blocks = 0;
    if (read_unify_blocks(r, &blocks, &n_blocks) != 0) return -1;
    uint32_t nt = 0;
    if (pr_u32(r, &nt) != 0) return -1;
    if (nt > 1000000u) return pr_fail(r, "pattern too large");
    if (nt > 0) {
        p->tokens = (ll_pattern_token **)ll_arena_alloc(r->ctx->arena, nt * sizeof(ll_pattern_token *));
        if (!p->tokens) return pr_fail(r, "out of memory");
        for (uint32_t i = 0; i < nt; i++) {
            if (read_pattern_token(r, blocks, n_blocks, &p->tokens[i]) != 0) return -1;
        }
        p->n_tokens = nt;
    }
    *out = p;
    return 0;
}

static int write_pattern_ref(pk_writer *w, const ll_pattern *p) {
    if (!p) return -1;
    for (size_t i = 0; i < w->n_pats; i++) {
        if (w->pats[i] == p) {
            pw_u8(w, 1);
            pw_u32(w, (uint32_t)i);
            return 0;
        }
    }
    if (w->n_pats == w->cap_pats) {
        size_t nc = w->cap_pats ? w->cap_pats * 2 : 64;
        const ll_pattern **ni = (const ll_pattern **)realloc(w->pats, nc * sizeof(*ni));
        if (!ni) { w->failed = 1; return -1; }
        w->pats = ni;
        w->cap_pats = nc;
    }
    uint32_t id = (uint32_t)w->n_pats;
    w->pats[w->n_pats++] = p;
    pw_u8(w, 0);
    pw_u32(w, id);
    write_pattern(w, p);
    return 0;
}

static void write_pattern_array(pk_writer *w, ll_pattern *const *arr, size_t n) {
    pw_u32(w, (uint32_t)n);
    for (size_t i = 0; i < n; i++) write_pattern_ref(w, arr[i]);
}

static int read_pattern_array(pk_reader *r, ll_pattern ***out, size_t *out_n) {
    uint32_t n = 0;
    if (pr_u32(r, &n) != 0) return -1;
    if (n > 1000000u) return pr_fail(r, "too many patterns");
    ll_pattern **arr = NULL;
    if (n > 0) {
        arr = (ll_pattern **)ll_arena_alloc(r->ctx->arena, n * sizeof(ll_pattern *));
        if (!arr) return pr_fail(r, "out of memory");
        for (uint32_t i = 0; i < n; i++) {
            uint8_t is_ref = 0;
            uint32_t id = 0;
            if (pr_u8(r, &is_ref) != 0 || pr_u32(r, &id) != 0) return -1;
            if (is_ref == 1) {
                if (id >= r->n_pats) return pr_fail(r, "invalid pattern id");
                arr[i] = r->pats[id];
            } else if (is_ref == 0) {
                if (id != r->n_pats) return pr_fail(r, "pattern id mismatch");
                if (r->n_pats == r->cap_pats) {
                    size_t nc = r->cap_pats ? r->cap_pats * 2 : 64;
                    ll_pattern **ni = (ll_pattern **)realloc(r->pats, nc * sizeof(*ni));
                    if (!ni) return pr_fail(r, "out of memory");
                    r->pats = ni;
                    r->cap_pats = nc;
                }
                ll_pattern *p = NULL;
                if (read_pattern(r, &p) != 0) return -1;
                r->pats[r->n_pats++] = p;
                arr[i] = p;
            } else {
                return pr_fail(r, "invalid pattern tag");
            }
        }
    }
    *out = arr;
    *out_n = n;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Unification config                                                 */
/* ------------------------------------------------------------------ */

static void write_unifier(pk_writer *w, const ll_unifier_config *u) {
    pw_u32(w, (uint32_t)u->n_features);
    for (size_t i = 0; i < u->n_features; i++) {
        const ll_feature_def *fd = &u->features[i];
        pw_str(w, fd->name);
        pw_u32(w, (uint32_t)fd->n_eqs);
        for (size_t k = 0; k < fd->n_eqs; k++) {
            pw_str(w, fd->eqs[k].type);
            blk_table bt = {0};
            collect_blocks_token(&bt, fd->eqs[k].tok);
            write_unify_blocks(w, &bt);
            write_pattern_token(w, fd->eqs[k].tok, &bt);
            free(bt.items);
        }
    }
}

static int read_unifier(pk_reader *r, ll_unifier_config *u) {
    memset(u, 0, sizeof(*u));
    uint32_t nf = 0;
    if (pr_u32(r, &nf) != 0) return -1;
    if (nf > 100000u) return pr_fail(r, "too many unifier features");
    if (nf > 0) {
        u->features = (ll_feature_def *)ll_arena_calloc(r->ctx->arena, nf * sizeof(ll_feature_def));
        if (!u->features) return pr_fail(r, "out of memory");
        for (uint32_t i = 0; i < nf; i++) {
            ll_feature_def *fd = &u->features[i];
            fd->name = pr_str(r);
            uint32_t ne = 0;
            if (pr_u32(r, &ne) != 0) return -1;
            if (ne > 1000000u) return pr_fail(r, "too many equivalences");
            if (ne > 0) {
                fd->eqs = (ll_equivalence *)ll_arena_calloc(r->ctx->arena, ne * sizeof(ll_equivalence));
                if (!fd->eqs) return pr_fail(r, "out of memory");
                for (uint32_t k = 0; k < ne; k++) {
                    fd->eqs[k].type = pr_str(r);
                    ll_unify_block **blocks = NULL;
                    size_t n_blocks = 0;
                    if (read_unify_blocks(r, &blocks, &n_blocks) != 0) return -1;
                    if (read_pattern_token(r, blocks, n_blocks, &fd->eqs[k].tok) != 0) return -1;
                }
                fd->n_eqs = ne;
                fd->cap_eqs = ne;
            }
        }
        u->n_features = nf;
        u->cap_features = nf;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Grammar rules                                                      */
/* ------------------------------------------------------------------ */

static void write_rule(pk_writer *w, const ll_rule *r) {
    pw_str(w, r->id);
    pw_str(w, r->full_id);
    pw_str(w, r->name);
    pw_str(w, r->category_id);
    pw_str(w, r->category_name);
    pw_str(w, r->type);
    pw_str(w, r->url);
    pw_str(w, r->filter_class);
    pw_str(w, r->filter_args);
    pw_str(w, r->unsupported);
    pw_str(w, r->regexp_pattern);
    pw_i32(w, r->sub_id);
    pw_i32(w, r->default_off);
    pw_i32(w, (r->picky ? 1 : 0) | (r->goal_specific ? 2 : 0));
    pw_i32(w, r->priority);
    pw_i32(w, r->min_prev_matches);
    pw_i32(w, r->distance_tokens);
    pw_i32(w, r->has_filter);
    pw_i32(w, r->filter_supported);
    pw_i32(w, r->suppress_misspelled);
    pw_i32(w, r->has_unify);
    pw_i32(w, r->adjust_suggest_case);
    pw_i32(w, r->is_regexp_rule);
    pw_i32(w, r->raw_pos);
    pw_i32(w, r->regexp_mark);
    pw_i32(w, r->regexp_case_sensitive);
    write_pattern_array(w, r->patterns, r->n_patterns);
    write_pattern_array(w, r->anti_patterns, r->n_anti);
    write_template(w, &r->message);
    write_template(w, &r->short_msg);
    pw_u32(w, (uint32_t)r->n_suggests);
    for (size_t i = 0; i < r->n_suggests; i++) write_template(w, &r->suggests[i]);
    pw_u32(w, (uint32_t)r->n_examples);
    for (size_t i = 0; i < r->n_examples; i++) {
        pw_str(w, r->examples[i].raw);
        pw_str(w, r->examples[i].correction);
        pw_i32(w, r->examples[i].has_correction);
        pw_str(w, r->examples[i].type);
    }
}

static int read_rule(pk_reader *r, ll_rule *rule) {
    memset(rule, 0, sizeof(*rule));
    rule->adjust_suggest_case = 1;
    rule->id = pr_str(r);
    rule->full_id = pr_str(r);
    rule->name = pr_str(r);
    rule->category_id = pr_str(r);
    rule->category_name = pr_str(r);
    rule->type = pr_str(r);
    rule->url = pr_str(r);
    rule->filter_class = pr_str(r);
    rule->filter_args = pr_str(r);
    rule->unsupported = pr_str(r);
    rule->regexp_pattern = pr_str(r);
    if (pr_i32(r, &rule->sub_id) != 0) return -1;
    if (pr_i32(r, &rule->default_off) != 0) return -1;
    if (pr_i32(r, &rule->picky) != 0) return -1;
    rule->goal_specific = (rule->picky & 2) != 0;
    rule->picky &= 1;
    if (pr_i32(r, &rule->priority) != 0) return -1;
    if (pr_i32(r, &rule->min_prev_matches) != 0) return -1;
    if (pr_i32(r, &rule->distance_tokens) != 0) return -1;
    if (pr_i32(r, &rule->has_filter) != 0) return -1;
    if (pr_i32(r, &rule->filter_supported) != 0) return -1;
    if (pr_i32(r, &rule->suppress_misspelled) != 0) return -1;
    if (pr_i32(r, &rule->has_unify) != 0) return -1;
    if (pr_i32(r, &rule->adjust_suggest_case) != 0) return -1;
    if (pr_i32(r, &rule->is_regexp_rule) != 0) return -1;
    if (pr_i32(r, &rule->raw_pos) != 0) return -1;
    if (pr_i32(r, &rule->regexp_mark) != 0) return -1;
    if (pr_i32(r, &rule->regexp_case_sensitive) != 0) return -1;
    if (read_pattern_array(r, &rule->patterns, &rule->n_patterns) != 0) return -1;
    if (read_pattern_array(r, &rule->anti_patterns, &rule->n_anti) != 0) return -1;
    if (read_template(r, &rule->message) != 0) return -1;
    if (read_template(r, &rule->short_msg) != 0) return -1;
    uint32_t ns = 0;
    if (pr_u32(r, &ns) != 0) return -1;
    if (ns > 100000u) return pr_fail(r, "too many suggestion templates");
    if (ns > 0) {
        rule->suggests = (ll_template *)ll_arena_calloc(r->ctx->arena, ns * sizeof(ll_template));
        if (!rule->suggests) return pr_fail(r, "out of memory");
        for (uint32_t i = 0; i < ns; i++) {
            if (read_template(r, &rule->suggests[i]) != 0) return -1;
        }
        rule->n_suggests = ns;
    }
    uint32_t nex = 0;
    if (pr_u32(r, &nex) != 0) return -1;
    if (nex > 1000000u) return pr_fail(r, "too many examples");
    if (nex > 0) {
        rule->examples = (ll_example *)ll_arena_calloc(r->ctx->arena, nex * sizeof(ll_example));
        if (!rule->examples) return pr_fail(r, "out of memory");
        for (uint32_t i = 0; i < nex; i++) {
            rule->examples[i].raw = pr_str(r);
            rule->examples[i].correction = pr_str(r);
            if (pr_i32(r, &rule->examples[i].has_correction) != 0) return -1;
            rule->examples[i].type = pr_str(r);
        }
        rule->n_examples = nex;
    }
    if (r->failed) return -1;
    if (rule->is_regexp_rule && rule->regexp_pattern && *rule->regexp_pattern &&
        !(rule->unsupported && *rule->unsupported)) {
        if (ll_regex_compile_flags(r->ctx->regex_pool, rule->regexp_pattern,
                                   !rule->regexp_case_sensitive, 0, LL_REGEX_SPLIT, &rule->regexp_re,
                                   r->ctx->err, r->ctx->errsz) != 0)
            return pr_fail(r, r->ctx->err[0] ? r->ctx->err : "regex compile error");
    }
    return 0;
}

static void write_grammar_payload(pk_writer *w, const ll_grammar *g) {
    pw_i32(w, g->has_raw_pos);
    write_unifier(w, &g->unifier);
    pw_u32(w, (uint32_t)g->n_categories);
    for (size_t i = 0; i < g->n_categories; i++) {
        const ll_grammar_category *c = &g->categories[i];
        pw_str(w, c->id);
        pw_str(w, c->name);
        pw_i32(w, c->default_off);
        pw_i32(w, c->picky);
        pw_i32(w, c->priority);
        pw_str(w, c->type);
    }
    pw_u32(w, (uint32_t)g->n_rules);
    for (size_t i = 0; i < g->n_rules; i++) write_rule(w, &g->rules[i]);
}

static int read_grammar_payload(pk_reader *r, ll_grammar *g) {
    memset(g, 0, sizeof(*g));
    if (pr_i32(r, &g->has_raw_pos) != 0) return -1;
    if (read_unifier(r, &g->unifier) != 0) return -1;
    uint32_t nc = 0;
    if (pr_u32(r, &nc) != 0) return -1;
    if (nc > 100000u) return pr_fail(r, "too many categories");
    if (nc > 0) {
        g->categories = (ll_grammar_category *)ll_arena_calloc(r->ctx->arena, nc * sizeof(ll_grammar_category));
        if (!g->categories) return pr_fail(r, "out of memory");
        for (uint32_t i = 0; i < nc; i++) {
            g->categories[i].id = pr_str(r);
            g->categories[i].name = pr_str(r);
            if (pr_i32(r, &g->categories[i].default_off) != 0) return -1;
            if (pr_i32(r, &g->categories[i].picky) != 0) return -1;
            if (pr_i32(r, &g->categories[i].priority) != 0) return -1;
            g->categories[i].type = pr_str(r);
        }
        g->n_categories = nc;
    }
    uint32_t nr = 0;
    if (pr_u32(r, &nr) != 0) return -1;
    if (nr > 10000000u) return pr_fail(r, "too many rules");
    if (nr > 0) {
        g->rules = (ll_rule *)calloc(nr, sizeof(ll_rule));
        if (!g->rules) return pr_fail(r, "out of memory");
        g->cap_rules = nr;
        for (uint32_t i = 0; i < nr; i++) {
            if (read_rule(r, &g->rules[i]) != 0) {
                g->n_rules = i;
                return -1;
            }
            g->n_rules = i + 1;
        }
    }
    return 0;
}

int ll_pack_write_grammar(const char *path, const ll_grammar *g, char *err, size_t errsz) {
    if (!path || !g) {
        ll_set_error(err, errsz, "invalid argument");
        return -1;
    }
    pk_strtab st;
    pk_strtab_init(&st);
    pk_writer w = {0};
    w.tab = &st;
    write_grammar_payload(&w, g);
    int rc = pack_write_interned(path, LL_PACK_KIND_GRAMMAR, &w, &st, err, errsz);
    free(w.pats);
    free(w.data);
    pk_strtab_free(&st);
    return rc;
}

int ll_pack_load_grammar(const char *path, ll_grammar *g, ll_parse_ctx *ctx) {
    unsigned char *buf = NULL;
    const unsigned char *payload = NULL;
    uint32_t plen = 0;
    if (pack_read_file(path, LL_PACK_KIND_GRAMMAR, NULL, &buf, &payload, &plen,
                       ctx->err, ctx->errsz) != 0)
        return -1;
    pk_reader r = {.data = payload, .len = plen, .pos = 0, .ctx = ctx, .failed = 0};
    int rc = pr_read_strtab(&r);
    if (rc == 0) rc = read_grammar_payload(&r, g);
    if (rc == 0 && r.pos != r.len) {
        pr_fail(&r, "trailing data");
        rc = -1;
    }
    free(r.pats);
    if (rc != 0) {
        if (g->rules) {
            g->n_rules = 0;
            ll_grammar_free(g);
        }
        free(buf);
        return -1;
    }
    free(buf);
    return 0;
}

static ll_grammar_category *pack_find_category(ll_grammar *g, const char *id) {
    if (!g || !id) return NULL;
    for (size_t i = 0; i < g->n_categories; i++) {
        if (g->categories[i].id && strcmp(g->categories[i].id, id) == 0)
            return &g->categories[i];
    }
    return NULL;
}

int ll_grammar_load_extra_pack(ll_grammar *g, ll_parse_ctx *ctx, const char *path) {
    if (!g || !ctx || !path) {
        if (ctx) ll_set_error(ctx->err, ctx->errsz, "invalid argument");
        return -1;
    }
    ll_grammar tmp;
    memset(&tmp, 0, sizeof(tmp));
    if (ll_pack_load_grammar(path, &tmp, ctx) != 0) return -1;
    /* Merge categories by id; extra files often repeat main categories. */
    for (size_t i = 0; i < tmp.n_categories; i++) {
        ll_grammar_category *c = &tmp.categories[i];
        if (c->id && pack_find_category(g, c->id)) continue;
        g->categories = (ll_grammar_category *)ll_arena_grow(
            ctx->arena, g->categories, g->n_categories * sizeof(ll_grammar_category),
            (g->n_categories + 1) * sizeof(ll_grammar_category));
        if (!g->categories) {
            free(tmp.rules);
            ll_set_error(ctx->err, ctx->errsz, "out of memory");
            return -1;
        }
        g->categories[g->n_categories++] = *c;
    }
    if (tmp.n_rules > 0) {
        size_t total = g->n_rules + tmp.n_rules;
        ll_rule *nr = (ll_rule *)realloc(g->rules, total * sizeof(ll_rule));
        if (!nr) {
            free(tmp.rules);
            ll_set_error(ctx->err, ctx->errsz, "out of memory");
            return -1;
        }
        g->rules = nr;
        g->cap_rules = total;
        for (size_t i = 0; i < tmp.n_rules; i++)
            g->rules[g->n_rules++] = tmp.rules[i];
    }
    if (tmp.has_raw_pos) g->has_raw_pos = 1;
    free(tmp.rules);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Disambiguation rules                                               */
/* ------------------------------------------------------------------ */

static void write_disambig_rule(pk_writer *w, const ll_disambig_rule *r) {
    pw_str(w, r->id);
    pw_str(w, r->name);
    pw_str(w, r->postag);
    pw_str(w, r->filter_class);
    pw_str(w, r->filter_args);
    pw_str(w, r->unsupported);
    pw_i32(w, (int)r->action);
    write_pattern_array(w, r->patterns, r->n_patterns);
    write_pattern_array(w, r->anti_patterns, r->n_anti);
    pw_u32(w, (uint32_t)r->n_wds);
    for (size_t i = 0; i < r->n_wds; i++) {
        pw_str(w, r->wds[i].pos);
        pw_str(w, r->wds[i].lemma);
    }
}

static int read_disambig_rule(pk_reader *r, ll_disambig_rule *rule) {
    memset(rule, 0, sizeof(*rule));
    rule->id = pr_str(r);
    rule->name = pr_str(r);
    rule->postag = pr_str(r);
    rule->filter_class = pr_str(r);
    rule->filter_args = pr_str(r);
    rule->unsupported = pr_str(r);
    int action = 0;
    if (pr_i32(r, &action) != 0) return -1;
    rule->action = (ll_disambig_action)action;
    if (read_pattern_array(r, &rule->patterns, &rule->n_patterns) != 0) return -1;
    if (read_pattern_array(r, &rule->anti_patterns, &rule->n_anti) != 0) return -1;
    uint32_t nw = 0;
    if (pr_u32(r, &nw) != 0) return -1;
    if (nw > 100000u) return pr_fail(r, "too many wd entries");
    if (nw > 0) {
        rule->wds = (ll_wd *)ll_arena_calloc(r->ctx->arena, nw * sizeof(ll_wd));
        if (!rule->wds) return pr_fail(r, "out of memory");
        for (uint32_t i = 0; i < nw; i++) {
            rule->wds[i].pos = pr_str(r);
            rule->wds[i].lemma = pr_str(r);
        }
        rule->n_wds = nw;
    }
    if (r->failed) return -1;
    if (rule->postag && *rule->postag && !(rule->unsupported && *rule->unsupported)) {
        if (pk_compile(r, rule->postag, 0, 1, &rule->postag_re) != 0) return -1;
    }
    return 0;
}

static void write_disambig_payload(pk_writer *w, const ll_disambiguator *d) {
    pw_u32(w, (uint32_t)d->n_rules);
    for (size_t i = 0; i < d->n_rules; i++) write_disambig_rule(w, &d->rules[i]);
    write_unifier(w, &d->unifier);
}

static int read_disambig_payload(pk_reader *r, ll_disambiguator *d) {
    memset(d, 0, sizeof(*d));
    d->max_multi_len = 20;
    ll_strmap_init(&d->multiwords);
    ll_strmap_init(&d->global_no_space);
    ll_strmap_init(&d->global_space);
    uint32_t nr = 0;
    if (pr_u32(r, &nr) != 0) return -1;
    if (nr > 10000000u) return pr_fail(r, "too many disambiguation rules");
    if (nr > 0) {
        d->rules = (ll_disambig_rule *)calloc(nr, sizeof(ll_disambig_rule));
        if (!d->rules) return pr_fail(r, "out of memory");
        d->cap_rules = nr;
        for (uint32_t i = 0; i < nr; i++) {
            if (read_disambig_rule(r, &d->rules[i]) != 0) {
                d->n_rules = i;
                return -1;
            }
            d->n_rules = i + 1;
        }
    }
    if (read_unifier(r, &d->unifier) != 0) return -1;
    return 0;
}

int ll_pack_write_disambiguator(const char *path, const ll_disambiguator *d,
                                char *err, size_t errsz) {
    if (!path || !d) {
        ll_set_error(err, errsz, "invalid argument");
        return -1;
    }
    pk_strtab st;
    pk_strtab_init(&st);
    pk_writer w = {0};
    w.tab = &st;
    write_disambig_payload(&w, d);
    int rc = pack_write_interned(path, LL_PACK_KIND_DISAMBIG, &w, &st, err, errsz);
    free(w.pats);
    free(w.data);
    pk_strtab_free(&st);
    return rc;
}

int ll_pack_load_disambiguator(const char *path, ll_disambiguator *d, ll_parse_ctx *ctx) {
    unsigned char *buf = NULL;
    const unsigned char *payload = NULL;
    uint32_t plen = 0;
    if (pack_read_file(path, LL_PACK_KIND_DISAMBIG, NULL, &buf, &payload, &plen,
                       ctx->err, ctx->errsz) != 0)
        return -1;
    pk_reader r = {.data = payload, .len = plen, .pos = 0, .ctx = ctx, .failed = 0};
    int rc = pr_read_strtab(&r);
    if (rc == 0) rc = read_disambig_payload(&r, d);
    if (rc == 0 && r.pos != r.len) {
        pr_fail(&r, "trailing data");
        rc = -1;
    }
    free(r.pats);
    if (rc != 0) {
        ll_disambiguator_free(d);
        free(buf);
        return -1;
    }
    free(buf);
    return 0;
}
