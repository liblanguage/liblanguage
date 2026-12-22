#include "lang/ca/catalan.h"
#include "core/utf8.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include <utf8proc.h>

/* Helpers of the filters: strings, tags, weak pronouns (PronomsFeblesHelper),
 * articles (ApostophationHelper) and verb phrases (VerbSynthesizer). */

const char LL_CA_ASPIRATED[] =
#include "lang/ca/catalan_aspirated.inc"
    ;

/* ---------------------------------------------------------------- strings */

const char *ll_ca_cat(ll_ca_env *e, const char *first, ...) {
    va_list ap;
    size_t n = 1;
    va_start(ap, first);
    for (const char *s = first; s; s = va_arg(ap, const char *)) n += strlen(s);
    va_end(ap);
    char *out = (char *)ll_arena_alloc(&e->arena, n), *p = out;
    if (!out) return "";
    va_start(ap, first);
    for (const char *s = first; s; s = va_arg(ap, const char *)) {
        size_t k = strlen(s);
        memcpy(p, s, k);
        p += k;
    }
    va_end(ap);
    *p = '\0';
    return out;
}

const char *ll_ca_keep(ll_ca_env *e, char *s) {
    const char *out = s ? ll_arena_strdup(&e->arena, s) : NULL;
    free(s);
    return out ? out : "";
}

const char *ll_ca_lower(ll_ca_env *e, const char *s) { return ll_ca_keep(e, ll_utf8_tolower(s)); }
const char *ll_ca_upper_first(ll_ca_env *e, const char *s) { return ll_ca_keep(e, ll_utf8_upper_first(s)); }

/* StringTools.preserveCase() */
const char *ll_ca_preserve_case(ll_ca_env *e, const char *s, const char *model) {
    if (ll_is_capitalized_word(model)) return ll_ca_upper_first(e, ll_ca_lower(e, s));
    if (*model && ll_is_all_uppercase(model)) return ll_ca_keep(e, ll_utf8_toupper(s));
    return s;
}

const char *ll_ca_replace(ll_ca_env *e, const char *s, const char *from, const char *to) {
    return strstr(s, from) ? ll_ca_keep(e, ll_str_replace_all(s, from, to)) : s;
}

/* StringTools.removeDiacritics() */
const char *ll_ca_plain(ll_ca_env *e, const char *s) {
    utf8proc_uint8_t *out = NULL;
    utf8proc_ssize_t n = utf8proc_map((const utf8proc_uint8_t *)s, 0, &out,
                                      UTF8PROC_NULLTERM | UTF8PROC_STABLE | UTF8PROC_DECOMPOSE | UTF8PROC_STRIPMARK);
    if (n < 0) {
        free(out);
        return s;
    }
    return ll_ca_keep(e, (char *)out);
}

int ll_ca_same_letters(ll_ca_env *e, const char *a, const char *b) {
    return strcmp(ll_ca_lower(e, ll_ca_plain(e, a)), ll_ca_lower(e, ll_ca_plain(e, b))) == 0;
}

const char *ll_ca_adapt(ll_ca_env *e, const char *s, const char *original) {
    return ll_ca_keep(e, ll_catalan_adapt_suggestion(e->lang, s, original));
}

const char *ll_ca_text(ll_ca_env *e, int from, int to) {
    const char *out = "";
    for (int i = from; i <= to && i < e->n; i++)
        out = CA_CAT(e, out, i > from && e->tokens[i].whitespace_before ? " " : "", e->tokens[i].text);
    return out;
}

static const char *trim(ll_ca_env *e, const char *s) {
    while (*s == ' ') s++;
    size_t n = strlen(s);
    while (n && s[n - 1] == ' ') n--;
    const char *out = ll_arena_strndup(&e->arena, s, n);
    return out ? out : "";
}

static int ends_with(const char *s, const char *suffix) {
    size_t n = strlen(s), k = strlen(suffix);
    return n >= k && strcmp(s + n - k, suffix) == 0;
}

/* ------------------------------------------------------------------- tags */

static int branch_matches(const char *p, const char *end, const char *s) {
    while (p < end) {
        const char *next = p + 1;
        if (*p == '[') {
            next = p + 1;
            while (next < end && *next != ']') next++;
            next++;
        }
        if (next < end && *next == '*') { /* only ".*" is used */
            for (;; s++) {
                if (branch_matches(next + 1, end, s)) return 1;
                if (!*s) return 0;
            }
        }
        if (!*s) return 0;
        if (*p == '[') {
            int negated = p[1] == '^', found = 0;
            for (const char *q = p + 1 + negated; q < next - 1; q++) found |= *q == *s;
            if (found == negated) return 0;
        } else if (*p != '.' && *p != *s) {
            return 0;
        }
        p = next;
        s++;
    }
    return *s == '\0';
}

