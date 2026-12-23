#include "core/internal.h"
#include "core/utf8.h"

#include <ctype.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <threads.h>

#ifdef LL_HAVE_HUNSPELL
#include <errno.h>
#include <hunspell.h>
#include <iconv.h>
typedef Hunhandle ll_hs_handle;
#else
typedef void ll_hs_handle;
#endif

#if !defined(_WIN32)
#include <unistd.h>
#endif

/* Hunspell backend for LanguageTool's HunspellRule (Galician, Danish, German)
 * and spelling-only system dictionaries. It is linked directly when
 * LL_HAVE_HUNSPELL is defined (CMake default when libhunspell is found) and
 * left out otherwise; without libhunspell the rule reports no spelling errors
 * and ll_hunspell_available() returns 0. */

typedef struct ll_hunspell {
    ll_hs_handle *handle;
#ifdef LL_HAVE_HUNSPELL
    int converts;              /* the dictionary is not in UTF-8 */
    iconv_t to_dic, from_dic;  /* open if it converts; used under the lock */
#endif
    int not_latin;             /* its words are in another script */
    struct ll_hunspell *regional; /* borrowed, also asked; may be NULL */
    char *wordchars;
    atomic_flag lock;
} ll_hunspell;

static int hs_is_latin_letter_cp(uint32_t cp) {
    if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z')) return 1;
    if (cp >= 0x00C0 && cp <= 0x024F) return 1;
    if (cp >= 0x1E00 && cp <= 0x1EFF) return 1;
    if (cp >= 0x2C60 && cp <= 0x2C7F) return 1;
    if (cp >= 0xA720 && cp <= 0xA7FF) return 1;
    return 0;
}

int ll_hunspell_available(void) {
#ifdef LL_HAVE_HUNSPELL
    return 1;
#else
    return 0;
#endif
}

#ifdef LL_HAVE_HUNSPELL

