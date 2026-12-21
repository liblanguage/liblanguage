#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <pcre2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>
#include <utf8proc.h>

/* Port of FrenchWordTokenizer (org.languagetool.tokenizers.fr.FrenchWordTokenizer). */

typedef struct {
    char *s;
    size_t len, cap;
    size_t *b; /* boundary map: b[i] for boundary i (0..len) */
    size_t bcap;
} fr_buf;

static int frb_reserve(fr_buf *f, size_t extra) {
    size_t need = f->len + extra + 1;
    if (need > f->cap) {
        size_t nc = f->cap ? f->cap * 2 : 64;
        while (nc < need) nc *= 2;
        char *ns = (char *)realloc(f->s, nc);
        if (!ns) return -1;
        f->s = ns;
        f->cap = nc;
    }
    if (need > f->bcap) {
        size_t nc = f->bcap ? f->bcap * 2 : 64;
        while (nc < need) nc *= 2;
        size_t *nb = (size_t *)realloc(f->b, nc * sizeof(size_t));
        if (!nb) return -1;
        f->b = nb;
        f->bcap = nc;
    }
    return 0;
}

static void frb_free(fr_buf *f) {
    free(f->s);
    free(f->b);
    memset(f, 0, sizeof(*f));
}

static int frb_append_byte(fr_buf *f, char c, size_t end_b) {
    if (frb_reserve(f, 1) != 0) return -1;
    f->s[f->len] = c;
    f->len++;
    f->s[f->len] = '\0';
    f->b[f->len] = end_b;
    return 0;
}

/* Append bytes of lit mapped as one placeholder from start_b to end_b. */
static int frb_append_placeholder(fr_buf *f, const char *lit, size_t start_b, size_t end_b) {
    size_t n = strlen(lit);
    if (n == 0) return 0;
    if (frb_reserve(f, n) != 0) return -1;
    f->b[f->len] = start_b;
    for (size_t i = 0; i < n; i++) {
        f->s[f->len] = lit[i];
        f->len++;
        f->b[f->len] = (i + 1 == n) ? end_b : start_b;
    }
    f->s[f->len] = '\0';
    return 0;
}

static int frb_append_char_bound(fr_buf *f, const char *ch, size_t ch_len, size_t start_b,
                                 size_t end_b) {
    if (frb_reserve(f, ch_len) != 0) return -1;
    f->b[f->len] = start_b;
    for (size_t i = 0; i < ch_len; i++) {
        f->s[f->len] = ch[i];
        f->len++;
        f->b[f->len] = (i + 1 == ch_len) ? end_b : start_b;
    }
    f->s[f->len] = '\0';
    return 0;
}

static int frb_append_range(fr_buf *dst, const fr_buf *src, size_t a, size_t c) {
    if (c < a) return 0;
    size_t n = c - a;
    if (frb_reserve(dst, n) != 0) return -1;
    if (n > 0) {
        dst->b[dst->len] = src->b[a];
        memcpy(dst->s + dst->len, src->s + a, n);
        for (size_t i = 0; i < n; i++) dst->b[dst->len + 1 + i] = src->b[a + 1 + i];
        dst->len += n;
    } else {
        dst->b[dst->len] = src->b[a];
    }
    dst->s[dst->len] = '\0';
    return 0;
}

/* ------------------------------------------------------------------ */
/* Tokenizer regexes and placeholder replacement passes               */
/* ------------------------------------------------------------------ */

typedef enum {
    RK_TYPEW = 1,
    RK_TYPO,
    RK_NEARBY,
    RK_HYPHENS,
    RK_DECPOINT,
    RK_DECCOMMA,
    RK_SPACE2,
    RK_SPACE0,
    RK_SPACE
} repl_kind;

typedef struct {
    pcre2_code *typew, *typo, *nearby, *hyphens, *decpoint, *deccomma, *space2, *space0,
        *space;
    pcre2_code *pat[7];
    uint32_t pat_ncap[7];
} fr_tok_re;

static fr_tok_re TR;
static once_flag TR_ONCE = ONCE_FLAG_INIT;

