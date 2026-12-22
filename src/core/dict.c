#include "core/dict.h"
#include <ctype.h>
#include "core/utf8.h"
#include "core/util.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

void ll_strvec_free(ll_strvec *v) {
    if (!v) return;
    for (size_t i = 0; i < v->n; i++) free(v->items[i]);
    free(v->items);
    v->items = NULL;
    v->n = v->cap = 0;
}

int ll_strvec_push_owned(ll_strvec *v, char *s) {
    if (v->n == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 8;
        char **ni = (char **)realloc(v->items, nc * sizeof(char *));
        if (!ni) {
            free(s);
            return -1;
        }
        v->items = ni;
        v->cap = nc;
    }
    v->items[v->n++] = s;
    return 0;
}

int ll_strvec_push(ll_strvec *v, const char *s) {
    char *copy = strdup(s ? s : "");
    if (!copy) return -1;
    return ll_strvec_push_owned(v, copy);
}

static int cmp_strp(const void *a, const void *b) {
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

void ll_strvec_sort_unique(ll_strvec *v) {
    if (v->n < 2) return;
    qsort(v->items, v->n, sizeof(char *), cmp_strp);
    size_t w = 1;
    for (size_t i = 1; i < v->n; i++) {
        if (strcmp(v->items[i], v->items[w - 1]) == 0) {
            free(v->items[i]);
        } else {
            v->items[w++] = v->items[i];
        }
    }
    v->n = w;
}

void ll_morph_entries_free(ll_morph_entries *e) {
    if (!e) return;
    for (size_t i = 0; i < e->n; i++) {
        free(e->items[i].stem);
        free(e->items[i].tag);
    }
    free(e->items);
    e->items = NULL;
    e->n = e->cap = 0;
}

static int morph_entries_push(ll_morph_entries *e, char *stem, char *tag) {
    if (e->n == e->cap) {
        size_t nc = e->cap ? e->cap * 2 : 8;
        ll_morph_entry *ni = (ll_morph_entry *)realloc(e->items, nc * sizeof(ll_morph_entry));
        if (!ni) {
            free(stem);
            free(tag);
            return -1;
        }
        e->items = ni;
        e->cap = nc;
    }
    e->items[e->n].stem = stem;
    e->items[e->n].tag = tag;
    e->n++;
    return 0;
}

static char parse_separator(const char *info) {
    const char *p = strstr(info, "fsa.dict.separator=");
    if (p && p[19] && p[19] != '\n' && p[19] != '\r') return p[19];
    return '_';
}

static int parse_encoder_prefix(const char *info) {
    const char *p = strstr(info, "fsa.dict.encoder=");
    if (!p) return 0;
    p += 17;
    while (*p == ' ' || *p == '\t') p++;
    return strncasecmp(p, "prefix", 6) == 0;
}

static int parse_iso8859_15(const char *info) {
    const char *p = strstr(info, "fsa.dict.encoding=");
    if (!p) return 0;
    p += 18;
    while (*p == ' ' || *p == '\t') p++;
    return strncasecmp(p, "iso-8859-15", 11) == 0 || strncasecmp(p, "iso8859-15", 10) == 0;
}

static uint32_t iso8859_15_byte_to_cp(unsigned char b) {
    switch (b) {
        case 0xA4: return 0x20AC; /* euro sign */
        case 0xA6: return 0x0160; /* S with caron */
        case 0xA8: return 0x0161; /* s with caron */
        case 0xB4: return 0x017D; /* Z with caron */
        case 0xB8: return 0x017E; /* z with caron */
        case 0xBC: return 0x0152; /* OE ligature */
        case 0xBD: return 0x0153; /* oe ligature */
        case 0xBE: return 0x0178; /* Y with diaeresis */
        default: return b;
    }
}

static int cp_to_iso8859_15(uint32_t cp, unsigned char *out) {
    switch (cp) {
        case 0x20AC: *out = 0xA4; return 1;
        case 0x0160: *out = 0xA6; return 1;
        case 0x0161: *out = 0xA8; return 1;
        case 0x017D: *out = 0xB4; return 1;
        case 0x017E: *out = 0xB8; return 1;
        case 0x0152: *out = 0xBC; return 1;
        case 0x0153: *out = 0xBD; return 1;
        case 0x0178: *out = 0xBE; return 1;
        default: break;
    }
    if (cp <= 0xFF) {
        unsigned char b = (unsigned char)cp;
        switch (b) {
            case 0xA4: case 0xA6: case 0xA8: case 0xB4:
            case 0xB8: case 0xBC: case 0xBD: case 0xBE:
                return 0; /* replaced by other characters in ISO-8859-15 */
            default:
                *out = b;
                return 1;
        }
    }
    return 0;
}

static char *iso8859_15_to_utf8(const uint8_t *s, size_t n) {
    char *out = (char *)malloc(n * 3 + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        uint32_t cp = iso8859_15_byte_to_cp(s[i]);
        o += ll_utf8_encode(cp, out + o);
    }
    out[o] = '\0';
    return out;
}

static char *utf8_to_iso8859_15(const char *s) {
    size_t n = strlen(s);
    char *out = (char *)malloc(n + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < n;) {
        uint32_t cp = 0;
        size_t sz = ll_utf8_decode(s + i, &cp);
        if (sz == 0) { free(out); return NULL; }
        unsigned char b = 0;
        if (!cp_to_iso8859_15(cp, &b)) { free(out); return NULL; }
        out[o++] = (char)b;
        i += sz;
    }
    out[o] = '\0';
    return out;
}

int ll_morph_dict_load(const char *dict_path, const char *info_path, ll_morph_dict *out,
                       char *err, size_t errsz) {
    memset(out, 0, sizeof(*out));
    out->separator = '_';
    if (ll_fsa_load(dict_path, &out->fsa, err, errsz) != 0) return -1;
    char *info = NULL;
    if (ll_read_file(info_path, &info, NULL, err, errsz) != 0) {
        ll_fsa_free(&out->fsa);
        return -1;
    }
    out->frequency_included = strstr(info, "fsa.dict.frequency-included=true") != NULL;
    out->encoding_iso8859_15 = parse_iso8859_15(info);
    out->encoder = parse_encoder_prefix(info) ? LL_DICT_ENCODER_PREFIX : LL_DICT_ENCODER_SUFFIX;
    out->separator = parse_separator(info);
    free(info);
    return 0;
}

void ll_morph_dict_free(ll_morph_dict *d) {
    if (!d) return;
    ll_fsa_free(&d->fsa);
    memset(d, 0, sizeof(*d));
}

/* Decodes TrimSuffixEncoder (SUFFIX) or TrimPrefixAndSuffixEncoder (PREFIX)
 * using the full lookup word bytes. */
static char *decode_encoded(const char *word, const uint8_t *enc, size_t enc_len, int encoder) {
    if (enc_len == 0) return strdup(word);
    size_t wlen = strlen(word);
    if (encoder == LL_DICT_ENCODER_PREFIX) {
        if (enc_len < 2) return strdup(word);
        unsigned pfx = ((unsigned)(enc[0] - 'A')) & 0xFF;
        unsigned sfx = ((unsigned)(enc[1] - 'A')) & 0xFF;
        if (pfx == 255 || sfx == 255) {
            pfx = (unsigned)wlen;
            sfx = 0;
        }
        if (pfx > wlen) pfx = (unsigned)wlen;
        if (sfx > wlen - pfx) sfx = (unsigned)(wlen - pfx);
        size_t keep = wlen - pfx - sfx;
        size_t rest = enc_len - 2;
        char *out = (char *)malloc(keep + rest + 1);
        if (!out) return NULL;
        memcpy(out, word + pfx, keep);
        memcpy(out + keep, enc + 2, rest);
        out[keep + rest] = '\0';
        return out;
    }
    unsigned trim = ((unsigned)(enc[0] - 'A')) & 0xFF;
    if (trim == 255 || trim > wlen) trim = (unsigned)wlen;
    size_t keep = wlen - trim;
    size_t rest = enc_len - 1;
    char *out = (char *)malloc(keep + rest + 1);
    if (!out) return NULL;
    memcpy(out, word, keep);
    memcpy(out + keep, enc + 1, rest);
    out[keep + rest] = '\0';
    return out;
}

int ll_morph_lookup(const ll_morph_dict *d, const char *word, ll_morph_entries *out) {
    memset(out, 0, sizeof(*out));
    if (!word || !*word || strchr(word, d->separator)) return 0;
    char *word_enc = NULL;
    const char *lookup_word = word;
    if (d->encoding_iso8859_15) {
        word_enc = utf8_to_iso8859_15(word);
        if (!word_enc) return 0;
        lookup_word = word_enc;
    }
    ll_bytes_vec tails;
    if (ll_fsa_lookup_encoded_sep(&d->fsa, lookup_word, d->separator, &tails) != 0) {
        free(word_enc);
        return -1;
    }
    for (size_t i = 0; i < tails.n; i++) {
        const uint8_t *t = tails.items[i].data;
        size_t tlen = tails.items[i].len;
        const uint8_t *sep = memchr(t, (unsigned char)d->separator, tlen);
        if (!sep) continue;
        size_t stem_enc_len = (size_t)(sep - t);
        const uint8_t *tag = sep + 1;
        size_t tag_len = tlen - stem_enc_len - 1;
        char *stem_raw = decode_encoded(lookup_word, t, stem_enc_len, d->encoder);
        char *stem = stem_raw;
        if (stem_raw && d->encoding_iso8859_15) {
            stem = iso8859_15_to_utf8((const uint8_t *)stem_raw, strlen(stem_raw));
            free(stem_raw);
        }
        char *tag_copy = (char *)malloc(tag_len + 1);
        if (!stem || !tag_copy) {
            free(stem);
            free(tag_copy);
            ll_bytes_vec_free(&tails);
            ll_morph_entries_free(out);
            free(word_enc);
            return -1;
        }
        memcpy(tag_copy, tag, tag_len);
        tag_copy[tag_len] = '\0';
        if (d->frequency_included && tag_len > 1) tag_copy[tag_len - 1] = '\0';
        if (morph_entries_push(out, stem, tag_copy) != 0) {
            ll_bytes_vec_free(&tails);
            ll_morph_entries_free(out);
            free(word_enc);
            return -1;
        }
    }
    ll_bytes_vec_free(&tails);
    free(word_enc);
    return 0;
}

int ll_synth_dict_load(const char *dict_path, const char *info_path, const char *tags_path,
                       ll_synth_dict *out, char *err, size_t errsz) {
    memset(out, 0, sizeof(*out));
    out->separator = '_';
    if (ll_fsa_load(dict_path, &out->fsa, err, errsz) != 0) return -1;
    char *info = NULL;
    if (ll_read_file(info_path, &info, NULL, err, errsz) != 0) {
        ll_fsa_free(&out->fsa);
        return -1;
    }
    out->encoding_iso8859_15 = parse_iso8859_15(info);
    out->encoder = parse_encoder_prefix(info) ? LL_DICT_ENCODER_PREFIX : LL_DICT_ENCODER_SUFFIX;
    out->separator = parse_separator(info);
    free(info);
    char *tags = NULL;
    if (ll_read_file(tags_path, &tags, NULL, err, errsz) != 0) {
        ll_fsa_free(&out->fsa);
        return -1;
    }
    ll_strvec v = {0};
    char *save = NULL;
    for (char *line = strtok_r(tags, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\r' || line[l - 1] == '\n' ||
                         line[l - 1] == ' ' || line[l - 1] == '\t'))
            line[--l] = '\0';
        while (*line && (*line == ' ' || *line == '\t')) line++;
        if (!*line) continue;
        char *tag = strdup(line);
        if (!tag || ll_strvec_push_owned(&v, tag) != 0) {
            free(tags);
            ll_strvec_free(&v);
            ll_fsa_free(&out->fsa);
            return -1;
        }
    }
    free(tags);
    out->tags = v.items;
    out->n_tags = v.n;
    ll_strmap_init(&out->manual_add);
    ll_strmap_init(&out->manual_remove);
    out->manual_initialized = 1;
    return 0;
}

