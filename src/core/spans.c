#include "core/internal.h"
#include "core/utf8.h"

#include <stdlib.h>
#include <string.h>

/* Spans: parts of the text that are not prose (ll_check_options.spans). The
 * check runs on a copy of the text where an object is one U+FFFC and a hidden
 * span is nothing, so that neither the languages nor the rules know of them.
 * This file makes that copy and takes the positions back to the text. */

#define OBJECT "\xEF\xBF\xBC" /* U+FFFC OBJECT REPLACEMENT CHARACTER */
#define OBJECT_LEN 3

static int is_boundary(const char *text, size_t at) { return ((unsigned char)text[at] & 0xC0) != 0x80; }

int ll_span_map_init(ll_span_map *map, const char *text, size_t text_len, const void *spans, size_t count,
                     size_t span_size, char *err, size_t errsz) {
    memset(map, 0, sizeof(*map));
    if (!spans) {
        ll_set_error(err, errsz, "spans: NULL pointer");
        return LL_ERROR_INVALID_ARGUMENT;
    }
    if (span_size < sizeof(ll_span)) {
        ll_set_error(err, errsz, "span_size %zu is smaller than %zu", span_size, sizeof(ll_span));
        return LL_ERROR_INVALID_ARGUMENT;
    }
    /* Spans are not empty and do not overlap. */
    if (count > text_len) {
        ll_set_error(err, errsz, "more spans (%zu) than bytes of text (%zu)", count, text_len);
        return LL_ERROR_INVALID_ARGUMENT;
    }
    if (text_len > (size_t)-1 / (OBJECT_LEN + 1) - 1 || count > (size_t)-1 / sizeof(*map->items)) {
        ll_set_error(err, errsz, "out of memory");
        return LL_ERROR_OUT_OF_MEMORY;
    }
    map->items = (ll_span_place *)malloc(count * sizeof(*map->items));
    map->text = (char *)malloc(text_len + count * OBJECT_LEN + 1);
    if (!map->items || !map->text) {
        ll_span_map_free(map);
        ll_set_error(err, errsz, "out of memory");
        return LL_ERROR_OUT_OF_MEMORY;
    }
    size_t done = 0, n = 0;
    for (size_t i = 0; i < count; i++) {
        const unsigned char *raw = (const unsigned char *)spans + i * span_size;
        ll_span s;
        memcpy(&s, raw, sizeof(s));
        const char *problem = NULL;
        if (s.from >= s.to) problem = "is empty";
        else if (s.to > text_len) problem = "ends after the text";
        else if (s.from < done) problem = "overlaps the previous one or is out of order";
        else if (!is_boundary(text, s.from) || !is_boundary(text, s.to)) problem = "splits a UTF-8 character";
        else if (s.role != LL_SPAN_OBJECT && s.role != LL_SPAN_HIDDEN) problem = "has an unknown role";
        else if (s.reserved != 0) problem = "has a non-zero reserved field";
        /* Fields of a newer version: only their default is understood. */
        for (size_t k = sizeof(s); k < span_size && !problem; k++)
            if (raw[k]) problem = "has fields that this version does not know";
        if (problem) {
            ll_span_map_free(map);
            ll_set_error(err, errsz, "span %zu %s", i, problem);
            return LL_ERROR_INVALID_ARGUMENT;
        }
        memcpy(map->text + n, text + done, s.from - done);
        n += s.from - done;
        ll_span_place *p = &map->items[i];
        p->from = s.from;
        p->to = s.to;
        p->at = n;
        p->len = s.role == LL_SPAN_OBJECT ? OBJECT_LEN : 0;
        memcpy(map->text + n, OBJECT, p->len);
        n += p->len;
        done = s.to;
    }
    memcpy(map->text + n, text + done, text_len - done);
    n += text_len - done;
    map->text[n] = '\0';
    map->len = n;
    map->n = count;
    return LL_OK;
}

int ll_span_map_without(ll_span_map *out, const ll_span_map *map, const unsigned char *drop, const char *text,
                        size_t text_len) {
    memset(out, 0, sizeof(*out));
    out->items = (ll_span_place *)malloc((map->n + 1) * sizeof(*out->items));
    out->text = (char *)malloc(map->len + 1);
    if (!out->items || !out->text) {
        ll_span_map_free(out);
        return LL_ERROR_OUT_OF_MEMORY;
    }
    size_t done = 0, n = 0;
    for (size_t i = 0; i < map->n; i++) {
        ll_span_place p = map->items[i];
        if (drop[i]) {
            p.len = 0;
            if (p.from > done && text[p.from - 1] == ' ') p.from--;
        }
        memcpy(out->text + n, text + done, p.from - done);
        n += p.from - done;
        p.at = n;
        memcpy(out->text + n, OBJECT, p.len);
        n += p.len;
        done = p.to;
        out->items[i] = p;
    }
    memcpy(out->text + n, text + done, text_len - done);
    n += text_len - done;
    out->text[n] = '\0';
    out->len = n;
    out->n = map->n;
    return LL_OK;
}

void ll_span_map_free(ll_span_map *map) {
    if (!map) return;
    free(map->items);
    free(map->text);
    memset(map, 0, sizeof(*map));
}

int ll_span_map_touches(const ll_span_map *map, size_t from, size_t to) {
    for (size_t i = 0; i < map->n; i++) {
        const ll_span_place *p = &map->items[i];
        if (p->at >= to) break;
        /* An object overlaps the match; a hidden span is strictly inside it. */
        if (p->len ? p->at + p->len > from : p->at > from) return 1;
    }
    return 0;
}

/* Nothing or one hyphen between two positions of the copy. */
static int is_joined(const char *text, size_t from, size_t to) {
    size_t n = to - from;
    if (n == 0 || (n == 1 && text[from] == '-')) return 1;
    /* U+2010 and U+2011 */
    return n == 3 && (strncmp(text + from, "\xE2\x80\x90", 3) == 0 || strncmp(text + from, "\xE2\x80\x91", 3) == 0);
}

int ll_span_map_joined(const ll_span_map *map, size_t from, size_t to) {
    for (size_t i = 0; i < map->n; i++) {
        const ll_span_place *p = &map->items[i];
        if (!p->len) continue;
        size_t end = p->at + p->len;
        if (end <= from ? is_joined(map->text, end, from) : p->at >= to && is_joined(map->text, to, p->at)) return 1;
    }
    return 0;
}

int ll_span_map_has_object(const ll_span_map *map, const char *s) {
    if (!s || !strstr(s, OBJECT)) return 0;
    for (size_t i = 0; i < map->n; i++)
        if (map->items[i].len) return 1;
    return 0;
}

void ll_span_map_to_text(const ll_span_map *map, size_t *from, size_t *to) {
    /* A hidden span at an end of the match stays out of it. */
    size_t start = *from, end = *to;
    for (size_t i = 0; i < map->n; i++) {
        const ll_span_place *p = &map->items[i];
        size_t after = p->at + p->len;
        if (after <= *from) start = p->to + (*from - after);
        if (p->len ? after <= *to : p->at < *to) end = p->to + (*to - after);
    }
    *from = start;
    *to = end < start ? start : end;
}