static char *hs_read_wordchars(const char *aff_path) {
    char *content = NULL;
    char dummy[32];
    if (ll_read_file(aff_path, &content, NULL, dummy, sizeof(dummy)) != 0) return NULL;
    char *result = NULL;
    char *save = NULL;
    for (char *line = strtok_r(content, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        if (strncmp(line, "WORDCHARS ", 10) == 0) {
            char *p = line + 10;
            size_t l = strlen(p);
            while (l > 0 && (p[l - 1] == '\r' || p[l - 1] == '\n')) p[--l] = '\0';
            result = strdup(p);
            break;
        }
    }
    free(content);
    return result;
}

#if !defined(_WIN32)
static int hs_extract_to_temp(const char *path, char **out_path) {
    char *content = NULL;
    char dummy[64];
    if (ll_read_file(path, &content, NULL, dummy, sizeof(dummy)) != 0) return -1;
    const char *tmpdir = getenv("TMPDIR");
    if (!tmpdir || !*tmpdir) tmpdir = "/tmp";
    size_t tl = strlen(tmpdir);
    char *tmpl = (char *)malloc(tl + 32);
    if (!tmpl) {
        free(content);
        return -1;
    }
    snprintf(tmpl, tl + 32, "%s/ll-hunspell-XXXXXX", tmpdir);
    int fd = mkstemp(tmpl);
    if (fd < 0) {
        free(tmpl);
        free(content);
        return -1;
    }
    size_t len = strlen(content);
    size_t written = 0;
    while (written < len) {
        ssize_t w = write(fd, content + written, len - written);
        if (w <= 0) break;
        written += (size_t)w;
    }
    close(fd);
    free(content);
    if (written != len) {
        unlink(tmpl);
        free(tmpl);
        return -1;
    }
    *out_path = tmpl;
    return 0;
}
#endif

/* Hunspell takes and returns words in the encoding of the dictionary, and has
 * names of its own for some of them. */
static const char *hs_iconv_name(const char *name) {
    static const char *const names[][2] = {
        {"microsoft-cp1250", "CP1250"}, {"microsoft-cp1251", "CP1251"},
        {"microsoft-cp1252", "CP1252"}, {"microsoft-cp1253", "CP1253"},
        {"microsoft-cp1254", "CP1254"}, {"microsoft-cp1255", "CP1255"},
        {"microsoft-cp1256", "CP1256"}, {"microsoft-cp1257", "CP1257"},
        {"microsoft1251", "CP1251"},    {"TIS620-2533", "TIS-620"},
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        if (strcasecmp(name, names[i][0]) == 0) return names[i][1];
    return name;
}

static int hs_open_converters(ll_hunspell *h, char *err, size_t errsz) {
    const char *name = Hunspell_get_dic_encoding(h->handle);
    if (!name || !*name) name = "ISO8859-1"; /* Hunspell's default */
    if (strcasecmp(name, "UTF-8") == 0 || strcasecmp(name, "UTF8") == 0) return 0;
    char iso[32];
    const char *use = hs_iconv_name(name);
    if (strncasecmp(use, "ISO8859-", 8) == 0) {
        snprintf(iso, sizeof(iso), "ISO-8859-%s", use + 8);
        use = iso;
    }
    h->to_dic = iconv_open(use, "UTF-8");
    if (h->to_dic == (iconv_t)-1) {
        ll_set_error(err, errsz, "unknown dictionary encoding %s", name);
        return -1;
    }
    h->from_dic = iconv_open("UTF-8", use);
    if (h->from_dic == (iconv_t)-1) {
        iconv_close(h->to_dic);
        ll_set_error(err, errsz, "unknown dictionary encoding %s", name);
        return -1;
    }
    h->converts = 1;
    return 0;
}

/* NULL if a character does not exist in the other encoding. */
static char *hs_convert(iconv_t cd, const char *s) {
    size_t in_left = strlen(s), size = in_left * 4 + 1, out_left = size - 1;
    char *out = (char *)malloc(size);
    if (!out) return NULL;
    char *in = (char *)s, *p = out;
    iconv(cd, NULL, NULL, NULL, NULL);
    /* Some implementations write a replacement and count it. */
    if (iconv(cd, &in, &in_left, &p, &out_left) != 0 || in_left > 0) {
        free(out);
        return NULL;
    }
    *p = '\0';
    return out;
}

/* Looks at the first words of the .dic file. The dictionaries of the packs are
 * all in Latin script, and those inside a bundle are not files. */
static int hs_is_not_latin(const ll_hunspell *h, const char *dic_path) {
    FILE *f = fopen(dic_path, "rb");
    if (!f) return 0;
    char line[512];
    size_t latin = 0, other = 0;
    for (int i = 0; i < 2000 && fgets(line, sizeof(line), f); i++) {
        line[strcspn(line, "/\t\r\n")] = '\0';
        char *converted = h->converts ? hs_convert(h->from_dic, line) : NULL;
        const char *p = h->converts ? converted : line;
        uint32_t cp;
        for (size_t n; p && *p && (n = ll_utf8_decode(p, &cp)) > 0; p += n) {
            if (!ll_utf8_is_letter(cp)) continue;
            if (hs_is_latin_letter_cp(cp)) latin++;
            else other++;
        }
        free(converted);
    }
    fclose(f);
    return other > latin;
}

ll_hunspell *ll_hunspell_open(const char *aff_path, const char *dic_path, char *err,
                              size_t errsz) {
    if (!aff_path || !dic_path) return NULL;
    const char *use_aff = aff_path;
    const char *use_dic = dic_path;
    char *tmp_aff = NULL, *tmp_dic = NULL;
#if !defined(_WIN32)
    if (access(aff_path, R_OK) != 0 || access(dic_path, R_OK) != 0) {
        if (hs_extract_to_temp(aff_path, &tmp_aff) != 0 ||
            hs_extract_to_temp(dic_path, &tmp_dic) != 0) {
            if (tmp_aff) {
                unlink(tmp_aff);
                free(tmp_aff);
            }
            if (tmp_dic) {
                unlink(tmp_dic);
                free(tmp_dic);
            }
            return NULL;
        }
        use_aff = tmp_aff;
        use_dic = tmp_dic;
    }
#endif
    Hunhandle *handle = Hunspell_create(use_aff, use_dic);
#if !defined(_WIN32)
    /* Hunspell has read them. A program that ends without freeing the engine
     * would leave them there. */
    if (tmp_aff) unlink(tmp_aff);
    if (tmp_dic) unlink(tmp_dic);
#endif
    free(tmp_aff);
    free(tmp_dic);
    if (!handle) {
        ll_set_error(err, errsz, "failed to open hunspell dictionary");
        return NULL;
    }
    ll_hunspell *h = (ll_hunspell *)calloc(1, sizeof(*h));
    if (!h) {
        Hunspell_destroy(handle);
        return NULL;
    }
    h->handle = handle;
    if (hs_open_converters(h, err, errsz) != 0) {
        Hunspell_destroy(handle);
        free(h);
        return NULL;
    }
    h->wordchars = hs_read_wordchars(aff_path);
    h->not_latin = hs_is_not_latin(h, dic_path);
    atomic_flag_clear(&h->lock);
    return h;
}

void ll_hunspell_free(ll_hunspell *h) {
    if (!h) return;
    if (h->handle) Hunspell_destroy(h->handle);
    if (h->converts) {
        iconv_close(h->to_dic);
        iconv_close(h->from_dic);
    }
    free(h->wordchars);
    free(h);
}

static void hs_lock(ll_hunspell *h) {
    while (atomic_flag_test_and_set_explicit(&h->lock, memory_order_acquire)) {
    }
}

static void hs_unlock(ll_hunspell *h) {
    atomic_flag_clear_explicit(&h->lock, memory_order_release);
}

int ll_hunspell_spell(ll_hunspell *h, const char *word) {
    if (!h || !h->handle || !word) return 0;
    hs_lock(h);
    char *converted = h->converts ? hs_convert(h->to_dic, word) : NULL;
    /* A word that the dictionary cannot write is not in it. */
    int r = h->converts && !converted ? 0 : Hunspell_spell(h->handle, converted ? converted : word);
    free(converted);
    hs_unlock(h);
    return r || (h->regional && ll_hunspell_spell(h->regional, word));
}

int ll_hunspell_suggest(ll_hunspell *h, const char *word, ll_strvec *out) {
    if (!h || !h->handle || !word || !out) return 0;
    hs_lock(h);
    char **slst = NULL;
    char *converted = h->converts ? hs_convert(h->to_dic, word) : NULL;
    int n = h->converts && !converted ? 0 : Hunspell_suggest(h->handle, &slst, converted ? converted : word);
    free(converted);
    if (n > 0 && slst) {
        for (int i = 0; i < n; i++) {
            char *utf8 = slst[i] && h->converts ? hs_convert(h->from_dic, slst[i]) : NULL;
            if (utf8 || (slst[i] && !h->converts)) ll_strvec_push(out, utf8 ? utf8 : slst[i]);
            free(utf8);
        }
        Hunspell_free_list(h->handle, &slst, n);
    }
    hs_unlock(h);
    return n > 0 ? n : 0;
}

#else /* !LL_HAVE_HUNSPELL */

ll_hunspell *ll_hunspell_open(const char *aff_path, const char *dic_path, char *err,
                              size_t errsz) {
    (void)aff_path;
    (void)dic_path;
    (void)err;
    (void)errsz;
    return NULL;
}

void ll_hunspell_free(ll_hunspell *h) {
    if (!h) return;
    free(h->wordchars);
    free(h);
}

int ll_hunspell_spell(ll_hunspell *h, const char *word) {
    (void)h;
    (void)word;
    return 0;
}

int ll_hunspell_suggest(ll_hunspell *h, const char *word, ll_strvec *out) {
    (void)h;
    (void)word;
    (void)out;
    return 0;
}

#endif /* LL_HAVE_HUNSPELL */

void ll_hunspell_set_regional(ll_hunspell *h, ll_hunspell *regional) {
    if (h) h->regional = regional;
}

/* ------------------------------------------------------------------ */
/* HunspellRule match semantics                                       */
/* ------------------------------------------------------------------ */

static int hs_has_latin_letter(const char *s) {
    if (!s) return 0;
    while (*s) {
        uint32_t cp = 0;
        size_t n = ll_utf8_decode(s, &cp);
        if (n == 0) break;
        if (hs_is_latin_letter_cp(cp)) return 1;
        s += n;
    }
    return 0;
}

static int hs_has_letter(const char *s) {
    uint32_t cp;
    for (size_t n; *s && (n = ll_utf8_decode(s, &cp)) > 0; s += n)
        if (ll_utf8_is_letter(cp)) return 1;
    return 0;
}

static int hs_is_url(const char *s) {
    if (!s || !*s) return 0;
    static const char *protocols[] = {"http", "https", "ws", "wss", "ftp", "ftps", "sftp",
                                      "file", "mailto", "tel", "sms", "git", "ssh", "data",
                                      "magnet", "smb", "slack", "spotify"};
    for (size_t i = 0; i < sizeof(protocols) / sizeof(protocols[0]); i++) {
        size_t pl = strlen(protocols[i]);
        if (strncmp(s, protocols[i], pl) == 0 && strncmp(s + pl, "://", 3) == 0) return 1;
    }
    if (strncmp(s, "www.", 4) == 0) return 1;
    const char *slash = strchr(s, '/');
    if (!slash) return 0;
    size_t hostlen = (size_t)(slash - s);
    if (hostlen == 0) return 0;
    int dots = 0;
    for (size_t i = 0; i < hostlen; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '.') { dots++; continue; }
        if (!(isalnum(c) || c == '-')) return 0;
    }
    return dots >= 1;
}

static int hs_is_email(const char *s) {
    if (!s || !*s) return 0;
    const char *at = strchr(s, '@');
    if (!at || at == s || strchr(at + 1, '@')) return 0;
    for (const char *p = s; p < at; p++) {
        unsigned char c = (unsigned char)*p;
        if (!(isalnum(c) || strchr(".!#$%&'*+/=?^_`{|}~-", c))) return 0;
    }
    const char *dom = at + 1;
    if (!*dom) return 0;
    int dot = 0;
    for (const char *p = dom; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '.') { dot = 1; continue; }
        if (!(isalnum(c) || c == '-')) return 0;
    }
    if (!dot) return 0;
    const char *lastdot = strrchr(dom, '.');
    if (!lastdot || strlen(lastdot + 1) < 2) return 0;
    for (const char *p = lastdot + 1; *p; p++)
        if (!isalpha((unsigned char)*p)) return 0;
    return 1;
}

