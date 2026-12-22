#include "core/utf8.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "utf8proc.h"

int ll_utf8_validate(const char *s, size_t n) {
    if (!s) return n == 0;
    const unsigned char *p = (const unsigned char *)s;
    size_t i = 0;
    while (i < n) {
        unsigned char c = p[i];
        if (c < 0x80) {
            i++;
            continue;
        }
        size_t need;
        uint32_t cp, min;
        if ((c & 0xE0) == 0xC0) {
            need = 1;
            cp = c & 0x1Fu;
            min = 0x80;
        } else if ((c & 0xF0) == 0xE0) {
            need = 2;
            cp = c & 0x0Fu;
            min = 0x800;
        } else if ((c & 0xF8) == 0xF0) {
            need = 3;
            cp = c & 0x07u;
            min = 0x10000;
        } else {
            return 0;
        }
        if (i + need >= n) return 0;
        for (size_t k = 1; k <= need; k++) {
            unsigned char b = p[i + k];
            if ((b & 0xC0) != 0x80) return 0;
            cp = (cp << 6) | (b & 0x3Fu);
        }
        if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return 0;
        i += need + 1;
    }
    return 1;
}

size_t ll_utf8_decode(const char *s, uint32_t *cp) {
    unsigned char c0 = (unsigned char)s[0];
    if (c0 < 0x80) {
        if (cp) *cp = c0;
        return c0 ? 1 : 0;
    }
    utf8proc_int32_t c = 0;
    utf8proc_ssize_t n = utf8proc_iterate((const utf8proc_uint8_t *)s, -1, &c);
    if (n <= 0) {
        if (cp) *cp = c0;
        return 1;
    }
    if (cp) *cp = (uint32_t)c;
    return (size_t)n;
}

size_t ll_utf8_encode(uint32_t cp, char *buf) {
    if (cp < 0x80) {
        buf[0] = (char)cp;
        return 1;
    }
    utf8proc_ssize_t n = utf8proc_encode_char((utf8proc_int32_t)cp, (utf8proc_uint8_t *)buf);
    if (n <= 0) {
        buf[0] = (char)cp;
        return 1;
    }
    return (size_t)n;
}

size_t ll_utf8_len(const char *s) {
    size_t count = 0;
    while (*s) {
        uint32_t cp;
        size_t n = ll_utf8_decode(s, &cp);
        if (n == 0) break;
        s += n;
        count++;
    }
    return count;
}

size_t ll_utf8_len_n(const char *s, size_t n) {
    size_t count = 0, i = 0;
    while (i < n && s[i]) {
        uint32_t cp;
        size_t k = ll_utf8_decode(s + i, &cp);
        if (k == 0) break;
        i += k;
        count++;
    }
    return count;
}

static char *map_string(const char *s, utf8proc_option_t opts) {
    if (!s) return NULL;
    utf8proc_uint8_t *out = NULL;
    utf8proc_ssize_t n = utf8proc_map((const utf8proc_uint8_t *)s, (utf8proc_ssize_t)strlen(s), &out,
                                      (utf8proc_option_t)(UTF8PROC_STABLE | opts));
    if (n < 0) {
        free(out);
        return strdup(s);
    }
    char *r = (char *)malloc((size_t)n + 1);
    if (!r) {
        free(out);
        return NULL;
    }
    memcpy(r, out, (size_t)n);
    r[n] = '\0';
    free(out);
    return r;
}

char *ll_utf8_tolower(const char *s) {
    /* Use per-codepoint lowercasing to mirror Go strings.ToLower (no full case folding). */
    size_t cap = strlen(s) * 4 + 8, len = 0;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    const char *p = s;
    while (*p) {
        unsigned char c0 = (unsigned char)*p;
        char buf[8];
        size_t m;
        size_t n;
        if (c0 < 0x80) {
            buf[0] = (char)((c0 >= 'A' && c0 <= 'Z') ? c0 + 32 : c0);
            m = 1;
            n = 1;
        } else {
            uint32_t cp;
            n = ll_utf8_decode(p, &cp);
            if (n == 0) break;
            utf8proc_int32_t lc = utf8proc_tolower((utf8proc_int32_t)cp);
            m = ll_utf8_encode((uint32_t)lc, buf);
        }
        if (len + m + 1 > cap) {
            cap = (len + m + 1) * 2;
            char *tmp = (char *)realloc(out, cap);
            if (!tmp) {
                free(out);
                return NULL;
            }
            out = tmp;
        }
        memcpy(out + len, buf, m);
        len += m;
        p += n;
    }
    out[len] = '\0';
    return out;
}

