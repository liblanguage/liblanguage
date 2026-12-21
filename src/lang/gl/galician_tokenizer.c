#include "core/internal.h"
#include "core/utf8.h"

#include <stdlib.h>
#include <string.h>

/* Port of GalicianWordTokenizer (WordTokenizer subclass with SPLIT_CHARS and
 * number/date/ordinal protection). */

static const uint32_t gl_split_chars[] = {
    9, 10, 13, 32, 33, 34, 39, 40, 41, 42, 43, 44, 45, 46, 47, 58, 59, 60, 61, 62, 63,
    91, 92, 93, 96, 123, 125, 160, 161, 171, 183, 187, 191, 215, 247, 4447, 4448, 5760,
    8192, 8193, 8194, 8195, 8196, 8197, 8198, 8199, 8200, 8201, 8202, 8203, 8204, 8205,
    8206, 8207, 8211, 8212, 8213, 8216, 8217, 8220, 8221, 8222, 8230, 8232, 8233, 8234,
    8235, 8236, 8237, 8238, 8239, 8287, 8288, 8289, 8290, 8291, 8298, 8299, 8300, 8301,
    8302, 8303, 8712, 8713, 8714, 8715, 8716, 8717, 8727, 8743, 8744, 8745, 8746, 8770,
    8771, 8772, 8773, 8774, 8775, 8776, 8777, 8800, 8804, 8805, 8810, 8811, 12288, 12644,
    65279, 65440, 65529, 65530, 65531
};

static int is_gl_split_char(uint32_t cp) {
    size_t lo = 0, hi = sizeof(gl_split_chars) / sizeof(gl_split_chars[0]);
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (gl_split_chars[mid] == cp) return 1;
        if (gl_split_chars[mid] < cp) lo = mid + 1;
        else hi = mid;
    }
    return 0;
}

static int is_digit_byte(char c) { return c >= '0' && c <= '9'; }

static int is_java_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}

/* Single-byte placeholders for protected characters. They are not in
 * SPLIT_CHARS and are restored to the original characters in token text. */
#define PH_COMMA '\x01'
#define PH_SPACE '\x02'
#define PH_DOT   '\x03'
#define PH_COLON '\x04'

static char restore_placeholder(char c) {
    switch (c) {
        case PH_COMMA: return ',';
        case PH_SPACE: return ' ';
        case PH_DOT: return '.';
        case PH_COLON: return ':';
        default: return c;
    }
}

/* Java Pattern.replaceAll for DECIMAL_COMMA_PATTERN = ([\d]),([\d]). */
static void protect_decimal_commas(char *s, size_t len) {
    size_t i = 0;
    while (i + 2 < len) {
        if (is_digit_byte(s[i]) && s[i + 1] == ',' && is_digit_byte(s[i + 2])) {
            s[i + 1] = PH_COMMA;
            i += 3;
        } else {
            i++;
        }
    }
}

/* Java Pattern.replaceAll for DATE_PATTERN; rebuilds buffer and boundary map
 * because the yyyy-mm-dd alternative shrinks to two placeholder dots. */
