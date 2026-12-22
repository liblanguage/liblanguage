#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ll_raw_token_vec_free(ll_raw_token_vec *v) {
    if (!v) return;
    for (size_t i = 0; i < v->n; i++) free(v->items[i].text);
    free(v->items);
    v->items = NULL;
    v->n = v->cap = 0;
}

int ll_raw_push_owned(ll_raw_token_vec *v, char *text, size_t start, size_t end) {
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 32;
        ll_raw_token *ni = (ll_raw_token *)realloc(v->items, nc * sizeof(ll_raw_token));
        if (!ni) {
            free(text);
            return -1;
        }
        v->items = ni;
        v->cap = nc;
    }
    v->items[v->n].text = text;
    v->items[v->n].start = start;
    v->items[v->n].end = end;
    v->n++;
    return 0;
}

int ll_raw_push_n(ll_raw_token_vec *v, const char *s, size_t n, size_t start, size_t end) {
    char *copy = (char *)malloc(n + 1);
    if (!copy) return -1;
    memcpy(copy, s, n);
    copy[n] = '\0';
    return ll_raw_push_owned(v, copy, start, end);
}

typedef struct {
    size_t start, end;
} span;

static int cmp_span(const void *a, const void *b) {
    const span *x = (const span *)a, *y = (const span *)b;
    return (x->start > y->start) - (x->start < y->start);
}

static int join_emails(ll_raw_token_vec *toks) {
    if (toks->n == 0) return 0;
    int has_at = 0;
    for (size_t i = 0; i < toks->n; i++) {
        if (strchr(toks->items[i].text, '@')) {
            has_at = 1;
            break;
        }
    }
    if (!has_at) return 0;
    /* The concatenated token texts, which can be shorter or longer than the
     * source; at[i] is the position of token i. */
    size_t blen = 0;
    for (size_t i = 0; i < toks->n; i++) {
        if (i > 0 && toks->items[i].start > toks->items[i - 1].end)
            blen += toks->items[i].start - toks->items[i - 1].end;
        blen += strlen(toks->items[i].text);
    }
    char *buf = (char *)malloc(blen + 1);
    span *at = (span *)malloc(toks->n * sizeof(span));
    if (!buf || !at) {
        free(buf);
        free(at);
        return 0;
    }
    blen = 0;
    for (size_t i = 0; i < toks->n; i++) {
        if (i > 0 && toks->items[i].start > toks->items[i - 1].end) {
            size_t gap = toks->items[i].start - toks->items[i - 1].end;
            memset(buf + blen, ' ', gap);
            blen += gap;
        }
        size_t l = strlen(toks->items[i].text);
        memcpy(buf + blen, toks->items[i].text, l);
        at[i].start = blen;
        blen += l;
        at[i].end = blen;
    }
    buf[blen] = '\0';
    const char *pattern =
        "[a-zA-Z0-9.!#$%&'*+/=?^_`{|}~-]+@((\\[[0-9]{1,3}\\.[0-9]{1,3}\\.[0-9]{1,3}\\.[0-9]{1,3}\\])|"
        "(([a-zA-Z\\-0-9]+\\.)+[a-zA-Z]{2,}))\\b";
    int errcode = 0;
    PCRE2_SIZE erroff = 0;
    pcre2_code *code = pcre2_compile((PCRE2_SPTR)pattern, PCRE2_ZERO_TERMINATED, PCRE2_UTF | PCRE2_UCP,
                                     &errcode, &erroff, NULL);
    if (!code) {
        free(buf);
        free(at);
        return 0;
    }
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(code, NULL);
    span *matches = NULL;
    size_t nm = 0, cm = 0;
    size_t pos = 0;
    while (pos <= blen) {
        int rc = pcre2_match(code, (PCRE2_SPTR)buf, blen, pos, 0, md, NULL);
        if (rc < 0) break;
        PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
        if (nm == cm) {
            size_t nc = cm ? cm * 2 : 4;
            span *ni = (span *)realloc(matches, nc * sizeof(span));
            if (!ni) break;
            matches = ni;
            cm = nc;
        }
        matches[nm].start = ov[0];
        matches[nm].end = ov[1];
        nm++;
        pos = ov[1] > ov[0] ? (size_t)ov[1] : (size_t)ov[1] + 1;
    }
    pcre2_match_data_free(md);
    pcre2_code_free(code);
    if (nm == 0) {
        free(matches);
        free(buf);
        free(at);
        return 0;
    }
    qsort(matches, nm, sizeof(span), cmp_span);
    ll_raw_token_vec out = {0};
    size_t ti = 0;
    for (size_t mi = 0; mi < nm; mi++) {
        size_t ms = matches[mi].start, me = matches[mi].end;
        while (ti < toks->n && at[ti].end <= ms) {
            ll_raw_token t = toks->items[ti++];
            ll_raw_push_owned(&out, t.text, t.start, t.end);
        }
        size_t first = ti;
        while (ti < toks->n && at[ti].end <= me) ti++;
        if (ti > first && at[first].start == ms && at[ti - 1].end == me) {
            ll_raw_push_n(&out, buf + ms, me - ms, toks->items[first].start, toks->items[ti - 1].end);
            for (size_t k = first; k < ti; k++) free(toks->items[k].text);
        } else {
            for (size_t k = first; k < ti; k++) {
                ll_raw_token t = toks->items[k];
                ll_raw_push_owned(&out, t.text, t.start, t.end);
            }
        }
    }
    while (ti < toks->n) {
        ll_raw_token t = toks->items[ti++];
        ll_raw_push_owned(&out, t.text, t.start, t.end);
    }
    free(toks->items);
    *toks = out;
    free(matches);
    free(buf);
    free(at);
    return 0;
}

