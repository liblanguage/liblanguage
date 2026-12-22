#include "core/internal.h"
#include "core/utf8.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Readability (English, Portuguese, German), overused-word (English, German) and
 * filler-word (Portuguese) style rules. */

static int style_tok_is_sent_start(const ll_token *t) {
    if (!t) return 0;
    if (t->sent_start) return 1;
    for (size_t i = 0; i < t->n_readings; i++)
        if (t->readings[i].pos && strcmp(t->readings[i].pos, "SENT_START") == 0) return 1;
    return 0;
}

int ll_native_is_nonword(const char *s) {
    if (!s || !*s) return 0;
    uint32_t cp = 0;
    size_t k = ll_utf8_decode(s, &cp);
    if (k == 0 || s[k] != '\0') return 0;
    if (cp < 0x80) {
        return strchr(".?!:;,~'\"()[]-–—*×∗·+÷/=", (int)cp) != NULL && cp != 0;
    }
    static const uint32_t cps[] = {0x2026, 0x2019, 0x201E, 0x201C, 0x201D, 0x00BB, 0x00AB,
                                   0x201A, 0x2018, 0x203A, 0x2039, 0x2013, 0x2014, 0x00D7,
                                   0x2217, 0x00B7, 0x00F7};
    for (size_t i = 0; i < sizeof(cps) / sizeof(cps[0]); i++)
        if (cps[i] == cp) return 1;
    return 0;
}

static int style_tok_has_pos_prefix(const ll_token *t, const char *prefix) {
    if (!t || !prefix) return 0;
    size_t pl = strlen(prefix);
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *p = t->readings[i].pos;
        if (p && strncmp(p, prefix, pl) == 0) return 1;
    }
    return 0;
}

static int style_tok_has_lemma(const ll_token *t, const char *lemma) {
    if (!t || !lemma) return 0;
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *l = t->readings[i].lemma;
        if (l && strcmp(l, lemma) == 0) return 1;
    }
    return 0;
}

static const char *style_lemma_for_prefix(const ll_token *t, const char *prefix) {
    size_t pl = strlen(prefix);
    for (size_t i = 0; i < t->n_readings; i++) {
        const char *p = t->readings[i].pos;
        if (p && strncmp(p, prefix, pl) == 0) return t->readings[i].lemma;
    }
    return NULL;
}

int ll_native_is_paragraph_end(const char *text, ll_sentence *sentences, size_t n, size_t idx) {
    if (idx >= n - 1) return 1;
    const ll_sentence *s = &sentences[idx];
    const char *sufs[3] = {"\n\n", "\n\r\n\r", "\r\n\r\n"};
    for (int i = 0; i < 3; i++) {
        size_t sl = strlen(sufs[i]);
        if (s->end - s->start >= sl && memcmp(text + s->end - sl, sufs[i], sl) == 0) return 1;
    }
    const ll_sentence *next = &sentences[idx + 1];
    if (next->end > next->start && text[next->start] == '\n') return 1;
    if (next->end - next->start >= 2 && text[next->start] == '\r' && text[next->start + 1] == '\n')
        return 1;
    return 0;
}

/* ------------------------------------------------------------------ */
/* ReadabilityRule                                                    */
/* ------------------------------------------------------------------ */

typedef enum { READABILITY_EN, READABILITY_PT, READABILITY_DE } readability_lang;

typedef struct {
    int too_easy;
    int level;
    readability_lang lang;
} readability_cfg;

static int is_vowel_cp(uint32_t c) {
    return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y' || c == 'A' ||
           c == 'E' || c == 'I' || c == 'O' || c == 'U' || c == 'Y';
}

static int simple_syllables_count(const char *word) {
    if (!word || !*word) return 0;
    uint32_t cps[256];
    size_t n = 0;
    for (const char *p = word; *p && n < 256;) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(p, &cp);
        if (k == 0) break;
        cps[n++] = cp;
        p += k;
    }
    if (n == 0) return 0;
    if (n == 1) return 1;
    int syllables = 0;
    int last_double = 0;
    for (size_t i = 0; i + 1 < n; i++) {
        uint32_t c = cps[i];
        if (is_vowel_cp(c)) {
            uint32_t cn = cps[i + 1];
            if (last_double) {
                syllables++;
                last_double = 0;
            } else if (((c == 'e' || c == 'E') &&
                        (cn == 'a' || cn == 'o' || cn == 'e' || cn == 'i' || cn == 'y')) ||
                       ((c == 'a' || c == 'A') && (cn == 'e' || cn == 'i' || cn == 'u')) ||
                       ((c == 'o' || c == 'O') &&
                        (cn == 'o' || cn == 'i' || cn == 'u' || cn == 'a')) ||
                       ((c == 'u' || c == 'U') && (cn == 'i' || cn == 'a')) ||
                       ((c == 'i' || c == 'I') && (cn == 'e' || cn == 'o'))) {
                last_double = 1;
            } else {
                syllables++;
                last_double = 0;
            }
        } else {
            last_double = 0;
        }
    }
    uint32_t c = cps[n - 1];
    uint32_t cl = cps[n - 2];
    if ((cl == 'e' && (c == 's' || c == 'd')) || (cl == 'u' && c == 'e'))
        syllables--;
    else if (is_vowel_cp(c) && c != 'e')
        syllables++;
    return syllables <= 0 ? 1 : syllables;
}

