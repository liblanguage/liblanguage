#include "lang/ca/catalan.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Port of MorfologikCatalanSpellerRule (org.languagetool.rules.ca). */

static void env_init(ll_ca_env *e, ll_language *lang) {
    memset(e, 0, sizeof(*e));
    e->lang = lang;
    ll_arena_init(&e->arena);
}

static int in_list(const char *s, const char *const *list) {
    for (; *list; list++)
        if (strcmp(s, *list) == 0) return 1;
    return 0;
}

/* The readings of a word, to be freed with ll_readings_free(). */
static ll_token tag(ll_language *lang, const char *word) {
    ll_token t = {0};
    ll_catalan_tag_word(lang, word, &t.readings, &t.n_readings);
    return t;
}

static int has_tag(ll_language *lang, const char *word, const char *pattern) {
    ll_token t = tag(lang, word);
    int found = ll_ca_reading(&t, pattern) != NULL;
    ll_readings_free(t.readings, t.n_readings);
    return found;
}

/* ------------------------------------------------- getAdditionalTopSuggestions */

/* camelCase -> camel Case; NULL if there is only one part or some part is wrong */
static const char *split_camel_case(ll_ca_env *e, const char *word) {
    if (ll_is_all_uppercase(word)) return NULL;
    char *out = (char *)ll_arena_alloc(&e->arena, 2 * strlen(word) + 1), *o = out;
    if (!out) return NULL;
    int previous_upper = 0;
    uint32_t cp;
    for (size_t n; *word && (n = ll_utf8_decode(word, &cp)); word += n) {
        int upper = ll_utf8_is_upper(cp);
        if (upper && !previous_upper && o != out) *o++ = ' ';
        previous_upper = upper;
        memcpy(o, word, n);
        o += n;
    }
    *o = '\0';
    const char *space = strchr(out, ' ');
    if (!space || space == out + ll_utf8_decode(out, &cp)) return NULL;
    for (const char *p = out; *p; p += *p == ' ') {
        size_t n = strcspn(p, " ");
        if (ll_speller_is_misspelled(e->lang->speller, ll_arena_strndup(&e->arena, p, n))) return NULL;
        p += n;
    }
    return out;
}

/* casa23 -> casa 23 */
static const char *split_digits(ll_ca_env *e, const char *word) {
    static const char *const short_words[] = {"en", "de", "del", "al", "dels", "als", "a", "i", "o", "amb", NULL};
    size_t n = strlen(word), end = n;
    while (n > 0 && word[n - 1] >= '0' && word[n - 1] <= '9') n--;
    if (n == 0 || n == end) return NULL;
    const char *first = ll_arena_strndup(&e->arena, word, n);
    if (!has_tag(e->lang, first, ".*")) return NULL;
    if (ll_utf8_len(first) <= 2 && !in_list(ll_ca_lower(e, first), short_words)) return NULL;
    return CA_CAT(e, first, " ", word + n);
}

/* A word that lacks an apostrophe or a hyphen; NULL if it is not the case. */
static const char *split_word(ll_ca_env *e, const char *word, ll_ca_regex_id id, const char *tags, int checked,
                              const char *separator, const char *added) {
    static const char *const exceptions[] = {"fer", "ajust", "gran", NULL};
    const ll_regex *re = ll_ca_re(e->lang, id);
    if (!ll_regex_match(re, word)) return NULL;
    const char *first = ll_ca_keep(e, ll_regex_replace_first(re, word, "$1"));
    const char *second = ll_ca_keep(e, ll_regex_replace_first(re, word, "$2"));
    const char *part = CA_CAT(e, checked == 1 ? first : second, added);
    if (!has_tag(e->lang, part, tags)) return NULL;
    if (has_tag(e->lang, part, "VMIP1S0B") && !in_list(ll_ca_lower(e, part), exceptions)) return NULL;
    return CA_CAT(e, first, added, separator, second);
}

