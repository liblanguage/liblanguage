#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *arena_attr(ll_parse_ctx *ctx, xmlNodePtr node, const char *name) {
    char *v = ll_xml_attr(node, name);
    if (!v) return NULL;
    char *r = ll_arena_strdup(ctx->arena, v);
    free(v);
    return r;
}

static int xml_attr_int(xmlNodePtr node, const char *name, int defval) {
    char *v = ll_xml_attr(node, name);
    if (!v) return defval;
    char *end = NULL;
    long n = strtol(v, &end, 10);
    int ok = end && end != v && *end == '\0';
    free(v);
    if (!ok) return defval;
    if (n > 2147483647L) n = 2147483647L;
    if (n < -2147483647L - 1L) n = -2147483647L - 1L;
    return (int)n;
}

static int xml_attr_has_tag(xmlNodePtr node, const char *tag) {
    char *v = ll_xml_attr(node, "tags");
    if (!v) return 0;
    int found = 0;
    size_t tl = strlen(tag);
    const char *p = v;
    while (*p) {
        while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
        const char *start = p;
        while (*p && !isspace((unsigned char)*p) && *p != ',') p++;
        if ((size_t)(p - start) == tl && strncmp(start, tag, tl) == 0) { found = 1; break; }
    }
    free(v);
    return found;
}

static char *trim_copy_arena(ll_arena *arena, const char *s) {
    if (!s) return ll_arena_strdup(arena, "");
    while (*s && isspace((unsigned char)*s)) s++;
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) n--;
    return ll_arena_strndup(arena, s, n);
}

/* ------------------------------------------------------------------ */
/* Mixed XML rendering (examples)                                     */
/* ------------------------------------------------------------------ */

typedef struct {
    char *data;
    size_t len, cap;
} sbuf;

static int sbuf_add_n(sbuf *b, const char *s, size_t n) {
    if (b->len + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 128;
        while (nc < b->len + n + 1) nc *= 2;
        char *nd = (char *)realloc(b->data, nc);
        if (!nd) return -1;
        b->data = nd;
        b->cap = nc;
    }
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
    return 0;
}

static int sbuf_add(sbuf *b, const char *s) { return sbuf_add_n(b, s, strlen(s)); }

