#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "english_spelling_top.inc"
#include "english_spelling_clean.inc"
#include "english_spelling_only.inc"

static int en_lookup_top(const char *const table[][2], size_t n, const char *key, ll_strvec *out) {
    for (size_t i = 0; i < n; i++) {
        if (strcmp(table[i][0], key) != 0) continue;
        const char *vals = table[i][1];
        const char *p = vals;
        while (*p) {
            const char *bar = strchr(p, '|');
            size_t len = bar ? (size_t)(bar - p) : strlen(p);
            char *v = strndup(p, len);
            if (v) { ll_strvec_push(out, v); free(v); }
            if (!bar) break;
            p = bar + 1;
        }
        return 1;
    }
    return 0;
}

static char *path_join(const char *dir, const char *name) {
    size_t dl = strlen(dir), nl = strlen(name);
    char *p = (char *)malloc(dl + nl + 2);
    if (!p) return NULL;
    memcpy(p, dir, dl);
    p[dl] = '/';
    memcpy(p + dl + 1, name, nl + 1);
    return p;
}

static const char *const EN_NO_SUGGEST_WORDS[] = {
    "asshole", "assholes", "bullshit", "bullshitted", "bullshitter", "bullshitters",
    "bullshitting", "chickenshit", "chickenshits", "cocksucker", "cocksuckers", "coon", "coon ass",
    "coon asses", "cunt", "germane", "double check", "flat screen", "full time", "part time",
    "java script", "off topic", "hard coding", "hard coded", "fine tune", "fine tuned",
    "fine tuning", "kick started", "kick starting", "kicks tarting", "kicks tarted",
    "with holdings", "hard coded", "hands free", "screens hare", "screens hares", "screens hared",
    "screens haring", "in flight", "in car", "client side", "server side", "worry some", "skillet",
    "skillets", "code named", "code naming", "in house", "back office", "faggot", "faggots",
    "fuckable", "fuck", "fucker", "fuckhead", "fuckheads", "horseshit", "kraut", "krauts",
    "blackie", "blackies", "motherfucker", "motherfuckers", "motherfucking", "nigga", "niggas",
    "niggaz", "negro", "nigger", "nigger lip", "nigger lips", "niggers", "skillet", "shit",
    "shits", "shitfaced", "shithead", "shitheads", "shitload", "shitted", "shitting", "shitty",
    "wop", "wops", "niggard", "niggardly"
};

static int strvec_has(const ll_strvec *v, const char *s) {
    for (size_t i = 0; i < v->n; i++)
        if (strcmp(v->items[i], s) == 0) return 1;
    return 0;
}

static int en_in_list(const char *const *list, size_t n, const char *s) {
    for (size_t i = 0; i < n; i++)
        if (strcmp(list[i], s) == 0) return 1;
    return 0;
}

char *ll_english_prepare_spelling_line(ll_language *lang, const char *line) {
    (void)lang;
    if (!line) return strdup("");
    if (strchr(line, '+')) return strdup("");
    const char *hash = strchr(line, '#');
    size_t before_len = hash ? (size_t)(hash - line) : strlen(line);
    char *before = strndup(line, before_len);
    if (!before) return NULL;
    char *tab = strchr(before, '\t');
    if (!tab) {
        free(before);
        return strdup(line);
    }
    *tab = '\0';
    char *form = before;
    while (*form && isspace((unsigned char)*form)) form++;
    size_t fl = strlen(form);
    while (fl > 0 && isspace((unsigned char)form[fl - 1])) form[--fl] = '\0';
    char *tag = tab + 1;
    while (*tag && isspace((unsigned char)*tag)) tag++;
    char *tage = tag;
    while (*tage && !isspace((unsigned char)*tage)) tage++;
    *tage = '\0';
    int keep = (strncmp(tag, "NN", 2) == 0 || strncmp(tag, "JJ", 2) == 0);
    char *res = keep ? strdup(form) : strdup("");
    free(before);
    return res;
}

