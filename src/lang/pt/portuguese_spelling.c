#include "lang/pt/portuguese.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Port of MorfologikPortugueseSpellerRule (org.languagetool.rules.pt). */

typedef struct pt_spelling_state {
    ll_strmap abbreviations; /* set, with the final dot */
    ll_strmap no_suggest;    /* set */
    ll_strmap dialect;       /* lower-cased word of the other variant -> local word */
} pt_spelling_state;

/* Portuguese.prepareLineForSpeller(): tagged lines only count for nouns. */
char *ll_portuguese_prepare_line(ll_language *lang, const char *line) {
    (void)lang;
    size_t n = strcspn(line, "#");
    size_t form = strcspn(line, "\t;#");
    if (form >= n) return strdup(line);
    const char *tag = line + form + 1, *tag_end = tag + strcspn(tag, "\t;#");
    while (tag < tag_end && isspace((unsigned char)*tag)) tag++;
    while (tag_end > tag && isspace((unsigned char)tag_end[-1])) tag_end--;
    size_t tl = (size_t)(tag_end - tag);
    if (tl == 0 ? tag[0] != '\0' : tag[0] != 'N' && !(tl == 7 && memcmp(tag, "_Latin_", 7) == 0))
        return strdup("");
    if (tl == 0) return strdup(line);
    while (form > 0 && isspace((unsigned char)line[form - 1])) form--;
    return strndup(line, form);
}

static pt_spelling_state *state_of(ll_language *lang) {
    return lang && lang->spelling ? (pt_spelling_state *)lang->spelling->hook_state : NULL;
}

static void free_state(void *p) {
    pt_spelling_state *st = (pt_spelling_state *)p;
    if (!st) return;
    ll_strmap_free(&st->abbreviations, NULL);
    ll_strmap_free(&st->no_suggest, NULL);
    ll_strmap_free(&st->dialect, free);
    free(st);
}

static int in_set_nocase(const ll_strmap *set, const char *word) {
    char *lower = ll_utf8_tolower(word);
    int found = lower && ll_strmap_get(set, lower) != NULL;
    free(lower);
    return found;
}

/* A word written without the dot of its abbreviation. */
static int additional_top_suggestions(ll_language *lang, const char *word, ll_strvec *out) {
    pt_spelling_state *st = state_of(lang);
    size_t n = strlen(word);
    char *dotted = st ? (char *)malloc(n + 2) : NULL;
    if (!dotted) return 0;
    memcpy(dotted, word, n);
    memcpy(dotted + n, ".", 2);
    if (ll_strmap_get(&st->abbreviations, dotted) || in_set_nocase(&st->abbreviations, dotted))
        ll_strvec_push(out, dotted);
    free(dotted);
    return 0;
}

static int filter_no_suggest(ll_language *lang, ll_strvec *v) {
    pt_spelling_state *st = state_of(lang);
    if (!st) return 0;
    size_t n = 0;
    for (size_t i = 0; i < v->n; i++) {
        if (in_set_nocase(&st->no_suggest, v->items[i])) free(v->items[i]);
        else v->items[n++] = v->items[i];
    }
    v->n = n;
    return 0;
}

static int token_has_pos(const ll_token *tok, const char *pos) {
    for (size_t i = 0; i < tok->n_readings; i++)
        if (tok->readings[i].pos && strcmp(tok->readings[i].pos, pos) == 0) return 1;
    return 0;
}

/* The tagger marks verbs with the prefix "soto-" as correctly spelled. */
static int is_soto_verb(const ll_token *tok) {
    for (size_t i = 0; i < tok->n_readings; i++) {
        const ll_reading *r = &tok->readings[i];
        if (r->pos && r->pos[0] == 'V' && r->lemma && strncmp(r->lemma, "soto-", 5) == 0) return 1;
    }
    return 0;
}

/* The tagger and the speller disagree about verbs with clitics ("diz-se"):
 * a tagged one is valid unless its lemma belongs to the other dialect. */
static int is_valid_clitic_verb(ll_language *lang, const pt_spelling_state *st, const char *word) {
    ll_reading *rs = NULL;
    size_t n = 0;
    int valid = 0;
    if (ll_portuguese_tag_word(lang, word, &rs, &n) != 0) return 0;
    for (size_t i = 0; i < n; i++) {
        const char *colon = rs[i].pos && rs[i].pos[0] == 'V' ? strstr(rs[i].pos, ":P") : NULL;
        if (!colon || colon < rs[i].pos + 2 || !colon[2]) continue;
        valid = !(rs[i].lemma && ll_strmap_get(&st->dialect, rs[i].lemma));
        break;
    }
    ll_readings_free(rs, n);
    return valid;
}

