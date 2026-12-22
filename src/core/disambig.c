#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef LL_USE_XML
static char *arena_attr(ll_parse_ctx *ctx, xmlNodePtr node, const char *name) {
    char *v = ll_xml_attr(node, name);
    if (!v) return NULL;
    char *r = ll_arena_strdup(ctx->arena, v);
    free(v);
    return r;
}
#endif

#ifdef LL_USE_XML
static ll_disambig_action parse_action(const char *s) {
    if (!s) return LL_ACT_NONE;
    if (strcmp(s, "add") == 0) return LL_ACT_ADD;
    if (strcmp(s, "remove") == 0) return LL_ACT_REMOVE;
    if (strcmp(s, "filter") == 0) return LL_ACT_FILTER;
    if (strcmp(s, "filterall") == 0) return LL_ACT_FILTERALL;
    if (strcmp(s, "replace") == 0) return LL_ACT_REPLACE;
    if (strcmp(s, "unify") == 0) return LL_ACT_UNIFY;
    if (strcmp(s, "ignore_spelling") == 0) return LL_ACT_IGNORE_SPELLING;
    if (strcmp(s, "immunize") == 0) return LL_ACT_IMMUNIZE;
    if (strcmp(s, "addchunk") == 0) return LL_ACT_ADDCHUNK;
    return LL_ACT_NONE;
}

static int parse_disambig_rule(ll_parse_ctx *ctx, xmlNodePtr n, const char *group_id,
                               const char *group_name, ll_pattern **group_antis, size_t n_group_antis,
                               ll_disambig_rule *r) {
    memset(r, 0, sizeof(*r));
    r->id = arena_attr(ctx, n, "id");
    if (!r->id || !*r->id) r->id = group_id ? ll_arena_strdup(ctx->arena, group_id) : ll_arena_strdup(ctx->arena, "");
    r->name = arena_attr(ctx, n, "name");
    if (!r->name || !*r->name) r->name = group_name ? ll_arena_strdup(ctx->arena, group_name) : ll_arena_strdup(ctx->arena, "");
    xmlNodePtr pn = ll_xml_child(n, "pattern");
    if (!pn) {
        r->unsupported = ll_arena_strdup(ctx->arena, "no pattern");
    } else {
        int cs = ll_xml_attr_is(pn, "case_sensitive", "yes");
        ll_pattern **pats = NULL;
        size_t np = 0;
        if (ll_parse_pattern_node(ctx, pn, cs, &pats, &np) != 0) {
            r->unsupported = ll_arena_strdup(ctx->arena, ctx->err[0] ? ctx->err : "pattern parse error");
            ctx->failed = 0;
        } else {
            r->patterns = pats;
            r->n_patterns = np;
        }
    }
    size_t cap_a = 0;
    for (size_t i = 0; i < n_group_antis; i++) {
        if (r->n_anti == cap_a) {
            cap_a = cap_a ? cap_a * 2 : 8;
            r->anti_patterns = (ll_pattern **)ll_arena_grow(ctx->arena, r->anti_patterns,
                                                            r->n_anti * sizeof(ll_pattern *),
                                                            cap_a * sizeof(ll_pattern *));
        }
        r->anti_patterns[r->n_anti++] = group_antis[i];
    }
    for (xmlNodePtr an = n->children; an; an = an->next) {
        if (!ll_xml_is(an, "antipattern")) continue;
        int acs = ll_xml_attr_is(an, "case_sensitive", "yes");
        ll_pattern **apats = NULL;
        size_t nap = 0;
        if (ll_parse_pattern_node(ctx, an, acs, &apats, &nap) != 0) {
            ctx->failed = 0;
            continue;
        }
        for (size_t i = 0; i < nap; i++) {
            if (r->n_anti == cap_a) {
                cap_a = cap_a ? cap_a * 2 : 8;
                r->anti_patterns = (ll_pattern **)ll_arena_grow(ctx->arena, r->anti_patterns,
                                                                r->n_anti * sizeof(ll_pattern *),
                                                                cap_a * sizeof(ll_pattern *));
            }
            r->anti_patterns[r->n_anti++] = apats[i];
        }
    }
    xmlNodePtr f = ll_xml_child(n, "filter");
    if (f) {
        char *cls = arena_attr(ctx, f, "class");
        char *args = arena_attr(ctx, f, "args");
        if (cls && (strcmp(cls, "org.languagetool.rules.IsEnglishWordFilter") == 0 ||
                    strcmp(cls, "org.languagetool.rules.en.NoDisambiguationEnglishPartialPosTagFilter") == 0)) {
            r->filter_class = cls;
            r->filter_args = args ? args : ll_arena_strdup(ctx->arena, "");
        } else {
            r->unsupported = cls ? cls : ll_arena_strdup(ctx->arena, "filter");
        }
    }
    xmlNodePtr dn = ll_xml_child(n, "disambig");
    if (!dn) {
        if (!r->unsupported) r->unsupported = ll_arena_strdup(ctx->arena, "no disambig");
    } else {
        char *act = arena_attr(ctx, dn, "action");
        r->action = act ? parse_action(act) : LL_ACT_REPLACE;
        r->postag = arena_attr(ctx, dn, "postag");
        /* <disambig><match no="N" postag="..."/></disambig>: LanguageTool
         * filters the marker token's readings by the <match> postag regex. */
        int has_match_ref = 0;
        for (xmlNodePtr mn = dn->children; mn; mn = mn->next) {
            if (!ll_xml_is(mn, "match")) continue;
            char *mp = arena_attr(ctx, mn, "postag");
            if (mp && *mp) {
                r->postag = mp;
                has_match_ref = 1;
                if (!act) r->action = LL_ACT_FILTER;
            }
            break;
        }
        if (has_match_ref && r->action == LL_ACT_REPLACE) r->action = LL_ACT_FILTER;
        if (r->postag && *r->postag) {
            if (ll_regex_compile(ctx->regex_pool, r->postag, 0, 1, &r->postag_re,
                                 ctx->err, ctx->errsz) != 0) {
                r->unsupported = ll_arena_strdup(ctx->arena, ctx->err);
                ctx->failed = 0;
            }
        }
        size_t cap_w = 0;
        for (xmlNodePtr wd = dn->children; wd; wd = wd->next) {
            if (!ll_xml_is(wd, "wd")) continue;
            if (r->n_wds == cap_w) {
                cap_w = cap_w ? cap_w * 2 : 4;
                r->wds = (ll_wd *)ll_arena_grow(ctx->arena, r->wds, r->n_wds * sizeof(ll_wd),
                                                cap_w * sizeof(ll_wd));
            }
            r->wds[r->n_wds].pos = arena_attr(ctx, wd, "pos");
            r->wds[r->n_wds].lemma = arena_attr(ctx, wd, "lemma");
            r->n_wds++;
        }
    }
    return 0;
}