static int hs_map_has(const ll_strmap *m, const char *s) {
    return m && m->cap > 0 && s && ll_strmap_get(m, s) != NULL;
}

static int hs_is_prohibited(const ll_spelling_rule *sr, const char *word) {
    return word && hs_map_has(&sr->prohibit_words, word);
}

static char *hs_cut_dot(const char *s) {
    size_t l = strlen(s);
    if (l > 0 && s[l - 1] == '.') return strndup(s, l - 1);
    return strdup(s);
}

static int hs_is_in_ignored_set(const ll_spelling_rule *sr, const char *word) {
    if (!word) return 0;
    if (hs_map_has(&sr->ignore_words, word)) return 1;
    if (strcmp(word, "LanguageTool") == 0 || strcmp(word, "LanguageTooler") == 0) return 1;
    return ll_speller_knows(sr->lang->personal, word);
}

static int hs_ignore_word(const ll_spelling_rule *sr, const char *word) {
    if (!word || !*word) return 1;
    if (ll_utf8_len(word) > 200) return 1;
    if (!hs_has_latin_letter(word) && !(sr->lang->hunspell->not_latin && hs_has_letter(word))) return 1;
    size_t len = strlen(word);
    if (len > 1 && word[len - 1] == '.' && !hs_is_in_ignored_set(sr, word)) {
        char *trimmed = strndup(word, len - 1);
        int r = trimmed && hs_is_in_ignored_set(sr, trimmed);
        free(trimmed);
        return r;
    }
    return hs_is_in_ignored_set(sr, word);
}

