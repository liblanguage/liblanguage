#include "core/internal.h"
#include "core/minixml.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Port of the SRX segmentation engine used by LanguageTool
 * (net.loomchild.segment.srx.SrxTextIterator) for segment.srx. */

typedef struct {
    ll_regex *before;
    ll_regex *after;
} srx_exc;

typedef struct {
    ll_regex *before;
    ll_regex *after;
    size_t n_exceptions;
} srx_break;

typedef struct {
    char *name;
    srx_break *breaks;
    size_t n_breaks;
    srx_exc *excs;
    size_t n_excs;
} srx_lang_flat;

struct ll_srx {
    unsigned regex_flags;
    ll_regex_pool pool;
    srx_lang_flat flat;
    int loaded;
};

static char *convert_java_unicode_escapes(const char *pat) {
    if (!pat) return strdup("");
    size_t len = strlen(pat);
    size_t cap = len * 2 + 16, o = 0;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    for (size_t i = 0; i < len;) {
        if (pat[i] == '\\' && i + 1 < len && pat[i + 1] == 'u' && i + 5 < len) {
            int ok = 1;
            for (size_t k = 2; k < 6; k++) {
                char c = pat[i + k];
                if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) {
                    ok = 0;
                    break;
                }
            }
            if (ok) {
                if (o + 12 > cap) {
                    cap *= 2;
                    char *nb = (char *)realloc(out, cap);
                    if (!nb) {
                        free(out);
                        return NULL;
                    }
                    out = nb;
                }
                out[o++] = '\\';
                out[o++] = 'x';
                out[o++] = '{';
                for (size_t k = 2; k < 6; k++) out[o++] = pat[i + k];
                out[o++] = '}';
                i += 6;
                continue;
            }
        }
        if (o + 2 > cap) {
            cap *= 2;
            char *nb = (char *)realloc(out, cap);
            if (!nb) {
                free(out);
                return NULL;
            }
            out = nb;
        }
        out[o++] = pat[i++];
    }
    out[o] = '\0';
    return out;
}

/* The anchors go in the pattern, as head and tail: PCRE2 does not use the JIT
 * for a match that is anchored with an option. */
static ll_regex *srx_compile(ll_srx *srx, const char *head, const char *pattern, const char *tail,
                             char *err, size_t errsz) {
    char *body = convert_java_unicode_escapes(pattern ? pattern : "");
    if (!body) return NULL;
    size_t size = strlen(head) + strlen(body) + strlen(tail) + 1;
    char *conv = (char *)malloc(size);
    if (conv) snprintf(conv, size, "%s%s%s", head, body, tail);
    free(body);
    if (!conv) return NULL;
    ll_regex *re = NULL;
    if (ll_regex_compile_flags(&srx->pool, conv, 0, 0, srx->regex_flags, &re, err, errsz) != 0) {
        free(conv);
        return NULL;
    }
    free(conv);
    return re;
}

static void srx_add_break(srx_lang_flat *flat, srx_break b) {
    srx_break *ni = (srx_break *)realloc(flat->breaks, (flat->n_breaks + 1) * sizeof(srx_break));
    if (!ni) return;
    flat->breaks = ni;
    flat->breaks[flat->n_breaks++] = b;
}

static void srx_add_exc(srx_lang_flat *flat, srx_exc e) {
    srx_exc *ni = (srx_exc *)realloc(flat->excs, (flat->n_excs + 1) * sizeof(srx_exc));
    if (!ni) return;
    flat->excs = ni;
    flat->excs[flat->n_excs++] = e;
}

typedef struct {
    char *name;
    ll_mini_xml_node *node;
} srx_lang_node;

typedef struct {
    char *pattern;
    char *rule_name;
} srx_map_ent;

static char *xml_attr_dup(const ll_mini_xml_node *node, const char *name) {
    const char *v = ll_mini_xml_attr(node, name);
    return v ? strdup(v) : NULL;
}

static int xml_attr_is(const ll_mini_xml_node *node, const char *name, const char *val) {
    const char *v = ll_mini_xml_attr(node, name);
    return v && strcmp(v, val) == 0;
}

ll_srx *ll_srx_load(const char *path, const char *lang_code, char *err, size_t errsz) {
    return ll_srx_load_flags(path, lang_code, LL_REGEX_ASCII_BOUNDARY, err, errsz);
}

