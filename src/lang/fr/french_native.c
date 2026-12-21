#include "core/internal.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* French-specific native rules: FRENCH_WHITESPACE and
 * FRENCH_WHITESPACE_STRICT (QuestionWhitespaceRule /
 * QuestionWhitespaceStrictRule). They require a thin/non-breaking space
 * before ? ! ; : and around French quotes. */

typedef struct {
    const char *s;
    size_t len;
    size_t start, end;
    int ws;        /* LanguageTool AnalyzedTokenReadings.isWhitespace() */
    int immunized; /* disambiguation immunization (real tokens only) */
} fr_tok;

typedef struct {
    fr_tok *items;
    size_t n, cap;
} fr_tok_vec;

static int fr_tok_push(fr_tok_vec *v, const char *s, size_t len, size_t start, size_t end, int ws,
                       int immunized) {
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 64;
        fr_tok *ni = (fr_tok *)realloc(v->items, nc * sizeof(fr_tok));
        if (!ni) return -1;
        v->items = ni;
        v->cap = nc;
    }
    fr_tok *t = &v->items[v->n++];
    t->s = s;
    t->len = len;
    t->start = start;
    t->end = end;
    t->ws = ws;
    t->immunized = immunized;
    return 0;
}

/* StringTools.isWhitespace for a single codepoint. */
static int fr_ws_is_whitespace_cp(uint32_t cp) {
    if (cp == 0x0002 || cp == 0x0001) return 0;
    if (cp == 0xFEFF) return 1;
    if (cp <= 0x20) return 1;
    if (cp == 0x200B || cp == 0x00A0 || cp == 0x202F) return 1;
    if (cp == 0x1680 || (cp >= 0x2000 && cp <= 0x2006) || (cp >= 0x2008 && cp <= 0x200A) ||
        cp == 0x2028 || cp == 0x2029 || cp == 0x205F || cp == 0x3000)
        return 1;
    return 0;
}

static int fr_ws_is_whitespace_str(const char *s, size_t len) {
    if (len == 0) return 1;
    size_t i = 0;
    while (i < len) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(s + i, &cp);
        if (k == 0 || !fr_ws_is_whitespace_cp(cp)) return 0;
        i += k;
    }
    return 1;
}

static int fr_tok_eq(const fr_tok *t, const char *lit) {
    if (!t || !lit) return 0;
    size_t l = strlen(lit);
    return t->len == l && memcmp(t->s, lit, l) == 0;
}

static int fr_tok_is_smiley_face(const fr_tok *t) {
    return fr_tok_eq(t, "(") || fr_tok_eq(t, ")") || fr_tok_eq(t, "D") || fr_tok_eq(t, "d");
}

/* Build the LanguageTool token stream for a sentence: SENT_START, then one
 * token per whitespace codepoint and one per real token. */
static int fr_build_tokens(const ll_sentence *s, const char *text, fr_tok_vec *out) {
    memset(out, 0, sizeof(*out));
    /* StringTools.isWhitespace("") is true: SENT_START counts as whitespace. */
    if (fr_tok_push(out, "", 0, s->start, s->start, 1, 0) != 0) return -1;
    size_t pos = s->start;
    for (size_t ti = 0; ti < s->n_tokens; ti++) {
        const ll_token *tok = &s->tokens[ti];
        if (ti == 0) {
            if (tok->end > pos) pos = tok->end;
            continue;
        }
        while (pos < tok->start) {
            uint32_t cp = 0;
            size_t k = ll_utf8_decode(text + pos, &cp);
            if (k == 0 || pos + k > tok->start) break;
            if (fr_tok_push(out, text + pos, k, pos, pos + k, fr_ws_is_whitespace_cp(cp), 0) != 0)
                return -1;
            pos += k;
        }
        const char *ts = tok->text ? tok->text : "";
        size_t tl = strlen(ts);
        if (fr_tok_push(out, ts, tl, tok->start, tok->end, fr_ws_is_whitespace_str(ts, tl),
                        tok->immunized) != 0)
            return -1;
        if (tok->end > pos) pos = tok->end;
    }
    while (pos < s->end) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(text + pos, &cp);
        if (k == 0 || pos + k > s->end) break;
        if (fr_tok_push(out, text + pos, k, pos, pos + k, fr_ws_is_whitespace_cp(cp), 0) != 0)
            return -1;
        pos += k;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Anti-patterns (smileys, times, MAC addresses, CSV markup)           */
/* ------------------------------------------------------------------ */

static int fr_ends_with_digit(const char *s, size_t len) {
    return len > 0 && s[len - 1] >= '0' && s[len - 1] <= '9';
}

static int fr_is_1_2_digits(const char *s, size_t len) {
    if (len < 1 || len > 2) return 0;
    for (size_t i = 0; i < len; i++)
        if (s[i] < '0' || s[i] > '9') return 0;
    return 1;
}

static int fr_is_2_alnum(const char *s, size_t len) {
    if (len != 2) return 0;
    for (size_t i = 0; i < 2; i++)
        if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z') ||
              (s[i] >= '0' && s[i] <= '9')))
            return 0;
    return 1;
}