int ll_ca_tag_is(const char *pattern, const char *tag) {
    for (const char *p = pattern;; p++) {
        const char *end = p + strcspn(p, "|");
        if (branch_matches(p, end, tag)) return 1;
        if (!*end) return 0;
        p = end;
    }
}

const ll_reading *ll_ca_reading(const ll_token *t, const char *pattern) {
    for (size_t i = 0; i < t->n_readings; i++)
        if (t->readings[i].pos && *t->readings[i].pos && ll_ca_tag_is(pattern, t->readings[i].pos)) return &t->readings[i];
    return NULL;
}

int ll_ca_has_tag(const ll_token *t, const char *prefix) {
    for (size_t i = 0; i < t->n_readings; i++)
        if (t->readings[i].pos && strncmp(t->readings[i].pos, prefix, strlen(prefix)) == 0) return 1;
    return 0;
}

int ll_ca_has_chunk(const ll_token *t, const char *chunk) {
    for (size_t i = 0; i < t->n_chunk_tags; i++)
        if (strcmp(t->chunk_tags[i], chunk) == 0) return 1;
    return 0;
}

int ll_ca_has_lemma(const ll_token *t, const char *lemma) {
    for (size_t i = 0; i < t->n_readings; i++)
        if (t->readings[i].lemma && strcmp(t->readings[i].lemma, lemma) == 0) return 1;
    return 0;
}

const char *ll_ca_synth(ll_ca_env *e, const char *lemma, const char *tag, int is_regex) {
    ll_strvec forms = {0};
    if (!lemma || !tag) return NULL;
    ll_synth_forms(&e->lang->synth, lemma, tag, is_regex, &forms);
    const char *out = forms.n ? ll_arena_strdup(&e->arena, forms.items[0]) : NULL;
    ll_strvec_free(&forms);
    return out;
}

/* --------------------------------------------------------------- pronouns */

static const char *const pronouns[][7] = {
#include "lang/ca/catalan_pronouns.inc"
};
#define N_PRONOUNS (sizeof(pronouns) / sizeof(pronouns[0]))

static const char *fix_order(const char *s) {
    static const char *const wrong[][2] = {{"me se", "se'm"}, {"me s'", "se m'"}, {"te se", "se't"},
                                           {"te s'", "se t'"}, {"li se", "se li"}, {"li s'", "se li"},
                                           {"mi", "m'hi"},     {"si", "s'hi"},     {"nosi", "-nos-hi"},
                                           {"losi", "-los-hi"}};
    for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++)
        if (strcmp(s, wrong[i][0]) == 0) return wrong[i][1];
    return s;
}

const char *ll_ca_pronoun(ll_ca_env *e, const char *pronoun, ll_ca_position position) {
    const char *s = fix_order(trim(e, ll_ca_lower(e, pronoun)));
    for (size_t i = 0; i < N_PRONOUNS; i++)
        for (size_t k = 0; k < 7; k++) {
            if (strcmp(s, pronouns[i][k]) != 0) continue;
            const char *out = pronouns[i][position];
            int space = position == CA_BEFORE || (position == CA_BEFORE_VOWEL && !ends_with(out, "'"));
            return space ? CA_CAT(e, out, " ") : out;
        }
    return ""; /* it does not exist, as in "-t" */
}

int ll_ca_vowel_start(ll_ca_env *e, const char *s) { return ll_regex_match(ll_ca_re(e->lang, CA_RE_VOWEL_START), s); }

const char *ll_ca_pronoun_before(ll_ca_env *e, const char *pronoun, const char *next) {
    next = ll_ca_lower(e, next);
    if (ll_ca_vowel_start(e, next)) return ll_ca_pronoun(e, pronoun, CA_BEFORE_VOWEL);
    const char *out = ll_ca_pronoun(e, pronoun, CA_BEFORE);
    /* se senten, se cenyeix... */
    if (strcmp(out, "es ") == 0 && (next[0] == 's' || strncmp(next, "ce", 2) == 0 || strncmp(next, "ci", 2) == 0))
        return "se ";
    return out;
}