ll_srx *ll_srx_load_flags(const char *path, const char *lang_code, unsigned regex_flags, char *err,
                          size_t errsz) {
    char *content = NULL;
    size_t content_len = 0;
    if (ll_read_file(path, &content, &content_len, err, errsz) != 0) return NULL;
    ll_mini_xml_node *doc = ll_mini_xml_parse(content, content_len, err, errsz);
    free(content);
    if (!doc) {
        if (err && errsz && !err[0])
            ll_set_error(err, errsz, "cannot parse SRX file %s", path);
        return NULL;
    }
    ll_srx *srx = (ll_srx *)calloc(1, sizeof(ll_srx));
    if (!srx) {
        ll_mini_xml_free(doc);
        ll_set_error(err, errsz, "out of memory");
        return NULL;
    }
    srx->regex_flags = regex_flags;
    const ll_mini_xml_node *root = doc;
    const ll_mini_xml_node *header = ll_mini_xml_child(root, "header");
    int cascade = 1;
    if (header) {
        char *casc = xml_attr_dup(header, "cascade");
        if (casc) {
            cascade = strcmp(casc, "no") != 0;
            free(casc);
        }
    }
    const ll_mini_xml_node *body = ll_mini_xml_child(root, "body");
    const ll_mini_xml_node *langrules = body ? ll_mini_xml_child(body, "languagerules") : NULL;
    const ll_mini_xml_node *maprules = body ? ll_mini_xml_child(body, "maprules") : NULL;
    srx_lang_node *langs = NULL;
    size_t n_langs = 0, cap_langs = 0;
    if (langrules) {
        for (size_t i = 0; i < langrules->n_children; i++) {
            ll_mini_xml_node *lr = langrules->children[i];
            if (strcmp(lr->name, "languagerule") != 0) continue;
            char *name = xml_attr_dup(lr, "languagerulename");
            if (!name) continue;
            if (n_langs == cap_langs) {
                cap_langs = cap_langs ? cap_langs * 2 : 32;
                srx_lang_node *ni = (srx_lang_node *)realloc(langs, cap_langs * sizeof(srx_lang_node));
                if (!ni) {
                    free(name);
                    break;
                }
                langs = ni;
            }
            langs[n_langs].name = name;
            langs[n_langs].node = lr;
            n_langs++;
        }
    }
    srx_map_ent *maps = NULL;
    size_t n_maps = 0, cap_maps = 0;
    if (maprules) {
        for (size_t i = 0; i < maprules->n_children; i++) {
            ll_mini_xml_node *lm = maprules->children[i];
            if (strcmp(lm->name, "languagemap") != 0) continue;
            char *pat = xml_attr_dup(lm, "languagepattern");
            char *rname = xml_attr_dup(lm, "languagerulename");
            if (!pat || !rname) {
                free(pat);
                free(rname);
                continue;
            }
            if (n_maps == cap_maps) {
                cap_maps = cap_maps ? cap_maps * 2 : 32;
                srx_map_ent *ni = (srx_map_ent *)realloc(maps, cap_maps * sizeof(srx_map_ent));
                if (!ni) {
                    free(pat);
                    free(rname);
                    break;
                }
                maps = ni;
            }
            maps[n_maps].pattern = pat;
            maps[n_maps].rule_name = rname;
            n_maps++;
        }
    }
    int failed = 0;
    /* Select language rules in map order. */
    for (size_t mi = 0; mi < n_maps && !failed; mi++) {
        ll_regex *lang_re = NULL;
        if (ll_regex_compile(&srx->pool, maps[mi].pattern, 0, 1, &lang_re, err, errsz) != 0) {
            failed = 1;
            break;
        }
        if (!ll_regex_match(lang_re, lang_code)) continue;
        srx_lang_node *ln = NULL;
        for (size_t li = 0; li < n_langs; li++) {
            if (strcmp(langs[li].name, maps[mi].rule_name) == 0) {
                ln = &langs[li];
                break;
            }
        }
        if (!ln) continue;
        for (size_t ri = 0; ri < ln->node->n_children && !failed; ri++) {
            const ll_mini_xml_node *rn = ln->node->children[ri];
            if (strcmp(rn->name, "rule") != 0) continue;
            int is_break = xml_attr_is(rn, "break", "yes");
            const ll_mini_xml_node *bn = ll_mini_xml_child(rn, "beforebreak");
            const ll_mini_xml_node *an = ll_mini_xml_child(rn, "afterbreak");
            const char *btxt = bn ? ll_mini_xml_text(bn) : "";
            const char *atxt = an ? ll_mini_xml_text(an) : "";
            /* What is before a break is searched for; what is before an
             * exception has to end where the break is. */
            ll_regex *bre = srx_compile(srx, is_break ? "" : "(?:", btxt, is_break ? "" : ")\\z",
                                        err, errsz);
            ll_regex *are = srx_compile(srx, "\\G(?:", atxt, ")", err, errsz);
            if (!bre || !are) {
                failed = 1;
                break;
            }
            if (is_break) {
                srx_break b;
                b.before = bre;
                b.after = are;
                b.n_exceptions = srx->flat.n_excs;
                srx_add_break(&srx->flat, b);
            } else {
                srx_exc e;
                e.before = bre;
                e.after = are;
                srx_add_exc(&srx->flat, e);
            }
        }
        if (!cascade) break;
    }
    for (size_t i = 0; i < n_langs; i++) free(langs[i].name);
    free(langs);
    for (size_t i = 0; i < n_maps; i++) {
        free(maps[i].pattern);
        free(maps[i].rule_name);
    }
    free(maps);
    ll_mini_xml_free(doc);
    if (failed) {
        ll_srx_free(srx);
        return NULL;
    }
    srx->loaded = 1;
    return srx;
}

