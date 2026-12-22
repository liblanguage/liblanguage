#include "core/filter_util.h"
#include "core/utf8.h"
#include "lang/de/german_native.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Ports of AgreementRule, AgreementRule2, AgreementTools and AgreementSuggestor2. */

/* ---- AnalyzedGermanToken ---- */

typedef struct {
    ll_de_word_type type;
    unsigned char casus, number, gender, determination; /* 0 = none */
} de_tag;

enum { GENDER_MAS = 1, GENDER_FEM, GENDER_NEU, GENDER_ALG };
enum { DET_DEF = 1, DET_IND };

static de_tag parse_tag(const char *pos) {
    de_tag t = {0};
    size_t parts = 0;
    if (!pos) return t;
    for (const char *p = pos; *p;) {
        size_t n = strcspn(p, ":");
        if (n > 0) parts++;
        p += n;
        while (*p == ':') p++;
    }
    if (parts < 3) return t;
    for (const char *p = pos; *p;) {
        size_t n = strcspn(p, ":");
#define PART(s) (n == 3 && memcmp(p, s, 3) == 0)
        if (PART("EIG")) t.type = LL_DE_PROPER_NOUN;
        else if (PART("PA1") || PART("PA2")) t.type = LL_DE_PARTICIPLE;
        else if (!t.type && PART("SUB")) t.type = LL_DE_NOUN;
        else if (!t.type && PART("VER")) t.type = LL_DE_VERB;
        else if (!t.type && PART("ADJ")) t.type = LL_DE_ADJECTIVE;
        else if (!t.type && PART("PRO")) t.type = LL_DE_PRONOUN;
        else if (!t.type && PART("ART")) t.type = LL_DE_DETERMINER;
        else if (PART("NOM")) t.casus = 1;
        else if (PART("AKK")) t.casus = 2;
        else if (PART("DAT")) t.casus = 3;
        else if (PART("GEN")) t.casus = 4;
        else if (PART("SIN")) t.number = 1;
        else if (PART("PLU")) t.number = 2;
        else if (PART("MAS")) t.gender = GENDER_MAS;
        else if (PART("FEM") || PART("NOG")) t.gender = GENDER_FEM;
        else if (PART("NEU")) t.gender = GENDER_NEU;
        else if (PART("ALG")) t.gender = GENDER_ALG;
        else if (PART("DEF")) t.determination = DET_DEF;
        else if (PART("IND")) t.determination = DET_IND;
#undef PART
        p += n;
        while (*p == ':') p++;
    }
    return t;
}

int ll_de_tok_type(const ll_token *t, ll_de_word_type type) {
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *pos = t->readings[i].pos;
        if (pos && (strcmp(pos, "SENT_END") == 0 || strcmp(pos, "PARA_END") == 0)) return 0;
        if (parse_tag(pos).type == type) return 1;
    }
    return 0;
}

/* ---- AgreementTools ---- */

/* Set of case/number/gender/determination combinations. */
typedef struct {
    uint64_t bits[3];
} categories;

static void add_category(categories *c, const de_tag *t, int gender, int determination) {
    unsigned i = ((t->casus * 3u + t->number) * 5u + (unsigned)gender) * 2u + (determination == DET_IND);
    c->bits[i / 64] |= (uint64_t)1 << (i % 64);
}

static void add_both(categories *c, const de_tag *t, int gender) {
    add_category(c, t, gender, DET_DEF);
    add_category(c, t, gender, DET_IND);
}

static int lemma_is(const ll_reading *r, const char *lemma) { return r->lemma && strcmp(r->lemma, lemma) == 0; }

static categories get_categories(const ll_token *tok, int skip_sol) {
    categories c = {{0}};
    int possessive = ll_de_tok_pos(tok, "PRO:POS");
    for (size_t i = 0; i < tok->n_readings; i++) {
        const ll_reading *r = &tok->readings[i];
        if (!r->pos || (skip_sol && ll_de_ends(r->pos, ":SOL"))) continue;
        de_tag t = parse_tag(r->pos);
        if (!t.casus && !t.number && !t.gender) continue;
        int both = t.determination == 0;
        if (t.gender == GENDER_ALG && !ll_de_ends(r->pos, ":STV") &&
            !(possessive && (lemma_is(r, "ich") || lemma_is(r, "sich")))) {
            for (int g = GENDER_MAS; g <= GENDER_NEU; g++) {
                if (both) add_both(&c, &t, g);
                else add_category(&c, &t, g, t.determination);
            }
        } else if (both || lemma_is(r, "jed") || lemma_is(r, "manch")) {
            add_both(&c, &t, t.gender);
        } else {
            add_category(&c, &t, t.gender, t.determination);
        }
    }
    return c;
}

static int have_common_category(const ll_token *const *tokens, size_t n, int skip_sol, int last_skip_sol) {
    categories all = get_categories(tokens[0], skip_sol);
    for (size_t i = 1; i < n; i++) {
        categories c = get_categories(tokens[i], i + 1 == n ? last_skip_sol : skip_sol);
        for (int k = 0; k < 3; k++) all.bits[k] &= c.bits[k];
    }
    return all.bits[0] || all.bits[1] || all.bits[2];
}

/* ---- AgreementSuggestor2 ---- */

enum { REPLACED_NONE, REPLACED_INS, REPLACED_ZUR };

typedef struct {
    ll_language *lang;
    const ll_token *det, *adj1, *adj2, *noun; /* adj1, adj2: may be NULL */
    const char *preposition;                  /* or NULL */
    const char *skipped;                      /* or NULL */
    int replaced;
} phrase;