static pcre2_code *fr_tok_compile(const char *pat, int caseless, int wrap_full) {
    size_t n = strlen(pat);
    char *wrapped = (char *)malloc(n + 16);
    if (!wrapped) return NULL;
    if (wrap_full) sprintf(wrapped, "\\A(?:%s)\\z", pat);
    else strcpy(wrapped, pat);
    int errcode = 0;
    PCRE2_SIZE erroff = 0;
    uint32_t opts = PCRE2_UTF | PCRE2_UCP;
    if (caseless) opts |= PCRE2_CASELESS;
    pcre2_code *code = pcre2_compile((PCRE2_SPTR)wrapped, PCRE2_ZERO_TERMINATED, opts,
                                     &errcode, &erroff, NULL);
    free(wrapped);
    if (code) pcre2_jit_compile(code, PCRE2_JIT_COMPLETE);
    return code;
}

static void fr_tok_re_init(void) {
    TR.typew = fr_tok_compile("([\\p{L}])'([\\p{L}1\"\xE2\x80\x98\xE2\x80\x9C\xC2\xAB])", 1, 0);
    TR.typo = fr_tok_compile("([\\p{L}])\xE2\x80\x99([\\p{L}1\"\xE2\x80\x98\xE2\x80\x9C\xC2\xAB])", 1, 0);
    TR.nearby = fr_tok_compile("([\\p{L}])-([\\p{L}])-([\\p{L}])", 1, 0);
    TR.hyphens = fr_tok_compile("([\\p{L}])-([\\p{L}0-9])", 1, 0);
    TR.decpoint = fr_tok_compile("([0-9])\\.([0-9])", 0, 0);
    TR.deccomma = fr_tok_compile("([0-9]),([0-9])", 0, 0);
    TR.space2 = fr_tok_compile("([0-9]) ([0-9][0-9][0-9]) ([0-9][0-9][0-9])\\b", 0, 0);
    TR.space0 = fr_tok_compile("([0-9]{4}) ", 0, 0);
    TR.space = fr_tok_compile("([0-9]) ([0-9][0-9][0-9])\\b", 0, 0);
    TR.pat[0] = fr_tok_compile(
        "^(c['\xE2\x80\x99]te?|m['\xE2\x80\x99]as-tu-vu|c['\xE2\x80\x99]est-\xC3\xA0-dire|add-on|add-ons|rendez-vous|garde-\xC3\xA0-vous|chez-eux|chez-moi|chez-nous|chez-soi|chez-toi|chez-vous)$",
        1, 1);
    TR.pat[1] = fr_tok_compile(
        "^([c\xC3\xA7]['\xE2\x80\x99]|j['\xE2\x80\x99]|n['\xE2\x80\x99]|m['\xE2\x80\x99]|t['\xE2\x80\x99]|s['\xE2\x80\x99]|l['\xE2\x80\x99]|d['\xE2\x80\x99]|qu['\xE2\x80\x99]|jusqu['\xE2\x80\x99]|lorsqu['\xE2\x80\x99]|puisqu['\xE2\x80\x99]|quoiqu['\xE2\x80\x99])([^-]*)(-ce|-elle|-t-elle|-elles|-t-elles|-en|-il|-t-il|-ils|-t-ils|-je|-la|-le|-les|-leur|-lui|-moi|-nous|-on|-t-on|-toi|-tu|-vous|-vs|-y)$",
        1, 1);
    TR.pat[2] = fr_tok_compile(
        "^([c\xC3\xA7]['\xE2\x80\x99]|j['\xE2\x80\x99]|n['\xE2\x80\x99]|m['\xE2\x80\x99]|t['\xE2\x80\x99]|s['\xE2\x80\x99]|l['\xE2\x80\x99]|d['\xE2\x80\x99]|qu['\xE2\x80\x99]|jusqu['\xE2\x80\x99]|lorsqu['\xE2\x80\x99]|puisqu['\xE2\x80\x99]|quoiqu['\xE2\x80\x99])([^'\xE2\x80\x99\\-].*)$",
        1, 1);
    TR.pat[3] = fr_tok_compile(
        "^([^\\-0-9]+)(-ce|-t-elle|-t-elles|-elle|-elles|-en|-il|-t-il|-ils|-t-ils|-je|-la|-le|-les|-leur|-lui|-moi|-nous|-on|-t-on|-toi|-tu|-vous|-vs|-y)(-ce|-elle|-t-elle|-elles|-t-elles|-en|-il|-t-il|-ils|-t-ils|-je|-la|-le|-les|-leur|-lui|-moi|-nous|-on|-t-on|-toi|-tu|-vous|-vs|-y)$",
        1, 1);
    TR.pat[4] = fr_tok_compile(
        "^([^\\-]*)(-t|-m)(['\xE2\x80\x99]en|['\xE2\x80\x99]y)$", 1, 1);
    TR.pat[5] = fr_tok_compile("^(.*)(-t-elle|-t-elles|-t-il|-t-ils|-t-on)$", 1, 1);
    TR.pat[6] = fr_tok_compile(
        "^(.*)(-ce|-elle|-t-elle|-elles|-t-elles|-en|-il|-t-il|-ils|-t-ils|-je|-la|-le|-les|-leur|-lui|-moi|-nous|-on|-t-on|-toi|-tu|-vous|-vs|-y)$",
        1, 1);
    for (int i = 0; i < 7; i++) {
        uint32_t cc = 0;
        if (TR.pat[i]) pcre2_pattern_info(TR.pat[i], PCRE2_INFO_CAPTURECOUNT, &cc);
        TR.pat_ncap[i] = cc;
    }
}