#endif

/* ------------------------------------------------------------------ */
/* Global spelling chunker (spelling_global.txt, tag NPCN000)          */
/* ------------------------------------------------------------------ */

typedef struct ll_chunk_entry {
    char *tag;
    char *lemma;
} ll_chunk_entry;

static void chunk_entry_free(void *p) {
    ll_chunk_entry *e = (ll_chunk_entry *)p;
    if (!e) return;
    free(e->tag);
    free(e->lemma);
    free(e);
}

static int is_camel_case_lt(const char *s) {
    /* StringTools.isCamelCase: matches [a-z]+[A-Z][A-Za-z]+ */
    if (!s || !*s) return 0;
    const char *p = s;
    while (*p >= 'a' && *p <= 'z') p++;
    if (p == s) return 0;
    if (!(*p >= 'A' && *p <= 'Z')) return 0;
    p++;
    if (!*p) return 0;
    while (*p) {
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z'))) return 0;
        p++;
    }
    return 1;
}

static void add_global_chunk_entry(ll_strmap *map, const char *variant, const char *lemma) {
    ll_chunk_entry *e = (ll_chunk_entry *)calloc(1, sizeof(ll_chunk_entry));
    if (!e) return;
    e->tag = strdup("NPCN000");
    e->lemma = strdup(lemma);
    if (!e->tag || !e->lemma || ll_strmap_put(map, variant, e, chunk_entry_free) != 0)
        chunk_entry_free(e);
}

static void load_global_spelling_chunker(ll_disambiguator *d, const char *path) {
    char *content = NULL;
    char dummy[128];
    if (ll_read_file(path, &content, NULL, dummy, sizeof(dummy)) != 0) return;
    char *saveptr = NULL;
    for (char *line = strtok_r(content, "\n", &saveptr); line; line = strtok_r(NULL, "\n", &saveptr)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\r' || line[l - 1] == '\n')) line[--l] = '\0';
        while (*line && isspace((unsigned char)*line)) line++;
        l = strlen(line);
        while (l > 0 && isspace((unsigned char)line[l - 1])) line[--l] = '\0';
        if (!*line || *line == '#') continue;
        if (strncmp(line, "#separatorRegExp=", 17) == 0) continue;
        char *hash = strchr(line, '#');
        if (hash) {
            *hash = '\0';
            l = strlen(line);
            while (l > 0 && isspace((unsigned char)line[l - 1])) line[--l] = '\0';
        }
        if (!*line) continue;
        char *lemma = line;
        int has_space = strchr(lemma, ' ') != NULL && strchr(lemma, ' ') > lemma;
        add_global_chunk_entry(has_space ? &d->global_space : &d->global_no_space, lemma, lemma);
        if (!is_camel_case_lt(lemma)) {
            char *up = ll_utf8_toupper(lemma);
            if (up) {
                if (strcmp(up, lemma) != 0)
                    add_global_chunk_entry(has_space ? &d->global_space : &d->global_no_space, up, lemma);
                free(up);
            }
        }
        {
            char *fc = ll_utf8_upper_first(lemma);
            if (fc) {
                if (strcmp(fc, lemma) != 0)
                    add_global_chunk_entry(has_space ? &d->global_space : &d->global_no_space, fc, lemma);
                free(fc);
            }
        }
    }
    free(content);
}

/* ------------------------------------------------------------------ */
/* Multiwords                                                         */
/* ------------------------------------------------------------------ */

static void multiword_free(void *p) {
    ll_multiword_entry *e = (ll_multiword_entry *)p;
    if (!e) return;
    free(e->tag);
    free(e->lemma);
    free(e);
}

static int is_camel_case_form(const char *s) {
    if (!s || !*s) return 0;
    int upper_after = 0, has_lower = 0;
    for (const char *p = s + 1; *p; p++) {
        if (*p >= 'A' && *p <= 'Z') upper_after = 1;
        if (*p >= 'a' && *p <= 'z') has_lower = 1;
    }
    return upper_after && has_lower;
}

static void add_multiword_variant(ll_disambiguator *d, const char *variant, const char *tag,
                                  const char *lemma, int tokens, int overwrite) {
    if (!variant || !*variant) return;
    if (!overwrite && ll_strmap_get(&d->multiwords, variant)) return;
    ll_multiword_entry *e = (ll_multiword_entry *)calloc(1, sizeof(ll_multiword_entry));
    if (!e) return;
    e->tag = strdup(tag);
    e->lemma = strdup(lemma);
    e->tokens = tokens;
    if (ll_strmap_put(&d->multiwords, variant, e, multiword_free) != 0) multiword_free(e);
}

static void load_multiwords(ll_disambiguator *d, const char *path) {
    char *content = NULL;
    char dummy[128];
    if (ll_read_file(path, &content, NULL, dummy, sizeof(dummy)) != 0) return;
    char *saveptr = NULL;
    for (char *line = strtok_r(content, "\n", &saveptr); line; line = strtok_r(NULL, "\n", &saveptr)) {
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
        char *sep = strpbrk(line, "\t;");
        if (!sep) continue;
        *sep = '\0';
        char *form = line;
        char *tag = sep + 1;
        while (*tag && isspace((unsigned char)*tag)) tag++;
        /* trim tag */
        size_t tl = strlen(tag);
        while (tl > 0 && isspace((unsigned char)tag[tl - 1])) tag[--tl] = '\0';
        if (!*form || !*tag) continue;
        int tokens = 1;
        for (const char *p = form; *p; p++)
            if (*p == ' ') tokens++;
        add_multiword_variant(d, form, tag, form, tokens, 1);
        if (d->multiword_auto_case) {
            if (!is_camel_case_form(form)) {
                char *up = ll_utf8_toupper(form);
                if (up) {
                    if (strcmp(up, form) != 0) add_multiword_variant(d, up, tag, form, tokens, 0);
                    free(up);
                }
            }
            char *fc = ll_utf8_upper_first(form);
            if (fc) {
                if (strcmp(fc, form) != 0) add_multiword_variant(d, fc, tag, form, tokens, 0);
                free(fc);
            }
        }
    }
    free(content);
}

/* ------------------------------------------------------------------ */
/* Loading                                                            */
/* ------------------------------------------------------------------ */

