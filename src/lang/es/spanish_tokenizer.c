#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static int is_spanish_word_char(uint32_t r) {
    if (ll_utf8_is_letter(r) || (r >= '0' && r <= '9')) return 1;
    if (r >= 0x0300 && r <= 0x036F) return 1;
    if (r >= 0x2070 && r <= 0x209F) return 1;
    switch (r) {
        case 0x00A7: case 0x00A9: case '@': case 0x20AC: case 0x00A3: case '$': case '_':
        case 0x00B7: case '-': case 0x00A8: case 0x00B0: case '%': case 0x2030: case 0x2031:
        case '&': case 0xFFFD: case 0x00AD: case 0x00AC:
            return 1;
    }
    return 0;
}

static int is_ascii_digit(uint32_t r) { return r >= '0' && r <= '9'; }

static int prev_rune(const char *text, size_t start, size_t i, uint32_t *out) {
    if (i <= start) return 0;
    size_t p = i - 1;
    while (p > start && ((unsigned char)text[p] & 0xC0) == 0x80) p--;
    ll_utf8_decode(text + p, out);
    return 1;
}

/* Case-insensitive prefix match for ASCII/UTF-8 ordinal suffixes. */
static size_t match_ordinal_suffix(const char *text, size_t pos, size_t len) {
    static const char *sufs[] = {"er", "os", "as", "º", "ª", "o", "a"};
    for (size_t k = 0; k < sizeof(sufs) / sizeof(sufs[0]); k++) {
        const char *suf = sufs[k];
        size_t sl = strlen(suf);
        if (pos + sl > len) continue;
        int ok = 1;
        for (size_t j = 0; j < sl; j++) {
            unsigned char a = (unsigned char)text[pos + j];
            unsigned char b = (unsigned char)suf[j];
            if (a >= 'A' && a <= 'Z') a = (unsigned char)(a - 'A' + 'a');
            if (a != b) {
                ok = 0;
                break;
            }
        }
        if (!ok) continue;
        size_t after = pos + sl;
        if (after < len) {
            uint32_t r;
            ll_utf8_decode(text + after, &r);
            if (ll_utf8_is_letter(r) || ll_utf8_is_digit(r) || r == '_') continue;
        }
        return sl;
    }
    return 0;
}

static int hyphen_word_kept(ll_tagger *tagger, const char *tok) {
    /* Remove soft hyphen U+00AD and normalise typographic apostrophe. */
    size_t len = strlen(tok);
    char *clean = (char *)malloc(len + 1);
    if (!clean) return 0;
    size_t o = 0;
    for (size_t i = 0; i < len;) {
        if (i + 1 < len && (unsigned char)tok[i] == 0xC2 && (unsigned char)tok[i + 1] == 0xAD) {
            i += 2;
            continue;
        }
        if (i + 2 < len && (unsigned char)tok[i] == 0xE2 && (unsigned char)tok[i + 1] == 0x80 &&
            (unsigned char)tok[i + 2] == 0x99) {
            clean[o++] = '\'';
            i += 3;
            continue;
        }
        clean[o++] = tok[i++];
    }
    clean[o] = '\0';
    int kept = 0;
    ll_reading *rs = NULL;
    size_t n = 0;
    if (ll_tagger_tag_word(tagger, clean, &rs, &n) == 0) {
        for (size_t i = 0; i < n; i++) {
            if (rs[i].pos && rs[i].pos[0]) {
                kept = 1;
                break;
            }
        }
        ll_readings_free(rs, n);
    }
    free(clean);
    if (kept) return 1;
    char *lower = ll_utf8_tolower(tok);
    if (!lower) return 0;
    static const char *special[] = {"mers-cov", "mcgraw-hill", "sars-cov-2", "sars-cov",
                                    "ph-metre", "ph-metres"};
    for (size_t i = 0; i < sizeof(special) / sizeof(special[0]); i++) {
        if (strcmp(lower, special[i]) == 0) {
            free(lower);
            return 1;
        }
    }
    free(lower);
    return 0;
}