typedef struct {
    char *text;
    int edits, distance;
    size_t order;
} suggestion;

typedef struct {
    suggestion *items;
    size_t n, cap;
} suggestions;

enum { CASE_NOM = 1, CASE_AKK = 2, CASE_DAT = 4, CASE_GEN = 8, CASE_ALL = 15 };

/* PrepositionToCases */
static unsigned preposition_cases(const char *preposition) {
    static const char *const gen[] = {
        "abseits", "abzüglich", "angesichts", "anhand", "anlässlich", "anstatt", "anstelle", "aufgrund", "ausgangs",
        "ausschließlich", "ausweislich", "außerhalb", "bar", "behufs", "beidseits", "betreffs", "bezüglich",
        "diesseits", "eingangs", "eingedenk", "einschließlich", "exklusive", "fernab", "halber", "hinsichtlich",
        "infolge", "inklusive", "inmitten", "innerhalb", "innert", "jenseits", "kraft", "längs", "längsseits",
        "mangels", "mittels", "namens", "oberhalb", "rücksichtlich", "seitens", "seitlich", "statt", "trotz",
        "unbeschadet", "uneingedenk", "ungeachtet", "unterhalb", "unweit", "vermittels", "vermittelst", "vermöge",
        "vorbehaltlich", "wegen", "weitab", "während", "zeit", "zugunsten", "zuungunsten", "zuzüglich", "zwecks",
        NULL};
    static const char *const dat[] = {"ab",   "aus",     "außer", "bei",  "binnen", "entgegen", "entsprechend",
                                      "fern", "gegenüber", "gemäß", "getreu", "mit",  "mitsamt",  "nach",
                                      "nebst", "nächst",  "samt",  "seit", "vis-à-vis", "von",  "zu",
                                      "zufolge", "zuliebe", "zuwider", NULL};
    static const char *const akk[] = {"ausgenommen", "betreffend", "bis", "durch", "für", "gegen", "je",  "kontra",
                                      "ohne",        "per",        "pro", "um",    "versus", "via", "wider", "à",
                                      NULL};
    static const char *const dat_akk[] = {"an", "auf", "hinter", "neben", "unter", "vor", "zwischen", "über", NULL};
    unsigned cases = CASE_ALL;
    char *p = preposition ? ll_utf8_tolower(preposition) : NULL;
    if (!p) return cases;
    if (ll_de_equals_any(p, gen)) cases = CASE_GEN;
    else if (ll_de_equals_any(p, dat)) cases = CASE_DAT;
    else if (ll_de_equals_any(p, akk)) cases = CASE_AKK;
    else if (ll_de_equals_any(p, dat_akk)) cases = CASE_DAT | CASE_AKK;
    else if (strcmp(p, "dank") == 0 || strcmp(p, "laut") == 0) cases = CASE_DAT | CASE_GEN;
    else if (strcmp(p, "entlang") == 0) cases = CASE_DAT | CASE_AKK | CASE_GEN;
    free(p);
    return cases;
}

static int same_first_letter(const char *a, const char *b) {
    uint32_t x = 0, y = 0;
    return *a && *b && ll_utf8_decode(a, &x) > 0 && ll_utf8_decode(b, &y) > 0 && x == y;
}

/* "([Dd]as|[Dd]er|[Dd]ie|[Dd]em|[Dd]es)selben?" */
static int is_derselbe(const char *s) {
    if ((s[0] != 'D' && s[0] != 'd') || !s[1] || !s[2]) return 0;
    if (memcmp(s + 1, "as", 2) && memcmp(s + 1, "er", 2) && memcmp(s + 1, "ie", 2) && memcmp(s + 1, "em", 2) &&
        memcmp(s + 1, "es", 2))
        return 0;
    return strcmp(s + 3, "selbe") == 0 || strcmp(s + 3, "selben") == 0;
}

/* "[Ww]elche[nmsr]?" */
static int is_welche(const char *s) {
    if ((s[0] != 'W' && s[0] != 'w') || strncmp(s + 1, "elche", 5) != 0) return 0;
    return !s[6] || (strchr("nmsr", s[6]) && !s[7]);
}

typedef struct {
    const char *number, *gender, *casus;
} inflection;

static void det_forms(const phrase *p, const ll_reading *det, const inflection *f, ll_strvec *out) {
    static const char *const skip[] = {"unsren", "unsrem", "unsres", "unsre", "unsern", "unserm", "unsrer", NULL};
    const char *word = p->det->text, *prefix = NULL;
    const char *endings[2] = {"", NULL};
    if (!det->pos || !det->lemma) return;
    if (is_derselbe(word)) {
        prefix = "PRO:DEM:";
    } else if (is_welche(word)) {
        prefix = "PRO:RIN:";
        endings[0] = ":B/S";
    } else if (strstr(det->pos, "ART:")) {
        prefix = strstr(det->pos, ":DEF:") ? "ART:DEF:" : "ART:IND:";
    } else {
        prefix = strstr(det->pos, "PRO:POS:")   ? "PRO:POS:"
                 : strstr(det->pos, "PRO:DEM:") ? "PRO:DEM:"
                 : strstr(det->pos, "PRO:IND:") ? "PRO:IND:"
                                                : NULL;
        endings[0] = ":BEG";
        endings[1] = ":B/S";
    }
    if (!prefix) return;
    char *lower_word = ll_utf8_tolower(word);
    for (int e = 0; e < 2 && endings[e]; e++) {
        char tag[64];
        ll_strvec forms = {0};
        snprintf(tag, sizeof(tag), "%s%s:%s:%s%s", prefix, f->casus, f->number, f->gender, endings[e]);
        ll_synth_forms(&p->lang->synth, det->lemma, tag, 0, &forms);
        for (size_t i = 0; i < forms.n; i++) {
            char *lower = ll_utf8_tolower(forms.items[i]);
            /* no "dein" for "mein" etc. */
            if (lower && lower_word && same_first_letter(lower, lower_word) && !ll_de_equals_any(lower, skip))
                ll_strvec_push_owned(out, ll_starts_with_uppercase(word) ? ll_utf8_upper_first(forms.items[i])
                                                                         : strdup(forms.items[i]));
            free(lower);
        }
        ll_strvec_free(&forms);
    }
    free(lower_word);
}