static int english_filter_suggestions(ll_language *lang, ll_strvec *suggestions) {
    (void)lang;
    ll_strvec out = {0};
    for (size_t i = 0; i < suggestions->n; i++) {
        const char *s = suggestions->items[i];
        int drop = 0;
        if (strchr(s, ' ')) {
            const char *sp = strrchr(s, ' ');
            if (sp && sp[1]) {
                const char *last = sp + 1;
                if (strcmp(last, "b") == 0 || strcmp(last, "c") == 0 || strcmp(last, "d") == 0 ||
                    strcmp(last, "e") == 0 || strcmp(last, "f") == 0 || strcmp(last, "g") == 0 ||
                    strcmp(last, "h") == 0 || strcmp(last, "j") == 0 || strcmp(last, "k") == 0 ||
                    strcmp(last, "l") == 0 || strcmp(last, "m") == 0 || strcmp(last, "n") == 0 ||
                    strcmp(last, "o") == 0 || strcmp(last, "p") == 0 || strcmp(last, "q") == 0 ||
                    strcmp(last, "r") == 0 || strcmp(last, "s") == 0 || strcmp(last, "t") == 0 ||
                    strcmp(last, "v") == 0 || strcmp(last, "w") == 0 || strcmp(last, "y") == 0 ||
                    strcmp(last, "z") == 0 || strcmp(last, "ll") == 0 || strcmp(last, "ve") == 0)
                    drop = 1;
            }
            if (!drop) {
                char *lc = ll_utf8_tolower(s);
                if (lc) {
                    for (size_t k = 0; k < sizeof(EN_CLEAN_PREFIX_LC) / sizeof(EN_CLEAN_PREFIX_LC[0]); k++) {
                        if (strncmp(lc, EN_CLEAN_PREFIX_LC[k], strlen(EN_CLEAN_PREFIX_LC[k])) == 0) {
                            drop = 1;
                            break;
                        }
                    }
                    free(lc);
                }
                if (!drop) {
                    for (size_t k = 0; k < sizeof(EN_CLEAN_PREFIX_CS) / sizeof(EN_CLEAN_PREFIX_CS[0]); k++) {
                        if (strncmp(s, EN_CLEAN_PREFIX_CS[k], strlen(EN_CLEAN_PREFIX_CS[k])) == 0) {
                            drop = 1;
                            break;
                        }
                    }
                }
                if (!drop) {
                    size_t sl = strlen(s);
                    for (size_t k = 0; k < sizeof(EN_CLEAN_SUFFIX) / sizeof(EN_CLEAN_SUFFIX[0]); k++) {
                        size_t el = strlen(EN_CLEAN_SUFFIX[k]);
                        if (sl >= el && strcmp(s + sl - el, EN_CLEAN_SUFFIX[k]) == 0) {
                            drop = 1;
                            break;
                        }
                    }
                }
            }
        }
        if (!drop) ll_strvec_push(&out, s);
    }
    ll_strvec_free(suggestions);
    *suggestions = out;
    return 0;
}

static int english_filter_no_suggest(ll_language *lang, ll_strvec *suggestions) {
    (void)lang;
    ll_strvec out = {0};
    for (size_t i = 0; i < suggestions->n; i++) {
        char *lower = ll_utf8_tolower(suggestions->items[i]);
        int drop = lower && en_in_list(EN_NO_SUGGEST_WORDS,
                                       sizeof(EN_NO_SUGGEST_WORDS) / sizeof(EN_NO_SUGGEST_WORDS[0]), lower);
        free(lower);
        if (!drop) ll_strvec_push(&out, suggestions->items[i]);
    }
    ll_strvec_free(suggestions);
    *suggestions = out;
    return 0;
}

static int english_irregular_forms(ll_language *lang, const char *word, ll_strvec *out) {
    static const struct { const char *suffix; const char *pos; } forms[] = {
        {"ed", "VBD"}, {"d", "VBD"}, {"s", "NNS"}, {"es", "NNS"}, {"er", "JJR"}, {"est", "JJS"}
    };
    size_t wl = strlen(word);
    for (size_t i = 0; i < sizeof(forms) / sizeof(forms[0]); i++) {
        size_t sl = strlen(forms[i].suffix);
        if (wl <= sl || strcmp(word + wl - sl, forms[i].suffix) != 0) continue;
        char *base = strndup(word, wl - sl);
        if (!base) continue;
        ll_strvec synth = {0};
        ll_synth_lookup(&lang->synth, base, forms[i].pos, &synth);
        int added = 0;
        for (size_t k = 0; k < synth.n; k++) {
            if (strcmp(synth.items[k], word) == 0) continue;
            if (!ll_speller_is_misspelled(lang->speller, synth.items[k])) {
                if (!strvec_has(out, synth.items[k])) {
                    ll_strvec_push(out, synth.items[k]);
                    added = 1;
                }
            }
        }
        ll_strvec_free(&synth);
        free(base);
        if (added) return 1;
    }
    return 0;
}