char *ll_utf8_toupper(const char *s) {
    size_t cap = strlen(s) * 4 + 8, len = 0;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    const char *p = s;
    while (*p) {
        unsigned char c0 = (unsigned char)*p;
        char buf[8];
        size_t m;
        size_t n;
        if (c0 < 0x80) {
            buf[0] = (char)((c0 >= 'a' && c0 <= 'z') ? c0 - 32 : c0);
            m = 1;
            n = 1;
        } else {
            uint32_t cp;
            n = ll_utf8_decode(p, &cp);
            if (n == 0) break;
            utf8proc_int32_t uc = utf8proc_toupper((utf8proc_int32_t)cp);
            m = ll_utf8_encode((uint32_t)uc, buf);
        }
        if (len + m + 1 > cap) {
            cap = (len + m + 1) * 2;
            char *tmp = (char *)realloc(out, cap);
            if (!tmp) {
                free(out);
                return NULL;
            }
            out = tmp;
        }
        memcpy(out + len, buf, m);
        len += m;
        p += n;
    }
    out[len] = '\0';
    return out;
}

char *ll_utf8_casefold(const char *s) {
    size_t n = strlen(s);
    int ascii = 1;
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)s[i] >= 0x80) { ascii = 0; break; }
    if (ascii) {
        char *out = (char *)malloc(n + 1);
        if (!out) return NULL;
        for (size_t i = 0; i < n; i++) {
            unsigned char c = (unsigned char)s[i];
            out[i] = (char)((c >= 'A' && c <= 'Z') ? c + 32 : c);
        }
        out[n] = '\0';
        return out;
    }
    return map_string(s, UTF8PROC_CASEFOLD);
}

static char *change_first_char_case(const char *s, int upper) {
    if (!s || !*s) return s ? strdup("") : NULL;
    size_t pos = 0, len = strlen(s);
    /* Find the start of the last UTF-8 character. */
    size_t last = len - 1;
    while (last > 0 && ((unsigned char)s[last] & 0xC0) == 0x80) last--;
    while (pos < last) {
        uint32_t cp;
        size_t n = ll_utf8_decode(s + pos, &cp);
        if (n == 0) break;
        if (ll_utf8_is_letter(cp) || ll_utf8_is_digit(cp)) break;
        pos += n;
    }
    uint32_t cp;
    size_t n = ll_utf8_decode(s + pos, &cp);
    if (n == 0) return strdup(s);
    utf8proc_int32_t changed = upper ? utf8proc_toupper((utf8proc_int32_t)cp)
                                     : utf8proc_tolower((utf8proc_int32_t)cp);
    char buf[8];
    size_t m = ll_utf8_encode((uint32_t)changed, buf);
    size_t rest = strlen(s + pos + n);
    char *out = (char *)malloc(pos + m + rest + 1);
    if (!out) return NULL;
    memcpy(out, s, pos);
    memcpy(out + pos, buf, m);
    memcpy(out + pos + m, s + pos + n, rest + 1);
    return out;
}

char *ll_utf8_upper_first(const char *s) {
    return change_first_char_case(s, 1);
}

char *ll_utf8_lower_first(const char *s) {
    return change_first_char_case(s, 0);
}

int ll_utf8_equal_fold(const char *a, const char *b) {
    if (a == b) return 1;
    if (!a || !b) return 0;
    const unsigned char *pa = (const unsigned char *)a;
    const unsigned char *pb = (const unsigned char *)b;
    while (*pa && *pb) {
        unsigned char ca = *pa, cb = *pb;
        if (ca >= 0x80 || cb >= 0x80) goto slow;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return 0;
        pa++;
        pb++;
    }
    if (*pa || *pb) return 0;
    return 1;
slow:
    {
        char *fa = ll_utf8_casefold(a);
        char *fb = ll_utf8_casefold(b);
        int eq = fa && fb && strcmp(fa, fb) == 0;
        free(fa);
        free(fb);
        return eq;
    }
}