static void adj_forms(const phrase *p, const ll_token *adj, const ll_reading *det, const inflection *f,
                      ll_strvec *out) {
    if (!adj) {
        ll_strvec_push(out, "");
        return;
    }
    if (!det->pos) return;
    int definite = strstr(det->pos, ":DEF:") != NULL;
    for (size_t i = 0; i < adj->n_readings; i++) {
        const ll_reading *r = &adj->readings[i];
        if (!r->pos || (strcmp(adj->text, "meisten") == 0 && strcmp(f->number, "SIN") == 0)) continue;
        if (ll_de_starts(r->pos, "ADV:")) {
            ll_strvec_push(out, adj->text);
            continue;
        }
        if (!r->lemma) continue;
        const char *type = ll_de_starts(r->pos, "PA1") ? "PA1" : ll_de_starts(r->pos, "PA2") ? "PA2" : "ADJ";
        const char *degree = strstr(r->pos, ":KOM:") ? "KOM" : strstr(r->pos, ":SUP:") ? "SUP" : "GRU";
        char tag[64];
        ll_strvec forms = {0};
        snprintf(tag, sizeof(tag), "%s:%s:%s:%s:%s:%s%s", type, f->casus, f->number, f->gender, degree,
                 definite ? "DEF" : "IND", *type == 'P' ? ":VER" : "");
        ll_synth_forms(&p->lang->synth, r->lemma, tag, 0, &forms);
        for (size_t k = 0; k < forms.n; k++)
            if (!ll_strvec_contains(out, forms.items[k])) ll_strvec_push(out, forms.items[k]);
        ll_strvec_free(&forms);
    }
}

static const char *after_last_hyphen(const char *s) {
    const char *hyphen = strrchr(s, '-');
    return hyphen ? hyphen + 1 : s;
}

static void noun_forms(const phrase *p, const inflection *f, ll_strvec *out) {
    static const char *const endings[] = {"", ":INF"}; /* INF: "das Züchten" */
    const char *last = after_last_hyphen(p->noun->text);
    ll_strvec all = {0};
    for (size_t i = 0; i < p->noun->n_readings; i++) {
        const char *lemma = p->noun->readings[i].lemma;
        if (!lemma) continue;
        for (int e = 0; e < 2; e++) {
            char tag[64];
            snprintf(tag, sizeof(tag), "SUB:%s:%s:%s%s", f->casus, f->number, f->gender, endings[e]);
            size_t before = all.n;
            ll_synth_forms(&p->lang->synth, lemma, tag, 0, &all);
            if (all.n > before || last == p->noun->text) continue;
            ll_strvec forms = {0};
            char *first = strndup(p->noun->text, (size_t)(last - p->noun->text));
            ll_synth_forms(&p->lang->synth, after_last_hyphen(lemma), tag, 0, &forms);
            for (size_t k = 0; k < forms.n && first; k++) ll_strvec_push_owned(&all, ll_de_join(first, forms.items[k]));
            free(first);
            ll_strvec_free(&forms);
        }
    }
    /* "Blutfluß" is the old spelling if there is also "Blutfluss". */
    ll_strvec old = {0};
    for (size_t i = 0; i < all.n; i++)
        if (strstr(all.items[i], "ss")) ll_strvec_push_owned(&old, ll_str_replace_all(all.items[i], "ss", "ß"));
    for (size_t i = 0; i < all.n; i++)
        if (!ll_strvec_contains(&old, all.items[i])) ll_strvec_push(out, all.items[i]);
    ll_strvec_free(&old);
    ll_strvec_free(&all);
}

static char *join_phrase(const char *det, const char *skipped, const char *adj1, const char *adj2,
                         const char *noun) {
    const char *parts[] = {det, skipped, adj1, adj2, noun};
    size_t len = 1;
    for (int i = 0; i < 5; i++) len += parts[i] ? strlen(parts[i]) + 1 : 0;
    char *s = (char *)calloc(len, 1);
    for (int i = 0; i < 5 && s; i++) {
        if (!parts[i] || (!*parts[i] && (i == 2 || i == 3))) continue;
        if (i > 0) strcat(s, " ");
        strcat(s, parts[i]);
    }
    return s;
}

int ll_de_levenshtein(const char *a, const char *b) {
    size_t n = ll_utf8_len(b);
    int *row = (int *)malloc((n + 1) * sizeof(*row));
    if (!row) return 0;
    for (size_t j = 0; j <= n; j++) row[j] = (int)j;
    for (int i = 1; *a; i++) {
        uint32_t ca = 0, cb = 0;
        a += ll_utf8_decode(a, &ca);
        int diagonal = row[0];
        row[0] = i;
        const char *p = b;
        for (size_t j = 1; j <= n; j++) {
            p += ll_utf8_decode(p, &cb);
            int best = diagonal + (ca != cb);
            if (row[j] + 1 < best) best = row[j] + 1;
            if (row[j - 1] + 1 < best) best = row[j - 1] + 1;
            diagonal = row[j];
            row[j] = best;
        }
    }
    int distance = row[n];
    free(row);
    return distance;
}