const char *ll_ca_pronoun_after(ll_ca_env *e, const char *pronoun, const char *previous) {
    size_t n = strlen(previous);
    int vowel = n && strchr("aeiAEI", previous[n - 1]) != NULL;
    return ll_ca_pronoun(e, pronoun, vowel ? CA_AFTER_VOWEL : CA_AFTER);
}

const char *ll_ca_reflexive_pronoun(const char *p) {
    static const char *const forms[][2] = {{"1S", "em"},  {"2S", "et"}, {"3S", "es"},
                                           {"1P", "ens"}, {"2P", "us"}, {"3P", "es"}};
    for (size_t i = 0; i < 6; i++)
        if (strcmp(p, forms[i][0]) == 0) return forms[i][1];
    return "";
}

const char *ll_ca_dative_pronoun(const char *p) {
    static const char *const forms[][2] = {{"1S", "em"},  {"2S", "et"}, {"3S", "li"}, {"3C", "li"},
                                           {"1P", "ens"}, {"2P", "us"}, {"3P", "els"}};
    for (size_t i = 0; i < 7; i++)
        if (strcmp(p, forms[i][0]) == 0) return forms[i][1];
    return "";
}

int ll_ca_is_reflexive(const char *s) {
    static const char *const list[] = {"em", "et", "es", "ens", "us", "vos"};
    for (size_t i = 0; i < 6; i++)
        if (strcmp(s, list[i]) == 0) return 1;
    return 0;
}

const char *ll_ca_add_en(ll_ca_env *e, const char *pronoun, const char *verb, int after) {
    const char *s = ll_ca_pronoun(e, pronoun, CA_NORMALIZED);
    s = ends_with(s, "hi") ? ll_ca_replace(e, s, "hi", "en hi") : CA_CAT(e, s, " en");
    return after ? ll_ca_pronoun_after(e, s, verb) : ll_ca_pronoun_before(e, s, verb);
}

const char *ll_ca_remove_reflexive(ll_ca_env *e, const char *pronoun, const char *verb, int after) {
    /* replaceFirst("(em|et|es|ens|us|vos)", "") */
    static const char *const reflexive[] = {"em", "et", "es", "ens", "us", "vos"};
    const char *s = ll_ca_pronoun(e, pronoun, CA_NORMALIZED);
    for (const char *p = s; *p; p++) {
        size_t k = 0;
        while (k < 6 && strncmp(p, reflexive[k], strlen(reflexive[k])) != 0) k++;
        if (k == 6) continue;
        s = CA_CAT(e, ll_arena_strndup(&e->arena, s, (size_t)(p - s)), p + strlen(reflexive[k]));
        break;
    }
    return after ? CA_CAT(e, verb, ll_ca_pronoun_after(e, s, verb)) : CA_CAT(e, ll_ca_pronoun_before(e, s, verb), verb);
}

static int contains_reflexive(ll_ca_env *e, const char *pronoun) {
    return ll_regex_match(ll_ca_re(e->lang, CA_RE_REFLEXIVE_IN), ll_ca_lower(e, pronoun));
}

const char *ll_ca_add_reflexive(ll_ca_env *e, const char *pronoun, const char *verb, const char *person, int after) {
    if (after) {
        if (contains_reflexive(e, pronoun)) return CA_CAT(e, verb, ll_ca_pronoun_after(e, pronoun, verb));
        if (ends_with(verb, "r") || ends_with(verb, "re")) return CA_CAT(e, verb, ll_ca_pronoun_after(e, "-se", verb));
        return verb;
    }
    const char *normalized = ll_ca_pronoun(e, pronoun, CA_NORMALIZED), *s = normalized;
    int has_reflexive = 0;
    for (const char *p = normalized; *p; p += strspn(p, " ")) {
        size_t n = strcspn(p, " ");
        const char *word = ll_arena_strndup(&e->arena, p, n);
        has_reflexive |= word && ll_ca_is_reflexive(word);
        p += n;
    }
    if (!has_reflexive) s = CA_CAT(e, ll_ca_reflexive_pronoun(person), " ", normalized);
    return CA_CAT(e, ll_ca_pronoun_before(e, s, verb), verb);
}

