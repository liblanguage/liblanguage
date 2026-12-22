#include "lang/ca/catalan.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* Rule filters that rewrite verb phrases, with their weak pronouns, and noun
 * phrases, with their articles (org.languagetool.rules.ca.*). They return 1 to
 * keep the match. Where LanguageTool would throw an exception, the match is
 * dropped. */

/* ---------------------------------------------------------------- helpers */

static const ll_token *token_at(const ll_ca_env *e, int i) { return i >= 0 && i < e->n ? &e->tokens[i] : NULL; }

static int is_word(const ll_ca_env *e, int i, const char *word) {
    return i > 0 && i < e->n && ll_utf8_equal_fold(e->tokens[i].text, word);
}

static int in_list(const char *s, const char *const *list) {
    for (; *list; list++)
        if (strcmp(s, *list) == 0) return 1;
    return 0;
}

static const char *space_before(const ll_token *t) { return t->whitespace_before ? " " : ""; }

/* Part of a tag; NULL if it is too short. */
static const char *part(ll_ca_env *e, const char *tag, size_t from, size_t to) {
    return tag && strlen(tag) >= to ? ll_arena_strndup(&e->arena, tag + from, to - from) : NULL;
}

static const char *tag_of(const ll_token *t, const char *pattern) {
    const ll_reading *r = t ? ll_ca_reading(t, pattern) : NULL;
    return r ? r->pos : NULL;
}

static int finish(ll_filter_ctx *c, ll_strvec *out, size_t from, size_t to) {
    if (out->n == 0) return 0;
    c->rm->from = from;
    c->rm->to = to;
    ll_filter_set_suggestions(c->rm, out);
    return 1;
}

/* A verb phrase that ends inside of the match. */
static int find_verb(ll_filter_ctx *c, ll_ca_env *e, int start, ll_ca_verb *v) {
    ll_ca_verb_find(e, start, 0, v);
    return ll_ca_verb_is_defined(v) && e->tokens[v->last].end <= c->rm->to;
}

static int is_finite(const ll_ca_env *e, const ll_ca_verb *v) {
    return ll_ca_reading(&e->tokens[v->first], "V.[IS].*") != NULL;
}

static const char *pronouns_of(ll_ca_env *e, const ll_ca_verb *v) {
    return v->before > 0 ? ll_ca_verb_pronouns_before(e, v) : ll_ca_verb_pronouns_after(e, v);
}

/* ---------------------------------------------- AdjustVerbSuggestionsFilter */

static const char *strip_end(ll_ca_env *e, const char *s, const char *end, int *found) {
    size_t n = strlen(s), k = strlen(end);
    *found = n >= k && strcmp(s + n - k, end) == 0;
    return *found ? ll_arena_strndup(&e->arena, s, n - k) : s;
}

static int is_plural_or_singular(ll_ca_env *e, const char *text) { /* 'S' or 'P', from the first word */
    ll_sentence_vec sv = {0};
    ll_engine none;
    char err[64];
    int number = 'P';
    memset(&none, 0, sizeof(none));
    if (ll_analyze_text_internal(&none, e->lang, text, &sv, err, sizeof(err)) == 0 && sv.n && sv.items[0].n_tokens > 1 &&
        ll_ca_reading(&sv.items[0].tokens[1], ".*S.*"))
        number = 'S';
    ll_sentence_vec_free(&sv);
    return number;
}

/* The tag to inflect a verb like the one at t, in another number or person if they are not 0. */
static const char *target_tag(ll_ca_env *e, const ll_token *t, int number, int person) {
    const char *tags[64];
    size_t n = 0;
    for (size_t i = 0; i < t->n_readings && n < 64; i++) {
        const char *pos = t->readings[i].pos;
        if (!pos || pos[0] != 'V') continue;
        char *tag = ll_arena_strdup(&e->arena, pos);
        if (!tag || strlen(tag) < 6) continue;
        if (number && tag[2] != 'P' && (tag[5] == 'S' || tag[5] == 'P')) tag[5] = (char)number;
        if (person && tag[2] != 'P' && tag[4] >= '1' && tag[4] <= '3') tag[4] = (char)person;
        tags[n++] = tag;
    }
    return n ? tags[e->lang->synth.pick_tag(tags, n)] : "";
}

static const char *adjusted_verb(ll_ca_env *e, ll_ca_verb *v, const char *action, const char *lemma, int number,
                                 int person) {
    const char *tag = target_tag(e, &e->tokens[v->first], number, person), *verb = "";
    if (*tag) {
        v->lemma = lemma;
        v->tag = tag;
        verb = ll_ca_verb_synth(e, v);
    }
    int finite = is_finite(e, v), after = v->after > 0 || !finite;
    const char *pronouns = ll_ca_lower(e, pronouns_of(e, v));
#define IS(name) (strcmp(action, name) == 0)
#define AROUND(p) (after ? CA_CAT(e, verb, ll_ca_pronoun_after(e, p, verb)) : CA_CAT(e, ll_ca_pronoun_before(e, p, verb), verb))
    if (IS("addPronounDative")) {
        const char *p = ll_ca_dative_pronoun(ll_ca_verb_person(e, v, "V.[SIM].*"));
        return AROUND(p);
    }
    const char *who = part(e, tag, 4, 6);
    if (!who) return NULL;
    if (IS("addPronounEn")) {
        const char *p = ll_ca_add_en(e, pronouns, verb, !finite);
        return !*p ? "" : finite ? CA_CAT(e, p, verb) : CA_CAT(e, verb, p);
    }
    if (IS("removePronounReflexive")) return ll_ca_remove_reflexive(e, pronouns, verb, after);
    if (IS("addPronounReflexiveEn")) return ll_ca_add_reflexive_en(e, pronouns, verb, who, after);
    if (IS("replaceEmEn")) return ll_ca_replace_em_en(e, pronouns, verb);
    if (IS("addPronounReflexive")) return ll_ca_add_reflexive(e, pronouns, verb, who, after);
    if (IS("addPronounReflexiveHi")) return ll_ca_add_reflexive(e, "", CA_CAT(e, "hi ", verb), who, after);
    if (IS("addPronounReflexiveLes"))
        return ll_ca_add_reflexive(e, CA_CAT(e, ll_ca_pronoun(e, pronouns, CA_NORMALIZED), " les"), verb, who, after);
    if (IS("addPronounReflexiveHo")) {
        const char *p = ll_ca_reflexive_pronoun(who), *normalized = ll_ca_pronoun(e, pronouns, CA_NORMALIZED);
        if (!*p) p = ll_ca_is_reflexive(normalized) ? normalized : "es";
        p = CA_CAT(e, p, " ho");
        return AROUND(p);
    }
    if (IS("addPronounHi")) return CA_CAT(e, "hi ", verb);
    if (IS("addPronounReflexiveImperative")) return ll_ca_add_reflexive_imperative(e, pronouns, verb, who);
    if (IS("None")) return AROUND(pronouns);
    return "";
#undef AROUND
#undef IS
}

LL_CA_FILTER(ll_ca_adjust_verb) {
    static const struct {
        const char *end, *action;
    } endings[] = {{"-se'n", "addPronounReflexiveEn"},    {"-se", "addPronounReflexive"},
                   {"'s", "addPronounReflexive"},         {"-hi", "addPronounHi"},
                   {"-s'ho", "addPronounReflexiveHo"},    {"-se-les", "addPronounReflexiveLes"},
                   {"-s'hi", "addPronounReflexiveHi"}};
    const char *actions = ll_filter_ctx_arg(c, "actions"), *from_next = ll_filter_ctx_arg(c, "numberFromNextWords");
    const char *force_number = ll_filter_ctx_arg(c, "forceNumber");
    const char *first_action =
        actions ? ll_arena_strndup(&e->arena, actions, strcspn(actions, ",")) : "removePronounReflexive";
    ll_ca_verb v;
    if (!find_verb(c, e, ll_ca_first_token(c), &v)) return 0;
    ll_strvec found = {0};
    for (size_t i = 0; i < c->rm->n_suggestions; i++) {
        const char *s = ll_ca_lower(e, c->rm->suggestions[i]), *action = first_action, *after = "";
        int intransitive, third, number = 0, person = 0, matched;
        s = strip_end(e, s, " [intr]", &intransitive);
        s = strip_end(e, s, " [3s]", &third);
        if (third) number = 'S', person = '3';
        if (strncmp(s, "[datiu] ", 8) == 0) {
            s += 8;
            action = "addPronounDative";
        }
        const char *space = strchr(s, ' ');
        const char *lemma = space ? ll_arena_strndup(&e->arena, s, (size_t)(space - s)) : s;
        if (space) {
            after = space + 1;
            if (from_next && strcasecmp(from_next, "true") == 0) number = is_plural_or_singular(e, after);
        }
        if (strstr(lemma, "haver-hi")) number = 'S';
        if (force_number && *force_number) number = force_number[0];
        for (size_t k = 0; k < sizeof(endings) / sizeof(endings[0]); k++) {
            lemma = strip_end(e, lemma, endings[k].end, &matched);
            if (!matched) continue;
            action = endings[k].action;
            break;
        }
        s = adjusted_verb(e, &v, action, lemma, number, person);
        if (!s) {
            ll_strvec_free(&found);
            return 0;
        }
        if (!*s) continue;
        if (intransitive) s = ll_ca_intransitive(e, s);
        s = ll_ca_fix_apostrophes(e, s);
        if (*after) s = CA_CAT(e, s, " ", after);
        while (*s == ' ') s++;
        ll_strvec_push(&found, ll_ca_preserve_case(e, s, ll_ca_verb_casing(e, &v)));
    }
    /* "d'" or "l'" before the verb may have to change too */
    int start = v.first - v.before;
    const char *prefix = "";
    int changes = 0;
    for (size_t i = 0; i < found.n; i++)
        changes |= ll_ca_vowel_start(e, ll_ca_text(e, v.first, v.last)) != ll_ca_vowel_start(e, found.items[i]);
    if (v.before == 0 && start > 1 && changes &&
        in_list(ll_ca_lower(e, e->tokens[start - 1].text), (const char *const[]){"de", "d'", "l", "l'", "el", NULL})) {
        int contracted = start > 2 && in_list(ll_ca_lower(e, e->tokens[start - 2].text),
                                              (const char *const[]){"a", "de", "per", "pe", NULL});
        const char *space = space_before(&e->tokens[start]);
        prefix = CA_CAT(e, ll_ca_lower(e, ll_ca_text(e, start - 1 - contracted, start - 1)), space);
        start -= 1 + contracted;
    }
    size_t end = e->tokens[v.last + v.after].end;
    const char *original = ll_ca_slice(e, c, e->tokens[start].start, c->rm->to);
    ll_strvec out = {0};
    for (size_t i = 0; i < found.n; i++)
        ll_strvec_push(&out, ll_ca_adapt(e, CA_CAT(e, prefix, found.items[i]), original));
    ll_strvec_free(&found);
    return finish(c, &out, e->tokens[start].start, end > c->rm->to ? end : c->rm->to);
}