static int english_additional_top_suggestions(ll_language *lang, const char *word, ll_strvec *out) {
    if (!word || !*word) return 0;
    if (english_irregular_forms(lang, word, out)) return 0;
    if (en_lookup_top(EN_TOP_SUGGESTIONS,
                      sizeof(EN_TOP_SUGGESTIONS) / sizeof(EN_TOP_SUGGESTIONS[0]), word, out))
        return 0;
    char *lower = ll_utf8_tolower(word);
    if (lower && en_lookup_top(EN_TOP_SUGGESTIONS_IGNORE_CASE,
                               sizeof(EN_TOP_SUGGESTIONS_IGNORE_CASE) / sizeof(EN_TOP_SUGGESTIONS_IGNORE_CASE[0]),
                               lower, out)) {
        free(lower);
        return 0;
    }
    free(lower);
    size_t len = strlen(word);
    if (len > 2 && strcmp(word + len - 2, "ys") == 0) {
        char *sugg = (char *)malloc(len + 2);
        if (sugg) {
            memcpy(sugg, word, len - 2);
            strcpy(sugg + len - 2, "ies");
            if (!ll_speller_is_misspelled(lang->speller, sugg)) ll_strvec_push(out, sugg);
            free(sugg);
        }
    }
    if (strcmp(word, "automize") == 0) ll_strvec_push(out, "automate");
    else if (strcmp(word, "automized") == 0) ll_strvec_push(out, "automated");
    else if (strcmp(word, "automizing") == 0) ll_strvec_push(out, "automating");
    else if (strcmp(word, "automizes") == 0) ll_strvec_push(out, "automates");
    return 0;
}

static int english_hyphen_suggestions(ll_language *lang, const char *word, ll_strvec *out) {
    if (!word || !*word || !strchr(word, '-')) return 0;
    char *copy = strdup(word);
    if (!copy) return 0;
    ll_strvec parts = {0};
    char *save = NULL;
    for (char *p = strtok_r(copy, "-", &save); p; p = strtok_r(NULL, "-", &save))
        ll_strvec_push(&parts, p);
    if (parts.n < 2) {
        ll_strvec_free(&parts);
        free(copy);
        return 0;
    }
    int changed = 0;
    ll_strvec newparts = {0};
    for (size_t i = 0; i < parts.n; i++) {
        const char *part = parts.items[i];
        if (ll_speller_is_misspelled(lang->speller, part)) {
            ll_weighted_vec wv = {0};
            ll_speller_get_suggestions(lang->speller, part, 1, &wv);
            if (wv.n == 0) {
                ll_weighted_vec_free(&wv);
                ll_speller_get_suggestions(lang->speller, part, 2, &wv);
            }
            if (wv.n > 0) {
                ll_strvec_push(&newparts, wv.items[0].word);
                changed = 1;
            } else {
                ll_strvec_push(&newparts, part);
            }
            ll_weighted_vec_free(&wv);
        } else {
            ll_strvec_push(&newparts, part);
        }
    }
    if (changed) {
        size_t total = 1;
        for (size_t i = 0; i < newparts.n; i++) total += strlen(newparts.items[i]) + 1;
        char *joined = (char *)malloc(total);
        if (joined) {
            joined[0] = '\0';
            for (size_t i = 0; i < newparts.n; i++) {
                if (i) strcat(joined, "-");
                strcat(joined, newparts.items[i]);
            }
            ll_strvec_push(out, joined);
            free(joined);
        }
    }
    ll_strvec_free(&newparts);
    ll_strvec_free(&parts);
    free(copy);
    return 0;
}

typedef struct {
    ll_strmap other_to_local;
    const char *other_variant_name;
    ll_regex_pool only_pool;
    ll_regex **only_res;
} en_spelling_state;

static void en_only_replace_push(const char *word, const char *from, const char *to,
                                 ll_strvec *out) {
    const char *hit = strstr(word, from);
    if (!hit) {
        ll_strvec_push(out, word);
        return;
    }
    size_t pre = (size_t)(hit - word);
    size_t wl = strlen(word), fl = strlen(from), tl = strlen(to);
    size_t rest = wl - pre - fl;
    char *res = (char *)malloc(pre + tl + rest + 1);
    if (!res) return;
    memcpy(res, word, pre);
    memcpy(res + pre, to, tl);
    memcpy(res + pre + tl, hit + fl, rest);
    res[pre + tl + rest] = '\0';
    ll_strvec_push(out, res);
    free(res);
}