#ifdef LL_USE_XML
static int parse_rules_doc(ll_disambiguator *d, ll_parse_ctx *ctx, xmlDocPtr doc,
                           size_t *cap_r) {
    xmlNodePtr root = xmlDocGetRootElement(doc);
    if (!root) {
        ll_set_error(ctx->err, ctx->errsz, "empty disambiguation XML");
        return -1;
    }
    for (xmlNodePtr ch = root->children; ch; ch = ch->next) {
        if (ll_xml_is(ch, "rule")) {
            ll_disambig_rule r;
            if (parse_disambig_rule(ctx, ch, "", "", NULL, 0, &r) != 0) {
                return -1;
            }
            if (d->n_rules == *cap_r) {
                *cap_r = *cap_r ? *cap_r * 2 : 64;
                d->rules = (ll_disambig_rule *)realloc(d->rules, *cap_r * sizeof(ll_disambig_rule));
            }
            d->rules[d->n_rules++] = r;
        } else if (ll_xml_is(ch, "rulegroup")) {
            char *gid = arena_attr(ctx, ch, "id");
            char *gname = arena_attr(ctx, ch, "name");
            ll_pattern **gantis = NULL;
            size_t ng = 0, capg = 0;
            for (xmlNodePtr gc = ch->children; gc; gc = gc->next) {
                if (!ll_xml_is(gc, "antipattern")) continue;
                int acs = ll_xml_attr_is(gc, "case_sensitive", "yes");
                ll_pattern **apats = NULL;
                size_t nap = 0;
                if (ll_parse_pattern_node(ctx, gc, acs, &apats, &nap) != 0) {
                    ctx->failed = 0;
                    continue;
                }
                for (size_t i = 0; i < nap; i++) {
                    if (ng == capg) {
                        capg = capg ? capg * 2 : 8;
                        gantis = (ll_pattern **)ll_arena_grow(ctx->arena, gantis, ng * sizeof(ll_pattern *),
                                                              capg * sizeof(ll_pattern *));
                    }
                    gantis[ng++] = apats[i];
                }
            }
            for (xmlNodePtr rc = ch->children; rc; rc = rc->next) {
                if (!ll_xml_is(rc, "rule")) continue;
                ll_disambig_rule r;
                if (parse_disambig_rule(ctx, rc, gid, gname, gantis, ng, &r) != 0) {
                    return -1;
                }
                if (d->n_rules == *cap_r) {
                    *cap_r = *cap_r ? *cap_r * 2 : 64;
                    d->rules = (ll_disambig_rule *)realloc(d->rules, *cap_r * sizeof(ll_disambig_rule));
                }
                d->rules[d->n_rules++] = r;
            }
        }
    }
    return 0;
}

int ll_disambiguator_load(ll_disambiguator *d, ll_parse_ctx *ctx,
                          const char *disambig_path, const char *entities_path,
                          const char *global_disambig_path, const char *multiwords_path,
                          const char *spelling_global_path,
                          int multiword_auto_case, int multiword_remove_previous_tags) {
    memset(d, 0, sizeof(*d));
    d->max_multi_len = 20;
    d->multiword_auto_case = multiword_auto_case;
    d->multiword_remove_previous_tags = multiword_remove_previous_tags;
    ll_strmap_init(&d->multiwords);
    ll_strmap_init(&d->global_no_space);
    ll_strmap_init(&d->global_space);
    size_t cap_r = 0;
    xmlDocPtr doc = ll_xml_load_rules(disambig_path, entities_path, ctx->err, ctx->errsz);
    if (!doc) return -1;
    xmlNodePtr root = xmlDocGetRootElement(doc);
    if (!root) {
        ll_set_error(ctx->err, ctx->errsz, "empty disambiguation XML");
        xmlFreeDoc(doc);
        return -1;
    }
    if (ll_parse_unifier_config(ctx, root, &d->unifier) != 0) {
        xmlFreeDoc(doc);
        return -1;
    }
    int rc = parse_rules_doc(d, ctx, doc, &cap_r);
    xmlFreeDoc(doc);
    if (rc != 0) return -1;
    if (global_disambig_path && *global_disambig_path) {
        xmlDocPtr gdoc = ll_xml_load_rules(global_disambig_path, NULL, ctx->err, ctx->errsz);
        if (!gdoc) return -1;
        rc = parse_rules_doc(d, ctx, gdoc, &cap_r);
        xmlFreeDoc(gdoc);
        if (rc != 0) return -1;
    }
    load_multiwords(d, multiwords_path);
    if (spelling_global_path && *spelling_global_path)
        load_global_spelling_chunker(d, spelling_global_path);
    return 0;
}
#else
int ll_disambiguator_load(ll_disambiguator *d, ll_parse_ctx *ctx,
                          const char *disambig_path, const char *entities_path,
                          const char *global_disambig_path, const char *multiwords_path,
                          const char *spelling_global_path,
                          int multiword_auto_case, int multiword_remove_previous_tags) {
    (void)d; (void)ctx; (void)disambig_path; (void)entities_path; (void)global_disambig_path;
    (void)multiwords_path; (void)spelling_global_path; (void)multiword_auto_case;
    (void)multiword_remove_previous_tags;
    ll_set_error(ctx ? ctx->err : NULL, ctx ? ctx->errsz : 0,
                 "XML disambiguation loading not compiled in (build with LL_USE_XML=ON)");
    return -1;
}
#endif

int ll_disambiguator_load_pack(ll_disambiguator *d, ll_parse_ctx *ctx,
                               const char *pack_path, const char *multiwords_path,
                               const char *spelling_global_path,
                               int multiword_auto_case, int multiword_remove_previous_tags) {
    memset(d, 0, sizeof(*d));
    if (ll_pack_load_disambiguator(pack_path, d, ctx) != 0) return -1;
    d->max_multi_len = 20;
    d->multiword_auto_case = multiword_auto_case;
    d->multiword_remove_previous_tags = multiword_remove_previous_tags;
    load_multiwords(d, multiwords_path);
    if (spelling_global_path && *spelling_global_path)
        load_global_spelling_chunker(d, spelling_global_path);
    return 0;
}

void ll_disambiguator_free(ll_disambiguator *d) {
    if (!d) return;
    free(d->rules);
    ll_strmap_free(&d->multiwords, multiword_free);
    ll_strmap_free(&d->global_no_space, chunk_entry_free);
    ll_strmap_free(&d->global_space, chunk_entry_free);
    for (int i = 0; i < 2; i++) ll_mw_chunker_free(d->chunkers[i]);
    if (d->has_english) ll_tagger_free(&d->english_tagger);
    memset(d, 0, sizeof(*d));
}

/* ------------------------------------------------------------------ */
/* Actions                                                            */
/* ------------------------------------------------------------------ */

static int token_is_tagged(const ll_token *tok) {
    for (size_t i = 0; i < tok->n_readings; i++)
        if (tok->readings[i].pos && tok->readings[i].pos[0]) return 1;
    return 0;
}