static int render_mixed(sbuf *b, xmlNodePtr node) {
    for (xmlNodePtr c = node->children; c; c = c->next) {
        if (c->type == XML_TEXT_NODE || c->type == XML_CDATA_SECTION_NODE) {
            if (c->content && sbuf_add(b, (const char *)c->content) != 0) return -1;
        } else if (c->type == XML_ELEMENT_NODE) {
            if (sbuf_add(b, "<") != 0 || sbuf_add(b, (const char *)c->name) != 0 || sbuf_add(b, ">") != 0)
                return -1;
            if (render_mixed(b, c) != 0) return -1;
            if (sbuf_add(b, "</") != 0 || sbuf_add(b, (const char *)c->name) != 0 || sbuf_add(b, ">") != 0)
                return -1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Templates                                                          */
/* ------------------------------------------------------------------ */

static int parse_template_content(ll_parse_ctx *ctx, xmlNodePtr node, ll_tpl_item **items,
                                  size_t *n_items, int trim_outer);

static int tpl_add_item(ll_parse_ctx *ctx, ll_tpl_item **items, size_t *n, size_t *cap, ll_tpl_item it) {
    if (*n == *cap) {
        size_t nc = *cap ? *cap * 2 : 4;
        *items = (ll_tpl_item *)ll_arena_grow(ctx->arena, *items, *n * sizeof(ll_tpl_item),
                                              nc * sizeof(ll_tpl_item));
        if (!*items) return -1;
        *cap = nc;
    }
    (*items)[(*n)++] = it;
    return 0;
}

static int parse_template_content(ll_parse_ctx *ctx, xmlNodePtr node, ll_tpl_item **items,
                                  size_t *n_items, int trim_outer) {
    ll_tpl_item *arr = NULL;
    size_t n = 0, cap = 0;
    for (xmlNodePtr c = node->children; c; c = c->next) {
        if (c->type == XML_TEXT_NODE || c->type == XML_CDATA_SECTION_NODE) {
            const char *t = (const char *)c->content;
            if (!t || !*t) continue;
            if (n > 0 && arr[n - 1].kind == LL_TPL_TEXT) {
                size_t oldl = strlen(arr[n - 1].text);
                size_t addl = strlen(t);
                char *nt = (char *)ll_arena_alloc(ctx->arena, oldl + addl + 1);
                memcpy(nt, arr[n - 1].text, oldl);
                memcpy(nt + oldl, t, addl + 1);
                arr[n - 1].text = nt;
            } else {
                ll_tpl_item it;
                memset(&it, 0, sizeof(it));
                it.kind = LL_TPL_TEXT;
                it.text = ll_arena_strdup(ctx->arena, t);
                if (tpl_add_item(ctx, &arr, &n, &cap, it) != 0) return -1;
            }
        } else if (c->type == XML_ELEMENT_NODE) {
            if (ll_xml_is(c, "suggestion")) {
                ll_tpl_item it;
                memset(&it, 0, sizeof(it));
                it.kind = LL_TPL_SUGGESTION;
                it.suppress = ll_xml_attr_is(c, "suppress_misspelled", "yes");
                if (parse_template_content(ctx, c, &it.children, &it.n_children, 0) != 0) return -1;
                if (tpl_add_item(ctx, &arr, &n, &cap, it) != 0) return -1;
            } else if (ll_xml_is(c, "match")) {
                ll_match_ref *ref = NULL;
                if (ll_parse_match_ref(ctx, c, &ref) != 0) return -1;
                ll_tpl_item it;
                memset(&it, 0, sizeof(it));
                it.kind = LL_TPL_MATCH;
                it.match = ref;
                if (tpl_add_item(ctx, &arr, &n, &cap, it) != 0) return -1;
            } else {
                char *inner = ll_xml_inner_text(c);
                if (inner && *inner) {
                    if (n > 0 && arr[n - 1].kind == LL_TPL_TEXT) {
                        size_t oldl = strlen(arr[n - 1].text);
                        size_t addl = strlen(inner);
                        char *nt = (char *)ll_arena_alloc(ctx->arena, oldl + addl + 1);
                        memcpy(nt, arr[n - 1].text, oldl);
                        memcpy(nt + oldl, inner, addl + 1);
                        arr[n - 1].text = nt;
                    } else {
                        ll_tpl_item it;
                        memset(&it, 0, sizeof(it));
                        it.kind = LL_TPL_TEXT;
                        it.text = ll_arena_strdup(ctx->arena, inner);
                        if (tpl_add_item(ctx, &arr, &n, &cap, it) != 0) {
                            free(inner);
                            return -1;
                        }
                    }
                }
                free(inner);
            }
        }
    }
    if (trim_outer) {
        if (n > 0 && arr[0].kind == LL_TPL_TEXT) {
            const char *s = arr[0].text;
            while (*s && isspace((unsigned char)*s)) s++;
            arr[0].text = ll_arena_strdup(ctx->arena, s);
        }
        if (n > 0 && arr[n - 1].kind == LL_TPL_TEXT) {
            char *s = arr[n - 1].text;
            size_t l = strlen(s);
            while (l > 0 && isspace((unsigned char)s[l - 1])) l--;
            arr[n - 1].text = ll_arena_strndup(ctx->arena, s, l);
        }
    }
    *items = arr;
    *n_items = n;
    return 0;
}

static int parse_template_node(ll_parse_ctx *ctx, xmlNodePtr node, int trim_outer, ll_template *out) {
    memset(out, 0, sizeof(*out));
    if (!node) return 0;
    if (parse_template_content(ctx, node, &out->items, &out->n_items, trim_outer) != 0) return -1;
    out->suppress_misspelled = ll_xml_attr_is(node, "suppress_misspelled", "yes");
    return 0;
}

/* ------------------------------------------------------------------ */
/* Rules                                                              */
/* ------------------------------------------------------------------ */

typedef struct {
    char *id;
    char *name;
    char *default_attr;
    char *type;
    int picky;
    int goal_specific;
    int priority;
    int min_prev_matches;
    int distance_tokens;
    xmlNodePtr short_node;
    xmlNodePtr url_node;
    xmlNodePtr *antis;
    size_t n_antis;
} group_ctx;

/* The is_goal_specific attribute, or the inherited value without one. */
static int goal_specific(xmlNodePtr n, int inherited) {
    return ll_xml_has_attr(n, "is_goal_specific") ? ll_xml_attr_is(n, "is_goal_specific", "true") : inherited;
}

/* Adds the <antipattern> children of n to the rule. Returns -1 if one of them is not understood. */
static int add_antipatterns(ll_parse_ctx *ctx, xmlNodePtr n, ll_rule *r) {
    int rc = 0;
    for (xmlNodePtr ac = n->children; ac; ac = ac->next) {
        if (!ll_xml_is(ac, "antipattern")) continue;
        ll_pattern **apats = NULL;
        size_t nap = 0;
        if (ll_parse_pattern_node(ctx, ac, ll_xml_attr_is(ac, "case_sensitive", "yes"), &apats, &nap) != 0) {
            ctx->failed = 0;
            rc = -1;
            continue;
        }
        if (nap == 0) continue;
        r->anti_patterns = (ll_pattern **)ll_arena_grow(ctx->arena, r->anti_patterns,
                                                        r->n_anti * sizeof(ll_pattern *),
                                                        (r->n_anti + nap) * sizeof(ll_pattern *));
        memcpy(r->anti_patterns + r->n_anti, apats, nap * sizeof(ll_pattern *));
        r->n_anti += nap;
    }
    return rc;
}

/* Adds the <example> children of n to the rule. */
static void add_examples(ll_parse_ctx *ctx, xmlNodePtr n, ll_rule *r) {
    size_t cap_e = r->n_examples;
    for (xmlNodePtr en = n->children; en; en = en->next) {
        if (!ll_xml_is(en, "example")) continue;
        sbuf raw = {0};
        render_mixed(&raw, en);
        ll_example ex;
        memset(&ex, 0, sizeof(ex));
        ex.raw = raw.data ? ll_arena_strdup(ctx->arena, raw.data) : ll_arena_strdup(ctx->arena, "");
        free(raw.data);
        ex.correction = arena_attr(ctx, en, "correction");
        ex.has_correction = ll_xml_has_attr(en, "correction");
        ex.type = arena_attr(ctx, en, "type");
        if (r->n_examples == cap_e) {
            cap_e = cap_e ? cap_e * 2 : 8;
            r->examples = (ll_example *)ll_arena_grow(ctx->arena, r->examples,
                                                      r->n_examples * sizeof(ll_example),
                                                      cap_e * sizeof(ll_example));
        }
        r->examples[r->n_examples++] = ex;
    }
}

static int parse_rule(ll_parse_ctx *ctx, xmlNodePtr n, group_ctx *grp, const ll_grammar_category *cat,
                      int sub_id, int counter, ll_pattern **group_antis, size_t n_group_antis,
                      ll_rule *r) {
    memset(r, 0, sizeof(*r));
    r->sub_id = sub_id;
    r->adjust_suggest_case = 1;
    r->category_id = ll_arena_strdup(ctx->arena, cat->id ? cat->id : "");
    r->category_name = ll_arena_strdup(ctx->arena, cat->name ? cat->name : "");
    char *rid = arena_attr(ctx, n, "id");
    if (!rid || !*rid) {
        rid = grp && grp->id ? ll_arena_strdup(ctx->arena, grp->id) : NULL;
    }
    if (!rid || !*rid) {
        char buf[64];
        snprintf(buf, sizeof(buf), "RULE_%d", counter);
        rid = ll_arena_strdup(ctx->arena, buf);
    }
    r->id = rid;
    char *rname = arena_attr(ctx, n, "name");
    if (!rname || !*rname) {
        rname = grp && grp->name ? ll_arena_strdup(ctx->arena, grp->name) : ll_arena_strdup(ctx->arena, "");
    }
    r->name = rname;
    if (grp) {
        char buf[512];
        snprintf(buf, sizeof(buf), "%s[%d]", r->id, sub_id);
        r->full_id = ll_arena_strdup(ctx->arena, buf);
    } else {
        r->full_id = ll_arena_strdup(ctx->arena, r->id);
    }
    /* default off */
    char *default_attr = NULL;
    if (ll_xml_has_attr(n, "default")) {
        default_attr = arena_attr(ctx, n, "default");
    } else if (grp && grp->default_attr && *grp->default_attr) {
        default_attr = grp->default_attr;
    } else if (cat->default_off) {
        default_attr = (char *)"off";
    }
    r->default_off = default_attr &&
                     (strcmp(default_attr, "off") == 0 ||
                      strcmp(default_attr, "temp_off") == 0);
    r->picky = (cat && cat->picky) || (grp && grp->picky) || xml_attr_has_tag(n, "picky");
    r->goal_specific = goal_specific(n, grp ? grp->goal_specific : cat->goal_specific);
    r->priority = xml_attr_int(n, "prio", 0);
    if (r->priority == 0 && grp) r->priority = grp->priority;
    if (r->priority == 0 && cat) r->priority = cat->priority;
    r->min_prev_matches = xml_attr_int(n, "min_prev_matches", grp ? grp->min_prev_matches : 0);
    r->distance_tokens = xml_attr_int(n, "distance_tokens", grp ? grp->distance_tokens : 0);
    /* type */
    char *typ = arena_attr(ctx, n, "type");
    if (!typ || !*typ) {
        if (grp && grp->type && *grp->type) typ = ll_arena_strdup(ctx->arena, grp->type);
        else if (cat->type && *cat->type) typ = ll_arena_strdup(ctx->arena, cat->type);
        else typ = ll_arena_strdup(ctx->arena, "grammar");
    }
    r->type = typ;
    /* filter */
    xmlNodePtr f = ll_xml_child(n, "filter");
    if (f) {
        r->filter_class = arena_attr(ctx, f, "class");
        r->filter_args = arena_attr(ctx, f, "args");
        r->has_filter = r->filter_class && *r->filter_class;
        r->filter_supported = 0;
    }
    /* message */
    xmlNodePtr mn = ll_xml_child(n, "message");
    if (mn) {
        if (parse_template_node(ctx, mn, 1, &r->message) != 0) {
            r->unsupported = ll_arena_strdup(ctx->arena, "invalid message template");
            ctx->failed = 0;
        }
        r->suppress_misspelled = r->message.suppress_misspelled;
    }
    xmlNodePtr short_node = ll_xml_child(n, "short");
    if (!short_node && grp) short_node = grp->short_node;
    if (short_node) {
        if (parse_template_node(ctx, short_node, 1, &r->short_msg) != 0 && !r->unsupported) {
            r->unsupported = ll_arena_strdup(ctx->arena, "invalid short template");
            ctx->failed = 0;
        }
    }
    xmlNodePtr un = ll_xml_child(n, "url");
    if (!un && grp) un = grp->url_node;
    if (un) {
        char *txt = ll_xml_inner_text(un);
        r->url = trim_copy_arena(ctx->arena, txt);
        free(txt);
    }
    /* top-level suggestions */
    size_t cap_s = 0;
    for (xmlNodePtr c = n->children; c; c = c->next) {
        if (!ll_xml_is(c, "suggestion")) continue;
        ll_template tpl;
        if (parse_template_node(ctx, c, 0, &tpl) != 0) {
            if (!r->unsupported) r->unsupported = ll_arena_strdup(ctx->arena, "invalid suggestion template");
            ctx->failed = 0;
            continue;
        }
        if (r->n_suggests == cap_s) {
            cap_s = cap_s ? cap_s * 2 : 4;
            r->suggests = (ll_template *)ll_arena_grow(ctx->arena, r->suggests,
                                                       r->n_suggests * sizeof(ll_template),
                                                       cap_s * sizeof(ll_template));
        }
        r->suggests[r->n_suggests++] = tpl;
    }
    /* pattern */
    xmlNodePtr pn = ll_xml_child(n, "pattern");
    if (!pn) {
        xmlNodePtr rn = ll_xml_child(n, "regexp");
        if (rn) {
            r->is_regexp_rule = 1;
            char *type = arena_attr(ctx, rn, "type");
            int cs = ll_xml_attr_is(rn, "case_sensitive", "yes");
            char *mark_attr = arena_attr(ctx, rn, "mark");
            r->regexp_mark = mark_attr ? atoi(mark_attr) : 0;
            char *raw_pat = ll_xml_inner_text(rn);
            if (!raw_pat) raw_pat = strdup("");
            char *pat = raw_pat;
            if (!type || strcmp(type, "exact") != 0) {
                /* SMART mode: replace spaces outside character classes. */
                sbuf sb = {0};
                int in_bracket = 0;
                for (size_t pi = 0; raw_pat[pi]; pi++) {
                    char c = raw_pat[pi];
                    if (c == '[') in_bracket = 1;
                    else if (c == ']') in_bracket = 0;
                    if (c == ' ' && !in_bracket) sbuf_add(&sb, "(?:[\\s\u00A0\u202F]+)");
                    else {
                        char tmpc[2] = {c, 0};
                        sbuf_add(&sb, tmpc);
                    }
                }
                if (sb.data) {
                    pat = sb.data;
                }
            }
            r->regexp_pattern = ll_arena_strdup(ctx->arena, pat);
            r->regexp_case_sensitive = cs;
            if (ll_regex_compile_flags(ctx->regex_pool, pat, !cs, 0, LL_REGEX_SPLIT, &r->regexp_re,
                                       ctx->err, ctx->errsz) != 0) {
                r->unsupported = ll_arena_strdup(ctx->arena, ctx->err[0] ? ctx->err : "invalid regexp rule");
                ctx->failed = 0;
            }
            if (pat != raw_pat) free(pat);
            free(raw_pat);
        } else if (!r->unsupported) {
            r->unsupported = ll_arena_strdup(ctx->arena, "no <pattern>");
        }
    } else {
        int cs = ll_xml_attr_is(pn, "case_sensitive", "yes");
        r->raw_pos = ll_xml_attr_is(pn, "raw_pos", "yes");
        ll_pattern **pats = NULL;
        size_t np = 0;
        if (ll_parse_pattern_node(ctx, pn, cs, &pats, &np) != 0) {
            if (!r->unsupported) r->unsupported = ll_arena_strdup(ctx->arena, ctx->err[0] ? ctx->err : "pattern parse error");
            ctx->failed = 0;
        } else {
            r->patterns = pats;
            r->n_patterns = np;
            for (size_t pi = 0; pi < np; pi++) {
                for (size_t ti = 0; ti < pats[pi]->n_tokens; ti++) {
                    ll_pattern_token *t = pats[pi]->tokens[ti];
                    if (t->unify && !t->unify_neutral) r->has_unify = 1;
                }
            }
            if (np == 0 && !r->unsupported) r->unsupported = ll_arena_strdup(ctx->arena, "empty pattern");
        }
    }
    /* antipatterns: group + rule */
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
    if (add_antipatterns(ctx, n, r) != 0 && !r->unsupported)
        r->unsupported = ll_arena_strdup(ctx->arena, "antipattern parse error");
    add_examples(ctx, n, r);
    return 0;
}

static int grammar_add_rule(ll_grammar *g, const ll_rule *r) {
    if (r->raw_pos) g->has_raw_pos = 1;
    if (g->n_rules == g->cap_rules) {
        size_t nc = g->cap_rules ? g->cap_rules * 2 : 64;
        ll_rule *ni = (ll_rule *)realloc(g->rules, nc * sizeof(ll_rule));
        if (!ni) return -1;
        g->rules = ni;
        g->cap_rules = nc;
    }
    g->rules[g->n_rules++] = *r;
    return 0;
}

/* <fix rule="ID"> or <fix rule="ID[n]"> adds antipatterns and examples to rules that are already
 * loaded, so that the files of LanguageTool stay as they are. */
static int apply_fix(ll_grammar *g, ll_parse_ctx *ctx, xmlNodePtr n) {
    const char *target = arena_attr(ctx, n, "rule");
    int found = 0;
    for (size_t i = 0; target && i < g->n_rules; i++) {
        ll_rule *r = &g->rules[i];
        if ((!r->id || strcmp(r->id, target) != 0) && (!r->full_id || strcmp(r->full_id, target) != 0))
            continue;
        if (add_antipatterns(ctx, n, r) != 0) {
            ll_set_error(ctx->err, ctx->errsz, "fix for %s: antipattern parse error", target);
            return -1;
        }
        if (!found) add_examples(ctx, n, r);
        found = 1;
    }
    if (!found) ll_set_error(ctx->err, ctx->errsz, "fix for unknown rule %s", target ? target : "(none)");
    return found ? 0 : -1;
}

static int grammar_load_file(ll_grammar *g, ll_parse_ctx *ctx, const char *grammar_path,
                             const char *entities_path, int reset) {
    if (reset) memset(g, 0, sizeof(*g));
    xmlDocPtr doc = ll_xml_load_rules(grammar_path, entities_path, ctx->err, ctx->errsz);
    if (!doc) return -1;
    xmlNodePtr root = xmlDocGetRootElement(doc);
    if (!root) {
        ll_set_error(ctx->err, ctx->errsz, "empty grammar XML");
        xmlFreeDoc(doc);
        return -1;
    }
    if (reset) {
        if (ll_parse_unifier_config(ctx, root, &g->unifier) != 0) {
            xmlFreeDoc(doc);
            return -1;
        }
        if (ll_parse_phrases(ctx, ll_xml_child(root, "phrases"), &g->phrases) != 0) {
            xmlFreeDoc(doc);
            return -1;
        }
    }
    int rule_counter = (int)g->n_rules;
    for (xmlNodePtr cat = root->children; cat; cat = cat->next) {
        if (ll_xml_is(cat, "fix")) {
            if (apply_fix(g, ctx, cat) != 0) {
                xmlFreeDoc(doc);
                return -1;
            }
            continue;
        }
        if (!ll_xml_is(cat, "category")) continue;
        ll_grammar_category ci;
        memset(&ci, 0, sizeof(ci));
        ci.id = arena_attr(ctx, cat, "id");
        ci.name = arena_attr(ctx, cat, "name");
        ci.default_off = ll_xml_attr_is(cat, "default", "off") ||
                         ll_xml_attr_is(cat, "default", "temp_off");
        ci.picky = xml_attr_has_tag(cat, "picky");
        ci.goal_specific = goal_specific(cat, 0);
        ci.priority = xml_attr_int(cat, "prio", 0);
        ci.type = arena_attr(ctx, cat, "type");
        /* The rules keep the attributes of the category of their own file. */
        int existing = 0;
        if (!reset && ci.id) {
            for (size_t k = 0; k < g->n_categories; k++) {
                if (g->categories[k].id && strcmp(g->categories[k].id, ci.id) == 0) {
                    existing = 1;
                    break;
                }
            }
        }
        if (!existing) {
            g->categories = (ll_grammar_category *)ll_arena_grow(ctx->arena, g->categories,
                                                              g->n_categories * sizeof(ll_grammar_category),
                                                              (g->n_categories + 1) * sizeof(ll_grammar_category));
            if (!g->categories) {
                xmlFreeDoc(doc);
                return -1;
            }
            g->categories[g->n_categories++] = ci;
        }
        for (xmlNodePtr ch = cat->children; ch; ch = ch->next) {
            if (ll_xml_is(ch, "rule")) {
                rule_counter++;
                ll_rule r;
                if (parse_rule(ctx, ch, NULL, &ci, 0, rule_counter, NULL, 0, &r) != 0) {
                    xmlFreeDoc(doc);
                    return -1;
                }
                grammar_add_rule(g, &r);
            } else if (ll_xml_is(ch, "rulegroup")) {
                group_ctx grp;
                memset(&grp, 0, sizeof(grp));
                grp.id = arena_attr(ctx, ch, "id");
                grp.name = arena_attr(ctx, ch, "name");
                grp.default_attr = arena_attr(ctx, ch, "default");
                grp.type = arena_attr(ctx, ch, "type");
                grp.picky = xml_attr_has_tag(ch, "picky");
                grp.goal_specific = goal_specific(ch, ci.goal_specific);
                grp.priority = xml_attr_int(ch, "prio", 0);
                grp.min_prev_matches = xml_attr_int(ch, "min_prev_matches", 0);
                grp.distance_tokens = xml_attr_int(ch, "distance_tokens", 0);
                grp.short_node = ll_xml_child(ch, "short");
                grp.url_node = ll_xml_child(ch, "url");
                /* parse group-level antipatterns once */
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
                            gantis = (ll_pattern **)ll_arena_grow(ctx->arena, gantis,
                                                                  ng * sizeof(ll_pattern *),
                                                                  capg * sizeof(ll_pattern *));
                        }
                        gantis[ng++] = apats[i];
                    }
                }
                int sub = 0;
                for (xmlNodePtr rc = ch->children; rc; rc = rc->next) {
                    if (!ll_xml_is(rc, "rule")) continue;
                    sub++;
                    rule_counter++;
                    ll_rule r;
                    if (parse_rule(ctx, rc, &grp, &ci, sub, rule_counter, gantis, ng, &r) != 0) {
                        xmlFreeDoc(doc);
                        return -1;
                    }
                    grammar_add_rule(g, &r);
                }
            }
        }
    }
    xmlFreeDoc(doc);
    return 0;
}

int ll_grammar_load(ll_grammar *g, ll_parse_ctx *ctx, const char *grammar_path,
                    const char *entities_path) {
    return grammar_load_file(g, ctx, grammar_path, entities_path, 1);
}

int ll_grammar_load_extra(ll_grammar *g, ll_parse_ctx *ctx, const char *grammar_path,
                          const char *entities_path) {
    return grammar_load_file(g, ctx, grammar_path, entities_path, 0);
}

void ll_grammar_free(ll_grammar *g) {
    if (!g) return;
    free(g->rules);
    memset(g, 0, sizeof(*g));
}

ll_rule *ll_grammar_find_rule(ll_grammar *g, const char *full_id) {
    for (size_t i = 0; i < g->n_rules; i++) {
        if (strcmp(g->rules[i].full_id, full_id) == 0) return &g->rules[i];
    }
    return NULL;
}