const char *ll_ca_add_reflexive_en(ll_ca_env *e, const char *pronoun, const char *verb, const char *person, int after) {
    if (after) {
        const char *s = contains_reflexive(e, pronoun) ? CA_CAT(e, pronoun, "'n") : "-se'n";
        return CA_CAT(e, verb, ll_ca_pronoun_after(e, s, verb));
    }
    const char *s = *pronoun ? CA_CAT(e, "es ", ll_ca_pronoun(e, pronoun, CA_NORMALIZED), " en")
                             : CA_CAT(e, ll_ca_reflexive_pronoun(person), " en");
    return CA_CAT(e, ll_ca_pronoun_before(e, s, verb), verb);
}

const char *ll_ca_add_reflexive_imperative(ll_ca_env *e, const char *pronoun, const char *verb, const char *person) {
    if (*pronoun) return "";
    return CA_CAT(e, verb, ll_ca_pronoun_after(e, ll_ca_reflexive_pronoun(person), verb));
}

const char *ll_ca_replace_em_en(ll_ca_env *e, const char *pronoun, const char *verb) {
    const char *s = ll_ca_lower(e, pronoun);
    if (strcmp(s, "em") == 0) return CA_CAT(e, "en ", verb);
    if (strcmp(s, "m'") == 0) return CA_CAT(e, "n'", verb);
    if (strcmp(s, "m'hi") == 0) return CA_CAT(e, "n'hi ", verb);
    return "";
}

/* convertPronounsForIntransitiveVerb() */
const char *ll_ca_intransitive(ll_ca_env *e, const char *s) {
    static const char *const changes[][2] = {{"-se'l", "-se-li"}, {"se'l ", "se li "}, {"l'", "li "},
                                             {"-lo", "-li"},      {"-la", "-li"},      {"la ", "li "},
                                             {"el ", "li "},      {"ho", "hi"}};
    for (size_t i = 0; i < 8; i++) s = ll_ca_replace(e, s, changes[i][0], changes[i][1]);
    return s;
}

static const char *rewrite(ll_ca_env *e, ll_ca_regex_id id, const char *s, const char *to) {
    const ll_regex *re = ll_ca_re(e->lang, id);
    return ll_regex_match(re, s) ? ll_ca_keep(e, ll_regex_replace_first(re, s, to)) : s;
}

const char *ll_ca_fix_apostrophes(ll_ca_env *e, const char *s) {
    if (ll_regex_match(ll_ca_re(e->lang, CA_RE_WRONG_DE), s)) s = ll_ca_replace(e, s, "d'", "de ");
    s = rewrite(e, CA_RE_MISSING_APOSTROPHE, s, "$1$2'$3");
    s = rewrite(e, CA_RE_WRONG_APOSTROPHE, s, "e$1 $2");
    return rewrite(e, CA_RE_WRONG_HYPHEN, s, "$1$2'$3");
}

/* --------------------------------------------------------------- articles */

const char *ll_ca_determiner(ll_ca_env *e, const char *form, const char *gender_number, const char *preposition) {
    static const char *const forms[4][6] = {
        /* MS, FS, MP, FP; MS and FS with an apostrophe */
        {"el ", "la ", "els ", "les ", "l'", "l'"},
        {"al ", "a la ", "als ", "a les ", "a l'", "a l'"},
        {"del ", "de la ", "dels ", "de les ", "de l'", "de l'"},
        {"pel ", "per la ", "pels ", "per les ", "per l'", "per l'"},
    };
    int feminine = gender_number[0] == 'F', plural = gender_number[1] == 'P';
    char p = preposition[0];
    int row = p == 'a' || p == 'A' ? 1 : p == 'd' || p == 'D' ? 2 : p == 'p' || p == 'P' ? 3 : 0;
#define IS(name) ll_regex_match(ll_ca_re(e->lang, CA_RE_##name), form)
    int apostrophe = !plural && !IS(ASPIRATED) &&
                     (feminine ? IS(FEM_APOS) && !IS(FEM_NO_APOS) : IS(MASC_APOS) && !IS(MASC_NO_APOS));
#undef IS
    return forms[row][apostrophe ? 4 + feminine : 2 * plural + feminine];
}

/* ------------------------------------------------------------------ verbs */

const char *ll_ca_verb_from_noun(const char *noun) {
    static const char *const pairs[][2] = {
#include "lang/ca/catalan_noun_verbs.inc"
    };
    char *s = ll_utf8_tolower(noun);
    const char *verb = NULL;
    for (size_t i = 0; s && !verb && i < sizeof(pairs) / sizeof(pairs[0]); i++)
        if (strcmp(s, pairs[i][0]) == 0) verb = pairs[i][1];
    free(s);
    return verb;
}