/* Has a POS tag other than the SENT_END/PARA_END markers. */
static int token_is_tagged_word(const ll_token *tok) {
    for (size_t i = 0; i < tok->n_readings; i++) {
        const char *p = tok->readings[i].pos;
        if (p && *p && strcmp(p, "SENT_END") != 0 && strcmp(p, "PARA_END") != 0) return 1;
    }
    return 0;
}

static int token_pos_unknown_lt(const ll_token *tok) {
    int n = 0, nullpos = 0;
    for (size_t i = 0; i < tok->n_readings; i++) {
        const char *p = tok->readings[i].pos;
        if (p && (strcmp(p, "SENT_END") == 0 || strcmp(p, "PARA_END") == 0)) continue;
        n++;
        if (!p || !*p) nullpos++;
    }
    return n == 1 && nullpos == 1;
}

static void add_chunk_tag_reading(ll_token *tok, const char *tag, const char *lemma) {
    ll_token_add_reading(tok, tok->text, lemma, tag);
}

static void apply_global_chunker(ll_disambiguator *d, ll_sentence *s) {
    ll_token *toks = s->tokens;
    int n = (int)s->n_tokens;
    for (int i = 1; i < n; i++) {
        /* space-separated multiword entries */
        if (d->global_space.n > 0) {
            size_t cap = 128, len = 0;
            char *buf = (char *)malloc(cap);
            if (buf) {
                buf[0] = '\0';
                for (int j = i; j < n && j - i < 20; j++) {
                    if (j > i && !toks[j].whitespace_before) {
                        /* no-space continuation: still append without space */
                    }
                    const char *txt = toks[j].text ? toks[j].text : "";
                    size_t tl = strlen(txt);
                    size_t extra = tl + 2;
                    if (len + extra > cap) {
                        while (len + extra > cap) cap *= 2;
                        char *nb = (char *)realloc(buf, cap);
                        if (!nb) break;
                        buf = nb;
                    }
                    if (j > i && toks[j].whitespace_before) buf[len++] = ' ';
                    memcpy(buf + len, txt, tl);
                    len += tl;
                    buf[len] = '\0';
                    ll_chunk_entry *e = (ll_chunk_entry *)ll_strmap_get(&d->global_space, buf);
                    if (e) {
                        if (d->global_ignore_spelling_only) {
                            for (int k = i; k <= j; k++) toks[k].ignore_spelling = 1;
                        } else if (i == j) {
                            if (token_pos_unknown_lt(&toks[i]))
                                add_chunk_tag_reading(&toks[i], e->tag, e->lemma);
                        } else {
                            add_chunk_tag_reading(&toks[i], "<NPCN000>", e->lemma);
                            add_chunk_tag_reading(&toks[j], "</NPCN000>", e->lemma);
                        }
                    }
                }
                free(buf);
            }
        }
        /* no-space entries (single tokens and concatenations without whitespace) */
        if (d->global_no_space.n > 0) {
            size_t cap = 128, len = 0;
            char *buf = (char *)malloc(cap);
            if (buf) {
                buf[0] = '\0';
                for (int j = i; j < n && j - i < 20; j++) {
                    if (j > i && toks[j].whitespace_before) break;
                    const char *txt = toks[j].text ? toks[j].text : "";
                    size_t tl = strlen(txt);
                    if (len + tl + 2 > cap) {
                        while (len + tl + 2 > cap) cap *= 2;
                        char *nb = (char *)realloc(buf, cap);
                        if (!nb) break;
                        buf = nb;
                    }
                    memcpy(buf + len, txt, tl);
                    len += tl;
                    buf[len] = '\0';
                    ll_chunk_entry *e = (ll_chunk_entry *)ll_strmap_get(&d->global_no_space, buf);
                    if (e) {
                        if (d->global_ignore_spelling_only) {
                            for (int k = i; k <= j; k++) toks[k].ignore_spelling = 1;
                        } else if (i == j) {
                            if (token_pos_unknown_lt(&toks[i]))
                                add_chunk_tag_reading(&toks[i], e->tag, e->lemma);
                        } else {
                            add_chunk_tag_reading(&toks[i], "<NPCN000>", e->lemma);
                            add_chunk_tag_reading(&toks[j], "</NPCN000>", e->lemma);
                        }
                    }
                }
                free(buf);
            }
        }
    }
}

static void token_add_reading_lt(ll_token *tok, const char *lemma, const char *pos) {
    if (tok->n_readings > 0) {
        ll_reading *last = &tok->readings[tok->n_readings - 1];
        if (!last->pos || !*last->pos) {
            free(last->token);
            free(last->lemma);
            free(last->pos);
            tok->n_readings--;
        }
    }
    ll_token_add_reading(tok, tok->text, lemma, pos);
}

static void apply_multiwords(ll_disambiguator *d, ll_sentence *s) {
    ll_token *toks = s->tokens;
    int n = (int)s->n_tokens;
    for (int i = 1; i < n; i++) {
        size_t cap = 64, len = 0;
        char *buf = (char *)malloc(cap);
        if (!buf) return;
        buf[0] = '\0';
        int best_len = 0;
        ll_multiword_entry *best = NULL;
        for (int j = i; j < n && j - i < d->max_multi_len; j++) {
            size_t add = strlen(toks[j].text) + 2;
            if (len + add > cap) {
                cap = (len + add) * 2;
                char *nb = (char *)realloc(buf, cap);
                if (!nb) break;
                buf = nb;
            }
            if (j > i && toks[j].whitespace_before) buf[len++] = ' ';
            size_t tl = strlen(toks[j].text);
            memcpy(buf + len, toks[j].text, tl);
            len += tl;
            buf[len] = '\0';
            ll_multiword_entry *e = (ll_multiword_entry *)ll_strmap_get(&d->multiwords, buf);
            if (e) {
                best_len = j - i + 1;
                best = e;
            }
        }
        free(buf);
        if (best_len == 0 || !best) continue;
        if (d->multiword_ignore_spelling) {
            for (int k = i; k < i + best_len && k < n; k++) toks[k].ignore_spelling = 1;
        }
        if (strcmp(best->tag, "_NONE_") == 0) {
            i += best_len - 1;
            continue;
        }
        if (best_len == 1) {
            if (d->multiword_remove_previous_tags && !d->multiword_ignore_spelling) {
                if (strcmp(best->tag, "NPCN000") == 0 && token_is_tagged(&toks[i])) continue;
                ll_reading *arr = NULL;
                size_t rn = 0, rcap = 0;
                ll_readings_push(&arr, &rn, &rcap, toks[i].text, best->lemma, best->tag);
                ll_token_set_readings(&toks[i], arr, rn);
            } else {
                if (strcmp(best->tag, "NPCN000") == 0 && token_is_tagged(&toks[i]) &&
                    !token_pos_unknown_lt(&toks[i]))
                    continue;
                token_add_reading_lt(&toks[i], best->lemma, best->tag);
            }
            continue;
        }
        if (d->multiword_remove_previous_tags) {
            char next_tag[32];
            if (strncmp(best->tag, "NC", 2) == 0 && strlen(best->tag) >= 4) {
                snprintf(next_tag, sizeof(next_tag), "AQ0%.2s0", best->tag + 2);
            } else {
                snprintf(next_tag, sizeof(next_tag), "%s", best->tag);
            }
            {
                ll_reading *arr = NULL;
                size_t rn = 0, rcap = 0;
                ll_readings_push(&arr, &rn, &rcap, toks[i].text, best->lemma, best->tag);
                ll_token_set_readings(&toks[i], arr, rn);
            }
            for (int j = i + 1; j < i + best_len && j < n; j++) {
                ll_reading *arr = NULL;
                size_t rn = 0, rcap = 0;
                ll_readings_push(&arr, &rn, &rcap, toks[j].text, best->lemma, next_tag);
                ll_token_set_readings(&toks[j], arr, rn);
            }
        } else {
            char open_tag[64], close_tag[64];
            snprintf(open_tag, sizeof(open_tag), "<%s>", best->tag);
            snprintf(close_tag, sizeof(close_tag), "</%s>", best->tag);
            int last = i + best_len - 1;
            token_add_reading_lt(&toks[i], best->lemma, open_tag);
            if (last != i) token_add_reading_lt(&toks[last], best->lemma, close_tag);
        }
        i += best_len - 1;
    }
}