static int hs_is_alphabetic_single(const char *word) {
    /* Java word.length() == 1 (UTF-16 units) */
    int units = 0;
    uint32_t last = 0;
    for (const char *p = word; *p;) {
        uint32_t cp = 0;
        size_t n = ll_utf8_decode(p, &cp);
        if (n == 0) break;
        units += cp > 0xFFFF ? 2 : 1;
        last = cp;
        p += n;
    }
    if (units != 1) return 1; /* only checked for length==1 */
    return ll_utf8_is_letter(last);
}

const ll_spelling_hooks ll_hunspell_spelling_hooks = {.needs_hunspell = 1};

static int hs_is_misspelled(ll_hunspell *h, const ll_spelling_rule *sr, const char *word) {
    if (!word) return 0;
    int is_alpha = 1;
    if (ll_utf8_len(word) == 1) {
        uint32_t cp = 0;
        ll_utf8_decode(word, &cp);
        /* Java length() == 1 for BMP; use utf16 length check */
        int units = 0;
        for (const char *p = word; *p;) {
            uint32_t c2 = 0;
            size_t n = ll_utf8_decode(p, &c2);
            if (n == 0) break;
            units += c2 > 0xFFFF ? 2 : 1;
            p += n;
        }
        if (units == 1) is_alpha = ll_utf8_is_letter(cp);
    }
    (void)hs_is_alphabetic_single;
    int spell_bad = h && h->handle && !ll_hunspell_spell(h, word);
    char *cut = hs_cut_dot(word);
    int prohibited = cut && hs_is_prohibited(sr, cut);
    free(cut);
    int r = (is_alpha && strcmp(word, "--") != 0 && spell_bad && !hs_ignore_word(sr, word)) ||
            prohibited;
    return r;
}