static void protect_dates(const char *in, const size_t *bnd, size_t len,
                          char **out, size_t **out_bnd, size_t *out_len) {
    size_t cap = len * 2 + 16, o = 0;
    char *buf = (char *)malloc(cap);
    size_t *nb = (size_t *)malloc((cap + 1) * sizeof(size_t));
    if (!buf || !nb) {
        free(buf);
        free(nb);
        *out = NULL;
        *out_bnd = NULL;
        *out_len = 0;
        return;
    }
    nb[0] = bnd[0];
    size_t i = 0;
    while (i < len) {
        if (o + 16 > cap) {
            cap *= 2;
            buf = (char *)realloc(buf, cap);
            nb = (size_t *)realloc(nb, (cap + 1) * sizeof(size_t));
        }
        int matched = 0;
        /* alt1: dd.mm.yyyy */
        if (i + 10 <= len && is_digit_byte(in[i]) && is_digit_byte(in[i + 1]) &&
            in[i + 2] == '.' && is_digit_byte(in[i + 3]) && is_digit_byte(in[i + 4]) &&
            in[i + 5] == '.' && is_digit_byte(in[i + 6]) && is_digit_byte(in[i + 7]) &&
            is_digit_byte(in[i + 8]) && is_digit_byte(in[i + 9])) {
            for (size_t k = 0; k < 10; k++) {
                buf[o] = (in[i + k] == '.') ? PH_DOT : in[i + k];
                nb[o + 1] = bnd[i + k + 1];
                o++;
            }
            i += 10;
            matched = 1;
        }
        /* alt2: yyyy.mm.dd */
        if (!matched && i + 10 <= len && is_digit_byte(in[i]) && is_digit_byte(in[i + 1]) &&
            is_digit_byte(in[i + 2]) && is_digit_byte(in[i + 3]) && in[i + 4] == '.' &&
            is_digit_byte(in[i + 5]) && is_digit_byte(in[i + 6]) && in[i + 7] == '.' &&
            is_digit_byte(in[i + 8]) && is_digit_byte(in[i + 9])) {
            for (size_t k = 0; k < 10; k++) {
                buf[o] = (in[i + k] == '.') ? PH_DOT : in[i + k];
                nb[o + 1] = bnd[i + k + 1];
                o++;
            }
            i += 10;
            matched = 1;
        }
        /* alt3: yyyy-mm-dd -> replacement "$1.$2.$3" has empty groups 1-3,
         * producing two placeholder dots in LanguageTool. */
        if (!matched && i + 10 <= len && is_digit_byte(in[i]) && is_digit_byte(in[i + 1]) &&
            is_digit_byte(in[i + 2]) && is_digit_byte(in[i + 3]) && in[i + 4] == '-' &&
            is_digit_byte(in[i + 5]) && is_digit_byte(in[i + 6]) && in[i + 7] == '-' &&
            is_digit_byte(in[i + 8]) && is_digit_byte(in[i + 9])) {
            buf[o] = PH_DOT;
            nb[o + 1] = bnd[i];
            o++;
            buf[o] = PH_DOT;
            nb[o + 1] = bnd[i + 10];
            o++;
            i += 10;
            matched = 1;
        }
        if (!matched) {
            buf[o] = in[i];
            nb[o + 1] = bnd[i + 1];
            o++;
            i++;
        }
    }
    buf[o] = '\0';
    *out = buf;
    *out_bnd = nb;
    *out_len = o;
}

/* Java Pattern.replaceAll for DOTTED_NUMBERS_PATTERN = ([\d])\.([\d]). */
static void protect_dotted_numbers(char *s, size_t len) {
    size_t i = 0;
    while (i + 2 < len) {
        if (is_digit_byte(s[i]) && s[i + 1] == '.' && is_digit_byte(s[i + 2])) {
            s[i + 1] = PH_DOT;
            i += 3;
        } else {
            i++;
        }
    }
}

/* Java Pattern.replaceAll for DOTTED_ORDINALS_PATTERN = ([\d])\.([aoªº][sˢ]?). */
static void protect_dotted_ordinals(char *s, size_t len) {
    size_t i = 0;
    while (i + 2 < len) {
        if (!is_digit_byte(s[i]) || s[i + 1] != '.') {
            i++;
            continue;
        }
        size_t p = i + 2;
        uint32_t cp = 0;
        size_t n = ll_utf8_decode(s + p, &cp);
        if (n == 0 || !(cp == 'a' || cp == 'A' || cp == 'o' || cp == 'O' ||
                        cp == 0x00AA || cp == 0x00BA)) {
            i++;
            continue;
        }
        p += n;
        if (p < len) {
            if (s[p] == 's' || s[p] == 'S') {
                p++;
            } else if ((unsigned char)s[p] == 0xCB && p + 1 < len && (unsigned char)s[p + 1] == 0xA2) {
                p += 2; /* U+02E2 MODIFIER LETTER SMALL S */
            }
        }
        s[i + 1] = PH_DOT;
        i = p;
    }
}

/* Java Pattern.replaceAll for DECIMAL_SPACE_PATTERN:
 * (?<=^|[\s(])\d{1,3}( [\d]{3})+(?=[\s(]|$). */
static void protect_spaced_numbers(char *s, size_t len) {
    size_t i = 0;
    while (i < len) {
        if (is_digit_byte(s[i])) {
            int boundary_before = (i == 0) || is_java_space(s[i - 1]) || s[i - 1] == '(';
            if (boundary_before) {
                size_t p = i;
                size_t nd = 0;
                while (p < len && is_digit_byte(s[p]) && nd < 3) {
                    p++;
                    nd++;
                }
                size_t groups = 0;
                while (p + 4 <= len && s[p] == ' ' && is_digit_byte(s[p + 1]) &&
                       is_digit_byte(s[p + 2]) && is_digit_byte(s[p + 3])) {
                    p += 4;
                    groups++;
                }
                if (groups > 0) {
                    int boundary_after = (p == len) || is_java_space(s[p]) || s[p] == '(';
                    if (boundary_after) {
                        for (size_t k = i; k < p; k++)
                            if (s[k] == ' ') s[k] = PH_SPACE;
                        i = p;
                        continue;
                    }
                }
            }
        }
        i++;
    }
}

