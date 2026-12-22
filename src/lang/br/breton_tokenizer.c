#include "core/internal.h"
#include "core/utf8.h"

#include <stdlib.h>
#include <string.h>

/* Port of LanguageTool's BretonWordTokenizer: "c'h" is a trigraph and is never
 * split, every other letter + apostrophe ends a token ("n'eo" -> "n'" + "eo"),
 * and all those apostrophes are normalized to U+2019 in the token text. */

#define BR_APOS "\xE2\x80\x99"

/* Byte that stands for a protected apostrophe while tokenizing. It fills the
 * whole width of the original character, so byte offsets are unchanged. Like
 * LanguageTool's \u0001\u0001BR@APOS\u0001\u0001 marker, it can never be part
 * of an e-mail address or URL. */
#define BR_MARK '\x01'

static int br_is_apostrophe(uint32_t cp) {
    return cp == '\'' || cp == 0x2019 || cp == 0x2018 || cp == 0x02BC;
}

/* Copies tok into out (when out is set), turning markers into U+2019. Bytes
 * that are already 0x01 in the source text are kept. Returns the length. */
static size_t br_restore(const char *tok, const char *src, char *out) {
    size_t n = 0;
    for (size_t i = 0; tok[i];) {
        if (tok[i] == BR_MARK && src[i] != BR_MARK) {
            uint32_t cp;
            size_t sz = ll_utf8_decode(src + i, &cp);
            if (out) memcpy(out + n, BR_APOS, 3);
            n += 3;
            i += sz ? sz : 1;
        } else {
            if (out) out[n] = tok[i];
            n++;
            i++;
        }
    }
    if (out) out[n] = '\0';
    return n;
}

int ll_breton_tokenize(ll_language *lang, const char *text, ll_raw_token_vec *out) {
    memset(out, 0, sizeof(*out));
    size_t len = strlen(text);
    char *buf = (char *)malloc(len + 1);
    char *ends = (char *)calloc(len + 1, 1); /* a token must end before this byte */
    if (!buf || !ends) {
        free(buf);
        free(ends);
        return -1;
    }
    memcpy(buf, text, len + 1);

    /* ([Cc])['’‘ʼ]([Hh]) */
    for (size_t i = 0; i < len; i++) {
        if (text[i] != 'c' && text[i] != 'C') continue;
        uint32_t cp;
        size_t sz = ll_utf8_decode(text + i + 1, &cp);
        if (sz == 0 || !br_is_apostrophe(cp)) continue;
        char h = text[i + 1 + sz];
        if (h != 'h' && h != 'H') continue;
        memset(buf + i + 1, BR_MARK, sz);
        i += sz + 1;
    }
    /* (\p{L})['’‘ʼ] */
    for (size_t i = 0; i < len;) {
        uint32_t cp, next;
        size_t sz = ll_utf8_decode(buf + i, &cp);
        if (sz == 0) break;
        i += sz;
        if (!ll_utf8_is_letter(cp)) continue;
        size_t nsz = ll_utf8_decode(buf + i, &next);
        if (nsz == 0 || !br_is_apostrophe(next)) continue;
        memset(buf + i, BR_MARK, nsz);
        i += nsz;
        ends[i] = 1;
    }

    ll_raw_token_vec words = {0};
    int rc = ll_word_tokenize_split(lang, buf, ends, &words);
    for (size_t t = 0; rc == 0 && t < words.n; t++) {
        const ll_raw_token *w = &words.items[t];
        char *tok = (char *)malloc(br_restore(w->text, text + w->start, NULL) + 1);
        if (!tok) {
            rc = -1;
            break;
        }
        br_restore(w->text, text + w->start, tok);
        rc = ll_raw_push_owned(out, tok, w->start, w->end);
    }
    ll_raw_token_vec_free(&words);
    if (rc != 0) ll_raw_token_vec_free(out);
    free(buf);
    free(ends);
    return rc;
}