/* Takes ownership of text. */
static void add_suggestion(suggestions *s, char *text, int edits, const char *original) {
    int known = !text;
    for (size_t i = 0; i < s->n && !known; i++)
        known = s->items[i].edits == edits && strcmp(s->items[i].text, text) == 0;
    if (!known && s->n == s->cap) {
        size_t cap = s->cap ? s->cap * 2 : 16;
        suggestion *items = (suggestion *)realloc(s->items, cap * sizeof(*items));
        if (items) {
            s->items = items;
            s->cap = cap;
        } else {
            known = 1;
        }
    }
    if (known) {
        free(text);
        return;
    }
    s->items[s->n] = (suggestion){text, edits, ll_de_levenshtein(text, original), s->n};
    s->n++;
}

static void combine(const phrase *p, const char *original, const ll_strvec *dets, const ll_strvec *adjs1,
                    const ll_strvec *adjs2, const ll_strvec *nouns, suggestions *out) {
    for (size_t d = 0; d < dets->n; d++)
        for (size_t a = 0; a < adjs1->n; a++)
            for (size_t b = 0; b < adjs2->n; b++)
                for (size_t k = 0; k < nouns->n; k++) {
                    const char *det = dets->items[d], *adj1 = adjs1->items[a], *adj2 = adjs2->items[b];
                    int edits = strcmp(det, p->det->text) != 0;
                    edits += p->adj1 && strcmp(adj1, p->adj1->text) != 0;
                    edits += p->adj2 && strcmp(adj2, p->adj2->text) != 0;
                    edits += strcmp(nouns->items[k], p->noun->text) != 0;
                    if (edits > 0)
                        add_suggestion(out, join_phrase(det, p->skipped, adj1, adj2, nouns->items[k]), edits,
                                       original);
                }
}

static int cmp_suggestions(const void *a, const void *b) {
    const suggestion *x = (const suggestion *)a, *y = (const suggestion *)b;
    if (x->edits != y->edits) return x->edits - y->edits;
    if (x->distance != y->distance) return x->distance - y->distance;
    return x->order < y->order ? -1 : 1;
}

/* "der" -> "zur"; NULL: the suggestion is dropped */
static char *add_contraction(const char *text, int replaced) {
    static const char *const zur[][2] = {{"der", "zur"}, {"den", "zu"}, {"dem", "zum"}};
    static const char *const ins[][2] = {{"das", "ins"}, {"dem", "im"}, {"den", "in den"}, {"die", "in die"}};
    const char *const(*map)[2] = replaced == REPLACED_ZUR ? zur : ins;
    size_t n = replaced == REPLACED_ZUR ? 3 : replaced == REPLACED_INS ? 4 : 0;
    for (size_t i = 0; i < n; i++)
        if (ll_de_starts(text, map[i][0])) return ll_de_join(map[i][1], text + 3);
    return replaced == REPLACED_INS ? NULL : strdup(text);
}

/* Only the suggestions with the fewest changed words. */
static void get_suggestions(const phrase *p, ll_strvec *out) {
    static const char *const numbers[] = {"SIN", "PLU"}, *const genders[] = {"MAS", "FEM", "NEU", "NOG"},
                             *const cases[] = {"NOM", "AKK", "DAT", "GEN"};
    const char *preposition = p->replaced == REPLACED_ZUR   ? "zu"
                              : p->replaced == REPLACED_INS ? "in"
                                                            : p->preposition;
    unsigned allowed = preposition_cases(preposition);
    char *original = join_phrase(p->det->text, NULL, p->adj1 ? p->adj1->text : NULL, p->adj2 ? p->adj2->text : NULL,
                                 p->noun->text);
    suggestions all = {0};
    for (int i = 0; i < 2 * 4 * 4 && original; i++) {
        if (!(allowed & (1u << (i % 4)))) continue;
        inflection noun = {numbers[i / 16], genders[i / 4 % 4], cases[i % 4]}, rest = noun;
        if (strcmp(noun.gender, "NOG") == 0) rest.gender = "MAS"; /* "meinem Eltern" -> "meine Eltern" */
        ll_strvec nouns = {0};
        noun_forms(p, &noun, &nouns);
        for (size_t r = 0; r < p->det->n_readings && nouns.n > 0; r++) {
            const ll_reading *det = &p->det->readings[r];
            ll_strvec dets = {0}, adjs1 = {0}, adjs2 = {0};
            det_forms(p, det, &rest, &dets);
            if (dets.n > 0) adj_forms(p, p->adj1, det, &rest, &adjs1);
            if (adjs1.n > 0) adj_forms(p, p->adj2, det, &rest, &adjs2);
            combine(p, original, &dets, &adjs1, &adjs2, &nouns, &all);
            ll_strvec_free(&dets);
            ll_strvec_free(&adjs1);
            ll_strvec_free(&adjs2);
        }
        ll_strvec_free(&nouns);
    }
    if (all.n > 1) qsort(all.items, all.n, sizeof(*all.items), cmp_suggestions);
    int edits = 0;
    for (size_t i = 0; i < all.n; i++) {
        char *text = edits && all.items[i].edits > edits ? NULL : add_contraction(all.items[i].text, p->replaced);
        if (text) {
            edits = all.items[i].edits;
            ll_strvec_push_owned(out, text);
        }
        free(all.items[i].text);
    }
    free(all.items);
    free(original);
}

