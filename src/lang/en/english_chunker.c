#include "core/internal.h"
#include "core/minixml.h"
#include "core/utf8.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <utf8proc.h>

/* Native port of the OpenNLP 1.5 models used by LanguageTool's
 * EnglishChunker (tokenizer, POS tagger and chunker MaxEnt models) plus
 * EnglishChunkFilter. */

/* ------------------------------------------------------------------ */
/* MaxEnt GIS model                                                    */
/* ------------------------------------------------------------------ */

typedef struct {
    const char *ptr;
    uint16_t len;
} str_ref;

typedef struct {
    int n_outcomes;
    int *outcomes;
    double *params;
} me_context;

typedef struct {
    char *buf;
    size_t buf_len;
    int n_outcomes;
    char **outcome_names;
    int n_preds;
    str_ref *preds;
    me_context *contexts;
    int32_t *hash;
    size_t hash_mask;
    double init_log;
} maxent_model;

static uint16_t rd_u16(const unsigned char *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static int32_t rd_i32(const unsigned char *p) {
    uint32_t v = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
    return (int32_t)v;
}

static double rd_f64(const unsigned char *p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v = (v << 8) | p[i];
    double d;
    memcpy(&d, &v, sizeof(d));
    return d;
}

static int rd_utf(const unsigned char **p, const unsigned char *end, str_ref *out) {
    if (*p + 2 > end) return -1;
    uint16_t len = rd_u16(*p);
    *p += 2;
    if (*p + len > end) return -1;
    out->ptr = (const char *)*p;
    out->len = len;
    *p += len;
    return 0;
}

static inline uint64_t me_hash_bytes(const char *s, size_t len) {
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < len; i++) {
        h ^= (uint64_t)(unsigned char)s[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static int me_lookup_hash(const maxent_model *m, const char *s, size_t len, uint64_t h) {
    if (!m->hash || m->hash_mask == 0) return -1;
    size_t idx = (size_t)h & m->hash_mask;
    for (;;) {
        int32_t v = m->hash[idx];
        if (v < 0) return -1;
        if (m->preds[v].len == len && memcmp(m->preds[v].ptr, s, len) == 0) return v;
        idx = (idx + 1) & m->hash_mask;
    }
}

static void maxent_free(maxent_model *m) {
    if (!m) return;
    if (m->contexts) {
        for (int i = 0; i < m->n_preds; i++) {
            free(m->contexts[i].outcomes);
            free(m->contexts[i].params);
        }
        free(m->contexts);
    }
    if (m->outcome_names) {
        for (int i = 0; i < m->n_outcomes; i++) free(m->outcome_names[i]);
        free(m->outcome_names);
    }
    free(m->preds);
    free(m->hash);
    free(m->buf);
    memset(m, 0, sizeof(*m));
}

static int maxent_load(const char *path, maxent_model *m, char *err, size_t errsz) {
    memset(m, 0, sizeof(*m));
    char *buf = NULL;
    size_t len = 0;
    if (ll_read_file(path, &buf, &len, err, errsz) != 0) return -1;
    m->buf = buf;
    m->buf_len = len;
    const unsigned char *p = (const unsigned char *)buf;
    const unsigned char *end = p + len;
    str_ref type;
    if (rd_utf(&p, end, &type) != 0 || type.len != 3 || memcmp(type.ptr, "GIS", 3) != 0) {
        ll_set_error(err, errsz, "unsupported maxent model format in %s", path);
        maxent_free(m);
        return -1;
    }
    if (p + 4 + 8 > end) goto truncated;
    p += 4; /* correction constant */
    p += 8; /* correction parameter */
    if (p + 4 > end) goto truncated;
    m->n_outcomes = rd_i32(p);
    p += 4;
    if (m->n_outcomes <= 0 || m->n_outcomes > 1000) {
        ll_set_error(err, errsz, "invalid outcome count in %s", path);
        maxent_free(m);
        return -1;
    }
    m->init_log = log(1.0 / (double)m->n_outcomes);
    m->outcome_names = (char **)calloc((size_t)m->n_outcomes, sizeof(char *));
    if (!m->outcome_names) goto oom;
    for (int i = 0; i < m->n_outcomes; i++) {
        str_ref s;
        if (rd_utf(&p, end, &s) != 0) goto truncated;
        m->outcome_names[i] = strndup(s.ptr, s.len);
        if (!m->outcome_names[i]) goto oom;
    }
    if (p + 4 > end) goto truncated;
    int n_octypes = rd_i32(p);
    p += 4;
    if (n_octypes < 0 || n_octypes > 100000) {
        ll_set_error(err, errsz, "invalid outcome pattern count in %s", path);
        maxent_free(m);
        return -1;
    }
    typedef struct {
        int count;
        int n_out;
        int *outs;
    } octype;
    octype *types = (octype *)calloc((size_t)(n_octypes > 0 ? n_octypes : 1), sizeof(octype));
    if (!types) goto oom;
    for (int i = 0; i < n_octypes; i++) {
        str_ref s;
        if (rd_utf(&p, end, &s) != 0) {
            free(types);
            goto truncated;
        }
        char *tmp = strndup(s.ptr, s.len);
        if (!tmp) {
            free(types);
            goto oom;
        }
        int vals[1024];
        int nv = 0;
        char *save = NULL;
        for (char *tok = strtok_r(tmp, " ", &save); tok && nv < 1024; tok = strtok_r(NULL, " ", &save))
            vals[nv++] = atoi(tok);
        free(tmp);
        if (nv < 2) {
            ll_set_error(err, errsz, "invalid outcome pattern in %s", path);
            free(types);
            maxent_free(m);
            return -1;
        }
        types[i].count = vals[0];
        types[i].n_out = nv - 1;
        types[i].outs = (int *)malloc((size_t)types[i].n_out * sizeof(int));
        if (!types[i].outs) {
            for (int k = 0; k < i; k++) free(types[k].outs);
            free(types);
            goto oom;
        }
        for (int k = 0; k < types[i].n_out; k++) types[i].outs[k] = vals[k + 1];
    }
    if (p + 4 > end) {
        for (int i = 0; i < n_octypes; i++) free(types[i].outs);
        free(types);
        goto truncated;
    }
    m->n_preds = rd_i32(p);
    p += 4;
    if (m->n_preds < 0 || m->n_preds > 5000000) {
        ll_set_error(err, errsz, "invalid predicate count in %s", path);
        for (int i = 0; i < n_octypes; i++) free(types[i].outs);
        free(types);
        maxent_free(m);
        return -1;
    }
    m->preds = (str_ref *)calloc((size_t)(m->n_preds > 0 ? m->n_preds : 1), sizeof(str_ref));
    if (!m->preds) {
        for (int i = 0; i < n_octypes; i++) free(types[i].outs);
        free(types);
        goto oom;
    }
    for (int i = 0; i < m->n_preds; i++) {
        if (rd_utf(&p, end, &m->preds[i]) != 0) {
            for (int k = 0; k < n_octypes; k++) free(types[k].outs);
            free(types);
            goto truncated;
        }
    }
    m->contexts = (me_context *)calloc((size_t)(m->n_preds > 0 ? m->n_preds : 1), sizeof(me_context));
    if (!m->contexts) {
        for (int i = 0; i < n_octypes; i++) free(types[i].outs);
        free(types);
        goto oom;
    }
    int pid = 0;
    for (int ti = 0; ti < n_octypes; ti++) {
        octype *t = &types[ti];
        for (int j = 0; j < t->count; j++) {
            if (pid >= m->n_preds) {
                ll_set_error(err, errsz, "too many contexts in %s", path);
                for (int k = 0; k < n_octypes; k++) free(types[k].outs);
                free(types);
                maxent_free(m);
                return -1;
            }
            me_context *c = &m->contexts[pid++];
            c->n_outcomes = t->n_out;
            c->outcomes = (int *)malloc((size_t)t->n_out * sizeof(int));
            c->params = (double *)malloc((size_t)t->n_out * sizeof(double));
            if (!c->outcomes || !c->params) {
                for (int k = 0; k < n_octypes; k++) free(types[k].outs);
                free(types);
                goto oom;
            }
            memcpy(c->outcomes, t->outs, (size_t)t->n_out * sizeof(int));
            for (int k = 0; k < t->n_out; k++) {
                if (p + 8 > end) {
                    for (int q = 0; q < n_octypes; q++) free(types[q].outs);
                    free(types);
                    goto truncated;
                }
                c->params[k] = rd_f64(p);
                p += 8;
            }
        }
    }
    for (int i = 0; i < n_octypes; i++) free(types[i].outs);
    free(types);
    if (pid != m->n_preds) {
        ll_set_error(err, errsz, "predicate count mismatch in %s", path);
        maxent_free(m);
        return -1;
    }
    size_t hcap = 16;
    while (hcap < (size_t)m->n_preds * 2) hcap <<= 1;
    m->hash = (int32_t *)malloc(hcap * sizeof(int32_t));
    if (!m->hash) goto oom;
    for (size_t i = 0; i < hcap; i++) m->hash[i] = -1;
    m->hash_mask = hcap - 1;
    for (int i = 0; i < m->n_preds; i++) {
        uint64_t h = me_hash_bytes(m->preds[i].ptr, m->preds[i].len);
        size_t idx = (size_t)h & m->hash_mask;
        while (m->hash[idx] >= 0) idx = (idx + 1) & m->hash_mask;
        m->hash[idx] = i;
    }
    return 0;
truncated:
    ll_set_error(err, errsz, "truncated maxent model %s", path);
    maxent_free(m);
    return -1;
oom:
    ll_set_error(err, errsz, "out of memory loading %s", path);
    maxent_free(m);
    return -1;
}

typedef struct {
    size_t *offs;
    uint32_t *lens;
    uint64_t *hashes;
    int n, cap;
    char *buf;
    size_t len, cap_buf;
} flist;

/* Evaluate model on context strings; writes normalized probabilities into out. */
static void maxent_eval(const maxent_model *m, const flist *fl, double *out) {
    int n = m->n_outcomes;
    double r = m->init_log;
    for (int i = 0; i < n; i++) out[i] = r;
    for (int ci = 0; ci < fl->n; ci++) {
        const char *s = fl->buf + fl->offs[ci];
        int pi = me_lookup_hash(m, s, fl->lens[ci], fl->hashes[ci]);
        if (pi < 0) continue;
        const me_context *c = &m->contexts[pi];
        for (int k = 0; k < c->n_outcomes; k++) out[c->outcomes[k]] += c->params[k];
    }
    double sum = 0.0;
    for (int i = 0; i < n; i++) {
        out[i] = exp(out[i]);
        sum += out[i];
    }
    if (sum > 0.0) {
        for (int i = 0; i < n; i++) out[i] /= sum;
    }
}

/* ------------------------------------------------------------------ */
/* Feature list builder                                               */
/* ------------------------------------------------------------------ */

static int fl_reserve(flist *f, size_t need) {
    if (f->len + need <= f->cap_buf) return 0;
    size_t nc = f->cap_buf ? f->cap_buf * 2 : 1024;
    while (nc < f->len + need) nc *= 2;
    char *nb = (char *)realloc(f->buf, nc);
    if (!nb) return -1;
    f->buf = nb;
    f->cap_buf = nc;
    return 0;
}

static int fl_reserve_items(flist *f) {
    if (f->n < f->cap) return 0;
    int nc = f->cap ? f->cap * 2 : 64;
    size_t *no = (size_t *)realloc(f->offs, (size_t)nc * sizeof(size_t));
    if (!no) return -1;
    f->offs = no;
    uint32_t *nl = (uint32_t *)realloc(f->lens, (size_t)nc * sizeof(uint32_t));
    if (!nl) return -1;
    f->lens = nl;
    uint64_t *nh = (uint64_t *)realloc(f->hashes, (size_t)nc * sizeof(uint64_t));
    if (!nh) return -1;
    f->hashes = nh;
    f->cap = nc;
    return 0;
}

static void fl_reset(flist *f) {
    f->n = 0;
    f->len = 0;
}

static void fl_commit(flist *f, size_t start, size_t len) {
    f->offs[f->n] = start;
    f->lens[f->n] = (uint32_t)len;
    f->hashes[f->n] = me_hash_bytes(f->buf + start, len);
    f->n++;
}

static void fl_commit_direct(flist *f) {
    int idx = f->n - 1;
    size_t start = f->offs[idx];
    size_t len = f->len > start ? f->len - start - 1 : 0;
    f->lens[idx] = (uint32_t)len;
    f->hashes[idx] = me_hash_bytes(f->buf + start, len);
}

static void fl_add_n(flist *f, const char *s, size_t n) {
    if (fl_reserve_items(f) != 0) return;
    if (fl_reserve(f, n + 1) != 0) return;
    size_t start = f->len;
    memcpy(f->buf + f->len, s, n);
    f->len += n;
    f->buf[f->len++] = '\0';
    fl_commit(f, start, n);
}

static void fl_add(flist *f, const char *s) {
    fl_add_n(f, s, strlen(s));
}

static void fl_add2(flist *f, const char *a, const char *b) {
    if (fl_reserve_items(f) != 0) return;
    size_t la = strlen(a), lb = strlen(b);
    if (fl_reserve(f, la + lb + 1) != 0) return;
    size_t start = f->len;
    memcpy(f->buf + f->len, a, la);
    f->len += la;
    memcpy(f->buf + f->len, b, lb);
    f->len += lb;
    f->buf[f->len++] = '\0';
    fl_commit(f, start, la + lb);
}

static void fl_add3(flist *f, const char *a, const char *b, const char *c) {
    if (fl_reserve_items(f) != 0) return;
    size_t la = strlen(a), lb = strlen(b), lc = strlen(c);
    if (fl_reserve(f, la + lb + lc + 1) != 0) return;
    size_t start = f->len;
    memcpy(f->buf + f->len, a, la); f->len += la;
    memcpy(f->buf + f->len, b, lb); f->len += lb;
    memcpy(f->buf + f->len, c, lc); f->len += lc;
    f->buf[f->len++] = '\0';
    fl_commit(f, start, la + lb + lc);
}

static void fl_add4(flist *f, const char *a, const char *b, const char *c, const char *d) {
    if (fl_reserve_items(f) != 0) return;
    size_t la = strlen(a), lb = strlen(b), lc = strlen(c), ld = strlen(d);
    if (fl_reserve(f, la + lb + lc + ld + 1) != 0) return;
    size_t start = f->len;
    memcpy(f->buf + f->len, a, la); f->len += la;
    memcpy(f->buf + f->len, b, lb); f->len += lb;
    memcpy(f->buf + f->len, c, lc); f->len += lc;
    memcpy(f->buf + f->len, d, ld); f->len += ld;
    f->buf[f->len++] = '\0';
    fl_commit(f, start, la + lb + lc + ld);
}

static void fl_free(flist *f) {
    free(f->offs);
    free(f->lens);
    free(f->hashes);
    free(f->buf);
    memset(f, 0, sizeof(*f));
}

/* ------------------------------------------------------------------ */
/* Token info and UTF-8 helpers                                       */
/* ------------------------------------------------------------------ */

typedef struct {
    char *text;
    int n_cps;
    uint32_t *cps;
    size_t *boff; /* n_cps + 1 entries */
} tok_info;

static void tok_info_free(tok_info *ti) {
    free(ti->text);
    free(ti->cps);
    free(ti->boff);
    memset(ti, 0, sizeof(*ti));
}

static int tok_info_init(tok_info *ti, const char *text, size_t len) {
    memset(ti, 0, sizeof(*ti));
    ti->text = strndup(text, len);
    if (!ti->text) return -1;
    int n = 0;
    for (size_t i = 0; i < len;) {
        uint32_t cp;
        size_t k = ll_utf8_decode(text + i, &cp);
        if (k == 0) break;
        i += k;
        n++;
    }
    ti->n_cps = n;
    ti->cps = (uint32_t *)malloc((size_t)(n > 0 ? n : 1) * sizeof(uint32_t));
    ti->boff = (size_t *)malloc((size_t)(n + 1) * sizeof(size_t));
    if (!ti->cps || !ti->boff) return -1;
    size_t i = 0;
    int k = 0;
    ti->boff[0] = 0;
    while (i < len) {
        uint32_t cp;
        size_t sz = ll_utf8_decode(text + i, &cp);
        if (sz == 0) break;
        ti->cps[k++] = cp;
        i += sz;
        ti->boff[k] = i;
    }
    ti->boff[n] = len;
    return 0;
}

static int java_utf16_len(const char *s) {
    int n = 0;
    for (const char *p = s; *p;) {
        uint32_t cp;
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0) break;
        n += cp > 0xFFFF ? 2 : 1;
        p += k;
    }
    return n;
}

static int java_is_letter(uint32_t cp) { return ll_utf8_is_letter(cp); }
static int java_is_upper(uint32_t cp) { return ll_utf8_is_upper(cp); }
static int java_is_digit(uint32_t cp) { return ll_utf8_is_digit(cp); }
static int java_is_whitespace(uint32_t cp) {
    return ll_utf8_is_space(cp) || (cp >= 0x1C && cp <= 0x1F);
}

static void cp_to_utf8(uint32_t cp, char *buf) {
    size_t n = ll_utf8_encode(cp, buf);
    buf[n] = '\0';
}

/* ------------------------------------------------------------------ */
/* OpenNLP tokenizer                                                  */
/* ------------------------------------------------------------------ */

static int is_ascii_alnum_token(const char *s, size_t len) {
    if (len == 0) return 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')))
            return 0;
    }
    return 1;
}

static void tokenizer_add_char_preds(flist *fl, const char *key, uint32_t cp) {
    char cb[8];
    cp_to_utf8(cp, cb);
    fl_add2(fl, key, "=");
    /* replace last feature with key=cp */
    /* simpler: append directly below; undo? We'll implement without fl_add2 hack */
    (void)cb;
}

static void tokenizer_add_char_preds2(flist *fl, const char *key, uint32_t cp) {
    char cb[8];
    cp_to_utf8(cp, cb);
    if (fl_reserve_items(fl) != 0) return;
    size_t kl = strlen(key), cl = strlen(cb);
    if (fl_reserve(fl, kl + 1 + cl + 1) != 0) return;
    fl->offs[fl->n++] = fl->len;
    memcpy(fl->buf + fl->len, key, kl); fl->len += kl;
    fl->buf[fl->len++] = '=';
    memcpy(fl->buf + fl->len, cb, cl); fl->len += cl;
    fl->buf[fl->len++] = '\0';
    fl_commit_direct(fl);
    if (java_is_letter(cp)) {
        fl_add2(fl, key, "_alpha");
        if (java_is_upper(cp)) fl_add2(fl, key, "_caps");
    } else if (java_is_digit(cp)) {
        fl_add2(fl, key, "_num");
    } else if (java_is_whitespace(cp)) {
        fl_add2(fl, key, "_ws");
    } else if (cp == '.' || cp == '?' || cp == '!') {
        fl_add2(fl, key, "_eos");
    } else if (cp == '`' || cp == '"' || cp == '\'') {
        fl_add2(fl, key, "_quote");
    } else if (cp == '[' || cp == '{' || cp == '(') {
        fl_add2(fl, key, "_lp");
    } else if (cp == ']' || cp == '}' || cp == ')') {
        fl_add2(fl, key, "_rp");
    }
}

static void tokenizer_context(const tok_info *tok, int index, flist *fl) {
    fl_reset(fl);
    /* p=<prefix> */
    if (fl_reserve_items(fl) != 0) return;
    size_t pre_end = tok->boff[index];
    size_t su_start = tok->boff[index];
    size_t text_len = tok->boff[tok->n_cps];
    {
        if (fl_reserve(fl, 2 + pre_end + 1) != 0) return;
        fl->offs[fl->n++] = fl->len;
        fl->buf[fl->len++] = 'p';
        fl->buf[fl->len++] = '=';
        memcpy(fl->buf + fl->len, tok->text, pre_end);
        fl->len += pre_end;
        fl->buf[fl->len++] = '\0';
        fl_commit_direct(fl);
    }
    /* s=<suffix> */
    {
        size_t sl = text_len - su_start;
        if (fl_reserve(fl, 2 + sl + 1) != 0) return;
        fl->offs[fl->n++] = fl->len;
        fl->buf[fl->len++] = 's';
        fl->buf[fl->len++] = '=';
        memcpy(fl->buf + fl->len, tok->text + su_start, sl);
        fl->len += sl;
        fl->buf[fl->len++] = '\0';
        fl_commit_direct(fl);
    }
    int n = tok->n_cps;
    if (index > 0) {
        tokenizer_add_char_preds2(fl, "p1", tok->cps[index - 1]);
        if (index > 1) {
            tokenizer_add_char_preds2(fl, "p2", tok->cps[index - 2]);
            char a[8], b[8];
            cp_to_utf8(tok->cps[index - 2], a);
            cp_to_utf8(tok->cps[index - 1], b);
            fl_add3(fl, "p21=", a, b);
        } else {
            fl_add(fl, "p2=bok");
        }
        char a[8], b[8];
        cp_to_utf8(tok->cps[index - 1], a);
        cp_to_utf8(tok->cps[index], b);
        fl_add3(fl, "p1f1=", a, b);
    } else {
        fl_add(fl, "p1=bok");
    }
    tokenizer_add_char_preds2(fl, "f1", tok->cps[index]);
    if (index + 1 < n) {
        tokenizer_add_char_preds2(fl, "f2", tok->cps[index + 1]);
        char a[8], b[8];
        cp_to_utf8(tok->cps[index], a);
        cp_to_utf8(tok->cps[index + 1], b);
        fl_add3(fl, "f12=", a, b);
    } else {
        fl_add(fl, "f2=bok");
    }
    if (tok->cps[0] == '&' && tok->cps[n - 1] == ';') fl_add(fl, "cc");
    (void)tokenizer_add_char_preds;
}

static int tokenize_sentence(const maxent_model *tok_model, const char *sentence,
                             tok_info **out_tokens, int *out_n, flist *fl, double *scores) {
    /* Normalize typographic apostrophe to ASCII apostrophe, like EnglishChunker.tokenize. */
    size_t slen = strlen(sentence);
    char *norm = (char *)malloc(slen * 2 + 1);
    if (!norm) return -1;
    size_t no = 0;
    for (size_t i = 0; i < slen;) {
        if (i + 2 < slen && (unsigned char)sentence[i] == 0xE2 &&
            (unsigned char)sentence[i + 1] == 0x80 && (unsigned char)sentence[i + 2] == 0x99) {
            norm[no++] = '\'';
            i += 3;
        } else {
            norm[no++] = sentence[i++];
        }
    }
    norm[no] = '\0';
    /* WhitespaceTokenizer.INSTANCE.tokenizePos(norm) */
    typedef struct { size_t start, end; } span;
    span *wspans = NULL;
    size_t n_ws = 0, cap_ws = 0;
    int in_tok = 0;
    size_t tok_start = 0;
    for (size_t i = 0; i < no;) {
        uint32_t cp;
        size_t k = ll_utf8_decode(norm + i, &cp);
        if (k == 0) break;
        if (java_is_whitespace(cp)) {
            if (in_tok) {
                if (n_ws == cap_ws) {
                    cap_ws = cap_ws ? cap_ws * 2 : 16;
                    wspans = (span *)realloc(wspans, cap_ws * sizeof(span));
                }
                wspans[n_ws].start = tok_start;
                wspans[n_ws].end = i;
                n_ws++;
                in_tok = 0;
            }
        } else {
            if (!in_tok) {
                tok_start = i;
                in_tok = 1;
            }
        }
        i += k;
    }
    if (in_tok) {
        if (n_ws == cap_ws) {
            cap_ws = cap_ws ? cap_ws * 2 : 16;
            wspans = (span *)realloc(wspans, cap_ws * sizeof(span));
        }
        wspans[n_ws].start = tok_start;
        wspans[n_ws].end = no;
        n_ws++;
    }
    tok_info *tokens = NULL;
    int nt = 0, cap_t = 0;
#define PUSH_TOKEN(ptr, len) do { \
        if (nt == cap_t) { cap_t = cap_t ? cap_t * 2 : 16; tokens = (tok_info *)realloc(tokens, (size_t)cap_t * sizeof(tok_info)); } \
        if (tok_info_init(&tokens[nt], (ptr), (len)) != 0) { free(norm); free(wspans); *out_tokens = tokens; *out_n = nt; return -1; } \
        nt++; \
    } while (0)
    for (size_t wi = 0; wi < n_ws; wi++) {
        const char *ws = norm + wspans[wi].start;
        size_t wl = wspans[wi].end - wspans[wi].start;
        tok_info whole;
        if (tok_info_init(&whole, ws, wl) != 0) { free(norm); free(wspans); *out_tokens = tokens; *out_n = nt; return -1; }
        int jlen = java_utf16_len(whole.text);
        if (jlen < 2 || is_ascii_alnum_token(whole.text, wl)) {
            /* move whole into tokens */
            if (nt == cap_t) { cap_t = cap_t ? cap_t * 2 : 16; tokens = (tok_info *)realloc(tokens, (size_t)cap_t * sizeof(tok_info)); }
            tokens[nt++] = whole;
        } else {
            size_t start_cp = 0;
            for (int j = 1; j < whole.n_cps; j++) {
                tokenizer_context(&whole, j, fl);
                maxent_eval(tok_model, fl, scores);
                int best = 0;
                for (int o = 1; o < tok_model->n_outcomes; o++)
                    if (scores[best] < scores[o]) best = o;
                if (strcmp(tok_model->outcome_names[best], "T") == 0) {
                    PUSH_TOKEN(whole.text + whole.boff[start_cp], whole.boff[j] - whole.boff[start_cp]);
                    start_cp = (size_t)j;
                }
            }
            PUSH_TOKEN(whole.text + whole.boff[start_cp], whole.boff[whole.n_cps] - whole.boff[start_cp]);
            tok_info_free(&whole);
        }
    }
#undef PUSH_TOKEN
    free(norm);
    free(wspans);
    *out_tokens = tokens;
    *out_n = nt;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Beam search                                                        */
/* ------------------------------------------------------------------ */

typedef struct {
    double score;
    int len;
    int *ids;
} beam_seq;

typedef void (*beam_ctx_fn)(void *ud, int i, const int *prior, int n_prior, flist *fl);
typedef int (*beam_valid_fn)(void *ud, int i, const int *prior, int n_prior, int outcome);

typedef struct {
    beam_seq *items;
    int n, cap;
} seq_vec;

static void seq_vec_free(seq_vec *v) {
    for (int i = 0; i < v->n; i++) free(v->items[i].ids);
    free(v->items);
    v->items = NULL;
    v->n = v->cap = 0;
}

static int seq_vec_push(seq_vec *v, beam_seq s) {
    if (v->n == v->cap) {
        int nc = v->cap ? v->cap * 2 : 32;
        beam_seq *ni = (beam_seq *)realloc(v->items, (size_t)nc * sizeof(beam_seq));
        if (!ni) return -1;
        v->items = ni;
        v->cap = nc;
    }
    v->items[v->n++] = s;
    return 0;
}

/* Stable descending sort (insertion sort) to keep insertion order on ties. */
static void sort_seq_desc(seq_vec *v) {
    for (int i = 1; i < v->n; i++) {
        beam_seq key = v->items[i];
        int j = i - 1;
        while (j >= 0 && v->items[j].score < key.score) {
            v->items[j + 1] = v->items[j];
            j--;
        }
        v->items[j + 1] = key;
    }
}

static int beam_best(const maxent_model *model, int n_items, int beam_size,
                     beam_ctx_fn ctx_fn, beam_valid_fn valid_fn, void *ud,
                     flist *fl, double *scores, double *tmp_scores, int *out_ids) {
    seq_vec prev = {0};
    beam_seq init;
    init.score = 0.0;
    init.len = 0;
    init.ids = NULL;
    seq_vec_push(&prev, init);
    for (int i = 0; i < n_items; i++) {
        seq_vec next = {0};
        sort_seq_desc(&prev);
        int sz = beam_size < prev.n ? beam_size : prev.n;
        for (int sc = 0; sc < sz && prev.n > 0; sc++) {
            beam_seq *top = &prev.items[sc];
            ctx_fn(ud, i, top->ids, top->len, fl);
            maxent_eval(model, fl, scores);
            int n_out = model->n_outcomes;
            memcpy(tmp_scores, scores, (size_t)n_out * sizeof(double));
            /* sort ascending */
            for (int a = 1; a < n_out; a++) {
                double key = tmp_scores[a];
                int b = a - 1;
                while (b >= 0 && tmp_scores[b] > key) {
                    tmp_scores[b + 1] = tmp_scores[b];
                    b--;
                }
                tmp_scores[b + 1] = key;
            }
            int idx = n_out - beam_size;
            if (idx < 0) idx = 0;
            double min_score = tmp_scores[idx];
            int added = 0;
            for (int p = 0; p < n_out; p++) {
                if (scores[p] >= min_score) {
                    if (valid_fn(ud, i, top->ids, top->len, p)) {
                        double ns = top->score + log(scores[p]);
                        if (ns > -100000.0) {
                            beam_seq seq;
                            seq.score = ns;
                            seq.len = i + 1;
                            seq.ids = (int *)malloc((size_t)(i + 1) * sizeof(int));
                            if (!seq.ids) {
                                seq_vec_free(&prev);
                                seq_vec_free(&next);
                                return -1;
                            }
                            if (i > 0) memcpy(seq.ids, top->ids, (size_t)i * sizeof(int));
                            seq.ids[i] = p;
                            seq_vec_push(&next, seq);
                            added++;
                        }
                    }
                }
            }
            if (next.n == 0) {
                for (int p = 0; p < n_out; p++) {
                    if (valid_fn(ud, i, top->ids, top->len, p)) {
                        double ns = top->score + log(scores[p]);
                        if (ns > -100000.0) {
                            beam_seq seq;
                            seq.score = ns;
                            seq.len = i + 1;
                            seq.ids = (int *)malloc((size_t)(i + 1) * sizeof(int));
                            if (!seq.ids) {
                                seq_vec_free(&prev);
                                seq_vec_free(&next);
                                return -1;
                            }
                            if (i > 0) memcpy(seq.ids, top->ids, (size_t)i * sizeof(int));
                            seq.ids[i] = p;
                            seq_vec_push(&next, seq);
                            added++;
                        }
                    }
                }
            }
            (void)added;
        }
        seq_vec_free(&prev);
        prev = next;
        if (prev.n == 0) return -1;
    }
    sort_seq_desc(&prev);
    if (prev.n == 0) return -1;
    memcpy(out_ids, prev.items[0].ids, (size_t)n_items * sizeof(int));
    seq_vec_free(&prev);
    return 0;
}

/* ------------------------------------------------------------------ */
/* POS tagger                                                         */
/* ------------------------------------------------------------------ */

typedef struct {
    int n;
    int *ids;
} tag_vec;

static void tag_vec_free(void *p) {
    tag_vec *v = (tag_vec *)p;
    if (!v) return;
    free(v->ids);
    free(v);
}

typedef struct {
    const maxent_model *model;
    tok_info *tokens;
    ll_strmap *tagdict;
} pos_ctx_data;

static int pos_model_outcome_id(const maxent_model *m, const char *name) {
    for (int i = 0; i < m->n_outcomes; i++)
        if (strcmp(m->outcome_names[i], name) == 0) return i;
    return -1;
}

typedef struct {
    const maxent_model *model;
    tok_info *tokens;
    int n_tokens;
    ll_strmap *tagdict;
} pos_data;

static const char *pos_out_name(const maxent_model *m, int id) {
    return (id >= 0 && id < m->n_outcomes) ? m->outcome_names[id] : "";
}

static void pos_ctx(void *ud, int index, const int *prior, int n_prior, flist *fl) {
    pos_data *d = (pos_data *)ud;
    const maxent_model *m = d->model;
    tok_info *tokens = d->tokens;
    int n_tokens = d->n_tokens;
    fl_reset(fl);
    const tok_info *lex = &tokens[index];
    fl_add(fl, "default");
    fl_add2(fl, "w=", lex->text);
    /* dict is null for old models */
    for (int li = 0; li < 4; li++) {
        int k = li + 1;
        if (k > lex->n_cps) k = lex->n_cps;
        size_t start = lex->boff[lex->n_cps - k];
        size_t sl = lex->boff[lex->n_cps] - start;
        if (fl_reserve_items(fl) != 0) break;
        if (fl_reserve(fl, 4 + sl + 1) != 0) break;
        fl->offs[fl->n++] = fl->len;
        memcpy(fl->buf + fl->len, "suf=", 4); fl->len += 4;
        memcpy(fl->buf + fl->len, lex->text + start, sl); fl->len += sl;
        fl->buf[fl->len++] = '\0';
        fl_commit_direct(fl);
    }
    for (int li = 0; li < 4; li++) {
        int k = li + 1;
        if (k > lex->n_cps) k = lex->n_cps;
        size_t end = lex->boff[k];
        if (fl_reserve_items(fl) != 0) break;
        if (fl_reserve(fl, 4 + end + 1) != 0) break;
        fl->offs[fl->n++] = fl->len;
        memcpy(fl->buf + fl->len, "pre=", 4); fl->len += 4;
        memcpy(fl->buf + fl->len, lex->text, end); fl->len += end;
        fl->buf[fl->len++] = '\0';
        fl_commit_direct(fl);
    }
    int has_dash = 0, has_cap = 0, has_num = 0;
    for (int i = 0; i < lex->n_cps; i++) {
        uint32_t cp = lex->cps[i];
        if (cp == '-') has_dash = 1;
        if (cp >= 'A' && cp <= 'Z') has_cap = 1;
        if (cp >= '0' && cp <= '9') has_num = 1;
    }
    if (has_dash) fl_add(fl, "h");
    if (has_cap) fl_add(fl, "c");
    if (has_num) fl_add(fl, "d");

    const char *SB = "*SB*", *SE = "*SE*";
    const char *prev = NULL, *prevprev = NULL;
    const char *tagprev = NULL, *tagprevprev = NULL;
    if (index - 1 >= 0) {
        prev = tokens[index - 1].text;
        if (index - 1 < n_prior) tagprev = pos_out_name(m, prior[index - 1]);
        if (index - 2 >= 0) {
            prevprev = tokens[index - 2].text;
            if (index - 2 < n_prior) tagprevprev = pos_out_name(m, prior[index - 2]);
        } else {
            prevprev = SB;
        }
    } else {
        prev = SB;
    }
    const char *next = NULL, *nextnext = NULL;
    if (n_tokens > index + 1) {
        next = tokens[index + 1].text;
        if (n_tokens > index + 2) nextnext = tokens[index + 2].text;
        else nextnext = SE;
    } else {
        next = SE;
    }
    if (prev) {
        fl_add2(fl, "p=", prev);
        if (tagprev) fl_add2(fl, "t=", tagprev);
        if (prevprev) {
            fl_add2(fl, "pp=", prevprev);
            if (tagprevprev) {
                if (fl_reserve_items(fl) == 0) {
                    size_t l2 = strlen(tagprevprev), l4 = tagprev ? strlen(tagprev) : 0;
                    if (fl_reserve(fl, 3 + l2 + 1 + l4 + 1) == 0) {
                        fl->offs[fl->n++] = fl->len;
                        memcpy(fl->buf + fl->len, "t2=", 3); fl->len += 3;
                        memcpy(fl->buf + fl->len, tagprevprev, l2); fl->len += l2;
                        fl->buf[fl->len++] = ',';
                        if (tagprev) { memcpy(fl->buf + fl->len, tagprev, l4); fl->len += l4; }
                        fl->buf[fl->len++] = '\0';
                        fl_commit_direct(fl);
                    }
                }
            }
        }
    }
    if (next) {
        fl_add2(fl, "n=", next);
        if (nextnext) fl_add2(fl, "nn=", nextnext);
    }
}

static int pos_valid(void *ud, int index, const int *prior, int n_prior, int outcome) {
    (void)prior;
    (void)n_prior;
    pos_data *d = (pos_data *)ud;
    if (!d->tagdict) return 1;
    tag_vec *tv = (tag_vec *)ll_strmap_get(d->tagdict, d->tokens[index].text);
    if (!tv) return 1;
    for (int i = 0; i < tv->n; i++)
        if (tv->ids[i] == outcome) return 1;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Chunker                                                            */
/* ------------------------------------------------------------------ */

typedef struct {
    const maxent_model *model;
    tok_info *tokens;
    int n_tokens;
    char **tags; /* POS tag names */
} chunk_data;

static void join2_cap(char *dst, size_t cap, const char *a, const char *b) {
    size_t la = strlen(a), lb = strlen(b);
    if (la >= cap) la = cap - 1;
    if (la + lb >= cap) lb = cap - 1 - la;
    memcpy(dst, a, la);
    memcpy(dst + la, b, lb);
    dst[la + lb] = '\0';
}

static void chunk_ctx(void *ud, int i, const int *prior, int n_prior, flist *fl) {
    chunk_data *d = (chunk_data *)ud;
    const maxent_model *m = d->model;
    tok_info *toks = d->tokens;
    char **tags = d->tags;
    int n = d->n_tokens;
    fl_reset(fl);
    const char *w_2, *w_1, *w0, *w1, *w2;
    const char *t_2, *t_1, *t0, *t1, *t2;
    char p_2[128], p_1[128];
    if (i < 2) {
        w_2 = "w_2=bos";
        t_2 = "t_2=bos";
        strcpy(p_2, "p_2=bos");
    } else {
        w_2 = NULL; t_2 = NULL;
        join2_cap(p_2, sizeof(p_2), "p_2", pos_out_name(m, prior[i - 2]));
    }
    if (i < 1) {
        w_1 = "w_1=bos";
        t_1 = "t_1=bos";
        strcpy(p_1, "p_1=bos");
    } else {
        w_1 = NULL; t_1 = NULL;
        join2_cap(p_1, sizeof(p_1), "p_1=", pos_out_name(m, prior[i - 1]));
    }
    /* Build features with dynamic strings for w_2 etc. */
    char b_2[256], b_1[256], b0[256], b1[256], b2[256];
    char c_2[64], c_1[64], c0[64], c1[64], c2[64];
    if (i >= 2) {
        join2_cap(b_2, sizeof(b_2), "w_2=", toks[i - 2].text);
        join2_cap(c_2, sizeof(c_2), "t_2=", tags[i - 2]);
        w_2 = b_2; t_2 = c_2;
    }
    if (i >= 1) {
        join2_cap(b_1, sizeof(b_1), "w_1=", toks[i - 1].text);
        join2_cap(c_1, sizeof(c_1), "t_1=", tags[i - 1]);
        w_1 = b_1; t_1 = c_1;
    }
    join2_cap(b0, sizeof(b0), "w0=", toks[i].text);
    join2_cap(c0, sizeof(c0), "t0=", tags[i]);
    w0 = b0; t0 = c0;
    if (i + 1 >= n) {
        w1 = "w1=eos"; t1 = "t1=eos";
    } else {
        join2_cap(b1, sizeof(b1), "w1=", toks[i + 1].text);
        join2_cap(c1, sizeof(c1), "t1=", tags[i + 1]);
        w1 = b1; t1 = c1;
    }
    if (i + 2 >= n) {
        w2 = "w2=eos"; t2 = "t2=eos";
    } else {
        join2_cap(b2, sizeof(b2), "w2=", toks[i + 2].text);
        join2_cap(c2, sizeof(c2), "t2=", tags[i + 2]);
        w2 = b2; t2 = c2;
    }
    fl_add(fl, w_2); fl_add(fl, w_1); fl_add(fl, w0); fl_add(fl, w1); fl_add(fl, w2);
    fl_add2(fl, w_1, w0);
    fl_add2(fl, w0, w1);
    fl_add(fl, t_2); fl_add(fl, t_1); fl_add(fl, t0); fl_add(fl, t1); fl_add(fl, t2);
    fl_add2(fl, t_2, t_1);
    fl_add2(fl, t_1, t0);
    fl_add2(fl, t0, t1);
    fl_add2(fl, t1, t2);
    fl_add3(fl, t_2, t_1, t0);
    fl_add3(fl, t_1, t0, t1);
    fl_add3(fl, t0, t1, t2);
    fl_add(fl, p_2); fl_add(fl, p_1);
    fl_add2(fl, p_2, p_1);
    fl_add2(fl, p_1, t_2);
    fl_add2(fl, p_1, t_1);
    fl_add2(fl, p_1, t0);
    fl_add2(fl, p_1, t1);
    fl_add2(fl, p_1, t2);
    fl_add3(fl, p_1, t_2, t_1);
    fl_add3(fl, p_1, t_1, t0);
    fl_add3(fl, p_1, t0, t1);
    fl_add3(fl, p_1, t1, t2);
    fl_add4(fl, p_1, t_2, t_1, t0);
    fl_add4(fl, p_1, t_1, t0, t1);
    fl_add4(fl, p_1, t0, t1, t2);
    fl_add2(fl, p_1, w_2);
    fl_add2(fl, p_1, w_1);
    fl_add2(fl, p_1, w0);
    fl_add2(fl, p_1, w1);
    fl_add2(fl, p_1, w2);
    fl_add3(fl, p_1, w_1, w0);
    fl_add3(fl, p_1, w0, w1);
    (void)n_prior;
}

static int chunk_valid(void *ud, int i, const int *prior, int n_prior, int outcome) {
    (void)ud;
    (void)i;
    const char *out = "";
    /* need model to resolve outcome name; pass via ud */
    chunk_data *d = (chunk_data *)ud;
    out = d->model->outcome_names[outcome];
    if (strncmp(out, "I-", 2) == 0) {
        if (n_prior == 0) return 0;
        const char *prev = d->model->outcome_names[prior[n_prior - 1]];
        if (strcmp(prev, "O") == 0) return 0;
        if (strlen(prev) < 2) return 0;
        return strcmp(prev + 2, out + 2) == 0;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Loader / sentence hook                                             */
/* ------------------------------------------------------------------ */

typedef struct {
    maxent_model tok_model;
    maxent_model pos_model;
    maxent_model chunk_model;
    ll_strmap tagdict;
    flist fl;
    double *scores;
    double *tmp_scores;
    int max_outcomes;
} en_chunker;

static int load_tagdict(const char *path, const maxent_model *pos_model, ll_strmap *dict,
                        char *err, size_t errsz) {
    char *content = NULL;
    size_t len = 0;
    if (ll_read_file(path, &content, &len, err, errsz) != 0) return -1;
    ll_mini_xml_node *root = ll_mini_xml_parse(content, len, err, errsz);
    free(content);
    if (!root) {
        if (err && errsz && !err[0]) ll_set_error(err, errsz, "cannot parse %s", path);
        return -1;
    }
    int case_sensitive = 1;
    const char *cs = ll_mini_xml_attr(root, "case_sensitive");
    if (cs && strcmp(cs, "false") == 0) case_sensitive = 0;
    for (size_t ei = 0; ei < root->n_children; ei++) {
        const ll_mini_xml_node *e = root->children[ei];
        if (strcmp(e->name, "entry") != 0) continue;
        const char *tags_attr = ll_mini_xml_attr(e, "tags");
        const char *token = NULL;
        for (size_t ci = 0; ci < e->n_children; ci++) {
            const ll_mini_xml_node *c = e->children[ci];
            if (strcmp(c->name, "token") == 0) {
                token = ll_mini_xml_text(c);
                break;
            }
        }
        if (!tags_attr || !token) continue;
        tag_vec *tv = (tag_vec *)calloc(1, sizeof(tag_vec));
        if (!tv) continue;
        int cap = 0;
        char *tags_copy = strdup(tags_attr);
        if (tags_copy) {
            char *save = NULL;
            for (char *tok = strtok_r(tags_copy, " ", &save); tok; tok = strtok_r(NULL, " ", &save)) {
                int id = pos_model_outcome_id(pos_model, tok);
                if (id < 0) continue;
                if (tv->n == cap) {
                    cap = cap ? cap * 2 : 4;
                    tv->ids = (int *)realloc(tv->ids, (size_t)cap * sizeof(int));
                }
                tv->ids[tv->n++] = id;
            }
            free(tags_copy);
        }
        const char *key = token;
        char *lower = NULL;
        if (!case_sensitive) {
            lower = ll_utf8_tolower(key);
            if (lower) key = lower;
        }
        if (tv->n > 0) ll_strmap_put(dict, key, tv, tag_vec_free);
        else tag_vec_free(tv);
        free(lower);
    }
    ll_mini_xml_free(root);
    return 0;
}

static void *en_chunker_load(const char *data_dir, char *err, size_t errsz) {
    en_chunker *c = NULL;
    char *p_tok = NULL, *p_pos = NULL, *p_chunk = NULL, *p_tags = NULL;
    size_t dl = strlen(data_dir);
    p_tok = (char *)malloc(dl + 16); p_pos = (char *)malloc(dl + 16);
    p_chunk = (char *)malloc(dl + 20); p_tags = (char *)malloc(dl + 20);
    if (!p_tok || !p_pos || !p_chunk || !p_tags) goto oom;
    sprintf(p_tok, "%s/token.model", data_dir);
    sprintf(p_pos, "%s/pos.model", data_dir);
    sprintf(p_chunk, "%s/chunker.model", data_dir);
    sprintf(p_tags, "%s/tags.tagdict", data_dir);
    c = (en_chunker *)calloc(1, sizeof(en_chunker));
    if (!c) goto oom;
    ll_strmap_init(&c->tagdict);
    if (maxent_load(p_tok, &c->tok_model, err, errsz) != 0) goto fail;
    if (maxent_load(p_pos, &c->pos_model, err, errsz) != 0) goto fail;
    if (maxent_load(p_chunk, &c->chunk_model, err, errsz) != 0) goto fail;
    if (load_tagdict(p_tags, &c->pos_model, &c->tagdict, err, errsz) != 0) goto fail;
    c->max_outcomes = c->pos_model.n_outcomes;
    if (c->chunk_model.n_outcomes > c->max_outcomes) c->max_outcomes = c->chunk_model.n_outcomes;
    if (c->tok_model.n_outcomes > c->max_outcomes) c->max_outcomes = c->tok_model.n_outcomes;
    c->scores = (double *)malloc((size_t)c->max_outcomes * sizeof(double));
    c->tmp_scores = (double *)malloc((size_t)c->max_outcomes * sizeof(double));
    if (!c->scores || !c->tmp_scores) goto oom;
    free(p_tok); free(p_pos); free(p_chunk); free(p_tags);
    return c;
oom:
    ll_set_error(err, errsz, "out of memory loading English chunker");
fail:
    free(p_tok); free(p_pos); free(p_chunk); free(p_tags);
    if (c) {
        maxent_free(&c->tok_model);
        maxent_free(&c->pos_model);
        maxent_free(&c->chunk_model);
        ll_strmap_free(&c->tagdict, tag_vec_free);
        fl_free(&c->fl);
        free(c->scores);
        free(c->tmp_scores);
        free(c);
    }
    return NULL;
}

static void en_chunker_free(en_chunker *c) {
    if (!c) return;
    maxent_free(&c->tok_model);
    maxent_free(&c->pos_model);
    maxent_free(&c->chunk_model);
    ll_strmap_free(&c->tagdict, tag_vec_free);
    fl_free(&c->fl);
    free(c->scores);
    free(c->tmp_scores);
    free(c);
}

static void set_chunk_tags_for_token(ll_token *tok, const char **tags, int n_tags) {
    for (size_t i = 0; i < tok->n_chunk_tags; i++) free(tok->chunk_tags[i]);
    tok->n_chunk_tags = 0;
    for (int i = 0; i < n_tags; i++) ll_token_add_chunk(tok, tags[i]);
}

int ll_english_chunk_sentence(ll_language *lang, ll_sentence *s) {
    if (!lang || !lang->chunker || !s || s->n_tokens == 0) return 0;
    en_chunker *c = (en_chunker *)lang->chunker;
    size_t slen = s->end >= s->start ? s->end - s->start : 0;
    if (slen == 0) return 0;
    char *sentence = strndup(s->text ? s->text : "", slen);
    if (!sentence) return -1;
    tok_info *toks = NULL;
    int ntoks = 0;
    if (tokenize_sentence(&c->tok_model, sentence, &toks, &ntoks, &c->fl, c->scores) != 0) {
        free(sentence);
        return -1;
    }
    free(sentence);
    if (ntoks <= 0) {
        free(toks);
        return 0;
    }
    int *pos_ids = (int *)malloc((size_t)ntoks * sizeof(int));
    int *chunk_ids = (int *)malloc((size_t)ntoks * sizeof(int));
    if (!pos_ids || !chunk_ids) {
        free(pos_ids); free(chunk_ids); free(toks);
        return -1;
    }
    pos_data pd;
    pd.model = &c->pos_model;
    pd.tokens = toks;
    pd.n_tokens = ntoks;
    pd.tagdict = &c->tagdict;
    int rc = beam_best(&c->pos_model, ntoks, 3, pos_ctx, pos_valid, &pd,
                       &c->fl, c->scores, c->tmp_scores, pos_ids);
    if (rc != 0) {
        free(pos_ids); free(chunk_ids);
        for (int i = 0; i < ntoks; i++) tok_info_free(&toks[i]);
        free(toks);
        return -1;
    }
    char **pos_names = (char **)malloc((size_t)ntoks * sizeof(char *));
    if (!pos_names) {
        free(pos_ids); free(chunk_ids);
        for (int i = 0; i < ntoks; i++) tok_info_free(&toks[i]);
        free(toks);
        return -1;
    }
    for (int i = 0; i < ntoks; i++) pos_names[i] = c->pos_model.outcome_names[pos_ids[i]];
    chunk_data cd;
    cd.model = &c->chunk_model;
    cd.tokens = toks;
    cd.n_tokens = ntoks;
    cd.tags = pos_names;
    rc = beam_best(&c->chunk_model, ntoks, 10, chunk_ctx, chunk_valid, &cd,
                   &c->fl, c->scores, c->tmp_scores, chunk_ids);
    free(pos_names);
    if (rc != 0) {
        free(pos_ids); free(chunk_ids);
        for (int i = 0; i < ntoks; i++) tok_info_free(&toks[i]);
        free(toks);
        return -1;
    }
    free(pos_ids);

    /* Map OpenNLP token spans (in whitespace-free cumulative Java char lengths)
     * to LT tokens. */
    int *lt_index = (int *)malloc((size_t)ntoks * sizeof(int));
    int *lt_starts = (int *)malloc((size_t)(s->n_tokens + 1) * sizeof(int));
    int *lt_ends = (int *)malloc((size_t)(s->n_tokens + 1) * sizeof(int));
    int *lt_tok = (int *)malloc((size_t)(s->n_tokens + 1) * sizeof(int));
    if (!lt_index || !lt_starts || !lt_ends || !lt_tok) {
        free(lt_index); free(lt_starts); free(lt_ends); free(lt_tok);
        free(chunk_ids);
        for (int i = 0; i < ntoks; i++) tok_info_free(&toks[i]);
        free(toks);
        return -1;
    }
    int n_lt = 0;
    int cum = 0;
    for (size_t ti = 0; ti < s->n_tokens; ti++) {
        ll_token *t = &s->tokens[ti];
        if (!t->text || !*t->text) continue;
        /* Java skips token.trim().isEmpty() and single space chars; our tokens
         * contain no whitespace-only tokens, but skip just in case. */
        int all_ws = 1;
        for (const char *p = t->text; *p;) {
            uint32_t cp;
            size_t k = ll_utf8_decode(p, &cp);
            if (k == 0) break;
            if (!java_is_whitespace(cp)) { all_ws = 0; break; }
            p += k;
        }
        if (all_ws) continue;
        lt_starts[n_lt] = cum;
        cum += java_utf16_len(t->text);
        lt_ends[n_lt] = cum;
        lt_tok[n_lt] = (int)ti;
        n_lt++;
    }
    for (int i = 0; i < ntoks; i++) lt_index[i] = -1;
    int pos_cum = 0;
    int lp = 0;
    for (int i = 0; i < ntoks; i++) {
        int start = pos_cum;
        int end = start + java_utf16_len(toks[i].text);
        pos_cum = end;
        while (lp < n_lt && lt_ends[lp] <= start) lp++;
        if (lp < n_lt && lt_starts[lp] == start && lt_ends[lp] == end)
            lt_index[i] = lt_tok[lp];
    }
    /* EnglishChunkFilter */
    static const char *TAG_B_S = "B-NP-singular", *TAG_B_P = "B-NP-plural";
    static const char *TAG_I_S = "I-NP-singular", *TAG_I_P = "I-NP-plural";
    static const char *TAG_E_S = "E-NP-singular", *TAG_E_P = "E-NP-plural";
    char **ctag = (char **)malloc((size_t)ntoks * sizeof(char *));
    if (!ctag) {
        free(lt_index); free(lt_starts); free(lt_ends); free(lt_tok); free(chunk_ids);
        for (int i = 0; i < ntoks; i++) tok_info_free(&toks[i]);
        free(toks);
        return -1;
    }
    for (int i = 0; i < ntoks; i++) ctag[i] = c->chunk_model.outcome_names[chunk_ids[i]];
    free(chunk_ids);
    const char *cur_type = NULL;
    for (int i = 0; i < ntoks; i++) {
        const char *tags[2];
        int ntags = 0;
        int is_b = strcmp(ctag[i], "B-NP") == 0;
        int is_i = strcmp(ctag[i], "I-NP") == 0;
        if (is_b) {
            int plural = 0;
            for (int j = i; j < ntoks; j++) {
                if (strcmp(ctag[j], "B-NP") != 0 && strcmp(ctag[j], "I-NP") != 0) break;
                int lti = lt_index[j];
                if (lti >= 0) {
                    ll_token *lt = &s->tokens[lti];
                    for (size_t ri = 0; ri < lt->n_readings; ri++) {
                        if (lt->readings[ri].pos && strcmp(lt->readings[ri].pos, "NNS") == 0) {
                            plural = 1;
                            break;
                        }
                    }
                }
            }
            int end_singular = 0;
            for (int j = i; j < ntoks; j++) {
                int is_end_j = (j > ntoks - 2) || strcmp(ctag[j + 1], "I-NP") != 0;
                if (!is_end_j) continue;
                int jp = 0;
                for (int k = j; k < ntoks; k++) {
                    if (strcmp(ctag[k], "B-NP") != 0 && strcmp(ctag[k], "I-NP") != 0) break;
                    int lti = lt_index[k];
                    if (lti >= 0) {
                        ll_token *lt = &s->tokens[lti];
                        for (size_t ri = 0; ri < lt->n_readings; ri++) {
                            if (lt->readings[ri].pos && strcmp(lt->readings[ri].pos, "NNS") == 0) {
                                jp = 1;
                                break;
                            }
                        }
                    }
                }
                end_singular = !jp;
                break;
            }
            if (!plural || end_singular) {
                tags[ntags++] = TAG_B_S;
                cur_type = "NP-singular";
            } else {
                tags[ntags++] = TAG_B_P;
                cur_type = "NP-plural";
            }
        }
        int is_end = (i > ntoks - 2) || strcmp(ctag[i + 1], "I-NP") != 0;
        if (cur_type && is_end) {
            tags[ntags++] = strcmp(cur_type, "NP-plural") == 0 ? TAG_E_P : TAG_E_S;
            cur_type = NULL;
        }
        if (cur_type && is_i) {
            tags[ntags++] = strcmp(cur_type, "NP-plural") == 0 ? TAG_I_P : TAG_I_S;
        }
        int lti = lt_index[i];
        if (lti >= 0) {
            if (ntags > 0) set_chunk_tags_for_token(&s->tokens[lti], tags, ntags);
            else set_chunk_tags_for_token(&s->tokens[lti], (const char **)&ctag[i], 1);
        }
    }
    free(ctag);
    free(lt_index); free(lt_starts); free(lt_ends); free(lt_tok);
    for (int i = 0; i < ntoks; i++) tok_info_free(&toks[i]);
    free(toks);
    return 0;
}

void *ll_english_chunker_load(const char *data_dir, char *err, size_t errsz) {
    return en_chunker_load(data_dir, err, errsz);
}

void ll_english_chunker_free(void *chunker) {
    en_chunker_free((en_chunker *)chunker);
}