static int english_only_suggestions(ll_language *lang, const char *word, ll_strvec *out) {
    if (!lang || !lang->spelling || !lang->spelling->hook_state || !word || !*word) return 0;
    en_spelling_state *st = (en_spelling_state *)lang->spelling->hook_state;
    if (!st->only_res) return 0;
    size_t n = sizeof(EN_ONLY_SUGGESTIONS) / sizeof(EN_ONLY_SUGGESTIONS[0]);
    for (size_t i = 0; i < n; i++) {
        ll_regex *re = st->only_res[i];
        if (!re || !ll_regex_match(re, word)) continue;
        const en_only_entry *e = &EN_ONLY_SUGGESTIONS[i];
        if (e->kind == EN_ONLY_REPLACE) {
            en_only_replace_push(word, e->from, e->to, out);
        } else {
            if (e->fixed) ll_strvec_push(out, e->fixed);
            if (e->kind == EN_ONLY_FIXED2 && e->fixed2) ll_strvec_push(out, e->fixed2);
        }
        return out->n > 0;
    }
    return 0;
}

static void english_free_spelling_state(void *p) {
    en_spelling_state *st = (en_spelling_state *)p;
    if (!st) return;
    ll_strmap_free(&st->other_to_local, free);
    free(st->only_res);
    ll_regex_pool_free(&st->only_pool);
    free(st);
}

static int english_adjust_match(ll_language *lang, ll_rule_match *rm, const char *word) {
    if (!lang || !lang->spelling || !lang->spelling->hook_state || !rm || !word) return 0;
    en_spelling_state *st = (en_spelling_state *)lang->spelling->hook_state;
    char *lower = ll_utf8_tolower(word);
    if (!lower) return 0;
    const char *local = (const char *)ll_strmap_get(&st->other_to_local, lower);
    if (!local) { free(lower); return 0; }
    char *sugg = ll_starts_with_uppercase(word) ? ll_utf8_upper_first(local) : strdup(local);
    if (sugg) {
        free(rm->message);
        const char *other = st->other_variant_name ? st->other_variant_name : "British English";
        size_t ml = strlen(word) + strlen(other) + 64;
        rm->message = (char *)malloc(ml);
        if (rm->message)
            snprintf(rm->message, ml, "Possible spelling mistake. '%s' is %s.", word, other);
        for (size_t i = 0; i < rm->n_suggestions; i++) free(rm->suggestions[i]);
        free(rm->suggestions);
        rm->suggestions = (char **)calloc(1, sizeof(char *));
        if (rm->suggestions) {
            rm->suggestions[0] = sugg;
            rm->n_suggestions = 1;
        } else {
            free(sugg);
        }
    }
    free(lower);
    return 0;
}

/* key_index = 1 maps British -> American (en-US rule); key_index = 0 maps
 * American -> British (en-GB/en-AU/en-CA/en-NZ/en-ZA rules). Mirrors
 * AbstractEnglishSpellerRule.loadWordlist(path, index). */