/* ---- AgreementRule ---- */

typedef struct {
    ll_language *lang;
    ll_rule *rule;
    ll_de_view view;
    ll_token *t; /* view.t with "ins", "zur" etc. as articles */
    int *replaced;
    size_t n;
    const char *text;
    ll_rule_match_vec *out;
} agreement;

static int agreement_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                           ll_rule_match_vec *out);

/* The phrase has no agreement or spelling errors. */
static int is_correct_phrase(const agreement *a, const char *text) {
    char err[256] = "";
    ll_sentence_vec sentences = {0};
    if (ll_analyze_text_internal(NULL, a->lang, text, &sentences, err, sizeof(err)) != 0) return 0;
    int ok = 1;
    for (size_t i = 0; i < sentences.n && ok; i++) {
        ll_sentence *s = &sentences.items[i];
        ll_rule_match_vec matches = {0};
        ok = agreement_match(a->lang, a->rule, s->tokens, s->n_tokens, text, &matches) == 0 && matches.n == 0;
        ll_rule_match_vec_free(&matches);
        /* The rule of the other variants has a different name, so LanguageTool does not run it here. */
        if (ok && a->lang->spelling && strcmp(ll_german_variant(a->lang)->spell_rule_id, "GERMAN_SPELLER_RULE") == 0) {
            ok = ll_spelling_match_sentence(a->lang, s->tokens, s->n_tokens, text, &matches) == 0 && matches.n == 0;
            ll_rule_match_vec_free(&matches);
        }
    }
    ll_sentence_vec_free(&sentences);
    return ok;
}

/* "Der Haus Boot": the words from first up to the noun at i and the next one can be a compound.
 * Returns 1 if there is a match, -1 on error. */
static int compound_error(const agreement *a, size_t first, const char *skipped, const size_t *adjectives,
                          size_t n_adjectives, size_t i) {
    if (i + 1 >= a->n || !ll_starts_with_uppercase(a->view.t[i + 1].text)) return 0;
    const ll_token *noun = &a->view.t[i], *next = &a->view.t[i + 1];
    int other = next->n_readings > 0;
    for (size_t k = 0; k < next->n_readings; k++)
        other &= next->readings[k].pos && !ll_de_starts(next->readings[k].pos, "SUB");
    if (other || !ll_de_tok_tagged(next)) return 0;
    char *lower = ll_utf8_lower_first(next->text), *hyphen = ll_de_join(noun->text, "-");
    char *words[2] = {lower ? ll_de_join(noun->text, lower) : NULL, hyphen ? ll_de_join(hyphen, next->text) : NULL};
    const char *sugs[2];
    size_t n = 0;
    char *phrases[2] = {0};
    for (int k = 0; k < 2 && words[k]; k++) {
        phrases[k] = join_phrase(a->view.t[first].text, skipped,
                                 n_adjectives > 0 ? a->view.t[adjectives[0]].text : NULL,
                                 n_adjectives > 1 ? a->view.t[adjectives[1]].text : NULL, words[k]);
        if (phrases[k] && is_correct_phrase(a, phrases[k])) sugs[n++] = phrases[k];
    }
    int rc = 0;
    if (n > 0) {
        rc = ll_native_push_match(a->out, a->rule, a->view.t[first].start, next->end,
                                  "Wenn es sich um ein zusammengesetztes Nomen handelt, wird es zusammengeschrieben.",
                                  "", sugs, n);
        if (rc == 0) {
            a->out->items[a->out->n - 1].url =
                strdup("https://dict.leo.org/grammatik/deutsch/Rechtschreibung/Regeln/Getrennt-zusammen/"
                       "Nomen.html#grammarAnchor-Nomen-49575");
            rc = 1;
        }
    }
    for (int k = 0; k < 2; k++) {
        free(words[k]);
        free(phrases[k]);
    }
    free(lower);
    free(hyphen);
    return rc;
}

static int push_mismatch(const agreement *a, const phrase *p) {
    static const char *const msg = "Möglicherweise passen das Nomen und die Wörter, die das Nomen beschreiben, "
                                   "grammatisch nicht zusammen.";
    ll_strvec sugs = {0};
    get_suggestions(p, &sugs);
    int rc = ll_native_push_match(a->out, a->rule, p->det->start, p->noun->end, msg,
                                  "Evtl. passen Wörter grammatisch nicht zusammen.", (const char *const *)sugs.items,
                                  sugs.n);
    ll_strvec_free(&sugs);
    return rc;
}

static int skips_sol(const ll_token *det) {
    static const char *const words[] = {"manche",  "jegliche", "jeglicher", "andere", "anderer",  "anderen", "sämtliche",
                                        "sämtlicher", "etliche", "etlicher", "viele", "vieler",  "wenige",  "weniger",
                                        "einige",  "einiger",  "mehrerer",  "mehrere", NULL};
    return !ll_de_fold_any(det->text, words);
}