typedef struct {
    size_t start, end;
} span;

int ll_spanish_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out) {
    memset(out, 0, sizeof(*out));
    ll_tagger *tagger = lang ? &lang->tagger : NULL;
    size_t len = strlen(text);
    /* Scan directly on original text, treating U+2010/U+2011 as hyphen word chars. */
    size_t i = 0;
    while (i < len) {
        uint32_t r;
        size_t sz = ll_utf8_decode(text + i, &r);
        if (sz == 0) break;
        int is_hyphen_unicode = (r == 0x2010 || r == 0x2011);
        if (is_spanish_word_char(r) || is_hyphen_unicode) {
            size_t start = i;
            int all_digits = 1;
            int last_protected = 0;
            char *token_buf = (char *)malloc(len - start + 1);
            size_t tlen = 0;
            if (!token_buf) {
                return -1;
            }
            while (i < len) {
                size_t rsz = ll_utf8_decode(text + i, &r);
                if (rsz == 0) break;
                int r_hyphen = (r == 0x2010 || r == 0x2011);
                if (is_spanish_word_char(r) || r_hyphen) {
                    if (!is_ascii_digit(r)) all_digits = 0;
                    last_protected = 0;
                    if (r_hyphen) {
                        token_buf[tlen++] = '-';
                    } else {
                        memcpy(token_buf + tlen, text + i, rsz);
                        tlen += rsz;
                    }
                    i += rsz;
                    continue;
                }
                if ((r == '.' || r == ',') && !last_protected && i > start && i + 1 < len) {
                    uint32_t prev = 0, next = 0;
                    prev_rune(text, start, i, &prev);
                    size_t nsz = ll_utf8_decode(text + i + 1, &next);
                    if (is_ascii_digit(prev) && is_ascii_digit(next)) {
                        all_digits = 0;
                        token_buf[tlen++] = (char)r;
                        memcpy(token_buf + tlen, text + i + 1, nsz);
                        tlen += nsz;
                        i += rsz + nsz;
                        last_protected = 1;
                        continue;
                    }
                }
                if (r == '.' && all_digits && i > start) {
                    size_t n = match_ordinal_suffix(text, i + 1, len);
                    if (n > 0) {
                        all_digits = 0;
                        token_buf[tlen++] = '.';
                        memcpy(token_buf + tlen, text + i + 1, n);
                        tlen += n;
                        i += rsz + n;
                        continue;
                    }
                }
                break;
            }
            token_buf[tlen] = '\0';
            ll_raw_push_owned(out, token_buf, start, i);
            continue;
        }
        if (ll_utf8_is_space(r)) {
            i += sz;
            continue;
        }
        ll_raw_push_n(out, text + i, sz, i, i + sz);
        i += sz;
    }
    /* Variation selectors attach to the previous token. */
    ll_raw_token_vec with_vs = {0};
    for (size_t k = 0; k < out->n; k++) {
        ll_raw_token *t = &out->items[k];
        uint32_t r;
        size_t sz = ll_utf8_decode(t->text, &r);
        if (with_vs.n > 0 && sz == strlen(t->text) && sz > 1 && r >= 0xFE00 && r <= 0xFE0F) {
            ll_raw_token *prev = &with_vs.items[with_vs.n - 1];
            size_t pl = strlen(prev->text), tl = strlen(t->text);
            char *nt = (char *)realloc(prev->text, pl + tl + 1);
            if (nt) {
                prev->text = nt;
                memcpy(prev->text + pl, t->text, tl + 1);
                prev->end = t->end;
            }
            free(t->text);
        } else {
            ll_raw_push_owned(&with_vs, t->text, t->start, t->end);
        }
    }
    free(out->items);
    *out = with_vs;
    /* Hyphen splitting. */
    ll_raw_token_vec split = {0};
    for (size_t k = 0; k < out->n; k++) {
        ll_raw_token t = out->items[k];
        if (!strchr(t.text, '-') || hyphen_word_kept(tagger, t.text)) {
            ll_raw_push_owned(&split, t.text, t.start, t.end);
            continue;
        }
        /* src follows j in the text, where U+2010 and U+2011 have three bytes. */
        size_t seg_start = 0, seg_src = t.start, src = t.start, tl = strlen(t.text);
        for (size_t j = 0; j < tl; j++) {
            if (t.text[j] != '-') {
                src++;
                continue;
            }
            if (j > seg_start) ll_raw_push_n(&split, t.text + seg_start, j - seg_start, seg_src, src);
            size_t hyphen = text[src] == '-' ? 1 : 3;
            ll_raw_push_n(&split, "-", 1, src, src + hyphen);
            src += hyphen;
            seg_start = j + 1;
            seg_src = src;
        }
        if (seg_start < tl) ll_raw_push_n(&split, t.text + seg_start, tl - seg_start, seg_src, t.end);
        free(t.text);
    }
    free(out->items);
    *out = split;
    ll_join_emails_and_urls(out);
    return 0;
}