static void fr_append_capture(fr_buf *dst, const fr_buf *src, const PCRE2_SIZE *ov, int rc,
                              int g) {
    if (g < 0 || g >= rc) return;
    PCRE2_SIZE a = ov[2 * g], b = ov[2 * g + 1];
    if (a == PCRE2_UNSET || b == PCRE2_UNSET || b < a) return;
    frb_append_range(dst, src, (size_t)a, (size_t)b);
}

static int fr_replace_pass(fr_buf *cur, pcre2_code *code, repl_kind kind) {
    if (!code) return 0;
    fr_buf dst;
    memset(&dst, 0, sizeof(dst));
    if (frb_reserve(&dst, 32) != 0) return -1;
    dst.s[0] = '\0';
    dst.b[0] = cur->b[0];
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(code, NULL);
    if (!md) {
        frb_free(&dst);
        return -1;
    }
    size_t pos = 0;
    while (pos <= cur->len) {
        int rc = pcre2_match(code, (PCRE2_SPTR)cur->s, cur->len, pos, 0, md, NULL);
        if (rc < 0) break;
        PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
        size_t ms = (size_t)ov[0], me = (size_t)ov[1];
        if (ms > cur->len || me > cur->len || me < ms) break;
        frb_append_range(&dst, cur, pos, ms);
        switch (kind) {
            case RK_TYPEW:
            case RK_TYPO:
            case RK_DECPOINT:
            case RK_DECCOMMA:
            case RK_HYPHENS:
            case RK_SPACE: {
                fr_append_capture(&dst, cur, ov, rc, 1);
                size_t e1 = (size_t)ov[3];
                size_t s2 = (size_t)ov[2];
                const char *lit = "";
                if (kind == RK_TYPEW) lit = "xxFR_APOS_TYPEWxx";
                else if (kind == RK_TYPO) lit = "xxFR_APOS_TYPOGxx";
                else if (kind == RK_DECPOINT) lit = "xxFR_DECIMALPOINTxx";
                else if (kind == RK_DECCOMMA) lit = "xxFR_DECIMALCOMMAxx";
                else if (kind == RK_HYPHENS) lit = "xxFR_HYPHENxx";
                else lit = "xxFR_SPACExx";
                frb_append_placeholder(&dst, lit, cur->b[e1], cur->b[s2]);
                fr_append_capture(&dst, cur, ov, rc, 2);
                break;
            }
            case RK_NEARBY: {
                fr_append_capture(&dst, cur, ov, rc, 1);
                frb_append_placeholder(&dst, "xxFR_HYPHENxx", cur->b[ov[3]], cur->b[ov[2]]);
                fr_append_capture(&dst, cur, ov, rc, 2);
                frb_append_placeholder(&dst, "xxFR_HYPHENxx", cur->b[ov[5]], cur->b[ov[4]]);
                fr_append_capture(&dst, cur, ov, rc, 3);
                break;
            }
            case RK_SPACE2: {
                fr_append_capture(&dst, cur, ov, rc, 1);
                frb_append_placeholder(&dst, "xxFR_SPACExx", cur->b[ov[3]], cur->b[ov[2]]);
                fr_append_capture(&dst, cur, ov, rc, 2);
                frb_append_placeholder(&dst, "xxFR_SPACExx", cur->b[ov[5]], cur->b[ov[4]]);
                fr_append_capture(&dst, cur, ov, rc, 3);
                break;
            }
            case RK_SPACE0: {
                fr_append_capture(&dst, cur, ov, rc, 1);
                frb_append_placeholder(&dst, "xxFR_SPACE0xx", cur->b[ov[3]], cur->b[me]);
                break;
            }
        }
        pos = me > ms ? me : me + 1;
        if (me == ms) pos = ms + 1;
        if (pos > cur->len) break;
    }
    if (pos < cur->len) frb_append_range(&dst, cur, pos, cur->len);
    pcre2_match_data_free(md);
    frb_free(cur);
    *cur = dst;
    return 0;
}