/* The noun at i follows the determiner. */
static int check_noun(agreement *a, phrase *p, size_t det, size_t i) {
    static const char *const ignored[] = {
        "A", "Prozent", "Wollen", "Gramm", "Kilogramm", "Flippers", "Standart", "Stellungsname",
        "Kündigungsscheiben", "Piepen", "Badlands", "Visual", "Special", "Multiple", "Chief", "Carina", "Wüstenrot",
        "Rückgrad", "Rückgrads", "Anteilname", "Aalen", "Meter", "Boots", "Taxameter", "Bild", "Emirates", "Uhr",
        "cm", "km", "Nr", "KSC", "ANC", "DJK", "RP", "-", NULL};
    p->noun = &a->t[i];
    if (ll_de_equals_any(p->noun->text, ignored)) return 0;
    const ll_token *words[2] = {p->det, p->noun};
    int stv = p->det->n_readings == 1 && p->det->readings[0].pos && ll_de_ends(p->det->readings[0].pos, ":STV");
    if (!stv && have_common_category(words, 2, 0, 0)) return 0;
    if (strcmp(p->det->text, "allen") == 0 && strcmp(p->noun->text, "Grund") == 0) return 0;
    if (ll_de_immune(&a->view, det) || ll_de_immune(&a->view, i)) return 0;
    int rc = 0;
    if (det + 1 == i) rc = compound_error(a, det, NULL, NULL, 0, i);
    if (rc != 0) return rc < 0 ? -1 : 0;
    return push_mismatch(a, p);
}

/* One adjective at i and the noun at i + 1. */
static int check_adj_noun(agreement *a, phrase *p, size_t det, size_t i) {
    p->adj1 = &a->t[i];
    p->noun = &a->t[i + 1];
    if (ll_utf8_len(p->noun->text) < 2) return 0;
    const ll_token *words[3] = {p->det, p->adj1, p->noun};
    if (have_common_category(words, 3, skips_sol(p->det), 1)) return 0;
    if ((strcmp(p->noun->text, "Herr") == 0 || strcmp(p->noun->text, "Frau") == 0) && det + 3 < a->n &&
        (!ll_de_tok_tagged(&a->view.t[det + 3]) || ll_de_tok_pos(&a->view.t[det + 3], "EIG:")))
        return 0;
    if (ll_de_immune(&a->view, det)) return 0;
    int rc = 0;
    if (det + 4 < a->n && ll_starts_with_uppercase(a->view.t[det + 3].text)) {
        size_t adjectives[2] = {det + 1, det + 2};
        rc = compound_error(a, det, NULL, adjectives, 2, det + 3);
    }
    if (rc == 0 && det + 3 == i + 2) rc = compound_error(a, det, NULL, &i, 1, i + 1);
    if (rc != 0) return rc < 0 ? -1 : 0;
    return ll_de_tok_pos(p->noun, "ABK") ? 0 : push_mismatch(a, p);
}

/* Two adjectives at i and the noun at i + 2. */
static int check_adj_adj_noun(agreement *a, phrase *p, size_t det, size_t i) {
    p->adj1 = &a->t[i];
    p->adj2 = &a->t[i + 1];
    p->noun = &a->t[i + 2];
    const ll_token *words[4] = {p->det, p->adj1, p->adj2, p->noun};
    if (have_common_category(words, 4, skips_sol(p->det), 1) || ll_de_immune(&a->view, det)) return 0;
    size_t next = det + 4 + (p->skipped != NULL);
    int rc = 0;
    if (next == i + 3 && ll_starts_with_uppercase(p->noun->text)) {
        size_t adjectives[2] = {i, i + 1};
        rc = compound_error(a, det, p->skipped, adjectives, 2, i + 2);
    }
    if (rc != 0) return rc < 0 ? -1 : 0;
    return ll_de_tok_pos(p->noun, "ABK") ? 0 : push_mismatch(a, p);
}

static int is_numeric(const char *s) { return *s && s[strspn(s, "0123456789")] == '\0'; }

static size_t skip_modifier(const ll_token *t, size_t n, size_t i) {
    static const char *const modifiers[] = {
        "zu", "überraschend", "ungeahnt", "absolut", "ausgesprochen", "außergewöhnlich", "außerordentlich", "äußerst",
        "besonders", "dringend", "echt", "einigermaßen", "enorm", "extrem", "fast", "ganz", "entschieden", "geradezu",
        "zeitweise", "halbwegs", "höchst", "komplett", "laufend", "recht", "relativ", "sehr", "total", "überaus",
        "ungewöhnlich", "unglaublich", "völlig", "weit", "wirklich", "gerade", "vereint", "überwiegend", "gewollt",
        "angestrengt", "ziemlich", NULL};
    static const char *const mit[] = {"mir", "dir", "ihm", "ihr", "ihnen", "uns", "euch", NULL};
    static const char *const ohne[] = {"mich", "dich", "ihn", "sie", "uns", "euch", NULL};
    static const char *const units[] = {"gramm", "Gramm", "Meter", "meter", NULL};
#define IS(k, word) (strcmp(t[k].text, word) == 0)
    if (i + 1 < n && IS(i, "relativ") && IS(i + 1, "gesehen")) i += 2;
    if (i + 1 < n && (IS(i, "viel") || IS(i, "weit")) && (IS(i + 1, "weniger") || IS(i + 1, "eher"))) i += 2;
    else if (i + 1 < n && ll_de_equals_any(t[i].text, modifiers)) i++;
    if (i + 1 < n && ((ll_utf8_equal_fold(t[i].text, "mit") && ll_de_fold_any(t[i + 1].text, mit)) ||
                      (ll_utf8_equal_fold(t[i].text, "ohne") && ll_de_fold_any(t[i + 1].text, ohne))))
        i += 2;
    if (i + 1 < n && (is_numeric(t[i].text) || ll_de_tok_pos_is(&t[i], "ZAL"))) {
        size_t after = i + 3 < n && IS(i + 1, ",") && is_numeric(t[i + 2].text) ? i + 3 : i + 1;
        for (int k = 0; units[k]; k++)
            if (ll_de_ends(t[after].text, units[k])) return after + 1;
    }
#undef IS
    return i;
}

