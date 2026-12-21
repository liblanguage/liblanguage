#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Port of LanguageTool's EnglishWordTokenizer. */

static int is_english_word_char(uint32_t cp) {
    if (ll_utf8_is_letter(cp) || (cp >= '0' && cp <= '9')) return 1;
    if (cp >= 0x0300 && cp <= 0x036F) return 1;
    switch (cp) {
        case 0x00B1: case 0x00A7: case 0x00A9: case '@': case 0x20AC: case 0x00A3:
        case 0x00A5: case '$': case '-': case 0x00A8: case 0x00B0: case '%':
        case 0x2030: case 0x2031: case '&': case 0xFFFD: case 0x00AD: case 0x00AC:
        case 0xFF0C: case 0xFF1F:
        case '\'': case 0x2019:
            return 1;
        default:
            return 0;
    }
}

static int ascii_lower(int c) {
    if (c >= 'A' && c <= 'Z') return c - 'A' + 'a';
    return c;
}

/* ASCII case-insensitive compare of a slice [s,s+n) with a NUL-terminated ASCII word. */
static int slice_eq_ci(const char *s, size_t n, const char *word) {
    size_t wl = strlen(word);
    if (n != wl) return 0;
    for (size_t i = 0; i < n; i++)
        if (ascii_lower((unsigned char)s[i]) != ascii_lower((unsigned char)word[i])) return 0;
    return 1;
}

static int is_apostrophe_byte(const char *s, size_t i, size_t len, size_t *sz) {
    if ((unsigned char)s[i] == '\'') {
        *sz = 1;
        return 1;
    }
    if (i + 2 < len && (unsigned char)s[i] == 0xE2 && (unsigned char)s[i + 1] == 0x80 &&
        (unsigned char)s[i + 2] == 0x99) {
        *sz = 3;
        return 1;
    }
    *sz = 0;
    return 0;
}

static int is_special_camel_word(const char *s) {
    static const char *special[] = {
        "mers-cov", "mcgraw-hill", "sars-cov-2", "sars-cov", "ph-metre", "ph-metres",
        "anti-ivg", "anti-uv", "anti-vih", "al-qaida"
    };
    char *lower = ll_utf8_tolower(s);
    if (!lower) return 0;
    int found = 0;
    for (size_t i = 0; i < sizeof(special) / sizeof(special[0]); i++) {
        if (strcmp(lower, special[i]) == 0) {
            found = 1;
            break;
        }
    }
    free(lower);
    return found;
}

static int en_is_tagged(ll_tagger *tagger, const char *word) {
    if (!tagger) return 0;
    ll_reading *rs = NULL;
    size_t n = 0;
    if (ll_tagger_tag_word_en(tagger, word, &rs, &n) != 0) return 0;
    int tagged = 0;
    for (size_t i = 0; i < n; i++) {
        if (rs[i].pos && rs[i].pos[0]) {
            tagged = 1;
            break;
        }
    }
    ll_readings_free(rs, n);
    return tagged;
}

static char *strip_soft_hyphen(const char *s) {
    size_t len = strlen(s);
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < len;) {
        if (i + 1 < len && (unsigned char)s[i] == 0xC2 && (unsigned char)s[i + 1] == 0xAD) {
            i += 2;
            continue;
        }
        out[o++] = s[i++];
    }
    out[o] = '\0';
    return out;
}