static int token_index_for_pt(const int *positions, int n_positions, int first_match, int k) {
    if (k < 0 || k >= n_positions) return -1;
    if (positions[k] == 0) return -1;
    int rep = 0;
    for (int l = 0; l <= k; l++) rep += positions[l];
    return first_match + rep - 1;
}

static void disambig_range(const ll_raw_match *m, int *first, int *last) {
    *first = m->first_marker != -1 ? m->first_marker : m->first_match;
    *last = m->last_marker != -1 ? m->last_marker : m->last_match;
}

static void build_single_reading(ll_token *tok, const char *lemma, const char *pos) {
    ll_reading *arr = NULL;
    size_t n = 0, cap = 0;
    ll_readings_push(&arr, &n, &cap, tok->text, lemma && *lemma ? lemma : tok->text, pos);
    ll_token_set_readings(tok, arr, n);
}

static int strvec_contains(const ll_strvec *v, const char *s) {
    for (size_t i = 0; i < v->n; i++)
        if (strcmp(v->items[i], s) == 0) return 1;
    return 0;
}

static void apply_unify_action(ll_disambig_rule *r, ll_pattern *pat, ll_token *tokens, int n_tokens,
                               const ll_raw_match *m, const ll_unifier_config *u) {
    if (!u) return;
    ll_unify_block **blocks = NULL;
    size_t n_blocks = 0, cap_b = 0;
    for (size_t i = 0; i < pat->n_tokens; i++) {
        ll_pattern_token *pt = pat->tokens[i];
        if (!pt->unify || pt->unify_neutral) continue;
        int seen = 0;
        for (size_t b = 0; b < n_blocks; b++)
            if (blocks[b] == pt->unify) {
                seen = 1;
                break;
            }
        if (!seen) {
            if (n_blocks == cap_b) {
                cap_b = cap_b ? cap_b * 2 : 4;
                blocks = (ll_unify_block **)realloc(blocks, cap_b * sizeof(ll_unify_block *));
            }
            blocks[n_blocks++] = pt->unify;
        }
    }
    for (size_t b = 0; b < n_blocks; b++) {
        ll_unify_block *blk = blocks[b];
        ll_strvec common = {0};
        int have_any = 0;
        typedef struct {
            ll_token *tok;
            ll_pattern_token *pt;
        } member;
        member *members = NULL;
        size_t n_members = 0, cap_m = 0;
        for (size_t k = 0; k < pat->n_tokens; k++) {
            ll_pattern_token *pt = pat->tokens[k];
            if (pt->unify != blk || pt->unify_neutral) continue;
            int idx = token_index_for_pt(m->positions, m->n_positions, m->first_match, (int)k);
            if (idx < 0 || idx >= n_tokens) continue;
            ll_token *tok = &tokens[idx];
            int no_real = ll_token_no_real_pos(tok);
            ll_strvec set = {0};
            for (size_t ri = 0; ri < tok->n_readings; ri++) {
                ll_reading *rd = &tok->readings[ri];
                if (!ll_pattern_token_matches(pt, rd, tok->whitespace_before, no_real)) continue;
                ll_strvec tuples = {0};
                if (ll_feature_tuples(rd, blk->features, blk->n_features, u, &tuples) != 0) {
                    ll_strvec_free(&tuples);
                    continue;
                }
                for (size_t ti = 0; ti < tuples.n; ti++)
                    if (!strvec_contains(&set, tuples.items[ti])) ll_strvec_push(&set, tuples.items[ti]);
                ll_strvec_free(&tuples);
            }
            if (n_members == cap_m) {
                cap_m = cap_m ? cap_m * 2 : 4;
                members = (member *)realloc(members, cap_m * sizeof(member));
            }
            members[n_members].tok = tok;
            members[n_members].pt = pt;
            n_members++;
            if (!have_any) {
                for (size_t si = 0; si < set.n; si++) ll_strvec_push(&common, set.items[si]);
                have_any = 1;
            } else {
                size_t w = 0;
                for (size_t ci = 0; ci < common.n; ci++) {
                    if (strvec_contains(&set, common.items[ci]))
                        common.items[w++] = common.items[ci];
                    else
                        free(common.items[ci]);
                }
                common.n = w;
            }
            ll_strvec_free(&set);
        }
        if (have_any && common.n > 0) {
            for (size_t mi = 0; mi < n_members; mi++) {
                ll_token *tok = members[mi].tok;
                ll_pattern_token *pt = members[mi].pt;
                int no_real = ll_token_no_real_pos(tok);
                ll_reading *kept = NULL;
                size_t kn = 0, kcap = 0;
                for (size_t ri = 0; ri < tok->n_readings; ri++) {
                    ll_reading *rd = &tok->readings[ri];
                    if (!ll_pattern_token_matches(pt, rd, tok->whitespace_before, no_real)) continue;
                    ll_strvec tuples = {0};
                    if (ll_feature_tuples(rd, blk->features, blk->n_features, u, &tuples) != 0) {
                        ll_strvec_free(&tuples);
                        continue;
                    }
                    int keep = 0;
                    for (size_t ti = 0; ti < tuples.n; ti++)
                        if (strvec_contains(&common, tuples.items[ti])) {
                            keep = 1;
                            break;
                        }
                    ll_strvec_free(&tuples);
                    if (keep) ll_readings_push(&kept, &kn, &kcap, rd->token, rd->lemma, rd->pos);
                }
                if (kn > 0) ll_token_set_readings(tok, kept, kn);
                else ll_readings_free(kept, kn);
            }
        }
        free(members);
        ll_strvec_free(&common);
    }
    free(blocks);
}