static void hs_match_free_one(ll_rule_match *m) {
    free(m->rule_id);
    free(m->message);
    free(m->short_message);
    for (size_t i = 0; i < m->n_suggestions; i++) free(m->suggestions[i]);
    free(m->suggestions);
    memset(m, 0, sizeof(*m));
}

static int hs_push_match(ll_rule_match_vec *out, ll_rule *rule, size_t from, size_t to,
                         const char *msg, const char *short_msg, const ll_strvec *sugs) {
    const char **sptr = NULL;
    if (sugs && sugs->n > 0) {
        sptr = (const char **)malloc(sugs->n * sizeof(char *));
        if (!sptr) return -1;
        for (size_t i = 0; i < sugs->n; i++) sptr[i] = sugs->items[i];
    }
    int rc = ll_native_push_match(out, rule, from, to, msg, short_msg, sptr,
                                  sptr ? sugs->n : 0);
    free(sptr);
    return rc;
}

static int hs_vec_contains(const ll_strvec *v, const char *s) {
    for (size_t i = 0; i < v->n; i++)
        if (strcmp(v->items[i], s) == 0) return 1;
    return 0;
}

static int hs_proper_noun(ll_language *lang, const char *word) {
    if (!lang || !word || !*word) return 0;
    ll_reading *rs = NULL;
    size_t rn = 0;
    if (lang->ops && lang->ops->tag_word)
        lang->ops->tag_word(lang, word, &rs, &rn);
    else
        ll_tagger_tag_word(&lang->tagger, word, &rs, &rn);
    int ok = 0;
    for (size_t i = 0; i < rn; i++) {
        if (rs[i].pos && strcmp(rs[i].pos, "NNP") == 0) { ok = 1; break; }
    }
    ll_readings_free(rs, rn);
    return ok;
}

static void hs_filter_suggestions(ll_language *lang, ll_spelling_rule *sr, ll_strvec *sugs) {
    ll_strvec filtered = {0};
    for (size_t i = 0; i < sugs->n; i++) {
        const char *s = sugs->items[i];
        if (hs_is_prohibited(sr, s)) continue;
        size_t len = strlen(s);
        if (len > 3 && strcmp(s + len - 2, " s") == 0) {
            char *base = strndup(s, len - 2);
            if (base && hs_proper_noun(lang, base)) {
                size_t bl = strlen(base);
                char *poss = (char *)malloc(bl + 3);
                if (poss) {
                    memcpy(poss, base, bl);
                    memcpy(poss + bl, "'s", 3);
                    ll_strvec_push(&filtered, base);
                    ll_strvec_push(&filtered, poss);
                    free(poss);
                } else {
                    ll_strvec_push(&filtered, base);
                }
                free(base);
                continue;
            }
            free(base);
        }
        ll_strvec_push(&filtered, s);
    }
    ll_strvec_free(sugs);
    *sugs = filtered;
    ll_strvec dedup = {0};
    for (size_t i = 0; i < sugs->n; i++) {
        if (!hs_vec_contains(&dedup, sugs->items[i])) ll_strvec_push(&dedup, sugs->items[i]);
    }
    ll_strvec_free(sugs);
    *sugs = dedup;
}