/* PortugueseReadabilityRule.isVowel */
static int is_vowel_pt(uint32_t c) {
    if (is_vowel_cp(c)) return 1;
    switch (c) {
        case 0xE1: case 0xE9: case 0xED: case 0xF3: case 0xFA: case 0xE0: /* á é í ó ú à */
        case 0xC1: case 0xC9: case 0xCD: case 0xD3: case 0xDA: case 0xC0:
        case 0xE2: case 0xEA: case 0xF4: case 0xC2: case 0xCA: case 0xD4: /* â ê ô */
        case 0xDC: /* Ü */
            return 1;
        default: return 0;
    }
}

/* Vowels that form a diphthong when they precede c. */
static int pt_is_diphthong(uint32_t prev, uint32_t c) {
    static const struct {
        uint32_t c;
        uint32_t prev[8];
    } pairs[] = {
        {'a', {'e', 'i', 0xED, 'o', 'u', 0xFA}},
        {'e', {'e', 'i', 0xED, 'o', 'a', 'u'}},
        {'i', {'a', 'e', 'o', 'u', 0xE1, 0xE9}},
        {0xED, {'a', 'e'}},
        {'o', {'a', 0xE1, 'e', 0xE9, 'i', 0xED, 'u'}},
        {'u', {'a', 0xE1, 'e', 0xE9, 'i', 'o'}},
        {0xFA, {'a', 'e', 'o'}},
    };
    for (size_t i = 0; i < sizeof(pairs) / sizeof(pairs[0]); i++) {
        if (pairs[i].c != c) continue;
        for (size_t k = 0; k < 8 && pairs[i].prev[k]; k++)
            if (pairs[i].prev[k] == prev) return 1;
    }
    return 0;
}

static int syllables_count_pt(const char *word) {
    if (!word || !*word) return 0;
    int syllables = 0, last_double = 0;
    uint32_t prev = 0;
    for (const char *p = word; *p;) {
        uint32_t c = 0;
        size_t k = ll_utf8_decode(p, &c);
        if (k == 0) break;
        if (!is_vowel_pt(c)) {
            last_double = 0;
        } else if (p == word) {
            syllables++;
        } else if (!last_double && pt_is_diphthong(prev, c)) {
            last_double = 1;
        } else {
            syllables++;
            last_double = 0;
        }
        prev = c;
        p += k;
    }
    return syllables == 0 ? 1 : syllables;
}

/* GermanReadabilityRule.simpleSyllablesCount */
static int syllables_count_de(const char *word) {
    int syllables = 0, last_double = 0;
    uint32_t prev = 0;
    for (const char *p = word; *p;) {
        uint32_t c = 0;
        size_t k = ll_utf8_decode(p, &c);
        if (k == 0) break;
        int vowel = is_vowel_cp(c) || c == 0xE4 || c == 0xF6 || c == 0xFC || c == 0xC4 ||
                    c == 0xD6 || c == 0xDC;
        uint32_t l = prev >= 'A' && prev <= 'Z' ? prev + ('a' - 'A') : prev;
        if (!vowel) {
            last_double = 0;
        } else if (p != word && !last_double &&
                   (((c == 'i' || c == 'y') && (l == 'a' || l == 'e')) ||
                    (c == 'u' && (l == 'a' || l == 'e' || l == 'o')) ||
                    (c == 'e' && (l == 'e' || l == 'i')) || (c == 'a' && l == 'a'))) {
            last_double = 1;
        } else {
            syllables++;
            last_double = 0;
        }
        prev = c;
        p += k;
    }
    return syllables == 0 && *word ? 1 : syllables;
}

static int readability_level(double fre) {
    if (fre < 30) return 0;
    if (fre < 50) return 1;
    if (fre < 60) return 2;
    if (fre < 70) return 3;
    if (fre < 80) return 4;
    if (fre < 90) return 5;
    return 6;
}