static int is_relevant_pronoun(const ll_token *t, size_t i) {
    static const char *const ignored[] = {
        "nichts", "alles", "dies", "ebendies", "ich", "dir", "dich", "du", "d", "er", "sie", "es", "wir", "mich",
        "mir", "uns", "ihnen", "euch", "ihm", "ihr", "ihn", "dessen", "deren", "denen", "sich", "aller", "allen",
        "man", "beide", "beiden", "beider", "wessen", "a", "alle", "etwas", "irgendetwas", "irgendwas", "irgendwer",
        "was", "wer", "wem", "jenen", "diejenigen", "irgendjemand", "irgendjemandes", "jemand", "jemandes",
        "niemand", "niemandes", NULL};
    return ll_de_tok_type(&t[i], LL_DE_PRONOUN) && !ll_de_fold_any(t[i].text, ignored) &&
           !(i > 0 && ll_utf8_equal_fold(t[i - 1].text, "vor") && ll_utf8_equal_fold(t[i].text, "allem"));
}

static int could_be_relative_clause(const ll_token *t, size_t n, size_t i) {
    int pronoun = ll_de_tok_lemma(&t[i], "der") || ll_de_tok_lemma(&t[i], "welch");
    if (i >= 1 && strcmp(t[i - 1].text, ",") == 0 && pronoun && i + 3 < n) return 1;
    if (i < 2 || strcmp(t[i - 2].text, ",") != 0) return 0;
    return (ll_de_tok_pos(&t[i - 1], "PRP:") && pronoun) ||
           (ll_de_tok_pos_is(&t[i - 1], "KON:UNT") &&
            (ll_de_tok_lemma(&t[i], "jen") || ll_de_tok_lemma(&t[i], "dies") || ll_de_tok_lemma(&t[i], "ebendies")));
}

static int is_adjective(const ll_token *t) {
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *pos = t->readings[i].pos;
        if (pos && ll_de_starts(pos, "ADJ") && !strstr(pos, "PRD")) return 1;
    }
    return ll_de_tok_pos_part(t, "PA1") || ll_de_tok_pos_part(t, "PA2");
}

static int is_followed_by_abbreviation(const ll_token *t, size_t n, size_t i) {
    static const char *const participles[] = {"zugeschriebene", "zugeschriebenen", "genannte", "genannten", NULL};
#define IS_ART(k) ((k) + 1 < n && strcmp(t[k].text, "Art") == 0 && strcmp(t[(k) + 1].text, ".") == 0)
    return IS_ART(i + 1) || IS_ART(i + 2) ||
           (i + 3 < n && (ll_de_tok_pos_part(&t[i + 2], "PA1") || ll_de_equals_any(t[i + 2].text, participles)));
#undef IS_ART
}

/* 1: nothing else to check in this sentence */
static int check_determiner(agreement *a, size_t i) {
    static const char *const articles[] = {"der", "die", "das", "des", "dieses", NULL};
    const ll_token *t = a->t;
    size_t n = a->n;
    if (t[i].sent_start || (!ll_de_tok_type(&t[i], LL_DE_DETERMINER) && !is_relevant_pronoun(t, i))) return 0;
    if (could_be_relative_clause(t, n, i) || is_followed_by_abbreviation(t, n, i)) return 0;
    if (i > 0 && ll_de_fold_any(t[i - 1].text, articles) &&
        (strcmp(t[i].text, "eine") == 0 || strcmp(t[i].text, "einen") == 0))
        return 0;
    size_t next = skip_modifier(t, n, i + 1);
    int adjective = next < n && is_adjective(&t[next]);
    if (next >= n || (adjective && next + 1 >= n)) return !ll_de_immune(&a->view, i);
    char *skipped = next > i + 1 ? strndup(a->text + t[i + 1].start, t[next - 1].end - t[i + 1].start) : NULL;
    int was = i >= 2 && ll_utf8_equal_fold(t[i - 2].text, "was"); /* "Was für eine schöner Sonnenuntergang!" */
    phrase p = {.lang = a->lang,
                .det = &t[i],
                .preposition = i >= 1 && !was ? t[i - 1].text : NULL,
                .skipped = skipped,
                .replaced = a->replaced[i]};
    int rc = 0;
    if (!adjective) {
        if (ll_de_tok_type(&t[next], LL_DE_NOUN) && strcmp(t[next].text, "Herr") != 0) rc = check_noun(a, &p, i, next);
    } else if (ll_de_tok_type(&t[next + 1], LL_DE_NOUN)) {
        if (next > i + 1) p.replaced = REPLACED_NONE;
        if (!(i >= 2 && ll_de_tok_type(&t[i - 2], LL_DE_ADJECTIVE) && strcmp(t[i - 1].text, "als") == 0 &&
              strcmp(t[i].text, "das") == 0))
            rc = check_adj_noun(a, &p, i, next);
    } else if (next + 2 < n && ll_de_tok_type(&t[next + 2], LL_DE_NOUN) &&
               ll_de_tok_type(&t[next + 1], LL_DE_ADJECTIVE)) {
        rc = check_adj_adj_noun(a, &p, i, next);
    }
    free(skipped);
    return rc;
}