typedef struct {
    const char *text;
    size_t start, end;
    int space;
    int owned;
} jtok;

static int tok_is_whitespace_str(const char *s) {
    if (!s || !*s) return 0;
    int any = 0;
    for (const char *p = s; *p;) {
        uint32_t cp;
        size_t n = ll_utf8_decode(p, &cp);
        if (n == 0) break;
        if (!ll_utf8_is_space(cp)) return 0;
        any = 1;
        p += n;
    }
    return any;
}

static int tok_eq_any(const char *s, const char *const *opts, size_t n) {
    for (size_t i = 0; i < n; i++)
        if (strcmp(s, opts[i]) == 0) return 1;
    return 0;
}

static int tok_is_protocol(const char *s) {
    static const char *const protocols[] = {
        "http", "https", "ws", "wss", "ftp", "ftps", "sftp", "file", "mailto", "tel", "sms",
        "git", "ssh", "data", "magnet", "smb", "slack", "spotify"
    };
    return tok_eq_any(s, protocols, sizeof(protocols) / sizeof(protocols[0]));
}

static pcre2_code *tok_compile_full_re(const char *pattern) {
    size_t n = strlen(pattern);
    char *wrapped = (char *)malloc(n + 16);
    if (!wrapped) return NULL;
    sprintf(wrapped, "\\A(?:%s)\\z", pattern);
    int errcode = 0;
    PCRE2_SIZE erroff = 0;
    pcre2_code *code = pcre2_compile((PCRE2_SPTR)wrapped, PCRE2_ZERO_TERMINATED, PCRE2_UTF | PCRE2_UCP,
                                     &errcode, &erroff, NULL);
    free(wrapped);
    return code;
}

static int tok_re_full(pcre2_code *code, const char *s) {
    if (!code || !s) return 0;
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(code, NULL);
    if (!md) return 0;
    int rc = pcre2_match(code, (PCRE2_SPTR)s, strlen(s), 0, 0, md, NULL);
    pcre2_match_data_free(md);
    return rc >= 0;
}

static int url_starts_at(const jtok *items, size_t n, size_t i, pcre2_code *domain_re) {
    const char *token = items[i].text;
    if (tok_is_protocol(token) && n > i + 3) {
        if (strcmp(items[i + 1].text, ":") == 0 && strcmp(items[i + 2].text, "/") == 0 &&
            strcmp(items[i + 3].text, "/") == 0)
            return 1;
    }
    if (n > i + 1) {
        if (strcmp(items[i].text, "www") == 0 && strcmp(items[i + 1].text, ".") == 0) return 1;
    }
    if (n > i + 3 && strcmp(items[i + 1].text, ".") == 0 && strcmp(items[i + 3].text, "/") == 0 &&
        tok_re_full(domain_re, items[i].text) && tok_re_full(domain_re, items[i + 2].text))
        return 1;
    if (n > i + 5 && strcmp(items[i + 1].text, ".") == 0 && strcmp(items[i + 3].text, ".") == 0 &&
        strcmp(items[i + 5].text, "/") == 0 && tok_re_full(domain_re, items[i].text) &&
        tok_re_full(domain_re, items[i + 2].text) && tok_re_full(domain_re, items[i + 4].text))
        return 1;
    return 0;
}