static void apply_action(ll_disambig_rule *r, ll_pattern *pat, ll_token *tokens, int n_tokens,
                         const ll_raw_match *m, const ll_unifier_config *u) {
    int first, last;
    disambig_range(m, &first, &last);
    if (first < 0 || last >= n_tokens || first > last) return;
    switch (r->action) {
        case LL_ACT_REMOVE: {
            if (r->n_wds > 0) {
                for (size_t i = 0; i < r->n_wds; i++) {
                    if (first + (int)i > last) break;
                    ll_token *tok = &tokens[first + i];
                    const ll_wd *wd = &r->wds[i];
                    ll_reading *kept = NULL;
                    size_t kn = 0, kcap = 0;
                    for (size_t ri = 0; ri < tok->n_readings; ri++) {
                        ll_reading *rd = &tok->readings[ri];
                        int pos_match = !wd->pos || !*wd->pos || (rd->pos && strcmp(rd->pos, wd->pos) == 0);
                        int lemma_match = !wd->lemma || !*wd->lemma || (rd->lemma && strcmp(rd->lemma, wd->lemma) == 0);
                        if (pos_match && lemma_match) continue;
                        ll_readings_push(&kept, &kn, &kcap, rd->token, rd->lemma, rd->pos);
                    }
                    ll_token_set_readings(tok, kept, kn);
                }
            } else if (r->postag_re) {
                ll_token *tok = &tokens[first];
                ll_reading *kept = NULL;
                size_t kn = 0, kcap = 0;
                for (size_t ri = 0; ri < tok->n_readings; ri++) {
                    ll_reading *rd = &tok->readings[ri];
                    if (rd->pos && *rd->pos && ll_regex_match(r->postag_re, rd->pos)) continue;
                    ll_readings_push(&kept, &kn, &kcap, rd->token, rd->lemma, rd->pos);
                }
                ll_token_set_readings(tok, kept, kn);
            }
            break;
        }
        case LL_ACT_FILTER: {
            if (!r->postag_re) break;
            ll_token *tok = &tokens[first];
            int matches_any = 0;
            for (size_t ri = 0; ri < tok->n_readings; ri++) {
                const char *p = tok->readings[ri].pos;
                if (p && *p && ll_regex_match(r->postag_re, p)) {
                    matches_any = 1;
                    break;
                }
            }
            if (!matches_any) break;
            ll_reading *kept = NULL;
            size_t kn = 0, kcap = 0;
            for (size_t ri = 0; ri < tok->n_readings; ri++) {
                ll_reading *rd = &tok->readings[ri];
                if (rd->pos && *rd->pos && ll_regex_match(r->postag_re, rd->pos))
                    ll_readings_push(&kept, &kn, &kcap, rd->token, rd->lemma, rd->pos);
            }
            if (kn > 0) ll_token_set_readings(tok, kept, kn);
            else ll_readings_free(kept, kn);
            break;
        }
        case LL_ACT_REPLACE: {
            if (r->n_wds > 0) {
                for (size_t i = 0; i < r->n_wds; i++) {
                    if (first + (int)i > last) break;
                    ll_token *tok = &tokens[first + i];
                    build_single_reading(tok, r->wds[i].lemma, r->wds[i].pos);
                }
            } else if (r->postag && *r->postag) {
                ll_token *tok = &tokens[first];
                const char *lemma = NULL;
                for (size_t ri = 0; ri < tok->n_readings; ri++) {
                    if (tok->readings[ri].pos && strcmp(tok->readings[ri].pos, r->postag) == 0 &&
                        tok->readings[ri].lemma && *tok->readings[ri].lemma)
                        lemma = tok->readings[ri].lemma;
                }
                if (!lemma && tok->n_readings > 0) lemma = tok->readings[0].lemma;
                if (!lemma || !*lemma) lemma = tok->text;
                build_single_reading(tok, lemma, r->postag);
            }
            break;
        }
        case LL_ACT_ADD: {
            if (r->n_wds > 0) {
                for (size_t i = 0; i < r->n_wds; i++) {
                    if (first + (int)i > last) break;
                    ll_token *tok = &tokens[first + i];
                    const char *lemma = (r->wds[i].lemma && *r->wds[i].lemma) ? r->wds[i].lemma : tok->text;
                    int exists = 0;
                    for (size_t ri = 0; ri < tok->n_readings; ri++) {
                        const char *rp = tok->readings[ri].pos;
                        const char *rl = tok->readings[ri].lemma;
                        if (((!rp && !r->wds[i].pos) || (rp && r->wds[i].pos && strcmp(rp, r->wds[i].pos) == 0)) &&
                            ((!rl && !lemma) || (rl && lemma && strcmp(rl, lemma) == 0))) {
                            exists = 1;
                            break;
                        }
                    }
                    if (!exists) {
                        /* LanguageTool addReading(): a trailing reading without
                         * a POS tag is replaced by the new reading. */
                        if (tok->n_readings > 0) {
                            ll_reading *last_rd = &tok->readings[tok->n_readings - 1];
                            if (!last_rd->pos || !*last_rd->pos) {
                                free(last_rd->token);
                                free(last_rd->lemma);
                                free(last_rd->pos);
                                tok->n_readings--;
                            }
                        }
                        ll_token_add_reading(tok, tok->text, lemma, r->wds[i].pos);
                    }
                }
            } else if (r->postag && *r->postag) {
                for (int i = first; i <= last; i++) {
                    ll_token *tok = &tokens[i];
                    if (tok->n_readings > 0) {
                        ll_reading *last_rd = &tok->readings[tok->n_readings - 1];
                        if (!last_rd->pos || !*last_rd->pos) {
                            free(last_rd->token);
                            free(last_rd->lemma);
                            free(last_rd->pos);
                            tok->n_readings--;
                        }
                    }
                    ll_token_add_reading(tok, tok->text, tok->text, r->postag);
                }
            }
            break;
        }
        case LL_ACT_FILTERALL: {
            ll_pattern_token **by_tok = (ll_pattern_token **)calloc((size_t)n_tokens, sizeof(ll_pattern_token *));
            if (!by_tok) break;
            for (int k = 0; k < m->n_positions && (size_t)k < pat->n_tokens; k++) {
                if (m->positions[k] == 0) continue;
                int idx = token_index_for_pt(m->positions, m->n_positions, m->first_match, k);
                if (idx >= 0 && idx < n_tokens && !by_tok[idx]) by_tok[idx] = pat->tokens[k];
            }
            for (int idx = first; idx <= last; idx++) {
                ll_pattern_token *pt = by_tok[idx];
                if (!pt || !pt->pos) continue;
                ll_token *tok = &tokens[idx];
                int no_real = ll_token_no_real_pos(tok);
                ll_reading *kept = NULL;
                size_t kn = 0, kcap = 0;
                for (size_t ri = 0; ri < tok->n_readings; ri++) {
                    if (ll_pos_token_matches(pt->pos, &tok->readings[ri], no_real))
                        ll_readings_push(&kept, &kn, &kcap, tok->readings[ri].token,
                                         tok->readings[ri].lemma, tok->readings[ri].pos);
                }
                if (kn > 0) ll_token_set_readings(tok, kept, kn);
                else ll_readings_free(kept, kn);
            }
            free(by_tok);
            break;
        }
        case LL_ACT_UNIFY:
            apply_unify_action(r, pat, tokens, n_tokens, m, u);
            break;
        case LL_ACT_IGNORE_SPELLING:
            for (int i = first; i <= last; i++) tokens[i].ignore_spelling = 1;
            break;
        case LL_ACT_IMMUNIZE:
            for (int i = first; i <= last; i++) tokens[i].immunized = 1;
            break;
        case LL_ACT_ADDCHUNK:
            for (size_t i = 0; i < r->n_wds; i++) {
                if (first + (int)i > last) break;
                ll_token_add_chunk(&tokens[first + i], r->wds[i].pos);
            }
            break;
        default:
            break;
    }

}