static const char *readability_level_text(int level) {
    switch (level) {
        case 0: return " {Level 0: Very difficult}";
        case 1: return " {Level 1: Difficult}";
        case 2: return " {Level 2: Fairly difficult}";
        case 3: return " {Level 3: Medium}";
        case 4: return " {Level 4: Fairly easy}";
        case 5: return " {Level 5: Easy}";
        case 6: return " {Level 6: Very easy}";
        default: return "";
    }
}

static char *readability_message(int too_easy, int level) {
    const char *simple = too_easy ? "simple" : "difficult";
    const char *few = too_easy ? "few" : "many";
    const char *lvl = readability_level_text(level);
    size_t cap = 256 + strlen(lvl);
    char *msg = (char *)malloc(cap);
    if (!msg) return NULL;
    snprintf(msg, cap,
             "Readability: The text of this paragraph is too %s%s. Too %s words per sentence and too %s syllables per word.",
             simple, lvl, few, few);
    return msg;
}

static char *readability_message_pt(int too_easy, int level, double fre, double asl, double asw) {
    static const char *const names[] = {"Muito complexo", "Complexo", "Moderadamente complexo",
                                        "Meio-termo", "Moderadamente simples", "Simples",
                                        "Muito simples"};
    const char *few = too_easy ? "poucas" : "muitas";
    char *msg = (char *)malloc(400);
    if (!msg) return NULL;
    snprintf(msg, 400,
             "Legibilidade {FRE: %d, ASL: %d, ASW: %d}: O texto deste parágrafo é %s {Nível %d: "
             "%s}. Tem %s palavras por frase e %s sílabas por palavra.",
             (int)fre, (int)asl, (int)asw, too_easy ? "fácil" : "difícil", level, names[level],
             few, few);
    return msg;
}

static char *readability_message_de(int too_easy, int level) {
    static const char *const names[] = {"Sehr schwer", "Schwer", "Mittelschwer", "Mittel",
                                        "Mittelleicht", "Leicht", "Sehr leicht"};
    const char *few = too_easy ? "wenige" : "viele";
    char *msg = (char *)malloc(256);
    if (!msg) return NULL;
    snprintf(msg, 256,
             "Lesbarkeit: Der Text dieses Absatzes ist zu %s {Grad %d: %s}. Zu %s Wörter pro Satz "
             "und zu %s Silben pro Wort.",
             too_easy ? "einfach" : "schwierig", level, names[level], few, few);
    return msg;
}

static double flesch_reading_ease(readability_lang lang, double asl, double asw) {
    if (lang == READABILITY_PT) return 206.84 - (1.02 * asl) - (60.0 * asw);
    if (lang == READABILITY_DE) return 180 - asl - (58.5 * asw);
    return 206.835 - (1.015 * asl) - (84.6 * asw);
}