/* Java Pattern.replaceAll for COLON_NUMBERS_PATTERN = ([\d]):([\d]). */
static void protect_colon_numbers(char *s, size_t len) {
    size_t i = 0;
    while (i + 2 < len) {
        if (is_digit_byte(s[i]) && s[i + 1] == ':' && is_digit_byte(s[i + 2])) {
            s[i + 1] = PH_COLON;
            i += 3;
        } else {
            i++;
        }
    }
}

static void push_token_from_buf(ll_raw_token_vec *out, const char *buf, size_t start, size_t end,
                                const size_t *bnd) {
    size_t n = end - start;
    char *text = (char *)malloc(n + 1);
    if (!text) return;
    for (size_t k = 0; k < n; k++) text[k] = restore_placeholder(buf[start + k]);
    text[n] = '\0';
    ll_raw_push_owned(out, text, bnd[start], bnd[end]);
}

int ll_galician_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out) {
    (void)lang;
    memset(out, 0, sizeof(*out));
    size_t len = strlen(text);
    char *buf = (char *)malloc(len + 1);
    size_t *bnd = (size_t *)malloc((len + 1) * sizeof(size_t));
    if (!buf || !bnd) {
        free(buf);
        free(bnd);
        return -1;
    }
    memcpy(buf, text, len + 1);
    for (size_t i = 0; i <= len; i++) bnd[i] = i;

    protect_decimal_commas(buf, len);

    const char *dot = strchr(buf, '.');
    int dot_inside = dot != NULL && (size_t)(dot - buf) < len - 1;
    if (dot_inside) {
        char *dbuf = NULL;
        size_t *dbnd = NULL, dlen = 0;
        protect_dates(buf, bnd, len, &dbuf, &dbnd, &dlen);
        if (dbuf && dbnd) {
            free(buf);
            free(bnd);
            buf = dbuf;
            bnd = dbnd;
            len = dlen;
        } else {
            free(dbuf);
            free(dbnd);
        }
        protect_dotted_numbers(buf, len);
        protect_dotted_ordinals(buf, len);
    }
    protect_spaced_numbers(buf, len);
    protect_colon_numbers(buf, len);

    size_t i = 0;
    while (i < len) {
        uint32_t cp = 0;
        size_t sz = ll_utf8_decode(buf + i, &cp);
        if (sz == 0) break;
        if (is_gl_split_char(cp)) {
            if (!ll_utf8_is_space(cp))
                push_token_from_buf(out, buf, i, i + sz, bnd);
            i += sz;
            continue;
        }
        size_t start = i;
        while (i < len) {
            uint32_t c = 0;
            size_t cs = ll_utf8_decode(buf + i, &c);
            if (cs == 0) break;
            if (is_gl_split_char(c)) break;
            i += cs;
        }
        push_token_from_buf(out, buf, start, i, bnd);
    }
    free(buf);
    free(bnd);
    ll_join_emails_and_urls(out);
    return 0;
}

static char *normalize_apostrophe_gl(const char *s) {
    size_t n = strlen(s);
    char *out = (char *)malloc(n + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < n;) {
        if ((unsigned char)s[i] == 0xE2 && i + 2 < n && (unsigned char)s[i + 1] == 0x80 &&
            (unsigned char)s[i + 2] == 0x99) {
            out[o++] = '\'';
            i += 3;
        } else {
            out[o++] = s[i++];
        }
    }
    out[o] = '\0';
    return out;
}

int ll_galician_prepare_token(ll_language *lang, const char *word, const char *prev, const char *next,
                              char **out_lookup, int *out_typo_apostrophe) {
    (void)lang;
    (void)prev;
    (void)next;
    *out_lookup = NULL;
    *out_typo_apostrophe = 0;
    if (!word) return 0;
    if (ll_utf8_len(word) > 1 && strstr(word, "\xE2\x80\x99")) {
        *out_lookup = normalize_apostrophe_gl(word);
        if (!*out_lookup) return -1;
        *out_typo_apostrophe = 1;
    }
    return 0;
}