static int fr_no_ws_before(const fr_tok_vec *v, size_t i) {
    /* SENT_START is not a real token with whitespace before it, even though
     * isWhitespace() reports true for its empty text. */
    if (i <= 1) return 1;
    return !v->items[i - 1].ws;
}

/* Marks tokens covered by QuestionWhitespaceRule's ANTI_PATTERNS. */
static void fr_mark_anti_patterns(const fr_tok_vec *v, unsigned char *imm) {
    size_t n = v->n;
    /* Non-whitespace token indexes (pattern matching skips whitespace). */
    size_t *nw = (size_t *)malloc(n * sizeof(size_t));
    if (!nw) return;
    size_t m = 0;
    for (size_t i = 0; i < n; i++)
        if (!v->items[i].ws) nw[m++] = i;
    for (size_t p = 0; p < m; p++) {
        const fr_tok *t0 = &v->items[nw[p]];
#define HAS(k) (p + (k) < m)
#define T(k) (&v->items[nw[p + (k)]])
#define NOWS(k) (HAS(k) && fr_no_ws_before(v, nw[p + (k)]))
        /* smiley :-) / ;-) */
        if ((fr_tok_eq(t0, ":") || fr_tok_eq(t0, ";")) && HAS(1) && fr_tok_eq(T(1), "-") &&
            NOWS(1) && HAS(2) &&
            fr_tok_is_smiley_face(T(2)) && NOWS(2)) {
            imm[nw[p]] = imm[nw[p + 1]] = imm[nw[p + 2]] = 1;
        }
        /* smiley :) / ;) */
        if ((fr_tok_eq(t0, ":") || fr_tok_eq(t0, ";")) && HAS(1) &&
            fr_tok_is_smiley_face(T(1)) && NOWS(1)) {
            imm[nw[p]] = imm[nw[p + 1]] = 1;
        }
        /* time 23:20 */
        if (fr_ends_with_digit(t0->s, t0->len) && HAS(1) && fr_tok_eq(T(1), ":") && HAS(2) &&
            fr_is_1_2_digits(T(2)->s, T(2)->len)) {
            imm[nw[p]] = imm[nw[p + 1]] = imm[nw[p + 2]] = 1;
        }
        /* ?? / !! / ?! */
        if ((fr_tok_eq(t0, "?") || fr_tok_eq(t0, "!")) && HAS(1) &&
            (fr_tok_eq(T(1), "?") || fr_tok_eq(T(1), "!"))) {
            imm[nw[p]] = imm[nw[p + 1]] = 1;
        }
        /* MAC address aa:bb:cc */
        if (fr_is_2_alnum(t0->s, t0->len) && HAS(1) && fr_tok_eq(T(1), ":") && HAS(2) &&
            fr_is_2_alnum(T(2)->s, T(2)->len) && HAS(3) && fr_tok_eq(T(3), ":") && HAS(4) &&
            fr_is_2_alnum(T(4)->s, T(4)->len)) {
            imm[nw[p]] = imm[nw[p + 1]] = imm[nw[p + 2]] = imm[nw[p + 3]] = imm[nw[p + 4]] = 1;
        }
        /* csv markup ;a;b */
        if (fr_tok_eq(t0, ";") && HAS(1) && T(1)->len > 0 && NOWS(1) && HAS(2) &&
            fr_tok_eq(T(2), ";") && NOWS(2)) {
            imm[nw[p]] = imm[nw[p + 1]] = imm[nw[p + 2]] = 1;
        }
        /* csv markup a;b;c */
        if (t0->len > 0 && NOWS(0) && HAS(1) && fr_tok_eq(T(1), ";") && NOWS(1) && HAS(2) &&
            T(2)->len > 0 && NOWS(2)) {
            imm[nw[p]] = imm[nw[p + 1]] = imm[nw[p + 2]] = 1;
        }
#undef HAS
#undef T
#undef NOWS
    }
    free(nw);
}

/* ------------------------------------------------------------------ */
/* FRENCH_WHITESPACE / FRENCH_WHITESPACE_STRICT                         */
/* ------------------------------------------------------------------ */