/* ----------------------------------------------------- AdjustPronounsFilter */

static const char *without_hi(ll_ca_env *e, const char *pronouns) { return ll_ca_replace(e, pronouns, "hi", ""); }

static const char *adjusted_pronouns(ll_ca_env *e, const char *action, const ll_ca_verb *v, const char **pronouns,
                                     const char *verb, const char *verb2, int replaces_hi) {
    int finite = is_finite(e, v);
    const char *who = ll_ca_verb_person(e, v, "V.[SIM].*"), *p = *pronouns;
#define IS(name) (strcmp(action, name) == 0)
    if (IS("removePronounEn")) {
        p = ll_ca_replace(e, ll_ca_replace(e, ll_ca_replace(e, p, "en", ""), "n'", ""), "'n", "");
        return CA_CAT(e, ll_ca_pronoun_before(e, p, verb), verb);
    }
    if (IS("addPronounEn")) {
        p = ll_ca_add_en(e, p, verb, !finite);
        return !*p ? "" : finite ? CA_CAT(e, p, verb) : CA_CAT(e, verb, p);
    }
    if (IS("removePronounReflexive")) return ll_ca_remove_reflexive(e, p, verb, 0);
    if (IS("replaceEmEn")) return ll_ca_replace_em_en(e, p, verb);
    if (IS("replaceHiEn"))
        return CA_CAT(e, ll_ca_add_en(e, ll_ca_pronoun(e, without_hi(e, p), CA_NORMALIZED), verb, 0), verb);
    if (IS("addPronounReflexive")) return ll_ca_add_reflexive(e, p, verb, who, !finite);
    if (IS("addPronounReflexiveHi")) return ll_ca_add_reflexive(e, p, CA_CAT(e, "hi ", verb), who, 0);
    if (IS("addPronounReflexiveImperative"))
        return ll_ca_add_reflexive_imperative(e, p, verb, ll_ca_verb_person(e, v, "V.M.*"));
    if (IS("changeOnlyLemma")) {
        if (replaces_hi) p = without_hi(e, p);
        *pronouns = ll_ca_pronoun_before(e, p, verb2);
        return CA_CAT(e, *pronouns, verb2);
    }
    return "";
#undef IS
}

LL_CA_FILTER(ll_ca_adjust_pronouns) {
    const char *actions = ll_filter_ctx_arg(c, "actions"), *lemma = ll_filter_ctx_arg(c, "newLemma");
    const char *only_lemma = ll_filter_ctx_arg(c, "newOnlyLemma");
    ll_ca_verb v;
    ll_ca_verb_find(e, ll_ca_first_token(c), 0, &v);
    if (!actions || !ll_ca_verb_is_defined(&v)) return 0;
    v.tag = tag_of(&e->tokens[v.first], "V.*");
    const char *verb = ll_ca_text(e, v.first, v.last);
    if (lemma) {
        v.lemma = lemma;
        verb = ll_ca_verb_synth(e, &v);
    }
    const char *verb2 = verb;
    if (only_lemma) {
        v.lemma = only_lemma;
        verb2 = ll_ca_verb_synth(e, &v);
    }
    const char *pronouns = pronouns_of(e, &v);
    int start = v.first - v.before, end = v.last + v.after;
    const char *whole = ll_ca_text(e, start, end);
    ll_strvec out = {0};
    for (const char *p = actions; *p; p += strspn(p, ",")) {
        size_t n = strcspn(p, ",");
        const char *action = ll_arena_strndup(&e->arena, p, n);
        p += n;
        const char *s = adjusted_pronouns(e, action, &v, &pronouns, verb, verb2, strstr(actions, "replaceHiEn") != NULL);
        if (*s && !ll_utf8_equal_fold(s, whole)) ll_strvec_push(&out, ll_ca_preserve_case(e, s, ll_ca_verb_casing(e, &v)));
    }
    return finish(c, &out, e->tokens[start].start, e->tokens[end].end);
}

/* ---------------------------------------- vaig a fer -> faré, faig */

LL_CA_FILTER(ll_ca_anar_a) {
    ll_ca_verb v;
    if (!find_verb(c, e, ll_ca_first_token(c), &v)) return 0;
    const ll_token *main_verb = token_at(e, v.first + 2);
    const char *tag = part(e, tag_of(&e->tokens[v.first], "V.IP.*"), 4, 8);
    const ll_reading *r = main_verb ? ll_ca_reading(main_verb, "V.N.*") : NULL;
    if (!tag || !r || !r->lemma || v.first + 2 + v.after >= e->n) return 0;
    ll_strvec forms = {0}, out = {0};
    ll_synth_forms(&e->lang->synth, r->lemma, CA_CAT(e, "V[MS]IF", tag), 1, &forms);
    ll_synth_forms(&e->lang->synth, r->lemma, CA_CAT(e, "V[MS]IP", tag), 1, &forms);
    if (forms.n)
        for (size_t i = 0; i < c->rm->n_suggestions; i++)
            ll_strvec_push(&out, ll_ca_adapt(e, c->rm->suggestions[i], ""));
    const char *after = ll_ca_verb_pronouns_after(e, &v), *before = ll_ca_verb_pronouns_before(e, &v);
    const char *pronouns = *after ? after : before;
    for (size_t i = 0; i < forms.n; i++) {
        const char *s = CA_CAT(e, *pronouns ? ll_ca_pronoun_before(e, pronouns, forms.items[i]) : "", forms.items[i]);
        ll_strvec_push(&out, ll_ca_adapt(e, ll_ca_preserve_case(e, s, e->tokens[v.first - v.before].text), ""));
    }
    ll_strvec_free(&forms);
    return finish(c, &out, e->tokens[v.first - v.before].start, e->tokens[v.first + 2 + v.after].end);
}

/* ------------------------------ em dona temps -> hi ha temps, tinc temps */

LL_CA_FILTER(ll_ca_donar_temps) {
    int start = ll_ca_first_token(c), first = start + 1, main_verb = first;
    if (first >= e->n) return 0;
    const char *pronoun = tag_of(&e->tokens[start], "P.*");
    while (main_verb < e->n && !ll_ca_has_lemma(&e->tokens[main_verb], "donar")) main_verb++;
    const char *person = part(e, pronoun, 2, 3), *number = part(e, pronoun, 4, 5);
    if (main_verb + 1 >= e->n || !person || !number) return 0;
    const char *tag = tag_of(&e->tokens[main_verb], "V.*"), *model = e->tokens[start].text;
    const char *haver = part(e, tag, 2, 8), *mood = part(e, tag, 0, 4), *rest = part(e, tag, 6, 8);
    if (!haver) return 0;
    ll_strvec out = {0};

    const char *form = ll_ca_synth(e, "haver", CA_CAT(e, "VA", haver), 0);
    if (form) {
        const char *s = "hi";
        for (int i = first; i < main_verb; i++)
            s = CA_CAT(e, s, i == first ? " " : space_before(&e->tokens[i]), e->tokens[i].text);
        s = ll_ca_replace(e, CA_CAT(e, s, " ", form, " temps"), "de haver", "d'haver");
        ll_strvec_push(&out, ll_ca_preserve_case(e, s, model));
    }
    const char *s = NULL;
    if (first == main_verb) {
        form = ll_ca_synth(e, "tenir", CA_CAT(e, mood, person, number, rest), 0);
        if (form) s = CA_CAT(e, form, " temps");
    } else {
        const ll_token *t = &e->tokens[first], *t2 = &e->tokens[main_verb];
        const char *aux = t->n_readings ? t->readings[0].pos : NULL;
        const char *aux_mood = part(e, aux, 0, 4), *aux_rest = part(e, aux, 6, 8);
        form = aux_rest ? ll_ca_synth(e, t->readings[0].lemma, CA_CAT(e, aux_mood, person, number, aux_rest), 0) : NULL;
        const char *tenir = t2->n_readings && t2->readings[0].pos ? ll_ca_synth(e, "tenir", t2->readings[0].pos, 0) : NULL;
        if (form && tenir) {
            for (int i = first + 1; i < main_verb; i++)
                form = CA_CAT(e, form, space_before(&e->tokens[i]), e->tokens[i].text);
            s = CA_CAT(e, form, " ", tenir, " temps");
        }
    }
    if (s) ll_strvec_push(&out, ll_ca_preserve_case(e, s, model));
    return finish(c, &out, e->tokens[start].start, e->tokens[main_verb + 1].end);
}