static int readability_text_match(ll_language *lang, ll_rule *rule, const char *text,
                                  ll_sentence *sentences, size_t nsent,
                                  ll_rule_match_vec *out) {
    const readability_cfg *cfg = (const readability_cfg *)ll_native_rule_data(lang, rule);
    if (!cfg || !sentences || !text) return 0;
    ll_rule_match_vec tmp = {0};
    int n_all_sentences = 0, n_all_words = 0, n_all_syllables = 0;
    int para_sentences = 0, n_words = 0, n_syllables = 0;
    int n_paragraph = 0;
    size_t start_pos = (size_t)-1, end_pos = (size_t)-1;
    int rc = 0;
    for (size_t n = 0; n < nsent && rc == 0; n++) {
        ll_sentence *s = &sentences[n];
        ll_token *tokens = s->tokens;
        size_t nt = s->n_tokens;
        if (start_pos == (size_t)-1 && nt > 1) start_pos = tokens[1].start;
        if (end_pos == (size_t)-1 && nt > 3) end_pos = tokens[3].end;
        para_sentences++;
        for (size_t ti = 0; ti < nt; ti++) {
            ll_token *tok = &tokens[ti];
            if (style_tok_is_sent_start(tok)) continue;
            if (ll_native_is_nonword(tok->text)) continue;
            n_words++;
            const char *word = tok->text ? tok->text : "";
            n_syllables += cfg->lang == READABILITY_PT   ? syllables_count_pt(word)
                           : cfg->lang == READABILITY_DE ? syllables_count_de(word)
                                                         : simple_syllables_count(word);
        }
        if (ll_native_is_paragraph_end(text, sentences, nsent, n)) {
            if (n_words >= 10) {
                double asl = (double)n_words / (double)para_sentences;
                double asw = (double)n_syllables / (double)n_words;
                double fre = flesch_reading_ease(cfg->lang, asl, asw);
                int rlevel = readability_level(fre);
                if ((cfg->too_easy && rlevel > cfg->level) ||
                    (!cfg->too_easy && rlevel < cfg->level)) {
                    char *msg =
                        cfg->lang == READABILITY_PT
                            ? readability_message_pt(cfg->too_easy, rlevel, fre, asl, asw)
                        : cfg->lang == READABILITY_DE
                            ? readability_message_de(cfg->too_easy, rlevel)
                            : readability_message(cfg->too_easy, rlevel);
                    if (!msg) {
                        rc = -1;
                        break;
                    }
                    size_t from = start_pos == (size_t)-1 ? tokens[0].start : start_pos;
                    size_t to = end_pos == (size_t)-1 ? tokens[nt - 1].end : end_pos;
                    if (ll_native_push_match(&tmp, rule, from, to, msg, "", NULL, 0) != 0)
                        rc = -1;
                    free(msg);
                }
            }
            n_all_sentences += para_sentences;
            n_all_words += n_words;
            n_all_syllables += n_syllables;
            para_sentences = 0;
            n_words = 0;
            n_syllables = 0;
            start_pos = (size_t)-1;
            end_pos = (size_t)-1;
            n_paragraph++;
        }
    }
    if (rc == 0) {
        double asl = n_all_sentences ? (double)n_all_words / (double)n_all_sentences : 0.0;
        double asw = n_all_words ? (double)n_all_syllables / (double)n_all_words : 0.0;
        double fre = flesch_reading_ease(cfg->lang, asl, asw);
        int rlevel = readability_level(fre);
        int keep = (n_paragraph > 1 && cfg->too_easy && rlevel > cfg->level) ||
                   (!cfg->too_easy && rlevel < cfg->level);
        if (keep) {
            *out = tmp;
            return 0;
        }
        ll_rule_match_vec_free(&tmp);
        return 0;
    }
    ll_rule_match_vec_free(&tmp);
    return rc;
}

/* ------------------------------------------------------------------ */
/* AbstractStyleTooOftenUsedWordRule                                  */
/* ------------------------------------------------------------------ */

typedef enum { STYLE_VERB, STYLE_NOUN, STYLE_ADJ } style_kind;

typedef struct {
    style_kind kind;
    int min_percent;
    const char *message;
    int german;
} style_cfg;

static const char *style_prefix_de(style_kind kind) {
    return kind == STYLE_VERB ? "VER:" : kind == STYLE_NOUN ? "SUB:" : "ADJ:";
}

/* tok is followed by the rest of its sentence, up to end. */
static int style_is_exception_de(style_kind kind, const ll_token *tok, const ll_token *end) {
    const char *t = tok->text ? tok->text : "";
    if (kind == STYLE_VERB)
        return style_tok_has_pos_prefix(tok, "VER:MOD") || style_tok_has_pos_prefix(tok, "VER:AUX") ||
               style_tok_has_pos_prefix(tok, "ART") || style_tok_has_pos_prefix(tok, "ADJ");
    if (style_tok_has_pos_prefix(tok, "PRO:")) return 1;
    if (kind == STYLE_ADJ)
        return style_tok_has_pos_prefix(tok, "ADV:") || style_tok_has_pos_prefix(tok, "ZUS");
    if (strcmp(t, "Ich") == 0 || strcmp(t, "Aber") == 0 || strcmp(t, "Ja") == 0) return 1;
    return (strcmp(t, "Frau") == 0 || strcmp(t, "Herr") == 0) && tok + 1 < end &&
           (style_tok_has_pos_prefix(tok + 1, "EIG:") || ll_token_no_real_pos(tok + 1));
}

static int style_is_counted(const style_cfg *cfg, const ll_token *tok) {
    if (cfg->german) return style_tok_has_pos_prefix(tok, style_prefix_de(cfg->kind));
    if (cfg->kind == STYLE_VERB) return style_tok_has_pos_prefix(tok, "VB");
    if (cfg->kind == STYLE_NOUN) return style_tok_has_pos_prefix(tok, "NN");
    return style_tok_has_pos_prefix(tok, "JJ");
}