/* The local form of a word of the other dialect, or NULL. */
static char *dialect_alternative(ll_language *lang, const pt_spelling_state *st, const char *word) {
    char *lower = ll_utf8_tolower(word);
    const char *local = lower ? (const char *)ll_strmap_get(&st->dialect, lower) : NULL;
    free(lower);
    if (local) return strdup(local);
    ll_reading *rs = NULL;
    size_t n = 0;
    char *result = NULL;
    if (ll_portuguese_tag_word(lang, word, &rs, &n) != 0) return NULL;
    for (size_t i = 0; i < n && !result; i++) {
        if (!rs[i].pos || !rs[i].lemma) continue;
        const char *lemma = (const char *)ll_strmap_get(&st->dialect, rs[i].lemma);
        if (!lemma) continue;
        ll_strvec forms = {0};
        ll_synth_lookup(&lang->synth, lemma, rs[i].pos, &forms);
        if (forms.n > 0) result = strdup(forms.items[0]);
        ll_strvec_free(&forms);
    }
    ll_readings_free(rs, n);
    return result;
}

/* Every hyphen-separated part, with the first suggestion for the wrong ones.
 * NULL if that leaves the word as it was. */
static char *correct_compound_parts(ll_language *lang, const char *word) {
    char *out = NULL;
    size_t len = 0;
    FILE *f = open_memstream(&out, &len);
    if (!f) return NULL;
    for (const char *p = word;; p++) {
        size_t n = strcspn(p, "-");
        char *part = strndup(p, n);
        ll_weighted_vec sugg = {0};
        if (part && *part && ll_speller_is_misspelled(lang->speller, part))
            ll_speller_get_suggestions(lang->speller, part, 1, &sugg);
        fputs(sugg.n > 0 ? sugg.items[0].word : part ? part : "", f);
        ll_weighted_vec_free(&sugg);
        free(part);
        p += n;
        if (!*p) break;
        fputc('-', f);
    }
    if (fclose(f) != 0 || !out || strcmp(out, word) == 0) {
        free(out);
        return NULL;
    }
    return out;
}

static int no_part_is_mixed_case(const char *word) {
    for (const char *p = word;; p++) {
        size_t n = strcspn(p, "-");
        char *part = strndup(p, n);
        int mixed = part && ll_is_mixed_case_word(part);
        free(part);
        if (mixed) return 0;
        p += n;
        if (!*p) return 1;
    }
}

/* Takes ownership of suggestion; a NULL message or id keeps the current one. */
static void replace_match(ll_rule_match *rm, const char *message, const char *id, char *suggestion) {
    char **items = (char **)malloc(sizeof(char *));
    if (!items || !suggestion) {
        free(items);
        free(suggestion);
        return;
    }
    for (size_t i = 0; i < rm->n_suggestions; i++) free(rm->suggestions[i]);
    free(rm->suggestions);
    items[0] = suggestion;
    rm->suggestions = items;
    rm->n_suggestions = 1;
    if (message) {
        free(rm->message);
        rm->message = strdup(message);
    }
    /* Java builds a new match without short message. */
    free(rm->short_message);
    rm->short_message = strdup("");
    free(rm->rule_id);
    rm->rule_id = id ? strdup(id) : NULL;
    rm->rule_id_is_label = 1;
}

static char *replace_all(const char *s, const char *from, const char *to) {
    size_t fl = strlen(from), tl = strlen(to);
    char *out = (char *)malloc(strlen(s) * (tl > fl ? tl : 1) + 1), *o = out;
    if (!out) return NULL;
    while (*s) {
        if (strncmp(s, from, fl) == 0) {
            memcpy(o, to, tl);
            o += tl;
            s += fl;
        } else {
            *o++ = *s++;
        }
    }
    *o = '\0';
    return out;
}

static int ends_with(const char *s, const char *suffix) {
    size_t n = strlen(s), m = strlen(suffix);
    return n >= m && strcmp(s + n - m, suffix) == 0;
}

/* MorfologikPortugueseSpellerRule.getRuleMatches() after the generic part.
 * Returns 0 to drop the match. */
static int review_match(ll_language *lang, const ll_token *tok, const char *word, ll_rule_match *rm) {
    const pt_spelling_state *st = state_of(lang);
    const ll_pt_variant *v = ll_portuguese_variant(lang);
    if (!st) return 1;
    if (token_has_pos(tok, "_english_ignore_") || is_soto_verb(tok)) return 0;
    if (is_valid_clitic_verb(lang, st, word)) return 0;
    const char *hyphen = strchr(word, '-');
    if (hyphen && hyphen > word) {
        if (no_part_is_mixed_case(word)) {
            char *lower = ll_utf8_tolower(word);
            int ok = lower && !ll_speller_is_misspelled(lang->speller, lower);
            free(lower);
            if (ok) return 0;
        }
        if (rm->n_suggestions == 0) {
            char *compound = correct_compound_parts(lang, word);
            if (!compound) return 0;
            replace_match(rm, NULL, NULL, compound);
        }
    }
    char dialect_id[128];
    snprintf(dialect_id, sizeof(dialect_id), "%s_DIALECT", v->spell_rule_id);
    if (v->is_brazilian && ends_with(word, "ámos"))
        replace_match(rm, "No Brasil, o pretérito perfeito da primeira pessoa do plural escreve-se sem acento.",
                      dialect_id, replace_all(word, "á", "a"));
    if (strstr(word, "ü"))
        replace_match(rm, "No mais recente acordo ortográfico, não se usa mais o trema no português.", NULL,
                      replace_all(word, "ü", "u"));
    char *local = dialect_alternative(lang, st, word);
    if (local) {
        if (ll_starts_with_uppercase(word)) {
            char *upper = ll_utf8_upper_first(local);
            free(local);
            local = upper;
        }
        replace_match(rm, v->is_brazilian
                              ? "Possível erro de ortografia: esta é a grafia utilizada no português europeu."
                              : "Possível erro de ortografia: esta é a grafia utilizada no português brasileiro.",
                      dialect_id, local);
    }
    return 1;
}