static int fr_collapse_space0(fr_buf *cur) {
    static const char *lit = "xxFR_SPACE0xx";
    size_t ll = strlen(lit);
    if (!memmem(cur->s, cur->len, lit, ll)) return 0;
    fr_buf dst;
    memset(&dst, 0, sizeof(dst));
    if (frb_reserve(&dst, 32) != 0) return -1;
    dst.s[0] = '\0';
    dst.b[0] = cur->b[0];
    size_t pos = 0;
    while (pos < cur->len) {
        const char *hit = (const char *)memmem(cur->s + pos, cur->len - pos, lit, ll);
        if (!hit) break;
        size_t p = (size_t)(hit - cur->s);
        frb_append_range(&dst, cur, pos, p);
        frb_append_char_bound(&dst, " ", 1, cur->b[p], cur->b[p + ll]);
        pos = p + ll;
    }
    if (pos < cur->len) frb_append_range(&dst, cur, pos, cur->len);
    frb_free(cur);
    *cur = dst;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Tokenization helpers                                                */
/* ------------------------------------------------------------------ */

static int is_fr_word_char(uint32_t cp) {
    if (cp < 0x80) {
        if ((cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') ||
            (cp >= '0' && cp <= '9'))
            return 1;
        switch (cp) {
            case 0x24: case 0x26: case 0x25: case 0x40: case 0x5F: case 0x2D:
                return 1;
            default:
                return 0;
        }
    }
    if (ll_utf8_is_letter(cp)) return 1;
    if (cp >= 0x0300 && cp <= 0x036F) return 1;
    if (cp >= 0x2070 && cp <= 0x209F) return 1;
    switch (cp) {
        case 0x00A7: case 0x00A9: case 0x20AC: case 0x00A3: case 0x00A8:
        case 0x00B0: case 0x2030: case 0x2031: case 0xFFFD: case 0x00AD:
        case 0x00AC:
            return 1;
        default:
            return 0;
    }
}

static void fr_push_view(ll_raw_token_vec *out, const char *s, size_t len, const size_t *b) {
    if (!out || !s || len == 0) return;
    char *copy = (char *)malloc(len + 1);
    if (!copy) return;
    memcpy(copy, s, len);
    copy[len] = '\0';
    ll_raw_push_owned(out, copy, b[0], b[len]);
}

typedef struct {
    const char *s;
    size_t len;
    const size_t *b;
} fr_view;

static int fr_do_not_split_contains(const char *s) {
    static const char *list[] = {
        "mers-cov", "mcgraw-hill", "sars-cov-2", "sars-cov", "ph-metre", "ph-metres",
        "anti-ivg", "anti-uv", "anti-vih", "al-qa\xC3\xAF" "da", "c'est-\xC3\xA0-dire",
        "add-on", "add-ons", "rendez-vous", "garde-\xC3\xA0-vous", "chez-eux",
        "chez-moi", "chez-nous", "chez-soi", "chez-toi", "chez-vous", "m'as-tu-vu"
    };
    for (size_t i = 0; i < sizeof(list) / sizeof(list[0]); i++)
        if (strcmp(s, list[i]) == 0) return 1;
    return 0;
}

static char *fr_normalize_for_tag(const char *s, size_t len) {
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < len;) {
        if (i + 1 < len && (unsigned char)s[i] == 0xC2 && (unsigned char)s[i + 1] == 0xAD) {
            i += 2;
            continue;
        }
        if (i + 2 < len && (unsigned char)s[i] == 0xE2 && (unsigned char)s[i + 1] == 0x80 &&
            (unsigned char)s[i + 2] == 0x99) {
            out[o++] = '\'';
            i += 3;
            continue;
        }
        out[o++] = s[i++];
    }
    out[o] = '\0';
    return out;
}

static void fr_words_to_add(ll_language *lang, ll_raw_token_vec *out, fr_view v) {
    if (v.len == 0) return;
    const char *s = v.s;
    size_t len = v.len;
    int has_hyphen = memchr(s, '-', len) != NULL;
    if (!has_hyphen) {
        fr_push_view(out, s, len, v.b);
        return;
    }
    char *normalized = fr_normalize_for_tag(s, len);
    int keep = 0;
    if (normalized) {
        keep = ll_french_tag_is_tagged(lang, normalized);
        if (!keep) {
            char *lower = ll_utf8_tolower(normalized);
            if (lower) {
                keep = fr_do_not_split_contains(lower);
                free(lower);
            }
        }
        free(normalized);
    }
    if (keep) {
        fr_push_view(out, s, len, v.b);
        return;
    }
    size_t seg_start = 0;
    for (size_t i = 0; i < len; i++) {
        if (s[i] == '-') {
            if (i > seg_start) {
                fr_view seg = {s + seg_start, i - seg_start, v.b + seg_start};
                fr_push_view(out, seg.s, seg.len, seg.b);
            }
            fr_view hy = {"-", 1, v.b + i};
            fr_push_view(out, hy.s, hy.len, hy.b);
            seg_start = i + 1;
        }
    }
    if (seg_start < len) {
        fr_view seg = {s + seg_start, len - seg_start, v.b + seg_start};
        fr_push_view(out, seg.s, seg.len, seg.b);
    }
}

static size_t fr_cp_count_n(const char *s, size_t len) {
    size_t n = 0, i = 0;
    while (i < len) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(s + i, &cp);
        if (k == 0) break;
        i += k;
        n++;
    }
    return n;
}