typedef struct {
    int strict;
} fr_ws_cfg;

static const fr_ws_cfg FR_WS_CFG = {0};
static const fr_ws_cfg FR_WS_STRICT_CFG = {1};

/* The URL scheme regexp from QuestionWhitespaceRule (anchored). */
static int fr_is_url_scheme(const fr_tok *t) {
    static const char *const schemes[] = {
        "file", "ftp",  "sftp",  "finger", "git",    "gopher", "hdl",   "http",
        "https", "shttp", "imap", "mailto", "mms",    "nntp",   "news",  "newspost",
        "newsreply", "snews", "snewspost", "snewsreply", "prospero", "rsync", "rtspu",
        "sip", "sips", "svn", "svn+ssh", "telnet", "wais"};
    for (size_t i = 0; i < sizeof(schemes) / sizeof(schemes[0]); i++)
        if (fr_tok_eq(t, schemes[i])) return 1;
    return 0;
}

typedef struct {
    char *p;
    size_t n, cap;
} fr_sb;

static int fr_sb_add(fr_sb *b, const char *s) {
    size_t l = strlen(s);
    if (b->n + l + 1 > b->cap) {
        size_t need = b->n + l + 1;
        if (need > ((size_t)-1) / 2) return -1;
        size_t nc = need * 2;
        char *np = (char *)realloc(b->p, nc);
        if (!np) return -1;
        b->p = np;
        b->cap = nc;
    }
    memcpy(b->p + b->n, s, l + 1);
    b->n += l;
    return 0;
}

static int fr_sb_add_tok(fr_sb *b, const fr_tok *t) {
    if (!t || t->len == 0) return 0;
    size_t need = b->n + t->len + 1;
    if (need > b->cap) {
        if (need > ((size_t)-1) / 2) return -1;
        size_t nc = need * 2;
        char *np = (char *)realloc(b->p, nc);
        if (!np) return -1;
        b->p = np;
        b->cap = nc;
    }
    char *dst = b->p + b->n;
    for (size_t k = 0; k < t->len; k++) dst[k] = t->s[k];
    dst[t->len] = '\0';
    b->n += t->len;
    return 0;
}

static int fr_ws_allowed(const fr_ws_cfg *cfg, const fr_tok_vec *v, long i) {
    if (i < 0) return 0;
    const fr_tok *t = &v->items[i];
    if (!cfg->strict) return t->ws;
    return fr_tok_eq(t, "\u202F") || fr_tok_eq(t, "\u00A0") || !t->ws;
}

static int fr_ws_push_match(ll_rule *rule, ll_rule_match_vec *out, size_t from, size_t to,
                            const char *msg, const char *sugg) {
    const char *sugs[1] = {sugg};
    return ll_native_push_match(out, rule, from, to, msg, "Insérer une espace insécable", sugs,
                                sugg ? 1 : 0);
}