static void synth_form_vec_free(void *p) {
    ll_strvec *v = (ll_strvec *)p;
    if (!v) return;
    ll_strvec_free(v);
    free(v);
}

void ll_synth_dict_free(ll_synth_dict *d) {
    if (!d) return;
    if (d->special_free) d->special_free(d);
    if (d->manual_initialized) {
        ll_strmap_free(&d->manual_add, synth_form_vec_free);
        ll_strmap_free(&d->manual_remove, synth_form_vec_free);
    }
    ll_fsa_free(&d->fsa);
    for (size_t i = 0; i < d->n_tags; i++) free(d->tags[i]);
    free(d->tags);
    memset(d, 0, sizeof(*d));
}

static void synth_manual_push(ll_strmap *map, const char *key, const char *form) {
    ll_strvec *v = (ll_strvec *)ll_strmap_get(map, key);
    if (!v) {
        v = (ll_strvec *)calloc(1, sizeof(*v));
        if (!v) return;
        if (ll_strmap_put(map, key, v, synth_form_vec_free) != 0) {
            free(v);
            return;
        }
    }
    for (size_t i = 0; i < v->n; i++)
        if (strcmp(v->items[i], form) == 0) return;
    ll_strvec_push(v, form);
}

static void synth_add_tag(ll_synth_dict *d, const char *tag) {
    if (!tag || !*tag) return;
    for (size_t i = 0; i < d->n_tags; i++)
        if (strcmp(d->tags[i], tag) == 0) return;
    char **nt = (char **)realloc(d->tags, (d->n_tags + 1) * sizeof(char *));
    if (!nt) return;
    d->tags = nt;
    d->tags[d->n_tags] = strdup(tag);
    if (d->tags[d->n_tags]) d->n_tags++;
}