static int en_word_is_tagged(ll_tagger *t, const char *word, const char *postag) {
    ll_reading *rs = NULL;
    size_t n = 0;
    if (ll_tagger_tag_word_en(t, word, &rs, &n) != 0) return 0;
    int ok = 0;
    if (postag && *postag) {
        ll_regex_pool pool = {0};
        ll_regex *re = NULL;
        char err[256] = {0};
        if (ll_regex_compile(&pool, postag, 0, 1, &re, err, sizeof(err)) == 0 && re) {
            for (size_t i = 0; i < n; i++) {
                if (rs[i].pos && *rs[i].pos && ll_regex_match(re, rs[i].pos)) {
                    ok = 1;
                    break;
                }
            }
        }
        ll_regex_pool_free(&pool);
    } else {
        for (size_t i = 0; i < n; i++) {
            if (rs[i].pos && *rs[i].pos) {
                ok = 1;
                break;
            }
        }
    }
    ll_readings_free(rs, n);
    return ok;
}

static int disambig_filter_ok(ll_disambig_rule *r, const ll_token *tokens, int n_tokens,
                              const ll_raw_match *m, ll_disambiguator *d, ll_tagger *main_tagger) {
    if (!r->filter_class || !*r->filter_class) return 1;
    if (strcmp(r->filter_class, "org.languagetool.rules.en.NoDisambiguationEnglishPartialPosTagFilter") == 0) {
        ll_tagger *tagger = main_tagger ? main_tagger : (d->has_english ? &d->english_tagger : NULL);
        if (!tagger || !r->filter_args) return 0;
        ll_filter_args a;
        if (ll_filter_args_parse(r->filter_args, tokens, n_tokens, m, &a) != 0) return 0;
        const char *no_s = ll_filter_arg(&a, "no");
        const char *regexp = ll_filter_arg(&a, "regexp");
        const char *postag_re = ll_filter_arg(&a, "postag_regexp");
        if (!no_s || !regexp || !postag_re) {
            ll_filter_args_free(&a);
            return 0;
        }
        int token_pos = atoi(no_s);
        int idx = m->first_match + token_pos - 1;
        if (token_pos < 1 || idx < 0 || idx >= n_tokens) {
            ll_filter_args_free(&a);
            return 0;
        }
        const char *prefix = ll_filter_arg_def(&a, "prefix", "");
        const char *suffix = ll_filter_arg_def(&a, "suffix", "");
        const char *tok_text = tokens[idx].text ? tokens[idx].text : "";
        size_t tok_len = strlen(prefix) + strlen(tok_text) + strlen(suffix);
        char *full = (char *)malloc(tok_len + 1);
        if (!full) {
            ll_filter_args_free(&a);
            return 0;
        }
        sprintf(full, "%s%s%s", prefix, tok_text, suffix);
        /* Java Pattern.matches(): full match, extract group 1 (+ group 2). */
        size_t rl = strlen(regexp);
        char *wrapped = (char *)malloc(rl + 16);
        if (!wrapped) {
            free(full);
            ll_filter_args_free(&a);
            return 0;
        }
        sprintf(wrapped, "\\A(?:%s)\\z", regexp);
        int errcode = 0;
        PCRE2_SIZE erroff = 0;
        pcre2_code *code = pcre2_compile((PCRE2_SPTR)wrapped, PCRE2_ZERO_TERMINATED,
                                         PCRE2_UTF | PCRE2_UCP, &errcode, &erroff, NULL);
        free(wrapped);
        int ok = 0;
        if (code) {
            uint32_t cc = 0;
            pcre2_pattern_info(code, PCRE2_INFO_CAPTURECOUNT, &cc);
            int two_groups = ll_filter_arg(&a, "two_groups_regexp") != NULL;
            int expect = two_groups ? 2 : 1;
            if ((int)cc == expect) {
                pcre2_match_data *md = pcre2_match_data_create_from_pattern(code, NULL);
                if (md) {
                    int rc = pcre2_match(code, (PCRE2_SPTR)full, strlen(full), 0, 0, md, NULL);
                    if (rc >= 0) {
                        PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
                        char *partial = NULL;
                        size_t plen = 0;
                        for (int gi = 1; gi <= expect; gi++) {
                            size_t gl = 0;
                            if ((size_t)(2 * gi + 1) < (size_t)(2 * rc) && ov[2 * gi] != PCRE2_UNSET &&
                                ov[2 * gi + 1] != PCRE2_UNSET)
                                gl = (size_t)(ov[2 * gi + 1] - ov[2 * gi]);
                            char *np = (char *)realloc(partial, plen + gl + 1);
                            if (!np) break;
                            partial = np;
                            if (gl > 0)
                                memcpy(partial + plen, full + ov[2 * gi], gl);
                            plen += gl;
                            partial[plen] = '\0';
                        }
                        if (partial) {
                            /* postag_regexp full match */
                            size_t prl = strlen(postag_re);
                            char *pw = (char *)malloc(prl + 16);
                            pcre2_code *pcode = NULL;
                            if (pw) {
                                sprintf(pw, "\\A(?:%s)\\z", postag_re);
                                pcode = pcre2_compile((PCRE2_SPTR)pw, PCRE2_ZERO_TERMINATED,
                                                      PCRE2_UTF | PCRE2_UCP, &errcode, &erroff, NULL);
                                free(pw);
                            }
                            if (pcode) {
                                ll_reading *rs = NULL;
                                size_t rn = 0;
                                if (ll_tagger_tag_word_en(tagger, partial, &rs, &rn) == 0) {
                                    int negate = ll_filter_arg(&a, "negate_pos") != NULL;
                                    int postag_count = 0, any_match = 0;
                                    pcre2_match_data *pmd = pcre2_match_data_create_from_pattern(pcode, NULL);
                                    for (size_t ri = 0; ri < rn; ri++) {
                                        const char *p = rs[ri].pos;
                                        if (!p) continue;
                                        postag_count++;
                                        if (pmd && pcre2_match(pcode, (PCRE2_SPTR)p, strlen(p), 0, 0, pmd, NULL) >= 0)
                                            any_match = 1;
                                    }
                                    if (pmd) pcre2_match_data_free(pmd);
                                    ok = negate ? (postag_count > 0 && !any_match) : any_match;
                                    ll_readings_free(rs, rn);
                                }
                                pcre2_code_free(pcode);
                            }
                            free(partial);
                        }
                    }
                    pcre2_match_data_free(md);
                }
            }
            pcre2_code_free(code);
        }
        free(full);
        ll_filter_args_free(&a);
        return ok;
    }
    if (strcmp(r->filter_class, "org.languagetool.rules.IsEnglishWordFilter") != 0) return 1;
    if (!d->has_english) return 0;
    if (!r->filter_args) return 0;
    char *copy = strdup(r->filter_args);
    if (!copy) return 0;
    char *form_positions = NULL;
    char *postags = NULL;
    char *save = NULL;
    for (char *arg = strtok_r(copy, " \t\r\n", &save); arg; arg = strtok_r(NULL, " \t\r\n", &save)) {
        char *colon = strchr(arg, ':');
        if (!colon) {
            free(copy);
            return 0;
        }
        *colon = '\0';
        if (strcmp(arg, "formPositions") == 0) form_positions = colon + 1;
        else if (strcmp(arg, "postags") == 0) postags = colon + 1;
    }
    if (!form_positions) {
        free(copy);
        return 0;
    }
    int n_forms = 1;
    for (const char *p = form_positions; *p; p++)
        if (*p == ',') n_forms++;
    int n_tags = 0;
    if (postags) {
        n_tags = 1;
        for (const char *p = postags; *p; p++)
            if (*p == ',') n_tags++;
        if (n_tags != n_forms) {
            free(copy);
            return 0;
        }
    }
    int ok = 1;
    char *fp = form_positions;
    char *tp = postags;
    for (int i = 0; i < n_forms && ok; i++) {
        char *fp_end = strchr(fp, ',');
        if (fp_end) *fp_end = '\0';
        char *tag = NULL;
        if (tp) {
            tag = tp;
            char *tp_end = strchr(tp, ',');
            if (tp_end) *tp_end = '\0';
            tp = tp_end ? tp_end + 1 : NULL;
        }
        int ref = atoi(fp);
        int idx = -1;
        if (ref >= 1 && ref <= m->n_positions)
            idx = token_index_for_pt(m->positions, m->n_positions, m->first_match, ref - 1);
        if (idx < 0 || idx >= n_tokens) {
            ok = 0;
        } else if (!en_word_is_tagged(&d->english_tagger, tokens[idx].text, tag)) {
            ok = 0;
        }
        fp = fp_end ? fp_end + 1 : NULL;
    }
    free(copy);
    return ok;
}