static int french_whitespace_text_match(ll_language *lang, ll_rule *rule, const char *text,
                                        ll_sentence *sentences, size_t n_sentences,
                                        ll_rule_match_vec *out) {
    const fr_ws_cfg *cfg = (const fr_ws_cfg *)ll_native_rule_data(lang, rule);
    if (!cfg || !sentences || !text) return 0;
    static const char *const NNBSP = "\u202F";
    static const char *const NBSP = "\u00A0";
    for (size_t si = 0; si < n_sentences; si++) {
        fr_tok_vec v;
        if (fr_build_tokens(&sentences[si], text, &v) != 0) {
            free(v.items);
            return -1;
        }
        unsigned char *imm = (unsigned char *)calloc(v.n ? v.n : 1, 1);
        if (!imm) {
            free(v.items);
            return -1;
        }
        fr_mark_anti_patterns(&v, imm);
        const fr_tok *prev_prev = NULL;
        const fr_tok *prev = NULL;
        int rc = 0;
        for (size_t i = 1; i < v.n && rc == 0; i++) {
            const fr_tok *tok = &v.items[i];
            if (imm[i] || tok->immunized || (prev && (fr_tok_eq(prev, "(") || fr_tok_eq(prev, "[")))) {
                prev_prev = prev;
                prev = tok;
                continue;
            }
            const char *msg = NULL;
            fr_sb sugg = {0};
            size_t i_from = i - 1;
            size_t i_to = i;
            int prev_is_ws = v.items[i - 1].ws;
            const fr_tok *prev_to_change = prev_is_ws ? NULL : prev;

            if (!fr_ws_allowed(cfg, &v, (long)i - 1)) {
                if (fr_tok_eq(tok, "?") && !(prev && fr_tok_eq(prev, "!"))) {
                    msg = "Le point d'interrogation est précédé d'une espace fine insécable.";
                    fr_sb_add_tok(&sugg, prev_to_change);
                    fr_sb_add(&sugg, NNBSP);
                    fr_sb_add(&sugg, "?");
                } else if (fr_tok_eq(tok, "!") && !(prev && fr_tok_eq(prev, "?"))) {
                    msg = "Le point d'exclamation est précédé d'une espace fine insécable.";
                    fr_sb_add_tok(&sugg, prev_to_change);
                    fr_sb_add(&sugg, NNBSP);
                    fr_sb_add(&sugg, "!");
                } else if (fr_tok_eq(tok, ";")) {
                    msg = "Le point-virgule est précédé d'une espace fine insécable.";
                    fr_sb_add_tok(&sugg, prev_to_change);
                    fr_sb_add(&sugg, NNBSP);
                    fr_sb_add(&sugg, ";");
                } else if (fr_tok_eq(tok, ":")) {
                    if (!fr_is_url_scheme(prev)) {
                        msg = "Les deux-points sont précédés d'une espace insécable.";
                        fr_sb_add_tok(&sugg, prev_to_change);
                        fr_sb_add(&sugg, NBSP);
                        fr_sb_add(&sugg, ":");
                    }
                } else if (fr_tok_eq(tok, "»")) {
                    if (prev_prev && fr_tok_eq(prev_prev, "«")) {
                        msg = "Les guillemets sont toujours accompagnés d'une espace insécable.";
                        fr_sb_add(&sugg, "«");
                        fr_sb_add(&sugg, NBSP);
                        fr_sb_add_tok(&sugg, prev_to_change);
                        fr_sb_add(&sugg, NBSP);
                        fr_sb_add(&sugg, "»");
                        i_from = i - 2;
                    } else {
                        msg = "Le guillemet fermant est précédé d'une espace insécable.";
                        fr_sb_add_tok(&sugg, prev_to_change);
                        fr_sb_add(&sugg, NBSP);
                        fr_sb_add(&sugg, "»");
                    }
                }
            }
            if (prev && fr_tok_eq(prev, "«")) {
                if (tok->len == 0) {
                    msg = "Le guillemet ouvrant est suivi d'une espace insécable.";
                    free(sugg.p);
                    memset(&sugg, 0, sizeof(sugg));
                    fr_sb_add(&sugg, "«");
                    fr_sb_add(&sugg, NBSP);
                    i_to = i - 1;
                } else if (!fr_ws_allowed(cfg, &v, (long)i)) {
                    const fr_tok *next = (i + 1 < v.n) ? &v.items[i + 1] : NULL;
                    if (!(next && fr_tok_eq(next, "»"))) {
                        msg = "Le guillemet ouvrant est suivi d'une espace insécable.";
                        free(sugg.p);
                        memset(&sugg, 0, sizeof(sugg));
                        if (!tok->ws) {
                            fr_sb_add(&sugg, "«");
                            fr_sb_add(&sugg, NBSP);
                            fr_sb_add_tok(&sugg, tok);
                        } else {
                            fr_sb_add(&sugg, "«");
                            fr_sb_add(&sugg, NBSP);
                        }
                    }
                }
            }
            if (msg) {
                size_t from = v.items[i_from].start;
                size_t to = v.items[i_to].end;
                if (fr_ws_push_match(rule, out, from, to, msg, sugg.p ? sugg.p : "") != 0) {
                    free(sugg.p);
                    rc = -1;
                    break;
                }
            }
            free(sugg.p);
            prev_prev = prev;
            prev = tok;
        }
        free(imm);
        free(v.items);
        if (rc != 0) return rc;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Registration                                                       */
/* ------------------------------------------------------------------ */

int ll_french_native_rules_init(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    (void)data_dir;
    if (!lang) return 0;
    if (ll_native_add_rule(lang, "FRENCH_WHITESPACE", "Insertion des espaces fines insécables",
                           "MISC", "Règles de base", "uncategorized", NULL, 0, 0, NULL,
                           french_whitespace_text_match, (void *)&FR_WS_CFG, NULL, err,
                           errsz) != 0)
        return -1;
    if (ll_native_add_rule(lang, "FRENCH_WHITESPACE_STRICT",
                           "Insertion des espaces fines insécables", "MISC", "Règles de base",
                           "uncategorized", NULL, 1, 1, NULL, french_whitespace_text_match,
                           (void *)&FR_WS_STRICT_CFG, NULL, err, errsz) != 0)
        return -1;
    return 0;
}