static void hs_calc_suggestions(ll_language *lang, ll_hunspell *h, ll_spelling_rule *sr,
                                const char *word, const char *clean_word, ll_strvec *out) {
    ll_strvec sugs = {0};
    ll_hunspell_suggest(h, clean_word, &sugs);
    if (word && strlen(word) > 0 && word[strlen(word) - 1] == '.') {
        ll_strvec second = {0};
        ll_hunspell_suggest(h, word, &second);
        size_t pos = 1;
        for (size_t i = 0; i < second.n; i++) {
            const char *s2 = second.items[i];
            size_t l2 = strlen(s2);
            char *trimmed = l2 > 0 ? strndup(s2, l2 - 1) : strdup(s2);
            if (!trimmed) continue;
            if (!hs_vec_contains(&sugs, s2)) {
                size_t at = pos < sugs.n ? pos : sugs.n;
                if (at > sugs.n) at = sugs.n;
                ll_strvec neu = {0};
                for (size_t k = 0; k < sugs.n; k++) {
                    if (k == at) ll_strvec_push(&neu, trimmed);
                    ll_strvec_push(&neu, sugs.items[k]);
                }
                if (at >= sugs.n) ll_strvec_push(&neu, trimmed);
                ll_strvec_free(&sugs);
                sugs = neu;
                pos += 2;
            }
            free(trimmed);
        }
        ll_strvec_free(&second);
    }
    hs_filter_suggestions(lang, sr, &sugs);
    for (size_t i = 0; i < sugs.n; i++) ll_strvec_push(out, sugs.items[i]);
    ll_strvec_free(&sugs);
}

static int hs_prev_char_start(const char *s) {
    size_t len = strlen(s);
    if (len == 0) return 0;
    size_t p = len - 1;
    while (p > 0 && ((unsigned char)s[p] & 0xC0) == 0x80) p--;
    return (int)p;
}