/* anarsen -> anar-se'n, danarsen -> d'anar-se'n */
static const char *split_pronouns(ll_ca_env *e, const char *word) {
    static const char *const endings[] = {
        "losels", "losles", "nosels", "nosles", "vosels", "vosens", "vosles", "lesen", "leshi", "liles", "losel",
        "losen",  "loshi",  "losho",  "losla",  "lsels",  "lsles",  "meles",  "nosel", "nosen", "noshi", "nosho",
        "nosla",  "nosli",  "nsels",  "nsles",  "seles",  "sevos",  "teles",  "usels", "usens", "usles", "vosel",
        "vosem",  "vosen",  "voshi",  "vosho",  "vosla",  "vosli",  "lahi",   "lihi",  "liho",  "lila",  "lils",
        "lsel",   "lsen",   "lshi",   "lsho",   "lsla",   "mela",   "meli",   "mels",  "nsel",  "nsen",  "nshi",
        "nsho",   "nsla",   "nsli",   "sela",   "seli",   "sels",   "sens",   "seus",  "tela",  "teli",  "tels",
        "tens",   "usel",   "usem",   "usen",   "ushi",   "usho",   "usla",   "usli",  "lan",   "len",   "les",
        "lhi",    "lil",    "lin",    "los",    "mel",    "men",    "mhi",    "mho",   "nhi",   "nos",   "sel",
        "sem",    "sen",    "set",    "shi",    "sho",    "tel",    "tem",    "ten",   "thi",   "tho",   "vos",
        "hi",     "ho",     "la",     "li",     "lo",     "ls",     "me",     "ne",    "ns",    "se",    "te",
        "us",     "mi",     "nosi",   "losi",   "si"};
    const char *s = ll_ca_lower(e, word), *pronouns = "";
    size_t n = strlen(s);
    for (size_t i = 0; i < sizeof(endings) / sizeof(endings[0]) && !*pronouns; i++) {
        size_t k = strlen(endings[i]);
        if (n >= k && strcmp(s + n - k, endings[i]) == 0) pronouns = endings[i];
    }
    const char *verb = ll_arena_strndup(&e->arena, s, n - strlen(pronouns));
    if (has_tag(e->lang, verb, "V.[NGM].*")) return CA_CAT(e, verb, ll_ca_pronoun_after(e, pronouns, verb));
    if (ll_utf8_len(verb) < 5 || (*s != 'd' && *s != 'l')) return NULL;
    if (!has_tag(e->lang, verb + 1, "V.N.*")) return NULL;
    return CA_CAT(e, *s == 'd' ? "d'" : "l'", verb + 1, ll_ca_pronoun_after(e, pronouns, verb + 1));
}

static int additional_top_suggestions(ll_language *lang, const char *word, ll_strvec *out) {
    static const struct {
        ll_ca_regex_id re;
        const char *tags;
        int checked; /* group that must have one of the tags */
        const char *separator, *added;
    } splits[] = {
        {CA_RE_SPLIT_VERB, "V.[SI].*", 2, "'", ""},
        {CA_RE_SPLIT_VERB_M, "V.[SI].[123]S.*|V.[SI].[23]P.*", 2, "'", ""},
        {CA_RE_SPLIT_SINGULAR, "V.[NG].*|V.P..S..|N..[SN].*|A...[SN].|PX..S...|DD..S.", 2, "'", ""},
        {CA_RE_SPLIT_PLURAL, "V.P..P..|N..[PN].*|A...[PN].|PX..P...|DD..P.", 2, "'", ""},
        {CA_RE_SPLIT_PRONOUN, "V.[NGM].*", 1, "'", ""},
        {CA_RE_SPLIT_PRONOUN_S, "V.N.*", 1, "'", ""},
        {CA_RE_SPLIT_GERUND, "V.G.*", 1, "-", "t"},
        {CA_RE_SPLIT_HYPHEN, "V.[NGM].*", 1, "-", ""},
    };
    ll_ca_env e;
    env_init(&e, lang);
    const char *s = split_camel_case(&e, word);
    if (!s) s = split_digits(&e, word);
    for (size_t i = 0; !s && i < sizeof(splits) / sizeof(splits[0]); i++)
        s = split_word(&e, word, splits[i].re, splits[i].tags, splits[i].checked, splits[i].separator, splits[i].added);
    if (!s) s = split_pronouns(&e, word);
    if (s && *s) ll_strvec_push(out, s);
    ll_arena_free(&e.arena);
    return 0;
}