static char *normalize_apostrophe_es(const char *word) {
    size_t len = strlen(word);
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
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
    return out;
}

int ll_spanish_prepare_token(ll_language *lang, const char *word, const char *prev, const char *next,
                             char **out_lookup, int *out_typo_apostrophe) {
    (void)lang;
    *out_lookup = NULL;
    *out_typo_apostrophe = 0;
    if (!word) return 0;
    const char *pv = prev ? prev : "";
    const char *nx = next ? next : "";
    int cond = ll_utf8_len(word) > 1 || ll_utf8_equal_fold(pv, "l") || ll_utf8_equal_fold(pv, "d") ||
               ll_utf8_equal_fold(nx, "s");
    if (cond && strstr(word, "’")) {
        *out_lookup = normalize_apostrophe_es(word);
        *out_typo_apostrophe = 1;
    }
    return 0;
}

static const char *spanish_abbreviations[] = {
    "sr", "sra", "sres", "sras", "srta", "dr", "dra", "ud", "uds", "vd", "vds", "etc", "ej", "p.ej",
    "núm", "núms", "num", "nums", "art", "arts", "cap", "caps", "pág", "págs", "pag", "pags", "av",
    "avda", "avd", "tel", "teléf", "tfno", "fax", "cía", "cia", "dpto", "depto", "apdo", "izq", "dcha",
    "aprox", "máx", "mín", "ee", "uu", "ee.uu", "ee.uu.", "a.c", "d.c", "lcdo", "lcda", "lic", "ing",
    "prof", "gral", "cnel", "tte", "sgto", "excmo", "ilmo", "d", "dña", "dn", "mons", "pbro", "rvdo",
    "sto", "sta", "sn", "vto", "bto", "fr", "hno", "hna", "vs", "vol", "vols", "ed", "eds", "coord",
    "dir", "adm", "admón", "arq", "abg", "ss", "ss.aa", "rte", "soc", "gob", "pdte", "pdta", "ene",
    "feb", "mar", "abr", "may", "jun", "jul", "ago", "sep", "set", "oct", "nov", "dic", "lun", "mié",
    "jue", "vie", "sáb", "dom", NULL};

int ll_spanish_is_abbreviation(ll_language *lang, const char *word) {
    (void)lang;
    if (!word || !*word) return 0;
    char *lower = ll_utf8_tolower(word);
    if (!lower) return 0;
    int found = 0;
    for (size_t i = 0; spanish_abbreviations[i]; i++) {
        if (strcmp(lower, spanish_abbreviations[i]) == 0) {
            found = 1;
            break;
        }
    }
    if (!found && ll_utf8_len(word) == 1) {
        uint32_t r;
        ll_utf8_decode(word, &r);
        if (ll_utf8_is_letter(r)) found = 1;
    }
    free(lower);
    return found;
}
