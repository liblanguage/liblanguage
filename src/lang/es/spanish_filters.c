#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <pcre2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>
#include <time.h>
#include <utf8proc.h>

/* ------------------------------------------------------------------ */
/* Test mode (LanguageTool PatternRuleTest compatibility)             */
/* ------------------------------------------------------------------ */

static _Thread_local int ll_test_mode;

void ll_set_test_mode(int enabled) { ll_test_mode = enabled ? 1 : 0; }
int ll_get_test_mode(void) { return ll_test_mode; }

/* ------------------------------------------------------------------ */
/* Regex helpers                                                      */
/* ------------------------------------------------------------------ */

static pcre2_code *compile_full_pat(const char *pat) {
    if (!pat) return NULL;
    size_t n = strlen(pat);
    char *wrapped = (char *)malloc(n + 16);
    if (!wrapped) return NULL;
    sprintf(wrapped, "\\A(?:%s)\\z", pat);
    int errcode = 0;
    PCRE2_SIZE erroff = 0;
    pcre2_code *code = pcre2_compile((PCRE2_SPTR)wrapped, PCRE2_ZERO_TERMINATED,
                                     PCRE2_UTF | PCRE2_UCP, &errcode, &erroff, NULL);
    free(wrapped);
    if (code) pcre2_jit_compile(code, PCRE2_JIT_COMPLETE);
    return code;
}

static int re_full(pcre2_code *code, const char *s) {
    if (!code || !s) return 0;
    pcre2_match_data *md = pcre2_match_data_create_from_pattern(code, NULL);
    if (!md) return 0;
    int rc = pcre2_match(code, (PCRE2_SPTR)s, strlen(s), 0, 0, md, NULL);
    pcre2_match_data_free(md);
    return rc >= 0;
}

static int tok_pos_matches(const ll_token *tok, pcre2_code *re) {
    if (!tok || !re) return 0;
    for (size_t i = 0; i < tok->n_readings; i++) {
        const char *p = tok->readings[i].pos;
        if (!p) p = "UNKNOWN";
        if (re_full(re, p)) return 1;
    }
    return 0;
}

static const ll_reading *tok_reading_matches(const ll_token *tok, pcre2_code *re) {
    if (!tok || !re) return NULL;
    for (size_t i = 0; i < tok->n_readings; i++) {
        const char *p = tok->readings[i].pos;
        if (!p) p = "UNKNOWN";
        if (re_full(re, p)) return &tok->readings[i];
    }
    return NULL;
}

static int text_matches(const ll_token *tok, pcre2_code *re) {
    if (!tok || !tok->text || !re) return 0;
    return re_full(re, tok->text);
}

/* ------------------------------------------------------------------ */
/* Shared filter regexes                                              */
/* ------------------------------------------------------------------ */

typedef struct {
    pcre2_code *NOM, *NOM_MS, *NOM_FS, *NOM_MP, *NOM_MN, *NOM_FP, *NOM_CS, *NOM_CP;
    pcre2_code *NOM_DET, *_GN_, *_GN_MS, *_GN_FS, *_GN_MP, *_GN_FP, *_GN_CS, *_GN_CP;
    pcre2_code *DET, *DET_CS, *DET_MS, *DET_FS, *DET_MP, *DET_FP;
    pcre2_code *GN_MS, *GN_FS, *GN_MP, *GN_FP, *GN_CP, *GN_CS;
    pcre2_code *ADJECTIU, *ADJECTIU_MS, *ADJECTIU_FS, *ADJECTIU_MP, *ADJECTIU_FP;
    pcre2_code *ADJECTIU_CP, *ADJECTIU_CS, *ADJECTIU_S, *ADJECTIU_P;
    pcre2_code *ADVERBI, *CONJUNCIO, *PUNTUACIO, *LOC_ADV, *ADVERBIS_ACCEPTATS;
    pcre2_code *COORDINACIO_IONI, *KEEP_COUNT, *KEEP_COUNT2, *STOP_COUNT;
    pcre2_code *PREPOSICIONS, *PREPOSICIO_CANVI_NIVELL, *VERB, *GV;
    pcre2_code *conf_MS, *conf_FS, *conf_MP, *conf_FP, *conf_CP, *conf_CS;
    pcre2_code *conf_sel_MS, *conf_sel_FS, *conf_sel_MP, *conf_sel_FP, *conf_sel_CP, *conf_sel_CS;
    pcre2_code *adapt_contractions;
    int adapt_contractions_captures;
} filter_res;

static filter_res FR;
static once_flag FR_ONCE = ONCE_FLAG_INIT;

static void init_filter_res(void) {
    FR.NOM = compile_full_pat("N.*");
    FR.NOM_MS = compile_full_pat("N.MS.*|PI0MS000");
    FR.NOM_FS = compile_full_pat("N.FS.*|PI0FS000");
    FR.NOM_MP = compile_full_pat("N.MP.*");
    FR.NOM_MN = compile_full_pat("N.MN.*");
    FR.NOM_FP = compile_full_pat("N.FP.*");
    FR.NOM_CS = compile_full_pat("N.CS.*");
    FR.NOM_CP = compile_full_pat("N.CP.*");
    FR.NOM_DET = compile_full_pat("N.*|D[NDA0I].*|PI0[MF]S000");
    FR._GN_ = compile_full_pat("_GN_.*");
    FR._GN_MS = compile_full_pat("_GN_MS");
    FR._GN_FS = compile_full_pat("_GN_FS");
    FR._GN_MP = compile_full_pat("_GN_MP");
    FR._GN_FP = compile_full_pat("_GN_FP");
    FR._GN_CS = compile_full_pat("_GN_[MF]S");
    FR._GN_CP = compile_full_pat("_GN_[MF]P");
    FR.DET = compile_full_pat("D[NDAIP].*");
    FR.DET_CS = compile_full_pat("D[NDA0IP]0CS0");
    FR.DET_MS = compile_full_pat("D[NDA0IP]0MS0");
    FR.DET_FS = compile_full_pat("D[NDA0IP]0FS0");
    FR.DET_MP = compile_full_pat("D[NDA0IP]0MP0");
    FR.DET_FP = compile_full_pat("D[NDA0IP]0FP0");
    FR.GN_MS = compile_full_pat("N.[MC][SN].*|A..[MC][SN].*|V.P..SM.?|PX.MS.*|D[NDA0I]0MS0|PI0MS000");
    FR.GN_FS = compile_full_pat("N.[FC][SN].*|A..[FC][SN].*|V.P..SF.?|PX.FS.*|D[NDA0I]0FS0|PI0FS000");
    FR.GN_MP = compile_full_pat("N.[MC][PN].*|A..[MC][PN].*|V.P..PM.?|PX.MP.*|D[NDA0I]0MP0");
    FR.GN_FP = compile_full_pat("N.[FC][PN].*|A..[FC][PN].*|V.P..PF.?|PX.FP.*|D[NDA0I]0FP0");
    FR.GN_CP = compile_full_pat("N.[FMC][PN].*|A..[FMC][PN].*|D[NDA0I]0[FM]P0");
    FR.GN_CS = compile_full_pat("N.[FMC][SN].*|A..[FMC][SN].*|D[NDA0I]0[FM]S0|PI0[MFC]S000");
    FR.ADJECTIU = compile_full_pat("AQ.*|V.P.*|PX.*|.*LOC_ADJ.*");
    FR.ADJECTIU_MS = compile_full_pat("A..[MC][SN].*|V.P..SM.?|PX.MS.*");
    FR.ADJECTIU_FS = compile_full_pat("A..[FC][SN].*|V.P..SF.?|PX.FS.*");
    FR.ADJECTIU_MP = compile_full_pat("A..[MC][PN].*|V.P..PM.?|PX.MP.*");
    FR.ADJECTIU_FP = compile_full_pat("A..[FC][PN].*|V.P..PF.?|PX.FP.*");
    FR.ADJECTIU_CP = compile_full_pat("A..C[PN].*");
    FR.ADJECTIU_CS = compile_full_pat("A..C[SN].*");
    FR.ADJECTIU_S = compile_full_pat("A...[SN].*|V.P..S..?|PX..S.*");
    FR.ADJECTIU_P = compile_full_pat("A...[PN].*|V.P..P..?|PX..P.*");
    FR.ADVERBI = compile_full_pat("R.|.*LOC_ADV.*");
    FR.CONJUNCIO = compile_full_pat("C.|.*LOC_CONJ.*");
    FR.PUNTUACIO = compile_full_pat("_PUNCT");
    FR.LOC_ADV = compile_full_pat(".*LOC_ADV.*");
    FR.ADVERBIS_ACCEPTATS = compile_full_pat("RG_before");
    FR.COORDINACIO_IONI = compile_full_pat("y|e|o|u|ni");
    FR.KEEP_COUNT = compile_full_pat(
        "A.*|N.*|D[NAIDP].*|SPS.*|SP:DA|.*LOC_ADV.*|V.P.*|_PUNCT.*|.*LOC_ADJ.*|PX.*|PI0.S000|UNKNOWN|V.N.{4}");
    FR.KEEP_COUNT2 = compile_full_pat(",|y|e|o|ni|u");
    FR.STOP_COUNT = compile_full_pat(";|lo");
    FR.PREPOSICIONS = compile_full_pat("SP.*");
    FR.PREPOSICIO_CANVI_NIVELL = compile_full_pat("de|del|en|sobre|a|entre|por|con|sin|contra|para");
    FR.VERB = compile_full_pat("V.[^P].*|_GV_");
    FR.GV = compile_full_pat("_GV_");
    FR.conf_MS = compile_full_pat("NC[MC][SN]000|A..[MC][SN].|V.P..SM");
    FR.conf_FS = compile_full_pat("NC[FC][SN]000|A..[FC][SN].|V.P..SF");
    FR.conf_MP = compile_full_pat("NC[MC][PN]000|A..[MC][PN].|V.P..PM");
    FR.conf_FP = compile_full_pat("NC[FC][PN]000|A..[FC][PN].|V.P..PF");
    FR.conf_CP = compile_full_pat("NC[MFC][PN]000|A..[MFC][PN].|V.P..P.");
    FR.conf_CS = compile_full_pat("NC[MFC][SN]000|A..[MFC][SN].|V.P..S.");
    FR.conf_sel_MS = compile_full_pat("[NAPD].+MS.*|V.P..SM");
    FR.conf_sel_MP = compile_full_pat("[NAPD].+MP.*|V.P..PM");
    FR.conf_sel_FS = compile_full_pat("[NAPD].+FS.*|V.P..SF");
    FR.conf_sel_FP = compile_full_pat("[NAPD].+FP.*|V.P..PF");
    FR.conf_sel_CP = compile_full_pat("[NAPD].+CP.*|V.P..P.");
    FR.conf_sel_CS = compile_full_pat("[NAPD].+CS.*|V.P..S.");
    int errcode = 0;
    PCRE2_SIZE erroff = 0;
    FR.adapt_contractions = pcre2_compile((PCRE2_SPTR)"\\b([Aa]|[Dd]e) e(l)\\b",
                                          PCRE2_ZERO_TERMINATED, PCRE2_UTF | PCRE2_UCP,
                                          &errcode, &erroff, NULL);
    if (FR.adapt_contractions) {
        uint32_t cc = 0;
        pcre2_pattern_info(FR.adapt_contractions, PCRE2_INFO_CAPTURECOUNT, &cc);
        FR.adapt_contractions_captures = (int)cc;
    }
}

void ll_spanish_filters_init(void) { call_once(&FR_ONCE, init_filter_res); }

/* ------------------------------------------------------------------ */
/* Small string helpers                                               */
/* ------------------------------------------------------------------ */

static char *replace_all_str(const char *s, const char *from, const char *to) {
    if (!s) return strdup("");
    if (!from || !*from) return strdup(s);
    size_t fl = strlen(from), tl = strlen(to);
    size_t count = 0;
    const char *p = s;
    while ((p = strstr(p, from)) != NULL) {
        count++;
        p += fl;
    }
    if (count == 0) return strdup(s);
    size_t sl = strlen(s);
    char *out = (char *)malloc(sl + count * (tl > fl ? tl - fl : 0) + 1);
    if (!out) return NULL;
    size_t o = 0;
    p = s;
    for (;;) {
        const char *q = strstr(p, from);
        if (!q) break;
        size_t n = (size_t)(q - p);
        memcpy(out + o, p, n);
        o += n;
        memcpy(out + o, to, tl);
        o += tl;
        p = q + fl;
    }
    strcpy(out + o, p);
    return out;
}