/* ------------------------------------------------------------ orderSuggestions */

static const char *const only_wireless[] = {"inalàmbric",   "inalàmbrica",    "inalàmbrics", "inalàmbriques",
                                            "inalàmbricament", "inalàmbricamente", NULL};
static const char *const not_prefixes[] = {
    "pod",  "ultra", "eco",  "tele", "anti", "re",   "des",   "sen",  "sem",   "s",   "avant", "auto", "ex", "extra", "macro", "mega",
    "meta", "micro", "multi", "mono", "mini", "post", "retro", "semi", "super", "trans", "pro", "g", "l",  "m", "e", "pos", "acost", NULL};
static const char *const prepositions[] = {"amb", "en", "sota", "a", "al", "als", "pel", "pels", "dels", "del", "de", "per", NULL};
static const char *const first_words[] = {"amb",  "sota", "no", "en",  "a",   "el",   "els", "al",  "als", "pel", "pels",
                                          "del",  "dels", "de", "per", "un",  "uns",  "una", "unes", "la", "les", "teu",
                                          "meu",  "seu",  "teus", "meus", "seus", NULL};
static const char *const first_pronouns[] = {"em", "et", "es", "se", "ens", "us", "vos", "li", "hi", "ho", "el", "la", "els", "les", NULL};
static const char *const last_letters[] = {"a", "o", "i", NULL};

/* Does it have a word that should not be suggested? */
static int has_ignored_lemma(ll_ca_env *e, const char *s) {
    static const char *const ignored[] = {"enterar", "sentar", "conseguir", "alcançar", "entimar", "pisar", NULL};
    for (;; s++) {
        size_t n = strcspn(s, " '-");
        ll_token t = tag(e->lang, ll_arena_strndup(&e->arena, s, n));
        int ignore = 0, allow = 0;
        for (size_t i = 0; i < t.n_readings; i++) {
            const char *lemma = t.readings[i].lemma;
            if (!lemma) continue;
            ignore |= in_list(lemma, ignored);
            allow |= strcmp(lemma, "enter") == 0 || strcmp(lemma, "sentir") == 0;
        }
        ll_readings_free(t.readings, t.n_readings);
        if (ignore && !allow) return 1;
        s += n;
        if (!*s) return 0;
    }
}

enum { DROP, KEEP, FIRST };

/* What to do with a suggestion of two words. */
static int judge_split(ll_ca_env *e, const char *first, const char *second) {
    size_t n = ll_utf8_len(second);
    first = ll_ca_lower(e, first);
    const char *lower = ll_ca_lower(e, second);
    if (strcmp(lower, "s") == 0 || strcmp(lower, "mi") == 0 || in_list(first, not_prefixes)) return DROP;
    if (n == 1 && !in_list(lower, last_letters)) return DROP;
    if (n < 2) return KEEP;
    int conjugated = has_tag(e->lang, second, "V.[SI].*");
    if (in_list(first, prepositions) && conjugated && !has_tag(e->lang, second, "V.[NG].*|V.P.*|N.*|A.*|PX.*|DD.*"))
        return DROP;
    if (in_list(first, first_words) &&
        !(has_tag(e->lang, second, "V......B") && !has_tag(e->lang, second, "N.*")))
        return FIRST;
    return in_list(first, first_pronouns) && conjugated ? FIRST : KEEP;
}

static int ends_in(const char *s, const char *end) {
    size_t n = strlen(s), k = strlen(end);
    return n >= k && strcmp(s + n - k, end) == 0;
}