static void fr_process_restored_token(ll_language *lang, ll_raw_token_vec *out, fr_buf *piece) {
    if (piece->len == 0) return;
    size_t off = 0, end = piece->len;
    while (off < end && fr_cp_count_n(piece->s + off, end - off) > 1 && piece->s[off] == '-') {
        fr_view hy = {"-", 1, piece->b + off};
        fr_push_view(out, hy.s, hy.len, hy.b);
        off++;
    }
    while (end > off && fr_cp_count_n(piece->s + off, end - off) > 1 &&
           piece->s[end - 1] == '-') {
        end--;
    }
    size_t trail_start = end;
    if (off < end) {
        fr_view core = {piece->s + off, end - off, piece->b + off};
        char *core_s = (char *)malloc(core.len + 1);
        if (!core_s) return;
        memcpy(core_s, core.s, core.len);
        core_s[core.len] = '\0';
        int matched = 0;
        call_once(&TR_ONCE, fr_tok_re_init);
        for (int pi = 0; pi < 7 && !matched; pi++) {
            pcre2_code *code = TR.pat[pi];
            if (!code) continue;
            pcre2_match_data *md = pcre2_match_data_create_from_pattern(code, NULL);
            if (!md) continue;
            int rc = pcre2_match(code, (PCRE2_SPTR)core_s, core.len, 0, 0, md, NULL);
            if (rc >= 0) {
                PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
                matched = 1;
                uint32_t ncap = TR.pat_ncap[pi];
                if (rc < (int)ncap + 1) {
                    /* Java group(i) for an unmatched group is null; skip. */
                }
                for (uint32_t g = 1; g <= ncap; g++) {
                    if ((int)g >= rc) continue;
                    PCRE2_SIZE a = ov[2 * g], b = ov[2 * g + 1];
                    if (a == PCRE2_UNSET || b == PCRE2_UNSET || b <= a) continue;
                    fr_view gv = {core_s + a, (size_t)(b - a), core.b + a};
                    fr_words_to_add(lang, out, gv);
                }
            }
            pcre2_match_data_free(md);
        }
        if (!matched) fr_words_to_add(lang, out, core);
        free(core_s);
    }
    for (size_t i = trail_start; i < piece->len; i++) {
        if (piece->s[i] == '-') {
            fr_view hy = {"-", 1, piece->b + i};
            fr_push_view(out, hy.s, hy.len, hy.b);
        }
    }
}