/* VerbsHelper.isVerbDicendiBefore() */
int ll_ca_is_dicendi_before(ll_ca_env *e, int i) {
    static const char *const verbs[] = {
        "amollar", "afluixar", "entaferrar", "espletar", "soltar", "engaltar", "acceptar", "aclarir",
        "aconsellar", "acusar", "adduir", "admetre", "advertir", "afegir", "afirmar", "agregar", "al·legar",
        "al·ludir", "amenaçar", "amonestar", "ampliar", "anunciar", "apuntar", "argumentar", "assegurar",
        "assentir", "assenyalar", "atorgar", "atribuir", "avançar", "avisar", "barbotejar", "bordar",
        "bramar", "calcular", "callar", "citar", "comentar", "concedir", "concloure", "concretar",
        "confessar", "confiar", "confirmar", "considerar", "contestar", "creure", "cridar", "culpar",
        "decidir", "declamar", "declarar", "decretar", "defensar", "definir", "delimitar", "demanar",
        "descobrir", "descriure", "desitjar", "desmentir", "destacar", "desvelar", "detallar", "determinar",
        "dir", "dogmatitzar", "dubtar", "elogiar", "emfasitzar", "emfatitzar", "engegar", "enumerar",
        "esclafir", "escopir", "escridassar", "esgrimir", "esmentar", "especificar", "establir", "etzibar",
        "exclamar", "exigir", "explicar", "exposar", "expressar", "formular", "garantir", "gemegar",
        "imaginar", "implorar", "imputar", "increpar", "indicar", "informar", "inquirir", "insinuar",
        "insistir", "insultar", "interrogar", "intervenir", "ironitzar", "jurar", "justificar", "lamentar",
        "lladrar", "lloar", "maleir", "manar", "manifestar", "matisar", "mentir", "mostrar", "murmurar",
        "negar", "observar", "oferir", "opinar", "ordenar", "pensar", "plantejar", "pontificar", "pregar",
        "preguntar", "presumir", "preveure", "prometre", "proposar", "protestar", "puntualitzar",
        "quequejar", "ratificar", "reafirmar", "rebutjar", "recalcar", "recitar", "reclamar", "recomanar",
        "reconèixer", "referir", "refermar", "reflexionar", "refusar", "refutar", "relatar", "remarcar",
        "rematar", "remugar", "renegar", "renyar", "repetir", "replicar", "reprendre", "resar", "respondre",
        "retreure", "revelar", "sol·licitar", "somicar", "sospirar", "sospitar", "sostenir", "subratllar",
        "suggerir", "suposar", "xisclar", "xiuxiuejar", "trobar",
    };
    const ll_reading *r;
    for (; i > 0 && i < e->n && (r = ll_ca_reading(&e->tokens[i], "V.*|RG.*|LOC_ADV")) != NULL; i--) {
        const char *lemma = ll_ca_lower(e, r->lemma ? r->lemma : "");
        for (size_t k = 0; k < sizeof(verbs) / sizeof(verbs[0]); k++)
            if (strcmp(lemma, verbs[k]) == 0) return 1;
    }
    return 0;
}

static int in_verb_group(const ll_ca_env *e, int i) {
    return i >= 0 && i < e->n && (ll_ca_has_chunk(&e->tokens[i], "GV") || ll_ca_reading(&e->tokens[i], "_GV_"));
}

static int is_verb(const ll_ca_env *e, int i) {
    return i >= 0 && i < e->n && (ll_ca_has_chunk(&e->tokens[i], "GV") || ll_ca_reading(&e->tokens[i], "V.[^P].*") ||
                                  (ll_ca_reading(&e->tokens[i], "V.P.*") && ll_ca_reading(&e->tokens[i], "_GV_")));
}

static int is_finite(const ll_ca_env *e, int i) {
    return i >= 0 && i < e->n && ll_ca_reading(&e->tokens[i], "V.[IS].*") != NULL;
}

static int is_weak_pronoun(const ll_ca_env *e, int i) { return ll_ca_reading(&e->tokens[i], CA_WEAK_PRONOUN) != NULL; }