static void insert_at(ll_strvec *v, size_t at, const char *s) {
    if (ll_strvec_push(v, s) != 0) return;
    char *added = v->items[v->n - 1];
    memmove(v->items + at + 1, v->items + at, (v->n - 1 - at) * sizeof(*v->items));
    v->items[at] = added;
}

static int order_suggestions(ll_language *lang, ll_strvec *suggestions, const char *word) {
    ll_ca_env e;
    env_init(&e, lang);
    ll_strvec out = {0};
    const char *lower = ll_ca_lower(&e, word), *start = "";
    for (size_t i = 0; i < suggestions->n; i++) {
        const char *s = suggestions->items[i], *s_lower = ll_ca_lower(&e, s);
        if (in_list(s_lower, only_wireless)) {
            static const char *const wireless[] = {"sense fils", "sense fil", "sense cables", "autònom"};
            ll_strvec_free(&out);
            for (size_t k = 0; k < 4; k++) ll_strvec_push(&out, wireless[k]);
            break;
        }
        const char *fixed = ll_ca_replace(&e, s, "' ", "'");
        int ignored = strcmp(s_lower, "como") == 0 || has_ignored_lemma(&e, s);
        if (i == 0) start = ignored ? s : fixed;
        if (ignored) continue;
        const char *space = strchr(s, ' ');
        int what = KEEP;
        if (space && space != s && space[1] && !strchr(space + 1, ' '))
            what = judge_split(&e, ll_arena_strndup(&e.arena, s, (size_t)(space - s)), space + 1);
        if (what == DROP) continue;
        size_t at = 0; /* after those that only differ in diacritics */
        while (at < out.n && ll_ca_same_letters(&e, out.items[at], word)) at++;
        if (what == FIRST || ll_ca_same_letters(&e, s, word)) {
            insert_at(&out, at, fixed);
        } else if (i > 1 && strcmp(ll_ca_replace(&e, ll_ca_replace(&e, s_lower, "'", ""), "-", ""), lower) == 0) {
            if (at == 0) at = 1;
            insert_at(&out, at <= out.n ? at : out.n, fixed);
        } else if (i == 1 && !strchr(start, '-') && (ends_in(start, "'n") || ends_in(start, "'t"))) {
            insert_at(&out, 0, fixed); /* queda'n goes second, but not anar-se'n */
        } else {
            ll_strvec_push(&out, fixed);
        }
    }
    ll_strvec_free(suggestions);
    *suggestions = out;
    ll_arena_free(&e.arena);
    return 0;
}

/* --------------------------------------------------------------- loading */

static const ll_spelling_hooks hooks = {
    .ignore_tagged_words = 1,
    .accept_whole_lines = 1,
    .max_weight_diff = 15,
    .prepare_line = ll_catalan_prepare_line,
    .order_suggestions = order_suggestions,
    .additional_top_suggestions = additional_top_suggestions,
};

int ll_catalan_spelling_init(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    static const char *const plain[] = {"spelling.txt", "spelling_custom.txt", "spelling_global.txt", "multiwords.txt",
                                        "spelling-special.txt"};
    char path[4096];
    if (ll_spelling_init(lang, &hooks, "MORFOLOGIK_RULE_CA_ES", "Possible error ortogràfic",
                         "Possible error ortogràfic.", "Error ortogràfic", err, errsz) != 0)
        return -1;
    lang->spelling->rule.category_name = ll_arena_strdup(&lang->arena, "Errors ortogràfics");
    for (size_t i = 0; i < sizeof(plain) / sizeof(plain[0]); i++) {
        snprintf(path, sizeof(path), "%s/%s", data_dir, plain[i]);
        if (ll_spelling_add_plain_file(lang, path, err, errsz) != 0) return -1;
    }
    snprintf(path, sizeof(path), "%s/hunspell/ignore.txt", data_dir);
    if (ll_spelling_add_ignore_file(lang, path, err, errsz) != 0) return -1;
    snprintf(path, sizeof(path), "%s/hunspell/prohibit.txt", data_dir);
    return ll_spelling_add_prohibit_file(lang, path, err, errsz);
}