/* ------------------- se'm dona bé -> hi tinc traça, ho faig bé, me'n surto */

static const char *adverbs_between(ll_ca_env *e, int from, int to, int with_noun) {
    const char *s = "";
    for (int i = from; i < to; i++) s = CA_CAT(e, s, space_before(&e->tokens[i]), e->tokens[i].text);
    if (with_noun && ll_utf8_equal_fold(s, " molt")) return " molta";
    if (with_noun && ll_utf8_equal_fold(s, " gens")) return " gens de";
    if (with_noun && ll_utf8_equal_fold(s, " tan")) return " tanta";
    return s;
}

/* Replaces the first word found, in any case; an empty word changes nothing. */
static const char *replace_word(ll_ca_env *e, const char *s, const char *word, const char *to) {
    const char *lower = ll_ca_lower(e, s), *hit = *word ? strstr(lower, ll_ca_lower(e, word)) : NULL;
    if (!hit || strlen(lower) != strlen(s)) return s;
    size_t at = (size_t)(hit - lower);
    return CA_CAT(e, ll_arena_strndup(&e->arena, s, at), to, s + at + strlen(word));
}

static const char *synth_verb(ll_ca_env *e, ll_ca_verb *v, const char *lemma, const char *tag) {
    v->lemma = lemma;
    v->tag = tag;
    return ll_ca_verb_synth(e, v);
}

LL_CA_FILTER(ll_ca_donarseli_be) {
    static const char *const last_adverbs[] = {"bé", "malament", "mal", "millor", "pitjor", "fatal", NULL};
    static const char *const personal[] = {"mi", "tu", "ell", "ella", "nosaltres", "vosaltres", "ells", "elles", NULL};
    static const char *const not_before_que[] = {"ja", "ara", "per", "de", "a", "en", NULL};
    ll_ca_verb v;
    if (!find_verb(c, e, ll_ca_first_token(c), &v)) return 0;
    int start = v.first - v.before, before = v.before > 0;
    /* with three pronouns, the third one is probably "hi" */
    int at = v.after == 2 ? v.last + 2 : v.before >= 2 ? v.first - (v.before - 1) : 0;
    const ll_token *pronoun = at >= 1 ? &e->tokens[at] : NULL;
    const char *pronoun_tag = pronoun ? tag_of(pronoun, CA_WEAK_PRONOUN) : NULL;
    if (!pronoun_tag) return 0;
    int first_adverb = v.last + v.after + 1, last_adverb = first_adverb;
    while (last_adverb < e->n && !in_list(ll_ca_lower(e, e->tokens[last_adverb].text), last_adverbs)) last_adverb++;
    if (last_adverb >= e->n) return 0;
    const char *adverb = e->tokens[last_adverb].text;
    if (ll_utf8_equal_fold(adverb, "mal") || ll_utf8_equal_fold(adverb, "fatal")) adverb = "malament";
    const ll_token *next = token_at(e, last_adverb + 1);
    const char *next_tag = tag_of(next, "V.N.*|D.*|PD.*");

    /* the words before: que a mi mai no se'm dona malament */
    int left = 0;
    int is_no = is_word(e, start - 1, "no") || is_word(e, start - 1, "mai");
    int bad = ll_utf8_equal_fold(adverb, "malament") || ll_utf8_equal_fold(adverb, "pitjor");
    int not_bad = is_no && bad;
    bad = bad && !not_bad;
    if (is_no) left += 1 + is_word(e, start - 2, "mai");
    const char *a_mi = "";
    if (is_word(e, start - left - 2, "a") && in_list(ll_ca_lower(e, e->tokens[start - left - 1].text), personal)) {
        a_mi = CA_CAT(e, e->tokens[start - left - 2].text, " ", e->tokens[start - left - 1].text, " ");
        left += 2;
    }
    int previous = start - left - 1;
    int que = is_word(e, previous, "que") && !ll_ca_is_dicendi_before(e, previous - 1);
    int que_accent = is_word(e, previous, "què");
    if (previous - 1 > 0 && in_list(ll_ca_lower(e, e->tokens[previous - 1].text), not_before_que)) que = que_accent = 0;
    int who = is_word(e, previous, "qui"), to_whom = who && is_word(e, previous - 1, "a");
    if (que && previous - 1 > 0) {
        const ll_token *t = &e->tokens[previous - 1];
        if (ll_ca_has_tag(t, "DA") || ll_ca_has_lemma(t, "alumne") || ll_ca_has_lemma(t, "persona") ||
            ll_ca_has_lemma(t, "estudiant") || ll_ca_has_lemma(t, "professor")) {
            who = 1;
            que = 0; /* "que" is not underlined */
        }
    }
    left += que + que_accent;
    const char *left_text = "";
    for (int i = start - left; i < start; i++) left_text = CA_CAT(e, left_text, e->tokens[i].text, " ");

    const char *tag = tag_of(&e->tokens[v.first], "V.*");
    const char *mood = part(e, tag, 0, 4), *rest = part(e, tag, 6, 8);
    const char *person = part(e, pronoun_tag, 2, 3), *number = part(e, pronoun_tag, 4, 5);
    if (!rest || !number) return 0;
    const char *new_tag = CA_CAT(e, mood, person, number, rest);
    const char *model = e->tokens[start - left].text;
    int adds_pronoun = strncmp(ll_ca_lower(e, left_text), "qu", 2) != 0 && !next_tag;
    int right = 0;
    const char *right_text = "";
    if (next_tag && (ll_utf8_equal_fold(next->text, "el") || ll_utf8_equal_fold(next->text, "els"))) {
        right = 1;
        right_text = CA_CAT(e, " ", ll_ca_lower(e, next->text));
    }
    ll_strvec out = {0};

    /* tinc traça (per a) */
    const char *left_en = replace_word(e, replace_word(e, left_text, "què ", "en què "), "que ", "en què ");
    left_en = replace_word(e, left_en, a_mi, "");
    if (not_bad) left_en = replace_word(e, replace_word(e, left_en, "no ", ""), "mai ", "");
    const char *no = bad ? "no " : "";
    const char *s = CA_CAT(e, left_en, no, adds_pronoun ? "hi " : "", synth_verb(e, &v, "tenir", new_tag));
    if (!not_bad && !bad) s = CA_CAT(e, s, adverbs_between(e, first_adverb, last_adverb, 1));
    s = CA_CAT(e, s, " traça", !next_tag ? "" : right ? CA_CAT(e, " per a", *right_text ? right_text + 2 : "") : " per a");
    if (!who) ll_strvec_push(&out, ll_ca_preserve_case(e, s, model));

    /* ho faig bé */
    const char *adverbs = CA_CAT(e, adverbs_between(e, first_adverb, last_adverb, 0), " ", adverb, right_text);
    s = CA_CAT(e, replace_word(e, left_text, a_mi, ""), adds_pronoun && !who ? "ho " : "",
               synth_verb(e, &v, "fer", new_tag), adverbs);
    if (!to_whom) ll_strvec_push(&out, ll_ca_preserve_case(e, s, model));

    /* me'n surto (en) */
    const char *own = pronoun->text;
    if (ll_utf8_equal_fold(own, "'ls") || ll_utf8_equal_fold(own, before ? "li" : "-li")) own = "es";
    own = CA_CAT(e, ll_ca_pronoun(e, own, CA_NORMALIZED), " en");
    const char *verb = synth_verb(e, &v, "sortir", new_tag), *old_verb = e->tokens[v.first].text;
    s = CA_CAT(e, left_en, no, before ? ll_ca_pronoun_before(e, own, old_verb) : "", verb,
               before ? "" : ll_ca_pronoun_after(e, own, old_verb), !next_tag ? "" : next_tag[0] == 'V' ? " a" : " en",
               right_text);
    if (!who) ll_strvec_push(&out, ll_ca_preserve_case(e, s, model));

    /* em van bé, em surten bé / m'ixen bé */
    const char *const lemmas[] = {"anar", ll_catalan_variant(e->lang)->is_valencian ? "eixir" : "sortir"};
    for (size_t i = 0; i < 2; i++) {
        verb = synth_verb(e, &v, lemmas[i], tag);
        s = CA_CAT(e, left_text, before ? ll_ca_pronoun_before(e, pronoun->text, verb) : "", verb,
                   before ? "" : ll_ca_pronoun_after(e, pronoun->text, verb), adverbs);
        ll_strvec_push(&out, ll_ca_preserve_case(e, s, model));
    }
    return finish(c, &out, e->tokens[start - left].start, e->tokens[last_adverb + right].end);
}

/* --------------------------- en no poder -> com que no podia, perquè no podia */