static int url_ends_at(const jtok *items, size_t n, size_t i, const char *url_quote,
                       pcre2_code *url_re) {
    static const char *const quotes[] = {"\"", "»", "«", "‘", "’", "“", "”", "'", "."};
    static const char *const punct[] = {".", ",", ";", ":", "!", "?"};
    const char *token = items[i].text;
    if (tok_is_whitespace_str(token) || strcmp(token, ")") == 0 || strcmp(token, "]") == 0)
        return 1;
    if (n > i + 1) {
        const char *next = items[i + 1].text;
        int next_ok = tok_is_whitespace_str(next) || tok_eq_any(next, quotes, sizeof(quotes) / sizeof(quotes[0]));
        int cur_punct = tok_eq_any(token, punct, sizeof(punct) / sizeof(punct[0])) ||
                        (url_quote && strcmp(token, url_quote) == 0);
        if ((next_ok && cur_punct) || !tok_re_full(url_re, token)) return 1;
    } else {
        if (!tok_re_full(url_re, token) || strcmp(token, ".") == 0 ||
            (url_quote && strcmp(token, url_quote) == 0))
            return 1;
    }
    return 0;
}

static int join_urls(ll_raw_token_vec *toks) {
    if (toks->n == 0) return 0;
    int any_slash = 0;
    for (size_t i = 0; i < toks->n; i++)
        if (strchr(toks->items[i].text, '/') || strchr(toks->items[i].text, '.')) {
            any_slash = 1;
            break;
        }
    if (!any_slash) return 0;
    pcre2_code *url_re = tok_compile_full_re("[a-zA-ZÄÖÜäöü0-9/%$-_.+!*'(),?#~]+");
    pcre2_code *domain_re = tok_compile_full_re("[a-zA-Z0-9][a-zA-Z0-9-]+");
    if (!url_re || !domain_re) {
        if (url_re) pcre2_code_free(url_re);
        if (domain_re) pcre2_code_free(domain_re);
        return 0;
    }
    /* Build items with whitespace pseudo-items for gaps between raw tokens. */
    jtok *items = NULL;
    size_t n_items = 0, cap_items = 0;
    for (size_t i = 0; i < toks->n; i++) {
        if (i > 0 && toks->items[i].start > toks->items[i - 1].end) {
            if (n_items == cap_items) {
                size_t nc = cap_items ? cap_items * 2 : 32;
                jtok *ni = (jtok *)realloc(items, nc * sizeof(jtok));
                if (!ni) break;
                items = ni;
                cap_items = nc;
            }
            items[n_items].text = " ";
            items[n_items].start = toks->items[i - 1].end;
            items[n_items].end = toks->items[i].start;
            items[n_items].space = 1;
            items[n_items].owned = 0;
            n_items++;
        }
        if (n_items == cap_items) {
            size_t nc = cap_items ? cap_items * 2 : 32;
            jtok *ni = (jtok *)realloc(items, nc * sizeof(jtok));
            if (!ni) break;
            items = ni;
            cap_items = nc;
        }
        items[n_items].text = toks->items[i].text;
        items[n_items].start = toks->items[i].start;
        items[n_items].end = toks->items[i].end;
        items[n_items].space = 0;
        items[n_items].owned = 1;
        n_items++;
    }
    ll_raw_token_vec out = {0};
    int in_url = 0;
    char *url_buf = NULL;
    size_t url_len = 0, url_cap = 0;
    size_t url_start = 0, url_end = 0;
    const char *url_quote = NULL;
    int changed = 0;
    for (size_t i = 0; i < n_items; i++) {
        const char *token = items[i].text;
        if (!in_url && url_starts_at(items, n_items, i, domain_re)) {
            in_url = 1;
            url_quote = (i > 0) ? items[i - 1].text : NULL;
            url_len = 0;
            url_start = items[i].start;
            url_end = items[i].end;
            size_t tl = strlen(token);
            if (tl + 1 > url_cap) {
                url_cap = tl + 64;
                char *nb = (char *)realloc(url_buf, url_cap);
                if (!nb) break;
                url_buf = nb;
            }
            memcpy(url_buf, token, tl);
            url_len = tl;
            url_buf[url_len] = '\0';
        } else if (in_url && url_ends_at(items, n_items, i, url_quote, url_re)) {
            in_url = 0;
            url_quote = NULL;
            if (url_len > 0) {
                ll_raw_push_n(&out, url_buf, url_len, url_start, url_end);
                changed = 1;
            }
            url_len = 0;
            if (!items[i].space) ll_raw_push_n(&out, token, strlen(token), items[i].start, items[i].end);
        } else if (in_url) {
            size_t tl = strlen(token);
            if (url_len + tl + 1 > url_cap) {
                url_cap = (url_len + tl + 1) * 2;
                char *nb = (char *)realloc(url_buf, url_cap);
                if (!nb) break;
                url_buf = nb;
            }
            memcpy(url_buf + url_len, token, tl);
            url_len += tl;
            url_buf[url_len] = '\0';
            url_end = items[i].end;
        } else {
            if (!items[i].space) ll_raw_push_n(&out, token, strlen(token), items[i].start, items[i].end);
        }
    }
    if (in_url && url_len > 0) {
        ll_raw_push_n(&out, url_buf, url_len, url_start, url_end);
        changed = 1;
    }
    free(url_buf);
    free(items);
    pcre2_code_free(url_re);
    pcre2_code_free(domain_re);
    if (changed) {
        for (size_t i = 0; i < toks->n; i++) free(toks->items[i].text);
        free(toks->items);
        *toks = out;
    } else {
        ll_raw_token_vec_free(&out);
    }
    return 0;
}