void ll_srx_free(ll_srx *srx) {
    if (!srx) return;
    ll_regex_pool_free(&srx->pool);
    free(srx->flat.breaks);
    free(srx->flat.excs);
    free(srx);
}

typedef struct {
    const srx_break *rule;
    int found;
    size_t start_pos;
    size_t break_pos;
    size_t resume;
    pcre2_match_data *md_before;
    pcre2_match_data *md_after;
} srx_state;

/* How far before a break an exception is looked for, in bytes. LanguageTool's
 * segmenter turns each unbounded repetition of an exception into at most 100
 * characters, so this holds the longest of them; looking from the start of the
 * text took time with the square of its length. */
#define SRX_LOOKBACK 2048

static int srx_match(const ll_regex *re, const char *text, size_t len, size_t from, uint32_t utf,
                     pcre2_match_data *md) {
    int rc = pcre2_match(re->code, (PCRE2_SPTR)text, len, from, utf, md, NULL);
    if (rc == PCRE2_ERROR_JIT_STACKLIMIT)
        rc = pcre2_match(re->code, (PCRE2_SPTR)text, len, from, utf | PCRE2_NO_JIT, md, NULL);
    return rc;
}

static int srx_find_next(const srx_break *rule, const char *text, size_t len, size_t from,
                         uint32_t utf,
                         pcre2_match_data *md_before, pcre2_match_data *md_after,
                         size_t *out_start, size_t *out_break, size_t *out_resume) {
    if (!rule->before || !rule->before->code || !rule->after || !rule->after->code) return 0;
    size_t pos = from;
    while (pos <= len) {
        int rc = srx_match(rule->before, text, len, pos, utf, md_before);
        if (rc < 0) return 0;
        PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md_before);
        size_t ms = (size_t)ov[0], me = (size_t)ov[1];
        int rc2 = srx_match(rule->after, text, len, me, utf, md_after);
        if (rc2 >= 0) {
            *out_start = ms;
            *out_break = me;
            *out_resume = me > ms ? me : ms + 1;
            return 1;
        }
        pos = me > ms ? me : ms + 1;
    }
    return 0;
}

static int srx_exception_matches(const ll_srx *srx, size_t n_exceptions, const char *text, size_t len,
                                 size_t break_pos, uint32_t utf, pcre2_match_data *md_before,
                                 pcre2_match_data *md_after) {
    size_t from = break_pos > SRX_LOOKBACK ? break_pos - SRX_LOOKBACK : 0;
    while (from > 0 && ((unsigned char)text[from] & 0xC0) == 0x80) from--;
    for (size_t i = 0; i < n_exceptions && i < srx->flat.n_excs; i++) {
        const srx_exc *e = &srx->flat.excs[i];
        if (!e->before || !e->before->code || !e->after || !e->after->code) continue;
        int rc_after = srx_match(e->after, text, len, break_pos, utf, md_after);
        if (rc_after < 0) continue;
        int rc_before = srx_match(e->before, text, break_pos, from, utf, md_before);
        if (rc_before >= 0) return 1;
    }
    return 0;
}