int ll_hunspell_match_sentence(ll_language *lang, ll_token *tokens, size_t n_tokens,
                               const char *text, ll_rule_match_vec *out) {
    memset(out, 0, sizeof(*out));
    if (!lang || !lang->spelling || !tokens || n_tokens == 0) return 0;
    ll_hunspell *h = lang->hunspell;
    if (!h || !h->handle) return 0;
    ll_spelling_rule *sr = lang->spelling;
    size_t s_start = tokens[0].sent_text_start;
    size_t s_end = tokens[0].sent_text_end;
    if (s_end <= s_start) {
        s_start = tokens[0].start;
        s_end = tokens[n_tokens - 1].end;
    }
    if (!text || s_end < s_start || s_end > s_start + strlen(text)) return 0;
    size_t slen = s_end - s_start;
    char *buf = strndup(text + s_start, slen);
    if (!buf) return -1;
    /* Mask URLs, e-mails, immunized and speller-ignored tokens with spaces. */
    for (size_t i = 1; i < n_tokens; i++) {
        ll_token *tok = &tokens[i];
        const char *tt = tok->text ? tok->text : "";
        int ignored = tok->immunized || tok->ignore_spelling || hs_is_url(tt) || hs_is_email(tt);
        if (!ignored) {
            for (size_t r = 0; r < tok->n_readings; r++) {
                const char *p = tok->readings[r].pos;
                if (p && strcmp(p, "_english_ignore_") == 0) {
                    ignored = 1;
                    break;
                }
            }
        }
        if (!ignored) continue;
        if (tok->start < s_start || tok->end > s_end) continue;
        for (size_t p = tok->start - s_start; p < tok->end - s_start && p < slen; p++)
            buf[p] = ' ';
    }
    const char *wordchars = h->wordchars ? h->wordchars : "";
    int rc = 0;
    size_t p = 0;
    char *prev_word = NULL;
    size_t prev_word_start = 0;
    int have_prev = 0;
    size_t prev_gap_cps = 0;
    size_t last_word_end = 0;
    while (p < slen && rc == 0) {
        uint32_t cp = 0;
        size_t k = ll_utf8_decode(buf + p, &cp);
        if (k == 0) break;
        int allowed = ll_utf8_is_letter(cp);
        if (!allowed && wordchars[0]) {
            if (cp < 128 && strchr(wordchars, (char)cp)) allowed = 1;
        }
        if (!allowed) {
            p += k;
            continue;
        }
        size_t wstart = p;
        while (p < slen) {
            uint32_t c2 = 0;
            size_t k2 = ll_utf8_decode(buf + p, &c2);
            if (k2 == 0) break;
            int ok2 = ll_utf8_is_letter(c2);
            if (!ok2 && wordchars[0] && c2 < 128 && strchr(wordchars, (char)c2)) ok2 = 1;
            if (!ok2) break;
            p += k2;
        }
        size_t wend = p;
        char *word = strndup(buf + wstart, wend - wstart);
        if (!word) {
            rc = -1;
            break;
        }
        if (!*word) {
            free(word);
            continue;
        }
        char *cut_for_skip = hs_cut_dot(word);
        int skip = (hs_ignore_word(sr, word) && !hs_is_prohibited(sr, cut_for_skip));
        free(cut_for_skip);
        if (skip) {
            free(word);
            /* still update prev tracking */
            if (have_prev) free(prev_word);
            prev_word = NULL;
            have_prev = 0;
            last_word_end = wend;
            continue;
        }
        if (!hs_is_misspelled(h, sr, word)) {
            if (have_prev) free(prev_word);
            prev_word = strdup(word);
            have_prev = 1;
            prev_word_start = wstart;
            last_word_end = wend;
            free(word);
            continue;
        }
        size_t wlen = strlen(word);
        char *clean_word = (wlen > 0 && word[wlen - 1] == '.') ? strndup(word, wlen - 1)
                                                               : strdup(word);
        if (!clean_word) {
            free(word);
            rc = -1;
            break;
        }
        int dash_corr = 0;
        if (word[0] == '-') {
            const char *without_dash = clean_word + 1;
            char *minus_plus_check = strdup(clean_word);
            int all_minus = 1;
            if (!minus_plus_check) {
                free(clean_word);
                free(word);
                rc = -1;
                break;
            }
            for (char *q = minus_plus_check; *q; q++) {
                if (*q != '-') { all_minus = 0; break; }
            }
            int inner_bad = hs_is_misspelled(h, sr, without_dash);
            free(minus_plus_check);
            if (!inner_bad || all_minus) {
                free(clean_word);
                if (have_prev) free(prev_word);
                prev_word = word;
                have_prev = 1;
                prev_word_start = wstart;
                last_word_end = wend;
                continue;
            }
            dash_corr = 1;
        }
        size_t match_from = wstart + (size_t)dash_corr;
        size_t match_to = wstart + strlen(clean_word);
        /* Wrong split with previous token: only when previous split token is a
         * word (i.e. a single delimiter codepoint between the two words). */
        if (have_prev && prev_word && *prev_word) {
            size_t gap_start = last_word_end;
            size_t gap_cps = 0;
            for (size_t g = gap_start; g < wstart;) {
                uint32_t c2 = 0;
                size_t kg = ll_utf8_decode(buf + g, &c2);
                if (kg == 0) break;
                gap_cps++;
                g += kg;
            }
            if (gap_cps == 1) {
                size_t pl = strlen(prev_word);
                char *sugg1a = NULL, *sugg1b = NULL, *sugg2a = NULL, *sugg2b = NULL;
                if (pl > 0) {
                    int pchar = hs_prev_char_start(prev_word);
                    sugg1a = strndup(prev_word, (size_t)pchar);
                    const char *lastp = prev_word + pchar;
                    char *tmp = (char *)malloc(strlen(lastp) + strlen(word) + 1);
                    if (tmp) {
                        strcpy(tmp, lastp);
                        strcat(tmp, word);
                        sugg1b = hs_cut_dot(tmp);
                        free(tmp);
                    }
                    if (sugg1a && sugg1b && !hs_is_misspelled(h, sr, sugg1a) &&
                        !hs_is_misspelled(h, sr, sugg1b)) {
                        if (out->n > 0 && out->items[out->n - 1].from == prev_word_start) {
                            hs_match_free_one(&out->items[out->n - 1]);
                            out->n--;
                        }
                        char *comb = (char *)malloc(strlen(sugg1a) + strlen(sugg1b) + 2);
                        if (comb) {
                            sprintf(comb, "%s %s", sugg1a, sugg1b);
                            ll_strvec one = {0};
                            ll_strvec_push(&one, comb);
                            if (hs_push_match(out, &sr->rule, s_start + prev_word_start,
                                              s_start + match_to, sr->message,
                                              sr->short_message, &one) != 0)
                                rc = -1;
                            ll_strvec_free(&one);
                            free(comb);
                        }
                    }
                    free(sugg1a);
                    free(sugg1b);
                }
                if (rc == 0 && word[0]) {
                    uint32_t c0 = 0;
                    size_t n0 = ll_utf8_decode(word, &c0);
                    char *tmp = (char *)malloc(strlen(prev_word) + n0 + 1);
                    if (tmp) {
                        strcpy(tmp, prev_word);
                        memcpy(tmp + pl, word, n0);
                        tmp[pl + n0] = '\0';
                        sugg2a = tmp;
                    }
                    sugg2b = (n0 > 0) ? hs_cut_dot(word + n0) : strdup(word);
                    if (sugg2a && sugg2b && !hs_is_misspelled(h, sr, sugg2a) &&
                        !hs_is_misspelled(h, sr, sugg2b)) {
                        if (out->n > 0 && out->items[out->n - 1].from == prev_word_start) {
                            hs_match_free_one(&out->items[out->n - 1]);
                            out->n--;
                        }
                        char *comb = (char *)malloc(strlen(sugg2a) + strlen(sugg2b) + 2);
                        if (comb) {
                            sprintf(comb, "%s %s", sugg2a, sugg2b);
                            ll_strvec one = {0};
                            ll_strvec_push(&one, comb);
                            if (hs_push_match(out, &sr->rule, s_start + prev_word_start,
                                              s_start + match_to, sr->message,
                                              sr->short_message, &one) != 0)
                                rc = -1;
                            ll_strvec_free(&one);
                            free(comb);
                        }
                    }
                    free(sugg2a);
                    free(sugg2b);
                }
            }
        }
        if (rc == 0) {
            const char *clean2 = clean_word + dash_corr;
            ll_strvec sugs = {0};
            hs_calc_suggestions(lang, h, sr, word, clean2, &sugs);
            if (hs_push_match(out, &sr->rule, s_start + match_from, s_start + match_to,
                              sr->message, sr->short_message, &sugs) != 0)
                rc = -1;
            ll_strvec_free(&sugs);
        }
        if (have_prev) free(prev_word);
        prev_word = strdup(word);
        have_prev = 1;
        prev_word_start = match_from;
        last_word_end = wend;
        free(clean_word);
        free(word);
    }
    if (have_prev) free(prev_word);
    free(buf);
    (void)prev_gap_cps;
    return rc;
}