LL_CA_FILTER(ll_ca_en_no_infinitiu) {
    ll_ca_verb infinitive, next, previous;
    if (!find_verb(c, e, ll_ca_first_token(c), &infinitive)) return 0;
    ll_ca_verb_find(e, infinitive.last + infinitive.after + 1, 0, &next);
    ll_ca_verb_find(e, infinitive.first - 1, 1, &previous);
    const char *previous_tag = ll_ca_verb_is_tag(e, &previous), *tag = ll_ca_verb_is_tag(e, &next);
    const ll_ca_verb *model = &next;
    if (!tag) {
        tag = previous_tag;
        model = &previous;
    }
    const char *time = part(e, tag, 2, 4), *person = part(e, tag, 4, 6);
    int start = infinitive.first - 2, end = infinitive.last + infinitive.after;
    if (!person || start < 1) return 0;
    if (ll_utf8_equal_fold(e->tokens[start].text, "l")) start--;
    int present = (strcmp(time, "IP") == 0 || strcmp(time, "IF") == 0) && !ll_ca_verb_is_periphrastic(e, model);
    const char *mood = present ? "VMIP" : "VMII";
    const ll_reading *r = ll_ca_reading(&e->tokens[infinitive.last], "V.*");
    const char *pronouns = ll_ca_verb_pronouns_after(e, &infinitive);
    const char *original = ll_ca_slice(e, c, e->tokens[start].start, e->tokens[end].end);
    ll_strvec out = {0};
    for (int third = strcmp(person, "3S") != 0; third >= 0; third--) {
        const char *verb = synth_verb(e, &infinitive, r ? r->lemma : NULL,
                                      third ? CA_CAT(e, mood, "3S", tag + 6) : CA_CAT(e, mood, tag + 4));
        const char *s = CA_CAT(e, previous_tag ? "perquè no " : "com que no ",
                               *pronouns ? ll_ca_pronoun_before(e, pronouns, verb) : "", verb);
        s = ll_ca_preserve_case(e, s, original);
        if (!ll_strvec_contains(&out, s)) ll_strvec_push(&out, s);
    }
    return finish(c, &out, e->tokens[start].start, e->tokens[end].end);
}

/* ------------------------------- se m'ha oblidat -> m'he oblidat */

static size_t advance(const char *text, size_t pos, int characters) {
    uint32_t cp;
    while (characters-- > 0 && text[pos]) pos += ll_utf8_decode(text + pos, &cp);
    return pos;
}

LL_CA_FILTER(ll_ca_oblidarse) {
    /* with a consonant, with a vowel; the same with "en" */
    static const char *const pronouns[][5] = {{"1S", "em ", "m'", "me'n ", "me n'"},
                                              {"2S", "et ", "t'", "te'n ", "te n'"},
                                              {"3S", "es ", "s'", "se'n ", "se n'"},
                                              {"1P", "ens ", "ens ", "ens en ", "ens n'"},
                                              {"2P", "us ", "us ", "us en ", "us n'"},
                                              {"3P", "es ", "s'", "se'n ", "se n'"}};
    int start = ll_ca_first_token(c), main_verb = start + 2;
    if (main_verb >= e->n) return 0;
    const ll_token *tokens = e->tokens;
    const char *pronoun = tag_of(&tokens[start + 1], "P.*"), *model = tokens[start].text;
    while (main_verb < e->n && !ll_ca_has_lemma(&tokens[main_verb], "oblidar") &&
           !ll_ca_has_lemma(&tokens[main_verb], "descuidar") && !ll_ca_has_lemma(&tokens[main_verb], "passar"))
        main_verb++;
    const ll_reading *r = ll_ca_reading(&tokens[start + 2], "V.*");
    if (main_verb >= e->n || !r || !r->lemma) return 0;
    const char *person = part(e, pronoun, 2, 3), *number = part(e, pronoun, 4, 5);
    const char *mood = part(e, r->pos, 0, 4), *rest = part(e, r->pos, 6, 8);
    if (!number || !rest) return 0;
    const char *who = CA_CAT(e, person, number);
    const char *verb = ll_ca_synth(e, strcmp(r->lemma, "passar") == 0 ? "descuidar" : r->lemma, CA_CAT(e, mood, who, rest), 0);
    if (!verb) return 0;
    for (int i = start + 3; i <= main_verb; i++) {
        const char *s = ll_ca_replace(e, tokens[i].text, "passar", "descuidar");
        s = ll_ca_replace(e, ll_ca_replace(e, s, "passat", "descuidat"), "passant", "descuidant");
        verb = CA_CAT(e, verb, space_before(&tokens[i]), s);
    }
    const char *after = "";
    if (main_verb + 1 < e->n) {
        const ll_token *t = &tokens[main_verb + 1];
        if (ll_ca_reading(t, "D.*|V.N.*|P[DI].*|NC.*") ||
            in_list(ll_ca_lower(e, t->text), (const char *const[]){"com", "de", "d'", "que", NULL}))
            after = t->text;
    }
    const char *s = NULL;
    int vowel = ll_ca_vowel_start(e, verb);
    for (size_t i = 0; i < 6; i++)
        if (strcmp(who, pronouns[i][0]) == 0) s = CA_CAT(e, pronouns[i][1 + vowel + (*after ? 0 : 2)], verb);
    if (!s) return 0;
    int extra = 0; /* characters after the verb that the suggestion replaces */
    if (ll_utf8_equal_fold(after, "el") || ll_utf8_equal_fold(after, "els")) {
        s = CA_CAT(e, s, " d", ll_ca_lower(e, after));
        extra = (int)strlen(after) + 1;
    } else if (*after && !ll_utf8_equal_fold(after, "de") && !ll_utf8_equal_fold(after, "d'") &&
               !ll_utf8_equal_fold(after, "que")) {
        extra = ll_ca_vowel_start(e, after);
        s = CA_CAT(e, s, extra ? " d'" : " de");
    }
    ll_strvec out = {0};
    ll_strvec_push(&out, ll_ca_preserve_case(e, s, model));
    for (size_t i = 0; i < c->rm->n_suggestions; i++)
        ll_strvec_push(&out, ll_ca_adapt(e, CA_CAT(e, c->rm->suggestions[i], extra == 1 ? " " : ""), model));
    char *message = ll_str_replace_all(c->rm->message, "passar", "descuidar");
    if (message) {
        free(c->rm->message);
        c->rm->message = message;
    }
    return finish(c, &out, tokens[start].start, advance(c->text, tokens[main_verb].end, extra));
}

/* ------------------------------------- porto fent -> he fet, faig */

LL_CA_FILTER(ll_ca_portar_gerundi) {
    int start = ll_ca_first_token(c);
    if (start + 1 >= e->n) return 0;
    const char *lemma = ll_filter_ctx_arg(c, "newLemma");
    const char *tag = tag_of(&e->tokens[start], "V.[IS].*");
    const ll_reading *gerund = ll_ca_reading(&e->tokens[start + 1], "V.G.*");
    if (!tag || !gerund) return 0;
    if (!lemma || !*lemma) lemma = gerund->lemma;
    ll_strvec auxiliary = {0}, participle = {0}, present = {0}, found = {0}, out = {0};
    const ll_synth_dict *synth = &e->lang->synth;
    ll_synth_forms(synth, "haver", CA_CAT(e, "VA", tag + 2), 1, &auxiliary);
    ll_synth_forms(synth, lemma, "V.P..SM.", 1, &participle);
    ll_synth_forms(synth, lemma, CA_CAT(e, "V.", tag + 2), 1, &present);
    for (size_t i = 0; i < auxiliary.n; i++)
        for (size_t k = 0; k < participle.n; k++)
            ll_strvec_push(&found, CA_CAT(e, auxiliary.items[i], " ", participle.items[k]));
    if (present.n) ll_strvec_push(&found, present.items[0]);
    ll_ca_verb v;
    ll_ca_verb_find(e, start, 0, &v);
    int first = start, last = start + 1;
    const char *pronouns = "";
    if (v.after > 0) {
        pronouns = ll_ca_verb_pronouns_after(e, &v);
        last += v.after;
    } else if (v.before > 0) {
        pronouns = ll_ca_verb_pronouns_before(e, &v);
        first -= v.before;
    }
    int valid = present.n && first > 0 && last < e->n;
    for (size_t i = 0; valid && i < found.n; i++) {
        const char *s = CA_CAT(e, *pronouns ? ll_ca_pronoun_before(e, pronouns, found.items[i]) : "", found.items[i]);
        ll_strvec_push(&out, ll_ca_preserve_case(e, s, e->tokens[first].text));
    }
    ll_strvec_free(&auxiliary);
    ll_strvec_free(&participle);
    ll_strvec_free(&present);
    ll_strvec_free(&found);
    return valid && finish(c, &out, e->tokens[first].start, e->tokens[last].end);
}

/* ------------------------ porto dos anys fent -> fa dos anys que faig */

LL_CA_FILTER(ll_ca_portar_temps) {
    static const char *const places[] = {"així", "a", "en", "ací", "aquí", "ahí", "allí", "allà", "de", NULL};
    int start = ll_ca_first_token(c), last = start + 1;
    const char *tag = start < e->n ? tag_of(&e->tokens[start], "V.*") : NULL;
    const char *mood = part(e, tag, 0, 4), *region = part(e, tag, 7, 8);
    const char *s = region ? ll_ca_synth(e, "fer", CA_CAT(e, mood, "[30][S0].", region), 1) : NULL;
    if (!s) return 0;
    const char *tense = CA_CAT(e, "V.I", part(e, tag, 3, 8));
    for (; last < e->n && ll_ca_has_chunk(&e->tokens[last], "PTime"); last++)
        s = CA_CAT(e, s, space_before(&e->tokens[last]), e->tokens[last].text);
    if (last + 1 >= e->n) return 0;
    const ll_token *t = &e->tokens[last];
    int end = last, main_verb = -1;
    const char *link = " que ";
    if (strcmp(t->text, "que") == 0) {
        s = CA_CAT(e, s, " que");
    } else if (ll_ca_has_tag(t, "VMG") || ll_ca_has_tag(t, "VSG")) {
        main_verb = last;
    } else if (strcmp(t->text, "sense") == 0 && (ll_ca_has_tag(t + 1, "VSN") || ll_ca_has_tag(t + 1, "VMN"))) {
        main_verb = last + 1;
        link = " que no ";
    } else if (in_list(t->text, places) || ll_ca_has_tag(t, "AQ") || ll_ca_has_tag(t, "VMP")) {
        const char *form = ll_ca_synth(e, "estar", tense, 0);
        if (!form) return 0;
        s = CA_CAT(e, s, link, form);
        end--;
    } else {
        return 0;
    }
    if (main_verb >= 0) {
        ll_ca_verb v;
        ll_ca_verb_find(e, main_verb, 0, &v);
        const ll_reading *r = ll_ca_reading(&e->tokens[main_verb], main_verb == last ? "V.G.*" : "V.N.*");
        const char *form = r && ll_ca_verb_is_defined(&v) ? ll_ca_synth(e, r->lemma, tense, main_verb == last) : NULL;
        if (!form) return 0;
        const char *pronouns = ll_ca_verb_pronouns_after(e, &v);
        s = CA_CAT(e, s, link, *pronouns ? ll_ca_pronoun_before(e, pronouns, form) : "", form);
        end = main_verb + v.after;
    }
    if (end >= e->n) return 0;
    ll_strvec out = {0};
    ll_strvec_push(&out, ll_ca_preserve_case(e, s, e->tokens[start].text));
    return finish(c, &out, e->tokens[start].start, e->tokens[end].end);
}