static void fr_restore_raw_token(const fr_buf *buf, size_t start, size_t end, fr_buf *piece) {
    memset(piece, 0, sizeof(*piece));
    if (frb_reserve(piece, end - start + 8) != 0) return;
    piece->s[0] = '\0';
    piece->b[0] = buf->b[start];
    static const struct {
        const char *lit;
        const char *ch;
        size_t ch_len;
    } qs[] = {
        {"xxFR_APOS_TYPEWxx", "'", 1},
        {"xxFR_APOS_TYPOGxx", "\xE2\x80\x99", 3},
        {"xxFR_HYPHENxx", "-", 1},
        {"xxFR_DECIMALPOINTxx", ".", 1},
        {"xxFR_DECIMALCOMMAxx", ",", 1},
        {"xxFR_SPACExx", " ", 1},
        {"xxFR_SPACE0xx", " ", 1},
    };
    size_t p = start;
    while (p < end) {
        int found = 0;
        for (size_t q = 0; q < sizeof(qs) / sizeof(qs[0]); q++) {
            size_t ll = strlen(qs[q].lit);
            if (p + ll <= end && memcmp(buf->s + p, qs[q].lit, ll) == 0) {
                frb_append_char_bound(piece, qs[q].ch, qs[q].ch_len, buf->b[p],
                                      buf->b[p + ll]);
                p += ll;
                found = 1;
                break;
            }
        }
        if (!found) {
            frb_append_byte(piece, buf->s[p], buf->b[p + 1]);
            p++;
        }
    }
}

int ll_french_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out) {
    memset(out, 0, sizeof(*out));
    if (!text) text = "";
    call_once(&TR_ONCE, fr_tok_re_init);
    size_t len = strlen(text);
    fr_buf buf;
    memset(&buf, 0, sizeof(buf));
    if (frb_reserve(&buf, len + 64) != 0) return -1;
    buf.s[0] = '\0';
    buf.b[0] = 0;
    /* replace U+2010/U+2011 with '-' */
    for (size_t i = 0; i < len;) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(text + i, &cp);
        if (k == 0) k = 1;
        if (cp == 0x2010 || cp == 0x2011) {
            frb_append_byte(&buf, '-', i + k);
        } else {
            if (frb_reserve(&buf, k) != 0) break;
            buf.b[buf.len] = i;
            for (size_t t = 0; t < k; t++) {
                buf.s[buf.len] = text[i + t];
                buf.len++;
                buf.b[buf.len] = i + k;
            }
            buf.s[buf.len] = '\0';
        }
        i += k;
    }
    fr_replace_pass(&buf, TR.typew, RK_TYPEW);
    fr_replace_pass(&buf, TR.typo, RK_TYPO);
    fr_replace_pass(&buf, TR.nearby, RK_NEARBY);
    fr_replace_pass(&buf, TR.hyphens, RK_HYPHENS);
    fr_replace_pass(&buf, TR.decpoint, RK_DECPOINT);
    fr_replace_pass(&buf, TR.deccomma, RK_DECCOMMA);
    fr_replace_pass(&buf, TR.space2, RK_SPACE2);
    fr_replace_pass(&buf, TR.space0, RK_SPACE0);
    fr_replace_pass(&buf, TR.space, RK_SPACE);
    fr_collapse_space0(&buf);

    /* Tokenize transformed buffer and restore/process tokens. */
    size_t i = 0;
    while (i < buf.len) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(buf.s + i, &cp);
        if (k == 0) {
            k = 1;
            cp = (unsigned char)buf.s[i];
        }
        size_t start = i;
        int wc = is_fr_word_char(cp);
        if (wc) {
            i += k;
            while (i < buf.len) {
                uint32_t c2 = 0;
                size_t k2 = ll_utf8_decode(buf.s + i, &c2);
                if (k2 == 0) break;
                if (!is_fr_word_char(c2)) break;
                i += k2;
            }
        } else {
            i += k;
        }
        size_t end = i;
        if (!wc && ll_utf8_is_space(cp)) continue;
        /* variation selector handling */
        if (i - start <= 4) {
            uint32_t vcp = 0;
            size_t vk = ll_utf8_decode(buf.s + start, &vcp);
            if (vk == end - start && vcp >= 0xFE00 && vcp <= 0xFE0F && out->n > 0) {
                ll_raw_token *prev = &out->items[out->n - 1];
                size_t pl = strlen(prev->text), tl = end - start;
                char *nt = (char *)realloc(prev->text, pl + tl + 1);
                if (nt) {
                    prev->text = nt;
                    memcpy(prev->text + pl, buf.s + start, tl);
                    prev->text[pl + tl] = '\0';
                    prev->end = buf.b[end];
                }
                continue;
            }
        }
        fr_buf piece;
        fr_restore_raw_token(&buf, start, end, &piece);
        fr_process_restored_token(lang, out, &piece);
        frb_free(&piece);
    }
    frb_free(&buf);
    ll_join_emails_and_urls(out);
    return 0;
}