int ll_hunspell_check_word(ll_language *lang, const char *word) {
    if (!lang || !lang->spelling || !word || !*word) return 0;
    if (!lang->hunspell || !lang->hunspell->handle) return 0;
    ll_spelling_rule *sr = lang->spelling;
    char *cut = hs_cut_dot(word);
    int prohibited = cut && hs_is_prohibited(sr, cut);
    free(cut);
    if (prohibited) return 1;
    if (hs_ignore_word(sr, word)) return 0;
    return hs_is_misspelled(lang->hunspell, sr, word);
}

int ll_hunspell_word_suggestions(ll_language *lang, const char *word, ll_strvec *out) {
    if (!lang || !lang->spelling || !lang->hunspell || !word || !*word) return 0;
    char *clean = hs_cut_dot(word);
    if (!clean) return -1;
    hs_calc_suggestions(lang, lang->hunspell, lang->spelling, word, clean, out);
    ll_weighted_vec personal = {0};
    ll_speller_get_suggestions(lang->personal, clean, 2, &personal);
    for (size_t i = 0; i < personal.n; i++)
        if (!hs_vec_contains(out, personal.items[i].word)) ll_strvec_push(out, personal.items[i].word);
    ll_weighted_vec_free(&personal);
    free(clean);
    return 0;
}