static char *normalize_apostrophe_en(const char *s) {
    size_t len = strlen(s);
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < len;) {
        if (i + 2 < len && (unsigned char)s[i] == 0xE2 && (unsigned char)s[i + 1] == 0x80 &&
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

/* Adds the pieces produced by wordsToAdd(s). `base_start` is the absolute
 * offset of s in the original input. */
static int words_to_add(ll_language *lang, const char *s_in, size_t base_start,
                        ll_raw_token_vec *out) {
    ll_tagger *tagger = lang ? &lang->tagger : NULL;
    const char *s = s_in;
    size_t s_off = 0;
    size_t s_len = strlen(s);
    size_t lead = 0;
    while (lead < s_len && s[lead] == '-') lead++;
    for (size_t i = 0; i < lead; i++)
        ll_raw_push_n(out, "-", 1, base_start + i, base_start + i + 1);
    s += lead;
    s_off += lead;
    s_len -= lead;
    size_t trailing = 0;
    while (s_len > trailing && s[s_len - 1 - trailing] == '-') trailing++;
    s_len -= trailing;
    if (s_len > 0) {
        char *piece = strndup(s, s_len);
        if (!piece) return -1;
        int has_dash = strchr(piece, '-') != NULL;
        int has_apos = strchr(piece, '\'') != NULL || strstr(piece, "’") != NULL;
        if (!has_dash && !has_apos) {
            ll_raw_push_owned(out, piece, base_start + s_off, base_start + s_off + s_len);
        } else {
            char *no_soft = strip_soft_hyphen(piece);
            char *norm = no_soft ? normalize_apostrophe_en(no_soft) : NULL;
            int tagged = norm && en_is_tagged(tagger, norm);
            free(no_soft);
            free(norm);
            if (tagged || is_special_camel_word(piece)) {
                ll_raw_push_owned(out, piece, base_start + s_off, base_start + s_off + s_len);
            } else {
                free(piece);
                /* StringTokenizer(piece, "’'", true) */
                size_t p = 0, seg = 0;
                while (p < s_len) {
                    size_t asz = 0;
                    if (is_apostrophe_byte(s, p, s_len, &asz)) {
                        if (p > seg)
                            ll_raw_push_n(out, s + seg, p - seg, base_start + s_off + seg,
                                          base_start + s_off + p);
                        ll_raw_push_n(out, s + p, asz, base_start + s_off + p,
                                      base_start + s_off + p + asz);
                        p += asz;
                        seg = p;
                    } else {
                        p++;
                    }
                }
                if (seg < s_len)
                    ll_raw_push_n(out, s + seg, s_len - seg, base_start + s_off + seg,
                                  base_start + s_off + s_len);
            }
        }
    }
    for (size_t i = 0; i < trailing; i++) {
        size_t pos = base_start + s_off + s_len + i;
        ll_raw_push_n(out, "-", 1, pos, pos + 1);
    }
    return 0;
}

/* Try the four apostrophe patterns from EnglishWordTokenizer. Returns 1 if matched
 * and appends group pieces to out; 0 if no pattern matched. */
static char *ascii_apostrophe_copy(const char *s, size_t n) {
    size_t cap = n + 1, o = 0;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    for (size_t i = 0; i < n;) {
        if (i + 2 < n && (unsigned char)s[i] == 0xE2 && (unsigned char)s[i + 1] == 0x80 &&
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

static int try_apostrophe_patterns(ll_language *lang, const char *s, size_t base_start,
                                   ll_raw_token_vec *out) {
    size_t n = strlen(s);
    /* Pattern 1: ^(fo['’]c['’]sle|rec['’][ds]|OK['’]d|cc['’][ds]|DJ['’][d]|[pd]m['’]d|rsvp['’]d)$ */
    {
        static const char *p1_words[] = {
            "fo'c'sle", "rec'd", "rec's", "OK'd", "cc'd", "cc's", "DJ'd", "pm'd", "pd'd", "rsvp'd"
        };
        char *norm = ascii_apostrophe_copy(s, n);
        if (norm) {
            int matched = 0;
            for (size_t i = 0; i < sizeof(p1_words) / sizeof(p1_words[0]); i++) {
                if (slice_eq_ci(norm, strlen(norm), p1_words[i])) {
                    matched = 1;
                    break;
                }
            }
            free(norm);
            if (matched) return words_to_add(lang, s, base_start, out) == 0;
        }
    }
    /* Pattern 2: ^(['’]?)(are|is|...|use)(n['’]t)$ */
    {
        static const char *verbs[] = {
            "are", "is", "were", "was", "do", "does", "did", "have", "has", "had", "wo",
            "would", "ca", "could", "sha", "should", "must", "ai", "ought", "might",
            "need", "may", "am", "dare", "das", "dass", "hai", "used", "use"
        };
        size_t pos = 0;
        size_t lead_asz = 0;
        if (is_apostrophe_byte(s, 0, n, &lead_asz)) pos = lead_asz;
        if (n >= 3 && ascii_lower((unsigned char)s[n - 1]) == 't') {
            /* n['’]t at the end: find the apostrophe and the preceding 'n'. */
            size_t apos_start = 0, a1 = 0;
            for (size_t cand = n - 2; cand >= 1 && cand + 4 >= n; cand--) {
                if (is_apostrophe_byte(s, cand, n, &a1) && cand + a1 == n - 1) {
                    apos_start = cand;
                    break;
                }
            }
            if (apos_start >= 1 && ascii_lower((unsigned char)s[apos_start - 1]) == 'n') {
                size_t tail_off = apos_start - 1;
                size_t vl = tail_off - pos;
                if (vl > 0) {
                    for (size_t vi = 0; vi < sizeof(verbs) / sizeof(verbs[0]); vi++) {
                        const char *v = verbs[vi];
                        if (strlen(v) != vl) continue;
                        if (!slice_eq_ci(s + pos, vl, v)) continue;
                        if (lead_asz > 0) {
                            char *g1 = strndup(s, lead_asz);
                            if (g1) {
                                words_to_add(lang, g1, base_start, out);
                                free(g1);
                            }
                        }
                        char *g2 = strndup(s + pos, vl);
                        if (g2) {
                            words_to_add(lang, g2, base_start + pos, out);
                            free(g2);
                        }
                        char *g3 = strndup(s + tail_off, n - tail_off);
                        if (g3) {
                            words_to_add(lang, g3, base_start + tail_off, out);
                            free(g3);
                        }
                        return 1;
                    }
                }
            }
        }
    }
    /* Pattern 3: ^(.+)(['’]m|['’]re|['’]ll|['’]ve|['’]d|['’]s)(['’-]?)$ */
    {
        static const char *suffixes[] = {"m", "re", "ll", "ve", "d", "s"};
        size_t end = n;
        size_t trail_off = 0, trail_len = 0;
        if (end > 0 && s[end - 1] == '-') {
            trail_off = end - 1;
            trail_len = 1;
            end--;
        } else if (end > 0 && s[end - 1] == '\'') {
            trail_off = end - 1;
            trail_len = 1;
            end--;
        } else if (end >= 3 && (unsigned char)s[end - 3] == 0xE2 &&
                   (unsigned char)s[end - 2] == 0x80 && (unsigned char)s[end - 1] == 0x99) {
            trail_off = end - 3;
            trail_len = 3;
            end -= 3;
        }
        for (size_t si = 0; si < sizeof(suffixes) / sizeof(suffixes[0]); si++) {
            size_t sl = strlen(suffixes[si]);
            size_t best_off = 0, best_asz = 0;
            /* Find an apostrophe before suffix ending at end. */
            for (size_t apos = 1; apos < end; apos++) {
                size_t asz = 0;
                if (!is_apostrophe_byte(s, apos, n, &asz)) continue;
                if (apos + asz + sl != end) continue;
                int ok = 1;
                for (size_t k = 0; k < sl; k++) {
                    if (ascii_lower((unsigned char)s[apos + asz + k]) !=
                        ascii_lower((unsigned char)suffixes[si][k])) {
                        ok = 0;
                        break;
                    }
                }
                if (ok) {
                    best_off = apos;
                    best_asz = asz;
                    break;
                }
            }
            if (!best_off) continue;
            char *g1 = strndup(s, best_off);
            if (g1) {
                words_to_add(lang, g1, base_start, out);
                free(g1);
            }
            char *g2 = strndup(s + best_off, best_asz + sl);
            if (g2) {
                words_to_add(lang, g2, base_start + best_off, out);
                free(g2);
            }
            if (trail_len > 0) {
                char *g3 = strndup(s + trail_off, trail_len);
                if (g3) {
                    words_to_add(lang, g3, base_start + trail_off, out);
                    free(g3);
                }
            }
            return 1;
        }
    }
    /* Pattern 4: ^(['’]t)(was|were|is)$ */
    {
        static const char *verbs[] = {"was", "were", "is"};
        size_t asz = 0;
        if (is_apostrophe_byte(s, 0, n, &asz) && n > asz &&
            ascii_lower((unsigned char)s[asz]) == 't') {
            for (size_t vi = 0; vi < sizeof(verbs) / sizeof(verbs[0]); vi++) {
                size_t vl = strlen(verbs[vi]);
                if (asz + 1 + vl != n) continue;
                if (!slice_eq_ci(s + asz + 1, vl, verbs[vi])) continue;
                char *g1 = strndup(s, asz + 1);
                if (g1) {
                    words_to_add(lang, g1, base_start, out);
                    free(g1);
                }
                char *g2 = strndup(s + asz + 1, vl);
                if (g2) {
                    words_to_add(lang, g2, base_start + asz + 1, out);
                    free(g2);
                }
                return 1;
            }
        }
    }
    return 0;
}

int ll_english_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out) {
    memset(out, 0, sizeof(*out));
    size_t len = strlen(text);
    ll_raw_token_vec raw = {0};
    size_t i = 0;
    while (i < len) {
        uint32_t cp = 0;
        size_t sz = ll_utf8_decode(text + i, &cp);
        if (sz == 0) break;
        if (ll_utf8_is_space(cp)) {
            i += sz;
            continue;
        }
        if (is_english_word_char(cp)) {
            size_t start = i;
            while (i < len) {
                uint32_t c = 0;
                size_t cs = ll_utf8_decode(text + i, &c);
                if (cs == 0 || !is_english_word_char(c)) break;
                i += cs;
            }
            ll_raw_push_n(&raw, text + start, i - start, start, i);
        } else {
            ll_raw_push_n(&raw, text + i, sz, i, i + sz);
            i += sz;
        }
    }
    /* Variation selectors attach to the previous token. */
    ll_raw_token_vec attached = {0};
    for (size_t k = 0; k < raw.n; k++) {
        ll_raw_token *t = &raw.items[k];
        uint32_t cp = 0;
        size_t sz = ll_utf8_decode(t->text, &cp);
        if (attached.n > 0 && sz == strlen(t->text) && sz > 1 && cp >= 0xFE00 && cp <= 0xFE0F) {
            ll_raw_token *prev = &attached.items[attached.n - 1];
            size_t pl = strlen(prev->text), tl = strlen(t->text);
            char *nt = (char *)realloc(prev->text, pl + tl + 1);
            if (nt) {
                prev->text = nt;
                memcpy(prev->text + pl, t->text, tl + 1);
                prev->end = t->end;
            }
            free(t->text);
        } else {
            ll_raw_push_owned(&attached, t->text, t->start, t->end);
        }
    }
    free(raw.items);

    for (size_t k = 0; k < attached.n; k++) {
        ll_raw_token *t = &attached.items[k];
        int has_apos = strchr(t->text, '\'') != NULL || strstr(t->text, "’") != NULL;
        if (has_apos) {
            if (try_apostrophe_patterns(lang, t->text, t->start, out)) {
                free(t->text);
                continue;
            }
        }
        words_to_add(lang, t->text, t->start, out);
        free(t->text);
    }
    free(attached.items);
    ll_join_emails_and_urls(out);
    return 0;
}

int ll_english_prepare_token(ll_language *lang, const char *word, const char *prev, const char *next,
                             char **out_lookup, int *out_typo_apostrophe) {
    (void)lang;
    (void)prev;
    (void)next;
    *out_lookup = NULL;
    *out_typo_apostrophe = 0;
    if (!word) return 0;
    if (ll_utf8_len(word) > 1 && strstr(word, "’")) {
        *out_typo_apostrophe = 1;
        *out_lookup = normalize_apostrophe_en(word);
    }
    return 0;
}

int ll_english_tag_word(ll_language *lang, const char *word, ll_reading **out, size_t *out_n) {
    if (!lang) {
        *out = NULL;
        *out_n = 0;
        return -1;
    }
    return ll_tagger_tag_word_en(&lang->tagger, word, out, out_n);
}