static void synth_load_manual_file(ll_synth_dict *d, const char *path, int removal) {
    if (!path || !*path) return;
    char *content = NULL;
    char dummy[128];
    if (ll_read_file(path, &content, NULL, dummy, sizeof(dummy)) != 0) return;
    char *save = NULL;
    for (char *line = strtok_r(content, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        while (*line && isspace((unsigned char)*line)) line++;
        size_t l = strlen(line);
        while (l > 0 && isspace((unsigned char)line[l - 1])) line[--l] = '\0';
        if (!*line || *line == '#') continue;
        char *hash = strchr(line, '#');
        if (hash) {
            *hash = '\0';
            l = strlen(line);
            while (l > 0 && isspace((unsigned char)line[l - 1])) line[--l] = '\0';
        }
        char *f1 = line;
        char *t1 = strchr(f1, '\t');
        if (!t1) continue;
        *t1++ = '\0';
        char *t2 = strchr(t1, '\t');
        if (!t2) continue;
        *t2++ = '\0';
        char *f2 = t1;
        char *f3 = t2;
        if (strchr(f3, '\t')) continue;
        while (*f1 && isspace((unsigned char)*f1)) f1++;
        while (*f2 && isspace((unsigned char)*f2)) f2++;
        while (*f3 && isspace((unsigned char)*f3)) f3++;
        size_t l1 = strlen(f1), l2 = strlen(f2), l3 = strlen(f3);
        while (l1 > 0 && isspace((unsigned char)f1[l1 - 1])) f1[--l1] = '\0';
        while (l2 > 0 && isspace((unsigned char)f2[l2 - 1])) f2[--l2] = '\0';
        while (l3 > 0 && isspace((unsigned char)f3[l3 - 1])) f3[--l3] = '\0';
        if (!*f1 || !*f2 || !*f3) continue;
        size_t kl = l2 + l3 + 2;
        char *key = (char *)malloc(kl);
        if (!key) continue;
        memcpy(key, f2, l2);
        key[l2] = '|';
        memcpy(key + l2 + 1, f3, l3 + 1);
        if (removal) synth_manual_push(&d->manual_remove, key, f1);
        else {
            synth_manual_push(&d->manual_add, key, f1);
            synth_add_tag(d, f3);
        }
        free(key);
    }
    free(content);
}

int ll_synth_load_manual(ll_synth_dict *d, const char *added_path, const char *removed_path,
                         const char *do_not_synthesize_path) {
    if (!d) return 0;
    if (!d->manual_initialized) {
        ll_strmap_init(&d->manual_add);
        ll_strmap_init(&d->manual_remove);
        d->manual_initialized = 1;
    }
    synth_load_manual_file(d, added_path, 0);
    synth_load_manual_file(d, removed_path, 1);
    synth_load_manual_file(d, do_not_synthesize_path, 1);
    return 0;
}

int ll_synth_lookup(const ll_synth_dict *d, const char *lemma, const char *tag, ll_strvec *out) {
    if (!lemma || !tag) return 0;
    char *lemma_enc = NULL;
    const char *lemma_bytes = lemma;
    if (d->encoding_iso8859_15) {
        lemma_enc = utf8_to_iso8859_15(lemma);
        if (!lemma_enc) return 0;
        lemma_bytes = lemma_enc;
    }
    size_t ll = strlen(lemma_bytes), tl = strlen(tag);
    char *key = (char *)malloc(ll + tl + 2);
    if (!key) {
        free(lemma_enc);
        return -1;
    }
    memcpy(key, lemma_bytes, ll);
    key[ll] = '|';
    memcpy(key + ll + 1, tag, tl + 1);
    free(lemma_enc);
    size_t start_n = out->n;
    ll_bytes_vec tails;
    if (ll_fsa_lookup_encoded_sep(&d->fsa, key, d->separator, &tails) != 0) {
        free(key);
        return -1;
    }
    for (size_t i = 0; i < tails.n; i++) {
        const uint8_t *t = tails.items[i].data;
        size_t tlen = tails.items[i].len;
        /* The first byte is the trim-suffix code; the separator (if any)
         * follows it. It may equal the separator byte itself when trim == 30. */
        const uint8_t *sep = tlen > 1 ? memchr(t + 1, (unsigned char)d->separator, tlen - 1) : NULL;
        if (sep) tlen = (size_t)(sep - t);
        char *form_raw = decode_encoded(key, t, tlen, d->encoder);
        char *form = form_raw;
        if (form_raw && d->encoding_iso8859_15) {
            form = iso8859_15_to_utf8((const uint8_t *)form_raw, strlen(form_raw));
            free(form_raw);
        }
        if (!form || ll_strvec_push_owned(out, form) != 0) {
            ll_bytes_vec_free(&tails);
            free(key);
            return -1;
        }
    }
    ll_bytes_vec_free(&tails);
    if (d->manual_initialized) {
        ll_strvec *add = (ll_strvec *)ll_strmap_get(&d->manual_add, key);
        if (add) {
            for (size_t i = 0; i < add->n; i++) {
                int dup = 0;
                for (size_t j = start_n; j < out->n; j++)
                    if (strcmp(out->items[j], add->items[i]) == 0) { dup = 1; break; }
                if (!dup && ll_strvec_push(out, add->items[i]) != 0) {
                    free(key);
                    return -1;
                }
            }
        }
        ll_strvec *rem = (ll_strvec *)ll_strmap_get(&d->manual_remove, key);
        if (rem && rem->n > 0) {
            size_t w = start_n;
            for (size_t j = start_n; j < out->n; j++) {
                int drop = 0;
                for (size_t k = 0; k < rem->n; k++)
                    if (strcmp(out->items[j], rem->items[k]) == 0) { drop = 1; break; }
                if (drop) free(out->items[j]);
                else out->items[w++] = out->items[j];
            }
            out->n = w;
        }
    }
    if (d->filter_lookup) d->filter_lookup(d, lemma, out, start_n);
    free(key);
    return 0;
}

/* Collects the labels up to the separator, depth first. */
static int collect_tags(const ll_synth_dict *d, size_t node, char *buf, size_t len, size_t cap, ll_strvec *tags) {
    const ll_fsa *f = &d->fsa;
    for (size_t arc = ll_fsa_first_arc(f, node); arc != 0; arc = ll_fsa_next_arc(f, arc)) {
        uint8_t label = ll_fsa_arc_label(f, arc);
        if (label == (uint8_t)d->separator) {
            buf[len] = '\0';
            if (ll_strvec_push(tags, buf) != 0) return -1;
        } else if (!ll_fsa_arc_terminal(f, arc) && len + 1 < cap) {
            buf[len] = (char)label;
            if (collect_tags(d, ll_fsa_end_node(f, arc), buf, len + 1, cap, tags) != 0) return -1;
        }
    }
    return 0;
}

int ll_synth_lemma_tags(const ll_synth_dict *d, const char *lemma, ll_strvec *tags) {
    char *enc = d->encoding_iso8859_15 ? utf8_to_iso8859_15(lemma) : strdup(lemma);
    if (!enc) return 0;
    size_t node = ll_fsa_root(&d->fsa);
    size_t len = strlen(enc);
    for (size_t i = 0; i <= len && node != 0; i++) {
        size_t arc = ll_fsa_get_arc(&d->fsa, node, i < len ? (uint8_t)enc[i] : (uint8_t)'|');
        node = arc != 0 && !ll_fsa_arc_terminal(&d->fsa, arc) ? ll_fsa_end_node(&d->fsa, arc) : 0;
    }
    free(enc);
    char tag[256];
    return node != 0 ? collect_tags(d, node, tag, 0, sizeof(tag), tags) : 0;
}

int ll_synth_lookup_regex(const ll_synth_dict *d, const char *lemma, const ll_regex *tag_re,
                          ll_strvec *out) {
    ll_strvec tmp = {0};
    for (size_t i = 0; i < d->n_tags; i++) {
        if (!ll_regex_match(tag_re, d->tags[i])) continue;
        if (ll_synth_lookup(d, lemma, d->tags[i], &tmp) != 0) {
            ll_strvec_free(&tmp);
            return -1;
        }
    }
    ll_strvec_sort_unique(&tmp);
    for (size_t i = 0; i < tmp.n; i++) {
        if (ll_strvec_push_owned(out, tmp.items[i]) != 0) {
            tmp.items[i] = NULL;
            ll_strvec_free(&tmp);
            return -1;
        }
        tmp.items[i] = NULL;
    }
    ll_strvec_free(&tmp);
    return 0;
}