int ll_utf8_is_upper(uint32_t cp) {
    if (cp < 0x80) return cp >= 'A' && cp <= 'Z';
    utf8proc_category_t cat = utf8proc_category((utf8proc_int32_t)cp);
    return cat == UTF8PROC_CATEGORY_LU || cat == UTF8PROC_CATEGORY_LT;
}
int ll_utf8_is_lower(uint32_t cp) {
    if (cp < 0x80) return cp >= 'a' && cp <= 'z';
    if (cp == 0xAA || cp == 0xBA) return 1; /* ª and º: Other_Lowercase, as in Java */
    return utf8proc_category((utf8proc_int32_t)cp) == UTF8PROC_CATEGORY_LL;
}
int ll_utf8_is_letter(uint32_t cp) {
    if (cp < 0x80) return (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z');
    utf8proc_category_t cat = utf8proc_category((utf8proc_int32_t)cp);
    return cat >= UTF8PROC_CATEGORY_LU && cat <= UTF8PROC_CATEGORY_LO;
}
int ll_utf8_is_digit(uint32_t cp) {
    if (cp < 0x80) return cp >= '0' && cp <= '9';
    return utf8proc_category((utf8proc_int32_t)cp) == UTF8PROC_CATEGORY_ND;
}
int ll_utf8_is_space(uint32_t cp) {
    if (cp < 0x80) return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == '\v' || cp == '\f';
    return utf8proc_category((utf8proc_int32_t)cp) == UTF8PROC_CATEGORY_ZS ||
           cp == 0x85 || cp == 0x2028 || cp == 0x2029;
}

int ll_utf8_is_punctuation(uint32_t cp) {
    if (cp < 0x80) {
        return (cp >= '!' && cp <= '/') || (cp >= ':' && cp <= '@') ||
               (cp >= '[' && cp <= '`') || (cp >= '{' && cp <= '~');
    }
    utf8proc_category_t cat = utf8proc_category((utf8proc_int32_t)cp);
    return cat == UTF8PROC_CATEGORY_PC || cat == UTF8PROC_CATEGORY_PD ||
           cat == UTF8PROC_CATEGORY_PS || cat == UTF8PROC_CATEGORY_PE ||
           cat == UTF8PROC_CATEGORY_PI || cat == UTF8PROC_CATEGORY_PF ||
           cat == UTF8PROC_CATEGORY_PO;
}

int ll_utf8_is_symbol(uint32_t cp) {
    if (cp < 0x80) {
        return cp == '$' || cp == '+' || cp == '<' || cp == '=' || cp == '>' ||
               cp == '^' || cp == '`' || cp == '|' || cp == '~';
    }
    utf8proc_category_t cat = utf8proc_category((utf8proc_int32_t)cp);
    return cat == UTF8PROC_CATEGORY_SM || cat == UTF8PROC_CATEGORY_SC ||
           cat == UTF8PROC_CATEGORY_SK || cat == UTF8PROC_CATEGORY_SO;
}

int ll_is_all_uppercase(const char *s) {
    const char *p = s;
    while (*p) {
        uint32_t cp;
        size_t n = ll_utf8_decode(p, &cp);
        if (n == 0) break;
        if (ll_utf8_is_letter(cp) && ll_utf8_is_lower(cp)) return 0;
        p += n;
    }
    return 1;
}

int ll_is_capitalized_word(const char *s) {
    if (!s || !*s) return 0;
    uint32_t cp;
    size_t n = ll_utf8_decode(s, &cp);
    if (!ll_utf8_is_upper(cp)) return 0;
    const char *p = s + n;
    while (*p) {
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0) break;
        if (ll_utf8_is_letter(cp) && !ll_utf8_is_lower(cp)) return 0;
        p += k;
    }
    return 1;
}

int ll_is_not_all_lowercase(const char *s) {
    const char *p = s;
    while (*p) {
        uint32_t cp;
        size_t n = ll_utf8_decode(p, &cp);
        if (n == 0) break;
        if (ll_utf8_is_letter(cp) && !ll_utf8_is_lower(cp)) return 1;
        p += n;
    }
    return 0;
}

int ll_is_mixed_case_word(const char *s) {
    return !ll_is_all_uppercase(s) && !ll_is_capitalized_word(s) && ll_is_not_all_lowercase(s);
}

int ll_starts_with_uppercase(const char *s) {
    if (!s || !*s) return 0;
    uint32_t cp;
    ll_utf8_decode(s, &cp);
    return ll_utf8_is_upper(cp);
}