int ll_srx_segment(const ll_srx *srx, const char *text, size_t **out_starts, size_t **out_ends,
                   size_t *out_n) {
    memset(out_starts, 0, sizeof(size_t *));
    memset(out_ends, 0, sizeof(size_t *));
    *out_n = 0;
    size_t len = text ? strlen(text) : 0;
    size_t cap = 8, n = 0;
    size_t *starts = (size_t *)malloc(cap * sizeof(size_t));
    size_t *ends = (size_t *)malloc(cap * sizeof(size_t));
    if (!starts || !ends) {
        free(starts);
        free(ends);
        return -1;
    }
    if (len == 0) {
        *out_starts = starts;
        *out_ends = ends;
        *out_n = 0;
        return 0;
    }
    if (!srx || srx->flat.n_breaks == 0) {
        starts[0] = 0;
        ends[0] = len;
        *out_starts = starts;
        *out_ends = ends;
        *out_n = 1;
        return 0;
    }
    size_t nb = srx->flat.n_breaks;
    /* Checked once here: PCRE2 would check the rest of the text on each match. */
    uint32_t utf = ll_utf8_validate(text, len) ? PCRE2_NO_UTF_CHECK : 0;
    srx_state *states = (srx_state *)calloc(nb, sizeof(srx_state));
    if (!states) {
        free(starts);
        free(ends);
        return -1;
    }
    for (size_t i = 0; i < nb; i++) {
        states[i].rule = &srx->flat.breaks[i];
        states[i].md_before = pcre2_match_data_create_from_pattern(states[i].rule->before->code, NULL);
        states[i].md_after = pcre2_match_data_create_from_pattern(states[i].rule->after->code, NULL);
        if (!states[i].md_before || !states[i].md_after) continue;
        states[i].found = srx_find_next(states[i].rule, text, len, 0, utf, states[i].md_before,
                                        states[i].md_after, &states[i].start_pos,
                                        &states[i].break_pos, &states[i].resume);
    }
    size_t seg_start = 0;
    for (;;) {
        srx_state *minst = NULL;
        size_t min_pos = (size_t)-1;
        for (size_t i = 0; i < nb; i++) {
            if (!states[i].found || !states[i].md_before || !states[i].md_after) continue;
            if (states[i].break_pos < min_pos) {
                min_pos = states[i].break_pos;
                minst = &states[i];
            }
        }
        if (!minst) {
            if (len > seg_start) {
                if (n == cap) {
                    cap *= 2;
                    starts = (size_t *)realloc(starts, cap * sizeof(size_t));
                    ends = (size_t *)realloc(ends, cap * sizeof(size_t));
                }
                starts[n] = seg_start;
                ends[n] = len;
                n++;
            }
            break;
        }
        size_t end = minst->break_pos;
        int accepted = 0;
        if (end > seg_start) {
            if (!srx_exception_matches(srx, minst->rule->n_exceptions, text, len, end, utf,
                                       minst->md_before, minst->md_after)) {
                if (n == cap) {
                    cap *= 2;
                    starts = (size_t *)realloc(starts, cap * sizeof(size_t));
                    ends = (size_t *)realloc(ends, cap * sizeof(size_t));
                }
                starts[n] = seg_start;
                ends[n] = end;
                n++;
                seg_start = end;
                accepted = 1;
                /* cutMatchers */
                for (size_t i = 0; i < nb; i++) {
                    if (!states[i].found || !states[i].md_before || !states[i].md_after) continue;
                    if (states[i].start_pos < end) {
                        states[i].found = srx_find_next(states[i].rule, text, len, end, utf,
                                                        states[i].md_before, states[i].md_after,
                                                        &states[i].start_pos, &states[i].break_pos,
                                                        &states[i].resume);
                    }
                }
            }
        }
        (void)accepted;
        /* moveMatchers */
        for (size_t i = 0; i < nb; i++) {
            if (!states[i].found || !states[i].md_before || !states[i].md_after) continue;
            while (states[i].found && states[i].break_pos <= end) {
                states[i].found = srx_find_next(states[i].rule, text, len, states[i].resume, utf,
                                                states[i].md_before, states[i].md_after,
                                                &states[i].start_pos, &states[i].break_pos,
                                                &states[i].resume);
            }
        }
    }
    for (size_t i = 0; i < nb; i++) {
        if (states[i].md_before) pcre2_match_data_free(states[i].md_before);
        if (states[i].md_after) pcre2_match_data_free(states[i].md_after);
    }
    free(states);
    *out_starts = starts;
    *out_ends = ends;
    *out_n = n;
    return 0;
}