static int agreement_match(ll_language *lang, ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                           ll_rule_match_vec *out) {
    static const char *const ins[] = {"ins",     "ans",    "aufs",  "vors", "durchs",
                                      "hinters", "unters", "übers", "fürs", "ums", NULL};
    static ll_reading das = {.pos = (char *)"ART:DEF:AKK:SIN:NEU", .lemma = (char *)"das"};
    static ll_reading der = {.pos = (char *)"ART:DEF:DAT:SIN:FEM", .lemma = (char *)"der"};
    agreement a = {.lang = lang, .rule = rule, .text = text, .out = out};
    if (ll_de_view_init(&a.view, lang, LL_DE_AP_AGREEMENT, tokens, n_tokens, text) != 0) return -1;
    a.n = a.view.n;
    a.t = (ll_token *)malloc((a.n + 1) * sizeof(*a.t));
    a.replaced = (int *)calloc(a.n + 1, sizeof(*a.replaced));
    int rc = a.t && a.replaced ? 0 : -1;
    for (size_t i = 0; i < a.n && rc == 0; i++) {
        a.t[i] = a.view.t[i];
        int zur = strcmp(a.t[i].text, "zur") == 0;
        if (!zur && !ll_de_equals_any(a.t[i].text, ins)) continue;
        a.replaced[i] = zur ? REPLACED_ZUR : REPLACED_INS;
        a.t[i].text = (char *)(zur ? "der" : "das");
        a.t[i].readings = zur ? &der : &das;
        a.t[i].n_readings = 1;
    }
    for (size_t i = 0; i < a.n && rc == 0; i++) rc = check_determiner(&a, i);
    free(a.t);
    free(a.replaced);
    ll_de_view_free(&a.view);
    return rc < 0 ? -1 : 0;
}

/* ---- AgreementRule2 ---- */

static void adjective_suggestions(ll_language *lang, const ll_token *adj, const ll_token *noun, ll_strvec *out) {
    if (adj->n_readings == 0 || !adj->readings[0].lemma) return;
    for (size_t i = 0; i < noun->n_readings; i++) {
        const char *pos = noun->readings[i].pos;
        if (!pos) continue;
        const char *gender = strstr(pos, ":MAS")   ? "MAS"
                             : strstr(pos, ":FEM") ? "FEM"
                             : strstr(pos, ":NEU") ? "NEU"
                                                   : NULL;
        const char *number = strstr(pos, ":SIN:") ? "SIN" : strstr(pos, ":PLU:") ? "PLU" : NULL;
        if (!gender || !number) continue;
        char tag[64];
        ll_strvec forms = {0};
        snprintf(tag, sizeof(tag), "ADJ:NOM:%s:%s:GRU:SOL", number, gender);
        ll_synth_forms(&lang->synth, adj->readings[0].lemma, tag, 1, &forms);
        for (size_t k = 0; k < forms.n; k++) {
            char *upper = ll_utf8_upper_first(forms.items[k]);
            char *text = upper ? join_phrase(upper, NULL, NULL, NULL, noun->text) : NULL;
            if (text && !ll_strvec_contains(out, text)) ll_strvec_push_owned(out, text);
            else free(text);
            free(upper);
        }
        ll_strvec_free(&forms);
    }
}

static int agreement2_match(ll_language *lang, ll_rule *rule, ll_token *t, size_t n, const char *text,
                            ll_rule_match_vec *out) {
    static const char *const quotes[] = {"\"", "„", "»", "«", NULL};
    ll_de_view view;
    if (ll_de_view_init(&view, lang, LL_DE_AP_AGREEMENT2, t, n, text) != 0) return -1;
    int rc = 0;
    for (size_t i = 0; i < n; i++) {
        if (t[i].sent_start || ll_de_equals_any(t[i].text, quotes)) continue;
        if (i + 1 >= n || !ll_de_tok_pos(&t[i], "ADJ") || !ll_de_tok_pos(&t[i + 1], "SUB") ||
            ll_de_tok_pos(&t[i + 1], "EIG"))
            break;
        const ll_token *words[2] = {&t[i], &t[i + 1]};
        if (ll_utf8_equal_fold(t[i].text, "unter") || ll_de_immune(&view, i) || ll_de_immune(&view, i + 1)) continue;
        if (i + 2 < n && ll_de_tok_pos(&t[i + 2], "SUB")) break;
        if (have_common_category(words, 2, 0, 0)) continue;
        ll_strvec sugs = {0};
        adjective_suggestions(lang, &t[i], &t[i + 1], &sugs);
        rc = ll_native_push_match(
            out, rule, t[i].start, t[i + 1].end,
            "Möglicherweise fehlende grammatikalische Übereinstimmung zwischen Adjektiv und Nomen bezüglich Kasus, "
            "Numerus oder Genus. Beispiel: 'kleiner Haus' statt 'kleines Haus'",
            "Möglicherweise keine Übereinstimmung bezüglich Kasus, Numerus oder Genus",
            (const char *const *)sugs.items, sugs.n);
        ll_strvec_free(&sugs);
        break;
    }
    ll_de_view_free(&view);
    return rc;
}

int ll_german_agreement_rules_init(ll_language *lang, char *err, size_t errsz) {
    if (ll_native_add_rule(lang, "DE_AGREEMENT",
                           "Kongruenz von Nominalphrasen (unvollständig!), z.B. 'mein kleiner (kleines) Haus'",
                           "GRAMMAR", "Grammatik", "uncategorized",
                           "https://languagetool.org/insights/de/beitrag/deklination/", 0, 0, agreement_match, NULL,
                           NULL, NULL, err, errsz) != 0)
        return -1;
    return ll_native_add_rule(lang, "DE_AGREEMENT2",
                              "Kongruenz von Adjektiv und Nomen (unvollständig!), z.B. 'kleiner (kleines) Haus'",
                              "GRAMMAR", "Grammatik", "uncategorized", NULL, 0, 0, agreement2_match, NULL, NULL, NULL,
                              err, errsz);
}