/* ------------------------------------------ PossessiusRedundantsFilter */

/* Is there a weak pronoun of that person among those next to position i? */
static int has_pronoun_of(ll_ca_env *e, int i, int step, char person, char number, int *any) {
    for (; i > 0 && i < e->n && (ll_ca_has_tag(&e->tokens[i], "PP") || ll_ca_has_tag(&e->tokens[i], "P0")); i += step) {
        const char *tag = tag_of(&e->tokens[i], "P.*");
        *any = 1;
        if (strlen(tag) > 4 && tag[2] == person && (number == 'C' || tag[4] == number)) return 1;
    }
    return 0;
}

LL_CA_FILTER(ll_ca_possessius) {
    int start = c->m->first_match, owner = start, any = 0;
    while (owner < e->n && !ll_ca_reading(&e->tokens[owner], ".*PX.*")) owner++;
    const char *tag = owner < e->n ? tag_of(&e->tokens[owner], "PX.*") : NULL;
    if (!tag || strlen(tag) < 7 || owner < 1 || owner + 1 >= e->n) return 0;
    char person = tag[2], number = tag[6];
    int verb = start - 1;
    while (verb > 0 && ll_ca_has_chunk(&e->tokens[verb], "GV")) verb--;
    verb++;
    int found = has_pronoun_of(e, verb - 1, -1, person, number, &any) ||
                has_pronoun_of(e, start + 1, 1, person, number, &any);
    const ll_token *article = &e->tokens[owner - 1], *noun = &e->tokens[owner + 1], *v = &e->tokens[verb];
    const char *l_noun = NULL;
    if (ll_ca_reading(article, ".*DA0MS0.*|.*DA0FS0.*") && ll_ca_vowel_start(e, noun->text))
        l_noun = CA_CAT(e, "l'", noun->text);
    ll_strvec out = {0};
    if (found) {
        ll_strvec_push(&out, l_noun ? l_noun : "");
        const ll_token *t = &e->tokens[owner];
        return finish(c, &out, l_noun ? article->start : t->start, l_noun ? noun->end : t->end);
    }
    if (any) return 0;
    const char who[] = {person, number, 0}, *dative = ll_ca_dative_pronoun(who), *s;
    if (ll_ca_reading(v, ".*VMN.*|.*VMG.*"))
        s = CA_CAT(e, v->text, ll_ca_pronoun_after(e, dative, v->text));
    else
        s = CA_CAT(e, ll_ca_preserve_case(e, ll_ca_pronoun_before(e, dative, v->text), v->text), ll_ca_lower(e, v->text));
    for (int i = verb + 1; i <= owner - 2; i++)
        s = CA_CAT(e, s, space_before(&e->tokens[i]), ll_ca_lower(e, e->tokens[i].text));
    if (l_noun) s = CA_CAT(e, s, " ", l_noun);
    else s = CA_CAT(e, s, space_before(article), article->text, space_before(noun), noun->text);
    ll_strvec_push(&out, s);
    return finish(c, &out, v->start, noun->end);
}

/* -------------------------------------- ConvertToGenderAndNumberFilter */

#define SPLIT_TAG "N....*|A.....*|V.P.....*|D.....*|PX....*"
#define SPLIT_TAG_NO_NOUN "A.....*|V.P.....*|D.....*|PX....*"
#define SPLIT_TAG_ADJECTIVE "A.....*|V.P.....*|PX....*"

typedef struct {
    const char *word, *lemma, *tag;
} form;

static size_t split_at(const char *tag) { return tag[0] == 'N' ? 2 : tag[0] == 'V' ? 5 : 3; }
static char gender_of(const char *tag) { return tag[split_at(tag) + (tag[0] == 'V')]; }
static char number_of(const char *tag) { return tag[split_at(tag) + (tag[0] != 'V')]; }

static const char *inflect(ll_ca_env *e, const form *f, char gender, char number) {
    const char *space = strchr(f->word, ' ');
    size_t at = split_at(f->tag);
    int verb = f->tag[0] == 'V';
    char pattern[64];
    snprintf(pattern, sizeof(pattern), "%.*s[%c%s][%cN]%.32s", (int)at, f->tag, verb ? number : gender,
             strncmp(f->tag, "DA", 2) == 0 ? "" : "C", verb ? gender : number, f->tag + at + 2);
    const char *s = ll_ca_synth(e, f->lemma, pattern, 1);
    return !s ? "" : space && space[1] ? CA_CAT(e, s, space) : s;
}

static const char *inflect_reading(ll_ca_env *e, const ll_token *t, const ll_reading *r, char gender, char number) {
    form f = {t->text, r->lemma, r->pos};
    return r->lemma ? inflect(e, &f, gender, number) : "";
}

/* The letters of wanted, starting with first if it is one of them. */
static const char *first_letter(ll_ca_env *e, const char *wanted, char first) {
    const char *hit = strchr(wanted, first), one[] = {first, 0};
    return hit ? CA_CAT(e, one, ll_ca_replace(e, wanted, one, "")) : wanted;
}

typedef struct {
    int start, end; /* tokens of the phrase */
    int failed;     /* a word cannot be inflected */
} phrase;

static int is_verb_group(const ll_token *t) {
    return ll_ca_reading(t, "_perfet|_GV_") || ll_ca_has_chunk(t, "GV");
}

static int is_ignored_form(ll_ca_env *e, const ll_token *t) {
    const char *s = ll_ca_lower(e, t->text);
    return strcmp(s, "mes") == 0 || strcmp(s, "las") == 0;
}

static const char *words_before(ll_ca_env *e, int noun, const char *s, char gender, char number, phrase *ph,
                                const char **preposition, const char **total, int *with_article) {
    const char *pending = "";
    int demonstrative = 0;
    for (int i = noun - 1; i >= 1; i--) {
        const ll_token *t = &e->tokens[i];
        const ll_reading *r = ll_ca_reading(t, SPLIT_TAG_NO_NOUN);
        if ((!ll_ca_has_tag(t, "D") && is_verb_group(t)) || is_ignored_form(e, t)) r = NULL;
        if (r && r->lemma) {
            if (strncmp(r->pos, "DA", 2) == 0) {
                s = CA_CAT(e, pending, s);
                pending = "";
                *with_article = 1;
                ph->start = i;
            } else if (!*with_article && !demonstrative) {
                const char *word = inflect_reading(e, t, r, gender, number);
                if (!*word) ph->failed = 1;
                if (strcmp(word, "bo") == 0) word = "bon";
                s = CA_CAT(e, word, space_before(t + 1), pending, s);
                pending = "";
                ph->start = i;
                demonstrative = strncmp(r->pos, "DD", 2) == 0;
                if (r->pos[0] == 'D' && r->pos[1] != 'N' && !demonstrative && !ll_utf8_equal_fold(r->lemma, "quant")) break;
            } else {
                /* tota l'estona, tota aquella estona */
                const char *word = strcmp(r->lemma, "tot") == 0 ? inflect_reading(e, t, r, gender, number) : "";
                if (*word) {
                    *total = CA_CAT(e, word, " ");
                    ph->start = i;
                }
                break;
            }
        } else if (ll_ca_reading(t, "SPS00|LOC_PREP")) {
            const char *p = ll_ca_lower(e, t->text);
            if (strcmp(p, "pe") == 0) p = "per";
            if (strcmp(p, "d'") == 0) p = "de";
            if (*with_article && in_list(p, (const char *const[]){"a", "de", "per", NULL})) {
                *preposition = p;
                ph->start = i;
            }
            break;
        } else if (ll_ca_reading(t, "_PUNCT_CONT|CC")) {
            if (noun - i == 1 || (is_word(e, i, "i") && is_word(e, i - 1, "tot"))) break;
            pending = CA_CAT(e, t->text, " ", pending);
        } else if (ll_ca_has_tag(t, "RG") && (i <= 1 || ll_ca_reading(t - 1, SPLIT_TAG)) &&
                   (i >= e->n - 1 || ll_ca_reading(t + 1, SPLIT_TAG))) {
            pending = CA_CAT(e, t->text, " ", pending);
        } else {
            break;
        }
    }
    return s;
}