static int disambig_anti_overlap(ll_disambig_rule *r, ll_token *tokens, int n_tokens,
                                 const ll_raw_match *m, const ll_match_opts *opts) {
    if (r->n_anti == 0) return 0;
    size_t rule_from = tokens[m->first_match].start;
    size_t rule_to = tokens[m->last_match].end;
    for (size_t i = 0; i < r->n_anti; i++) {
        ll_raw_match_vec ams = {0};
        if (ll_pattern_match(r->anti_patterns[i], tokens, (size_t)n_tokens, opts, &ams) != 0) continue;
        int overlap = 0;
        for (size_t k = 0; k < ams.n; k++) {
            int af, al;
            disambig_range(&ams.items[k], &af, &al);
            if (af < 0 || al < 0 || af >= n_tokens || al >= n_tokens) continue;
            if (tokens[af].start < rule_to && rule_from < tokens[al].end) {
                overlap = 1;
                break;
            }
        }
        free(ams.items);
        if (overlap) return 1;
    }
    return 0;
}

void ll_disambiguate_sentence(ll_disambiguator *d, ll_sentence *s, ll_tagger *main_tagger) {
    if (!s || s->n_tokens == 0) return;
    if (d->chunkers[0] || d->chunkers[1]) {
        unsigned char *untagged = (unsigned char *)calloc(s->n_tokens, 1);
        if (!untagged) return;
        for (size_t i = 1; i < s->n_tokens; i++) untagged[i] = !token_is_tagged_word(&s->tokens[i]);
        for (int i = 0; i < 2; i++) ll_mw_chunker_apply(d->chunkers[i], s, untagged);
        free(untagged);
    } else {
        apply_global_chunker(d, s);
        apply_multiwords(d, s);
    }
    ll_arena scratch;
    ll_arena_init(&scratch);
    ll_regex_pool temp_pool = {0};
    ll_match_opts opts;
    memset(&opts, 0, sizeof(opts));
    opts.check_immunized = 0;
    opts.unifier = &d->unifier;
    opts.synth = NULL;
    opts.tagger = NULL;
    opts.scratch = &scratch;
    opts.temp_pool = &temp_pool;
    int n_tokens = (int)s->n_tokens;
    for (size_t ri = 0; ri < d->n_rules; ri++) {
        ll_disambig_rule *r = &d->rules[ri];
        if ((r->unsupported && *r->unsupported) || r->n_patterns == 0) continue;
        for (size_t pi = 0; pi < r->n_patterns; pi++) {
            ll_raw_match_vec matches = {0};
            if (ll_pattern_match(r->patterns[pi], s->tokens, s->n_tokens, &opts, &matches) != 0)
                continue;
            for (size_t mi = 0; mi < matches.n; mi++) {
                if (disambig_anti_overlap(r, s->tokens, n_tokens, &matches.items[mi], &opts)) continue;
                if (!disambig_filter_ok(r, s->tokens, n_tokens, &matches.items[mi], d, main_tagger)) continue;
                apply_action(r, r->patterns[pi], s->tokens, n_tokens, &matches.items[mi], &d->unifier);
            }
            free(matches.items);
        }
    }
    ll_arena_free(&scratch);
    ll_regex_pool_free(&temp_pool);
}