static int str_has_diacritics(const char *s) {
    if (!s || !*s) return 0;
    utf8proc_uint8_t *out = NULL;
    utf8proc_ssize_t n = utf8proc_map((const utf8proc_uint8_t *)s, (utf8proc_ssize_t)strlen(s), &out,
                                      (utf8proc_option_t)(UTF8PROC_STABLE | UTF8PROC_DECOMPOSE));
    if (n < 0 || !out) {
        free(out);
        return 0;
    }
    int found = 0;
    for (utf8proc_ssize_t i = 0; i < n;) {
        utf8proc_int32_t cp = 0;
        utf8proc_ssize_t k = utf8proc_iterate(out + i, n - i, &cp);
        if (k <= 0) break;
        if (cp >= 0x0300 && cp <= 0x036F) {
            found = 1;
            break;
        }
        i += k;
    }
    free(out);
    return found;
}

static int is_punct_or_symbol(const char *s) {
    if (!s || !*s) return 0;
    uint32_t cp;
    size_t n = ll_utf8_decode(s, &cp);
    if (n == 0 || s[n] != '\0') return 0;
    if (cp == '\'') return 1;
    utf8proc_category_t cat = utf8proc_category((utf8proc_int32_t)cp);
    switch (cat) {
        case UTF8PROC_CATEGORY_PC: case UTF8PROC_CATEGORY_PD: case UTF8PROC_CATEGORY_PS:
        case UTF8PROC_CATEGORY_PE: case UTF8PROC_CATEGORY_PI: case UTF8PROC_CATEGORY_PF:
        case UTF8PROC_CATEGORY_PO:
        case UTF8PROC_CATEGORY_SM: case UTF8PROC_CATEGORY_SC: case UTF8PROC_CATEGORY_SK:
        case UTF8PROC_CATEGORY_SO:
            return 1;
        default:
            return 0;
    }
}

static size_t prev_codepoint_start(const char *text, size_t pos) {
    if (pos == 0) return 0;
    size_t p = pos - 1;
    while (p > 0 && ((unsigned char)text[p] & 0xC0) == 0x80) p--;
    return p;
}

static void rm_set_suggestions(ll_rule_match *rm, ll_strvec *v) {
    for (size_t i = 0; i < rm->n_suggestions; i++) free(rm->suggestions[i]);
    free(rm->suggestions);
    rm->suggestions = v->items;
    rm->n_suggestions = v->n;
    v->items = NULL;
    v->n = v->cap = 0;
}

/* ------------------------------------------------------------------ */
/* ConfusionCheckFilter                                               */
/* ------------------------------------------------------------------ */

typedef struct ll_confusion_entry {
    char *replacement;
    ll_strvec postags;
} ll_confusion_entry;