void ll_ca_verb_find(ll_ca_env *e, int start, int backward, ll_ca_verb *v) {
    memset(v, 0, sizeof(*v));
    v->first = v->last = v->before = v->after = -1;
    int j = start;
    if (j < 0 || j >= e->n) return;
    /* a single participle */
    if (ll_ca_reading(&e->tokens[j], "V.P.*") && !in_verb_group(e, j)) {
        v->first = v->last = j;
        v->before = v->after = 0;
        return;
    }
    if (backward) {
        while (j > 0 && !is_verb(e, j)) j--;
        int found = j > 0;
        while (j > 0 && is_verb(e, j)) j--;
        if (found) j++;
    } else {
        while (j < e->n && !is_verb(e, j)) j++;
    }
    if (!is_verb(e, j)) return;
    v->first = v->last = j;
    for (int i = j - 1; in_verb_group(e, i) && !is_finite(e, v->first); i--) v->first = i;
    for (int i = j + 1; in_verb_group(e, i) && !(is_finite(e, v->first) && is_finite(e, i)); i++) v->last = i;
    v->after = 0;
    for (int i = v->last + 1; i < e->n && !e->tokens[i].whitespace_before && is_weak_pronoun(e, i); i++) v->after++;
    v->before = 0;
    int attached = 0; /* pronouns without a space before them, which may belong to another verb */
    for (int i = v->first - 1; i > 0 && is_weak_pronoun(e, i); i--) {
        if (e->tokens[i].whitespace_before || i == 1 || ll_ca_has_tag(&e->tokens[i - 1], "_QM")) {
            v->before += attached + 1;
            attached = 0;
        } else {
            attached++;
        }
    }
}

int ll_ca_verb_is_defined(const ll_ca_verb *v) { return v->first >= 0 && v->last >= 0 && v->after >= 0 && v->before >= 0; }

/* Auxiliary verbs have their own tags. */
static const char *form_of(ll_ca_env *e, const char *lemma, const char *tag) {
    if (!lemma || !tag || strlen(tag) < 2) return "";
    if (strcmp(lemma, "haver") == 0) tag = CA_CAT(e, "VA", tag + 2);
    if (strcmp(lemma, "ser") == 0) tag = CA_CAT(e, "VS", tag + 2);
    const char *form = ll_ca_synth(e, lemma, tag, 0);
    return form ? form : "";
}

const char *ll_ca_verb_synth(ll_ca_env *e, const ll_ca_verb *v) {
    const char *out = "";
    if (v->first == v->last) {
        out = form_of(e, v->lemma, v->tag);
    } else {
        for (int i = v->first; i <= v->last; i++) {
            const ll_token *t = &e->tokens[i];
            const ll_reading *r = ll_ca_reading(t, "V.*");
            const char *form = t->text;
            if (i == v->first) form = r ? form_of(e, r->lemma, v->tag) : "";
            else if (i == v->last) form = r ? form_of(e, v->lemma, r->pos) : "";
            out = CA_CAT(e, out, i > v->first && t->whitespace_before ? " " : "", form);
        }
    }
    return ll_ca_adapt(e, out, "");
}

const char *ll_ca_verb_is_tag(ll_ca_env *e, const ll_ca_verb *v) {
    const ll_reading *r = v->first >= 0 ? ll_ca_reading(&e->tokens[v->first], "V.[IS].*") : NULL;
    return r ? r->pos : NULL;
}

const char *ll_ca_verb_person(ll_ca_env *e, const ll_ca_verb *v, const char *pattern) {
    const ll_reading *r = v->first >= 0 ? ll_ca_reading(&e->tokens[v->first], pattern) : NULL;
    const char *out = r && strlen(r->pos) >= 6 ? ll_arena_strndup(&e->arena, r->pos + 4, 2) : NULL;
    return out ? out : "";
}

const char *ll_ca_verb_pronouns_before(ll_ca_env *e, const ll_ca_verb *v) {
    return ll_ca_text(e, v->first - v->before, v->first - 1);
}

const char *ll_ca_verb_pronouns_after(ll_ca_env *e, const ll_ca_verb *v) {
    return ll_ca_text(e, v->last + 1, v->last + v->after);
}

const char *ll_ca_verb_casing(ll_ca_env *e, const ll_ca_verb *v) { return ll_ca_text(e, v->first - v->before, v->first); }

int ll_ca_verb_is_periphrastic(ll_ca_env *e, const ll_ca_verb *v) {
    if (v->first < 1 || v->first + 1 >= e->n) return 0;
    const ll_token *t = &e->tokens[v->first];
    return ll_ca_has_tag(t, "VA") && ll_ca_has_lemma(t, "anar") && ll_ca_reading(t + 1, ".*VMN.*|.*VSN.*|.*VAN.*") != NULL;
}