static int style_is_exception(const style_cfg *cfg, const ll_token *tok, const ll_token *end) {
    if (cfg->german) return style_is_exception_de(cfg->kind, tok, end);
    if (cfg->kind == STYLE_VERB) {
        return style_tok_has_lemma(tok, "be") || style_tok_has_lemma(tok, "have") ||
               style_tok_has_lemma(tok, "do") || style_tok_has_pos_prefix(tok, "IN") ||
               style_tok_has_pos_prefix(tok, "NN");
    }
    if (cfg->kind == STYLE_NOUN) {
        return style_tok_has_pos_prefix(tok, "NNP") || style_tok_has_pos_prefix(tok, "IN") ||
               style_tok_has_pos_prefix(tok, "JJ") || style_tok_has_pos_prefix(tok, "RB") ||
               style_tok_has_pos_prefix(tok, "VB");
    }
    return style_tok_has_pos_prefix(tok, "RB") || style_tok_has_pos_prefix(tok, "IN") ||
           style_tok_has_pos_prefix(tok, "CD") || style_tok_has_pos_prefix(tok, "DT") ||
           style_tok_has_pos_prefix(tok, "NN");
}

static const char *style_added_lemma(const style_cfg *cfg, const ll_token *tok) {
    if (cfg->german) return style_lemma_for_prefix(tok, style_prefix_de(cfg->kind));
    if (cfg->kind == STYLE_VERB) return style_lemma_for_prefix(tok, "VB");
    if (cfg->kind == STYLE_NOUN) return style_lemma_for_prefix(tok, "NN");
    return style_lemma_for_prefix(tok, "JJ");
}

static int style_count_token(const style_cfg *cfg, const ll_token *tok, const ll_token *end,
                             const char **out_lemma) {
    if (style_tok_is_sent_start(tok)) return 0;
    if (ll_native_is_nonword(tok->text)) return 0;
    if (!style_is_counted(cfg, tok) || style_is_exception(cfg, tok, end)) return 0;
    const char *lemma = style_added_lemma(cfg, tok);
    if (!lemma) return 0;
    if (out_lemma) *out_lemma = lemma;
    return 1;
}

static int style_too_often_text_match(ll_language *lang, ll_rule *rule, const char *text,
                                      ll_sentence *sentences, size_t nsent,
                                      ll_rule_match_vec *out) {
    (void)text;
    const style_cfg *cfg = (const style_cfg *)ll_native_rule_data(lang, rule);
    if (!cfg || !sentences) return 0;
    ll_strmap counts;
    ll_strmap_init(&counts);
    for (size_t si = 0; si < nsent; si++) {
        ll_sentence *s = &sentences[si];
        for (size_t ti = 1; ti < s->n_tokens; ti++) {
            const char *lemma = NULL;
            if (!style_count_token(cfg, &s->tokens[ti], s->tokens + s->n_tokens, &lemma)) continue;
            long old = (long)(intptr_t)ll_strmap_get(&counts, lemma);
            if (ll_strmap_put(&counts, lemma, (void *)(intptr_t)(old + 1), NULL) != 0) {
                ll_strmap_free(&counts, NULL);
                return -1;
            }
        }
    }
    long total = 0;
    for (size_t i = 0; i < counts.cap; i++) {
        if (counts.entries[i].used) total += (long)(intptr_t)counts.entries[i].value;
    }
    if (total < 100) {
        ll_strmap_free(&counts, NULL);
        return 0;
    }
    ll_strmap too_often;
    ll_strmap_init(&too_often);
    for (size_t i = 0; i < counts.cap; i++) {
        if (!counts.entries[i].used) continue;
        long count = (long)(intptr_t)counts.entries[i].value;
        int percent = (int)((count * 100.0) / (double)total);
        if (percent >= cfg->min_percent)
            ll_strmap_put(&too_often, counts.entries[i].key, (void *)1, NULL);
    }
    int rc = 0;
    if (too_often.n > 0) {
        for (size_t si = 0; si < nsent && rc == 0; si++) {
            ll_sentence *s = &sentences[si];
            for (size_t ti = 1; ti < s->n_tokens && rc == 0; ti++) {
                const char *lemma = NULL;
                if (!style_count_token(cfg, &s->tokens[ti], s->tokens + s->n_tokens, &lemma)) continue;
                if (!ll_strmap_get(&too_often, lemma)) continue;
                if (ll_native_push_match(out, rule, s->tokens[ti].start, s->tokens[ti].end,
                                         cfg->message, "", NULL, 0) != 0)
                    rc = -1;
            }
        }
    }
    ll_strmap_free(&too_often, NULL);
    ll_strmap_free(&counts, NULL);
    return rc;
}

/* ------------------------------------------------------------------ */
/* Registration                                                       */
/* ------------------------------------------------------------------ */