static const char *words_after(ll_ca_env *e, int noun, const char *s, char gender, char number, phrase *ph) {
    const char *pending = "";
    int conjunction = 0;
    for (int i = noun + 1; i < e->n; i++) {
        const ll_token *t = &e->tokens[i];
        if (is_ignored_form(e, t)) break;
        const ll_reading *r = ll_ca_reading(t, SPLIT_TAG_ADJECTIVE);
        if (conjunction && ll_ca_has_tag(t, "NC")) r = NULL;
        if (r) {
            const char *word = inflect_reading(e, t, r, gender, number);
            if (!*word) ph->failed = 1;
            s = CA_CAT(e, s, pending, " ", word);
            pending = "";
            ph->end = i;
        } else if (ll_ca_has_tag(t, "RG")) {
            pending = CA_CAT(e, pending, " ", t->text);
        } else if (ll_ca_reading(t, "CC")) {
            conjunction = 1;
            pending = CA_CAT(e, pending, " ", t->text);
        } else if (ll_ca_reading(t, "_PUNCT_CONT")) {
            pending = CA_CAT(e, pending, t->text);
        } else {
            break;
        }
    }
    return s;
}

/* The nouns to inflect, from the suggestions of the rule. 0 = use them unchanged. */
static size_t nouns_to_inflect(ll_filter_ctx *c, ll_ca_env *e, const ll_reading *original, const char *gender,
                               const char *number, form *out, size_t max) {
    size_t n = 0;
    for (size_t i = 0; i < c->rm->n_suggestions && n < max; i++) {
        const char *s = c->rm->suggestions[i], *space = strchr(s, ' ');
        const char *word = space ? ll_arena_strndup(&e->arena, s, (size_t)(space - s)) : s;
        ll_reading *readings = NULL;
        size_t n_readings = 0;
        ll_catalan_tag_word(e->lang, word, &readings, &n_readings);
        ll_token t = {.readings = readings, .n_readings = n_readings};
        const ll_reading *r = ll_ca_reading(&t, SPLIT_TAG);
        int usable = r && r->lemma && strncmp(r->pos, "NP", 2) != 0;
        if (usable) {
            char g[2] = {*gender ? *gender : gender_of(r->pos), 0};
            char k[2] = {*number                                        ? *number
                         : original && ll_ca_tag_is(SPLIT_TAG, original->pos) ? number_of(original->pos)
                                                                              : number_of(r->pos), 0};
            size_t at = split_at(r->pos);
            const char *full_gender = *gender ? gender : g, *full_number = *number ? number : k;
            int verb = r->pos[0] == 'V';
            out[n].lemma = ll_arena_strdup(&e->arena, r->lemma);
            out[n].tag = CA_CAT(e, ll_arena_strndup(&e->arena, r->pos, at), verb ? full_number : full_gender,
                                verb ? full_gender : full_number, r->pos + at + 2);
            out[n].word = CA_CAT(e, r->lemma, space && space[1] ? space : "");
            n++;
        }
        ll_readings_free(readings, n_readings);
        if (!usable) return 0;
    }
    return n;
}

LL_CA_FILTER(ll_ca_gender_and_number) {
    int noun = ll_ca_first_token(c);
    const char *gender = ll_filter_ctx_arg(c, "gender"), *number = ll_filter_ctx_arg(c, "number");
    const char *select = ll_filter_ctx_arg(c, "lemmaSelect"), *new_lemma = ll_filter_ctx_arg(c, "newLemma");
    const char *keep = ll_filter_ctx_arg(c, "keepOriginal");
    int keep_original = keep && strcasecmp(keep, "true") == 0;
    if (!select || noun >= e->n) return 0;
    if (!gender) gender = "";
    if (!number) number = "";
    const ll_token *tokens = e->tokens;
    const ll_reading *original = NULL;
    for (size_t i = 0; i < tokens[noun].n_readings && !original; i++)
        if (tokens[noun].readings[i].pos && ll_filter_full_match(select, tokens[noun].readings[i].pos))
            original = &tokens[noun].readings[i];
    form nouns[32];
    size_t n_nouns = 1;
    ll_strvec out = {0};
    phrase ph = {noun, noun, 0};
    if (original) nouns[0] = (form){tokens[noun].text, original->lemma, original->pos};
    if (original && new_lemma && *new_lemma) {
        nouns[0].lemma = new_lemma;
    } else if (c->rm->n_suggestions) {
        n_nouns = nouns_to_inflect(c, e, original, gender, number, nouns, 32);
        for (size_t i = 0; n_nouns == 0 && i < c->rm->n_suggestions; i++) ll_strvec_push(&out, c->rm->suggestions[i]);
    } else if (!original) {
        return 0;
    }
    for (size_t i = 0; i < n_nouns; i++) {
        const form *f = &nouns[i];
        if (!f->lemma || !ll_ca_tag_is(SPLIT_TAG, f->tag)) {
            ll_strvec_free(&out);
            return 0;
        }
        const char own_gender[] = {gender_of(f->tag), 0}, own_number[] = {number_of(f->tag), 0};
        const char *genders = *gender ? gender : own_gender, *numbers = *number ? number : own_number;
        /* a noun of common gender takes it from the words around it */
        for (int k = noun - 1; k <= noun + 1; k += 2) {
            const char *tag = strcmp(genders, "C") == 0 && k > 0 && k < e->n ? tag_of(&tokens[k], SPLIT_TAG) : NULL;
            if (tag && (gender_of(tag) == 'F' || gender_of(tag) == 'M')) genders = gender_of(tag) == 'F' ? "F" : "M";
        }
        genders = first_letter(e, genders, own_gender[0]);
        numbers = first_letter(e, numbers, own_number[0]);
        ph.start = ph.end = noun;
        for (const char *g = genders; *g; g++)
            for (const char *k = numbers; *k; k++) {
                const char *s = keep_original ? f->word : inflect(e, f, *g, *k);
                const char *preposition = "", *total = "";
                int with_article = 0;
                ph.failed = !*s;
                s = words_before(e, noun, s, *g, *k, &ph, &preposition, &total, &with_article);
                s = words_after(e, noun, s, *g, *k, &ph);
                const char who[] = {*g, *k, 0};
                if (with_article) s = CA_CAT(e, ll_ca_determiner(e, s, who, preposition), s);
                s = ll_ca_preserve_case(e, CA_CAT(e, total, s), tokens[ph.start].text);
                if (ph.start == noun && ph.end == noun && strcmp(tokens[noun].text, s) == 0) continue;
                if (!ph.failed) ll_strvec_push(&out, s);
            }
    }
    size_t from = tokens[ph.start].start, to = tokens[ph.end].end;
    if (ll_strvec_contains(&out, ll_ca_slice(e, c, from, to))) {
        ll_strvec_free(&out);
        return 0;
    }
    return finish(c, &out, from, to);
}

/* -------------- SynthesizeWithDAFilter and SynthesizeWithAnyDeterminerFilter */

typedef struct {
    form *items;
    size_t n, cap;
} form_list;

static void insert_form(form_list *l, size_t at, form f) {
    if (l->n == l->cap) {
        size_t cap = l->cap ? 2 * l->cap : 16;
        form *items = (form *)realloc(l->items, cap * sizeof(*items));
        if (!items) return;
        l->items = items;
        l->cap = cap;
    }
    memmove(l->items + at + 1, l->items + at, (l->n - at) * sizeof(f));
    l->items[at] = f;
    l->n++;
}

/* The forms of the word at t whose tags match select: first the original one,
 * then those that agree with the determiner ("MS"...). */
static form_list agreeing_forms(ll_filter_ctx *c, ll_ca_env *e, const ll_token *t, const char *agreement, int same_form) {
    form_list l = {0};
    const char *select = ll_filter_ctx_arg(c, "lemmaSelect"), *all = ll_filter_ctx_arg(c, "synthAllForms");
    int all_forms = all && strcasecmp(all, "true") == 0;
    ll_regex_pool pool = {0};
    ll_regex *re = NULL;
    char err[64];
    if (!select || ll_regex_compile(&pool, select, 0, 1, &re, err, sizeof(err)) != 0) return l;
    const ll_reading *original = NULL;
    for (size_t i = 0; i < t->n_readings && !original; i++)
        if (t->readings[i].pos && ll_regex_match(re, t->readings[i].pos)) original = &t->readings[i];
    if (original && original->lemma) insert_form(&l, 0, (form){t->text, original->lemma, original->pos});
    const char reversed[] = {*agreement ? agreement[1] : 0, agreement[0], 0};
    const ll_synth_dict *synth = &e->lang->synth;
    for (size_t i = 0; l.n && i < synth->n_tags; i++) {
        const char *tag = synth->tags[i];
        if (!ll_regex_match(re, tag)) continue;
        ll_strvec forms = {0};
        ll_synth_forms(synth, original->lemma, tag, 0, &forms);
        for (size_t k = 0; k < forms.n; k++) {
            if (!all_forms && !ll_utf8_equal_fold(forms.items[k], t->text)) continue;
            int known = 0;
            for (size_t j = 0; j < l.n && !known; j++)
                known = strcmp(l.items[j].tag, tag) == 0 && (!same_form || strcmp(l.items[j].word, forms.items[k]) == 0);
            if (known) continue;
            int agrees = strstr(tag, agreement) || strstr(tag, reversed);
            insert_form(&l, agrees ? 1 : l.n, (form){ll_arena_strdup(&e->arena, forms.items[k]), original->lemma, tag});
        }
        ll_strvec_free(&forms);
    }
    ll_regex_pool_free(&pool);
    return l;
}

static const struct {
    const char *name, *tags;
} agreements[] = {{"MS", "N.[MC][SN].*|A..[MC][SN].*|V.P.*SM."},
                  {"FS", "N.[FC][SN].*|A..[FC][SN].*|V.P.*SF."},
                  {"MP", "N.[MC][PN].*|A..[MC][PN].*|V.P.*PM."},
                  {"FP", "N.[FC][PN].*|A..[FC][PN].*|V.P.*PF."}};