static int english_load_variant_map(const char *path, ll_strmap *map, int key_index) {
    char *content = NULL;
    char err[128];
    if (ll_read_file(path, &content, NULL, err, sizeof(err)) != 0) return 0;
    char *save = NULL;
    for (char *line = strtok_r(content, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        size_t l = strlen(line);
        while (l > 0 && isspace((unsigned char)line[l - 1])) line[--l] = '\0';
        if (!*line || *line == '#') continue;
        char *semi = strchr(line, ';');
        if (!semi) continue;
        *semi = '\0';
        char *us = line;
        char *gb = semi + 1;
        const char *key = key_index == 1 ? gb : us;
        const char *val = key_index == 1 ? us : gb;
        char *kl = ll_utf8_tolower(key);
        if (kl) {
            ll_strmap_put(map, kl, strdup(val), free);
            free(kl);
        }
    }
    free(content);
    return 0;
}

static const ll_spelling_hooks english_spelling_hooks = {
    .accept_whole_lines = 1,
    .ignore_tagged_words = 0,
    .ignore_words_with_length = 1,
    .check_compound = 1,
    .prepare_line = ll_english_prepare_spelling_line,
    .order_suggestions = NULL,
    .additional_top_suggestions = english_additional_top_suggestions,
    .filter_suggestions = english_filter_suggestions,
    .filter_no_suggest = english_filter_no_suggest,
    .hyphen_suggestions = english_hyphen_suggestions,
    .only_suggestions = english_only_suggestions,
    .adjust_match = english_adjust_match,
    .free_state = english_free_spelling_state,
};

int ll_english_spelling_init_variant(ll_language *lang, const char *data_dir, const char *rule_id,
                                     const char *spelling_file, int map_gb_to_us,
                                     char *err, size_t errsz) {
    if (!lang || !data_dir) return 0;
    if (!rule_id) rule_id = "MORFOLOGIK_RULE_EN_US";
    if (!spelling_file) spelling_file = "spelling_en-US.txt";
    if (ll_spelling_init(lang, &english_spelling_hooks, rule_id, rule_id,
                         "Possible spelling mistake found.",
                         "Spelling mistake", err, errsz) != 0)
        return -1;
    char *p = NULL;
    p = path_join(data_dir, "hunspell/spelling.txt");
    if (p) { if (ll_spelling_add_plain_file(lang, p, err, errsz) != 0) { free(p); return -1; } free(p); }
    p = path_join(data_dir, "hunspell/spelling_custom.txt");
    if (p) { if (ll_spelling_add_plain_file(lang, p, err, errsz) != 0) { free(p); return -1; } free(p); }
    p = path_join(data_dir, "spelling_global.txt");
    if (p) { if (ll_spelling_add_plain_file(lang, p, err, errsz) != 0) { free(p); return -1; } free(p); }
    p = path_join(data_dir, "multiwords.txt");
    if (p) { if (ll_spelling_add_plain_file(lang, p, err, errsz) != 0) { free(p); return -1; } free(p); }
    char *spell_rel = (char *)malloc(strlen("hunspell/") + strlen(spelling_file) + 1);
    if (spell_rel) {
        sprintf(spell_rel, "hunspell/%s", spelling_file);
        p = path_join(data_dir, spell_rel);
        free(spell_rel);
        if (p) {
            if (ll_spelling_add_plain_file(lang, p, err, errsz) != 0) { free(p); return -1; }
            free(p);
        }
    }
    p = path_join(data_dir, "hunspell/ignore.txt");
    if (p) { if (ll_spelling_add_ignore_file(lang, p, err, errsz) != 0) { free(p); return -1; } free(p); }
    p = path_join(data_dir, "hunspell/prohibit.txt");
    if (p) { if (ll_spelling_add_prohibit_file(lang, p, err, errsz) != 0) { free(p); return -1; } free(p); }
    p = path_join(data_dir, "hunspell/prohibit_custom.txt");
    if (p) { if (ll_spelling_add_prohibit_file(lang, p, err, errsz) != 0) { free(p); return -1; } free(p); }
    ll_speller_add_plain_word(lang->speller, "LanguageTool");
    en_spelling_state *st = (en_spelling_state *)calloc(1, sizeof(en_spelling_state));
    if (!st) {
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    ll_strmap_init(&st->other_to_local);
    st->other_variant_name = map_gb_to_us ? "British English" : "American English";
    size_t n_only = sizeof(EN_ONLY_SUGGESTIONS) / sizeof(EN_ONLY_SUGGESTIONS[0]);
    st->only_res = (ll_regex **)calloc(n_only, sizeof(ll_regex *));
    if (!st->only_res) {
        english_free_spelling_state(st);
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    char local_err[256] = {0};
    for (size_t i = 0; i < n_only; i++) {
        if (ll_regex_compile(&st->only_pool, EN_ONLY_SUGGESTIONS[i].pattern, 0, 1,
                             &st->only_res[i], err ? err : local_err,
                             err ? errsz : sizeof(local_err)) != 0) {
            english_free_spelling_state(st);
            return -1;
        }
    }
    p = path_join(data_dir, "en-US-GB.txt");
    if (p) {
        english_load_variant_map(p, &st->other_to_local, map_gb_to_us ? 1 : 0);
        free(p);
    }
    lang->spelling->hook_state = st;
    return 0;
}

int ll_english_spelling_init(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    return ll_english_spelling_init_variant(lang, data_dir, "MORFOLOGIK_RULE_EN_US",
                                            "spelling_en-US.txt", 1, err, errsz);
}