static int add_style_rules(ll_language *lang, char *err, size_t errsz) {
    readability_cfg *diff = (readability_cfg *)calloc(1, sizeof(*diff));
    readability_cfg *easy = (readability_cfg *)calloc(1, sizeof(*easy));
    style_cfg *verb = (style_cfg *)calloc(1, sizeof(*verb));
    style_cfg *noun = (style_cfg *)calloc(1, sizeof(*noun));
    style_cfg *adj = (style_cfg *)calloc(1, sizeof(*adj));
    if (!diff || !easy || !verb || !noun || !adj) {
        free(diff); free(easy); free(verb); free(noun); free(adj);
        return -1;
    }
    diff->too_easy = 0;
    diff->level = 3;
    easy->too_easy = 1;
    easy->level = 3;
    verb->kind = STYLE_VERB;
    verb->min_percent = 5;
    verb->message =
        "The verb is used more than 5% times of all verbs. It may be better to replace it with a synonym.";
    noun->kind = STYLE_NOUN;
    noun->min_percent = 5;
    noun->message =
        "The noun is used more than 5% times of all nouns. It may be better to replace it with a synonym.";
    adj->kind = STYLE_ADJ;
    adj->min_percent = 5;
    adj->message =
        "The adjective is used more than 5% times of all adjectives. It may be better to replace it with a synonym.";
    if (ll_native_add_rule(lang, "READABILITY_RULE_DIFFICULT", "Readability: Too difficult text",
                           "TEXT_ANALYSIS", "Text Analysis", "style", NULL, 1, 0, NULL,
                           readability_text_match, diff, free, err, errsz) != 0)
        return -1;
    if (ll_native_add_rule(lang, "READABILITY_RULE_SIMPLE", "Readability: Too easy text",
                           "TEXT_ANALYSIS", "Text Analysis", "style", NULL, 1, 0, NULL,
                           readability_text_match, easy, free, err, errsz) != 0)
        return -1;
    if (ll_native_add_rule(lang, "TOO_OFTEN_USED_VERB_EN",
                           "Statistical Style Analysis: Overused Verb", "CREATIVE_WRITING",
                           "Stylistic hints for creative writing", "style", NULL, 1, 0, NULL,
                           style_too_often_text_match, verb, free, err, errsz) != 0)
        return -1;
    if (ll_native_add_rule(lang, "TOO_OFTEN_USED_NOUN_EN",
                           "Statistical Style Analysis: Overused Noun", "CREATIVE_WRITING",
                           "Stylistic hints for creative writing", "style", NULL, 1, 0, NULL,
                           style_too_often_text_match, noun, free, err, errsz) != 0)
        return -1;
    if (ll_native_add_rule(lang, "TOO_OFTEN_USED_ADJECTIVE_EN",
                           "Statistical Style Analysis: Overused Adjective", "CREATIVE_WRITING",
                           "Stylistic hints for creative writing", "style", NULL, 1, 0, NULL,
                           style_too_often_text_match, adj, free, err, errsz) != 0)
        return -1;
    return 0;
}

/* ------------------------------------------------------------------ */
/* AbstractFillerWordsRule (AbstractStatisticStyleRule)               */
/* ------------------------------------------------------------------ */

typedef struct {
    const char *message;
    int min_percent;
    const char *const *words; /* sorted by strcmp */
    size_t n_words;
    /* Optional AbstractFillerWordsRule.isException. */
    int (*is_exception)(const ll_token *tokens, size_t i);
} filler_cfg;