static void push_new(ll_strvec *v, const char *s) {
    if (!ll_strvec_contains(v, s)) ll_strvec_push(v, s);
}

static int position(const ll_filter_ctx *c, const char *arg) { /* getPosition(), as an index of c->tokens */
    int n = c->m->last_match - c->m->first_match + 1, i = 0;
    if (!arg) return -1;
    if (strncmp(arg, "marker", 6) == 0) {
        const ll_token *t = c->tokens + c->m->first_match;
        while (i < n && (t[i].start < c->rm->from || t[i].sent_start)) i++;
        i += 1 + atoi(arg + 6);
    } else {
        i = atoi(arg);
    }
    return i < 1 || i > n ? -1 : c->m->first_match + i - 1;
}

static int starts_sentence(const ll_filter_ctx *c) { /* isMatchAtSentenceStart() */
    int i = c->rm->from <= c->tokens[0].sent_text_start ? 0 : ll_ca_first_token(c);
    uint32_t cp;
    for (; i > 0 && i < c->n_tokens; i--) {
        const char *s = c->tokens[i].text;
        size_t n = ll_utf8_decode(s, &cp);
        if (!n || s[n] || !ll_utf8_is_punctuation(cp)) break;
    }
    return i == 0;
}

LL_CA_FILTER(ll_ca_with_article) {
    const char *from = ll_filter_ctx_arg(c, "prepositionFrom");
    int at = position(c, ll_filter_ctx_arg(c, "lemmaFrom"));
    if (at < 0) return 0;
    const char *preposition = from ? from : "", *agreement = "";
    if (*preposition && strspn(from, "0123456789") == strlen(from)) {
        int p = position(c, from);
        if (p < 0) return 0;
        preposition = e->tokens[p].text;
    }
    if (at - 1 > c->m->first_match) {
        const char *tag = tag_of(&e->tokens[at - 1], "D.*");
        if (tag && !(agreement = part(e, tag, 3, 5))) return 0;
    }
    form_list l = agreeing_forms(c, e, &e->tokens[at], agreement, 1);
    if (l.n == 0) return 0;
    int start = starts_sentence(c);
    ll_strvec found = {0}, out = {0};
    for (size_t i = 0; i < l.n; i++)
        for (size_t k = 0; k < 4; k++) {
            if (!ll_ca_tag_is(agreements[k].tags, l.items[i].tag)) continue;
            const char *s = CA_CAT(e, ll_ca_determiner(e, l.items[i].word, agreements[k].name, preposition),
                                   ll_ca_preserve_case(e, l.items[i].word, e->tokens[at].text));
            push_new(&found, start ? ll_ca_upper_first(e, s) : s);
        }
    free(l.items);
    for (size_t i = 0; i < c->rm->n_suggestions; i++) ll_strvec_push(&out, c->rm->suggestions[i]);
    for (size_t i = 0; i < found.n; i++) ll_strvec_push(&out, found.items[i]);
    ll_strvec_free(&found);
    ll_filter_set_suggestions(c->rm, &out);
    return 1;
}

LL_CA_FILTER(ll_ca_with_any_determiner) {
    int at = ll_ca_first_token(c);
    if (at >= e->n) at = e->n - 1;
    const char *agreement = "", *type = "", *preposition = "", *between = "";
    const ll_reading *determiner = NULL;
    int first = at;
    for (int i = at - 1, more = 1; i > 0 && more; i--) {
        const ll_token *t = &e->tokens[i];
        more = 0;
        if (!determiner && (determiner = ll_ca_reading(t, "D.*"))) {
            agreement = part(e, determiner->pos, 3, 5);
            type = part(e, determiner->pos, 0, 2);
            if (!agreement) return 0;
            more = strcmp(type, "DA") == 0;
            first = i;
        }
        if (ll_ca_reading(t, "_QM_OPEN")) {
            between = t->text;
            more = 1;
        }
        if (in_list(t->text, (const char *const[]){"a", "de", "per", "pe", NULL})) {
            preposition = t->text;
            first = i;
        }
    }
    const char *word = e->tokens[at].text, *model = e->tokens[first].text;
    form_list l = agreeing_forms(c, e, &e->tokens[at], agreement, 0);
    ll_strvec out = {0};
    for (size_t i = 0; i < l.n; i++)
        for (size_t k = 0; k < 4; k++) {
            const char *name = agreements[k].name;
            if (!ll_ca_tag_is(agreements[k].tags, l.items[i].tag)) continue;
            const char *noun = CA_CAT(e, between, ll_ca_preserve_case(e, l.items[i].word, word));
            ll_strvec forms = {0};
            int article = !*type || strcmp(type, "DA") == 0;
            if (article) {
                ll_strvec_push(&forms, ll_ca_determiner(e, l.items[i].word, name, preposition));
            } else {
                char pattern[16];
                snprintf(pattern, sizeof(pattern), "%s.[C%c]%c.", type, name[0], name[1]);
                if (determiner->lemma) ll_synth_forms(&e->lang->synth, determiner->lemma, pattern, 1, &forms);
            }
            for (size_t j = 0; j < forms.n; j++) {
                const char *s = CA_CAT(e, ll_ca_preserve_case(e, forms.items[j], model), article ? "" : " ", noun);
                push_new(&out, first == 1 ? ll_ca_upper_first(e, s) : s);
            }
            ll_strvec_free(&forms);
        }
    int keep = l.n > 0;
    free(l.items);
    c->rm->from = e->tokens[first].start;
    ll_filter_set_suggestions(c->rm, &out);
    return keep;
}

/* ------------------------------------ PostponedAdjectiveConcordanceFilter */

#define ADJECTIVE "AQ.*|V.P.*|PX.*|.*LOC_ADJ.*"
#define ADVERB "R.|.*LOC_ADV.*"
#define DETERMINER "D[NDA0IP].*"
#define NOUN_OR_DETERMINER "N.*|D[NDA0I].*"
#define N_LEVELS 4

typedef struct {
    int adverb, conjunction, punctuation;
} seen;

static int is(const ll_token *t, const char *pattern) { /* matchPostagRegexp() */
    for (size_t i = 0; i < t->n_readings; i++)
        if (ll_ca_tag_is(pattern, t->readings[i].pos && *t->readings[i].pos ? t->readings[i].pos : "UNKNOWN")) return 1;
    return 0;
}

static int is_level_preposition(const char *s) {
    return in_list(s, (const char *const[]){"de", "d'", "en", "sobre", "a", "entre", "per", "pe", "amb", "sense", "contra",
                                            "com", "envers", NULL});
}

static int is_coordination(const char *s) { return in_list(s, (const char *const[]){"i", "o", "ni", NULL}); }

static int keeps_counting(const ll_token *t, const seen *s) {
    if (is_level_preposition(t->text) || strcmp(t->text, ".") == 0) return 1;
    if ((s->adverb && s->conjunction) || (s->adverb && s->punctuation) || (s->conjunction && s->punctuation) ||
        (s->punctuation && is(t, "_PUNCT")))
        return 0;
    if (!is(t, "A.*|N.*|D[NAIDP].*|SPS.*|.*LOC_ADV.*|V.P.*|_PUNCT.*|.*LOC_ADJ.*|PX.*|PI0.S000|UNKNOWN|RG_anteposat") &&
        strcmp(t->text, ",") != 0 && !is_coordination(t->text))
        return 0;
    return strcmp(t->text, ";") != 0 && strcmp(t->text, ":") != 0 && (!is(t, "_GV_") || is(t, "_GN_.*"));
}

static void look_at(const ll_token *t, seen *s) {
    s->conjunction |= is(t, "C.|.*LOC_CONJ.*");
    if (strcmp(t->text, "com") == 0) return;
    if (is(t, "N.*") || is(t, ADJECTIVE)) {
        memset(s, 0, sizeof(*s));
        return;
    }
    s->adverb |= is(t, ADVERB);
    s->punctuation |= is(t, "_PUNCT") || strcmp(t->text, ",") == 0;
}

/* dos o més */
static int skip_or_more(const ll_ca_env *e, int i) {
    return is_coordination(e->tokens[i].text) && i - 1 > 0 && i + 1 < e->n && is(&e->tokens[i - 1], DETERMINER) &&
           strcmp(e->tokens[i + 1].text, "més") == 0;
}

typedef struct {
    int nouns, ms, fs, mp, mn, fp, cs, cp;         /* nouns */
    int det_ms, det_fs, det_mp, det_fp;            /* determiners */
} counts;

typedef struct {
    counts at[N_LEVELS];
    int levels;
    int ms, fs, mp, fp; /* the adjective could be */
} context;