int ll_french_prepare_token(ll_language *lang, const char *word, const char *prev, const char *next,
                            char **out_lookup, int *out_typo_apostrophe) {
    (void)lang;
    (void)prev;
    (void)next;
    *out_lookup = NULL;
    *out_typo_apostrophe = 0;
    if (!word) return 0;
    if (ll_utf8_len(word) > 1 && strstr(word, "\xE2\x80\x99")) {
        size_t len = strlen(word);
        char *out = (char *)malloc(len + 1);
        if (!out) return -1;
        size_t o = 0;
        for (size_t i = 0; i < len;) {
            if (i + 2 < len && (unsigned char)word[i] == 0xE2 && (unsigned char)word[i + 1] == 0x80 &&
                (unsigned char)word[i + 2] == 0x99) {
                out[o++] = '\'';
                i += 3;
            } else {
                out[o++] = word[i++];
            }
        }
        out[o] = '\0';
        *out_lookup = out;
        *out_typo_apostrophe = 1;
    }
    return 0;
}

/* French.prepareLineForSpeller */
char *ll_french_prepare_line(ll_language *lang, const char *line) {
    (void)lang;
    if (!line) return strdup("");
    if (strcmp(line, "Ho Chi Minh") == 0) return strdup("");
    /* Java: line.split("#") -> if parts.length == 0 return line */
    if (line[0] == '#' && line[1] == '\0') return strdup(line);
    const char *hash = strchr(line, '#');
    size_t before_len = hash ? (size_t)(hash - line) : strlen(line);
    char *before = strndup(line, before_len);
    if (!before) return NULL;
    /* split on [\t;] (String.split drops trailing empty parts) */
    size_t p0_start = 0, p0_end = before_len;
    char *sep = strpbrk(before, "\t;");
    int has_sep = sep != NULL;
    if (has_sep) {
        *sep = '\0';
        p0_end = (size_t)(sep - before);
        /* trim form (Java String.trim) */
        while (p0_start < p0_end && (unsigned char)before[p0_start] <= ' ') p0_start++;
        while (p0_end > p0_start && (unsigned char)before[p0_end - 1] <= ' ') p0_end--;
        char *tag = sep + 1;
        while (*tag && (unsigned char)*tag <= ' ') tag++;
        char *tage = tag;
        while (*tage && *tage != '\t' && *tage != ';' && *tage != '\r' && *tage != '\n') tage++;
        char *tag_end = tage;
        while (tag_end > tag && (unsigned char)tag_end[-1] <= ' ') tag_end--;
        *tag_end = '\0';
        int keep = tag[0] == 'Z' || tag[0] == 'N' || strcmp(tag, "A") == 0;
        if (!keep) {
            free(before);
            return strdup("");
        }
        char *res = strndup(before + p0_start, p0_end - p0_start);
        free(before);
        return res;
    }
    free(before);
    /* no separator: return line */
    return strdup(line);
}