static const ll_spelling_hooks hooks = {
    .prepare_line = ll_portuguese_prepare_line,
    .additional_top_suggestions = additional_top_suggestions,
    .filter_no_suggest = filter_no_suggest,
    .review_match = review_match,
    .free_state = free_state,
};

typedef int (*line_fn)(pt_spelling_state *st, char *line, int brazilian);

static int add_abbreviation(pt_spelling_state *st, char *line, int brazilian) {
    (void)brazilian;
    return ll_strmap_put(&st->abbreviations, line, (void *)1, NULL);
}

static int add_no_suggest(pt_spelling_state *st, char *line, int brazilian) {
    (void)brazilian;
    return ll_strmap_put(&st->no_suggest, line, (void *)1, NULL);
}

/* "Brazilian=European" */
static int add_dialect(pt_spelling_state *st, char *line, int brazilian) {
    char *european = strchr(line, '=');
    if (!european) return 0;
    *european++ = '\0';
    char *key = ll_utf8_tolower(brazilian ? european : line);
    char *value = strdup(brazilian ? line : european);
    int rc = key && value ? ll_strmap_put(&st->dialect, key, value, free) : -1;
    if (rc != 0) free(value);
    free(key);
    return rc;
}

static int load_lines(pt_spelling_state *st, const char *dir, const char *name, line_fn add, int brazilian,
                      char *err, size_t errsz) {
    char path[4096], *content = NULL, *save = NULL;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    if (ll_read_file(path, &content, NULL, err, errsz) != 0) return -1;
    int rc = 0;
    for (char *line = strtok_r(content, "\r\n", &save); line && rc == 0; line = strtok_r(NULL, "\r\n", &save)) {
        while (isspace((unsigned char)*line)) line++;
        size_t n = strlen(line);
        while (n > 0 && isspace((unsigned char)line[n - 1])) line[--n] = '\0';
        if (*line && *line != '#') rc = add(st, line, brazilian);
    }
    free(content);
    if (rc != 0) ll_set_error(err, errsz, "out of memory reading %s", name);
    return rc;
}

int ll_portuguese_spelling_init(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    const ll_pt_variant *v = ll_portuguese_variant(lang);
    if (ll_spelling_init(lang, &hooks, v->spell_rule_id, "Possível erro ortográfico",
                         v->is_brazilian ? "Encontrado possível erro de ortografia." : "Possível erro ortográfico",
                         "Erro ortográfico", err, errsz) != 0)
        return -1;
    lang->spelling->rule.category_name =
        ll_arena_strdup(&lang->arena, v->is_brazilian ? "Erro de Escrita" : "Erros Ortográficos");
    pt_spelling_state *st = (pt_spelling_state *)calloc(1, sizeof(*st));
    if (!st) {
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    ll_strmap_init(&st->abbreviations);
    ll_strmap_init(&st->no_suggest);
    ll_strmap_init(&st->dialect);
    lang->spelling->hook_state = st;
    if (load_lines(st, data_dir, "abbreviations.txt", add_abbreviation, 0, err, errsz) != 0 ||
        load_lines(st, data_dir, "do_not_suggest.txt", add_no_suggest, 0, err, errsz) != 0)
        return -1;
    /* The dictionaries before the reform have no list of alternations. */
    if (!v->is_pre_reform &&
        load_lines(st, data_dir, "dialect_alternations.txt", add_dialect, v->is_brazilian, err, errsz) != 0)
        return -1;
    static const char *const plain[] = {"spelling_global.txt", "spelling.txt", "multiwords.txt"};
    char path[4096];
    for (size_t i = 0; i < 3; i++) {
        snprintf(path, sizeof(path), "%s/%s", data_dir, plain[i]);
        if (ll_spelling_add_plain_file(lang, path, err, errsz) != 0) return -1;
    }
    snprintf(path, sizeof(path), "%s/ignore.txt", data_dir);
    if (ll_spelling_add_ignore_file(lang, path, err, errsz) != 0) return -1;
    snprintf(path, sizeof(path), "%s/prohibit.txt", data_dir);
    return ll_spelling_add_prohibit_file(lang, path, err, errsz);
}