static void confusion_entry_free(void *p) {
    ll_confusion_entry *e = (ll_confusion_entry *)p;
    if (!e) return;
    free(e->replacement);
    ll_strvec_free(&e->postags);
    free(e);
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

int ll_spanish_filters_load_language(ll_language *lang, const char *data_dir, char *err, size_t errsz) {
    ll_spanish_filters_init();
    memset(&lang->confusions, 0, sizeof(lang->confusions));
    ll_strmap_init(&lang->confusions);
    char *path = path_join(data_dir, "confusion_pairs.txt");
    if (!path) {
        ll_set_error(err, errsz, "out of memory");
        return -1;
    }
    char *content = NULL;
    if (ll_read_file(path, &content, NULL, err, errsz) != 0) {
        free(path);
        return -1;
    }
    free(path);
    char *saveptr = NULL;
    for (char *line = strtok_r(content, "\n", &saveptr); line; line = strtok_r(NULL, "\n", &saveptr)) {
        while (*line && isspace((unsigned char)*line)) line++;
        size_t l = strlen(line);
        while (l > 0 && isspace((unsigned char)line[l - 1])) line[--l] = '\0';
        if (!*line || *line == '#') continue;
        char *s1 = strchr(line, ';');
        if (!s1) continue;
        char *s2 = strchr(s1 + 1, ';');
        if (!s2 || strchr(s2 + 1, ';')) continue;
        *s1 = '\0';
        *s2 = '\0';
        const char *form = line;
        const char *replacement = s1 + 1;
        const char *postag = s2 + 1;
        if (!*form || !*replacement || !*postag) continue;
        ll_confusion_entry *e = (ll_confusion_entry *)ll_strmap_get(&lang->confusions, form);
        if (!e) {
            e = (ll_confusion_entry *)calloc(1, sizeof(ll_confusion_entry));
            if (!e) break;
            e->replacement = strdup(replacement);
            if (ll_strmap_put(&lang->confusions, form, e, confusion_entry_free) != 0) {
                confusion_entry_free(e);
                break;
            }
        }
        ll_strvec_push(&e->postags, postag);
    }
    free(content);
    return 0;
}

void ll_spanish_filters_free_language(ll_language *lang) {
    if (!lang) return;
    ll_strmap_free(&lang->confusions, confusion_entry_free);
}

/* RuleFilter.getPosition: returns index relative to patternTokens slice, or -1. */
static int filter_get_position(const char *from_str, const ll_token *tokens, int n_tokens,
                               const ll_raw_match *m, const ll_rule_match *rm) {
    if (!from_str) return -1;
    int slice_len = m->last_match - m->first_match + 1;
    if (slice_len < 0) return -1;
    int i;
    if (strncmp(from_str, "marker", 6) == 0) {
        i = 0;
        while (i < slice_len) {
            int idx = m->first_match + i;
            if (idx < 0 || idx >= n_tokens) break;
            const ll_token *t = &tokens[idx];
            if (t->sent_start || t->start < rm->from)
                i++;
            else
                break;
        }
        i++;
        if (strlen(from_str) > 6) i += atoi(from_str + 6);
    } else {
        i = atoi(from_str);
    }
    if (i < 1 || i > slice_len) return -1;
    return i - 1;
}

/* ------------------------------------------------------------------ */
/* ConfusionCheckFilter implementation                                */
/* ------------------------------------------------------------------ */

static int filter_confusion_check(const ll_token *tokens, int n_tokens, const ll_raw_match *m,
                                  ll_rule_match *rm, ll_language *lang, const ll_filter_args *a) {
    const char *postag = ll_filter_arg(a, "postag");
    const char *form = ll_filter_arg(a, "form");
    const char *gfrom = ll_filter_arg(a, "gendernumberFrom");
    if (!postag || !form) return 0;
    pcre2_code *postag_re = compile_full_pat(postag);
    if (!postag_re) return 0;
    int is_all_upper = ll_is_all_uppercase(form);
    int is_cap = ll_is_capitalized_word(form);
    char *form_lower = ll_utf8_tolower(form);
    if (!form_lower) {
        pcre2_code_free(postag_re);
        return 0;
    }
    pcre2_code *desired = NULL;
    int slice_len = m->last_match - m->first_match + 1;
    if (gfrom) {
        int idx = atoi(gfrom);
        if (idx < 1 || idx > slice_len || m->first_match + idx - 1 >= n_tokens) {
            free(form_lower);
            pcre2_code_free(postag_re);
            return 0;
        }
        const ll_token *atr = &tokens[m->first_match + idx - 1];
        if (tok_pos_matches(atr, FR.conf_sel_MS)) desired = FR.conf_MS;
        else if (tok_pos_matches(atr, FR.conf_sel_MP)) desired = FR.conf_MP;
        else if (tok_pos_matches(atr, FR.conf_sel_FS)) desired = FR.conf_FS;
        else if (tok_pos_matches(atr, FR.conf_sel_FP)) desired = FR.conf_FP;
        else if (tok_pos_matches(atr, FR.conf_sel_CP)) desired = FR.conf_CP;
        else if (tok_pos_matches(atr, FR.conf_sel_CS)) desired = FR.conf_CS;
    }
    ll_confusion_entry *e = (ll_confusion_entry *)ll_strmap_get(&lang->confusions, form_lower);
    char *replacement = NULL;
    if (e) {
        int matches = 0;
        for (size_t i = 0; i < e->postags.n; i++) {
            if (re_full(postag_re, e->postags.items[i])) {
                matches = 1;
                break;
            }
        }
        if (matches) {
            if (desired) {
                if (e->postags.n > 0 && re_full(desired, e->postags.items[0]))
                    replacement = strdup(e->replacement);
            } else if (!gfrom) {
                replacement = strdup(e->replacement);
            }
        }
    }
    pcre2_code_free(postag_re);
    if (!replacement) {
        free(form_lower);
        return 0;
    }
    int keep_tilde_msg = str_has_diacritics(replacement) && !str_has_diacritics(form_lower);
    if (!keep_tilde_msg) {
        char *nm = replace_all_str(rm->message ? rm->message : "",
                                   "se escribe con tilde", "se escribe de otra manera");
        if (nm) {
            free(rm->message);
            rm->message = nm;
        }
    }
    if (is_all_upper) {
        char *u = ll_utf8_toupper(replacement);
        free(replacement);
        replacement = u;
    }
    if (is_cap) {
        char *u = ll_utf8_upper_first(replacement);
        free(replacement);
        replacement = u;
    }
    if (!replacement) replacement = strdup("");
    char *sugg = (rm->n_suggestions > 0 && rm->suggestions[0]) ? strdup(rm->suggestions[0])
                                                                 : strdup("");
    char *tmp = replace_all_str(sugg, "{suggestion}", replacement);
    free(sugg);
    sugg = tmp;
    char *cap = ll_utf8_upper_first(replacement);
    tmp = replace_all_str(sugg, "{Suggestion}", cap ? cap : "");
    free(sugg);
    sugg = tmp;
    char *up = ll_utf8_toupper(replacement);
    tmp = replace_all_str(sugg, "{SUGGESTION}", up ? up : "");
    free(sugg);
    sugg = tmp;
    free(cap);
    free(up);
    ll_strvec v = {0};
    ll_strvec_push_owned(&v, sugg ? sugg : strdup(""));
    rm_set_suggestions(rm, &v);
    free(replacement);
    free(form_lower);
    return 1;
}

/* ------------------------------------------------------------------ */
/* PostponedAdjectiveConcordanceFilter                                */
/* ------------------------------------------------------------------ */

#define PA_PM(tokens, n, idx, re) (((idx) >= 0 && (idx) < (n)) ? tok_pos_matches(&(tokens)[(idx)], (re)) : 0)
#define PA_TXT(tokens, n, idx, re) (((idx) >= 0 && (idx) < (n)) ? text_matches(&(tokens)[(idx)], (re)) : 0)

typedef struct {
    int adv, conj, punct;
} pa_state;

static void pa_init_state(pa_state *st) {
    st->adv = 0;
    st->conj = 0;
    st->punct = 0;
}

static void pa_update_state(pa_state *st, const ll_token *tok) {
    if (tok_pos_matches(tok, FR.NOM) || tok_pos_matches(tok, FR.ADJECTIU)) {
        pa_init_state(st);
        return;
    }
    st->adv |= tok_pos_matches(tok, FR.ADVERBI);
    st->conj |= tok_pos_matches(tok, FR.CONJUNCIO);
    st->punct |= (tok_pos_matches(tok, FR.PUNTUACIO) || (tok->text && strcmp(tok->text, ",") == 0));
}

static int pa_keep_counting(const ll_token *tokens, int n_tokens, int idx, pa_state *st) {
    if (idx < 0 || idx >= n_tokens) return 0;
    const ll_token *t = &tokens[idx];
    if ((st->adv && st->conj) || (st->adv && st->punct) || (st->conj && st->punct) ||
        (st->punct && tok_pos_matches(t, FR.PUNTUACIO)))
        return 0;
    int keep = tok_pos_matches(t, FR.KEEP_COUNT) || text_matches(t, FR.KEEP_COUNT2) ||
               tok_pos_matches(t, FR.ADVERBIS_ACCEPTATS);
    if (keep && text_matches(t, FR.STOP_COUNT)) keep = 0;
    if (keep && tok_pos_matches(t, FR.GV) && !tok_pos_matches(t, FR._GN_)) keep = 0;
    return keep;
}

static void synth_with_tag_regex(const ll_synth_dict *synth, const char *lemma,
                                 const char *tag_pat, ll_strvec *out) {
    if (!synth || !lemma || !*lemma) return;
    char *lemma_buf = NULL;
    const char *use_lemma = lemma;
    const char *after = NULL;
    if (tag_pat && tag_pat[0] == 'V') {
        const char *sp = strchr(lemma, ' ');
        if (sp && sp != lemma && sp[1]) {
            lemma_buf = strndup(lemma, (size_t)(sp - lemma));
            if (!lemma_buf) return;
            use_lemma = lemma_buf;
            after = sp + 1;
        }
    }
    pcre2_code *code = compile_full_pat(tag_pat);
    if (!code) {
        free(lemma_buf);
        return;
    }
    ll_strvec tmp = {0};
    for (size_t t = 0; t < synth->n_tags; t++) {
        if (re_full(code, synth->tags[t])) ll_synth_lookup(synth, use_lemma, synth->tags[t], &tmp);
    }
    pcre2_code_free(code);
    free(lemma_buf);
    if (after) {
        for (size_t i = 0; i < tmp.n; i++) {
            size_t sl = strlen(tmp.items[i]);
            size_t al = strlen(after);
            char *ns = (char *)malloc(sl + 1 + al + 1);
            if (ns) {
                memcpy(ns, tmp.items[i], sl);
                ns[sl] = ' ';
                memcpy(ns + sl + 1, after, al + 1);
                ll_strvec_push_owned(out, ns);
            }
        }
        ll_strvec_free(&tmp);
    } else {
        for (size_t i = 0; i < tmp.n; i++) {
            ll_strvec_push_owned(out, tmp.items[i]);
            tmp.items[i] = NULL;
        }
        ll_strvec_free(&tmp);
    }
}

static void strvec_remove_first(ll_strvec *v, const char *s) {
    for (size_t i = 0; i < v->n; i++) {
        if (strcmp(v->items[i], s) == 0) {
            free(v->items[i]);
            for (size_t k = i + 1; k < v->n; k++) v->items[k - 1] = v->items[k];
            v->n--;
            return;
        }
    }
}

static int filter_postponed_adj(const ll_token *tokens, int n_tokens, const ll_raw_match *m,
                                ll_rule_match *rm, ll_language *lang, const ll_filter_args *a) {
    int add_comma = 0;
    const char *ac = ll_filter_arg(a, "addComma");
    if (ac && strcasecmp(ac, "true") == 0) add_comma = 1;
    const int max_levels = 4;
    int i = m->first_match;
    if (i < 0 || i >= n_tokens) return 0;
    int j;
    int is_plural = 1;
    int is_prev_noun = 0;
    pcre2_code *subst = NULL, *gn = NULL, *adj = NULL;
    int can_ms = 0, can_fs = 0, can_mp = 0, can_fp = 0, can_p = 0;
    int cNt[4] = {0}, cNMS[4] = {0}, cNFS[4] = {0}, cNMP[4] = {0}, cNMN[4] = {0};
    int cNFP[4] = {0}, cNCS[4] = {0}, cNCP[4] = {0};
    int cDMS[4] = {0}, cDFS[4] = {0}, cDMP[4] = {0}, cDFP[4] = {0};
    int cN[4] = {0}, cD[4] = {0};
    int level = 0;
    pa_state st;
    pa_init_state(&st);
    j = 1;
    while (i - j > 0 && pa_keep_counting(tokens, n_tokens, i - j, &st) && level < max_levels) {
        int idx = i - j;
        if (!is_prev_noun) {
            if (PA_PM(tokens, n_tokens, idx, FR.NOM) ||
                (idx - 1 > 0 && !PA_PM(tokens, n_tokens, idx, FR.NOM) &&
                 PA_PM(tokens, n_tokens, idx, FR.ADJECTIU) &&
                 PA_PM(tokens, n_tokens, idx - 1, FR.DET))) {
                if (PA_PM(tokens, n_tokens, idx, FR._GN_MS)) { cNMS[level]++; can_ms = 1; }
                if (PA_PM(tokens, n_tokens, idx, FR._GN_FS)) { cNFS[level]++; can_fs = 1; }
                if (PA_PM(tokens, n_tokens, idx, FR._GN_MP)) { cNMP[level]++; can_mp = 1; }
                if (PA_PM(tokens, n_tokens, idx, FR._GN_FP)) { cNFP[level]++; can_fp = 1; }
            }
            if (!PA_PM(tokens, n_tokens, idx, FR._GN_)) {
                if (PA_PM(tokens, n_tokens, idx, FR.NOM_MS)) { cNMS[level]++; can_ms = 1; }
                else if (PA_PM(tokens, n_tokens, idx, FR.NOM_FS)) { cNFS[level]++; can_fs = 1; }
                else if (PA_PM(tokens, n_tokens, idx, FR.NOM_MP)) { cNMP[level]++; can_mp = 1; }
                else if (PA_PM(tokens, n_tokens, idx, FR.NOM_MN)) { cNMN[level]++; can_ms = 1; can_mp = 1; }
                else if (PA_PM(tokens, n_tokens, idx, FR.NOM_FP)) { cNFP[level]++; can_fp = 1; }
                else if (PA_PM(tokens, n_tokens, idx, FR.NOM_CS)) { cNCS[level]++; can_ms = 1; can_fs = 1; }
                else if (PA_PM(tokens, n_tokens, idx, FR.NOM_CP)) { cNCP[level]++; can_fp = 1; can_mp = 1; }
            }
        }
        if (PA_PM(tokens, n_tokens, idx, FR.NOM)) {
            cNt[level]++;
            is_prev_noun = 1;
        } else {
            is_prev_noun = 0;
        }
        if (PA_PM(tokens, n_tokens, idx, FR.DET_CS)) {
            if (PA_PM(tokens, n_tokens, idx + 1, FR.NOM_MS)) { cDMS[level]++; can_ms = 1; }
            if (PA_PM(tokens, n_tokens, idx + 1, FR.NOM_FS)) { cDFS[level]++; can_fs = 1; }
        }
        if (!PA_PM(tokens, n_tokens, idx, FR.ADVERBI)) {
            if (PA_PM(tokens, n_tokens, idx, FR.DET_MS)) { cDMS[level]++; can_ms = 1; }
            if (PA_PM(tokens, n_tokens, idx, FR.DET_FS)) { cDFS[level]++; can_fs = 1; }
            if (PA_PM(tokens, n_tokens, idx, FR.DET_MP)) { cDMP[level]++; can_mp = 1; }
            if (PA_PM(tokens, n_tokens, idx, FR.DET_FP)) { cDFP[level]++; can_fp = 1; }
        }
        if (idx > 0) {
            if (PA_TXT(tokens, n_tokens, idx, FR.PREPOSICIO_CANVI_NIVELL) &&
                !PA_TXT(tokens, n_tokens, idx - 1, FR.COORDINACIO_IONI) &&
                !PA_PM(tokens, n_tokens, idx + 1, FR.ADVERBI)) {
                level++;
            }
        }
        if (level > 0 && PA_TXT(tokens, n_tokens, idx, FR.COORDINACIO_IONI)) {
            int k = 1;
            while (k < 4 && idx - k > 0 &&
                   (PA_PM(tokens, n_tokens, idx - k, FR.KEEP_COUNT) ||
                    PA_TXT(tokens, n_tokens, idx - k, FR.KEEP_COUNT2) ||
                    PA_PM(tokens, n_tokens, idx - k, FR.ADVERBIS_ACCEPTATS)) &&
                   !PA_TXT(tokens, n_tokens, idx - k, FR.STOP_COUNT)) {
                if (PA_PM(tokens, n_tokens, idx - k, FR.PREPOSICIONS)) {
                    j = j + k;
                    break;
                }
                k++;
            }
        }
        pa_update_state(&st, &tokens[idx]);
        j++;
    }
    level++;
    if (level > max_levels) level = max_levels;
    int cNtotal = 0, cDtotal = 0;
    for (j = 0; j < level; j++) {
        cN[j] = cNMS[j] + cNFS[j] + cNMP[j] + cNFP[j] + cNCS[j] + cNCP[j] + cNMN[j];
        cD[j] = cDMS[j] + cDFS[j] + cDMP[j] + cDFP[j];
        cNtotal += cN[j];
        cDtotal += cD[j];
        if (PA_PM(tokens, n_tokens, i, FR.ADJECTIU_MP) && (cN[j] > 1 || cD[j] > 1) &&
            (cNMS[j] + cNMN[j] + cNMP[j] + cNCS[j] + cNCP[j] + cDMS[j] + cDMP[j]) > 0 &&
            (cNFS[j] + cNFP[j] <= cNt[j]))
            return 0;
        if (PA_PM(tokens, n_tokens, i, FR.ADJECTIU_FP) && (cN[j] > 1 || cD[j] > 1) &&
            ((cNMS[j] + cNMP[j] + cNMN[j] + cDMS[j] + cDMP[j]) == 0 ||
             (cNt[j] > 0 && cNFS[j] + cNFP[j] >= cNt[j])))
            return 0;
        if (cN[j] + cD[j] > 0) {
            is_plural = is_plural && cD[j] > 1;
            can_p = can_p || cN[j] > 1;
        }
    }
    if (i - 2 > 0 && cNMP[0] + cNFP[0] + cNCP[0] > 0 && tokens[i - 2].text &&
        strcmp(tokens[i - 2].text, ",") == 0)
        is_plural = 1;
    if (cNtotal == 0 && cDtotal == 0) return 0;
    if (PA_PM(tokens, n_tokens, i, FR.ADJECTIU_CS)) {
        subst = FR.GN_CS; adj = FR.ADJECTIU_S; gn = FR._GN_CS;
    } else if (PA_PM(tokens, n_tokens, i, FR.ADJECTIU_CP)) {
        subst = FR.GN_CP; adj = FR.ADJECTIU_P; gn = FR._GN_CP;
    } else if (PA_PM(tokens, n_tokens, i, FR.ADJECTIU_MS)) {
        subst = FR.GN_MS; adj = FR.ADJECTIU_MS; gn = FR._GN_MS;
    } else if (PA_PM(tokens, n_tokens, i, FR.ADJECTIU_FS)) {
        subst = FR.GN_FS; adj = FR.ADJECTIU_FS; gn = FR._GN_FS;
    } else if (PA_PM(tokens, n_tokens, i, FR.ADJECTIU_MP)) {
        subst = FR.GN_MP; adj = FR.ADJECTIU_MP; gn = FR._GN_MP;
    } else if (PA_PM(tokens, n_tokens, i, FR.ADJECTIU_FP)) {
        subst = FR.GN_FP; adj = FR.ADJECTIU_FP; gn = FR._GN_FP;
    }
    if (!subst || !gn || !adj) return 0;
    j = 1;
    int keep_count = 1;
    while (i - j > 0 && keep_count) {
        int idx = i - j;
        if (PA_PM(tokens, n_tokens, idx, FR.NOM_DET) && PA_PM(tokens, n_tokens, idx, gn)) return 0;
        if (!PA_PM(tokens, n_tokens, idx, FR._GN_) && PA_PM(tokens, n_tokens, idx, subst)) return 0;
        keep_count = !PA_PM(tokens, n_tokens, idx, FR.NOM_DET);
        j++;
    }
    int necessary =
        (PA_PM(tokens, n_tokens, i - 1, FR.NOM) && !PA_PM(tokens, n_tokens, i - 1, subst)) ||
        (PA_PM(tokens, n_tokens, i - 1, FR.ADJECTIU) && !PA_PM(tokens, n_tokens, i - 1, gn)) ||
        (PA_PM(tokens, n_tokens, i - 1, FR.ADJECTIU) && !PA_PM(tokens, n_tokens, i - 1, adj)) ||
        (i > 2 && PA_PM(tokens, n_tokens, i - 1, FR.ADVERBIS_ACCEPTATS) &&
         !PA_PM(tokens, n_tokens, i - 2, FR.VERB) && !PA_PM(tokens, n_tokens, i - 2, FR.PREPOSICIONS)) ||
        (i > 3 && PA_PM(tokens, n_tokens, i - 1, FR.LOC_ADV) &&
         PA_PM(tokens, n_tokens, i - 2, FR.LOC_ADV) && !PA_PM(tokens, n_tokens, i - 3, FR.VERB) &&
         !PA_PM(tokens, n_tokens, i - 3, FR.PREPOSICIONS));
    if (!necessary) return 0;
    if (!(is_plural && PA_PM(tokens, n_tokens, i, FR.ADJECTIU_S))) {
        j = 1;
        pa_init_state(&st);
        while (i - j > 0 && pa_keep_counting(tokens, n_tokens, i - j, &st) && (level > 1 || j < 4)) {
            int idx = i - j;
            if (!PA_PM(tokens, n_tokens, idx, FR._GN_) && PA_PM(tokens, n_tokens, idx, FR.NOM_DET) &&
                PA_PM(tokens, n_tokens, idx, subst))
                return 0;
            if (PA_PM(tokens, n_tokens, idx, gn)) return 0;
            pa_update_state(&st, &tokens[idx]);
            j++;
        }
    }
    const ll_synth_dict *synth = &lang->synth;
    ll_strvec suggestions = {0};
    const ll_reading *at = tok_reading_matches(&tokens[i], FR.ADJECTIU_CS);
    if (at) synth_with_tag_regex(synth, at->lemma, "A..CP.", &suggestions);
    if (suggestions.n == 0) {
        at = tok_reading_matches(&tokens[i], FR.ADJECTIU_CP);
        if (at) synth_with_tag_regex(synth, at->lemma, "A..CS.", &suggestions);
    }
    if (suggestions.n == 0 && is_plural) {
        at = tok_reading_matches(&tokens[i], FR.ADJECTIU_P);
        if (at) synth_with_tag_regex(synth, at->lemma, "A...P.|V.P..P.|PX..P.*", &suggestions);
    }
    at = tok_reading_matches(&tokens[i], FR.ADJECTIU);
    if (at && suggestions.n == 0) {
        if (can_ms && !is_plural)
            synth_with_tag_regex(synth, at->lemma, "A..MS.|V.P..SM|PX.MS.*", &suggestions);
        if (can_fs && !is_plural)
            synth_with_tag_regex(synth, at->lemma, "A..FS.|V.P..SF|PX.FS.*", &suggestions);
        if (can_mp) synth_with_tag_regex(synth, at->lemma, "A..MP.|V.P..PM|PX.MP.*", &suggestions);
        if (can_fp) synth_with_tag_regex(synth, at->lemma, "A..FP.|V.P..PF|PX.FP.*", &suggestions);
        if (can_ms && (is_plural || can_p))
            synth_with_tag_regex(synth, at->lemma, "A..MP.|V.P..PM|PX.MP.*", &suggestions);
        if (can_fs && !can_ms && (is_plural || can_p))
            synth_with_tag_regex(synth, at->lemma, "A..FP.|V.P..PF|PX.FP.*", &suggestions);
    }
    char *lower_tok = ll_utf8_tolower(tokens[i].text);
    if (lower_tok) {
        strvec_remove_first(&suggestions, lower_tok);
        free(lower_tok);
    }
    if (suggestions.n == 0) {
        ll_strvec_free(&suggestions);
        return 0;
    }
    ll_strvec definitive = {0};
    if (add_comma) {
        size_t tl = strlen(tokens[i].text);
        char *c = (char *)malloc(tl + 3);
        if (c) {
            c[0] = ',';
            c[1] = ' ';
            memcpy(c + 2, tokens[i].text, tl + 1);
            ll_strvec_push_owned(&definitive, c);
        }
        for (size_t k = 0; k < suggestions.n; k++) {
            size_t sl = strlen(suggestions.items[k]);
            char *s = (char *)malloc(sl + 2);
            if (s) {
                s[0] = ' ';
                memcpy(s + 1, suggestions.items[k], sl + 1);
                ll_strvec_push_owned(&definitive, s);
            }
        }
        if (rm->from > 0) rm->from--;
    } else {
        for (size_t k = 0; k < suggestions.n; k++) {
            int dup = 0;
            for (size_t d = 0; d < definitive.n; d++)
                if (strcmp(definitive.items[d], suggestions.items[k]) == 0) {
                    dup = 1;
                    break;
                }
            if (!dup) ll_strvec_push(&definitive, suggestions.items[k]);
        }
    }
    /* distinct preserving order */
    if (add_comma) {
        size_t w = 0;
        for (size_t k = 0; k < definitive.n; k++) {
            int dup = 0;
            for (size_t d = 0; d < w; d++)
                if (strcmp(definitive.items[d], definitive.items[k]) == 0) {
                    dup = 1;
                    break;
                }
            if (dup) {
                free(definitive.items[k]);
            } else {
                definitive.items[w++] = definitive.items[k];
            }
        }
        definitive.n = w;
    }
    ll_strvec_free(&suggestions);
    rm_set_suggestions(rm, &definitive);
    return 1;
}

/* ------------------------------------------------------------------ */
/* AddCommasFilter                                                    */
/* ------------------------------------------------------------------ */

static int filter_add_commas(const ll_token *tokens, int n_tokens, const ll_rule_match *rm_in,
                             ll_rule_match *rm, const char *text, const ll_filter_args *a) {
    const char *ss = ll_filter_arg(a, "suggestSemicolon");
    int suggest_semicolon = ss && strcasecmp(ss, "true") == 0;
    int postag_from = 1;
    while (postag_from < n_tokens && tokens[postag_from].start < rm_in->from) postag_from++;
    int postag_to = postag_from;
    while (postag_to < n_tokens && tokens[postag_to].end < rm_in->to) postag_to++;
    if (postag_from >= n_tokens) return 0;
    int before_ok = (postag_from == 1) || is_punct_or_symbol(tokens[postag_from - 1].text) ||
                    ll_is_capitalized_word(tokens[postag_from].text);
    int after_ok = !(postag_to + 1 > n_tokens - 1) && postag_to + 1 < n_tokens &&
                   is_punct_or_symbol(tokens[postag_to + 1].text) &&
                   !(tokens[postag_to + 1].whitespace_before &&
                     strcmp(tokens[postag_to + 1].text, "«") == 0) &&
                   !(tokens[postag_to + 1].whitespace_before &&
                     (strcmp(tokens[postag_to + 1].text, "“") == 0 ||
                      strcmp(tokens[postag_to + 1].text, "\"") == 0 ||
                      strcmp(tokens[postag_to + 1].text, "‘") == 0 ||
                      strcmp(tokens[postag_to + 1].text, "'") == 0 ||
                      strcmp(tokens[postag_to + 1].text, "„") == 0 ||
                      strcmp(tokens[postag_to + 1].text, "¿") == 0 ||
                      strcmp(tokens[postag_to + 1].text, "¡") == 0));
    if (before_ok && after_ok) return 0;
    size_t mfrom = rm_in->from, mto = rm_in->to;
    if (mfrom > mto) mfrom = mto;
    size_t mlen = mto - mfrom;
    char *matched_text = (char *)malloc(mlen + 1);
    if (!matched_text) return 0;
    if (text) memcpy(matched_text, text + mfrom, mlen);
    else matched_text[0] = '\0';
    matched_text[mlen] = '\0';
    size_t new_from = rm_in->from, new_to = rm_in->to;
    ll_strvec sugg = {0};
    if (suggest_semicolon && postag_from > 0 && tokens[postag_from - 1].text &&
        strcmp(tokens[postag_from - 1].text, ",") == 0 && !after_ok) {
        new_from = tokens[postag_from - 1].start;
        new_to = tokens[postag_to].end;
        size_t l1 = mlen + 4;
        char *s1 = (char *)malloc(l1);
        if (s1) {
            snprintf(s1, l1, "; %s,", matched_text);
            ll_strvec_push_owned(&sugg, s1);
        }
        size_t l2 = mlen + 4;
        char *s2 = (char *)malloc(l2);
        if (s2) {
            snprintf(s2, l2, ", %s,", matched_text);
            ll_strvec_push_owned(&sugg, s2);
        }
    } else if (before_ok && !after_ok) {
        new_from = tokens[postag_to].start;
        new_to = rm_in->to;
        size_t tl = strlen(tokens[postag_to].text);
        char *s = (char *)malloc(tl + 2);
        if (s) {
            memcpy(s, tokens[postag_to].text, tl);
            s[tl] = ',';
            s[tl + 1] = '\0';
            ll_strvec_push_owned(&sugg, s);
        }
    } else if (!before_ok && after_ok) {
        size_t start = tokens[postag_from].start;
        if (tokens[postag_from].whitespace_before && start > 0)
            start = prev_codepoint_start(text ? text : "", start);
        new_from = start;
        new_to = tokens[postag_from].end;
        size_t tl = strlen(tokens[postag_from].text);
        char *s = (char *)malloc(tl + 3);
        if (s) {
            s[0] = ',';
            s[1] = ' ';
            memcpy(s + 2, tokens[postag_from].text, tl + 1);
            ll_strvec_push_owned(&sugg, s);
        }
    } else {
        size_t start = tokens[postag_from].start;
        if (tokens[postag_from].whitespace_before && start > 0)
            start = prev_codepoint_start(text ? text : "", start);
        new_from = start;
        new_to = tokens[postag_to].end;
        size_t l = mlen + 4;
        char *s = (char *)malloc(l);
        if (s) {
            snprintf(s, l, ", %s,", matched_text);
            ll_strvec_push_owned(&sugg, s);
        }
    }
    free(matched_text);
    rm->from = new_from;
    rm->to = new_to;
    rm_set_suggestions(rm, &sugg);
    return 1;
}

/* ------------------------------------------------------------------ */
/* ApostropheTypeFilter                                               */
/* ------------------------------------------------------------------ */

static int filter_apostrophe_type(const ll_token *tokens, int n_tokens, const ll_raw_match *m,
                                  const ll_rule_match *rm, const ll_filter_args *a) {
    const char *word_from = ll_filter_arg(a, "wordFrom");
    const char *has_t = ll_filter_arg(a, "hasTypographicalApostrophe");
    if (!word_from || !has_t) return 0;
    int want = strcasecmp(has_t, "true") == 0;
    int slice_len = m->last_match - m->first_match + 1;
    int pos_word = 0;
    if (strcmp(word_from, "marker") == 0) {
        while (pos_word < slice_len) {
            int idx = m->first_match + pos_word;
            if (idx < 0 || idx >= n_tokens) break;
            if (tokens[idx].start < rm->from) pos_word++;
            else break;
        }
        pos_word++;
    } else {
        pos_word = atoi(word_from);
    }
    if (pos_word < 1 || pos_word > slice_len) return 0;
    int idx = m->first_match + pos_word - 1;
    if (idx < 0 || idx >= n_tokens) return 0;
    int has = tokens[idx].typographic_apostrophe ? 1 : 0;
    return has == want ? 1 : 0;
}

/* ------------------------------------------------------------------ */
/* AdaptSuggestionsFilter                                             */
/* ------------------------------------------------------------------ */

static int filter_adapt_suggestions(ll_rule_match *rm) {
    if (!FR.adapt_contractions) return 1;
    ll_regex re;
    re.code = FR.adapt_contractions;
    re.capture_count = (uint32_t)FR.adapt_contractions_captures;
    for (size_t i = 0; i < rm->n_suggestions; i++) {
        char *ns = ll_regex_replace_all(&re, rm->suggestions[i], "$1$2");
        if (ns) {
            free(rm->suggestions[i]);
            rm->suggestions[i] = ns;
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* FindSuggestionsFilter                                              */
/* ------------------------------------------------------------------ */

static int strvec_contains_str(const ll_strvec *v, const char *s) {
    for (size_t i = 0; i < v->n; i++)
        if (strcmp(v->items[i], s) == 0) return 1;
    return 0;
}

static int reading_list_matches(pcre2_code *re, const ll_reading *rs, size_t n) {
    if (!re) return 0;
    for (size_t i = 0; i < n; i++) {
        const char *p = rs[i].pos;
        if (p && re_full(re, p)) return 1;
    }
    return 0;
}

static uint32_t *filter_cps_from_utf8(const char *s, int *out_len) {
    size_t len = strlen(s);
    uint32_t *cps = (uint32_t *)malloc((len + 1) * sizeof(uint32_t));
    if (!cps) return NULL;
    size_t i = 0;
    int n = 0;
    while (i < len) {
        uint32_t cp;
        size_t k = ll_utf8_decode(s + i, &cp);
        if (k == 0) break;
        cps[n++] = cp;
        i += k;
    }
    *out_len = n;
    return cps;
}

static int damerau_compare(const char *base, const char *s2, int max_dist) {
    if (!base) return s2 ? (int)strlen(s2) : 0;
    if (!s2 || !*s2) return (int)strlen(base);
    int n1 = 0, n2 = 0;
    uint32_t *a = filter_cps_from_utf8(base, &n1);
    uint32_t *b = filter_cps_from_utf8(s2, &n2);
    if (!a || !b) {
        free(a);
        free(b);
        return -1;
    }
    int cols = n2 + 2;
    int *d = (int *)calloc((size_t)(n1 + 2) * (size_t)cols, sizeof(int));
    if (!d) {
        free(a);
        free(b);
        return -1;
    }
    int maxd = n1 + n2;
    d[0] = maxd;
    for (int i = 0; i <= n1; i++) {
        d[(i + 1) * cols + 1] = i;
        d[(i + 1) * cols + 0] = maxd;
    }
    for (int j = 0; j <= n2; j++) {
        d[1 * cols + (j + 1)] = j;
        d[0 * cols + (j + 1)] = maxd;
    }
    for (int i = 1; i <= n1; i++) {
        int db = 0;
        for (int j = 1; j <= n2; j++) {
            int i1 = db;
            int cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
            if (cost == 0) db = j;
            int v = d[i * cols + j] + cost;
            int v1 = d[(i + 1) * cols + j] + 1;
            int v2 = d[i * cols + (j + 1)] + 1;
            int v3 = d[(i1) * cols + (db - 1)] + (i - i1 - 1) + 1 + (j - db - 1);
            if (v1 < v) v = v1;
            if (v2 < v) v = v2;
            if (v3 < v) v = v3;
            d[(i + 1) * cols + (j + 1)] = v;
        }
    }
    int res = d[(n1 + 1) * cols + (n2 + 1)];
    free(d);
    free(a);
    free(b);
    if (max_dist >= 0 && res > max_dist) return -1;
    return res;
}

typedef struct {
    char *s;
    int idx;
    int dist;
} sp_sort_item;

static int cmp_sp_sort_item(const void *pa, const void *pb) {
    const sp_sort_item *a = (const sp_sort_item *)pa;
    const sp_sort_item *b = (const sp_sort_item *)pb;
    if (a->dist != b->dist) return a->dist < b->dist ? -1 : 1;
    return a->idx < b->idx ? -1 : (a->idx > b->idx ? 1 : 0);
}

/* Mirrors LanguageTool's AnalyzedSentence text for typographic apostrophes:
 * SpanishTagger normalizes U+2019 to ASCII apostrophe in the token text. */
static char *lt_text_copy(const char *s, size_t len, int remove_spaces) {
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < len;) {
        if (i + 2 < len && (unsigned char)s[i] == 0xE2 && (unsigned char)s[i + 1] == 0x80 &&
            (unsigned char)s[i + 2] == 0x99) {
            out[o++] = '\'';
            i += 3;
        } else if (remove_spaces && s[i] == ' ') {
            i++;
        } else {
            out[o++] = s[i++];
        }
    }
    out[o] = '\0';
    return out;
}

static int equal_ignore_case_diacritics(const char *a, const char *b) {
    utf8proc_uint8_t *oa = NULL, *ob = NULL;
    utf8proc_ssize_t na = utf8proc_map((const utf8proc_uint8_t *)a, (utf8proc_ssize_t)strlen(a), &oa,
                                       (utf8proc_option_t)(UTF8PROC_STABLE | UTF8PROC_DECOMPOSE | UTF8PROC_STRIPMARK | UTF8PROC_CASEFOLD));
    utf8proc_ssize_t nb = utf8proc_map((const utf8proc_uint8_t *)b, (utf8proc_ssize_t)strlen(b), &ob,
                                       (utf8proc_option_t)(UTF8PROC_STABLE | UTF8PROC_DECOMPOSE | UTF8PROC_STRIPMARK | UTF8PROC_CASEFOLD));
    int eq = (na >= 0 && nb >= 0 && na == nb && (na == 0 || memcmp(oa, ob, (size_t)na) == 0));
    free(oa);
    free(ob);
    return eq;
}

static int lemma_list_contains(char **items, size_t n, const char *lemma) {
    for (size_t i = 0; i < n; i++) {
        if (!items[i] && !lemma) return 1;
        if (items[i] && lemma && strcmp(items[i], lemma) == 0) return 1;
    }
    return 0;
}

static int filter_find_suggestions(const ll_token *tokens, int n_tokens, const char *text,
                                   const ll_raw_match *m, ll_rule_match *rm, ll_language *lang,
                                   const ll_filter_args *a) {
    const char *word_from = ll_filter_arg(a, "wordFrom");
    const char *desired_postag = ll_filter_arg(a, "desiredPostag");
    const char *priority_postag = ll_filter_arg(a, "priorityPostag");
    const char *remove_regexp = ll_filter_arg(a, "removeSuggestionsRegexp");
    int suppress_match = strcasecmp(ll_filter_arg_def(a, "suppressMatch", "false"), "true") == 0;
    const char *mode = ll_filter_arg(a, "Mode");
    int diacritics_mode = mode && strcmp(mode, "diacritics") == 0;
    if (!word_from || !desired_postag) return 0;
    char *atr_word = NULL;
    if (strcmp(word_from, "inmarker") == 0) {
        size_t len = rm->to > rm->from ? rm->to - rm->from : 0;
        const char *base = text ? text + rm->from : "";
        atr_word = lt_text_copy(base, len, 1);
    } else {
        int rel = filter_get_position(word_from, tokens, n_tokens, m, rm);
        if (rel < 0) return 0;
        int idx = m->first_match + rel;
        if (idx < 0 || idx >= n_tokens) return 0;
        atr_word = strdup(tokens[idx].text ? tokens[idx].text : "");
    }
    if (!atr_word) return 0;
    int is_word_cap = ll_is_capitalized_word(atr_word);
    int is_word_all_upper = ll_is_all_uppercase(atr_word);
    pcre2_code *desired_re = compile_full_pat(desired_postag);
    pcre2_code *priority_re = priority_postag ? compile_full_pat(priority_postag) : NULL;
    pcre2_code *remove_re = remove_regexp ? compile_full_pat(remove_regexp) : NULL;
    if (!desired_re) {
        free(atr_word);
        return 0;
    }
    ll_reading *orig_rs = NULL;
    size_t orig_n = 0;
    ll_tagger_tag_word(&lang->tagger, atr_word, &orig_rs, &orig_n);
    if (diacritics_mode && reading_list_matches(desired_re, orig_rs, orig_n)) {
        ll_readings_free(orig_rs, orig_n);
        pcre2_code_free(desired_re);
        if (priority_re) pcre2_code_free(priority_re);
        if (remove_re) pcre2_code_free(remove_re);
        free(atr_word);
        return 0;
    }
    ll_readings_free(orig_rs, orig_n);
    ll_strvec spell = {0};
    ll_speller_find_similar(lang->speller, atr_word, &spell);
    ll_strvec replacements = {0};
    ll_strvec replacements2 = {0};
    char **used_lemmas = NULL;
    size_t n_used_lemmas = 0, cap_used_lemmas = 0;
    size_t used_priority_pos = 0;
    for (size_t si = 0; si < spell.n; si++) {
        if (replacements.n >= 20) break;
        const char *suggestion = spell.items[si];
        ll_reading *srs = NULL;
        size_t sn = 0;
        ll_tagger_tag_word(&lang->tagger, suggestion, &srs, &sn);
        int used = 0;
        int matches_desired = reading_list_matches(desired_re, srs, sn);
        if (strcmp(suggestion, atr_word) != 0 && matches_desired) {
            char *sugg_lower = ll_utf8_tolower(suggestion);
            int already = strvec_contains_str(&replacements, suggestion) ||
                          (sugg_lower && strvec_contains_str(&replacements, sugg_lower));
            free(sugg_lower);
            if (!already && (!diacritics_mode || equal_ignore_case_diacritics(suggestion, atr_word))) {
                if (!remove_re || !re_full(remove_re, suggestion)) {
                    char *rep = strdup(suggestion);
                    if (rep) {
                        if (is_word_all_upper) {
                            char *u = ll_utf8_toupper(rep);
                            free(rep);
                            rep = u;
                        }
                        if (is_word_cap) {
                            char *u = ll_utf8_upper_first(rep);
                            free(rep);
                            rep = u;
                        }
                        int is_prio = priority_re && reading_list_matches(priority_re, srs, sn);
                        if (is_prio) {
                            if (used_priority_pos <= replacements.n) {
                                if (replacements.n == replacements.cap) {
                                    size_t nc = replacements.cap ? replacements.cap * 2 : 8;
                                    char **ni = (char **)realloc(replacements.items, nc * sizeof(char *));
                                    if (ni) {
                                        replacements.items = ni;
                                        replacements.cap = nc;
                                    }
                                }
                                if (replacements.n < replacements.cap) {
                                    memmove(&replacements.items[used_priority_pos + 1],
                                            &replacements.items[used_priority_pos],
                                            (replacements.n - used_priority_pos) * sizeof(char *));
                                    replacements.items[used_priority_pos] = rep;
                                    replacements.n++;
                                } else {
                                    free(rep);
                                }
                            }
                            used_priority_pos++;
                            used = 1;
                        } else {
                            ll_strvec_push_owned(&replacements, rep);
                            used = 1;
                        }
                    }
                }
            }
        }
        if (!used && lang->synth.n_tags > 0) {
            ll_strvec synthesized = {0};
            for (size_t ri = 0; ri < sn; ri++) {
                const char *lemma = srs[ri].lemma;
                if (lemma_list_contains(used_lemmas, n_used_lemmas, lemma)) continue;
                if (n_used_lemmas == cap_used_lemmas) {
                    size_t nc = cap_used_lemmas ? cap_used_lemmas * 2 : 8;
                    char **ni = (char **)realloc(used_lemmas, nc * sizeof(char *));
                    if (!ni) continue;
                    used_lemmas = ni;
                    cap_used_lemmas = nc;
                }
                used_lemmas[n_used_lemmas++] = lemma ? strdup(lemma) : NULL;
                ll_strvec forms = {0};
                if (lemma) synth_with_tag_regex(&lang->synth, lemma, desired_postag, &forms);
                for (size_t fi = 0; fi < forms.n; fi++) {
                    if (!strvec_contains_str(&synthesized, forms.items[fi]))
                        ll_strvec_push(&synthesized, forms.items[fi]);
                }
                ll_strvec_free(&forms);
                for (size_t k = 0; k < synthesized.n; k++) {
                    char *rep = strdup(synthesized.items[k]);
                    if (!rep) continue;
                    if (is_word_all_upper) {
                        char *u = ll_utf8_toupper(rep);
                        free(rep);
                        rep = u;
                    }
                    if (is_word_cap) {
                        char *u = ll_utf8_upper_first(rep);
                        free(rep);
                        rep = u;
                    }
                    ll_strvec_push_owned(&replacements2, rep);
                }
            }
            ll_strvec_free(&synthesized);
        }
        ll_readings_free(srs, sn);
    }
    ll_strvec_free(&spell);
    for (size_t i = 0; i < n_used_lemmas; i++) free(used_lemmas[i]);
    free(used_lemmas);
    pcre2_code_free(desired_re);
    if (priority_re) pcre2_code_free(priority_re);
    if (remove_re) pcre2_code_free(remove_re);
    int match_has_finished = 0;
    for (size_t i = 0; i < rm->n_suggestions; i++) {
        char *lo = ll_utf8_tolower(rm->suggestions[i]);
        if (lo && !strstr(lo, "{suggestion}")) match_has_finished = 1;
        free(lo);
        if (match_has_finished) break;
    }
    if (diacritics_mode && replacements.n == 0 && !match_has_finished) {
        ll_strvec_free(&replacements);
        ll_strvec_free(&replacements2);
        free(atr_word);
        return 0;
    }
    if (replacements.n + replacements2.n == 0 && suppress_match && !match_has_finished) {
        ll_strvec_free(&replacements);
        ll_strvec_free(&replacements2);
        free(atr_word);
        return 0;
    }
    ll_strvec definitive = {0};
    int replacements_used = 0;
    for (size_t i = 0; i < rm->n_suggestions; i++) {
        const char *s = rm->suggestions[i];
        int has_lower = strstr(s, "{suggestion}") != NULL;
        int has_cap = strstr(s, "{Suggestion}") != NULL;
        int has_upper = strstr(s, "{SUGGESTION}") != NULL;
        if (has_lower || has_cap || has_upper) {
            replacements_used = 1;
            for (size_t k = 0; k < replacements.n; k++) {
                if (definitive.n >= 10) break;
                const char *s2 = replacements.items[k];
                if (has_lower) {
                    char *rep = replace_all_str(s, "{suggestion}", s2);
                    if (rep) {
                        if (!strvec_contains_str(&definitive, rep)) ll_strvec_push_owned(&definitive, rep);
                        else free(rep);
                    }
                } else if (has_cap) {
                    char *cap = ll_utf8_upper_first(s2);
                    if (cap) {
                        if (!strvec_contains_str(&definitive, cap)) {
                            char *rep = replace_all_str(s, "{Suggestion}", cap);
                            if (rep) ll_strvec_push_owned(&definitive, rep);
                        }
                        free(cap);
                    }
                } else {
                    char *up = ll_utf8_toupper(s2);
                    if (up) {
                        if (!strvec_contains_str(&definitive, up)) {
                            char *rep = replace_all_str(s, "{SUGGESTION}", up);
                            if (rep) ll_strvec_push_owned(&definitive, rep);
                        }
                        free(up);
                    }
                }
            }
        } else {
            if (!strvec_contains_str(&definitive, s)) ll_strvec_push(&definitive, s);
        }
    }
    if (!replacements_used) {
        if (replacements.n == 0 && replacements2.n > 0) {
            sp_sort_item *items = (sp_sort_item *)calloc(replacements2.n, sizeof(sp_sort_item));
            if (items) {
                for (size_t i = 0; i < replacements2.n; i++) {
                    int d = damerau_compare(atr_word, replacements2.items[i], 4);
                    if (d < 0) d = 8;
                    items[i].s = replacements2.items[i];
                    items[i].idx = (int)i;
                    items[i].dist = d;
                }
                qsort(items, replacements2.n, sizeof(sp_sort_item), cmp_sp_sort_item);
                for (size_t i = 0; i < replacements2.n; i++) {
                    const char *rep = items[i].s;
                    if (!strvec_contains_str(&replacements, rep) &&
                        !strvec_contains_str(&definitive, rep))
                        ll_strvec_push(&replacements, rep);
                }
                free(items);
            }
        }
        for (size_t i = 0; i < replacements.n; i++) {
            if (definitive.n >= 10) break;
            if (!strvec_contains_str(&definitive, replacements.items[i]))
                ll_strvec_push(&definitive, replacements.items[i]);
        }
    }
    char *orig_err = NULL;
    if (text && rm->to >= rm->from) {
        size_t ol = rm->to - rm->from;
        orig_err = lt_text_copy(text + rm->from, ol, 0);
    }
    if (orig_err) {
        for (size_t i = 0; i < definitive.n; i++) {
            if (strcmp(definitive.items[i], orig_err) == 0) {
                free(definitive.items[i]);
                for (size_t k = i + 1; k < definitive.n; k++) definitive.items[k - 1] = definitive.items[k];
                definitive.n--;
                break;
            }
        }
        free(orig_err);
    }
    /* distinct preserving order */
    {
        size_t w = 0;
        for (size_t i = 0; i < definitive.n; i++) {
            int dup = 0;
            for (size_t k = 0; k < w; k++)
                if (strcmp(definitive.items[k], definitive.items[i]) == 0) {
                    dup = 1;
                    break;
                }
            if (dup) free(definitive.items[i]);
            else definitive.items[w++] = definitive.items[i];
        }
        definitive.n = w;
    }
    ll_strvec_free(&replacements);
    ll_strvec_free(&replacements2);
    free(atr_word);
    if (definitive.n > 0) {
        rm_set_suggestions(rm, &definitive);
    } else {
        rm_set_suggestions(rm, &definitive);
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* AdvancedSynthesizerFilter                                          */
/* ------------------------------------------------------------------ */

static const ll_reading *adv_get_reading(const ll_token *tok, const char *regexp) {
    if (!tok) return NULL;
    pcre2_code *re = compile_full_pat(regexp);
    const ll_reading *found = NULL;
    if (re) {
        for (size_t i = 0; i < tok->n_readings; i++) {
            const char *p = tok->readings[i].pos;
            if (!p) p = "UNKNOWN";
            if (re_full(re, p)) {
                found = &tok->readings[i];
                break;
            }
        }
        pcre2_code_free(re);
    }
    if (!found && tok->n_readings > 0) found = &tok->readings[0];
    return found;
}

static int adv_parse_index(const char *s, const ll_token *tokens, int n_tokens,
                           const ll_raw_match *m, const ll_rule_match *rm) {
    if (!s) return -1;
    int slice_len = m->last_match - m->first_match + 1;
    int idx;
    if (strncmp(s, "marker", 6) == 0) {
        idx = 0;
        while (idx < slice_len) {
            int ti = m->first_match + idx;
            if (ti < 0 || ti >= n_tokens) break;
            if (tokens[ti].start < rm->from) idx++;
            else break;
        }
        idx++;
        if (strlen(s) > 6) idx += atoi(s + 6);
    } else {
        idx = atoi(s);
    }
    if (idx < 1 || idx > slice_len) return -1;
    return idx;
}

static char *adv_composite_postag(const char *lemma_select, const char *postag_select,
                                  const char *original_postag, const char *desired_postag,
                                  const char *postag_replace) {
    char *result = strdup(postag_replace ? postag_replace : "");
    if (!result) return NULL;
    pcre2_code *are = compile_full_pat(lemma_select);
    pcre2_code *bre = compile_full_pat(postag_select);
    if (!are || !bre || !original_postag || !desired_postag) {
        if (are) pcre2_code_free(are);
        if (bre) pcre2_code_free(bre);
        return result;
    }
    uint32_t acc = 0, bcc = 0;
    pcre2_pattern_info(are, PCRE2_INFO_CAPTURECOUNT, &acc);
    pcre2_pattern_info(bre, PCRE2_INFO_CAPTURECOUNT, &bcc);
    pcre2_match_data *amd = pcre2_match_data_create_from_pattern(are, NULL);
    pcre2_match_data *bmd = pcre2_match_data_create_from_pattern(bre, NULL);
    int am = amd ? pcre2_match(are, (PCRE2_SPTR)original_postag, strlen(original_postag), 0, 0, amd, NULL) : -1;
    int bm = bmd ? pcre2_match(bre, (PCRE2_SPTR)desired_postag, strlen(desired_postag), 0, 0, bmd, NULL) : -1;
    if (am >= 0 && bm >= 0) {
        PCRE2_SIZE *ov = pcre2_get_ovector_pointer(amd);
        for (uint32_t i = 1; i <= acc; i++) {
            if (ov[2 * i] == PCRE2_UNSET || ov[2 * i + 1] == PCRE2_UNSET) continue;
            char *group = strndup(original_postag + ov[2 * i], ov[2 * i + 1] - ov[2 * i]);
            if (!group) continue;
            char key[32];
            snprintf(key, sizeof(key), "\\a%u", i);
            char *nr = replace_all_str(result, key, group);
            free(group);
            if (nr) {
                free(result);
                result = nr;
            }
        }
        PCRE2_SIZE *bov = pcre2_get_ovector_pointer(bmd);
        for (uint32_t i = 1; i <= bcc; i++) {
            if (bov[2 * i] == PCRE2_UNSET || bov[2 * i + 1] == PCRE2_UNSET) continue;
            char *group = strndup(desired_postag + bov[2 * i], bov[2 * i + 1] - bov[2 * i]);
            if (!group) continue;
            char key[32];
            snprintf(key, sizeof(key), "\\b%u", i);
            char *nr = replace_all_str(result, key, group);
            free(group);
            if (nr) {
                free(result);
                result = nr;
            }
        }
    }
    if (amd) pcre2_match_data_free(amd);
    if (bmd) pcre2_match_data_free(bmd);
    pcre2_code_free(are);
    pcre2_code_free(bre);
    return result;
}

static int filter_advanced_synthesizer(const ll_token *tokens, int n_tokens, const ll_raw_match *m,
                                       ll_rule_match *rm, ll_language *lang, const ll_filter_args *a) {
    const char *postag_select = ll_filter_arg(a, "postagSelect");
    const char *lemma_select = ll_filter_arg(a, "lemmaSelect");
    const char *postag_from_s = ll_filter_arg(a, "postagFrom");
    const char *lemma_from_s = ll_filter_arg(a, "lemmaFrom");
    const char *new_lemma = ll_filter_arg_def(a, "newLemma", "");
    const char *postag_replace = ll_filter_arg(a, "postagReplace");
    if (!postag_select || !lemma_select || !postag_from_s || !lemma_from_s) return 0;
    int postag_from = adv_parse_index(postag_from_s, tokens, n_tokens, m, rm);
    int lemma_from = adv_parse_index(lemma_from_s, tokens, n_tokens, m, rm);
    if (postag_from < 1 || lemma_from < 1) return 0;
    int pidx = m->first_match + postag_from - 1;
    int lidx = m->first_match + lemma_from - 1;
    if (pidx < 0 || pidx >= n_tokens || lidx < 0 || lidx >= n_tokens) return 0;
    const ll_reading *lr = adv_get_reading(&tokens[lidx], lemma_select);
    const ll_reading *pr = adv_get_reading(&tokens[pidx], postag_select);
    if (!lr || !pr) return 0;
    char *desired_lemma = lr->lemma ? strdup(lr->lemma) : NULL;
    char *original_postag = lr->pos ? strdup(lr->pos) : strdup("UNKNOWN");
    char *desired_postag = pr->pos ? strdup(pr->pos) : NULL;
    if (new_lemma && *new_lemma) {
        if (new_lemma[0] == '_') {
            free(desired_lemma);
            desired_lemma = NULL; /* getNewLemma base implementation returns null */
        } else {
            free(desired_lemma);
            desired_lemma = strdup(new_lemma);
        }
    }
    if (!desired_lemma) {
        free(original_postag);
        free(desired_postag);
        return 0;
    }
    if (!desired_postag) {
        free(desired_lemma);
        free(original_postag);
        return 0;
    }
    if (postag_replace) {
        char *composed = adv_composite_postag(lemma_select, postag_select, original_postag,
                                              desired_postag, postag_replace);
        free(desired_postag);
        desired_postag = composed ? composed : strdup("");
    }
    int is_cap = ll_is_capitalized_word(tokens[lidx].text);
    int is_all_upper = ll_is_all_uppercase(tokens[lidx].text);
    ll_strvec replacements = {0};
    synth_with_tag_regex(&lang->synth, desired_lemma, desired_postag, &replacements);
    if (replacements.n == 0) {
        ll_strvec_free(&replacements);
        free(desired_lemma);
        free(original_postag);
        free(desired_postag);
        return 1;
    }
    ll_strvec list = {0};
    int suggestion_used = 0;
    for (size_t ri = 0; ri < rm->n_suggestions; ri++) {
        const char *r = rm->suggestions[ri];
        for (size_t ni = 0; ni < replacements.n; ni++) {
            const char *nr0 = replacements.items[ni];
            if (strstr(r, "{suggestion}") || strstr(r, "{Suggestion}") || strstr(r, "{SUGGESTION}"))
                suggestion_used = 1;
            char *nr = strdup(nr0);
            if (is_cap) {
                char *u = ll_utf8_upper_first(nr);
                free(nr);
                nr = u;
            }
            if (is_all_upper) {
                char *u = ll_utf8_toupper(nr);
                free(nr);
                nr = u;
            }
            char *cs = replace_all_str(r, "{suggestion}", nr ? nr : "");
            char *cap = ll_utf8_upper_first(nr ? nr : "");
            char *t = replace_all_str(cs, "{Suggestion}", cap ? cap : "");
            free(cs);
            cs = t;
            char *up = ll_utf8_toupper(nr ? nr : "");
            t = replace_all_str(cs, "{SUGGESTION}", up ? up : "");
            free(cs);
            cs = t;
            free(cap);
            free(up);
            free(nr);
            int dup = 0;
            for (size_t k = 0; k < list.n; k++)
                if (strcmp(list.items[k], cs) == 0) {
                    dup = 1;
                    break;
                }
            if (dup) free(cs);
            else ll_strvec_push_owned(&list, cs ? cs : strdup(""));
        }
    }
    if (!suggestion_used) {
        for (size_t ni = 0; ni < replacements.n; ni++) {
            int dup = 0;
            for (size_t k = 0; k < list.n; k++)
                if (strcmp(list.items[k], replacements.items[ni]) == 0) {
                    dup = 1;
                    break;
                }
            if (!dup) ll_strvec_push(&list, replacements.items[ni]);
        }
    }
    ll_strvec_free(&replacements);
    /* adaptSuggestion (Spanish): remove "a el"/"de el" -> "al"/"del" */
    if (FR.adapt_contractions) {
        ll_regex re;
        re.code = FR.adapt_contractions;
        re.capture_count = (uint32_t)FR.adapt_contractions_captures;
        for (size_t i = 0; i < list.n; i++) {
            char *ns = ll_regex_replace_all(&re, list.items[i], "$1$2");
            if (ns) {
                free(list.items[i]);
                list.items[i] = ns;
            }
        }
    }
    rm_set_suggestions(rm, &list);
    free(desired_lemma);
    free(original_postag);
    free(desired_postag);
    return 1;
}

int ll_shared_advanced_synthesizer_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens,
                                          const ll_raw_match *m, ll_rule_match *rm, ll_language *lang) {
    ll_spanish_filters_init();
    ll_filter_args a;
    if (ll_filter_args_parse(rule->filter_args, tokens, (int)n_tokens, m, &a) != 0) return 0;
    int keep = filter_advanced_synthesizer(tokens, (int)n_tokens, m, rm, lang, &a);
    ll_filter_args_free(&a);
    return keep;
}

/* ------------------------------------------------------------------ */
/* Date helpers and DateCheckFilter / NewYearDateFilter               */
/* ------------------------------------------------------------------ */

static int date_is_leap(int y) {
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

static int date_days_in_month(int y, int m0) {
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m0 < 0 || m0 > 11) return 0;
    if (m0 == 1 && date_is_leap(y)) return 29;
    return days[m0];
}

static int date_valid(int day, int month0, int year) {
    if (month0 < 0 || month0 > 11) return 0;
    if (year < 1 || year > 9999) return 0;
    if (day < 1) return 0;
    return day <= date_days_in_month(year, month0);
}

/* 1 = Sunday, 2 = Monday, ..., 7 = Saturday (Java Calendar.DAY_OF_WEEK). */
static int date_day_of_week(int year, int month1, int day) {
    static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    int y = year;
    if (month1 < 3) y -= 1;
    int w = (y + y / 4 - y / 100 + y / 400 + t[month1 - 1] + day) % 7;
    if (w < 0) w += 7;
    return w + 1;
}

static int date_current_year(void) {
    if (ll_get_test_mode()) return 2014;
    time_t now = time(NULL);
    struct tm tmv;
    if (localtime_r(&now, &tmv)) return tmv.tm_year + 1900;
    return 1970;
}

static int date_is_january(void) {
    if (ll_get_test_mode()) return 1;
    time_t now = time(NULL);
    struct tm tmv;
    if (localtime_r(&now, &tmv)) return tmv.tm_mon == 0;
    return 0;
}

static const char *date_spanish_weekday(int dow) {
    switch (dow) {
        case 1: return "domingo";
        case 2: return "lunes";
        case 3: return "martes";
        case 4: return "miércoles";
        case 5: return "jueves";
        case 6: return "viernes";
        case 7: return "sábado";
        default: return "";
    }
}

static int date_dow_from_str(const char *day_str) {
    if (!day_str) return 0;
    char *lo = ll_utf8_tolower(day_str);
    if (!lo) return 0;
    int dow = 0;
    if (strcmp(lo, "do") == 0 || strcmp(lo, "domingo") == 0) dow = 1;
    else if (strcmp(lo, "lu") == 0 || strcmp(lo, "lunes") == 0) dow = 2;
    else if (strcmp(lo, "ma") == 0 || strcmp(lo, "martes") == 0) dow = 3;
    else if (strcmp(lo, "mi") == 0 || strcmp(lo, "miércoles") == 0) dow = 4;
    else if (strcmp(lo, "ju") == 0 || strcmp(lo, "jueves") == 0) dow = 5;
    else if (strcmp(lo, "vi") == 0 || strcmp(lo, "viernes") == 0) dow = 6;
    else if (strcmp(lo, "sa") == 0 || strcmp(lo, "sábado") == 0) dow = 7;
    free(lo);
    return dow;
}

static int date_month_from_str(const char *month_str) {
    if (!month_str) return 0;
    char *lo = ll_utf8_tolower(month_str);
    if (!lo) return 0;
    int m = 0;
    if (strncmp(lo, "en", 2) == 0) m = 1;
    else if (strncmp(lo, "fe", 2) == 0) m = 2;
    else if (strncmp(lo, "mar", 3) == 0 || strncmp(lo, "mzo", 3) == 0) m = 3;
    else if (strncmp(lo, "ab", 2) == 0) m = 4;
    else if (strncmp(lo, "may", 3) == 0 || strncmp(lo, "my", 2) == 0) m = 5;
    else if (strncmp(lo, "jun", 3) == 0 || strcmp(lo, "jn") == 0) m = 6;
    else if (strncmp(lo, "jul", 3) == 0 || strcmp(lo, "jl") == 0) m = 7;
    else if (strncmp(lo, "ag", 2) == 0) m = 8;
    else if (strncmp(lo, "se", 2) == 0 || strncmp(lo, "sep", 3) == 0) m = 9;
    else if (strncmp(lo, "oc", 2) == 0) m = 10;
    else if (strncmp(lo, "no", 2) == 0) m = 11;
    else if (strncmp(lo, "di", 2) == 0) m = 12;
    free(lo);
    return m;
}

static int date_str_is_numeric(const char *s) {
    if (!s || !*s) return 0;
    for (const char *p = s; *p; p++)
        if (*p < '0' || *p > '9') return 0;
    return 1;
}

static int date_parse_day(const char *s) {
    if (!s) return 0;
    if (s[0] >= '0' && s[0] <= '9') return atoi(s);
    return 0;
}

static int date_parse_year_strict(const char *s, int *out) {
    if (!s || !*s) return 0;
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (end == s || *end != '\0') return 0;
    *out = (int)v;
    return 1;
}

static char *strip_soft_hyphen(const char *s) {
    if (!s) return strdup("");
    size_t len = strlen(s);
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < len;) {
        if (i + 1 < len && (unsigned char)s[i] == 0xC2 && (unsigned char)s[i + 1] == 0xAD) {
            i += 2;
            continue;
        }
        out[o++] = s[i++];
    }
    out[o] = '\0';
    return out;
}

static char *preserve_case_str(const char *input, const char *model) {
    if (!model || !*model) return strdup(input ? input : "");
    if (ll_is_capitalized_word(model)) {
        char *lo = ll_utf8_tolower(input ? input : "");
        if (!lo) return NULL;
        char *r = ll_utf8_upper_first(lo);
        free(lo);
        return r;
    }
    if (ll_is_all_uppercase(model)) return ll_utf8_toupper(input ? input : "");
    return strdup(input ? input : "");
}

static char *find_new_day_of_month(int day, int month0, int year, int dow) {
    for (int diff = 1; diff < 7; diff++) {
        if (day - diff > 0 && date_valid(day - diff, month0, year) &&
            date_day_of_week(year, month0 + 1, day - diff) == dow) {
            char buf[32];
            snprintf(buf, sizeof(buf), "%d", day - diff);
            return strdup(buf);
        }
        if (day + diff < 32 && date_valid(day + diff, month0, year) &&
            date_day_of_week(year, month0 + 1, day + diff) == dow) {
            char buf[32];
            snprintf(buf, sizeof(buf), "%d", day + diff);
            return strdup(buf);
        }
    }
    return strdup("");
}

static int filter_date_check(const ll_token *tokens, int n_tokens, const ll_raw_match *m,
                             ll_rule_match *rm, const ll_filter_args *a) {
    const char *weekday_arg = ll_filter_arg(a, "weekDay");
    const char *day_arg = ll_filter_arg(a, "day");
    const char *month_arg = ll_filter_arg(a, "month");
    const char *year_arg = ll_filter_arg_def(a, "year", "-1");
    const char *date_arg = ll_filter_arg_def(a, "date", "-1");
    if (!weekday_arg || !day_arg || !month_arg || !year_arg || !date_arg) return 0;
    int dow_pos = ll_filter_ref_index(m, n_tokens, atoi(weekday_arg));
    if (dow_pos < 0) return 0;
    char *dow_str = strip_soft_hyphen(tokens[dow_pos].text);
    if (!dow_str) return 0;
    int full_date_pos = ll_filter_ref_index(m, n_tokens, atoi(date_arg));
    int day_pos, month_pos, year_pos;
    char *day_str = NULL, *month_str = NULL, *year_str = NULL;
    int is_full_date = 0;
    int fail = 0;
    if (full_date_pos > -1) {
        is_full_date = 1;
        day_pos = month_pos = year_pos = full_date_pos;
        char *copy = strdup(tokens[full_date_pos].text ? tokens[full_date_pos].text : "");
        if (!copy) {
            free(dow_str);
            return 0;
        }
        char *p1 = strchr(copy, '-');
        if (!p1) fail = 1;
        char *p2 = p1 ? strchr(p1 + 1, '-') : NULL;
        if (!p2) fail = 1;
        if (!fail) {
            *p1 = '\0';
            *p2 = '\0';
            char *p3 = strchr(p2 + 1, '-');
            if (p3) *p3 = '\0';
            year_str = strdup(copy);
            month_str = strdup(p1 + 1);
            day_str = strdup(p2 + 1);
        }
        free(copy);
    } else {
        day_pos = ll_filter_ref_index(m, n_tokens, atoi(day_arg));
        month_pos = ll_filter_ref_index(m, n_tokens, atoi(month_arg));
        year_pos = ll_filter_ref_index(m, n_tokens, atoi(year_arg));
        if (day_pos < 0 || month_pos < 0) fail = 1;
        if (!fail) {
            day_str = strdup(tokens[day_pos].text ? tokens[day_pos].text : "");
            month_str = strdup(tokens[month_pos].text ? tokens[month_pos].text : "");
            if (year_pos >= 0)
                year_str = strdup(tokens[year_pos].text ? tokens[year_pos].text : "");
        }
    }
    if (fail) {
        free(dow_str);
        free(day_str);
        free(month_str);
        free(year_str);
        return 0;
    }
    int dow_from_string = date_dow_from_str(dow_str);
    int day = date_parse_day(day_str);
    int month1;
    if (date_str_is_numeric(month_str)) month1 = atoi(month_str);
    else month1 = date_month_from_str(month_str);
    int month0 = month1 - 1;
    int year;
    if (!year_str) {
        year = date_current_year();
    } else if (!date_parse_year_strict(year_str, &year)) {
        free(dow_str); free(day_str); free(month_str); free(year_str);
        return 0;
    }
    if (dow_from_string == 0 || !date_valid(day, month0, year)) {
        free(dow_str); free(day_str); free(month_str); free(year_str);
        return 0;
    }
    int dow_date = date_day_of_week(year, month0 + 1, day);
    if (dow_date == dow_from_string) {
        free(dow_str); free(day_str); free(month_str); free(year_str);
        return 0;
    }
    int current_year = date_current_year();
    if (date_valid(day, month0, current_year) &&
        date_day_of_week(current_year, month0 + 1, day) == dow_from_string) {
        char msg[512];
        snprintf(msg, sizeof(msg), "Este fecha no es correcta. ¿Se refería al año \"%d\"?", current_year);
        free(rm->message);
        rm->message = strdup(msg);
        ll_strvec sugg = {0};
        if (is_full_date) {
            char buf[256];
            snprintf(buf, sizeof(buf), "%d-%s-%s", current_year, month_str, day_str);
            ll_strvec_push(&sugg, buf);
        } else {
            char buf[32];
            snprintf(buf, sizeof(buf), "%d", current_year);
            ll_strvec_push(&sugg, buf);
        }
        rm_set_suggestions(rm, &sugg);
        if (year_pos >= 0) {
            rm->from = tokens[year_pos].start;
            rm->to = tokens[year_pos].end;
        }
        free(dow_str); free(day_str); free(month_str); free(year_str);
        return 1;
    }
    char *num_cur = NULL;
    {
        char buf[32];
        snprintf(buf, sizeof(buf), "%d", current_year);
        num_cur = strdup(buf);
    }
    const char *real_day = date_spanish_weekday(dow_date);
    const char *day_name = date_spanish_weekday(dow_from_string);
    char *msg = replace_all_str(rm->message ? rm->message : "", "{realDay}", real_day);
    char *t = replace_all_str(msg, "{day}", day_name);
    free(msg);
    msg = replace_all_str(t, "{currentYear}", num_cur ? num_cur : "");
    free(t);
    free(rm->message);
    rm->message = msg;
    int start_idx = dow_pos < day_pos ? dow_pos : day_pos;
    int end_idx = dow_pos < day_pos ? day_pos : dow_pos;
    ll_strvec sugg = {0};
    {
        char *pc = preserve_case_str(real_day, dow_str);
        size_t cap = 128, len = 0;
        char *s = (char *)malloc(cap);
        if (s) {
            s[0] = '\0';
            for (int j = start_idx; j <= end_idx; j++) {
                if (j > start_idx && tokens[j].whitespace_before) {
                    if (len + 2 > cap) { cap *= 2; s = (char *)realloc(s, cap); }
                    s[len++] = ' ';
                    s[len] = '\0';
                }
                const char *piece = (j == dow_pos) ? (pc ? pc : "") : (tokens[j].text ? tokens[j].text : "");
                size_t pl = strlen(piece);
                if (len + pl + 1 > cap) {
                    while (len + pl + 1 > cap) cap *= 2;
                    s = (char *)realloc(s, cap);
                }
                memcpy(s + len, piece, pl);
                len += pl;
                s[len] = '\0';
            }
            if (len > 0) ll_strvec_push_owned(&sugg, s);
            else free(s);
        }
        free(pc);
    }
    char *corrected_day = find_new_day_of_month(day, month0, year, dow_from_string);
    if (corrected_day && *corrected_day) {
        size_t cap = 128, len = 0;
        char *s = (char *)malloc(cap);
        if (s) {
            s[0] = '\0';
            for (int j = start_idx; j <= end_idx; j++) {
                if (j > start_idx && tokens[j].whitespace_before) {
                    if (len + 2 > cap) { cap *= 2; s = (char *)realloc(s, cap); }
                    s[len++] = ' ';
                    s[len] = '\0';
                }
                char *piece_alloc = NULL;
                const char *piece;
                if (j == day_pos) {
                    if (is_full_date) {
                        size_t need = strlen(year_str) + strlen(month_str) + strlen(corrected_day) + 4;
                        piece_alloc = (char *)malloc(need);
                        if (piece_alloc) snprintf(piece_alloc, need, "%s-%s-%s", year_str, month_str, corrected_day);
                        piece = piece_alloc ? piece_alloc : "";
                    } else {
                        piece = corrected_day;
                    }
                } else {
                    piece = tokens[j].text ? tokens[j].text : "";
                }
                size_t pl = strlen(piece);
                if (len + pl + 1 > cap) {
                    while (len + pl + 1 > cap) cap *= 2;
                    s = (char *)realloc(s, cap);
                }
                memcpy(s + len, piece, pl);
                len += pl;
                s[len] = '\0';
                free(piece_alloc);
            }
            if (len > 0) ll_strvec_push_owned(&sugg, s);
            else free(s);
        }
    }
    free(corrected_day);
    free(num_cur);
    free(dow_str);
    free(day_str);
    free(month_str);
    free(year_str);
    if (sugg.n == 0) {
        ll_strvec_free(&sugg);
        return 0;
    }
    rm->from = tokens[start_idx].start;
    rm->to = tokens[end_idx].end;
    rm_set_suggestions(rm, &sugg);
    return 1;
}

static int filter_new_year_date(const ll_raw_match *m, int n_tokens, ll_rule_match *rm,
                                const ll_filter_args *a) {
    const char *year_s = ll_filter_arg(a, "year");
    const char *month_s = ll_filter_arg(a, "month");
    const char *day_s = ll_filter_arg(a, "day");
    if (!year_s || !month_s || !day_s) return 0;
    int year;
    if (!date_parse_year_strict(year_s, &year)) return 0;
    char *month_clean = strip_soft_hyphen(month_s);
    char *day_clean = strip_soft_hyphen(day_s);
    if (!month_clean || !day_clean) {
        free(month_clean);
        free(day_clean);
        return 0;
    }
    int month1;
    if (date_str_is_numeric(month_clean)) month1 = atoi(month_clean);
    else month1 = date_month_from_str(month_clean);
    int month0 = month1 - 1;
    int day = date_parse_day(day_clean);
    free(month_clean);
    free(day_clean);
    if (!date_valid(day, month0, year)) return 0;
    int current_year = date_current_year();
    if (date_is_january() && month0 != 11 && year + 1 == current_year) {
        char ybuf[32], cbuf[32];
        snprintf(ybuf, sizeof(ybuf), "%d", year);
        snprintf(cbuf, sizeof(cbuf), "%d", current_year);
        char *msg = replace_all_str(rm->message ? rm->message : "", "{year}", ybuf);
        char *t = replace_all_str(msg, "{realYear}", cbuf);
        free(msg);
        free(rm->message);
        rm->message = t;
        for (size_t i = 0; i < rm->n_suggestions; i++) {
            char *s1 = replace_all_str(rm->suggestions[i], "{year}", ybuf);
            char *s2 = replace_all_str(s1, "{realYear}", cbuf);
            free(s1);
            free(rm->suggestions[i]);
            rm->suggestions[i] = s2;
        }
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* SpanishSuppressMisspelledSuggestionsFilter                         */
/* ------------------------------------------------------------------ */

static int filter_text_is_misspelled(ll_language *lang, const char *s) {
    if (!lang->speller || !s) return 0;
    ll_raw_token_vec raw = {0};
    if (ll_tokenize(lang, s, &raw) != 0) return 0;
    int miss = 0;
    for (size_t i = 0; i < raw.n; i++) {
        if (ll_speller_is_misspelled(lang->speller, raw.items[i].text)) {
            miss = 1;
            break;
        }
    }
    ll_raw_token_vec_free(&raw);
    return miss;
}

static int filter_suppress_misspelled(const ll_token *tokens, int n_tokens, ll_rule_match *rm,
                                      ll_language *lang, const ll_filter_args *a) {
    (void)tokens;
    (void)n_tokens;
    const char *suppress_match = ll_filter_arg(a, "suppressMatch");
    const char *suppress_postag = ll_filter_arg(a, "SuppressPostag");
    const char *filter_postag = ll_filter_arg(a, "FilterPostag");
    if (!suppress_match) return 0;
    int check_postag = (suppress_postag || filter_postag);
    pcre2_code *supp_re = suppress_postag ? compile_full_pat(suppress_postag) : NULL;
    pcre2_code *filt_re = filter_postag ? compile_full_pat(filter_postag) : NULL;
    ll_strvec kept = {0};
    for (size_t i = 0; i < rm->n_suggestions; i++) {
        const char *rep = rm->suggestions[i];
        if (filter_text_is_misspelled(lang, rep)) continue;
        int add = 1;
        if (check_postag) {
            ll_reading *rs = NULL;
            size_t rn = 0;
            ll_tagger_tag_word(&lang->tagger, rep, &rs, &rn);
            if (supp_re && reading_list_matches(supp_re, rs, rn)) add = 0;
            if (filt_re && !reading_list_matches(filt_re, rs, rn)) add = 0;
            ll_readings_free(rs, rn);
        }
        if (add) ll_strvec_push(&kept, rep);
    }
    if (supp_re) pcre2_code_free(supp_re);
    if (filt_re) pcre2_code_free(filt_re);
    int b_suppress = strcasecmp(suppress_match, "false") != 0;
    if (kept.n == 0 && b_suppress) {
        ll_strvec_free(&kept);
        return 0;
    }
    rm_set_suggestions(rm, &kept);
    return 1;
}

/* ------------------------------------------------------------------ */
/* SpanishNumberInWordFilter                                          */
/* ------------------------------------------------------------------ */

static int filter_number_in_word(ll_rule_match *rm, ll_language *lang, const ll_filter_args *a) {
    const char *word = ll_filter_arg(a, "word");
    if (!word) return 0;
    size_t wl = strlen(word);
    char *zero_o = (char *)malloc(wl + 1);
    char *no_num = (char *)malloc(wl + 1);
    if (!zero_o || !no_num) {
        free(zero_o);
        free(no_num);
        return 0;
    }
    size_t o1 = 0, o2 = 0;
    for (size_t i = 0; i < wl; i++) {
        char c = word[i];
        zero_o[o1++] = (c == '0') ? 'o' : c;
        if (c < '0' || c > '9') no_num[o2++] = c;
    }
    zero_o[o1] = '\0';
    no_num[o2] = '\0';
    ll_strvec repl = {0};
    if (strcmp(word, zero_o) != 0 && !ll_speller_is_misspelled(lang->speller, zero_o))
        ll_strvec_push(&repl, zero_o);
    if (!ll_speller_is_misspelled(lang->speller, no_num))
        ll_strvec_push(&repl, no_num);
    if (repl.n == 0) ll_speller_find_similar(lang->speller, no_num, &repl);
    free(zero_o);
    free(no_num);
    if (repl.n == 0) {
        ll_strvec_free(&repl);
        return 0;
    }
    rm_set_suggestions(rm, &repl);
    return 1;
}

/* ------------------------------------------------------------------ */
/* MultitokenSpellerFilter                                            */
/* ------------------------------------------------------------------ */

static int is_punctuation_mark_str(const char *s) {
    if (!s || !*s) return 0;
    uint32_t cp;
    size_t n = ll_utf8_decode(s, &cp);
    if (n == 0 || s[n] != '\0') return 0;
    if (cp == '\'') return 1;
    utf8proc_category_t cat = utf8proc_category((utf8proc_int32_t)cp);
    switch (cat) {
        case UTF8PROC_CATEGORY_PC: case UTF8PROC_CATEGORY_PD: case UTF8PROC_CATEGORY_PS:
        case UTF8PROC_CATEGORY_PE: case UTF8PROC_CATEGORY_PI: case UTF8PROC_CATEGORY_PF:
        case UTF8PROC_CATEGORY_PO:
            return 1;
        default:
            return 0;
    }
}

static int is_not_word_string(const char *s) {
    if (!s || !*s) return 0;
    for (const char *p = s; *p;) {
        uint32_t cp;
        size_t n = ll_utf8_decode(p, &cp);
        if (n == 0) break;
        if (ll_utf8_is_letter(cp)) return 0;
        p += n;
    }
    return 1;
}

static int filter_multitoken_speller(const ll_token *tokens, int n_tokens, const char *text,
                                     const ll_raw_match *m, ll_rule_match *rm, ll_language *lang,
                                     const ll_filter_args *a) {
    (void)a;
    int all_ignored = 1;
    for (int i = m->first_match; i <= m->last_match; i++) {
        if (i < 0 || i >= n_tokens) continue;
        if (!tokens[i].ignore_spelling) {
            all_ignored = 0;
            break;
        }
    }
    if (all_ignored) return 0;
    size_t len = rm->to > rm->from ? rm->to - rm->from : 0;
    char *underlined = lt_text_copy(text ? text + rm->from : "", len, 0);
    if (!underlined) return 0;
    int ulen = (int)ll_utf8_len(underlined);
    int letters = 0;
    for (const char *p = underlined; *p;) {
        uint32_t cp;
        size_t n = ll_utf8_decode(p, &cp);
        if (n == 0) break;
        if (ll_utf8_is_letter(cp)) letters++;
        p += n;
    }
    if (ulen > 50 || letters < 2) {
        free(underlined);
        return 0;
    }
    ll_strvec repl = {0};
    ll_multitoken_get_suggestions(lang->multitoken, lang->speller, underlined, &repl);
    if (repl.n == 0) {
        free(underlined);
        return 0;
    }
    if (ulen > 4 && ll_is_all_uppercase(underlined)) {
        ll_strvec filtered = {0};
        for (size_t i = 0; i < repl.n; i++) {
            char *up = ll_utf8_toupper(repl.items[i]);
            if (!up) continue;
            if (!strvec_contains_str(&filtered, up) && strcmp(up, underlined) != 0)
                ll_strvec_push_owned(&filtered, up);
            else
                free(up);
        }
        ll_strvec_free(&repl);
        repl = filtered;
    } else {
        int words_start = 1;
        while (words_start < n_tokens &&
               (is_punctuation_mark_str(tokens[words_start].text) ||
                is_not_word_string(tokens[words_start].text)))
            words_start++;
        if (m->first_match == words_start) {
            ll_strvec filtered = {0};
            for (size_t i = 0; i < repl.n; i++) {
                const char *rep = repl.items[i];
                char *lo = ll_utf8_tolower(rep);
                char *newrep = NULL;
                if (lo && strcmp(rep, lo) == 0) newrep = ll_utf8_upper_first(rep);
                free(lo);
                const char *use = newrep ? newrep : rep;
                if (!strvec_contains_str(&filtered, use) && strcmp(use, underlined) != 0)
                    ll_strvec_push(&filtered, use);
                free(newrep);
            }
            ll_strvec_free(&repl);
            repl = filtered;
        }
    }
    free(underlined);
    if (repl.n == 0) {
        ll_strvec_free(&repl);
        return 0;
    }
    rm_set_suggestions(rm, &repl);
    return 1;
}

int ll_spanish_filter_is_supported(const char *cls) {
    if (!cls) return 0;
    return strcmp(cls, "org.languagetool.rules.es.ConfusionCheckFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.es.PostponedAdjectiveConcordanceFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.AddCommasFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.patterns.ApostropheTypeFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.AdaptSuggestionsFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.es.DateCheckFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.es.NewYearDateFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.es.AdvancedSynthesizerFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.es.FindSuggestionsFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.es.SpanishSuppressMisspelledSuggestionsFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.es.SpanishNumberInWordFilter") == 0 ||
           strcmp(cls, "org.languagetool.rules.spelling.multitoken.MultitokenSpellerFilter") == 0;
}

/* ------------------------------------------------------------------ */
/* Dispatch                                                           */
/* ------------------------------------------------------------------ */

int ll_spanish_rule_apply_filter(ll_rule *rule, ll_token *tokens, size_t n_tokens, const char *text,
                                 const ll_raw_match *m, ll_rule_match *rm, ll_language *lang) {
    if (!rule || !rule->has_filter || !rule->filter_class || !*rule->filter_class) return 1;
    ll_spanish_filters_init();
    const char *cls = rule->filter_class;
    ll_filter_args a;
    if (ll_filter_args_parse(rule->filter_args, tokens, (int)n_tokens, m, &a) != 0) return 0;
    int keep = 1;
    if (strcmp(cls, "org.languagetool.rules.es.ConfusionCheckFilter") == 0) {
        keep = filter_confusion_check(tokens, (int)n_tokens, m, rm, lang, &a);
    } else if (strcmp(cls, "org.languagetool.rules.es.PostponedAdjectiveConcordanceFilter") == 0) {
        keep = filter_postponed_adj(tokens, (int)n_tokens, m, rm, lang, &a);
    } else if (strcmp(cls, "org.languagetool.rules.AddCommasFilter") == 0) {
        keep = filter_add_commas(tokens, (int)n_tokens, rm, rm, text, &a);
    } else if (strcmp(cls, "org.languagetool.rules.patterns.ApostropheTypeFilter") == 0) {
        keep = filter_apostrophe_type(tokens, (int)n_tokens, m, rm, &a);
    } else if (strcmp(cls, "org.languagetool.rules.AdaptSuggestionsFilter") == 0) {
        keep = filter_adapt_suggestions(rm);
    } else if (strcmp(cls, "org.languagetool.rules.es.DateCheckFilter") == 0) {
        keep = filter_date_check(tokens, (int)n_tokens, m, rm, &a);
    } else if (strcmp(cls, "org.languagetool.rules.es.NewYearDateFilter") == 0) {
        keep = filter_new_year_date(m, (int)n_tokens, rm, &a);
    } else if (strcmp(cls, "org.languagetool.rules.es.AdvancedSynthesizerFilter") == 0) {
        keep = filter_advanced_synthesizer(tokens, (int)n_tokens, m, rm, lang, &a);
    } else if (strcmp(cls, "org.languagetool.rules.es.FindSuggestionsFilter") == 0) {
        keep = filter_find_suggestions(tokens, (int)n_tokens, text, m, rm, lang, &a);
    } else if (strcmp(cls, "org.languagetool.rules.es.SpanishSuppressMisspelledSuggestionsFilter") == 0) {
        keep = filter_suppress_misspelled(tokens, (int)n_tokens, rm, lang, &a);
    } else if (strcmp(cls, "org.languagetool.rules.es.SpanishNumberInWordFilter") == 0) {
        keep = filter_number_in_word(rm, lang, &a);
    } else if (strcmp(cls, "org.languagetool.rules.spelling.multitoken.MultitokenSpellerFilter") == 0) {
        keep = filter_multitoken_speller(tokens, (int)n_tokens, text, m, rm, lang, &a);
    }
    ll_filter_args_free(&a);
    return keep;
}