int ll_join_emails_and_urls(ll_raw_token_vec *toks) {
    join_emails(toks);
    join_urls(toks);
    return 0;
}


/* Generic LanguageTool WordTokenizer tokenizing characters (Java
 * WordTokenizer.TOKENIZING_CHARACTERS). Used by language packs that do not
 * override createDefaultWordTokenizer (e.g. Italian). */
static const uint32_t word_tokenizing_chars[] = {
    9, 10, 11, 13, 32, 33, 34, 35, 39, 40, 41, 42, 43, 44, 46, 47, 58, 59, 60, 61,
    62, 63, 91, 92, 93, 96, 123, 124, 125, 126, 160, 161, 166, 171, 174, 178, 179, 180, 182, 183,
    185, 187, 191, 215, 247, 4447, 4448, 5760, 8192, 8193, 8194, 8195, 8196, 8197, 8198, 8199, 8200, 8201, 8202, 8203,
    8204, 8205, 8206, 8207, 8210, 8211, 8212, 8213, 8214, 8216, 8217, 8219, 8220, 8221, 8222, 8226, 8230, 8232, 8233, 8234,
    8235, 8236, 8237, 8238, 8239, 8242, 8249, 8250, 8252, 8253, 8263, 8264, 8265, 8287, 8288, 8289, 8290, 8291, 8298, 8299,
    8300, 8301, 8302, 8303, 8304, 8305, 8308, 8309, 8310, 8311, 8312, 8313, 8482, 8594, 8629, 8649, 8658, 8667, 8680, 8702,
    8727, 8739, 8805, 9472, 9632, 9633, 9642, 9670, 9675, 9679, 9733, 10003, 10063, 10065, 10070, 10132, 10146, 11162, 11822, 12288,
    12641, 12644, 65279, 65440, 65515, 65529, 65530, 65531
};

static int is_word_tokenizing_char(uint32_t cp) {
    size_t lo = 0, hi = sizeof(word_tokenizing_chars) / sizeof(word_tokenizing_chars[0]);
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (word_tokenizing_chars[mid] == cp) return 1;
        if (word_tokenizing_chars[mid] < cp) lo = mid + 1;
        else hi = mid;
    }
    return 0;
}

int ll_word_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out) {
    return ll_word_tokenize_split(lang, text, NULL, out);
}

/* Same as ll_word_tokenize(), but also ends a word before every byte offset
 * whose flag is set in ends (NULL = none; otherwise strlen(text) + 1 flags). */
int ll_word_tokenize_split(ll_language *lang, const char *text, const char *ends,
                           ll_raw_token_vec *out) {
    (void)lang;
    memset(out, 0, sizeof(*out));
    size_t len = strlen(text);
    size_t i = 0;
    while (i < len) {
        uint32_t cp = 0;
        size_t sz = ll_utf8_decode(text + i, &cp);
        if (sz == 0) break;
        if (is_word_tokenizing_char(cp)) {
            if (!ll_utf8_is_space(cp))
                ll_raw_push_n(out, text + i, sz, i, i + sz);
            i += sz;
            continue;
        }
        size_t start = i;
        while (i < len) {
            uint32_t c = 0;
            size_t cs = ll_utf8_decode(text + i, &c);
            if (cs == 0 || is_word_tokenizing_char(c)) break;
            if (ends && i > start && ends[i]) break;
            i += cs;
        }
        ll_raw_push_n(out, text + start, i - start, start, i);
    }
    ll_join_emails_and_urls(out);
    return 0;
}

int ll_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out) {
    if (!out) return -1;
    memset(out, 0, sizeof(*out));
    if (!lang || !lang->ops || !lang->ops->tokenize) return -1;
    return lang->ops->tokenize(lang, text, out);
}