static void count_words(const ll_ca_env *e, int adjective, context *x) {
    seen s = {0};
    int previous_noun = 0;
    for (int i = adjective - 1; i > 0 && x->levels < N_LEVELS && keeps_counting(&e->tokens[i], &s); i--) {
        const ll_token *t = &e->tokens[i];
        counts *n = &x->at[x->levels];
        if (!previous_noun) {
            if (is(t, "N.*") || (i - 1 > 0 && is(t, ADJECTIVE) && is(t - 1, DETERMINER))) {
                if (is(t, "_GN_MS")) n->ms++, x->ms = 1;
                if (is(t, "_GN_FS")) n->fs++, x->fs = 1;
                if (is(t, "_GN_MP")) n->mp++, x->mp = 1;
                if (is(t, "_GN_FP")) n->fp++, x->fp = 1;
            }
            if (!is(t, "_GN_.*")) {
                if (is(t, "N.MS.*")) n->ms++, x->ms = 1;
                else if (is(t, "N.FS.*")) n->fs++, x->fs = 1;
                else if (is(t, "N.MP.*")) n->mp++, x->mp = 1;
                else if (is(t, "N.MN.*")) n->mn++, x->ms = x->mp = 1;
                else if (is(t, "N.FP.*")) n->fp++, x->fp = 1;
                else if (is(t, "N.CS.*")) n->cs++, x->ms = x->fs = 1;
                else if (is(t, "N.CP.*")) n->cp++, x->fp = x->mp = 1;
            }
        }
        previous_noun = is(t, "N.*"); /* two nouns in a row count once */
        n->nouns += previous_noun;
        if (is(t, "D[NDA0IP]0CS0")) {
            if (is(t + 1, "N.MS.*")) n->det_ms++, x->ms = 1;
            if (is(t + 1, "N.FS.*")) n->det_fs++, x->fs = 1;
        }
        if (!is(t, ADVERB) && !(ll_ca_has_lemma(t, "tot") && ll_ca_has_lemma(t + 1, "el"))) {
            if (is(t, "D[NDA0IP]0MS0")) n->det_ms++, x->ms = 1;
            if (is(t, "D[NDA0IP]0FS0")) n->det_fs++, x->fs = 1;
            if (is(t, "D[NDA0IP]0MP0")) n->det_mp++, x->mp = 1;
            if (is(t, "D[NDA0IP]0FP0")) n->det_fp++, x->fp = 1;
        }
        if (i - 1 > 0 && is_level_preposition(t->text) && !is(t, "C.|.*LOC_CONJ.*") &&
            !is_coordination(t[-1].text) && !is(t + 1, ADVERB))
            x->levels++;
        i -= skip_or_more(e, i);
        look_at(&e->tokens[i], &s);
    }
    if (++x->levels > N_LEVELS) x->levels = N_LEVELS;
}

#define ADJECTIVE_MS "A..[MC][SN].*|V.P..SM|V.P..SM.|PX.MS.*"
#define ADJECTIVE_FS "A..[FC][SN].*|V.P..SF|V.P..SF.|PX.FS.*"
#define ADJECTIVE_MP "A..[MC][PN].*|V.P..PM|V.P..PM.|PX.MP.*"
#define ADJECTIVE_FP "A..[FC][PN].*|V.P..PF|V.P..PF.|PX.FP.*"
#define ADJECTIVE_S "A...[SN].*|V.P..S.|V.P..S..|PX..S.*"
#define ADJECTIVE_P "A...[PN].*|V.P..P.|V.P..P..|PX..P.*"

static const struct {
    const char *when, *noun, *adjective, *group;
} kinds[] = {
    {"A..C[SN].*", "N.[FMC][SN].*|A..[FMC][SN].*|D[NDA0I]0[FM]S0", ADJECTIVE_S, "_GN_[MF]S"},
    {"A..C[PN].*", "N.[FMC][PN].*|A..[FMC][PN].*|D[NDA0I]0[FM]P0", ADJECTIVE_P, "_GN_[MF]P"},
    {ADJECTIVE_MS, "N.[MC][SN].*|" ADJECTIVE_MS "|D[NDA0I]0MS0|PI0MS000", ADJECTIVE_MS, "_GN_MS"},
    {ADJECTIVE_FS, "N.[FC][SN].*|" ADJECTIVE_FS "|D[NDA0I]0FS0|PI0FS000", ADJECTIVE_FS, "_GN_FS"},
    {ADJECTIVE_MP, "N.[MC][PN].*|" ADJECTIVE_MP "|D[NDA0I]0MP0", ADJECTIVE_MP, "_GN_MP"},
    {ADJECTIVE_FP, "N.[FC][PN].*|" ADJECTIVE_FP "|D[NDA0I]0FP0", ADJECTIVE_FP, "_GN_FP"},
};

static void add_forms(ll_ca_env *e, const ll_token *t, const char *pattern, const char *tags, ll_strvec *out) {
    for (size_t i = 0; i < t->n_readings; i++) {
        const ll_reading *r = &t->readings[i];
        if (!ll_ca_tag_is(pattern, r->pos && *r->pos ? r->pos : "UNKNOWN")) continue;
        if (r->lemma) ll_synth_forms(&e->lang->synth, r->lemma, tags, 1, out);
        return;
    }
}

LL_CA_FILTER(ll_ca_postponed_adjective) {
    const char *comma = ll_filter_ctx_arg(c, "addComma");
    int i = c->m->first_match, plural = 1, some_plural = 0, total = 0;
    const ll_token *tokens = e->tokens, *t = &tokens[i];
    context x;
    memset(&x, 0, sizeof(x));
    if (i < 1) return 0;
    count_words(e, i, &x);
    for (int k = 0; k < x.levels; k++) {
        const counts *n = &x.at[k];
        int nouns = n->ms + n->fs + n->mp + n->fp + n->cs + n->cp + n->mn;
        int dets = n->det_ms + n->det_fs + n->det_mp + n->det_fp;
        total += nouns + dets;
        /* a plural adjective with several nouns before it */
        if (nouns > 1 || dets > 1) {
            int masculine = n->ms + n->mn + n->mp + n->det_ms + n->det_mp;
            if (is(t, ADJECTIVE_MP) && masculine + n->cs + n->cp > 0 && n->fs + n->fp <= n->nouns) return 0;
            if (is(t, ADJECTIVE_FP) && (masculine == 0 || (n->nouns > 0 && n->fs + n->fp >= n->nouns))) return 0;
        }
        if (nouns + dets > 0) {
            plural = plural && dets > 1;
            some_plural |= nouns > 1;
        }
    }
    plural |= i - 2 > 0 && x.at[0].mp + x.at[0].fp + x.at[0].cp > 0 && strcmp(tokens[i - 2].text, ",") == 0;
    size_t kind = 0;
    while (kind < 6 && !is(t, kinds[kind].when)) kind++;
    if (total == 0 || kind == 6) return 0;
    const char *noun = kinds[kind].noun, *adjective = kinds[kind].adjective, *group = kinds[kind].group;

    /* the nearest noun or determiner agrees */
    for (int k = i - 1; k > 0; k--) {
        int found = is(&tokens[k], NOUN_OR_DETERMINER);
        if (found && is(&tokens[k], group)) return 0;
        if (!is(&tokens[k], "_GN_.*") && is(&tokens[k], noun)) return 0;
        if (found) break;
    }
    /* after a noun or adjective that does not agree, or an adverb without a verb */
    const ll_token *p = &tokens[i - 1];
    if (!((is(p, "N.*") && !is(p, noun)) || (is(p, ADJECTIVE) && !(is(p, group) && is(p, adjective))) ||
          (i > 2 && is(p, "RG_anteposat") && !is(p - 1, "V.[^P].*|_GV_") && !is(p - 1, "SPS.*")) ||
          (i > 3 && is(p, ".*LOC_ADV.*") && is(p - 1, ".*LOC_ADV.*") && !is(p - 2, "V.[^P].*|_GV_") && !is(p - 2, "SPS.*"))))
        return 0;
    if (!(plural && is(t, ADJECTIVE_S))) {
        seen s = {0};
        for (int k = i - 1; k > 0 && keeps_counting(&tokens[k], &s); k--) {
            if (!is(&tokens[k], "_GN_.*") && is(&tokens[k], NOUN_OR_DETERMINER) && is(&tokens[k], noun)) return 0;
            if (is(&tokens[k], group)) return 0;
            k -= skip_or_more(e, k);
            look_at(&tokens[k], &s);
        }
    }

    ll_strvec found = {0}, out = {0};
    add_forms(e, t, "A..C[SN].*", "A..CP.", &found);
    if (found.n == 0) add_forms(e, t, "A..C[PN].*", "A..CS.", &found);
    if (found.n == 0 && plural) add_forms(e, t, ADJECTIVE_P, "A...P.|V.P..P..|PX..P.*", &found);
    if (found.n == 0) {
        if (x.ms && !plural) add_forms(e, t, ADJECTIVE, "A..MS.|V.P..SM.|PX.MS.*", &found);
        if (x.fs && !plural) add_forms(e, t, ADJECTIVE, "A..FS.|V.P..SF.|PX.FS.*", &found);
        if (x.mp) add_forms(e, t, ADJECTIVE, "A..MP.|V.P..PM.|PX.MP.*", &found);
        if (x.fp) add_forms(e, t, ADJECTIVE, "A..FP.|V.P..PF.|PX.FP.*", &found);
        if (x.ms && (plural || some_plural)) add_forms(e, t, ADJECTIVE, "A..MP.|V.P..PM.|PX.MP.*", &found);
        if (x.fs && !x.ms && (plural || some_plural)) add_forms(e, t, ADJECTIVE, "A..FP.|V.P..PF.|PX.FP.*", &found);
    }
    int add_comma = comma && strcasecmp(comma, "true") == 0, skipped = 0;
    const char *lower = ll_ca_lower(e, t->text);
    for (size_t k = 0; k < found.n; k++) {
        if (!skipped && strcmp(found.items[k], lower) == 0) { /* only the first time, as in List.remove() */
            skipped = 1;
            continue;
        }
        if (add_comma && out.n == 0) ll_strvec_push(&out, CA_CAT(e, ", ", t->text));
        push_new(&out, add_comma ? CA_CAT(e, " ", found.items[k]) : found.items[k]);
    }
    ll_strvec_free(&found);
    if (out.n == 0) return 0;
    if (add_comma && c->rm->from > 0)
        while (c->rm->from > 0 && ((unsigned char)c->text[--c->rm->from] & 0xC0) == 0x80) {}
    ll_filter_set_suggestions(c->rm, &out);
    return 1;
}