/* PortugueseFillerWordsRule */
static const char *const PT_FILLER_WORDS[] = {
    "abundante", "acrescentou", "acrescidamente", "adição", "agora", "ainda", "algo", "algum",
    "alguma", "algumas", "alguns", "além", "aparecer", "aparentemente", "apenas", "apesar",
    "aproximadamente", "assim", "atrás", "atualmente", "automaticamente", "bem", "bonito",
    "certamente", "certo", "claramente", "claro", "completam", "completamente", "completo",
    "comumente", "consequentemente", "consistentemente", "continuamente", "contra", "contraste",
    "contudo", "cuidado", "curto", "dependendo", "depois", "desigual", "determinado", "deve",
    "dever", "difícil", "direito", "dúvida", "embora", "enquanto", "entanto", "ergo", "especial",
    "estranhamente", "eventualmente", "evidentemente", "expressar", "extremamente", "famoso",
    "feio", "felizmente", "francamente", "frequentemente", "frequência", "fácil", "geralmente",
    "graças", "impressionante", "impronunciável", "incomum", "indizível", "infelizmente",
    "irrelevante", "irrelevantes", "justo", "já", "lento", "longo", "lugares", "maior", "mais",
    "mas", "melhor", "mesmo", "muita", "muitas", "muito", "muitos", "múltipla", "nada", "natural",
    "naturalmente", "natureza", "nehumas", "nenhum", "nenhuma", "nenhuns", "nomeadamente",
    "normalmente", "novo", "nunca", "não", "número", "ocasionalmente", "outra", "outros", "para",
    "parente", "particularmente", "pessoa", "pode", "poderia", "pois", "porque", "portanto",
    "porém", "possivelmente", "possível", "pouca", "poucas", "pouco", "poucos", "precisas",
    "principalmente", "provavelmente", "provável", "prático", "quaisquer", "qualquer", "quase",
    "raramente", "razoavelmente", "realmente", "recentemente", "relativamente", "repente",
    "rápido", "sempre", "sentida", "sentidas", "sentido", "sentidos", "senão", "siga",
    "significativo", "sim", "simples", "simplesmente", "sobre", "sozinho", "suave", "suavemente",
    "substancialmente", "suficientemente", "tipo", "toda", "todas", "todo", "todos", "tornar",
    "tornaram", "tornou", "total", "totalmente", "tudo", "ultrajante", "velho", "verdade", "vez",
    "vezes", "volta", "óbvio",
};

static int pt_filler_is_exception(const ll_token *tokens, size_t i) {
    return strcmp(tokens[i].text, "mas") == 0 && i >= 1 && tokens[i - 1].text &&
           strcmp(tokens[i - 1].text, ",") == 0;
}

static int cmp_word(const void *key, const void *item) {
    return strcmp((const char *)key, *(const char *const *)item);
}

static int is_one_of(const char *s, const char *const *list) {
    for (; *list; list++)
        if (strcmp(s, *list) == 0) return 1;
    return 0;
}

static int filler_text_match(ll_language *lang, ll_rule *rule, const char *text,
                             ll_sentence *sentences, size_t nsent, ll_rule_match_vec *out) {
    (void)text;
    static const char *const opening[] = {"\"", "“", "„", "»", "«", NULL};
    static const char *const ending[] = {"\"", "“", "”", "»", "«", NULL};
    const filler_cfg *cfg = (const filler_cfg *)ll_native_rule_data(lang, rule);
    if (!cfg || !sentences) return 0;
    size_t words = 0, before = out->n;
    int direct_speech = 0;
    for (size_t si = 0; si < nsent; si++) {
        const ll_token *tokens = sentences[si].tokens;
        size_t nt = sentences[si].n_tokens;
        for (size_t i = 1; i < nt; i++) {
            const char *tok = tokens[i].text ? tokens[i].text : "";
            if (!direct_speech && i + 1 < nt && is_one_of(tok, opening) &&
                !tokens[i + 1].whitespace_before) {
                direct_speech = 1;
            } else if (direct_speech && i > 1 && is_one_of(tok, ending) &&
                       !tokens[i].whitespace_before) {
                direct_speech = 0;
            } else if (!direct_speech && !ll_native_is_nonword(tok)) {
                words++;
                if (bsearch(tok, cfg->words, cfg->n_words, sizeof(cfg->words[0]), cmp_word) &&
                    !(cfg->is_exception && cfg->is_exception(tokens, i)) &&
                    ll_native_push_match(out, rule, tokens[i].start, tokens[i].end, cfg->message,
                                         "", NULL, 0) != 0)
                    return -1;
            }
        }
    }
    if (words == 0 || (double)(out->n - before) * 100.0 / (double)words <= cfg->min_percent) {
        /* Not frequent enough: drop the candidates. */
        ll_rule_match_vec dropped = {0};
        dropped.items = (ll_rule_match *)malloc((out->n - before + 1) * sizeof(*dropped.items));
        if (!dropped.items) return -1;
        dropped.n = dropped.cap = out->n - before;
        if (dropped.n > 0)
            memcpy(dropped.items, out->items + before, dropped.n * sizeof(*dropped.items));
        out->n = before;
        ll_rule_match_vec_free(&dropped);
    }
    return 0;
}

static int init_portuguese(ll_language *lang, const char *code, char *err, size_t errsz) {
#define PT_FILLER(msg)                                                              \
    {msg, 8, PT_FILLER_WORDS, sizeof(PT_FILLER_WORDS) / sizeof(PT_FILLER_WORDS[0]), \
     pt_filler_is_exception}
    static const filler_cfg filler_br =
        PT_FILLER("A palavra é classificada como uma palavra de complementação. Delete-a se for "
                  "possível");
    static const filler_cfg filler_pt =
        PT_FILLER("Esta palavra está classificada como de enchimento. Elimine-a se possível.");
#undef PT_FILLER
    static const readability_cfg easy = {1, 3, READABILITY_PT};
    static const readability_cfg difficult = {0, 3, READABILITY_PT};
    int brazil = strcmp(code, "pt-BR") == 0;
    if (ll_native_add_rule(lang, "FILLER_WORDS_PT",
                           brazil ? "Palavras de complementação" : "Palavras de enchimento",
                           "CREATIVE_WRITING", ll_portuguese_category(code, "CREATIVE_WRITING"),
                           "style", NULL, 1, 0, NULL, filler_text_match,
                           (void *)(brazil ? &filler_br : &filler_pt), NULL, err, errsz) != 0 ||
        ll_native_add_rule(lang, "READABILITY_RULE_SIMPLE_PT",
                           "Legibilidade: texto demasiado simples", "TEXT_ANALYSIS",
                           "Análise de Texto", "style", NULL, 1, 0, NULL, readability_text_match,
                           (void *)&easy, NULL, err, errsz) != 0 ||
        ll_native_add_rule(lang, "READABILITY_RULE_DIFFICULT_PT",
                           "Legibilidade: texto demasiado complexo", "TEXT_ANALYSIS",
                           "Análise de Texto", "style", NULL, 1, 0, NULL, readability_text_match,
                           (void *)&difficult, NULL, err, errsz) != 0)
        return -1;
    return 0;
}

static int init_german(ll_language *lang, char *err, size_t errsz) {
    static const char *const cat = "Stiltipps für kreatives Schreiben";
    static const readability_cfg easy = {1, 3, READABILITY_DE};
    static const readability_cfg difficult = {0, 3, READABILITY_DE};
    static const struct {
        const char *id, *name;
        style_cfg cfg;
    } too_often[] = {
        {"TOO_OFTEN_USED_VERB_DE", "Statistische Stilanalyse: Zu häufig genutztes Verb",
         {STYLE_VERB, 5,
          "Das Verb wird häufiger verwendet als 5% aller Verben. Möglicherweise ist es besser es "
          "durch ein Synonym zu ersetzen.", 1}},
        {"TOO_OFTEN_USED_NOUN_DE", "Statistische Stilanalyse: Zu häufig genutztes Substantiv",
         {STYLE_NOUN, 5,
          "Das Substantiv wird häufiger verwendet als 5% aller Substantive. Möglicherweise ist es "
          "besser es durch ein Synonym zu ersetzen.", 1}},
        {"TOO_OFTEN_USED_ADJECTIVE_DE", "Statistische Stilanalyse: Zu häufig genutztes Adjektiv",
         {STYLE_ADJ, 5,
          "Das Adjektiv wird häufiger verwendet als 5% aller Adjektive . Möglicherweise ist es "
          "besser es durch ein Synonym zu ersetzen.", 1}},
    };
    if (ll_native_add_rule(lang, "READABILITY_RULE_SIMPLE_DE", "Lesbarkeit: Zu einfacher Text",
                           "CREATIVE_WRITING", cat, "style", NULL, 1, 0, NULL,
                           readability_text_match, (void *)&easy, NULL, err, errsz) != 0 ||
        ll_native_add_rule(lang, "READABILITY_RULE_DIFFICULT_DE",
                           "Lesbarkeit: Zu schwieriger Text", "CREATIVE_WRITING", cat, "style",
                           NULL, 1, 0, NULL, readability_text_match, (void *)&difficult, NULL, err,
                           errsz) != 0)
        return -1;
    for (size_t i = 0; i < sizeof(too_often) / sizeof(too_often[0]); i++)
        if (ll_native_add_rule(lang, too_often[i].id, too_often[i].name, "CREATIVE_WRITING", cat,
                               "style", NULL, 1, 0, NULL, style_too_often_text_match,
                               (void *)&too_often[i].cfg, NULL, err, errsz) != 0)
            return -1;
    return 0;
}

int ll_style_native_rules_init(ll_language *lang, const char *lang_code, const char *data_dir,
                               char *err, size_t errsz) {
    (void)data_dir;
    if (!lang || !lang_code) return 0;
    if (ll_is_german_code(lang_code)) return init_german(lang, err, errsz);
    if (ll_is_portuguese_code(lang_code)) return init_portuguese(lang, lang_code, err, errsz);
    if (strncmp(lang_code, "en", 2) == 0 && (lang_code[2] == '\0' || lang_code[2] == '-'))
        return add_style_rules(lang, err, errsz);
    return 0;
}
